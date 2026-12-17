# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Ellic Studio's plug-in list: reading it and checking its signature (src/melodee/store/list.h), by
tests/store/list_tests.cpp against the site's own list (tests/store/plugins.json and .sig, a copy of the site's
src/data/plugin-list/) and a key made here. Built with the host's c++ against JUCE's core (compiled once into
build/store-host/), so it runs on the Mac and on Linux without the device's objects or Docker.

The signature checks need an openssl with -rawin (OpenSSL 3): $MELODEE_OPENSSL, else the first of `openssl` and
Homebrew's openssl@3 that has it. macOS's own is LibreSSL and has not."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JUCE = ROOT / "build/deps/JUCE/modules"
CACHE = ROOT / "build/store-host"
DEFINES = ["-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1", "-DJUCE_USE_CURL=0",
           "-DJUCE_WEB_BROWSER=0", "-DNDEBUG"]
FLAGS = ["-std=c++17", "-O1", "-pthread", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src"), "-I" + str(JUCE), *DEFINES]
SOURCES = ["src/melodee/store/list.cpp", "tests/store/list_tests.cpp"]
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
    """JUCE's core, compiled once (a minute) and kept in build/store-host/."""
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
        subprocess.run(["c++", *FLAGS, *[str(ROOT / s) for s in SOURCES], *objects, *LINK, "-o", str(cls.binary)], check=True)

    def openssl_run(self, *args, **kwargs):
        return subprocess.run([self.openssl, *args], check=True, capture_output=True, **kwargs)

    def fixtures(self):
        folder = self.work / "fixtures"
        folder.mkdir(exist_ok=True)
        for name in ("plugins.json", "plugins.json.sig"):
            shutil.copy(ROOT / "tests/store" / name, folder / name)
        for name in ("key", "other-key"):
            private = folder / (name + ".private.pem")
            self.openssl_run("genpkey", "-algorithm", "ed25519", "-out", str(private))
            public = self.openssl_run("pkey", "-in", str(private), "-pubout").stdout
            (folder / (name + ".pem")).write_bytes(public)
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


if __name__ == "__main__":
    unittest.main()
