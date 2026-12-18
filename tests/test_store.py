# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Ellic Studio's plug-in list: reading it and checking its signature (src/melodee/store/list.h), by
tests/store/list_tests.cpp against the site's own list (tests/store/plugins.json and .sig.hex, a copy of the site's
src/data/plugin-list/) and a key made here; and installing, updating and removing a plug-in's folder, with a cut at
each step (src/melodee/store/plugin_installer.h), by tests/store/installer_tests.cpp with zips made here; and the
store's thread (src/melodee/store/store.h), by tests/store/store_tests.cpp against Schwung's tests' stand-in servers
(tests/schwung/catalog_server.py) with lists signed here. Built with the host's c++ against JUCE's core (compiled once
into build/store-host-*/), so it runs on the Mac and on Linux without the device's objects or Docker. And the list in
GET MORE on a real shell, by build/melodee's --melodee-store (src/melodee/store_check.cpp): where build/melodee runs, or
with $MELODEE_BINARY another build of it.

The signature checks need an openssl with -rawin (OpenSSL 3): $MELODEE_OPENSSL, else the first of `openssl` and
Homebrew's openssl@3 that has it. macOS's own is LibreSSL and has not. The store's tests fetch through the system's
libcurl ($MELODEE_CURL names another)."""
import base64
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/schwung"))
import catalog_server  # noqa: E402
sys.path.insert(0, str(ROOT / "tests"))
from test_schwung_manager import make_archives  # noqa: E402
JUCE = ROOT / "build/deps/JUCE/modules"
CACHE = ROOT / f"build/store-host-{platform.system().lower()}-{platform.machine()}"  # the Mac and the build image share build/
DEFINES = ["-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1", "-DJUCE_USE_CURL=0",
           "-DJUCE_WEB_BROWSER=0", "-DNDEBUG"]
FLAGS = ["-std=c++17", "-O1", "-pthread", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src"), "-I" + str(JUCE), *DEFINES]
EXTRA = os.environ.get("MELODEE_TEST_FLAGS", "").split()  # a sanitizer's, for one run
SOURCES = ["src/melodee/store/list.cpp", "tests/store/list_tests.cpp"]
INSTALLER_SOURCES = ["src/melodee/store/plugin_installer.cpp", "src/melodee/store/list.cpp", "tests/store/installer_tests.cpp"]
STORE_SOURCES = ["src/melodee/store/store.cpp", "src/melodee/store/plugin_installer.cpp", "src/melodee/store/list.cpp",
                 "src/melodee/net/https.cpp", "tests/store/store_tests.cpp"]
MAC = platform.system() == "Darwin"
LINK = ["-lz", "-framework", "Cocoa", "-framework", "IOKit", "-framework", "Security", "-framework", "Carbon"] if MAC \
    else ["-ldl", "-lrt"]


def find_openssl():
    """An openssl that verifies raw Ed25519 (pkeyutl -rawin), or None."""
    for candidate in (os.environ.get("MELODEE_OPENSSL"), shutil.which("openssl"), "/opt/homebrew/opt/openssl@3/bin/openssl"):
        if candidate and shutil.which(candidate):
            probe = subprocess.run([candidate, "pkeyutl", "-help"], capture_output=True, text=True)
            if "-rawin" in probe.stdout + probe.stderr:
                return candidate
    return None


def juce_objects():
    """JUCE's core, compiled once (a minute) and kept in build/store-host-*/."""
    CACHE.mkdir(parents=True, exist_ok=True)
    units = [("juce_core/juce_core.mm" if MAC else "juce_core/juce_core.cpp", ["c++"]),
             ("juce_core/juce_core_CompilationTime.cpp", ["c++"])] \
        + ([] if MAC else [("juce_core/juce_core_zlib.c", ["cc"])])
    objects = []
    for unit, compiler in units:
        out = CACHE / (Path(unit).stem + ".o")
        if not out.is_file():
            language = [] if unit.endswith(".mm") else ["-x", "c" if unit.endswith(".c") else "c++"]
            flags = [f for f in FLAGS if not (unit.endswith(".c") and f == "-std=c++17")]
            subprocess.run([*compiler, *flags, "-w", "-O2", *language, "-c", str(JUCE / unit), "-o", str(out)], check=True)
        objects.append(str(out))
    return objects


class ListTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.openssl = find_openssl()
        if not JUCE.is_dir():
            raise unittest.SkipTest("JUCE is not in build/deps")
        if not cls.openssl:
            raise unittest.SkipTest("no openssl with -rawin (OpenSSL 3): set MELODEE_OPENSSL")
        cls.work = Path(tempfile.mkdtemp(prefix="melodee-store-"))
        cls.addClassCleanup(shutil.rmtree, cls.work, True)
        cls.binary = cls.work / "list_tests"
        objects = juce_objects()
        subprocess.run(["c++", *FLAGS, *EXTRA, *[str(ROOT / s) for s in SOURCES], *objects, *LINK, "-o", str(cls.binary)], check=True)

    def openssl_run(self, *args, **kwargs):
        return subprocess.run([self.openssl, *args], check=True, capture_output=True, **kwargs)

    def fixtures(self):
        folder = self.work / "fixtures"
        folder.mkdir(exist_ok=True)
        shutil.copy(ROOT / "tests/store/plugins.json", folder / "plugins.json")
        # The signature is kept as hex: the repository holds no binary files (base/tools/check_private_files.py).
        (folder / "plugins.json.sig").write_bytes(bytes.fromhex((ROOT / "tests/store/plugins.json.sig.hex").read_text()))
        for name in ("key", "other-key"):
            make_key(self.openssl, folder, name)
        (folder / "message.json").write_bytes(b'{"format": 1, "serial": 5, "entries": []}\n')
        self.openssl_run("pkeyutl", "-sign", "-inkey", str(folder / "key.private.pem"), "-rawin",
                         "-in", str(folder / "message.json"), "-out", str(folder / "message.sig"))
        return folder

    def test_list_and_signature(self):
        run = self.work / "run"
        run.mkdir()
        env = dict(os.environ, MELODEE_OPENSSL=self.openssl)
        done = subprocess.run([str(self.binary), str(self.fixtures()), str(run)], capture_output=True, text=True, env=env, timeout=600)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("all checks passed", done.stdout)
        self.assertEqual(list(run.iterdir()), [], "openssl's folder is removed")


def installer_zips(folder):
    """The zips installer_tests.cpp installs: two versions of the plug-in Good, panels, and ones to refuse."""
    def make(name, entries):
        with zipfile.ZipFile(folder / (name + ".zip"), "w", zipfile.ZIP_DEFLATED) as z:
            for entry, data in entries:
                z.writestr(entry, data)

    def version(v, top="Good/"):
        return [(top + "lib/good.so", "library " + v), (top + "plugin.json", v), (top + f"only-{v}.txt", v),
                (top + "Modules/factory.mmod", "factory " + v), (top + "SysEx/", "")]

    def link(name, to):
        info = zipfile.ZipInfo(name)
        info.create_system = 3
        info.external_attr = 0o120777 << 16
        return info, to

    two = version("two")
    make("one", version("one") + [("__MACOSX/Good/._plugin.json", "mac"), ("Good/._plugin.json", "mac"), ("Good/.DS_Store", "mac")])
    make("two", two)
    make("flat", version("one", top=""))
    for v in ("one", "two"):
        make("panels-" + v, [("Good Panel/", ""), ("Good Panel/screen.json", "panel " + v), (f"Good Panel/{v}.txt", v),
                             ("Other Panel/screen.json", "other")])
    make("panel-dotdot", [("Good Panel/screen.json", "bad"), ("Good Panel/../../out.txt", "out")])
    # The bad entry last: nothing may have been written before it is seen.
    make("dotdot", two + [("Good/../../../../out.txt", "out")])
    make("absolute", two + [("/out.txt", "out")])
    make("link", two + [link("Good/link", "lib/good.so")])
    make("colon", two + [("Good/a:b.txt", "x")])
    make("backslash", two + [("Good/a\\b.txt", "x")])
    make("trailing-dot", two + [("Good/a./b.txt", "x")])
    make("no-library", two[1:])
    make("other-library", [("Good/lib/good.so", "library six")] + two[1:])
    make("other-folder", version("two", top="Bad/"))
    make("twice", two + [("Good/PLUGIN.json", "x")])
    make("file-and-folder", two + [("Good/plugin.json/x", "x")])
    make("big", [("Good/lib/big.bin", bytes(128 << 20))] + two)
    make("extra-folder", two + [("Good/extra/x.txt", "x")])
    make("reserved", two + [("Good/.melodee-files", "x")])
    # A file larger than the directory says: 8 bytes, stated as 1.
    make("oversize", two + [("Good/data.txt", "12345678")])
    data = bytearray((folder / "oversize.zip").read_bytes())
    last = data.rindex(b"PK\x01\x02")
    data[last + 24:last + 28] = (1).to_bytes(4, "little")
    (folder / "oversize.zip").write_bytes(data)
    (folder / "garbage.zip").write_bytes(b"no zip at all" * 100)
    # An entry's data damaged, the directory whole.
    make("damaged", [("Good/data.txt", os.urandom(50000).hex())] + two)
    data = bytearray((folder / "damaged.zip").read_bytes())
    data[1000:40000] = bytes(39000)
    (folder / "damaged.zip").write_bytes(data)


