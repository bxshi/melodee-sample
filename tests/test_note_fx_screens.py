# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The built-in MIDI FX's own screens (tests/note_fx_screens.cpp), linked with the objects make built. Runs where those
are: aarch64 Linux (./build.sh)."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

from test_plugin_hosts import FLAGS, OBJ, ROOT

OWN = ["melodee/note_fx_screens/" + name for name in ("screens.o", "strum_screen.o", "echo_screen.o", "scale_screen.o", "random_screen.o")]
OBJECTS = [*OWN, "melodee/ui/paint.o", "melodee/ui/font_data.o", "melodee/model/note_fx.o", "melodee/engine/effect_info.o",
           "juce_core.o", "juce_core_CompilationTime.o", "juce_core_zlib.o", "juce_events.o", "juce_graphics.o"]


@unittest.skipUnless(platform.system() == "Linux" and platform.machine() == "aarch64" and all((OBJ / o).is_file() for o in OBJECTS),
                     "needs make's aarch64 objects")
@unittest.skipUnless(shutil.which("pkg-config"), "needs pkg-config")
class NoteFxScreenTests(unittest.TestCase):
    def test_screens(self):
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp) / "note_fx_screens"
            parts = sorted(str(p) for p in OBJ.glob("juce_graphics_*.o"))  # its image and text libraries
            libraries = subprocess.run(["pkg-config", "--libs", "freetype2", "fontconfig"], capture_output=True, text=True, check=True).stdout.split()
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, str(ROOT / "tests/note_fx_screens.cpp"), *[str(OBJ / o) for o in OBJECTS], *parts,
                            *libraries, "-ldl", "-pthread", "-lrt", "-o", str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("note fx screens ok", result.stdout)


if __name__ == "__main__":
    unittest.main()
