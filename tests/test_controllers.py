# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""QuickJS external MIDI controller plugin host (src/melodee/controllers/controller_host.*):
built for the host against QuickJS 2025-04-26 and run through core unit tests, settings/panel checks,
and a self-contained multi-port control surface test."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
QUICKJS = ROOT / "build/deps/quickjs"
QUICKJS_C = ["quickjs.c", "dtoa.c", "libregexp.c", "libunicode.c", "cutils.c"]


class ControllerHostTests(unittest.TestCase):
    def test_controller_host(self):
        self.assertTrue((QUICKJS / "quickjs.c").is_file(),
                        f"QuickJS not found in {QUICKJS}; run src/melodee/dependencies.py prepare_quickjs")
        cc = os.environ.get("CC", "cc")
        cxx = os.environ.get("CXX", "c++")
        with tempfile.TemporaryDirectory() as temp:
            tmp = Path(temp)
            qjs_objs = []
            qjs_flags = [
                "-O2", "-funsigned-char", "-fwrapv", "-D_GNU_SOURCE",
                '-DCONFIG_VERSION="2025-04-26"', "-DNDEBUG", "-w",
            ]
            for src in QUICKJS_C:
                obj = tmp / (src + ".o")
                subprocess.run([cc, *qjs_flags, "-c", str(QUICKJS / src), "-o", str(obj)], check=True)
                qjs_objs.append(str(obj))

            binary = tmp / "controllers_test"
            subprocess.run([
                cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                "-I" + str(ROOT / "src"),
                "-I" + str(ROOT / "core/src"),
                "-I" + str(ROOT / "base/src"),
                "-idirafter", str(QUICKJS),
                str(ROOT / "tests/controllers.cpp"),
                str(ROOT / "src/melodee/controllers/controller_host.cpp"),
                *qjs_objs,
                "-lm", "-pthread",
                "-o", str(binary),
            ], check=True)

            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            if result.stdout:
                print(result.stdout.strip(), flush=True)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertRegex(result.stdout, r"controllers: (\d+) of \1 checks passed")


if __name__ == "__main__":
    unittest.main()
