# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The web page's PIN and sessions (src/melodee/net/page_access.h), built for the host."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PageAccessTests(unittest.TestCase):
    def test_the_pin_the_sessions_and_the_wait(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "page_access"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-I" + str(ROOT / "src"), str(ROOT / "tests/page_access.cpp"),
                            str(ROOT / "src/melodee/net/page_access.cpp"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
