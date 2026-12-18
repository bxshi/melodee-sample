# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Melodee's tests that need its shell (the core's own are core/tests), built for the host."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from sources import source  # noqa: E402
SOURCES = ["src/melodee/engine/engine_info.cpp", "src/melodee/engine/engine_host.cpp", "src/melodee/engine/channel_strip.cpp", "src/melodee/engine/looper.cpp",
           "src/melodee/shell/bindings.cpp", "src/melodee/shell/spectrum_view.cpp", "src/melodee/shell/loop_sheet.cpp", "src/melodee/engine/effects.cpp", "src/melodee/engine/effects_extra.cpp", "src/melodee/engine/master_comp.cpp", "src/melodee/engine/effect_info.cpp", "src/melodee/engine/macros.cpp",
           "src/melodee/engine/sampler.cpp", "src/melodee/engine/sample_data.cpp", "src/melodee/engine/onsets.cpp", "src/melodee/engine/auto_chop.cpp", "src/melodee/engine/root_find.cpp", "src/melodee/engine/sfz.cpp", "src/melodee/engine/keygroup.cpp", "src/melodee/engine/exs.cpp", "src/melodee/engine/sf2.cpp", "src/melodee/engine/dspreset.cpp", "src/melodee/engine/stream_pager.cpp", "src/melodee/engine/render_pool.cpp", "src/melodee/shell/sample_cache.cpp",
           "src/melodee/model/project.cpp", "src/melodee/model/project_file.cpp", "src/melodee/model/kit_effects.cpp", "src/melodee/model/pattern.cpp", "src/melodee/model/note_edits.cpp", "src/melodee/model/note_fx.cpp", "src/melodee/model/smf.cpp", "src/melodee/model/generators.cpp", "src/melodee/engine/note_fx.cpp", "src/melodee/engine/punch.cpp", "src/melodee/engine/print_render.cpp", "src/melodee/engine/print_player.cpp", "src/melodee/engine/audio_player.cpp", "src/melodee/model/print.cpp", "src/melodee/engine/punch_mpc.cpp", "src/melodee/engine/pad_fx_info.cpp", "src/melodee/engine/flex_shapes.cpp", "src/melodee/engine/stock_pad.cpp", "src/melodee/engine/stock_comp.cpp", "src/melodee/engine/stock_vibrato.cpp", "src/melodee/engine/stock_pad_fx.cpp", "src/melodee/engine/stock_air.cpp", "src/melodee/engine/stock_spring_ir.cpp", "src/melodee/engine/stock_akai.cpp", "src/melodee/engine/stock_flavour.cpp", "src/melodee/engine/stock_granulator.cpp", "src/melodee/engine/stock_knob_fx.cpp", "src/melodee/shell/mpc_effect_state.cpp", "src/melodee/shell/stock_vst2.cpp", "src/melodee/shell/xpj_document.cpp", "src/melodee/model/sound_file.cpp",
           "src/melodee/shell/page_stack.cpp", "src/melodee/shell/button_jobs.cpp", "src/melodee/shell/roll.cpp",
           "src/melodee/shell/shift_pad_jobs.cpp", "src/melodee/shell/fader_job.cpp", "src/melodee/shell/midi_route.cpp", "src/melodee/shell/mtc_in.cpp",
           "src/melodee/shell/undo_scope.cpp", "src/melodee/shell/note_fx_jobs.cpp", "src/melodee/shell/project_kits.cpp", "src/melodee/shell/card_access.cpp", "src/melodee/shell/t9.cpp",
           "src/melodee/shell/pad_lights.cpp", "src/melodee/plugin/nam.cpp", "src/melodee/shell/xpm_write.cpp", "src/melodee/engine/loop_find.cpp",
           "src/melodee/engine/auto_probe.cpp", "src/melodee/engine/release_fit.cpp", "src/melodee/engine/external_notes.cpp",
           "src/melodee/shell/stock_settings.cpp"]


# The stock app's code as ported (core/core.mk's CORE_STOCK_SOURCES), built with CORE_STOCK_FLAGS as the products build it.
STOCK_FLAGS = ["-ffp-contract=off"]


def stock(name):
    return "/engine/stock_" in name or name.endswith("/engine/flex_shapes.cpp")


class MelodeeTests(unittest.TestCase):
    def test_layouts_bindings_engine_and_sequencer(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "melodee"
            compile = [os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                       "-I" + str(ROOT / "src"), "-I" + str(ROOT / "core/src"), "-I" + str(ROOT / "base/src"),
                       "-I" + str(ROOT / "sdk/sample-plugin-sdk/include"), "-I" + str(ROOT / "sdk/sample-plugin-sdk/host/include")]
            # Each source to an object of its own, as many at once as there are cores, then one link.
            units = [(str(ROOT / "tests/melodee.cpp"), [])] + [(source(s), STOCK_FLAGS if stock(s) else []) for s in SOURCES]
            objects = [str(Path(temp) / (str(i) + "_" + Path(unit).stem + ".o")) for i, (unit, _) in enumerate(units)]
            with ThreadPoolExecutor(os.cpu_count() or 2) as pool:
                list(pool.map(lambda job: subprocess.run([*compile, *job[0][1], "-c", job[0][0], "-o", job[1]], check=True),
                              zip(units, objects)))
            subprocess.run([*compile, *objects, "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("melodee ok", result.stdout)


if __name__ == "__main__":
    unittest.main()