class InstallerTests(unittest.TestCase):
    def test_installer(self):
        if not JUCE.is_dir():
            self.skipTest("JUCE is not in build/deps")
        work = Path(tempfile.mkdtemp(prefix="melodee-store-"))
        self.addCleanup(shutil.rmtree, work, True)
        binary, zips, cards = work / "installer_tests", work / "zips", work / "cards"
        zips.mkdir()
        cards.mkdir()
        installer_zips(zips)
        subprocess.run(["c++", *FLAGS, *EXTRA, *[str(ROOT / s) for s in INSTALLER_SOURCES], *juce_objects(), *LINK, "-o", str(binary)], check=True)
        done = subprocess.run([str(binary), str(zips), str(cards)], capture_output=True, text=True, timeout=600)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("all checks passed", done.stdout)


def make_key(openssl, folder, name):
    """An Ed25519 key pair in `folder`: <name>.private.pem, and its public key as <name>.pem."""
    private = folder / (name + ".private.pem")
    subprocess.run([openssl, "genpkey", "-algorithm", "ed25519", "-out", str(private)], check=True, capture_output=True)
    subprocess.run([openssl, "pkey", "-in", str(private), "-pubout", "-out", str(folder / (name + ".pem"))], check=True, capture_output=True)
    return private


def sign(openssl, private, path):
    """`path`'s signature, beside it."""
    subprocess.run([openssl, "pkeyutl", "-sign", "-inkey", str(private), "-rawin", "-in", str(path), "-out", str(path) + ".sig"],
                   check=True, capture_output=True)


