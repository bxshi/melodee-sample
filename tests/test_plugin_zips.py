# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Where a plug-in zip's folders go (tests/plugin_zips.cpp), linked with the objects make built: aarch64 Linux
(./build.sh)."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from test_plugin_hosts import FLAGS, OBJ, OBJECTS  # noqa: E402


@unittest.skipUnless(platform.system() == "Linux" and platform.machine() == "aarch64"
                     and all((OBJ / o).is_file() for o in OBJECTS), "needs make's aarch64 objects")
class PluginZipTests(unittest.TestCase):
    def test_each_folder_goes_to_its_place(self):
        with tempfile.TemporaryDirectory() as temp:
            binary, card = Path(temp) / "plugin_zips", Path(temp) / "card"
            card.mkdir()
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, str(ROOT / "tests/plugin_zips.cpp"),
                            *[str(OBJ / o) for o in OBJECTS], "-ldl", "-pthread", "-lrt", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(card)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("plugin zips ok", result.stdout)


if __name__ == "__main__":
    unittest.main()
