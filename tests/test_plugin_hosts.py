# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Melodee's plug-in hosts against fixture plug-ins, linked with the objects
make built: the CLAP host (tests/clap_host.cpp), the VST2 host
(tests/vst2_host.cpp), JUCE's LV2 host as the rack uses it
(tests/lv2_host.cpp) and the rack with a plug-in in a MIDI FX slot
and a Schwung module from the card (tests/plugin_rack.cpp). Runs where
those objects are: aarch64 Linux (./build.sh)."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from test_melodee import SOURCES as MELODEE_SOURCES  # noqa: E402
from test_schwung_host import OBJECTS as SCHWUNG_HOST_OBJECTS  # noqa: E402
OBJ = ROOT / "build/obj"
OBJECTS = ["melodee/plugin/plugin_files.o", "juce_core.o", "juce_core_CompilationTime.o", "juce_core_zlib.o",
           "juce_events.o", "juce_audio_basics.o", "juce_audio_processors_headless.o",
           "juce_audio_processors_headless_lv2_libs.o"]
SCHWUNG_OBJECTS = [o for o in SCHWUNG_HOST_OBJECTS if o not in OBJECTS]
LV2_SDK = "build/deps/JUCE/modules/juce_audio_processors_headless/format_types/LV2_SDK"
INCLUDES = ["src", "core/src", "base/src", "build/deps/JUCE/modules", "build/deps/clap/include", "sdk/melodee-screen",
            "sdk/sample-plugin-sdk/include", "sdk/sample-plugin-sdk/host/include"]
DEFINES = ["-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1", "-DJUCE_USE_CURL=0",
           "-DJUCE_WEB_BROWSER=0", "-DNDEBUG", "-DJUCE_PLUGINHOST_VST3=1", "-DJUCE_PLUGINHOST_LV2=1"]
FLAGS = ["-std=c++17", "-O2", "-pthread", "-Wall", "-Wextra", "-Werror", *["-I" + str(ROOT / i) for i in INCLUDES],
         "-isystem", str(ROOT / LV2_SDK / "lv2"), *DEFINES]  # the LV2 headers as JUCE ships them: their warnings are not ours


def compile_and_run(test, temp, plugin, host_source, extra_objects, expected, libraries=()):
    cxx = os.environ.get("CXX", "g++")
    host = Path(temp) / "host"
    subprocess.run([cxx, *FLAGS, str(ROOT / host_source), *[str(OBJ / o) for o in extra_objects + OBJECTS],
                    *libraries, "-ldl", "-pthread", "-lrt", "-o", str(host)], check=True)
    result = subprocess.run([str(host), *map(str, plugin if isinstance(plugin, list) else [plugin])], capture_output=True, text=True, timeout=60,
                            env={**os.environ, "HOME": temp})
    test.assertEqual(result.returncode, 0, result.stderr)
    test.assertIn(expected, result.stdout)


class IdleGateTests(unittest.TestCase):
    def test_idle_gate(self):
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp) / "idle_gate"
            subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I" + str(ROOT / "src"), str(ROOT / "tests/idle_gate.cpp"), "-o", str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("idle ok", result.stdout)


@unittest.skipUnless(platform.system() == "Linux" and platform.machine() == "aarch64"
                     and all((OBJ / o).is_file() for o in OBJECTS + ["melodee/plugin/clap_instance.o"]),
                     "needs make's aarch64 objects")