def store_lists(openssl, private, lists, served):
    """The zips the stand-in GitHub serves, in `served`, and in `lists` the lists naming them, signed: one (serial 1),
    two (serial 2: Good is 2.0.0), replaced (serial 3: what is served is not what it names), no-panels (serial 4: it
    names no panels' zip), format (a newer format), bad (serial 9, another list's signature)."""
    def make(name, files):
        with zipfile.ZipFile(served / name, "w", zipfile.ZIP_STORED) as z:
            for path, data in files:
                z.writestr(path, data)

    big = base64.b64encode(os.urandom(600 << 10)).decode()
    make("good-1.zip", [("Good/good.so", "library one"), ("Good/plugin.json", "1")])
    make("good-2.zip", [("Good/good.so", "library two"), ("Good/plugin.json", "2")])
    make("echo.zip", [("Echo/echo.so", "echo one")])
    for id in ("chain", "link", "self", "ring-a", "ring-b"):
        make(id + ".zip", [(f"{id.title()}/{id}.so", id)])
    make("big.zip", [("Big/big.so", "big"), ("Big/data", big)])
    make("roomy.zip", [("Roomy/roomy.so", "roomy")])
    make("panels.zip", [("Echo Panel/screen.json", "echo panel")])

    def entry(id, library, url=None, folder=None, **more):
        name = id.title()
        folder = folder or name
        path = served / (url or id + ".zip")
        data = path.read_bytes() if path.is_file() else b"missing"
        out = {"id": id, "name": name, "about": "A synth", "author": "Tests", "type": "instrument", "group": "", "version": "1.0.0",
               "licence": "MIT", "url": "https://github.com/" + path.name, "sha256": hashlib.sha256(data).hexdigest(),
               "size": len(data), "card": 1000, "folder": folder, "keep": [], "needs": "", "panel": "",
               "library": {"path": f"{folder}/{id}.so", "size": len(library), "sha256": hashlib.sha256(library.encode()).hexdigest()}}
        out.update(more)
        return out

    def entries(good):
        version = {"good-1.zip": ("library one", "1.0.0"), "good-2.zip": ("library two", "2.0.0")}[good]
        return [entry("good", version[0], url=good, version=version[1], needs="A MIDI keyboard"),
                entry("echo", "echo one", folder="Group/Echo", type="effect", group="Group", panel="Echo Panel"),
                entry("chain", "chain", needs="good, some text"), entry("link", "link", needs="good"),
                entry("self", "self", needs="self"), entry("ring-a", "ring-a", needs="ring-b"), entry("ring-b", "ring-b", needs="ring-a"),
                entry("big", "big"), entry("roomy", "roomy", card=20 << 20),
                entry("missing", "missing")]

    panels = (served / "panels.zip").read_bytes()

    def write(name, serial, listed, format=1, **more):
        text = json.dumps({"format": format, "serial": serial, "entries": listed, "panels": {
            "url": "https://github.com/panels.zip", "sha256": hashlib.sha256(panels).hexdigest(), "size": len(panels)}, **more}, indent=1)
        (lists / (name + ".json")).write_text(text)
        sign(openssl, private, lists / (name + ".json"))

    write("one", 1, entries("good-1.zip"))
    write("two", 2, entries("good-2.zip"))
    replaced = entries("good-2.zip")
    replaced[0]["sha256"] = "0" * 64
    replaced[1]["size"] += 1
    next(e for e in replaced if e["id"] == "big")["size"] -= 1
    write("replaced", 3, replaced)
    write("no-panels", 4, entries("good-2.zip"), panels={})
    write("format", 9, entries("good-1.zip"), format=2)
    write("bad", 9, entries("good-2.zip"))
    shutil.copy(lists / "one.json.sig", lists / "bad.json.sig")


