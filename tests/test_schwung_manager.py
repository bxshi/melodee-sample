# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Schwung's catalog, versions and installing (src/melodee/schwung/catalog.h, archive.h, installer.h), fetching
(src/melodee/net/https.h) and the manager (src/melodee/schwung/manager.h), linked with the objects make built:
tests/schwung/manager_tests.cpp, against Schwung's catalog and release metadata cut to eleven modules
(tests/schwung/catalog/, from Schwung's module-catalog.json and the catalog site's release-metadata.json on
2026-12-16), module archives made here, the hostile ones among them, and a stand-in for the catalog and GitHub on this
machine (tests/schwung/catalog_server.py: plain http, https with a CA of the test's own, a self-signed https; nothing
reaches the internet), on a folder. Runs where those objects are: aarch64 Linux (make in melodee-builder), with the
system's libcurl (the image's libcurl-gnutls.so.4) and openssl for the certificates.

The same checks run on a loop-mounted exFAT image, the card's filesystem, where the kernel has exFAT and loop devices
and the image has mkfs.exfat; it needs root and the right to mount, which ./build.sh's container does not give, so
there it is skipped. Run it in the build image with:

    docker run --rm --platform linux/arm64 --cap-add SYS_ADMIN --security-opt seccomp=unconfined \\
        --security-opt apparmor=unconfined -v "$PWD:/work" -w /work melodee-builder \\
        python3 -m unittest tests.test_schwung_manager -v"""
import ctypes
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import random
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
import tempfile
import unittest
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/schwung"))
from catalog_server import CatalogServer  # noqa: E402

OBJ = ROOT / "build/obj"
OBJECTS = [f"melodee/schwung/{n}.o" for n in ("catalog", "archive", "installer", "module_host", "module_fork", "device", "manager",
                                                "python")] \
    + ["melodee/net/https.o", "melodee/shell/update.o", "juce_core.o", "juce_core_CompilationTime.o", "juce_core_zlib.o"]
INCLUDES = ["src", "base/src", "build/deps/JUCE/modules"]
DEFINES = ["-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1", "-DJUCE_USE_CURL=0",
           "-DJUCE_WEB_BROWSER=0", "-DNDEBUG"]
FLAGS = ["-std=c++17", "-O2", "-pthread", "-Wall", "-Wextra", "-Werror", *["-I" + str(ROOT / i) for i in INCLUDES], *DEFINES]

V1_MANIFEST = b"""{
  "id": "fake",
  "name": "Fake Synth",
  "version": "1.0.0",
  "component_type": "sound_generator",
  "api_version": 2
}
"""
# One version behind its release (2.0.0), as some modules ship: the installer pins the release's. The nested
# "version" is not module.json's and stays.
V2_MANIFEST = b"""{
  "id"  :  "fake",
  "name": "Fake Synth \\"two\\"",
  "capabilities": {"version": "nested, stays", "list": [1, {"version": 3}]},
  "version": "1.9.9",
  "component_type": "sound_generator",
  "api_version": 2
}
"""


def entry(tar, name, data=b"", kind=tarfile.REGTYPE, link="", mode=0o644):
    info = tarfile.TarInfo(name)
    info.type = kind
    info.mode = mode
    info.linkname = link
    info.mtime = 1765843200
    if kind == tarfile.REGTYPE:
        info.size = len(data)
        tar.addfile(info, io.BytesIO(data))
    else:
        tar.addfile(info)


def archive(folder, name, entries, form=tarfile.PAX_FORMAT):
    """A .tar.gz of `entries` (name, data) or (name, data, kind, link)."""
    with tarfile.open(folder / name, "w:gz", format=form) as tar:
        for e in entries:
            if len(e) == 2:
                entry(tar, e[0], e[1], mode=0o755 if e[0].endswith(".so") else 0o644)
            else:
                entry(tar, e[0], e[1], e[2], e[3])


def manifest(id, kind, version=None):
    fields = [f'"id": "{id}"', f'"name": "{id.title()}"'] + ([f'"version": "{version}"'] if version else []) \
        + [f'"component_type": "{kind}"']
    return ("{" + ", ".join(fields) + "}\n").encode()


def raw_header(name, kind, size_field, link=b""):
    """A ustar header written by hand, for sizes and links tarfile will not write."""
    h = bytearray(512)
    h[0:len(name)] = name
    h[100:108] = b"0000644\0"
    h[108:116] = h[116:124] = b"0000000\0"
    h[124:136] = size_field
    h[136:148] = b"00000000000\0"
    h[156] = ord(kind)
    h[157:157 + len(link)] = link
    h[257:263] = b"ustar\0"
    h[263:265] = b"00"
    h[148:156] = b"        "
    h[148:156] = b"%06o\0 " % sum(h)
    return bytes(h)


def pax_header(records):
    """A pax 'x' header carrying `records` (key, value bytes) for the entry after it."""
    data = b""
    for key, value in records:
        body = b" " + key + b"=" + value + b"\n"
        n = len(body) + 1
        while len(str(n)) + len(body) != n:
            n = len(str(n)) + len(body)
        data += str(n).encode() + body
    return raw_header(b"PaxHeader", "x", b"%011o\0" % len(data)) + data + b"\0" * ((512 - len(data) % 512) % 512)


def raw_archive(folder, name, *blocks):
    module = V1_MANIFEST
    head = raw_header(b"fake/module.json", "0", b"%011o\0" % len(module)) + module + b"\0" * (512 - len(module))
    with gzip.open(folder / name, "wb") as out:
        out.write(head)
        for b in blocks:
            out.write(b)
        out.write(b"\0" * 1024)


def make_archives(folder):
    """The module archives manager_tests.cpp reads, good and hostile."""
    D, S, L = tarfile.DIRTYPE, tarfile.SYMTYPE, tarfile.LNKTYPE
    module = ("fake/module.json", V1_MANIFEST)
    # The first version, as plain ustar: links inside become copies (a library's name, a folder, a hard link); a
    # macOS sidecar beside the module's folder is not the module.
    archive(folder, "good-1.tar.gz", [
        ("._fake", b"\0\5\26\7"), ("fake", b"", D, ""), module, ("fake/dsp.so", b"dsp one"),
        ("fake/presets/a.json", b"preset a one"), ("fake/lib/libx.so.1", b"library x"),
        ("fake/lib/libx.so", b"", S, "libx.so.1"), ("fake/lib/presets", b"", S, "../presets"),
        ("fake/lib/chain", b"", S, "libx.so"), ("fake/doc.txt", b"", L, "fake/dsp.so"),
    ], tarfile.USTAR_FORMAT)
    long = "fake/presets/" + "a-preset-with-a-name-longer-than-a-ustar-header-holds-" * 3 + ".json"
    archive(folder, "good-2.tar.gz", [
        ("fake/module.json", V2_MANIFEST), ("fake/dsp.so", b"dsp two"), ("fake/presets/a.json", b"preset a two"),
        ("fake/presets/b.json", b"preset b two"), (long, b"long"), ("fake/config.json", b'{"shipped": true}'),
        ("fake/secrets/key.txt", b"shipped key"), ("fake/secrets/other.txt", b"shipped other"),
        ("fake/MIDI/readme.txt", b"drop .mid files here"),
    ])
    gnu_long = "fake/" + "g" * 150 + "/file.txt"
    archive(folder, "gnu.tar.gz", [module, (gnu_long, b"gnu long"),
                                   ("fake/" + "l" * 120, b"", S, "g" * 150 + "/file.txt")], tarfile.GNU_FORMAT)
    split = "fake/" + "p" * 90 + "/" + "q" * 60 + ".txt"  # ustar's prefix and name
    archive(folder, "prefix.tar.gz", [module, (split, b"split")], tarfile.USTAR_FORMAT)
    # Each refused, the entry's name in the reason.
    bad = {
        "absolute": [("/etc/evil", b"x")],
        "dotdot": [("fake/../../evil", b"x")],
        "link-out": [("fake/out", b"", S, "../../etc/passwd")],
        "link-absolute": [("fake/abs", b"", S, "/etc/passwd")],
        "hardlink-out": [("fake/hard", b"", L, "../outside")],
        "device": [("fake/dev", b"", tarfile.CHRTYPE, "")],
        "fifo": [("fake/pipe", b"", tarfile.FIFOTYPE, "")],
        "twins": [("fake/Readme.txt", b"1"), ("fake/README.TXT", b"2")],
        "twin-folders": [("fake/Data/a", b"1"), ("fake/data/b", b"2")],
        "twins-accent": [("fake/été.txt", b"1"), ("fake/ÉTÉ.txt", b"2")],
        "colon": [("fake/a:b.txt", b"x")],
        "question": [("fake/what?.txt", b"x")],
        "dot-end": [("fake/name.", b"x")],
        "control": [("fake/a\x01b", b"x")],
        "long-name": [("fake/" + "n" * 256, b"x")],
        "long-path": [("fake/" + ("d" * 100 + "/") * 11 + "f", b"x")],
        "deep": [("fake/" + "d/" * 40 + "f", b"x")],
        "link-loop": [("fake/a", b"", S, "b"), ("fake/b", b"", S, "a")],
        "link-missing": [("fake/m", b"", S, "nothing")],
        "link-into-itself": [("fake/sub/x", b"x"), ("fake/sub/up", b"", S, "..")],
        "file-and-folder": [("fake/thing", b"x"), ("fake/thing/inside", b"y")],
    }
    for name, entries in bad.items():
        archive(folder, f"bad-{name}.tar.gz", [module] + entries)
    archive(folder, "bad-many.tar.gz", [module] + [(f"fake/f/{n}", b"") for n in range(20001)])
    # Names the installer keeps for itself at a module's top (its markers, its carry list): unpacked, then refused.
    archive(folder, "reserved-new.tar.gz", [module, ("fake/.melodee-new", b"shipped")])
    archive(folder, "reserved-gone.tar.gz", [module, ("fake/.melodee-gone/x", b"shipped")])
    archive(folder, "reserved-carry.tar.gz", [module, ("fake/.melodee-carry", b"shipped")])
    # Sizes no file has: base-256 near 2^64 (then 1 MB that is not 2^64 bytes), negative, and pax's.
    raw_archive(folder, "bad-b256-huge.tar.gz", raw_header(b"fake/huge", "0", bytes([0x80, 0, 0, 0]) + b"\xff" * 8),
                bytes(1 << 20))
    raw_archive(folder, "bad-b256-negative.tar.gz", raw_header(b"fake/negative", "0", b"\xff" * 12))
    raw_archive(folder, "bad-pax-size.tar.gz", pax_header([(b"size", b"9" * 19)]),
                raw_header(b"fake/pax-huge", "0", b"%011o\0" % 0))
    # A link target of 64 KB, and one deeper than a module (both pax linkpaths).
    raw_archive(folder, "bad-long-link.tar.gz", raw_header(b"fake/a", "5", b"%011o\0" % 0),
                pax_header([(b"linkpath", b"a/" * 32700 + b"x")]), raw_header(b"fake/long", "2", b"%011o\0" % 0))
    raw_archive(folder, "bad-deep-link.tar.gz", pax_header([(b"linkpath", b"./" * 40 + b"module.json")]),
                raw_header(b"fake/deep", "2", b"%011o\0" % 0))
    # Hard links: one naming itself; one over a file written before it.
    archive(folder, "bad-hard-self.tar.gz", [module, ("fake/a", b"x"), ("fake/a", b"", L, "fake/a")])
    archive(folder, "hard-over.tar.gz", [module, ("fake/x", b"old"), ("fake/y", b"new"), ("fake/x", b"", L, "fake/y")])
    # A link whose target comes later, a link to a folder that comes later still.
    archive(folder, "later.tar.gz", [module, ("fake/first", b"", S, "second"), ("fake/second", b"", S, "dir"),
                                     ("fake/dir/inner.txt", b"inner"), ("fake/dir/sub/deep.txt", b"deep")])
    # Copies of links charged like files: 1 MB and eight links to it.
    archive(folder, "copies.tar.gz", [module, ("fake/big.bin", bytes(1 << 20))]
            + [(f"fake/copy{n}", b"", S, "big.bin") for n in range(8)])
    archive(folder, "big.tar.gz", [module, ("fake/big.bin", bytes(1 << 20))])
    whole = (folder / "good-2.tar.gz").read_bytes()
    (folder / "bad-truncated.tar.gz").write_bytes(whole[:len(whole) // 2])
    (folder / "bad-trailer.tar.gz").write_bytes(whole[:-4])
    (folder / "bad-not-gzip.tar.gz").write_bytes(b"not an archive at all\n" * 40)
    (folder / "bad-not-tar.tar.gz").write_bytes(gzip.compress(b"hello, world\n" * 100))
    (folder / "bad-empty.tar.gz").write_bytes(gzip.compress(b""))
    # For the installer.
    archive(folder, "tool.tar.gz", [("samplerobot/module.json", manifest("samplerobot", "tool", "0.1.1"))])
    archive(folder, "other-id.tar.gz", [("other/module.json", manifest("other", "sound_generator", "1.0.0"))])
    archive(folder, "two.tar.gz", [("one/module.json", manifest("one", "audio_fx", "1.0.0")), ("one/dsp.so", b"one"),
                                   ("two/module.json", manifest("two", "midi_fx", "2.0.0")), ("two/dsp.so", b"two")])
    archive(folder, "flat.tar.gz", [("./module.json", manifest("flat", "audio_fx", "0.2.0")), ("./flat.so", b"flat")])
    archive(folder, "no-version.tar.gz", [("nov/module.json", b'{"id":"nov","component_type":"midi_fx"}')])
    archive(folder, "no-id.tar.gz", [("anon/module.json", b'{"name":"Anonymous","component_type":"audio_fx"}')])
    archive(folder, "conflict.tar.gz", [("fake/module.json", V2_MANIFEST), ("fake/roms", b"a file where a folder was")])
    # For the manager (catalog_server.py): a module that needs another, each in its own release; and a release that
    # comes slowly, 2 MB that do not compress.
    archive(folder, "one.tar.gz", [("one/module.json", manifest("one", "audio_fx", "1.0.0")), ("one/dsp.so", b"one")])
    archive(folder, "two-only.tar.gz", [("two/module.json", manifest("two", "midi_fx", "2.0.0")), ("two/dsp.so", b"two")])
    archive(folder, "slow.tar.gz", [module, ("fake/dsp.so", b"dsp slow"),
                                    ("fake/noise.bin", random.Random(5).randbytes(2 << 20))])
    make_python(folder)


def zipapp(main):
    """A zipapp as yt-dlp ships: its own start line (env python3, which the MPC has not) before the zip."""
    import zipfile
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w") as z:
        z.writestr("__main__.py", main)
        z.writestr("yt_dlp/__init__.py", "NAME = 'fake yt-dlp'\n")
        z.writestr("yt_dlp/data.txt", "kept as it is\n")
    return b"#!/usr/bin/env python3\n" + data.getvalue()


# Webstream's settings-schema.json as 0.5.1 has it (two password items), with a text item, which is not offered.
SETTINGS = json.dumps({"id": "webstream", "label": "Webstream", "items": [
    {"key": "discogs_token", "label": "Discogs Token", "type": "password", "help": "Optional. Raises the rate limit.",
     "help_url": "https://www.discogs.com/settings/developers"},
    {"key": "freesound_api_key", "label": "FreeSound API Key", "type": "password", "help": "Required for FreeSound.",
     "help_url": "http://freesound.org/apiv2/apply/"},
    {"key": "region", "label": "Region", "type": "text"}]}).encode()


def make_python(folder):
    """Webstream as the manager installs it with a Python of its own (python.h), from the stand-in: two versions, and
    a stand-in for the Python release, laid out as python-build-standalone's (python/bin, python/lib/python3.13), its
    python3.13 the image's own python3 (so what it precompiles runs here), with what is not kept beside what is; its
    sum in python.sha256, for manager_tests.cpp. python-other.tar.gz: another file, which is refused."""
    for n, version in (("1", "0.5.1"), ("2", "0.6.0")):
        archive(folder, f"webstream-{n}.tar.gz", [
            ("webstream/module.json", manifest("webstream", "sound_generator", version)), ("webstream/dsp.so", b"dsp " + n.encode()),
            ("webstream/bin/yt_dlp_daemon.py", b"print('daemon')\n"), ("webstream/settings-schema.json", SETTINGS),
            ("webstream/bin/yt-dlp", zipapp("import yt_dlp, pkgutil\nprint(yt_dlp.NAME, pkgutil.get_data('yt_dlp', 'data.txt').decode().strip())\n")),
        ])
    # yt-dlp saying it holds more than Melodee takes (python.cpp): one file of 65 MB, or three of 25 (zeros: a few kB).
    for name, sizes in (("big", [65 << 20]), ("wide", [25 << 20] * 3)):
        out = io.BytesIO()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("__main__.py", "print('too big')\n")
            for n, size in enumerate(sizes):
                z.writestr(f"yt_dlp/blob{n}.bin", bytes(size))
        archive(folder, f"webstream-{name}.tar.gz", [
            ("webstream/module.json", manifest("webstream", "sound_generator", "0.5.1")), ("webstream/dsp.so", b"dsp big"),
            ("webstream/bin/yt-dlp", b"#!/usr/bin/env python3\n" + out.getvalue())])
    script = (b'#!/bin/sh\n[ -n "$MELODEE_TEST_PYTHON_SLOW" ] && sleep "$MELODEE_TEST_PYTHON_SLOW"\n'
              b'[ -n "$MELODEE_TEST_PYTHON_FAIL" ] && { echo "SyntaxError: what it was given"; exit 1; }\nexec python3 "$@"\n')
    with tarfile.open(folder / "python.tar.gz", "w:gz") as tar:
        for name, data, kind, link, mode in [
            ("python/bin/python3.13", script, tarfile.REGTYPE, "", 0o755), ("python/bin/python3", b"", tarfile.SYMTYPE, "python3.13", 0o777),
            ("python/bin/pip3", b"#!/bin/sh\n", tarfile.REGTYPE, "", 0o755), ("python/include/python3.13/Python.h", b"/* */", tarfile.REGTYPE, "", 0o644),
            ("python/lib/libpython3.13.so.1.0", b"\x7fELF not kept", tarfile.REGTYPE, "", 0o755),
            ("python/lib/libtcl9.0.so", random.Random(7).randbytes(2 << 20), tarfile.REGTYPE, "", 0o755),  # passed over
            ("python/lib/python3.13/os.py", b"SEP = '/'\n", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/encodings/__init__.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/broken.py", b"def (:\n", tarfile.REGTYPE, "", 0o644),  # kept as its source
            ("python/lib/python3.13/LICENSE.txt", b"PSF", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/lib-dynload/math.cpython-313-aarch64-linux-gnu.so", b"\x7fELF math", tarfile.REGTYPE, "", 0o755),
            ("python/lib/python3.13/lib-dynload/_ssl.cpython-313-aarch64-linux-gnu.so", b"\x7fELF ssl", tarfile.REGTYPE, "", 0o755),
            ("python/lib/python3.13/lib-dynload/_tkinter.cpython-313-aarch64-linux-gnu.so", b"\x7fELF tk", tarfile.REGTYPE, "", 0o755),
            ("python/lib/python3.13/lib-dynload/_testcapi.cpython-313-aarch64-linux-gnu.so", b"\x7fELF test", tarfile.REGTYPE, "", 0o755),
            ("python/lib/python3.13/test/test_os.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/tkinter/__init__.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/idlelib/idle.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/ensurepip/__init__.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/site-packages/pip/__init__.py", b"", tarfile.REGTYPE, "", 0o644),
            ("python/lib/python3.13/__pycache__/os.cpython-313.pyc", b"", tarfile.REGTYPE, "", 0o644),
        ]:
            entry(tar, name, data, kind, link, mode)
    (folder / "python.sha256").write_text(hashlib.sha256((folder / "python.tar.gz").read_bytes()).hexdigest())
    other = bytearray((folder / "python.tar.gz").read_bytes())
    other[-5] ^= 0xFF  # its CRC: as long, another file
    (folder / "python-other.tar.gz").write_bytes(bytes(other))


def runnable():
    return platform.system() == "Linux" and platform.machine() == "aarch64" and all((OBJ / o).is_file() for o in OBJECTS)


class HostVersionTests(unittest.TestCase):
    def test_host_version_is_the_pinned_release(self):
        # A module's min_host_version is compared with the release whose code Melodee carries.
        sys.path.insert(0, str(ROOT / "src/melodee"))
        try:
            import dependencies
        finally:
            sys.path.pop(0)
        header = (ROOT / "src/melodee/schwung/catalog.h").read_text()
        self.assertIn(f'host_version = "{dependencies.SCHWUNG_VERSION}"', header)

    def test_libcurl_is_not_linked(self):
        # libcurl is opened when the first fetch is made, so Melodee starts on an MPC without it.
        binary = ROOT / "build/melodee"
        readelf = shutil.which("readelf")
        if not binary.is_file() or not readelf:
            self.skipTest("no build/melodee or no readelf here")
        needed = subprocess.run([readelf, "-d", str(binary)], capture_output=True, text=True, check=True).stdout
        self.assertNotIn("curl", needed)
        self.assertNotIn("curl", (ROOT / "Makefile").read_text() + (ROOT / "base/base.mk").read_text())

    def test_the_card_is_let_go_before_it_is_lent(self):
        # The app's part of the lend (manager.h release_card()), read where it is: lent only after the manager has let
        # go of the card (which waits), the card a service pass gives the manager handed over without waiting.
        text = (ROOT / "src/melodee/melodee_app.cpp").read_text()
        lend = text[text.index("case CardRequest::Lend:"):text.index("case CardRequest::Return:")]
        self.assertLess(lend.index("release_instruments()"), lend.index("modules_let_go()"))
        self.assertLess(lend.index("modules_let_go()"), lend.index("card.lend()"))
        let_go = text[text.index("bool MelodeeApp::modules_let_go()"):]
        let_go = let_go[:let_go.index("\n}\n")]
        self.assertIn("modules.release_card(", let_go)
        service = text[text.index("void MelodeeApp::modules_service("):]
        service = service[:service.index("\n}\n")]
        self.assertIn("modules.set_card(top)", service)
        self.assertNotIn("release_card", service)
        self.assertIn("schwung::set_card(card)", service)  # the view, given the card on the manager's thread

    def test_folder_listings_survive_a_read_error(self):
        # A range-for over a directory_iterator throws when reading fails part-way (a card pulled), which ends
        # Melodee: each listing of the card's folders steps with increment(error) instead.
        for name in ("installer.cpp", "module_host.cpp", "archive.cpp", "catalog.cpp"):
            text = (ROOT / "src/melodee/schwung" / name).read_text()
            self.assertIsNone(re.search(r"for\s*\([^;{]*:\s*fs::(recursive_)?directory_iterator", text), name)


@unittest.skipUnless(runnable(), "needs make's aarch64 objects")
class ManagerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        temp = Path(cls.temp.name)
        cls.archives = temp / "archives"
        cls.archives.mkdir()
        make_archives(cls.archives)
        cls.binary = temp / "manager-tests"
        subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, str(ROOT / "tests/schwung/manager_tests.cpp"),
                        *[str(OBJ / o) for o in OBJECTS], "-ldl", "-pthread", "-o", str(cls.binary)], check=True)
        certificates = temp / "certificates"
        certificates.mkdir()
        cls.server = CatalogServer(cls.archives, certificates)
        cls.server.start()
        cls.environment = {**os.environ, **cls.server.environment()}
        # A libcurl that refuses options, in front of the real one (curl_shim.c).
        cls.shim = temp / "libcurl-shim.so"
        subprocess.run([os.environ.get("CC", "gcc"), "-shared", "-fPIC", "-O1", "-o", str(cls.shim),
                        str(ROOT / "tests/schwung/curl_shim.c"), "-ldl"], check=True)
        cls.real_curl = None
        for name in ("libcurl.so.4", "libcurl-gnutls.so.4"):
            try:
                ctypes.CDLL(name)
                cls.real_curl = name
                break
            except OSError:
                pass

    @classmethod
    def tearDownClass(cls):
        cls.server.stop()
        cls.temp.cleanup()

    def run_checks(self, work):
        result = subprocess.run([str(self.binary), str(ROOT / "tests/schwung/catalog"), str(self.archives), str(work)],
                                capture_output=True, text=True, timeout=600, env=self.environment)
        print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
        self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-6000:])
        self.assertRegex(result.stdout, r"schwung-manager: (\d+) of \1 checks passed")
        self.assertNotIn("not checked", result.stdout)

    def fetch(self, url, *servers, **environment):
        """What manager_tests --fetch says of `url`: "ok: ", or the error's name and why (after "names ...", the name
        servers given, where `servers` names them)."""
        result = subprocess.run([str(self.binary), "--fetch", url, *servers], capture_output=True, text=True, timeout=60,
                                env={**self.environment, **environment})
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def asked(self, path):
        with urllib.request.urlopen(f"{self.server.plain}/count?path={path}", timeout=10) as answer:
            return int(answer.read())

    def test_without_libcurl(self):
        # An MPC without libcurl: each fetch says so, nothing else goes wrong.
        said = self.fetch(self.server.plain + "/files/good-1.tar.gz", MELODEE_CURL="libcurl-not-here.so.4")
        self.assertTrue(said.startswith("no library: "), said)
        self.assertIn("libcurl", said)

    def test_an_older_libcurl(self):
        # A libcurl before 7.85 knows the protocols only as bits: plain http where allowed, https, and a redirect from
        # https to http refused all the same.
        if not self.real_curl:
            self.skipTest("no libcurl here")
        older = {"MELODEE_CURL": str(self.shim), "MELODEE_TEST_CURL_REAL": self.real_curl, "MELODEE_TEST_CURL_REFUSE": "names"}
        self.assertEqual(self.fetch(self.server.plain + "/files/good-1.tar.gz", **older), "ok: \n")
        self.assertEqual(self.fetch(self.server.secure + "/files/good-1.tar.gz", **older), "ok: \n")
        said = self.fetch(f"{self.server.secure}/redirect?to={self.server.plain}/files/good-2.tar.gz", **older)
        self.assertFalse(said.startswith("ok"), said)
        self.assertEqual(self.asked("/files/good-2.tar.gz"), 0)

    def test_protocols_not_limited_no_fetch(self):
        # A libcurl that takes neither form of the protocol options: nothing is fetched.
        if not self.real_curl:
            self.skipTest("no libcurl here")
        before = self.asked("/files/flat.tar.gz")
        said = self.fetch(self.server.plain + "/files/flat.tar.gz", MELODEE_CURL=str(self.shim),
                          MELODEE_TEST_CURL_REAL=self.real_curl, MELODEE_TEST_CURL_REFUSE="all")
        self.assertTrue(said.startswith("other: "), said)
        self.assertIn("protocol", said)
        self.assertEqual(self.asked("/files/flat.tar.gz"), before)

    def test_the_leases_name_servers(self):
        # The MPC's resolver knows nothing of the computer's network: the lease's DNS servers go to libcurl
        # (CURLOPT_DNS_SERVERS), checked first. A libcurl without c-ares refuses them and looks names up its own way.
        if not self.real_curl:
            self.skipTest("no libcurl here")
        with tempfile.TemporaryDirectory() as temp:
            seen = Path(temp) / "dns"
            shim = {"MELODEE_CURL": str(self.shim), "MELODEE_TEST_CURL_REAL": self.real_curl, "MELODEE_TEST_CURL_DNS_SEEN": str(seen)}
            url = self.server.plain + "/files/good-1.tar.gz"
            self.assertEqual(self.fetch(url, "192.168.2.1,1.1.1.1", **shim), "names taken: 192.168.2.1,1.1.1.1\nok: \n")
            self.assertEqual(seen.read_text(), "192.168.2.1,1.1.1.1")
            seen.unlink()
            said = self.fetch(url, "192.168.2.1", MELODEE_TEST_CURL_DNS="not_built_in", **shim)
            self.assertEqual(said, "names taken: 192.168.2.1\nok: \n")
            self.assertEqual(seen.read_text(), "192.168.2.1")
            seen.unlink()
            self.assertEqual(self.fetch(url, "192.168.2.1,$(reboot)", **shim), "names refused: \nok: \n")
            self.assertFalse(seen.exists())  # none given: the system's
            self.assertEqual(self.fetch(url, **shim), "ok: \n")
            self.assertFalse(seen.exists())
        # The real libcurl here (its threaded resolver, no c-ares) answers "not built in" itself.
        self.assertEqual(self.fetch(url, "192.168.2.1"), "names taken: 192.168.2.1\nok: \n")

    def test_on_a_folder(self):
        with tempfile.TemporaryDirectory() as work:
            self.run_checks(Path(work))

    def test_on_exfat(self):
        why = exfat_missing()
        if why:
            self.skipTest(f"no exFAT card here: {why}")
        with tempfile.TemporaryDirectory() as temp:
            image, card = Path(temp) / "card.img", Path(temp) / "card"
            card.mkdir()
            with open(image, "wb") as f:
                f.truncate(256 << 20)
            subprocess.run([shutil.which("mkfs.exfat") or shutil.which("mkexfatfs"), str(image)], check=True,
                           capture_output=True)
            subprocess.run(["mount", "-t", "exfat", "-o", "loop", str(image), str(card)], check=True)
            try:
                self.run_checks(card)
            finally:
                subprocess.run(["umount", str(card)], check=False)


def exfat_missing():
    """Why an exFAT image cannot be mounted here, or ""."""
    if platform.system() != "Linux" or os.geteuid() != 0:
        return "needs root on Linux"
    if not (shutil.which("mkfs.exfat") or shutil.which("mkexfatfs")):
        return "the image has no mkfs.exfat"
    if "exfat" not in Path("/proc/filesystems").read_text() and not (
            shutil.which("modprobe") and subprocess.run(["modprobe", "exfat"], capture_output=True).returncode == 0):
        return "the kernel has no exFAT loaded"
    if not (shutil.which("losetup") and subprocess.run(["losetup", "-f"], capture_output=True).returncode == 0):
        return "no loop devices"
    return ""


if __name__ == "__main__":
    unittest.main()
