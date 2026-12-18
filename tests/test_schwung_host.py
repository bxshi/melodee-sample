# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Schwung's module host (src/melodee/schwung/) against the stand-in modules (tests/schwung/fake_*), linked with the
objects make built: tests/schwung/host_tests.cpp, run in a folder of its own holding the stand-ins as Schwung lays its
modules out (build/test-modules, build/test-sources) and this repository's tests/, with Schwung's screen code from
build/deps/schwung (src/melodee/dependencies.py); and build/melodee's --melodee-schwung-nav, a module's pages by the
MPC's controls on a real shell, against the same stand-ins. Runs where those objects are: aarch64 Linux (./build.sh).

MELODEE_SCHWUNG_CODE names another release's screen code to run against (a folder with shared/, shadow/ and host/, as
src/melodee/dependencies.py lays it out), as a release Schwung users still run is tried."""
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
OBJ = ROOT / "build/obj"
HOST = ["device", "module_host", "module_fork", "module_calls", "module_plugin", "midi_fx", "schwung_display", "canvas_page",
        "schwung_pages", "mpc_device", "private_view", "data_guard", "installer", "archive", "catalog", "python"]
QUICKJS = ["quickjs", "dtoa", "libregexp", "libunicode", "cutils", "quickjs-libc"]
JUCE = ["juce_core", "juce_core_CompilationTime", "juce_core_zlib", "juce_events", "juce_audio_basics",
        "juce_audio_processors_headless", "juce_audio_processors_headless_lv2_libs"]
OBJECTS = [f"melodee/schwung/{n}.o" for n in HOST] + ["melodee/plugin/plugin_support.o"] + [f"quickjs/{n}.o" for n in QUICKJS] \
    + [f"{n}.o" for n in JUCE]
GRAPHICS = sorted(o.name for o in OBJ.glob("juce_graphics*.o"))  # the pages draw with juce::Graphics
INCLUDES = ["src", "core/src", "base/src", "build/deps/JUCE/modules", "sdk/sample-plugin-sdk/include", "sdk/sample-plugin-sdk/host/include"]
DEFINES = ["-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1", "-DJUCE_USE_CURL=0",
           "-DJUCE_WEB_BROWSER=0", "-DNDEBUG", "-DJUCE_PLUGINHOST_VST3=1", "-DJUCE_PLUGINHOST_LV2=1"]
FLAGS = ["-std=c++17", "-O2", "-pthread", "-Wall", "-Wextra", "-Werror", *["-I" + str(ROOT / i) for i in INCLUDES],
         "-isystem", str(ROOT / "build/deps/quickjs"), *DEFINES]
MODULE_FLAGS = ["-O2", "-fPIC", "-shared", "-Wall", "-Wextra", "-Werror"]
CODE = Path(os.environ.get("MELODEE_SCHWUNG_CODE") or ROOT / "build/deps/schwung")


def stand_ins(folder):
    """The stand-ins as Schwung keeps modules (sound_generators/<id>/dsp.so, audio_fx/<id>/<id>.so,
    midi_fx/<id>/dsp.so); the source (as Webstream: "midi_in": false) in a folder of its own, as the tests count the
    others; in build/test-builds a new build of the synth (its square half as long) and a program for a module to
    carry."""
    cc = os.environ.get("CC", "cc")
    tests = ROOT / "tests/schwung"
    synth = folder / "build/test-modules/sound_generators/fake"
    effect = folder / "build/test-modules/audio_fx/fake-fx"
    arp = folder / "build/test-modules/midi_fx/fake-arp"
    source = folder / "build/test-sources/sound_generators/fake-source"
    for made in (synth, effect, arp, source):
        made.mkdir(parents=True)
    subprocess.run([cc, *MODULE_FLAGS, str(tests / "fake_module/dsp.c"), "-o", str(synth / "dsp.so")], check=True)
    subprocess.run([cc, *MODULE_FLAGS, str(tests / "fake_fx/fake-fx.c"), "-o", str(effect / "fake-fx.so")], check=True)
    subprocess.run([cc, *MODULE_FLAGS, str(tests / "fake_midi_fx/midi_fx.c"), "-o", str(arp / "dsp.so")], check=True)
    subprocess.run([cc, *MODULE_FLAGS, "-DFAKE_SOURCE", str(tests / "fake_module/dsp.c"), "-o", str(source / "dsp.so")], check=True)
    builds = folder / "build/test-builds"
    builds.mkdir(parents=True)
    subprocess.run([cc, *MODULE_FLAGS, "-DFAKE_PERIOD=50", str(tests / "fake_module/dsp.c"), "-o", str(builds / "dsp-50.so")], check=True)
    subprocess.run([cc, "-x", "c", "-", "-o", str(builds / "helper")], input=b"int main(void) { return 0; }\n", check=True)
    # The synth again, naming a library of its own in lib/ (as a module linked against one: its loader finds it there).
    subprocess.run([cc, *MODULE_FLAGS, "-Wl,-soname,libextra.so", "-x", "c", "-", "-o", str(builds / "libextra.so")],
                   input=b"int fake_extra(void) { return 1; }\n", check=True)
    # A library that forks (its child ends with 7), for the forks of libraries Melodee keeps a record of, and not.
    subprocess.run([cc, *MODULE_FLAGS, "-x", "c", "-", "-o", str(builds / "libforks.so")], input=(
        b"#include <sys/wait.h>\n#include <unistd.h>\n"
        b"int fake_forks(void) {\n"
        b"    const pid_t pid = fork();\n"
        b"    if (pid == 0) _exit(7);\n"
        b"    int status = 0;\n"
        b"    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return -1;\n"
        b"    return WEXITSTATUS(status);\n"
        b"}\n"), check=True)
    subprocess.run([cc, *MODULE_FLAGS, str(tests / "fake_module/dsp.c"), "-L" + str(builds), "-Wl,--no-as-needed", "-lextra",
                    "-Wl,-rpath,$ORIGIN/lib", "-o", str(builds / "dsp-needs.so")], check=True)
    for name in ("module.json", "page.js"):
        (synth / name).write_bytes((tests / "fake_module" / name).read_bytes())
    (effect / "module.json").write_bytes((tests / "fake_fx/module.json").read_bytes())
    (arp / "module.json").write_bytes((tests / "fake_midi_fx/module.json").read_bytes())
    (source / "module.json").write_bytes((tests / "fake_source/module.json").read_bytes())
    # Audio effects built against Schwung's table before on_midi (tests/schwung/fake_fx/old-table.c), in a folder of
    # their own.
    for id, flags in (("old-code", ["-DOLD_TABLE_CODE"]), ("old-count", ["-s"]), ("full-table", ["-DFULL_TABLE", "-s"])):
        old = folder / "build/test-modules-old/audio_fx" / id
        old.mkdir(parents=True)
        subprocess.run([cc, *MODULE_FLAGS, "-fno-toplevel-reorder", *flags, str(tests / "fake_fx/old-table.c"),
                        "-o", str(old / f"{id}.so")], check=True)
        (old / "module.json").write_text(json.dumps({"id": id, "name": id, "version": "1.0.0", "api_version": 2,
                                                     "component_type": "audio_fx", "capabilities": {"chainable": True}}))
    (folder / "tests").symlink_to(ROOT / "tests")


@unittest.skipUnless(platform.system() == "Linux" and platform.machine() == "aarch64"
                     and all((OBJ / o).is_file() for o in OBJECTS) and GRAPHICS, "needs make's aarch64 objects")
class SchwungHostTests(unittest.TestCase):
    def test_module_host(self):
        self.assertTrue((CODE / "shared/param_pages/page_controller.mjs").is_file(),
                        f"no Schwung screen code in {CODE}: run tools/dependencies.py")
        cxx = os.environ.get("CXX", "g++")
        libraries = subprocess.run(["pkg-config", "--libs", "freetype2", "fontconfig"], capture_output=True, text=True,
                                   check=True).stdout.split()
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            stand_ins(folder)
            tests = folder / "host-tests"
            # Every object of the host, as the binary has them; schwung_move_info and Melodee's fork() exported for the
            # modules, as the Makefile links them.
            subprocess.run([cxx, *FLAGS, str(ROOT / "tests/schwung/host_tests.cpp"), *[str(OBJ / o) for o in OBJECTS + GRAPHICS],
                            *libraries, "-Wl,--export-dynamic-symbol=schwung_move_info", "-Wl,--defsym=fork=melodee_module_fork",
                            "-Wl,--export-dynamic-symbol=fork", "-ldl", "-pthread", "-lrt", "-lm", "-o", str(tests)], check=True)
            result = subprocess.run([str(tests), str(CODE)], cwd=folder, capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "HOME": temp})
            print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
            self.assertEqual(result.returncode, 0, result.stderr[-4000:])
            self.assertRegex(result.stdout, r"schwung-host: (\d+) of \1 checks passed")
            self.assertNotIn("skipped", result.stderr)  # the pages and the font were tried, not passed over
            # What modules' forks were, once a library (src/melodee/schwung/module_fork.h): the stand-in's not read,
            # then read; its copy's, forked on a thread that plays modules, said by another a moment later.
            # Past 300 libraries never read: a read one's still shared and said, the 300th's plain one said; one
            # Melodee keeps no record of named by its file.
            for line in ("schwung: fake forks with the C library's fork: its library is not one Melodee read",
                         "schwung: fake forks shared: its library is one Melodee read",
                         "schwung: fake-audio forks shared: its library is one Melodee read",
                         "schwung: fake-late forks shared: its library is one Melodee read",
                         "schwung: unread-299 forks with the C library's fork: its library is not one Melodee read"):
                self.assertEqual(result.stderr.count(line + "\n"), 1, line)
            # A module's state that could not be read (held, or over Schwung's 64 KB): said once for it, not at each read.
            for line in ("melodee: held-slow's state was not read in time: the last kept is saved",
                         "melodee: held-slow's state is over 64 KB: the last kept is saved"):
                self.assertEqual(result.stderr.count(line + "\n"), 1, line)
            strays = re.findall(r"^schwung: \S*/test-fork-many/stray\.so forks with the C library's fork: (.*)$",
                                result.stderr, re.M)
            self.assertEqual(strays, ["Melodee keeps no record of its library"])

    @unittest.skipUnless((ROOT / "build/melodee").is_file(), "needs make's build/melodee")
    def test_mpc_controls(self):
        """A module's own pages by the MPC's controls, on a real shell (src/melodee/schwung_nav_check.cpp): B1 up a
        level, Minus / Plus over the knob sets and pages, K1-K3, a name asked on Melodee's naming screen; on PANEL, an
        effect's full page and a MIDI FX's."""
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            stand_ins(folder)
            # The synth again with a file cell on its knob page's second set (four files to load), a second page of two
            # sets and a drawn page of four knobs: a file cell and its list under a pot, the set a page opens on, a
            # drawn page's sets.
            files = folder / "build/test-modules/sound_generators/fake-files"
            files.mkdir(parents=True)
            (files / "page.js").write_bytes((ROOT / "tests/schwung/fake_module/page.js").read_bytes())
            (files / "dsp.so").write_bytes((folder / "build/test-modules/sound_generators/fake/dsp.so").read_bytes())
            samples = folder / "samples"
            samples.mkdir()
            for name in ("a.wav", "b.wav", "c.wav", "d.wav"):
                (samples / name).write_bytes(b"")
            knobs = ["level", "wave", "voices"]
            (files / "module.json").write_text(json.dumps({
                "id": "fake-files", "name": "Fake Files", "abbrev": "FFL", "version": "1.0.0", "api_version": 2,
                "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"audio_out": True, "midi_in": True,
                "chain_params": [
                    {"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1, "step": 0.01, "default": 0.5},
                    {"key": "wave", "name": "Wave", "type": "enum", "options": ["Sine", "Square"], "default": "Square"},
                    {"key": "voices", "name": "Voices", "type": "int", "min": 1, "max": 8, "default": 4},
                    {"key": "attack", "name": "Attack", "type": "float", "min": 0, "max": 2, "step": 0.01},
                    {"key": "searched", "name": "Sample", "type": "filepath", "root": str(samples), "filter": [".wav"]},
                    {"key": "draw", "name": "Draw", "type": "canvas", "canvas_script": "page.js", "as_page": True, "enterable": True}],
                "ui_hierarchy": {"levels": {
                    "root": {"name": "Files", "knobs": knobs + ["searched"],
                             "params": knobs + ["searched", {"level": "more", "label": "More"}, "draw"]},
                    "more": {"name": "More", "knobs": knobs + ["attack"], "params": knobs + ["attack"]}}}}}))
            # The stand-in again in a folder named -slow (tests/schwung/fake_module/dsp.c): a save while its page waits on it.
            slow = folder / "build/test-modules/sound_generators/fake-slow"
            slow.mkdir(parents=True)
            for name in ("page.js", "dsp.so"):
                (slow / name).write_bytes((folder / "build/test-modules/sound_generators/fake" / name).read_bytes())
            (slow / "module.json").write_text((folder / "build/test-modules/sound_generators/fake/module.json").read_text()
                                              .replace('"id": "fake"', '"id": "fake-slow"'))
            result = subprocess.run([str(ROOT / "build/melodee"), "--melodee-schwung-nav", str(folder / "build/test-modules"),
                                     str(CODE)], cwd=folder, capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "HOME": temp})
            print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-2000:])
            self.assertRegex(result.stdout, r"SCHWUNG_NAV (\d+) of \1 checks passed")


if __name__ == "__main__":
    unittest.main()
