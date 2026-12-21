# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Where a test finds a source: Melodee's own under src/, the engine, model
and files under core/src/ (ellic-core, the core/ submodule). And what tests
link: all the objects make built, and the touch link's sources."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Every object of the binary but main.cpp's (Makefile, TEST_ARCHIVE): the linker takes those a test needs.
ARCHIVE = ROOT / "build/melodee-objects.a"


def source(name):
    """`name` as src/melodee/..., wherever it lives now."""
    path = ROOT / name
    return str(path if path.exists() else ROOT / "core" / name)


def touch_sources():
    """src/melodee/touch and what it is built with apart from itself (no JUCE): for the tests and the demo, which are
    built without make's objects, on a Mac too."""
    names = ["src/melodee/shell/%s.cpp" % n for n in ("note_gesture", "mix_parts", "pad_parts", "clip_parts", "chop_edits")]
    names += ["core/src/melodee/model/%s.cpp" % n for n in ("pattern", "project")]
    names += ["core/src/melodee/engine/%s.cpp" % n for n in ("effect_info", "engine_info", "macros", "effects", "effects_extra")]
    return [str(ROOT / n) for n in names] + sorted(str(p) for p in (ROOT / "src/melodee/touch").glob("*.cpp"))
