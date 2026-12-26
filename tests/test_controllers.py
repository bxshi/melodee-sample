# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""External MIDI controller host tests: claim ledger, YAML maps, and native C ABI (.so) loader."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ControllerTests(unittest.TestCase):
    def test_ledger_yaml_host_and_native_abi(self):
        cxx = os.environ.get("CXX", "c++")
        flags = [
            "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
            "-I" + str(ROOT / "src"),
            "-I" + str(ROOT / "core/src"),
            "-I" + str(ROOT / "base/src"),
        ]
        with tempfile.TemporaryDirectory() as temp:
            tmp = Path(temp)
            good_so = tmp / "good_fixture.so"
            bad_so = tmp / "bad_fixture.so"
            null_create_so = tmp / "null_create_fixture.so"
            binary = tmp / "controllers"

            subprocess.run([cxx, *flags, "-shared", "-fPIC",
                            str(ROOT / "tests/controller_fixture.cpp"), "-o", str(good_so)], check=True)
            subprocess.run([cxx, *flags, "-shared", "-fPIC", "-DBAD_ABI_FIXTURE",
                            str(ROOT / "tests/controller_fixture.cpp"), "-o", str(bad_so)], check=True)
            subprocess.run([cxx, *flags, "-shared", "-fPIC", "-DNULL_CREATE_FIXTURE",
                            str(ROOT / "tests/controller_fixture.cpp"), "-o", str(null_create_so)], check=True)
            subprocess.run([cxx, *flags,
                            str(ROOT / "tests/controllers.cpp"),
                            str(ROOT / "src/melodee/controllers/controller_yaml.cpp"),
                            str(ROOT / "src/melodee/controllers/controller_host.cpp"),
                            "-ldl", "-pthread", "-o", str(binary)], check=True)

            result = subprocess.run([str(binary), str(tmp), str(good_so), str(bad_so), str(null_create_so)],
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr[-3000:])
            self.assertIn("controllers ok", result.stdout)


if __name__ == "__main__":
    unittest.main()