class PluginHostTests(unittest.TestCase):
    def test_clap_host_against_fixture(self):
        with tempfile.TemporaryDirectory() as temp:
            plugin = Path(temp) / "Test.clap"
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-shared", "-fPIC",
                            str(ROOT / "tests/clap_fixture.cpp"), "-o", str(plugin)], check=True)
            compile_and_run(self, temp, plugin, "tests/clap_host.cpp", ["melodee/plugin/clap_instance.o"], "clap ok")

    @unittest.skipUnless(shutil.which("zig"), "needs zig")
    def test_clap_host_exits_after_a_static_runtime_plugin(self):
        """A CLAP with zig's static libc++ crashed the host at exit once dlclose unmapped it."""
        with tempfile.TemporaryDirectory() as temp:
            plugin = Path(temp) / "Test.clap"
            subprocess.run(["zig", "c++", "-target", "aarch64-linux-gnu.2.28", "-Wno-nullability-completeness",
                            "-std=c++20", "-O2", "-fPIC", "-DNDEBUG", "-shared",
                            "-I" + str(ROOT / "build/deps/clap/include"), "-I" + str(ROOT / "sdk/melodee-screen"),
                            str(ROOT / "tests/clap_fixture.cpp"), "-o", str(plugin)], check=True)
            compile_and_run(self, temp, plugin, "tests/clap_host.cpp", ["melodee/plugin/clap_instance.o"], "clap ok")

    def test_vst2_host_against_fixture(self):
        with tempfile.TemporaryDirectory() as temp:
            plugin = Path(temp) / "Test.so"
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-shared", "-fPIC",
                            str(ROOT / "tests/vst2_fixture.cpp"), "-o", str(plugin)], check=True)
            compile_and_run(self, temp, plugin, "tests/vst2_host.cpp",
                            ["melodee/plugin/vst2_instance.o", "melodee/plugin/vst2_bridge_instance.o"], "vst2 ok")

    def test_rack_with_a_midi_fx_plugin(self):
        # The engine, the rack and what they use: the objects of the host tests' sources, then the rack's own.
        rack = [s.replace("src/", "", 1).replace(".cpp", ".o") for s in MELODEE_SOURCES]
        rack += ["melodee/plugin/%s.o" % n for n in ("plugin_rack", "plugin_support", "plugin_skin", "companion_screen",
                                                     "clap_instance", "vst2_instance", "vst2_bridge_instance")]
        rack += ["sample_host/%s.o" % Path(s).stem for s in sorted((ROOT / "sdk/sample-plugin-sdk/host/src").glob("*.cpp"))]
        rack += sorted(o.name for o in OBJ.glob("juce_graphics*.o"))
        # Schwung's module host and the MPC's device, as the binary has them (tests/test_schwung_host.py).
        rack += [o for o in SCHWUNG_OBJECTS if o not in rack]
        libraries = subprocess.run(["pkg-config", "--libs", "freetype2", "fontconfig"], capture_output=True, text=True, check=True).stdout.split()
        libraries += ["-Wl,--export-dynamic-symbol=schwung_move_info", "-lm"]
        with tempfile.TemporaryDirectory() as temp:
            clap, folder, other = Path(temp) / "Test.clap", Path(temp) / "Notes", Path(temp) / "Test.other"
            folder.mkdir()
            other.touch()
            (Path(temp) / "Synth.other").touch()  # the same, as an instrument
            (folder / "plugin-meta.xml").write_text('<PLUGIN name="Test Notes" file="Notes.so" isInstrument="0"/>')
            for source, library in (("clap_fixture", clap), ("vst2_fixture", folder / "Notes.so")):
                subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-shared", "-fPIC",
                                str(ROOT / "tests" / (source + ".cpp")), "-o", str(library)], check=True)
            # The stand-in Schwung synth (tests/schwung/fake_module) and a new build of it, its square half as long.
            schwung = Path(temp) / "schwung"
            schwung.mkdir()
            synth = ROOT / "tests/schwung/fake_module"
            for flags, name in (([], "dsp.so"), (["-DFAKE_PERIOD=50"], "dsp-50.so")):
                subprocess.run([os.environ.get("CC", "cc"), "-O2", "-fPIC", "-shared", *flags, str(synth / "dsp.c"), "-o", str(schwung / name)], check=True)
            (schwung / "module.json").write_bytes((synth / "module.json").read_bytes())
            # A source late to sound (as Radio Garden connecting), and the stand-in effect with an echo a second later.
            subprocess.run([os.environ.get("CC", "cc"), "-O2", "-fPIC", "-shared", "-DFAKE_SOURCE", "-DFAKE_LATE_BLOCKS=400",
                            str(synth / "dsp.c"), "-o", str(schwung / "source-late.so")], check=True)
            subprocess.run([os.environ.get("CC", "cc"), "-O2", "-fPIC", "-shared", "-DFAKE_ECHO_FRAMES=44100",
                            str(ROOT / "tests/schwung/fake_fx/fake-fx.c"), "-o", str(schwung / "echo.so")], check=True)
            # The stand-in MIDI effect (tests/schwung/fake_midi_fx).
            arp = ROOT / "tests/schwung/fake_midi_fx"
            subprocess.run([os.environ.get("CC", "cc"), "-O2", "-fPIC", "-shared", str(arp / "midi_fx.c"), "-o", str(schwung / "midi_fx.so")], check=True)
            (schwung / "midi_fx.json").write_bytes((arp / "module.json").read_bytes())
            with mock.patch.dict(os.environ, MELODEE_PLUGIN_STAGE=temp + "/stage", MELODEE_PLUGIN_HOME=temp + "/home",
                                 MELODEE_SCHWUNG_RUN=temp + "/run"):
                compile_and_run(self, temp, [clap, folder, other, schwung], "tests/plugin_rack.cpp", rack, "rack ok", libraries)

    def test_screen_example(self):
        """The plug-in SDK's Screen Example (its IDs, sample.screen/1 and sampleScreen) builds with both entry points, and
        Melodee draws its page as Edit shows it."""
        example = ROOT / "sdk/sample-plugin-sdk/examples/screen-example"
        melodee = ROOT / "build/melodee"
        with tempfile.TemporaryDirectory() as temp:
            library = Path(temp) / "screen-example.so"
            subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O2", "-fPIC", "-shared", "-fvisibility=hidden",
                            "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "sdk/sample-plugin-sdk/include"), "-I" + str(ROOT / "build/deps/clap/include"),
                            str(example / "screen_example.cpp"), "-o", str(library)], check=True)
            symbols = subprocess.run(["nm", "-D", "--defined-only", str(library)], capture_output=True, text=True, check=True).stdout
            self.assertIn("clap_entry", symbols)
            self.assertIn("VSTPluginMain", symbols)
            if not melodee.is_file():
                return
            clap = Path(temp) / "screen-example.clap"
            shutil.copy(library, clap)
            for plugin in (clap, library):
                out = Path(temp) / ("png-" + plugin.suffix[1:])
                result = subprocess.run([str(melodee), "--melodee-plugin-screen", str(plugin), str(out),
                                         "wheel:20", "plus", "wheel:-10", "push", "k3:40"],
                                        capture_output=True, text=True, timeout=60, env={**os.environ, "HOME": temp})
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("written=6", result.stdout)
                self.assertEqual(len(list(out.glob("*.png"))), 6)

    def test_lv2_host_against_fixture(self):
        with tempfile.TemporaryDirectory() as temp:
            bundle = Path(temp) / "Tone.lv2"
            bundle.mkdir()
            for name in ("manifest.ttl", "tone.ttl", "presets.ttl"):
                shutil.copy(ROOT / "tests/lv2_fixture" / name, bundle / name)
            # -Wno-parentheses: LV2's atom macros, expanded in the fixture's own code.
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-Wno-parentheses", "-shared", "-fPIC",
                            str(ROOT / "tests/lv2_fixture/tone.cpp"), "-o", str(bundle / "tone.so")], check=True)
            compile_and_run(self, temp, bundle, "tests/lv2_host.cpp", [], "lv2 ok")


if __name__ == "__main__":
    unittest.main()