def shop_lists(openssl, private, lists, served):
    """The lists --melodee-store reads, signed, in `lists`: shop-1, shop-2 (serial 2, Melodee Poly 1.1.0), shop-3 (none of
    GreasyCratez's), shop-4 (all of shop-2), shop-5 (no Melodee PD) and shop-6 (all of shop-2 again), and their zips in `served`: plug-ins in each shape the real list has, named as there. served/by-hand: Melodee Chip's files."""
    # The start of an aarch64 library, which is all the picker reads of one; nothing here can be opened.
    elf = b"\x7fELF\2\1\1" + bytes(9) + (3).to_bytes(2, "little") + (183).to_bytes(2, "little") + bytes(44)

    libraries = {"Melodee Poly": "melodee_poly.so", "Melodee PD": "melodee_pd.so", "Melodee Chip": "melodee_chip.so", "MPC Plaits": "plaits.so"}

    def mpc(name, instrument, library):
        return json.dumps({"name": name, "isInstrument": instrument, "file64": library})

    def add(id, name, about, type, folder, library, files, version="1.0.0", group="", author="Ellic Studio", keep=(), panel=""):
        data = elf + (id + version).encode()
        file = f"{id}-{version}.zip"
        with zipfile.ZipFile(served / file, "w", zipfile.ZIP_STORED) as z:
            top = folder.rsplit("/", 1)[-1]
            z.writestr(f"{top}/{library}", data)
            for path, text in files:
                z.writestr(f"{top}/{path}", text)
            z.writestr(f"{top}/about.bin", os.urandom(600 << 10))  # a download to be seen
        zipped = (served / file).read_bytes()
        return {"id": id, "name": name, "about": about, "author": author, "type": type, "group": group, "version": version, "licence": "MIT",
                "url": "https://github.com/" + file, "sha256": hashlib.sha256(zipped).hexdigest(), "size": len(zipped), "card": len(zipped),
                "folder": folder, "keep": list(keep), "needs": "", "panel": panel,
                "library": {"path": f"{folder}/{library}", "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}}

    def instrument(id, name, about, maker="Ellic Studio", **more):
        return add(id, name, about, "instrument", f"{maker} - VST - {name}", libraries[name], [("plugin.json", mpc(name, True, libraries[name]))], author=maker, **more)

    poly = instrument("melodee-poly", "Melodee Poly", "Polysynth")
    chip = instrument("melodee-chip", "Melodee Chip", "Chip synth")
    rest = [instrument("melodee-pd", "Melodee PD", "Phase distortion synth"), chip,
            add("melodee-modules", "Melodee Modules", "Synth modules", "instrument", "Melodee Modules", "Melodee Modules.clap",
                [("Modules/factory.mmod", "factory"), ("SysEx/", "")], keep=("Modules", "SysEx")),
            instrument("mpc-plaits", "MPC Plaits", "Macro oscillator", maker="poloq"),
            add("neural-amp-modeler", "Neural Amp Modeler", "Guitar amps", "effect", "Neural Amp Modeler",
                "NeuralAmpModeler.vst3/Contents/aarch64-linux/NeuralAmpModeler.so", [], author="Steven Atkinson")]
    for name in ("Backspinz", "Bathhouse", "Bugz"):
        rest.append(add(name.lower(), name, "Effect", "effect", f"GreasyCratez/GreasyCratez - VST - {name}", "VST/plugin.so",
                        [("plugin.json", mpc(name, False, "VST/plugin.so"))], group="GreasyCratez", author="GreasyCratez", panel=name + " Panel"))
    with zipfile.ZipFile(served / "shop-panels.zip", "w", zipfile.ZIP_STORED) as z:
        for name in ("Backspinz", "Bathhouse", "Bugz"):
            z.writestr(f"{name} Panel/screen.json", "{}")
    panels = (served / "shop-panels.zip").read_bytes()
    hand = served / "by-hand"
    hand.mkdir()
    with zipfile.ZipFile(served / "melodee-chip-1.0.0.zip") as z:
        for file in ("plugin.json", "melodee_chip.so"):
            (hand / file).write_bytes(z.read(f"{chip['folder']}/{file}"))

    def write(name, serial, listed):
        (lists / (name + ".json")).write_text(json.dumps({"format": 1, "serial": serial, "entries": listed, "panels": {
            "url": "https://github.com/shop-panels.zip", "sha256": hashlib.sha256(panels).hexdigest(), "size": len(panels)}}, indent=1))
        sign(openssl, private, lists / (name + ".json"))

    write("shop-1", 1, [poly, *rest])
    newer = [instrument("melodee-poly", "Melodee Poly", "Polysynth", version="1.1.0"), *rest]
    write("shop-2", 2, newer)
    write("shop-3", 3, [e for e in newer if not e["group"]])
    write("shop-4", 4, newer)
    write("shop-5", 5, [e for e in newer if e["id"] != "melodee-pd"])
    write("shop-6", 6, newer)


class ListHandler(catalog_server.Handler):
    """The stand-in's pages, and /torn/plugins.json and .sig: the served list, its signature another's the first time, as
    one fetched while the two are replaced is; and /zips/<file>: the served file, slowly while the control says zips=slow."""

    def answer(self, site, path, query):
        if path.startswith("/torn/"):
            file = (site.archives / path.rsplit("/", 1)[1]).read_bytes()
            with site.lock:
                first = sum(1 for r in site.log if r["path"] == "/torn/plugins.json.sig") == 1
            return self.send(200, bytes(64) if path.endswith(".sig") and first else file)
        if path.startswith("/zips/"):
            with site.lock:
                kind = "/slow/" if site.control.get("zips") == "slow" else "/files/"
            path = kind + path[len("/zips/"):]
        return super().answer(site, path, query)


class StoreTests(unittest.TestCase):
    def test_store(self):
        openssl = find_openssl()
        if not JUCE.is_dir():
            self.skipTest("JUCE is not in build/deps")
        if not openssl:
            self.skipTest("no openssl with -rawin (OpenSSL 3): set MELODEE_OPENSSL")
        work = Path(tempfile.mkdtemp(prefix="melodee-store-"))
        self.addCleanup(shutil.rmtree, work, True)
        for name in ("lists", "served", "keys", "cards"):
            (work / name).mkdir()
        store_lists(openssl, make_key(openssl, work / "keys", "key"), work / "lists", work / "served")
        binary = work / "store_tests"
        subprocess.run(["c++", *FLAGS, *EXTRA, *[str(ROOT / s) for s in STORE_SOURCES], *juce_objects(), *LINK, "-o", str(binary)], check=True)
        server = catalog_server.CatalogServer(work / "served", work / "keys")
        for each in server.servers:
            each.RequestHandlerClass = ListHandler
        server.start()
        self.addCleanup(server.stop)
        counted = work / "openssl"  # the same, each run a line in openssl.runs
        counted.write_text(f'#!/bin/sh\necho run >> "{work}/openssl.runs"\nexec "{openssl}" "$@"\n')
        counted.chmod(0o755)
        env = dict(os.environ, MELODEE_OPENSSL=str(counted), MELODEE_TEST_OPENSSL_RUNS=str(work / "openssl.runs"), **server.environment())
        if MAC:
            env.setdefault("MELODEE_CURL", "/usr/lib/libcurl.4.dylib")
        done = subprocess.run([str(binary), str(work / "lists"), str(work / "served"), str(work / "keys/key.pem"), str(work / "cards")],
                              capture_output=True, text=True, env=env, timeout=600)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("all checks passed", done.stdout)


# build/melodee is aarch64 Linux's; another build of it, as one made for the Mac, is named by $MELODEE_BINARY.
BINARY = Path(os.environ.get("MELODEE_BINARY") or ROOT / "build/melodee")


class GetMoreTests(unittest.TestCase):
    @unittest.skipUnless(BINARY.is_file() and ("MELODEE_BINARY" in os.environ or platform.system() == "Linux"), "needs make's build/melodee, on Linux")
    def test_get_more(self):
        """The Get more row ending the main Plugins list, and where there is none; the instruments, the effects and the
        GreasyCratez folder; installs beside Schwung's; LOAD for each shape of plug-in; a missing panel; an update; REMOVE;
        another list while the page is open; the card pulled; offline; Schwung's own list as it was."""
        openssl = find_openssl()
        if not openssl:
            self.skipTest("no openssl with -rawin (OpenSSL 3): set MELODEE_OPENSSL")
        work = Path(tempfile.mkdtemp(prefix="melodee-store-"))
        self.addCleanup(shutil.rmtree, work, True)
        for name in ("lists", "served", "keys", "home"):
            (work / name).mkdir()
        shop_lists(openssl, make_key(openssl, work / "keys", "key"), work / "lists", work / "served")
        make_archives(work / "served")  # Schwung's modules, for its manager beside the store
        server = catalog_server.CatalogServer(work / "served", work / "keys")
        for each in server.servers:
            each.RequestHandlerClass = ListHandler
        server.start()
        self.addCleanup(server.stop)
        env = dict(os.environ, **server.environment(), MELODEE_OPENSSL=openssl, HOME=str(work / "home"),
                   MELODEE_STORE_LIST=f"{server.secure}/files/plugins.json", MELODEE_STORE_GITHUB=f"{server.secure}/zips")
        if MAC:
            env.setdefault("MELODEE_CURL", "/usr/lib/libcurl.4.dylib")
        done = subprocess.run([str(BINARY), "--melodee-store", str(work / "card-work"), str(work / "lists"), str(work / "served"), str(work / "keys/key.pem")],
                              cwd=work, capture_output=True, text=True, env=env, timeout=900)
        print(done.stdout.splitlines()[-1] if done.stdout else "", flush=True)
        self.assertEqual(done.returncode, 0, done.stdout[-6000:] + done.stderr[-3000:])
        self.assertRegex(done.stdout, r"STORE (\d+) of \1 checks passed")


if __name__ == "__main__":
    unittest.main()
