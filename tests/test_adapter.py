# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The state of a USB Ethernet adapter (src/melodee/net/adapter.h), built for the host and run over made-up /sys trees."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class AdapterTests(unittest.TestCase):
    def test_the_adapter_and_how_it_is_doing(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "adapter"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I" + str(ROOT / "src"), str(ROOT / "tests/adapter.cpp"),
                            str(ROOT / "src/melodee/net/adapter.cpp"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), temp], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
