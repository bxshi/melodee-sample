# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The note program (tools/notes/notes_engine.cpp) with its real model, on plucked strings made here. Built for the host:
on Linux with the runtime the release ships, elsewhere with one unpacked at build/deps/onnxruntime-host."""
from array import array
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/notes"))
import build as notes_build  # noqa: E402

RUNTIME = ROOT / ("build/deps/onnxruntime" if sys.platform == "linux" else "build/deps/onnxruntime-host")
MODEL = ROOT / "build/deps/notes-model/guitar.onnx"
PIANO = ROOT / "build/deps/notes-model/piano.onnx"
RATE = 16000


def pluck(sound, key, at, seconds=1.2, level=0.15):
    hz = 440 * 2 ** ((key - 69) / 12)
    for n in range(int(seconds * RATE)):
        t = n / RATE
        sound[int(at * RATE) + n] += sum(level / h * math.exp(-(2 + h) * t) * math.sin(2 * math.pi * hz * h * t) for h in range(1, 9) if hz * h < 7000)


@unittest.skipUnless((RUNTIME / "include").is_dir() and MODEL.is_file(), "the note program's runtime or model is not there")
class NotesEngineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.folder = Path(cls.temp.name)
        notes_build.program(cls.folder, RUNTIME)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_on(self, sound, model=MODEL, cores="2"):
        path = self.folder / "sound.f32"
        path.write_bytes(array("f", sound).tobytes())
        return subprocess.run([str(self.folder / "melodee-notes"), str(model), str(path), cores], capture_output=True, text=True, timeout=120)

    def starts(self, result):
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(lines[-1], "done")
        self.assertIn("progress 100", lines)
        return [(float(s), int(k), float(v)) for word, s, k, v in (line.split() for line in lines if line.startswith("start "))]

    def test_chords_are_heard_where_they_are_struck(self):
        sound = [0.0] * (7 * RATE) # two sections
        chords = [(0.0, (40, 47, 52)), (2.0, (45, 52, 57)), (4.3, (43, 50, 59))] # the last where the sections are joined
        for at, keys in chords:
            for key in keys:
                pluck(sound, key, at)
        heard = self.starts(self.run_on(sound))
        wanted = {(round(at, 1), key) for at, keys in chords for key in keys}
        sure = [(s, k) for s, k, v in heard if v >= 1]
        there = [(s, k) for s, k, v in heard if v >= 0.5] # faint or not: the 8-bit sums differ a little by processor
        for at, key in wanted:
            self.assertEqual(sum(k == key and abs(s - at) < 0.03 for s, k in there), 1, (at, key, heard))
        for start, key in sure: # made-up strings ring so evenly that a partial can pass for a key of its own: no other extra
            self.assertTrue(any(key - k in (0, 12, 19, 24) and abs(start - at) < 0.03 for at, k in wanted), (start, key, heard))

    @unittest.skipUnless(PIANO.is_file(), "no piano network")
    def test_the_piano_network_hears_its_lowest_and_highest_octaves(self):
        sound = [0.0] * (4 * RATE)
        struck = [(0.5, 28), (1.5, 60), (2.5, 98)]
        for at, key in struck:
            pluck(sound, key, at)
        heard = self.starts(self.run_on(sound, PIANO))
        for at, key in struck:
            self.assertEqual(sum(k == key and abs(s - at) < 0.04 for s, k, v in heard if v >= 0.5), 1, (at, key, heard))

    def test_silence_has_no_notes(self):
        self.assertEqual(self.starts(self.run_on([0.0] * (2 * RATE))), [])
        if PIANO.is_file():
            self.assertEqual(self.starts(self.run_on([0.0] * (2 * RATE), PIANO)), [])
        self.assertEqual(self.starts(self.run_on([0.0] * 10)), [])

    def test_what_cannot_be_read_is_an_error(self):
        for model, sound in ((self.folder / "none.onnx", [0.0] * RATE), (Path(__file__), [0.0] * RATE), (MODEL, [])):
            result = self.run_on(sound, model)
            self.assertEqual(result.returncode, 1)
            self.assertEqual(len(result.stderr.strip().splitlines()), 1, result.stderr)
            self.assertNotIn("start ", result.stdout)
            self.assertNotIn("done", result.stdout)


if __name__ == "__main__":
    unittest.main()
