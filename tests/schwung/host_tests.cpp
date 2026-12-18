// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Schwung's module host (src/melodee/schwung/) against the stand-in modules (tests/schwung/fake_*): the module host and
// its player, a module's pages by Schwung's own screen code, its display and canvas, the device it is given
// (device.h: none at all, a MIDI port, a library opened elsewhere, Schwung's folders where the device has them; the
// MPC's, mpc_device.h) and the plug-in kind. Run by tests/test_schwung_host.py from a folder holding
// build/test-modules, build/test-sources, build/test-builds and tests/ (this repository's), with Schwung's screen code
// (shared/, shadow/, host/) as the argument.
#include "melodee/schwung/canvas_page.h"
#include "melodee/schwung/device.h"
#include "melodee/schwung/installer.h"
#include "melodee/schwung/midi_fx.h"
#include "melodee/schwung/module_fork.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/data_guard.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/private_view.h"
#include "melodee/schwung/schwung_display.h"
#include "melodee/schwung/schwung_pages.h"
#include "melodee/plugin/note_fx_files.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/model/input_config.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <dlfcn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <set>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

using schwung::AudioBlock;

// The suite's allocation check: what a thread allocates while it counts (malloc() and all that calls it: new, the
// C++ library, a module), for the blocks that must allocate nothing (the audio thread's). glibc's own underneath.
extern "C" void* __libc_malloc(size_t size);
extern "C" void* __libc_calloc(size_t count, size_t size);
extern "C" void* __libc_realloc(void* old, size_t size);
namespace {
thread_local bool counting = false;
std::atomic<unsigned> allocations {0};
} // namespace
extern "C" void* malloc(size_t size) noexcept {
    if (counting) ++allocations;
    return __libc_malloc(size);
}
extern "C" void* calloc(size_t count, size_t size) noexcept {
    if (counting) ++allocations;
    return __libc_calloc(count, size);
}
extern "C" void* realloc(void* old, size_t size) noexcept {
    if (counting) ++allocations;
    return __libc_realloc(old, size);
}

namespace {

int failures = 0, checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition "\n"; } } while (0)

// The device the tests give the host: Schwung's code where the pinned release is (the argument), its own files in a
// folder of the tests' (OwnSchwung moves it), nothing else.
std::string code_folder, data_folder;
schwung::Device tests_device() {
    schwung::Device device;
    device.code_root = [] { return code_folder; };
    device.data_root = [] { return data_folder; };
    return device;
}

int32_t to_s32(float sample) { return int32_t(std::clamp(double(sample), -1.0, 1.0) * 2147483647.0); }

int32_t peak_of(const AudioBlock& block) {
    int32_t peak = 0;
    for (int32_t sample : block) peak = std::max(peak, sample == INT32_MIN ? INT32_MAX : std::abs(sample));
    return peak;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void test_module_pages_shown() {
    // A drawn page a deeper level lists sits with that level, before its
    // knobs (page_first), carrying them; visible_if hides levels, drawn
    // pages and knobs as the gating value moves (Schimera's modes); a
    // string the hierarchy lists is never a knob.
    const std::string root = "build/test-modules-shown";
    const std::string dir = root + "/sound_generators/voice";
    std::filesystem::create_directories(dir);
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", dir + "/dsp.so", std::filesystem::copy_options::overwrite_existing);
    std::filesystem::copy_file("tests/schwung/fake_module/page.js", dir + "/page.js", std::filesystem::copy_options::overwrite_existing);
    std::ofstream(dir + "/module.json") << R"({"id": "voice", "name": "Voice", "abbrev": "VOX", "api_version": 2,
      "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"midi_in": true,
      "chain_params": [
        {"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1},
        {"key": "wave", "name": "Wave", "type": "enum", "options": ["Sine", "Square"]},
        {"key": "voices", "name": "Voices", "type": "int", "min": 1, "max": 8},
        {"key": "words", "name": "Words", "type": "string"},
        {"key": "pic", "name": "Pic", "type": "canvas", "canvas_script": "page.js", "as_page": true, "page_first": true}],
      "ui_hierarchy": {"levels": {
        "root": {"name": "Voice", "params": [{"level": "a", "label": "A"}, {"level": "b", "label": "B"}]},
        "a": {"name": "A", "knobs": ["level", "words", "voices"],
              "params": [{"key": "pic", "visible_if": {"param": "wave", "equals": "Square"}}, "level", {"key": "words"},
                         {"key": "voices", "visible_if": {"param": "wave", "equals": "Sine"}}]},
        "b": {"name": "B", "knobs": ["wave"], "params": ["wave"], "visible_if": {"param": "wave", "equals": 0}}}}}})";
    auto found = schwung::scan_modules(root);
    CHECK(found.size() == 1);
    if (found.empty()) return;
    std::string error;
    auto loaded = schwung::LoadedModule::load(found[0], error);
    CHECK(loaded && error.empty());
    if (!loaded) return;
    CHECK(!loaded->param("words") && !loaded->param("pic"));
    CHECK(loaded->pages.size() == 3 && loaded->pages[0].canvas == 0 && loaded->pages[0].level == 1 && loaded->pages[1].name == "A"
          && loaded->pages[2].name == "B");
    CHECK((loaded->pages[0].knobs == std::vector<std::string> {"level", "words", "voices"}));
    auto* wave = loaded->param("wave");
    CHECK(wave && wave->value == 1); // Square, as the fake module starts
    CHECK(loaded->page_shown(0) && loaded->page_shown(1) && !loaded->page_shown(2));
    CHECK((loaded->page_knobs(1) == std::vector<std::string> {"level", "words"})); // voices closed up
    if (wave) wave->value = 0;                                                     // Sine
    CHECK(!loaded->page_shown(0) && loaded->page_shown(1) && loaded->page_shown(2));
    CHECK((loaded->page_knobs(1) == std::vector<std::string> {"level", "words", "voices"}));
}

// A Schwung folder of a test's own, the device's data_root while it lives:
// Schwung's files (its presets, module lists, settings) the test's alone,
// its code still the pinned one (code_root).
struct OwnSchwung {
    std::string before, root;
    explicit OwnSchwung(const std::string& name) {
        before = data_folder;
        root = std::filesystem::absolute("build/" + name).string();
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        data_folder = root;
    }
    ~OwnSchwung() { data_folder = before; }
};

void test_schwung_pages() {
    // A module's pages shown by Schwung's own screen code (schwung_pages.h),
    // run from the pinned Schwung (src/melodee/dependencies.py, the device's
    // code_root: tests/test_schwung_host.py): the fake module's pages walked with the Move's
    // controls as raw MIDI, Schwung's whole screen drawn (its header band
    // and footer pills where Schwung puts them), Back one layer at a time and
    // out, a trailing page's row back to Melodee, and a page a value outside
    // the pages gates shown on the next entry.
    if (schwung::SchwungPages::shared_folder().empty()) {
        std::cerr << "schwung pages: no Schwung shared code (code_root), skipped\n";
        return;
    }
    struct Run {
        std::unique_ptr<schwung::LoadedModule> module;
        std::unique_ptr<schwung::SchwungPages> pages;
        std::vector<std::string> actions;
        std::map<std::string, std::string> answers; // what the module is made to answer, before its own
        std::string modules = "[]";                 // what a Swap may pick
        bool shift = false;
        juce::Image screen {juce::Image::ARGB, 128, 64, true};
        void frames(int n) {
            for (int k = 0; k < n; ++k) {
                juce::Graphics g(screen);
                pages->frame(g);
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
        }
        const schwung::SchwungPages::Status& s() const { return pages->status(); }
        void cc(int number, int value) { pages->midi(0xb0, uint8_t(number), uint8_t(value)); frames(1); }
        void press(int number) { pages->midi(0xb0, uint8_t(number), 127); pages->midi(0xb0, uint8_t(number), 0); frames(2); }
        void touch(int knob, bool on) { pages->midi(on ? 0x90 : 0x80, uint8_t(knob), on ? 127 : 0); frames(1); }
        bool wheel() const { return !s().footer.empty() && s().footer[0].second != "PAGE"; }
        // Out of any door, to the first page, then on to the one asked for
        // (by name, or by kind with no name).
        bool to(const std::string& name, const std::string& kind = {}) {
            for (int n = 0; n < 3 && wheel(); ++n) press(51);
            for (int n = 0; n < 24; ++n) cc(14, 127);
            for (int n = 0; n < 24; ++n) {
                if (name.empty() ? s().kind == kind : s().page == name) return true;
                cc(14, 1);
            }
            return false;
        }
        int lit(int x0, int y0, int x1, int y1) const { // Schwung's pixels in a box, both ends in
            int n = 0;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) n += pages->screen().pixel(x, y);
            return n;
        }
    };
    auto start = [&](const schwung::ModuleInfo& info, Run& run) {
        std::string error;
        run.module = schwung::LoadedModule::load(info, error);
        CHECK(run.module != nullptr);
        if (!run.module) return false;
        auto* m = run.module.get();
        schwung::CanvasPage::Host host;
        host.get = [m, &run](const std::string& key) {
            if (auto made = run.answers.find(key); made != run.answers.end()) return made->second;
            auto answer = m->get_now(key);
            return answer.empty() && (key == "ui_hierarchy" || key == "chain_params") ? m->declared(key) : answer;
        };
        host.set = [m](const std::string& key, const std::string& value) { m->set_now(key, value); };
        host.open_file = [](const std::string&) {};
        schwung::SchwungPages::Hooks hooks;
        hooks.slot = 1;
        hooks.module_id = info.id;
        hooks.module_name = info.name;
        hooks.module_abbrev = info.abbrev;
        hooks.module_dir = info.dir;
        hooks.shift = [&run] { return run.shift; };
        hooks.instrument = true;
        hooks.presets = true;
        hooks.modules = [&run] { return run.modules; };
        hooks.action = [&run](const std::string& action) { run.actions.push_back(action); };
        run.pages = schwung::SchwungPages::load(host, hooks, error);
        CHECK(run.pages != nullptr);
        if (!run.pages) { std::cerr << "schwung pages: " << error << '\n'; return false; }
        run.pages->enter();
        run.frames(15);
        return true;
    };

    auto found = schwung::scan_modules("build/test-modules");
    CHECK(found.size() == 1);
    if (found.empty()) return;
    {
        Run run;
        if (!start(found[0], run)) return;
        // Schwung's grid, on its first page of knobs: the whole screen its
        // own, its header band and footer pills where Schwung draws them.
        CHECK(run.s().view == "parampages" && run.s().kind == "knobs" && !run.pages->left());
        CHECK(run.lit(0, 0, 127, 6) > 20 && run.lit(0, 57, 127, 63) > 20);
        CHECK(run.s().footer.size() >= 2 && run.s().footer[0] == std::make_pair(std::string("JOG"), std::string("PAGE"))
              && run.s().footer[1].second == "MENU");
        // Knob 1 held and turned: written.
        double before = std::atof(run.module->get_now("level").c_str());
        run.touch(0, true);
        for (int n = 0; n < 4; ++n) run.cc(71, 1);
        run.frames(3);
        run.touch(0, false);
        run.frames(2);
        CHECK(std::atof(run.module->get_now("level").c_str()) > before);
        // The click with no knob held: the Sections picker, the wheel its;
        // Back closes it, and Back again leaves the pages.
        run.press(3);
        CHECK(run.s().picker && run.s().footer[0].second == "SECT");
        run.press(51);
        CHECK(!run.s().picker && !run.pages->left());
        run.press(51);
        CHECK(run.pages->left() && run.s().view == "chainedit");
        // In again: a fresh start, Back's answer cleared.
        run.pages->enter();
        run.frames(10);
        CHECK(!run.pages->left() && run.s().view == "parampages");
        // Its presets: a door; in, the wheel loads them; Back out of the door.
        CHECK(run.to("", "preset"));
        CHECK(run.s().footer[1].second == "ENTER");
        run.press(3);
        CHECK(run.s().footer[0].second == "PRST");
        run.cc(14, 1);
        run.frames(3);
        CHECK(run.module->get_now("preset") == "1");
        run.press(51);
        CHECK(run.s().footer[0].second == "PAGE" && !run.pages->left());
        // Schwung's Module page after the module's (no help.json: no Module
        // Help; no Clear Automation), Melodee's Auto Sample last: its row
        // pushed, Melodee asked.
        CHECK(run.to("Module"));
        CHECK(run.s().kind == "menu" && run.s().rows.size() == 4 && run.s().rows[0].first == "Add to List"
              && run.s().rows[1].first == "Swap Module" && run.s().rows[2].first == "Remove Module" && run.s().rows[3].first == "Auto Sample");
        run.press(3);
        for (int n = 0; n < 3; ++n) run.cc(14, 1);
        run.press(3);
        CHECK((run.actions == std::vector<std::string> {"auto_sample"}));
        // Shift + the wheel: a section, not a page (Envelope is one).
        CHECK(run.to("", "knobs"));
        std::string first = run.s().page;
        run.shift = true;
        run.cc(14, 1);
        run.shift = false;
        run.frames(2);
        CHECK(run.s().page == "Envelope" && run.s().page != first);
    }

    // A gate moved from outside the pages (Schimera's Mode, from a preset):
    // while the pages are up Schwung's controller keeps its plan; entered
    // again it starts over, as Schwung's host makes a new one on every
    // entry, and the level the gate opens is there.
    const std::string gated_dir = "build/test-modules-gated/sound_generators/gated";
    std::filesystem::create_directories(gated_dir);
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", gated_dir + "/dsp.so", std::filesystem::copy_options::overwrite_existing);
    std::ofstream(gated_dir + "/module.json") << R"({"id": "gated", "name": "Gated", "abbrev": "GAT", "api_version": 2,
      "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"midi_in": true,
      "chain_params": [
        {"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1},
        {"key": "wave", "name": "Wave", "type": "enum", "options": ["Sine", "Square"]},
        {"key": "voices", "name": "Voices", "type": "int", "min": 1, "max": 8}],
      "ui_hierarchy": {"levels": {
        "root": {"name": "Gated", "params": [{"level": "a", "label": "A"}, {"level": "b", "label": "B"}]},
        "a": {"name": "A", "knobs": ["level"], "params": ["level"]},
        "b": {"name": "B", "knobs": ["voices"], "params": ["voices"], "visible_if": {"param": "wave", "equals": 0}}}}}})";
    auto gated = schwung::scan_modules("build/test-modules-gated");
    CHECK(gated.size() == 1);
    if (gated.empty()) return;
    Run g;
    if (!start(gated[0], g)) return;
    CHECK(!g.to("B")); // Square: B is hidden
    g.module->set_now("wave", "0");
    g.frames(8);
    CHECK(!g.to("B"));
    g.pages->enter();
    g.frames(8);
    CHECK(g.to("B"));
    // Starting over on a page by name (back from My Presets after a Load).
    CHECK(g.to("A"));
    g.pages->enter("B", false);
    g.frames(4);
    CHECK(g.s().page == "B");

    // The screens the grid hands a cell to, Schwung's own (shadow_ui.js's,
    // written again in host.js): a three-option enum's option list, a
    // string's keyboard.
    const std::string handoff_dir = "build/test-modules-handoff/sound_generators/handoff";
    std::filesystem::create_directories(handoff_dir);
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", handoff_dir + "/dsp.so", std::filesystem::copy_options::overwrite_existing);
    std::ofstream(handoff_dir + "/module.json") << R"({"id": "handoff", "name": "Handoff", "abbrev": "HND", "api_version": 2,
      "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"midi_in": true,
      "chain_params": [
        {"key": "table", "name": "Table", "type": "enum", "options": ["Sine", "Saw", "Organ"]},
        {"key": "searched", "name": "Searched", "type": "string"},
        {"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1, "step": 0.01},
        {"key": "scope", "name": "Scope", "type": "canvas", "canvas_script": "scope.js"}],
      "ui_hierarchy": {"levels": {
        "root": {"name": "Handoff", "knobs": ["table", "searched", "level", "scope"], "params": ["table", "searched", "level", "scope"]}}}}})";
    // A drawn editor of the module's own, dived into from its cell (not a
    // page): the whole screen its, the wheel its onMidi's.
    std::ofstream(handoff_dir + "/scope.js") << R"(globalThis.canvas_overlay = {
  draw(ctx) { ctx.fillRect(0, 0, 20, 20, 1); ctx.print(30, 2, 'SCOPE', 1); },
  onMidi(ctx, msg) { if (msg.data[1] === 14) ctx.setParam('level', msg.data[2] < 64 ? '0.7' : '0.2'); },
};
)";
    auto handoff = schwung::scan_modules("build/test-modules-handoff");
    CHECK(handoff.size() == 1);
    if (handoff.empty()) return;
    {
        Run h;
        if (!start(handoff[0], h)) return;
        CHECK(h.s().view == "parampages" && h.s().kind == "knobs");
        const std::string page = h.s().page;
        // Table's knob held and the push: the option list, on the value set,
        // the grid's header band; nothing written while it moves, the wheel
        // one an option, a knob six detents one.
        h.touch(0, true);
        h.press(3);
        h.touch(0, false);
        CHECK(h.s().view == "enumpick" && h.s().title == "Table" && h.s().index == 0 && h.s().rows.size() == 3
              && h.s().rows[0].second == "*");
        CHECK(h.lit(0, 0, 127, 7) > 20);
        h.cc(14, 1);
        h.cc(14, 1);
        CHECK(h.s().index == 2 && h.module->get_now("table") == "0");
        for (int n = 0; n < 6; ++n) h.cc(72, 127);
        CHECK(h.s().index == 1);
        h.press(3); // set: back on the grid, on its page
        CHECK(h.s().view == "parampages" && h.s().page == page && h.module->get_now("table") == "1");
        // Back is a true cancel.
        h.touch(0, true);
        h.press(3);
        h.touch(0, false);
        CHECK(h.s().view == "enumpick" && h.s().index == 1);
        h.cc(14, 1);
        h.press(51);
        CHECK(h.s().view == "parampages" && h.module->get_now("table") == "1");
        // Searched's: Schwung's keyboard over its list editor, the value
        // given; the knob under a hand still turns its parameter; OK writes
        // it, and a new grid is back on the page it left.
        h.touch(1, true);
        h.press(3);
        h.touch(1, false);
        CHECK(h.s().typing && h.s().view == "hierarch" && h.s().text.empty());
        CHECK(h.lit(0, 12, 127, 12) > 120); // the keyboard's rule under its title
        h.cc(14, 1);
        h.cc(14, 1);
        h.press(3); // c
        CHECK(h.s().text == "c");
        double level = std::atof(h.module->get_now("level").c_str());
        h.touch(2, true);
        for (int n = 0; n < 4; ++n) h.cc(73, 1);
        h.frames(3);
        h.touch(2, false);
        CHECK(std::atof(h.module->get_now("level").c_str()) > level && h.s().typing);
        h.cc(14, 63); // to OK, the last
        h.press(3);
        CHECK(!h.s().typing && h.s().view == "parampages" && h.s().page == page && h.module->get_now("searched") == "c");
        // Back on the keyboard: nothing written.
        h.touch(1, true);
        h.press(3);
        h.touch(1, false);
        CHECK(h.s().typing && h.s().text == "c");
        h.cc(14, 1);
        h.press(3); // "cb"
        CHECK(h.s().text == "cb");
        h.press(51);
        CHECK(!h.s().typing && h.s().view == "parampages" && h.module->get_now("searched") == "c");
        // Scope's: the module's own editor, the whole screen; the wheel its;
        // the push (it is not enterable) back to the grid, on its page.
        h.touch(3, true);
        h.press(3);
        h.touch(3, false);
        CHECK(h.s().view == "canvas" && h.lit(0, 0, 19, 19) == 400);
        h.cc(14, 1);
        CHECK(h.module->get_now("level") == "0.7" && h.s().view == "canvas");
        h.press(3);
        CHECK(h.s().view == "parampages" && h.s().page == page);
        // Back too.
        h.touch(3, true);
        h.press(3);
        h.touch(3, false);
        CHECK(h.s().view == "canvas");
        h.press(51);
        CHECK(h.s().view == "parampages" && h.s().page == page);
    }

    // A file's cell: held and pushed, Schwung's file browser (folders
    // first, the filter's files); turned, the files in the set one's folder,
    // letting go loads the one it is on. On a device with its own words for
    // the keys (the MPC's), every footer in them: Schwung's "Click", the
    // list's "Release", "Back", and a hint of two keys ("Click/Back").
    const std::string files_root = std::filesystem::absolute("build/test-browse").string();
    std::filesystem::create_directories(files_root + "/kit");
    for (const char* name : {"a.wav", "b.wav", "notes.txt"}) std::ofstream(files_root + "/" + name) << "x";
    const std::string files_dir = "build/test-modules-files/sound_generators/files";
    std::filesystem::create_directories(files_dir);
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", files_dir + "/dsp.so", std::filesystem::copy_options::overwrite_existing);
    std::ofstream(files_dir + "/nodraw.js") << "globalThis.canvas_overlay = { onMidi() {} };\n"; // a page that draws nothing
    std::ofstream(files_dir + "/module.json") << R"({"id": "files", "name": "Files", "abbrev": "FIL", "api_version": 2,
      "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"midi_in": true,
      "chain_params": [
        {"key": "searched", "name": "Sample", "type": "filepath", "root": ")" + files_root + R"(", "filter": [".wav"]},
        {"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1, "step": 0.01},
        {"key": "pic", "name": "Pic", "type": "canvas", "canvas_script": "nodraw.js"},
        {"key": "env", "name": "Release", "type": "canvas", "canvas_script": "nodraw.js"},
        {"key": "quiet", "name": "Quiet", "type": "canvas", "canvas_script": "nodraw.js", "show_footer": false}],
      "ui_hierarchy": {"levels": {"root": {"name": "Files", "knobs": ["searched", "level", "pic", "env", "quiet"],
        "params": ["searched", "level", "pic", "env", "quiet"]}}}}})";
    auto files = schwung::scan_modules("build/test-modules-files");
    CHECK(files.size() == 1);
    if (files.empty()) return;
    static const schwung::PageKeys words {"TURN", "PUSH", "B1", nullptr, nullptr, "POT", "REST"}; // the MPC's
    schwung::Device worded = tests_device();
    worded.page_keys = &words;
    schwung::use_device(worded);
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    {
        Run f;
        if (!start(files[0], f)) { schwung::use_device(tests_device()); return; }
        f.touch(0, true);
        f.press(3);
        f.touch(0, false);
        CHECK(f.s().view == "filepathbrowser" && f.s().title == "Sample" && f.s().rows.size() == 3 && f.s().rows[0].first == "[kit]"
              && f.s().rows[1].first == "a.wav" && f.s().rows[2].first == "b.wav");
        CHECK((f.s().drawn == Pairs {{"PUSH", "open"}, {"TURN", "scroll"}}));
        f.cc(14, 1);
        f.press(3);
        CHECK(f.s().view == "parampages" && f.module->get_now("searched") == files_root + "/a.wav");
        f.touch(0, true);
        f.cc(71, 1);
        CHECK(f.s().view == "fileflat" && f.s().title == "test-browse" && f.s().rows.size() == 2 && f.s().index == 0
              && f.s().rows[0].second == "*");
        CHECK((f.s().drawn == Pairs {{"REST", "load"}, {"B1", "cancel"}}));
        for (int n = 0; n < 6; ++n) f.cc(71, 1);
        CHECK(f.s().index == 1 && f.module->get_now("searched") == files_root + "/a.wav");
        f.touch(0, false);
        CHECK(f.s().view == "parampages" && f.module->get_now("searched") == files_root + "/b.wav");
        // Back in the browser: nothing chosen.
        f.touch(0, true);
        f.press(3);
        f.touch(0, false);
        CHECK(f.s().view == "filepathbrowser" && f.s().index == 2);
        f.press(51);
        CHECK(f.s().view == "parampages" && f.module->get_now("searched") == files_root + "/b.wav");
        // A drawn cell whose page cannot be drawn: Melodee's own hint, in the same words.
        f.touch(2, true);
        f.press(3);
        f.touch(2, false);
        CHECK(f.s().view == "canvas" && !f.s().drawn.empty() && (f.s().drawn[0] == std::make_pair(std::string("PUSH/B1"), std::string("return"))));
        f.press(51);
        // A drawn cell's own name and value under it, as the module gives them, never in the device's words (an
        // envelope's "Release" is no key, nor a value "Click").
        f.answers["env"] = "Click";
        f.touch(3, true);
        f.press(3);
        f.touch(3, false);
        CHECK(f.s().view == "canvas" && (f.s().drawn == Pairs {{"PUSH/B1", "return"}, {"Click", ""}, {"Release", ""}}));
        f.press(51);
        f.answers.clear();
        // One with no footer of its own: its hint alone, however many frames it is drawn.
        f.touch(4, true);
        f.press(3);
        f.touch(4, false);
        f.frames(5);
        const size_t first = f.s().drawn.size();
        f.frames(30);
        CHECK(f.s().view == "canvas" && first == 1 && f.s().drawn.size() == 1);
        f.press(51);
    }
    // A card's own footer (Delete List's confirm: Schwung's "CLK=Yes  BACK=No", printed by the card past the
    // footer) in the same words.
    {
        OwnSchwung own("test-schwung-card");
        std::ofstream(own.root + "/module_lists.json") << R"({"version": 1, "lists": [{"name": "Favorites", "modules": []},
          {"name": "Mine", "modules": []}]})";
        Run d;
        if (!start(files[0], d)) { schwung::use_device(tests_device()); return; }
        CHECK(d.to("Module"));
        d.press(3);
        d.press(3);
        CHECK(d.s().view == "modulelists" && d.s().rows.size() == 4 && d.s().rows[3].first == "Edit Lists...");
        for (int n = 0; n < 3; ++n) d.cc(14, 1);
        d.press(3);
        d.cc(14, 1);
        d.press(3);
        CHECK(d.s().view == "modulelistsact" && d.s().title == "Mine" && d.s().rows.size() == 3 && d.s().rows[1].first == "Delete");
        CHECK(d.s().card.empty());
        d.cc(14, 1);
        d.press(3);
        CHECK(d.s().card == "PUSH=Yes  B1=No" && (d.s().drawn == Pairs {{"PUSH", "YES"}, {"B1", "NO"}}));
        d.press(51);
        CHECK(d.s().view == "modulelistsact" && d.s().card.empty());
    }
    schwung::use_device(tests_device());

    // A module that declares no ui_hierarchy, while it says it is loading:
    // Schwung's "Loading..." screen, asked again on its cadence; loaded, it
    // has none: Schwung's preset browser; Back out.
    const std::string plain_dir = "build/test-modules-plain/sound_generators/plain";
    std::filesystem::create_directories(plain_dir);
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", plain_dir + "/dsp.so", std::filesystem::copy_options::overwrite_existing);
    std::ofstream(plain_dir + "/module.json") << R"({"id": "plain", "name": "Plain", "abbrev": "PLN", "api_version": 2,
      "component_type": "sound_generator", "dsp": "dsp.so", "capabilities": {"midi_in": true,
      "chain_params": [{"key": "level", "name": "Level", "type": "float", "min": 0, "max": 1}]}})";
    auto plain = schwung::scan_modules("build/test-modules-plain");
    CHECK(plain.size() == 1);
    if (plain.empty()) return;
    {
        Run p;
        p.answers["is_loading"] = "1";
        if (!start(plain[0], p)) return;
        CHECK(p.s().view == "comploading" && p.lit(0, 0, 127, 9) > 10);
        p.answers.clear();
        for (int n = 0; n < 120 && p.s().view == "comploading"; ++n) p.frames(1);
        CHECK(p.s().view == "compedit" && !p.pages->left());
        p.press(51);
        CHECK(p.pages->left() && p.s().view == "chainedit");
    }

    // The Module page's screens, Schwung's own (shadow_ui.js's, written
    // again in host.js), Schwung's files in a folder of the test's: Module
    // Help (help.json's topics; Back off them, Module with its menu open),
    // Add to List (Schwung's module_lists.json), the module picker (Melodee's
    // modules of the kind; Back: My Presets, its menu open; another module
    // asked of Melodee over Schwung's loading screen), None and Remove
    // Module (asked of Melodee, no question).
    {
        OwnSchwung own("test-schwung-trailing");
        const std::string helped_root = "build/test-modules-help", helped_dir = helped_root + "/sound_generators/helped";
        std::filesystem::remove_all(helped_root);
        std::filesystem::create_directories(helped_dir);
        std::filesystem::copy("build/test-modules/sound_generators/fake", helped_dir, std::filesystem::copy_options::recursive);
        {
            std::ifstream in(helped_dir + "/module.json");
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            text.replace(text.find("\"fake\""), 6, "\"helped\"");
            text.replace(text.find("Fake Synth"), 10, "Helped");
            std::ofstream(helped_dir + "/module.json") << text;
        }
        std::ofstream(helped_dir + "/help.json") << R"({"title": "Helped", "children": [
          {"title": "Overview", "lines": ["A stand-in module", "for the tests"]},
          {"title": "Controls", "children": [{"title": "Knobs", "lines": ["Turn them"]}]}]})";
        auto helped = schwung::scan_modules(helped_root);
        CHECK(helped.size() == 1);
        if (helped.empty()) return;
        Run t;
        t.modules = R"([{"id": "helped", "name": "Helped", "abbrev": "HLP", "component_type": "sound_generator", "subcategory": ""},
                        {"id": "other", "name": "Another", "abbrev": "", "component_type": "sound_generator", "subcategory": ""},
                        {"id": "fx-one", "name": "An Effect", "abbrev": "", "component_type": "audio_fx", "subcategory": ""}])";
        if (!start(helped[0], t)) return;
        auto module_rows = [&] {
            std::vector<std::string> labels;
            for (const auto& row : t.s().rows) labels.push_back(row.first);
            return labels;
        };
        CHECK(t.to("Module"));
        CHECK((module_rows() == std::vector<std::string> {"Module Help", "Add to List", "Swap Module", "Remove Module", "Auto Sample"}));
        // Module Help.
        t.press(3);
        t.press(3);
        CHECK(t.s().view == "globalsettings" && t.s().title == "Help: Helped" && t.s().rows.size() == 2 && t.s().rows[1].first == "Controls");
        CHECK(t.lit(0, 0, 127, 9) > 10 && t.lit(0, 56, 127, 63) > 10); // its header and its "Back: Helped"
        t.press(3); // Overview: its text
        CHECK(t.s().view == "globalsettings" && t.s().title == "Overview" && t.s().rows.empty());
        t.press(51);
        t.cc(14, 1);
        t.press(3); // Controls: a list of its own
        CHECK(t.s().title == "Controls" && t.s().rows.size() == 1 && t.s().rows[0].first == "Knobs");
        t.press(51);
        t.press(51);
        CHECK(t.s().view == "parampages" && t.s().page == "Module" && t.wheel() && !t.pages->left());
        // Add to List: Favorites ticked, Schwung's file written; Back: the
        // Module page, its menu open, the row counting the list.
        t.cc(14, 1);
        t.press(3);
        CHECK(t.s().view == "modulelists" && t.s().rows.size() == 3 && t.s().rows[0] == std::make_pair(std::string("Favorites"), std::string())
              && t.s().rows[2].first == "Edit Lists...");
        t.press(3);
        CHECK(t.s().rows[0].second == "*");
        {
            std::ifstream in(own.root + "/module_lists.json");
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(has(text, "\"Favorites\"") && has(text, "\"helped\""));
        }
        t.press(51);
        CHECK(t.s().view == "parampages" && t.s().page == "Module" && t.wheel() && t.s().rows.size() == 5
              && t.s().rows[1] == std::make_pair(std::string("Add to List"), std::string("1")));
        // Swap Module (a new grid: its menu on the first row): the picker,
        // on the module loaded.
        t.cc(14, 1);
        t.cc(14, 1);
        t.press(3);
        CHECK(t.s().view == "compselect" && t.s().title == "S2 > Synth" && t.s().rows.size() == 5 && t.s().index == 4);
        CHECK(t.s().rows.size() == 5 && t.s().rows[0] == std::make_pair(std::string("List"), std::string("All"))
              && t.s().rows[1] == std::make_pair(std::string("Sort"), std::string("A-Z")) && t.s().rows[2].first == "None"
              && t.s().rows[3].first == "Another" && t.s().rows[4] == std::make_pair(std::string("Helped"), std::string("*")));
        CHECK(t.lit(0, 0, 127, 7) > 10);
        t.press(51); // Back: the grid again, on My Presets, its menu open
        CHECK(t.s().view == "parampages" && t.s().page == "My Presets" && t.wheel() && t.actions.empty());
        // Another: asked of Melodee, Schwung's loading screen up until the
        // new module's pages are in (Back: out to the Device View).
        CHECK(t.to("Module"));
        t.press(3);
        t.cc(14, 1);
        t.cc(14, 1);
        t.press(3);
        CHECK(t.s().view == "compselect");
        t.cc(14, 127);
        t.press(3);
        t.frames(3);
        CHECK(t.s().view == "comploading" && (t.actions == std::vector<std::string> {"swap other"}) && t.lit(0, 0, 127, 9) > 10);
        t.frames(10);
        CHECK(t.s().view == "comploading" && !t.pages->left());
        t.press(51);
        CHECK(t.pages->left());
        // None: removed, asked of Melodee; and so does Remove Module's row.
        t.pages->enter();
        t.frames(10);
        CHECK(t.to("Module"));
        t.press(3);
        t.cc(14, 1);
        t.cc(14, 1);
        t.press(3);
        t.cc(14, 127);
        t.cc(14, 127);
        CHECK(t.s().view == "compselect" && t.s().index == 2);
        t.press(3);
        CHECK(t.actions.back() == "remove" && t.pages->left());
        t.pages->enter();
        t.frames(10);
        CHECK(t.to("Module"));
        t.press(3);
        for (int n = 0; n < 3; ++n) t.cc(14, 1);
        t.press(3);
        CHECK(t.actions.size() == 3 && t.actions.back() == "remove" && t.pages->left());
    }
}

void test_schwung_modules() {
    // Schwung's module API, against the tests' stand-in module
    // (tests/schwung/fake_module, built into build/test-modules by tests/test_schwung_host.py).
    using Kind = schwung::ModuleParam::Kind;
    const std::string root = "build/test-modules";
    auto found = schwung::scan_modules(root);
    CHECK(found.size() == 1);
    if (found.empty()) return;
    const auto& info = found[0];
    CHECK(info.id == "fake" && info.name == "Fake Synth" && info.abbrev == "FAKE" && info.api == 2);
    CHECK(info.dsp == root + "/sound_generators/fake/dsp.so");
    std::string error;
    auto loaded = schwung::LoadedModule::load(info, error);
    CHECK(loaded && error.empty());
    if (!loaded) { std::cerr << "fake module: " << error << '\n'; return; }
    // Its parameters: chain_params' four (a file path is no knob), attack,
    // described in its menu instead, and the table chosen from a list, first;
    // its page, which root's menu lists as Webstream's does, no value.
    CHECK(loaded->params.size() == 7 && !loaded->param("sample") && !loaded->param("") && !loaded->param("browse"));
    CHECK(loaded->params.front().key == "table" && loaded->params.front().selector);
    // Its menu: root, then the levels root links to.
    CHECK(loaded->levels.size() == 3 && loaded->levels[0].name == "Fake" && loaded->levels[1].id == "env" && loaded->levels[2].id == "tables");
    CHECK(loaded->levels[0].items.size() == 5 && loaded->levels[0].items[2].kind == schwung::MenuItem::Kind::Level
          && loaded->levels[0].items[2].label == "Envelope");
    CHECK(loaded->levels[2].items_param == "table_list" && loaded->levels[2].navigate_to == "root");
    // Its knob pages: an empty knob kept in its place, the preset list no
    // knob (it has the jogwheel), a level without knobs no page.
    CHECK(loaded->pages.size() == 3 && loaded->pages[0].name == "Fake" && loaded->pages[1].name == "Envelope" && loaded->pages[1].level == 1);
    CHECK((loaded->pages[0].knobs == std::vector<std::string> {"level", "wave", "", "voices"}));
    // Its own page, drawn by its script, last (it does not ask to be first),
    // with root's knobs.
    CHECK(loaded->canvases.size() == 1 && loaded->canvases[0].as_page && loaded->canvases[0].enterable
          && loaded->canvases[0].script == info.dir + "/page.js" && loaded->canvases[0].extra_keys == std::vector<std::string> {"level"});
    CHECK(loaded->pages[2].canvas == 0 && loaded->pages[2].name == "Browse" && loaded->pages[2].knobs == loaded->pages[0].knobs);
    // An action, not a value.
    auto* go = loaded->param("go");
    CHECK(go && go->trigger() && go->shown() == "PUSH" && !loaded->param("level")->trigger());
    // Each value as the module reports it once created.
    auto* attack = loaded->param("attack");
    CHECK(attack && attack->short_name == "ATK" && attack->label == "Attack" && attack->max == 2 && std::abs(attack->value - 0.1) < 1e-6);
    auto* wave = loaded->param("wave");
    CHECK(wave && wave->label == "Waveform");
    CHECK(wave && wave->kind == Kind::Enum && wave->value == 1 && wave->shown() == "Square" && wave->text() == "1");
    if (wave) {
        wave->turn(-1, false);
        CHECK(wave->text() == "0" && wave->shown() == "Sine");
        wave->turn(-5, false);
        CHECK(wave->value == 0);
        wave->take("Square"); // an answer by name
        CHECK(wave->value == 1);
    }
    auto* level = loaded->param("level");
    CHECK(level && std::abs(level->value - 0.5) < 1e-6);
    if (level) {
        level->turn(10, false);
        CHECK(std::abs(level->value - 0.6) < 1e-9 && level->text() == "0.6" && level->shown() == "60%");
        level->turn(1, true); // Shift: a tenth of a step
        CHECK(std::abs(level->value - 0.601) < 1e-9);
    }
    auto* voices = loaded->param("voices");
    CHECK(voices && voices->kind == Kind::Int && voices->value == 4);
    if (voices) { voices->turn(10, false); CHECK(voices->value == 8); }
    CHECK(loaded->preset_param == "preset" && loaded->preset_count == 10 && loaded->preset_name == "Fake 0");
    auto* preset = loaded->param("preset");
    CHECK(preset && preset->max == 9); // its max_param, preset_count, less one
    // What the host tells it of the tempo, through get_bpm() and through
    // schwung_move_info(), which it finds in the process.
    schwung::set_module_tempo(97.0f);
    CHECK(loaded->get_now("bpm") == "97" && loaded->get_now("tempo") == "97");
    schwung::set_module_tempo(120.0f);

    // Played as the audio thread plays it: notes, pressure, a parameter set
    // and reads answered on the next block.
    schwung::SynthPlayer player;
    CHECK(player.set_module(loaded.get()));
    AudioBlock in {}, out {};
    out.fill(0);
    player.render(in, out, 1.0f);
    CHECK(player.live() && peak_of(out) == 0);
    player.note_on(60, 127);
    out.fill(0);
    player.render(in, out, 1.0f);
    int32_t loud = peak_of(out);
    CHECK(loud > to_s32(0.1f));
    player.pressure(60, 127);
    player.ask("pressure");
    player.ask("note");
    out.fill(0);
    player.render(in, out, 1.0f);
    CHECK(peak_of(out) > loud);
    schwung::SynthPlayer::Answer answer;
    CHECK(player.answer(answer) && std::string(answer.key) == "pressure" && std::string(answer.value) == "127");
    CHECK(player.answer(answer) && std::string(answer.key) == "note" && std::string(answer.value) == "60");
    player.set("level", "0.25");
    player.ask("level");
    player.note_off(60);
    out.fill(0);
    player.render(in, out, 1.0f);
    CHECK(peak_of(out) == 0);
    CHECK(player.answer(answer) && std::string(answer.key) == "level" && std::string(answer.value) == "0.25");
    // More asks than the queues hold at once (a preset change asks Surge for
    // some 300 values): none dropped, each answered as room is made. The
    // preset's name, asked first, comes back among the first, not after them all.
    {
        for (int n = 0; n < 300; ++n) player.ask("value" + std::to_string(n));
        player.ask("value200"); // still waiting: asked once
        player.ask("preset_name", true);
        CHECK(player.waiting_asks() > 0);
        int answers = 0, name_at = -1;
        std::string name;
        for (int block = 0; block < 400 && (player.waiting_asks() || answers < 301); ++block) {
            player.render(in, out, 1.0f);
            while (player.answer(answer)) {
                if (std::string(answer.key) == "preset_name") { name = answer.value; name_at = answers; }
                ++answers;
            }
            player.send_asks(); // as the service does
        }
        CHECK(answers == 301 && !player.waiting_asks());
        CHECK(name == "Fake 0" && name_at >= 0 && name_at < 80);
        // A module replaced: its keys still waiting are forgotten.
        for (int n = 0; n < 100; ++n) player.ask("value" + std::to_string(n));
        CHECK(player.waiting_asks() > 0);
        player.drop_asks();
        CHECK(!player.waiting_asks());
        for (int block = 0; block < 40; ++block) {
            player.render(in, out, 1.0f);
            while (player.answer(answer)) {}
        }
    }
    // A call that holds the audio thread up is reported, with what it was.
    schwung::SynthPlayer::Slow slow;
    CHECK(!player.slow(slow)); // nothing slow so far
    player.set("stall", "3");
    player.render(in, out, 1.0f);
    CHECK(player.slow(slow) && std::string(slow.what) == "set stall=3" && slow.us >= 3000);
    // A source (a stream, no MIDI) plays on the player's own thread, ahead:
    // a stall of its holds that thread up, never the audio thread.
    {
        schwung::SynthPlayer streaming;
        loaded->source = true;
        CHECK(streaming.set_module(loaded.get()));
        streaming.note_on(60, 127); // to its thread, in order
        int32_t heard = 0;
        for (int block = 0; block < 60; ++block) {
            out.fill(0);
            streaming.render(in, out, 1.0f);
            heard = std::max(heard, peak_of(out));
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(heard > to_s32(0.05f)); // level 0.25, set above
        streaming.set("stall", "80"); // its thread waits 80 ms, past its 35 ms lead
        double slowest_ms = 0;
        // Until its lead has run out (a slow machine may take longer to get there).
        for (int block = 0; block < 30 || (block < 300 && !streaming.stream_late()); ++block) {
            auto begun = std::chrono::steady_clock::now();
            out.fill(0);
            streaming.render(in, out, 1.0f);
            slowest_ms = std::max(slowest_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count());
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(slowest_ms < 5);             // the audio thread was never held
        CHECK(streaming.stream_late() > 0); // and the stream ran dry for a moment instead
        schwung::SynthPlayer::Slow stalled;
        bool reported = false;
        bool small_reported = false;
        while (streaming.slow(stalled)) {
            reported |= std::string(stalled.what) == "set stall=80";
            small_reported |= stalled.us < schwung::SynthPlayer::source_slow_us;
        }
        CHECK(reported && !small_reported); // ahead of time, only a stall that eats into the lead
        // Let go: its thread hands the commands back, and the module.
        CHECK(streaming.set_module(nullptr));
        schwung::LoadedModule* back = nullptr;
        for (int tries = 0; tries < 100 && !back; ++tries) {
            streaming.render(in, out, 1.0f);
            back = streaming.retired();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(back == loaded.get());
        streaming.note_off(60);
        loaded->source = false;
    }
    loaded->api->on_midi(loaded->instance, std::array<uint8_t, 3> {0x80, 60, 0}.data(), 3, 0);

    // Let go: handed back, to be destroyed off the audio thread.
    CHECK(!player.retired());
    CHECK(player.set_module(nullptr));
    player.render(in, out, 1.0f);
    CHECK(!player.live() && player.retired() == loaded.get());
}

void test_schwung_display() {
    // Schwung's screen, rule by rule as its js_display.c has them
    // (schwung_display.h), then the same through the JS globals Schwung's
    // own screen code calls.
    using schwung::SchwungDisplay;
    auto lit = [](const SchwungDisplay& d) {
        std::vector<std::pair<int, int>> on;
        for (int y = 0; y < SchwungDisplay::height; ++y)
            for (int x = 0; x < SchwungDisplay::width; ++x)
                if (d.pixel(x, y)) on.emplace_back(x, y);
        return on;
    };
    using Points = std::vector<std::pair<int, int>>;
    SchwungDisplay d;
    // A line's pixels depend on the end it starts from.
    d.draw_line(0, 0, 2, 1, 1);
    CHECK((lit(d) == Points {{0, 0}, {1, 0}, {2, 1}}));
    d.clear();
    d.draw_line(2, 1, 0, 0, 1);
    CHECK((lit(d) == Points {{0, 0}, {1, 1}, {2, 1}}));
    d.clear();
    d.draw_line(5, 9, 5, 7, 1); // a vertical run, both ends in
    CHECK((lit(d) == Points {{5, 7}, {5, 8}, {5, 9}}));
    d.clear();
    d.draw_line(3, 3, 3, 3, 7); // any colour but 0 is white; a point is one pixel
    CHECK((lit(d) == Points {{3, 3}}));
    // Rectangles: nothing for a size <= 0; clipped at the edges.
    d.clear();
    d.fill_rect(0, 0, 0, 5, 1);
    d.fill_rect(0, 0, 5, -1, 1);
    d.draw_rect(0, 0, -2, 2, 1);
    CHECK(lit(d).empty());
    d.fill_rect(126, 62, 5, 5, 1);
    CHECK((lit(d) == Points {{126, 62}, {127, 62}, {126, 63}, {127, 63}}));
    d.clear();
    d.draw_rect(1, 1, 3, 3, 1);
    CHECK(lit(d).size() == 8 && !d.pixel(2, 2));
    // Circles: a point at r 0, a plus at r 1; the outline is one pixel per
    // row and per column, unioned; an arc runs clockwise from twelve o'clock.
    d.clear();
    d.fill_circle(10, 10, 0, 1);
    CHECK((lit(d) == Points {{10, 10}}));
    d.clear();
    d.fill_circle(10, 10, 1, 1);
    CHECK((lit(d) == Points {{10, 9}, {9, 10}, {10, 10}, {11, 10}, {10, 11}}));
    d.clear();
    d.draw_circle(20, 20, 4, 1);
    CHECK(d.pixel(20, 16) && d.pixel(24, 20) && d.pixel(20, 24) && d.pixel(16, 20) && !d.pixel(20, 20));
    d.clear();
    d.draw_arc(20, 20, 4, 0, 90, 1); // twelve to three o'clock
    CHECK(d.pixel(20, 16) && d.pixel(24, 20) && !d.pixel(16, 20) && !d.pixel(20, 24));
    d.clear();
    d.draw_arc(20, 20, 4, 450, 90, 1); // 450 is 90: three to six o'clock
    CHECK(d.pixel(24, 20) && d.pixel(20, 24) && !d.pixel(20, 16) && !d.pixel(16, 20));
    d.clear();
    d.draw_arc(20, 20, 4, 0, 0, 1);
    CHECK(lit(d).empty());

    // The font: Schwung's own (the Move's, or its table of it in the tests'
    // copy, tools/dependencies.py).
    if (!std::filesystem::exists(schwung::schwung_path(std::string(schwung::schwung_folder) + "/host/font.png"))) {
        std::cerr << "schwung display: no Schwung font (code_root), text skipped\n";
        return;
    }
    CHECK(d.text_width("Hi") == 10);    // H 5 + 1, i 3 + 1
    CHECK(d.text_width("\xc2\xb0") == 5); // UTF-8's lead byte has no glyph (1), then ° (3 + 1)
    CHECK(d.text_width("\xc3\xa4") == 2); // ä never draws
    CHECK(d.font_height() == 7);
    d.clear();
    d.print(4, 2, "!", 1); // trimmed to its ink, drawn from y down
    CHECK((lit(d) == Points {{4, 2}, {4, 3}, {4, 4}, {4, 5}, {4, 6}, {4, 8}}));
    d.fill_rect(0, 20, 20, 9, 1);
    d.print(1, 21, "!", 0); // only the ink is written: black on white
    CHECK(!d.pixel(1, 21) && d.pixel(2, 21) && d.pixel(0, 21));
    auto packed = d.packed(); // Schwung's packed screen: a byte a column of 8 rows
    CHECK(packed[4] == ((1 << 2) | (1 << 3) | (1 << 4) | (1 << 5) | (1 << 6)) && packed[128 + 4] == 1);

    // The globals, as Schwung's bindings answer: too few arguments draw
    // nothing (fill_rect needs five, print four); the line and circles
    // default to white; text_width counts as above.
    std::vector<std::string> sets;
    schwung::CanvasPage::Host host;
    host.get = [](const std::string&) { return std::string(); };
    host.set = [&](const std::string& key, const std::string& value) { sets.push_back(key + "=" + value); };
    std::string error;
    auto page = schwung::CanvasPage::load_source(R"(
        globalThis.canvas_overlay = { drawPage(ctx) {
            clear_screen();
            fill_rect(0, 0, 4, 4);
            fill_rect(0, 10, 2, 2, 1);
            print(10, 0, "A");
            print(10, 10, "A", 1);
            draw_line(30, 0, 30, 2);
            fill_circle(40, 5, 0);
            draw_arc(50, 10, 2, 0, 90);
            set_pixel(60, 0);
            set_pixel(60, 1, 1);
            ctx.setParam("width", String(text_width("Hi")));
            ctx.setParam("names", [fill_rect.name, print.name, draw_line.name].join());
            ctx.setParam("fonts", String(set_font("/no/such.png")) + "," + get_font_height());
        } };)", "globals.js", host, error);
    CHECK(page && error.empty());
    if (!page) { std::cerr << "globals.js: " << error << '\n'; return; }
    juce::Image screen(juce::Image::ARGB, 128, 64, true);
    {
        juce::Graphics g(screen);
        schwung::CanvasPage::Frame frame;
        frame.clear = false;
        page->draw(g, {}, frame);
    }
    const auto& on = page->screen();
    CHECK(!on.pixel(0, 0) && on.pixel(0, 10) && on.pixel(1, 11));       // four arguments: nothing
    CHECK(!on.pixel(12, 0) && on.pixel(12, 10));                        // three: nothing
    CHECK(on.pixel(30, 0) && on.pixel(30, 2) && on.pixel(40, 5));       // white by default
    CHECK(on.pixel(50, 8) && on.pixel(52, 10) && !on.pixel(48, 10));    // its quarter
    CHECK(!on.pixel(60, 0) && on.pixel(60, 1));                         // set_pixel needs three
    CHECK((sets == std::vector<std::string> {"width=10", "names=fill_rect,print,draw_line", "fonts=false,7"}));
}

void test_canvas_page() {
    // A module's own page script, hosted as Schwung hosts it.
    struct Calls { std::vector<std::string> sets; std::string title, initial, opened; int changed = 0; } calls;
    schwung::CanvasPage::Host host;
    host.get = [](const std::string& key) { return key == "level" ? std::string("0.42") : std::string(); };
    host.set = [&](const std::string& key, const std::string& value) { calls.sets.push_back(key + "=" + value); };
    host.text_entry = [&](const std::string& title, const std::string& initial) { calls.title = title; calls.initial = initial; };
    host.open_file = [&](const std::string& path) { calls.opened = path; };
    host.changed = [&] { ++calls.changed; };
    std::string error;
    auto page = schwung::CanvasPage::load("tests/schwung/fake_module/page.js", host, error);
    CHECK(page && error.empty());
    if (!page) { std::cerr << "page.js: " << error << '\n'; return; }
    juce::Image screen(juce::Image::ARGB, 128, 64, true);
    {
        juce::Graphics g(screen);
        page->draw(g, {{"level", "0.5"}});
    }
    CHECK(page->pixel(0, 0) && page->pixel(9, 9) && !page->pixel(10, 10)); // its block
    CHECK(page->pixel(50, 30) && !page->pixel(42, 30));                     // the value it was given, not asked for
    CHECK(page->pixel(1, 41));                                              // QuickJS's std module, imported
    CHECK(screen.getPixelAt(0, 0).getBrightness() > 0.5f && screen.getPixelAt(64, 50).getBrightness() < 0.5f);
    page->midi(0xb0, 14, 1);
    page->midi(0xb0, 3, 127);
    CHECK((calls.sets == std::vector<std::string> {"level=0.9"}) && calls.title == "Search" && calls.initial == "ab");
    page->text_entered("drums", false);
    page->text_entered("ignored", true);
    CHECK(calls.sets.size() == 2 && calls.sets[1] == "searched=drums");
    CHECK(page->back());  // a level up
    CHECK(!page->back()); // at its top
    CHECK(calls.changed == 6); // each gesture, not the draw
    // What the page keeps in ctx.state goes with the module and comes back
    // onto a new page: here a level down, as it was left.
    page->midi(0xb0, 3, 127);
    auto kept = page->saved_state();
    CHECK(kept.find("\"depth\":1") != std::string::npos);
    auto again = schwung::CanvasPage::load("tests/schwung/fake_module/page.js", host, error);
    CHECK(again != nullptr);
    if (again) {
        CHECK(again->saved_state().empty()); // nothing kept yet
        again->restore_state("not json");
        again->restore_state("[1, 2]");
        again->restore_state(kept);
        CHECK(again->back() && !again->back());
        CHECK(again->saved_state() == "{\"depth\":0}");
    }
    // A script that throws is reported and not called again; one that does
    // not parse, or sets no page, is refused.
    std::filesystem::create_directories("build/test-pages");
    std::ofstream("build/test-pages/throws.js") << "let n = 0; globalThis.canvas_overlay = { drawPage(ctx) { n++; ctx.setParam('n', String(n)); throw new Error('boom'); } };\n";
    std::ofstream("build/test-pages/broken.js") << "globalThis.canvas_overlay = { drawPage( };\n";
    std::ofstream("build/test-pages/none.js") << "const x = 1;\n";
    calls.sets.clear();
    auto throws = schwung::CanvasPage::load("build/test-pages/throws.js", host, error);
    CHECK(throws != nullptr);
    if (throws) {
        juce::Graphics g(screen);
        throws->draw(g, {});
        throws->draw(g, {});
        CHECK((calls.sets == std::vector<std::string> {"n=1"}));
    }
    CHECK(!schwung::CanvasPage::load("build/test-pages/broken.js", host, error) && !error.empty());
    CHECK(!schwung::CanvasPage::load("build/test-pages/none.js", host, error) && has(error, "canvas_overlay"));
    CHECK(!schwung::CanvasPage::load("build/test-pages/missing.js", host, error));
    // What a draw is told, as Schwung's shadow UI tells it: one script draws
    // several pages and tells them apart by the key (Schimera's four), lays
    // itself out from ctx.width and ctx.height, and is given its knobs.
    std::ofstream("build/test-pages/frame.js")
        << "globalThis.canvas_overlay = { drawPage(ctx, o) {\n"
           "  if (o.key !== 'shape') return;\n"
           "  ctx.setParam('seen', [o.key, o.width, o.height, ctx.width, ctx.height, o.keys.join('|'), o.values.jaw, o.base.jaw, o.touched].join(','));\n"
           "  ctx.setPixel(ctx.width - 1, ctx.height - 1, 1);\n"
           "} };\n";
    calls.sets.clear();
    auto framed = schwung::CanvasPage::load("build/test-pages/frame.js", host, error);
    CHECK(framed != nullptr);
    if (framed) {
        juce::Graphics g(screen);
        schwung::CanvasPage::Frame frame;
        frame.key = "line";
        framed->draw(g, {}, frame);
        CHECK(calls.sets.empty() && !framed->pixel(127, 63)); // another page's key: it draws nothing
        frame.key = "shape";
        frame.keys = {"jaw", "lips"};
        frame.height = 47;
        framed->draw(g, {{"jaw", "0.25"}}, frame);
        CHECK((calls.sets == std::vector<std::string> {"seen=shape,128,47,128,47,jaw|lips,0.25,0.25,-1"}));
        CHECK(framed->pixel(127, 46) && !framed->pixel(127, 63));
    }
}

// ---------------------------------------------------------------- the device

// The device's defaults (use_device() with every function null): Schwung's paths as named, no folders, nothing sent or
// counted, no light, no reader, a library opened where it is. Then Schwung's folder where a device keeps it: its code
// (shared/, shadow/, host/) in one place, its own files in another, any other path as it is.
void test_device_paths() {
    schwung::use_device(schwung::Device {});
    const auto& d = schwung::device();
    CHECK(std::string(d.tag) == "SCHWUNG" && d.data_root().empty() && d.modules_root().empty() && d.code_root().empty());
    // Its plain fields off (the Move's): no MIDI FX slots, no clock to sounds, no manager, no internet asked of a cable.
    CHECK(!d.midi_fx && !d.sounds_clocked && !d.on_card && !d.shared_internet);
    const uint8_t note[3] {0x90, 60, 100};
    CHECK(d.send_midi(note, 3, 0) == 0 && d.midi_sent() == 0 && !d.reader_on());
    CHECK(d.light(5) == schwung::light_none && d.knob_light(5) == schwung::light_none);
    schwung::ModuleInfo info;
    info.dsp = "/somewhere/dsp.so";
    info.dir = "/somewhere";
    std::string library = info.dsp, folder = info.dir, why;
    CHECK(d.stage(info, library, folder, why) && library == info.dsp && folder == info.dir && why.empty());
    d.unstage(library);
    d.lock_code();
    d.prefault_stack();
    CHECK(schwung::schwung_path("/data/UserData/schwung/shared/a.mjs") == "/data/UserData/schwung/shared/a.mjs");
    CHECK(schwung::schwung_path("/data/UserData/schwung/presets") == "/data/UserData/schwung/presets");

    schwung::Device moved;
    moved.tag = "TEST";
    moved.code_root = [] { return std::string("/code"); };
    moved.data_root = [] { return std::string("/own"); };
    moved.light = [](int palette) { return uint32_t(palette); };
    schwung::use_device(moved);
    CHECK(std::string(schwung::device().tag) == "TEST");
    CHECK(schwung::device().knob_light(7) == 7u); // a ring lit as a pad, unless told otherwise
    CHECK(schwung::schwung_path("/data/UserData/schwung/shared/param_pages/page_controller.mjs") == "/code/shared/param_pages/page_controller.mjs");
    CHECK(schwung::schwung_path("/data/UserData/schwung/shadow") == "/code/shadow");
    CHECK(schwung::schwung_path("/data/UserData/schwung/host/font.png") == "/code/host/font.png");
    CHECK(schwung::schwung_path("/data/UserData/schwung/module_lists.json") == "/own/module_lists.json");
    CHECK(schwung::schwung_path("/data/UserData/schwung/modules/sound_generators/fake") == "/own/modules/sound_generators/fake");
    CHECK(schwung::schwung_path("/data/UserData/schwung/sharedness") == "/own/sharedness");
    CHECK(schwung::schwung_path("/data/UserData/schwung") == "/own");
    CHECK(schwung::schwung_path("/data/UserData/schwungs/x") == "/data/UserData/schwungs/x");
    CHECK(schwung::schwung_path("shared/a.mjs") == "shared/a.mjs");
    schwung::use_device(tests_device());
}

// A module's MIDI out (midi_send_external: USB-MIDI packets) handed to the device a message at a time, on the cable
// the module named, the packets that carry none (CIN 0 and 1) skipped; the device told whether the thread plays
// modules (the Move queues those apart, never waiting). A refusal stops the rest, and the module is told how many went.
struct SentMidi { std::vector<uint8_t> bytes; int cable = -1; bool playing = false; };
std::vector<SentMidi> sent_midi;
size_t midi_room = 100;
void test_device_midi_out() {
    schwung::Device device = tests_device();
    device.send_midi = [](const uint8_t* bytes, int size, int cable) {
        if (sent_midi.size() >= midi_room) return 0;
        sent_midi.push_back({std::vector<uint8_t>(bytes, bytes + size), cable, schwung::plays_modules()});
        return 1;
    };
    schwung::use_device(device);
    setenv("FAKE_MODULE_ECHO", "1", 1);
    auto found = schwung::scan_modules("build/test-modules");
    std::string error;
    auto loaded = found.empty() ? nullptr : schwung::LoadedModule::load(found[0], error);
    unsetenv("FAKE_MODULE_ECHO");
    CHECK(loaded);
    if (!loaded) { schwung::use_device(tests_device()); return; }
    std::thread([&] { // a thread of its own (the module's, a page's): not one that plays modules
        loaded->set_now("midi_out", "09903c64" "00000000" "10000000" "28803c00" "0bb00740");
        CHECK(loaded->get_now("midi_out") == "3");
    }).join();
    CHECK(sent_midi.size() == 3);
    if (sent_midi.size() == 3) {
        CHECK((sent_midi[0].bytes == std::vector<uint8_t> {0x90, 0x3c, 0x64}) && sent_midi[0].cable == 0 && !sent_midi[0].playing);
        CHECK((sent_midi[1].bytes == std::vector<uint8_t> {0x80, 0x3c, 0x00}) && sent_midi[1].cable == 2);
        CHECK((sent_midi[2].bytes == std::vector<uint8_t> {0xb0, 0x07, 0x40}) && sent_midi[2].cable == 0);
    }
    std::thread([&] { // an audio thread: the stand-in echoes the note it plays
        schwung::module_audio_thread();
        const uint8_t on[3] {0x90, 64, 90};
        loaded->api->on_midi(loaded->instance, on, 3, 0);
    }).join();
    CHECK(sent_midi.size() == 4 && sent_midi.back().playing && (sent_midi.back().bytes == std::vector<uint8_t> {0x90, 64, 90}));
    midi_room = sent_midi.size() + 1; // one more taken, then refused
    std::thread([&] {
        loaded->set_now("midi_out", "09903c64" "09903d64" "09903e64");
        CHECK(loaded->get_now("midi_out") == "1");
    }).join();
    CHECK(sent_midi.size() == 5);
    loaded.reset();
    sent_midi.clear();
    midi_room = 100;
    schwung::use_device(tests_device());
}

// A library opened elsewhere (Device::stage): dlopen() gets the device's library and the module is told the device's
// folder; a refusal opens nothing and says why; a library that cannot be opened is handed back (unstage).
std::string staged_library, unstaged_library;
void test_device_stage() {
    std::filesystem::remove_all("build/test-staged");
    std::filesystem::create_directories("build/test-staged/folder");
    std::filesystem::copy_file("build/test-modules/sound_generators/fake/dsp.so", "build/test-staged/copy.so");
    schwung::Device device = tests_device();
    device.stage = [](const schwung::ModuleInfo& module, std::string& library, std::string& folder, std::string& why) {
        if (module.id == "refused") { why = "not here"; return false; }
        library = staged_library;
        folder = "build/test-staged/folder";
        return true;
    };
    device.unstage = [](const std::string& library) { unstaged_library = library; };
    schwung::use_device(device);
    auto found = schwung::scan_modules("build/test-modules");
    CHECK(found.size() == 1);
    if (found.empty()) { schwung::use_device(tests_device()); return; }
    std::string error;
    staged_library = std::filesystem::absolute("build/test-staged/copy.so").string();
    auto loaded = schwung::LoadedModule::load(found[0], error);
    CHECK(loaded && error.empty() && unstaged_library.empty());
    if (loaded) {
        std::ifstream maps("/proc/self/maps");
        std::string mapped((std::istreambuf_iterator<char>(maps)), std::istreambuf_iterator<char>());
        CHECK(has(mapped, staged_library));
        CHECK(loaded->get_now("dir") == "build/test-staged/folder");
        CHECK(loaded->info().dsp == found[0].dsp); // the module is still where it is, as the rack names it
    }
    staged_library = std::filesystem::absolute("build/test-staged/missing.so").string();
    CHECK(!schwung::LoadedModule::load(found[0], error) && !error.empty() && unstaged_library == staged_library);
    auto refused = found[0];
    refused.id = "refused";
    error.clear();
    CHECK(!schwung::LoadedModule::load(refused, error) && error == "not here");
    CHECK(!schwung::LoadedModule::load_audio_fx(refused, error) && error == "not here");
    schwung::use_device(tests_device());
}

// The plug-in kind on a device that gives it nothing (use_device() with every function null, as a product that names
// no folder): registered under Schwung's own tag, it lists no folders, and the stand-in synth opened from its folder
// loads, plays a note, draws (blank: no screen code, so no pages) and takes the controls, keeps its values, lights
// nothing, and its MIDI out (asked to echo) is refused without harm.
void test_null_device() {
    schwung::use_device(schwung::Device {});
    schwung::register_modules();
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind && kind->describe && kind->open && kind->folders && kind->report);
    if (!kind || !kind->describe || !kind->open || !kind->folders || !kind->report) { schwung::use_device(tests_device()); return; }
    CHECK(kind->folders("").empty());
    melodee::PluginFile file;
    file.path = "build/test-modules/sound_generators/fake";
    CHECK(kind->describe(file.path, file) && file.instrument == 1 && file.why.empty() && file.name == "Fake Synth");
    std::string why;
    CHECK(!kind->open(file, 48000.0, 128, why) && !why.empty()); // 44.1 kHz only, as Schwung calls a module
    why.clear();
    setenv("FAKE_MODULE_ECHO", "1", 1);
    auto plugin = kind->open(file, 44100.0, 128, why);
    unsetenv("FAKE_MODULE_ECHO");
    CHECK(plugin && why.empty());
    if (!plugin) { schwung::use_device(tests_device()); return; }
    plugin->prepareToPlay(44100.0, 128);
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
    float peak = 0;
    std::thread([&] { // as the rack's audio thread
        for (int block = 0; block < 8; ++block) {
            buffer.clear();
            plugin->processBlock(buffer, midi);
            midi.clear();
            peak = std::max(peak, buffer.getMagnitude(0, 0, 128));
        }
    }).join();
    CHECK(peak > 0.05f);
    auto* screen = dynamic_cast<melodee::ScreenSource*>(plugin.get());
    CHECK(screen && !screen->hasScreen());
    if (screen) {
        std::vector<uint32_t> pixels(128 * 64, 0x123456u);
        sample_screen_frame frame {};
        frame.pixels = pixels.data();
        frame.width = 128;
        frame.height = 64;
        frame.stride = 128;
        frame.area = SAMPLE_SCREEN_PAGE;
        frame.redraw_all = 1;
        bool changed = false;
        CHECK(screen->screenDraw(frame, changed));
        CHECK(std::all_of(pixels.begin(), pixels.end(), [](uint32_t p) { return p == 0; }));
        bool used = false;
        melodee::ScreenInput wheel;
        wheel.key = melodee::ScreenKey::Wheel;
        wheel.value = 1;
        CHECK(screen->screenEvent(wheel, used));
        melodee::ScreenInput back;
        back.key = melodee::ScreenKey::Back;
        CHECK(screen->screenEvent(back, used) && !used); // no pages to go up in: the shell leaves
        melodee::ScreenLights lights;
        CHECK(!screen->screenLights(lights));
    }
    juce::MemoryBlock state;
    plugin->getStateInformation(state);
    CHECK(state.getSize() > 0);
    plugin->setStateInformation(state.getData(), int(state.getSize()));
    CHECK(has(kind->report(*plugin), "midi_out=0"));
    // Its state given to a second one (a project opened, a module opened again): its preset first, then its values
    // over it, never the preset again after them. The stand-in's preset sets its level, so it would play silent.
    {
        auto again = kind->open(file, 44100.0, 128, why);
        CHECK(again != nullptr);
        if (again) {
            again->setStateInformation(state.getData(), int(state.getSize()));
            again->prepareToPlay(44100.0, 128);
            float heard = 0;
            std::thread([&] {
                juce::MidiBuffer note;
                note.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
                for (int block = 0; block < 8; ++block) {
                    buffer.clear();
                    again->processBlock(buffer, note);
                    note.clear();
                    heard = std::max(heard, buffer.getMagnitude(0, 0, 128));
                }
            }).join();
            CHECK(heard > 0.05f);
            again->releaseResources();
        }
    }
    // Its preset as the project keeps it, the one it plays with each value as it plays it, however it was picked: on
    // its Preset card (the hosted parameter, set on the module in its block), then a value turned after it, or as a
    // program; and a project saved before that was so (melodee-move's: the preset it was on before kept, the newer one
    // among the values, read before it was picked). Opened again, each sounds as it did. The stand-in's preset sets
    // its level: its loudness is the level's.
    auto loudness = [&](juce::AudioPluginInstance& p) {
        float heard = 0;
        std::thread([&] {
            juce::AudioBuffer<float> out(2, 128);
            juce::MidiBuffer note;
            note.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
            for (int block = 0; block < 8; ++block) {
                out.clear();
                p.processBlock(out, note);
                note.clear();
                heard = std::max(heard, out.getMagnitude(0, 0, 128));
            }
            note.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
            p.processBlock(out, note);
        }).join();
        std::this_thread::sleep_for(std::chrono::milliseconds(60)); // no block now: a call goes to the module itself
        return heard;
    };
    auto at_level = [](double level) { return float(std::trunc(level * 100.0 / 127.0 * 12000.0) / 32768.0); };
    auto kept_of = [](juce::AudioPluginInstance& p) {
        juce::MemoryBlock block;
        p.getStateInformation(block);
        return block.toString().toStdString();
    };
    auto reopened = [&](const std::string& kept, int& program) {
        std::string not_opened;
        auto again = kind->open(file, 44100.0, 128, not_opened);
        if (!again) return -1.0f;
        again->setStateInformation(kept.data(), int(kept.size()));
        again->prepareToPlay(44100.0, 128);
        program = again->getCurrentProgram();
        const float heard = loudness(*again);
        again->releaseResources();
        return heard;
    };
    auto card_of = [](juce::AudioPluginInstance& p, const juce::String& key) -> juce::AudioProcessorParameter* {
        for (auto* each : p.getParameters())
            if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*>(each); hosted && hosted->getParameterID() == key) return each;
        return nullptr;
    };
    {
        auto picked = kind->open(file, 44100.0, 128, why);
        CHECK(picked != nullptr);
        if (picked) {
            picked->prepareToPlay(44100.0, 128);
            int program = -1;
            auto* preset_card = card_of(*picked, "preset");
            auto* level_card = card_of(*picked, "level");
            CHECK(preset_card && level_card);
            if (preset_card && level_card) {
                preset_card->setValue(3.0f / 9.0f); // its range: 0 to its count less one
                const float played = loudness(*picked);
                CHECK(std::abs(played - at_level(0.3)) < 0.002f);
                CHECK(std::abs(reopened(kept_of(*picked), program) - played) < 0.002f && program == 3);
                level_card->setValue(0.7f);
                const float turned = loudness(*picked);
                CHECK(std::abs(turned - at_level(0.7)) < 0.002f);
                CHECK(std::abs(reopened(kept_of(*picked), program) - turned) < 0.002f && program == 3);
            }
            picked->setCurrentProgram(4);
            const float programmed = loudness(*picked);
            CHECK(std::abs(programmed - at_level(0.4)) < 0.002f);
            CHECK(std::abs(reopened(kept_of(*picked), program) - programmed) < 0.002f && program == 4);
            picked->releaseResources();
        }
        int program = -1;
        const std::string older = R"({"values": {"level": "0.5", "wave": "1", "voices": "4", "preset": "3", "attack": "0.1"}, "preset": 0})";
        CHECK(std::abs(reopened(older, program) - at_level(0.3)) < 0.002f && program == 3);
    }
    plugin->releaseResources();
    plugin.reset();
    schwung::use_device(tests_device());
}

// A MIDI message out of a MIDI effect: the frame from the first block's start, the status, the key.
using Sent = std::tuple<unsigned, uint8_t, uint8_t>;
using SentList = std::vector<Sent>;

// Every note on has its off after it, by the end.
bool ended(const SentList& sent) {
    std::array<int, 128> sounding {};
    for (const auto& [at, status, key] : sent) {
        (void)at;
        if (status == 0x90) ++sounding[key & 127];
        else if (status == 0x80 && sounding[key & 127] > 0) --sounding[key & 127];
    }
    return std::all_of(sounding.begin(), sounding.end(), [](int n) { return n == 0; });
}

void print(const SentList& sent) {
    for (const auto& [at, status, key] : sent) std::cerr << "  " << at << ": " << std::hex << int(status) << std::dec << ' ' << int(key) << '\n';
}

// A play head for a MIDI effect: where the song is at the block's start.
struct Head final : juce::AudioPlayHead {
    juce::Optional<PositionInfo> getPosition() const override { return info; }
    PositionInfo info;
};

// Schwung's MIDI effects (midi_fx.h), against the stand-in arpeggiator (tests/schwung/fake_midi_fx): blocks of 128 at the
// device's 48 kHz, 120 BPM, so a quarter is 24000 frames, the clock's pulse 1000 and a sixteenth 6000. A chord in gives
// its notes at their frames: the first key at once, each sixteenth of the clock from Start the next, the one before
// ended. All Notes Off (a slot's silence()) lets go of each key it holds, so its note ends; Stop sends Stop, and its
// note ends there; stopped, tick() counts the steps out at the device's rate, and the last key let go of ends the
// last. Play again from another place than where it stopped: Start. Sixteen messages a call at most, whatever it says it sent. Then
// the same through the plug-in kind on a thread of its own as the rack's: described as a MIDI FX (no insert), opened at
// 48 kHz, its tempo and clock status those of its play head, nothing allocated in its blocks, its knob and pages.
void test_midi_fx() {
    { // the allocation check itself: it sees one
        allocations = 0;
        counting = true;
        void* volatile made = std::malloc(64);
        counting = false;
        std::free(made);
        CHECK(allocations == 1);
    }
    schwung::set_module_tempo(120.0f);
    schwung::set_module_transport(false, 0, 4, 4);
    const std::string root = "build/test-modules";
    auto found = schwung::scan_modules(root, "midi_fx");
    CHECK(found.size() == 1);
    if (found.size() != 1) return;
    CHECK(found[0].id == "fake-arp" && found[0].name == "Fake Arp" && found[0].abbrev == "FARP" && found[0].dsp == root + "/midi_fx/fake-arp/dsp.so");
    std::string error;
    auto loaded = schwung::LoadedModule::load_midi_fx(found[0], error);
    CHECK(loaded && error.empty());
    if (!loaded) { std::cerr << "fake MIDI effect: " << error << '\n'; return; }
    CHECK(loaded->midi_api && !loaded->api && !loaded->fx_api && loaded->param("octave") && !loaded->source);
    CHECK(loaded->chain_knobs() == std::vector<std::string> {"octave"});

    SentList sent;
    unsigned block = 0;
    double quarters = 0;
    schwung::MidiFxPlayer player(*loaded->midi_api, loaded->instance);
    melodee::NoteOutput out;
    auto play = [&](bool playing, const SentList& in = {}) {
        out.clear();
        counting = true;
        player.begin(128, 48000.0, schwung::MidiFxTransport {playing, quarters, 120.0}, out);
        for (const auto& [at, status, key] : in) {
            const uint8_t bytes[3] {status, key, uint8_t(status == 0x90 ? 100 : 0)};
            player.message(at, bytes, 3);
        }
        player.end();
        counting = false;
        for (const auto& n : out) sent.emplace_back(block * 128 + n.at, n.status, n.data1);
        ++block;
        if (playing) quarters += 128.0 / 24000.0;
    };
    auto since = [&](size_t from) { return SentList(sent.begin() + long(std::min(from, sent.size())), sent.end()); };
    allocations = 0;
    play(true, {{10, 0x90, 60}, {20, 0x90, 64}, {30, 0x90, 67}});
    while (block < 100) play(true);
    const SentList chord {{10, 0x90, 60}, {6000, 0x80, 60}, {6000, 0x90, 64}, {12000, 0x80, 64}, {12000, 0x90, 67}};
    CHECK(sent == chord);
    if (sent != chord) print(sent);
    // Its clock: a pulse every 1000 frames from the first, 13 before 12800; one Start; tick() at the device's rate.
    CHECK(loaded->get_now("clocks") == "13" && loaded->get_now("starts") == "1" && loaded->get_now("held") == "3");
    CHECK(loaded->get_now("rate") == "48000" && loaded->get_now("frames") == "128");
    // The slot silenced (bypassed, removed): All Sound Off and All Notes Off on every channel, at its first frame.
    size_t from = sent.size();
    SentList silence;
    for (uint8_t channel = 0; channel < 16; ++channel) {
        silence.emplace_back(0, uint8_t(0xb0 | channel), 120);
        silence.emplace_back(0, uint8_t(0xb0 | channel), 123);
    }
    play(true, silence);
    CHECK(since(from) == (SentList {{100 * 128 + 127, 0x80, 67}}) && loaded->get_now("held") == "0" && ended(sent));
    // Stop, a key held: its note ends at once; stopped, the steps go on at the device's rate (47 blocks of 128 make the
    // first sixteenth); the key let go of, its last note ends.
    from = sent.size();
    play(true, {{5, 0x90, 72}});
    play(false);
    CHECK(since(from) == (SentList {{101 * 128 + 5, 0x90, 72}, {102 * 128, 0x80, 72}}) && loaded->get_now("stops") == "1");
    from = sent.size();
    while (block < 149) play(false);
    CHECK(since(from) == (SentList {{148 * 128 + 127, 0x90, 72}}));
    from = sent.size();
    play(false, {{0, 0x80, 72}});
    CHECK(since(from) == (SentList {{149 * 128 + 127, 0x80, 72}}) && ended(sent));
    // Play again elsewhere than where it stopped (the play head moved meanwhile): Start, not Continue, so that its
    // count of pulses starts again with the song's place.
    quarters = 2.0;
    play(true);
    CHECK(loaded->get_now("continues") == "0" && loaded->get_now("starts") == "2");
    // More than a call may send: the first sixteen.
    loaded->set_now("flood", "1");
    from = sent.size();
    play(true, {{3, 0x90, 50}});
    CHECK(since(from).size() == 16 && std::all_of(sent.begin() + long(from), sent.end(), [](const Sent& s) { return std::get<1>(s) == 0xa0; }));
    loaded->set_now("flood", "0");
    play(true, {{0, 0x80, 50}});
    CHECK(allocations == 0);
    loaded.reset();

    // Through the plug-in kind, as the rack has it.
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr);
    if (!kind) return;
    melodee::PluginFile file;
    file.path = root + "/midi_fx/fake-arp";
    CHECK(kind->describe(file.path, file) && file.name == "Fake Arp" && file.note_fx == 1 && file.instrument == 0 && file.fixed_rate == 0
          && file.why.empty());
    file.format = melodee::PluginFormat::Device; // as the picker lists it (describe_plugin())
    CHECK(melodee::note_fx_why(file).empty() && melodee::insert_why(file) == "MIDI FX only");
    melodee::PluginFile synth;
    synth.format = melodee::PluginFormat::Device;
    CHECK(kind->describe(root + "/sound_generators/fake", synth) && synth.note_fx == 0 && !melodee::note_fx_why(synth).empty()
          && melodee::insert_why(synth).empty());
    std::string why;
    auto fx = kind->open(file, 48000.0, 128, why);
    CHECK(fx && why.empty());
    if (!fx) { std::cerr << "fake MIDI effect: " << why << '\n'; return; }
    fx->prepareToPlay(48000.0, 128);
    auto* sender = dynamic_cast<melodee::NoteSender*>(fx.get());
    CHECK(sender && sender->sendsNotes() && fx->acceptsMidi() && fx->producesMidi() && fx->isMidiEffect());
    CHECK(fx->getTotalNumInputChannels() == 0 && fx->getTotalNumOutputChannels() == 0);
    juce::AudioProcessorParameter* octave = nullptr;
    for (auto* p : fx->getParameters())
        if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*>(p); hosted && hosted->getParameterID() == "octave") octave = p;
    CHECK(octave != nullptr);
    Head head;
    head.info.setBpm(120.0);
    head.info.setTimeSignature(juce::AudioPlayHead::TimeSignature {4, 4});
    fx->setPlayHead(&head);
    schwung::set_module_tempo(97.0f); // what the play head says comes in its place
    schwung::set_module_transport(false, 0, 4, 4);
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    midi.ensureSize(16384); // as the rack makes room for a slot's notes
    sent.clear();
    allocations = 0;
    std::thread([&] { // as the rack's audio thread
        quarters = 0;
        auto run = [&](unsigned b, bool playing, const SentList& in) {
            head.info.setIsPlaying(playing);
            head.info.setPpqPosition(quarters);
            midi.clear();
            for (const auto& [at, status, key] : in) {
                const uint8_t bytes[3] {status, key, uint8_t(status == 0x90 ? 100 : 0)};
                midi.addEvent(bytes, 3, int(at));
            }
            counting = true;
            fx->processBlock(buffer, midi);
            counting = false;
            for (const auto m : midi) sent.emplace_back(b * 128 + unsigned(m.samplePosition), m.data[0], m.data[1]);
            if (playing) quarters += 128.0 / 24000.0;
        };
        run(0, true, {{10, 0x90, 60}, {20, 0x90, 64}, {30, 0x90, 67}});
        for (unsigned b = 1; b < 100; ++b) run(b, true, {});
        run(100, true, silence);
        run(101, true, {{5, 0x90, 72}});
        for (unsigned b = 102; b < 149; ++b) run(b, false, {});
        run(149, false, {{0, 0x80, 72}});
        if (octave) octave->setValue(0.5f); // an octave up, set in its next block
        run(150, false, {{7, 0x90, 60}});
        run(151, false, {{0, 0x80, 60}});
    }).join();
    const SentList whole {{10, 0x90, 60}, {6000, 0x80, 60}, {6000, 0x90, 64}, {12000, 0x80, 64}, {12000, 0x90, 67},
                          {100 * 128 + 127, 0x80, 67}, {101 * 128 + 5, 0x90, 72}, {102 * 128, 0x80, 72}, {148 * 128 + 127, 0x90, 72},
                          {149 * 128 + 127, 0x80, 72}, {150 * 128 + 7, 0x90, 72}, {151 * 128 + 127, 0x80, 72}};
    CHECK(sent == whole && ended(sent));
    if (sent != whole) print(sent);
    CHECK(allocations == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(60)); // no block now: a call goes to the module itself
    CHECK(has(kind->report(*fx), "bpm=120,clock=1")); // stopped at its last block, at its play head's tempo
    juce::MemoryBlock state;
    fx->getStateInformation(state);
    CHECK(has(state.toString().toStdString(), "\"octave\": \"1\""));
    // Its pages, as Schwung's screen code draws a MIDI effect's.
    auto* screen = dynamic_cast<melodee::ScreenSource*>(fx.get());
    CHECK(screen && screen->hasScreen());
    if (screen && screen->hasScreen()) {
        std::vector<uint32_t> pixels(128 * 64, 0);
        sample_screen_frame frame {};
        frame.pixels = pixels.data();
        frame.width = 128;
        frame.height = 64;
        frame.stride = 128;
        frame.area = SAMPLE_SCREEN_PAGE;
        frame.redraw_all = 1;
        bool changed = false, drawn = false;
        for (int n = 0; n < 20 && !drawn; ++n) {
            drawn = screen->screenDraw(frame, changed) && std::any_of(pixels.begin(), pixels.end(), [](uint32_t p) { return p != 0; });
            frame.redraw_all = 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(drawn);
    }
    fx->releaseResources();
    fx.reset();
    schwung::set_module_tempo(120.0f);
}

// The clock as the song moves, the stand-in told to answer each pulse (a key pressure at its frame), at 48 kHz in blocks
// of 128: from the top at 120 BPM a pulse each 1000 frames, then at 90 BPM each 1333 1/3 from the last; the play head
// moved while it plays, a pulse from the next of the new place; a loop's end inside a block, a pulse each 1000 frames
// across it. Stopped and played again where it stopped: Continue, its pulses on as before; played from elsewhere, and
// the first block of one loaded while the song plays: Start. A block it is not called in (ModuleCalls::begin() said no):
// what came is sent at the next one's start, an off for the key it plays then, two-byte messages as two bytes. And a
// module with neither process_midi nor tick, as Schwung's chain skips them: the notes go past it.
void test_midi_fx_clock() {
    const std::string root = "build/test-modules";
    const auto found = schwung::scan_modules(root, "midi_fx");
    CHECK(found.size() == 1);
    if (found.size() != 1) return;
    std::string error;
    auto loaded = schwung::LoadedModule::load_midi_fx(found[0], error);
    CHECK(loaded != nullptr);
    if (!loaded) return;
    loaded->set_now("tell", "1");
    SentList sent;
    unsigned block = 0;
    double quarters = 0, bpm = 120, loop_from = 0, loop_to = 0;
    melodee::NoteOutput out;
    auto player = std::make_unique<schwung::MidiFxPlayer>(*loaded->midi_api, loaded->instance);
    auto play = [&](bool playing, const SentList& in = {}) {
        out.clear();
        counting = true;
        player->begin(128, 48000.0, schwung::MidiFxTransport {playing, quarters, bpm}, out);
        for (const auto& [at, status, key] : in) {
            const uint8_t bytes[3] {status, key, uint8_t(status == 0x90 ? 100 : 0)};
            player->message(at, bytes, 3);
        }
        player->end();
        counting = false;
        for (const auto& n : out) sent.emplace_back(block * 128 + n.at, n.status, n.data1);
        ++block;
        if (!playing) return;
        quarters += 128.0 * bpm / 60.0 / 48000.0;
        if (loop_to > loop_from && quarters >= loop_to) quarters -= loop_to - loop_from; // as the rack's play head has it
    };
    auto pulses = [&](unsigned from_block) { // the frames of the pulses it was sent, from a block on
        std::vector<unsigned> frames;
        for (const auto& [at, status, key] : sent) if (status == 0xa0 && at >= from_block * 128) frames.push_back(at);
        return frames;
    };
    auto every = [](unsigned first, unsigned before, unsigned gap) { std::vector<unsigned> v; for (unsigned f = first; f < before; f += gap) v.push_back(f); return v; };
    allocations = 0;
    // From the top at 120 BPM; 90 from the 21st block (2560 frames, 2.56 pulses in).
    while (block < 20) play(true);
    bpm = 90;
    while (block < 70) play(true);
    CHECK((pulses(0) == std::vector<unsigned> {0, 1000, 2000, 3147, 4480, 5813, 7147, 8480}));
    if (pulses(0).size() != 8) for (unsigned f : pulses(0)) std::cerr << "  pulse at " << f << '\n';
    // Moved, at 120 BPM: to a quarter of a pulse after the 96th, in a loop from the 4th quarter to the 5th. Its next
    // pulse three quarters of one later, then each 1000 frames, the loop's end (the 255th block's 70th frame) too.
    bpm = 120;
    quarters = 4.0 + 0.25 / 24.0;
    loop_from = 4.0;
    loop_to = 5.0;
    while (block < 300) play(true);
    CHECK(pulses(70) == every(70 * 128 + 750, 300 * 128, 1000));
    if (pulses(70) != every(70 * 128 + 750, 300 * 128, 1000)) for (unsigned f : pulses(70)) std::cerr << "  pulse at " << f << '\n';
    CHECK(loaded->get_now("starts") == "1" && loaded->get_now("continues") == "0" && loaded->get_now("clocks") == std::to_string(8 + 29));
    // Stopped, and played again where it stopped: Continue, its next pulse where it would have been.
    play(false);
    while (block < 306) play(false);
    play(true);
    while (block < 320) play(true);
    CHECK(loaded->get_now("continues") == "1" && loaded->get_now("starts") == "1" && loaded->get_now("stops") == "1");
    CHECK(pulses(300) == every(306 * 128 + 310, 320 * 128, 1000));
    // Stopped, the play head moved, played: Start.
    play(false);
    quarters = 4.5;
    play(false);
    play(true);
    CHECK(loaded->get_now("starts") == "2" && loaded->get_now("continues") == "1");
    // Stopped where it was played from: Continue again.
    play(false);
    play(true);
    CHECK(loaded->get_now("starts") == "2" && loaded->get_now("continues") == "2");
    CHECK(allocations == 0);

    // One loaded while the song plays: Start in its first block.
    player.reset();
    loaded.reset();
    loaded = schwung::LoadedModule::load_midi_fx(found[0], error);
    CHECK(loaded != nullptr);
    if (!loaded) return;
    player = std::make_unique<schwung::MidiFxPlayer>(*loaded->midi_api, loaded->instance);
    loop_from = loop_to = 0;
    quarters = 3.25;
    play(true);
    CHECK(loaded->get_now("starts") == "1" && loaded->get_now("continues") == "0");
    // A block it is not called in, the song stopped: a key on before it, its off and two two-byte messages (a program
    // change, the channel's pressure) inside it. Sent at the next block's start, as they came: the key let go of, its
    // note ends with that block's tick().
    play(false);
    sent.clear();
    play(false, {{5, 0x90, 60}});
    const uint8_t off[3] {0x80, 60, 0}, program[2] {0xc0, 5}, pressure[2] {0xd0, 40};
    counting = true;
    player->keep(off, 3);
    player->keep(program, 2);
    player->keep(pressure, 2);
    counting = false;
    const unsigned skipped = block++;
    CHECK(loaded->get_now("held") == "1");
    play(false);
    CHECK((sent == SentList {{(skipped - 1) * 128 + 5, 0x90, 60}, {(skipped + 1) * 128 + 127, 0x80, 60}}) && ended(sent));
    if (sent.size() != 2) print(sent);
    CHECK(loaded->get_now("held") == "0" && loaded->get_now("short") == "2");
    CHECK(allocations == 0);
    player.reset();
    loaded.reset();

    // Neither process_midi nor tick: loaded, and the notes go past it as they came.
    setenv("FAKE_MIDI_FX_BARE", "1", 1);
    loaded = schwung::LoadedModule::load_midi_fx(found[0], error);
    unsetenv("FAKE_MIDI_FX_BARE");
    CHECK(loaded && error.empty());
    if (!loaded) { std::cerr << "a bare MIDI effect: " << error << '\n'; return; }
    CHECK(!loaded->midi_api->process_midi && !loaded->midi_api->tick);
    player = std::make_unique<schwung::MidiFxPlayer>(*loaded->midi_api, loaded->instance);
    sent.clear();
    const unsigned first = block;
    play(true, {{10, 0x90, 60}});
    play(true, {{20, 0x80, 60}});
    play(false);
    CHECK((sent == SentList {{first * 128 + 10, 0x90, 60}, {(first + 1) * 128 + 20, 0x80, 60}}));
    if (sent.size() != 2) print(sent);
    CHECK(loaded->get_now("clocks") == "0");
    player.reset();
    loaded.reset();
}

// The frames between a module's rising edges once a note plays (its square's period), played as the audio thread
// plays it; 0: none heard.
int period_of(schwung::LoadedModule& module) {
    schwung::SynthPlayer player;
    if (!player.set_module(&module)) return 0;
    AudioBlock in {}, out {};
    player.note_on(60, 127);
    std::vector<int32_t> left;
    for (int block = 0; block < 8; ++block) {
        out.fill(0);
        player.render(in, out, 1.0f);
        for (size_t f = 0; f < out.size(); f += 2) left.push_back(out[f]);
    }
    player.note_off(60);
    out.fill(0);
    player.render(in, out, 1.0f);
    player.set_module(nullptr);
    std::vector<size_t> rising;
    for (size_t f = 1; f < left.size(); ++f) if (left[f - 1] <= 0 && left[f] > 0) rising.push_back(f);
    return rising.size() < 3 ? 0 : int(rising[rising.size() - 1] - rising[rising.size() - 2]);
}

bool mapped(const std::string& path) {
    std::ifstream maps("/proc/self/maps");
    std::string text((std::istreambuf_iterator<char>(maps)), std::istreambuf_iterator<char>());
    return has(text, path);
}

// The MPC's device (mpc_device.h), its /run a folder of the tests' (MELODEE_SCHWUNG_RUN), on a card of theirs holding
// the stand-in synth in Melodee/Schwung/modules with a library beside its own and presets: the view (what Melodee shows
// at /data/UserData) Schwung's folder in RAM with its links to the card's, and links beside it to the card's UserData,
// made again for another card and gone with none, what a module made in RAM under a name of the card's giving way to
// it, the rest gone at the next start; no folder made on a card put in, those modules want made when one is loaded; the
// module's ELF files copied into RAM, the rest linked to the card; a module with a program of its own (a script, an ELF
// program) or a library it opens itself told the copy as its folder, one without its folder on the card; one copy
// however many times it is open,
// gone when the last one goes or the load fails; a new build copied onto the card while the old one plays loaded as
// itself.
// A sound generator played by Move's clock and transport, as Breakbeat is (it plays its breaks from them alone), where
// the device says so (the MPC's): Start as the play head starts, the clock's 24 pulses a quarter while it plays (from
// the song's top, before the block they fall in is made), Stop as it stops. The Move's: none, as before. Through the
// plug-in kind, the stand-in synth echoing what it takes; 44.1 kHz at 120 BPM, a pulse every 918.75 frames.
void test_sound_clock() {
    for (const bool clocked : {true, false}) {
        schwung::Device device = tests_device();
        device.send_midi = [](const uint8_t* bytes, int size, int cable) {
            sent_midi.push_back({std::vector<uint8_t>(bytes, bytes + size), cable, schwung::plays_modules()});
            return 1;
        };
        device.sounds_clocked = clocked;
        schwung::use_device(device);
        schwung::register_modules();
        const auto* kind = melodee::plugin_kind("SCHWUNG");
        melodee::PluginFile file;
        file.path = "build/test-modules/sound_generators/fake";
        CHECK(kind && kind->describe(file.path, file) && file.instrument == 1);
        std::string why;
        setenv("FAKE_MODULE_ECHO", "1", 1);
        auto plugin = kind ? kind->open(file, 44100.0, 128, why) : nullptr;
        unsetenv("FAKE_MODULE_ECHO");
        CHECK(plugin && why.empty());
        if (!plugin) continue;
        plugin->prepareToPlay(44100.0, 128);
        Head head;
        head.info.setBpm(120.0);
        head.info.setTimeSignature(juce::AudioPlayHead::TimeSignature {4, 4});
        plugin->setPlayHead(&head);
        juce::AudioBuffer<float> buffer(2, 128);
        juce::MidiBuffer midi;
        sent_midi.clear();
        std::thread([&] { // as the rack's audio thread: stopped, 140 blocks played (17920 frames), stopped
            double quarters = 0;
            for (unsigned b = 0; b < 200; ++b) {
                const bool playing = b >= 10 && b < 150;
                head.info.setIsPlaying(playing);
                head.info.setPpqPosition(quarters);
                buffer.clear();
                plugin->processBlock(buffer, midi);
                if (playing) quarters += 128.0 / 22050.0;
            }
        }).join();
        std::vector<uint8_t> heard;
        for (const auto& m : sent_midi)
            if (m.bytes.size() == 1) heard.push_back(m.bytes[0]);
        std::vector<uint8_t> expected;
        if (clocked) {
            expected.push_back(0xfa);
            expected.insert(expected.end(), 20, 0xf8);
            expected.push_back(0xfc);
        }
        CHECK(heard == expected);
        if (heard != expected) std::cerr << "clocked " << clocked << ": " << heard.size() << " heard\n";
        plugin.reset();
        sent_midi.clear();
    }
    schwung::use_device(tests_device());
}

// A module that starts a program (module_fork.h): its library's fork() is Melodee's. One whose code was never read,
// the C library's fork, as before: a child that execs a shell, and one that runs on without (its memory its own: what
// it writes is not the parent's). One read: shared until the child execs, on a thread of its own and on the first,
// the parent's stack as it was though the child wrote over it, the child's status as it ended. QuickJS's os.exec()'s:
// shared.
void test_module_fork() {
    auto found = schwung::scan_modules("build/test-modules");
    CHECK(found.size() == 1);
    if (found.empty()) return;
    const auto info = found[0];
    const unsigned before = schwung::shared_forks();
    for (const bool read : {false, true}) {
        if (read) schwung::forks_read(info.dsp);
        std::string error;
        auto loaded = schwung::LoadedModule::load(info, error);
        CHECK(loaded && error.empty());
        if (!loaded) return;
        auto on_thread = [&](const char* how) { // as a module's own thread starts its programs
            std::string answer;
            std::thread([&] { loaded->set_now("fork", how); answer = loaded->get_now("fork"); }).join();
            return answer;
        };
        CHECK(on_thread("exec") == "7 1");
        loaded->set_now("fork", "exec");
        CHECK(loaded->get_now("fork") == "7 1");
        if (!read) {
            CHECK(on_thread("stay") == "3 1");
            CHECK(schwung::shared_forks() == before);
        } else {
            CHECK(schwung::shared_forks() == before + 2);
        }
    }
    const pid_t page = melodee_page_fork();
    if (page == 0) {
        execl("/bin/sh", "sh", "-c", "exit 5", static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    CHECK(page > 0 && waitpid(page, &status, 0) == page && WIFEXITED(status) && WEXITSTATUS(status) == 5);
    CHECK(schwung::shared_forks() == before + 3);

    // A copy of it as another module, forking on a thread that plays modules (a source's, the audio thread's): shared,
    // and what it did said a moment later by another thread (tests/test_schwung_host.py reads stderr for each line).
    namespace fs = std::filesystem;
    const fs::path modules = "build/test-fork-modules";
    fs::remove_all(modules);
    // A module `id` made of the library `dsp` and the stand-in's module.json, loaded; its fork on a thread that plays
    // modules, or on this one: what the child gave back.
    auto module_of = [&](const std::string& id, const fs::path& dsp) -> std::unique_ptr<schwung::LoadedModule> {
        const fs::path folder = modules / "sound_generators" / id;
        fs::create_directories(folder);
        fs::copy_file(dsp, folder / "dsp.so");
        std::ifstream in("build/test-modules/sound_generators/fake/module.json");
        std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto at = json.find("\"id\": \"fake\"");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) json.replace(at, 12, "\"id\": \"" + id + "\"");
        std::ofstream(folder / "module.json") << json;
        for (const auto& found : schwung::scan_modules(modules.string()))
            if (found.id == id) {
                std::string error;
                auto loaded = schwung::LoadedModule::load(found, error);
                CHECK(loaded && error.empty());
                return loaded;
            }
        CHECK(!"scanned");
        return nullptr;
    };
    auto forked = [](schwung::LoadedModule& module, bool audio) {
        std::string answer;
        std::thread([&] {
            if (audio) schwung::module_audio_thread();
            module.set_now("fork", "exec");
            answer = module.get_now("fork");
        }).join();
        return answer;
    };
    auto said = [] { // what forks on threads that play modules did: said by now
        for (int n = 0; n < 400 && schwung::fork_notes_due(); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return schwung::fork_notes_due() == 0;
    };
    auto copy = module_of("fake-audio", info.dsp);
    if (!copy) return;
    CHECK(forked(*copy, true) == "7 1" && schwung::shared_forks() == before + 4);
    CHECK(said());

    // More libraries of modules never read opened than Melodee once kept a record of (copies of a small library that
    // forks, as a long run tries every module and each update of one), then a read one: its forks still shared, and
    // said; the last never-read one's plain fork said by its module's name; one Melodee did not open as a module's,
    // forking on a thread that plays modules: plain, said by its file.
    const fs::path many = fs::absolute("build/test-fork-many");
    fs::remove_all(many);
    fs::create_directories(many);
    auto forks_in = [&](const std::string& name) -> void* { // a copy opened: its fake_forks()
        const fs::path lib = many / (name + ".so");
        fs::copy_file("build/test-builds/libforks.so", lib);
        void* handle = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
        return handle ? dlsym(handle, "fake_forks") : nullptr;
    };
    auto fork_of = [](void* forks) { return reinterpret_cast<int (*)()>(forks)(); }; // its child's exit status
    void* last = nullptr;
    unsigned recorded = 0;
    for (int n = 0; n < 300; ++n) {
        const std::string name = "unread-" + std::to_string(n);
        last = forks_in(name);
        if (!last) continue;
        schwung::trust_forks(last, (many / (name + ".so")).string(), name);
        ++recorded;
    }
    CHECK(recorded == 300);
    auto late = module_of("fake-late", info.dsp); // the stand-in's content: read
    if (!late || !last) return;
    CHECK(forked(*late, false) == "7 1" && schwung::shared_forks() == before + 5);
    CHECK(fork_of(last) == 7 && schwung::shared_forks() == before + 5);
    void* stray = forks_in("stray");
    CHECK(stray);
    if (!stray) return;
    int ended = 0;
    std::thread([&] {
        schwung::module_audio_thread();
        ended = fork_of(stray);
    }).join();
    CHECK(ended == 7 && schwung::shared_forks() == before + 5);
    CHECK(said());
}

// The input the app hears, on the page a module reads (module_input_heard(), as MelodeeApp::render() hands it once a
// block where the device leaves it to the app: the MPC's): the stand-in synth playing its input through, through the
// plug-in kind, gives back each frame of it, block after block, whole and in order; the microphone's two sides
// averaged, one rear side on both, USB-C's in place of the jacks', the gain (clipped); silence at 48 kHz, for a source
// inside Melodee (Resample, a track), and for the microphone while the ADC is routed away. Where the device's own loop
// puts the input on the page (the Move's, module_input()), the app's leaves it as that put it. Nothing allocated.
void test_module_input() {
    using melodee::InputSource;
    for (const bool app : {true, false}) {
        schwung::Device device = tests_device();
        device.app_input = app;
        schwung::use_device(device);
        schwung::register_modules();
        const auto* kind = melodee::plugin_kind("SCHWUNG");
        melodee::PluginFile file;
        file.path = "build/test-modules/sound_generators/fake";
        CHECK(kind && kind->describe(file.path, file));
        std::string why;
        setenv("FAKE_MODULE_THRU", "1", 1);
        auto plugin = kind ? kind->open(file, 44100.0, 128, why) : nullptr;
        unsetenv("FAKE_MODULE_THRU");
        CHECK(plugin && why.empty());
        if (!plugin) continue;
        plugin->prepareToPlay(44100.0, 128);
        juce::AudioBuffer<float> buffer(2, 128);
        juce::MidiBuffer midi;
        AudioBlock input {}, device_input {};
        std::array<float, 2 * schwung::audio_frames> usb {};
        unsigned allocated = 0;
        // One block as MelodeeApp::render() has it: the app's input, then the module (the track) rendered.
        auto block = [&](const schwung::HeardInput& heard) {
            counting = true;
            const unsigned before = allocations.load();
            schwung::module_input_heard(heard);
            allocated += allocations.load() - before;
            counting = false;
            buffer.clear();
            plugin->processBlock(buffer, midi);
        };
        auto frame = [&](unsigned f) { // what the module played, as the page's 16-bit samples
            return std::make_pair(int(std::lround(buffer.getSample(0, int(f)) * 32768.0f)), int(std::lround(buffer.getSample(1, int(f)) * 32768.0f)));
        };
        auto fill = [&](int left, int right) {
            for (unsigned f = 0; f < schwung::audio_frames; ++f) { input[2 * f] = left * 65536; input[2 * f + 1] = right * 65536; }
        };
        auto heard = [&](InputSource source, float gain = 1, unsigned rate = 44100, bool taken = false) {
            return schwung::HeardInput {input.data(), usb.data(), unsigned(source), taken, gain, rate};
        };
        std::thread([&] { // as the audio thread
            if (!app) { // the Move's: the device's loop put its own input there, the app's call changes nothing
                for (unsigned n = 0; n < device_input.size(); ++n) device_input[n] = (n % 2 ? -1234 : 4321) * 65536;
                schwung::module_input(device_input);
                CHECK(schwung::module_input_loud()); // over IdleGate's quiet level: a module that reads it is run
                fill(1000, 3000);
                block(heard(InputSource::Rear));
                CHECK(frame(0) == std::make_pair(4321, -1234) && frame(127) == std::make_pair(4321, -1234));
                CHECK(schwung::module_input_loud());
                // Noise of about -138 dB, either sign, far under IdleGate's quiet level (-100 dB): not loud, though the
                // page has its negative side as one step down (as before); just over -100 dB, under a step: loud.
                for (unsigned n = 0; n < device_input.size(); ++n) device_input[n] = n % 2 ? -270 : 270;
                schwung::module_input(device_input);
                CHECK(!schwung::module_input_loud());
                block(heard(InputSource::Rear));
                CHECK(frame(0) == std::make_pair(0, -1));
                device_input.fill(25770);
                schwung::module_input(device_input);
                CHECK(schwung::module_input_loud());
                device_input.fill(0);
                schwung::module_input(device_input);
                CHECK(!schwung::module_input_loud());
                return;
            }
            // A ramp over twenty blocks, each frame its own value on each side: every one comes back, in order.
            unsigned wrong = 0;
            for (unsigned b = 0, n = 0; b < 20; ++b) {
                for (unsigned f = 0; f < schwung::audio_frames; ++f, ++n) {
                    input[2 * f] = int32_t(int(n * 37 % 60000) - 30000) * 65536;
                    input[2 * f + 1] = int32_t(30000 - int(n * 53 % 60000)) * 65536;
                }
                block(heard(InputSource::Rear));
                for (unsigned f = 0; f < schwung::audio_frames; ++f)
                    if (frame(f) != std::make_pair(input[2 * f] / 65536, input[2 * f + 1] / 65536)) ++wrong;
            }
            CHECK(wrong == 0);
            if (wrong) std::cerr << "module input: " << wrong << " of 2560 frames not the input's\n";
            fill(1000, 3000);
            block(heard(InputSource::Mic));
            CHECK(frame(0) == std::make_pair(2000, 2000) && frame(127) == std::make_pair(2000, 2000));
            CHECK(schwung::module_input_loud());
            block(heard(InputSource::RearL));
            CHECK(frame(5) == std::make_pair(1000, 1000));
            block(heard(InputSource::RearR));
            CHECK(frame(5) == std::make_pair(3000, 3000));
            block(heard(InputSource::Rear, 2.0f));
            CHECK(frame(5) == std::make_pair(2000, 6000));
            fill(30000, -30000);
            block(heard(InputSource::Rear, 2.0f));
            CHECK(frame(5) == std::make_pair(32767, -32768));
            fill(1000, 3000);
            block(heard(InputSource::Rear, 1, 48000));
            CHECK(frame(5) == std::make_pair(0, 0));
            block(heard(InputSource::Resample));
            CHECK(frame(5) == std::make_pair(0, 0));
            block(heard(InputSource::Track));
            CHECK(frame(5) == std::make_pair(0, 0));
            block(heard(InputSource::Mic, 1, 44100, true));
            CHECK(frame(5) == std::make_pair(0, 0) && !schwung::module_input_loud());
            fill(1, 0); // one step of the page's 16 bits on one side: over -100 dB
            block(heard(InputSource::Rear));
            CHECK(schwung::module_input_loud());
            fill(0, 0);
            block(heard(InputSource::Rear));
            CHECK(!schwung::module_input_loud());
            // Noise of about -138 dB, either sign: not loud, the page as before (its negative side one step down); just
            // over -100 dB, under a step of the page's: loud.
            for (unsigned f = 0; f < schwung::audio_frames; ++f) { input[2 * f] = 270; input[2 * f + 1] = -270; }
            block(heard(InputSource::Rear));
            CHECK(frame(5) == std::make_pair(0, -1) && !schwung::module_input_loud());
            for (unsigned f = 0; f < schwung::audio_frames; ++f) input[2 * f] = input[2 * f + 1] = 25770;
            block(heard(InputSource::Rear));
            CHECK(frame(5) == std::make_pair(0, 0) && schwung::module_input_loud());
            fill(1000, 3000);
            block(heard(InputSource::Rear, 1, 48000));
            CHECK(!schwung::module_input_loud()); // silence on the page at a rate modules do not run at
            for (unsigned f = 0; f < schwung::audio_frames; ++f) { usb[2 * f] = 0.25f; usb[2 * f + 1] = -0.5f; }
            block(heard(InputSource::Usb, 1, 44100, true));
            CHECK(frame(5) == std::make_pair(8192, -16384));
            block(heard(InputSource::UsbR));
            CHECK(frame(5) == std::make_pair(-16384, -16384));
            auto none = heard(InputSource::Usb);
            none.usb = nullptr; // no USB source chosen
            block(none);
            CHECK(frame(5) == std::make_pair(0, 0));
            auto quiet = heard(InputSource::Rear);
            quiet.input = nullptr; // no capture block
            block(quiet);
            CHECK(frame(5) == std::make_pair(0, 0));
        }).join();
        CHECK(allocated == 0);
        plugin.reset();
    }
    schwung::use_device(tests_device());
}

void test_mpc_device() {
    namespace fs = std::filesystem;
    const fs::path run = fs::absolute("build/test-mpc-run"), card = fs::absolute("build/test-mpc-card"),
                   other = fs::absolute("build/test-mpc-other");
    for (const auto& folder : {run, card, other}) fs::remove_all(folder);
    setenv("MELODEE_SCHWUNG_RUN", run.c_str(), 1);
    // user_data_alias() of the tests': as long as /data/UserData, a link to the view (use_mpc() makes it on the MPC).
    const fs::path alias = "/tmp/mld-alias";
    setenv("MELODEE_SCHWUNG_ALIAS", alias.c_str(), 1);
    fs::remove(alias);
    fs::create_symlink(run / "view", alias);
    auto pipes_end_it = [] { // a write to a pipe with no reader would end the process (the default)
        struct sigaction now {};
        sigaction(SIGPIPE, nullptr, &now);
        return now.sa_handler == SIG_DFL;
    };
    CHECK(pipes_end_it()); // as Melodee starts, and on any other device
    const fs::path schwung = card / "Melodee/Schwung", module = schwung / "modules/sound_generators/fake";
    fs::create_directories(module / "presets");
    fs::create_directories(module / "lib");
    fs::create_directories(schwung / "cache");
    fs::create_directories(schwung / "UserData/Extra"); // what modules keep beside Schwung's folder
    fs::create_directories(schwung / "UserData/schwung"); // not over Schwung's own
    fs::create_directories(schwung / ".hidden");
    fs::create_directories(other);
    fs::copy_file("build/test-builds/dsp-needs.so", module / "dsp.so"); // naming lib/libextra.so
    fs::copy_file("build/test-modules/sound_generators/fake/module.json", module / "module.json");
    fs::copy_file("build/test-builds/libextra.so", module / "lib/libextra.so");
    std::ofstream(module / "presets/one.json") << "{}";
    std::ofstream(module / "settings-schema.json") << R"({"items": [{"key": "token", "label": "Token", "type": "password"}]})";
    schwung::use_device(schwung::mpc_device());
    CHECK(fs::path(schwung::schwung_folder).parent_path() == schwung::user_data_at); // the alias stands for it
    CHECK(std::string(schwung::device().user_data_alias) == alias.string() && schwung::device().held_back().empty());
    CHECK(schwung::schwung_path(alias.string() + "/schwung/shared/x.mjs") == schwung::schwung_path("/data/UserData/schwung/shared/x.mjs")
          && schwung::schwung_path("/data/UserData/UserLibrary/a") == alias.string() + "/UserLibrary/a");
    // Every field the MPC gives, as it gives it: the app starts the manager (on_card) and asks usb0 for a lease by it.
    {
        const auto& d = schwung::device();
        CHECK(d.midi_fx && d.sounds_clocked && d.on_card && d.shared_internet && std::string(d.shared_internet) == "usb0");
        CHECK(std::string(d.tag) == "SCHWUNG" && d.light(5) == schwung::light_none && d.knob_light(5) == schwung::light_none
              && !d.reader_on() && d.send_midi(nullptr, 0, 0) == 0 && d.midi_sent() == 0);
    }
    const fs::path view = schwung::view_folder(), own = view / "schwung";
    // As use_mpc() lays it out (it leaves the tests' device as it is): over what an earlier run left in RAM.
    fs::create_directories(view / "old/folder");
    std::string why;
    CHECK(schwung::make_view(view.string(), (run / "root").string(), why) && why.empty());
    using Names = std::set<std::string>;
    auto names = [](const fs::path& folder) {
        Names found;
        std::error_code e;
        for (auto it = fs::directory_iterator(folder, e); !e && it != fs::directory_iterator(); it.increment(e))
            found.insert(it->path().filename().string());
        return found;
    };
    auto there = [](const fs::path& path) { // a link too, whether what it leads to is there or not
        std::error_code e;
        return fs::exists(fs::symlink_status(path, e));
    };
    auto link_of = [](const fs::path& path) { // empty: not a link
        std::error_code e;
        return fs::read_symlink(path, e);
    };
    // The card's own files and folders as they were, none a link: nothing the view's removals and links do reaches it.
    auto card_kept = [&] {
        auto file = [](const fs::path& path) { std::error_code e; return fs::is_regular_file(fs::symlink_status(path, e)); };
        auto folder = [](const fs::path& path) { std::error_code e; return fs::is_directory(fs::symlink_status(path, e)); };
        return file(module / "module.json") && file(module / "dsp.so") && file(module / "presets/one.json")
               && file(module / "lib/libextra.so") && folder(schwung / "modules") && folder(schwung / "cache")
               && folder(schwung / "UserData/Extra") && folder(schwung / "UserData/schwung");
    };
    // What Schwung and its modules keep by name in Schwung's folder (folders, and files a module writes through the
    // name), and beside it, each a link to the card whether it has it or not; Schwung's folder by its old name the
    // view's own.
    const Names wanted {"beatbank", "cache", "clementine-xt", "concat-cache", "config", "corpora", "forge_kits.dat", "groovebank",
                        "helm-config", "midi", "module_data", "modules", "presets", "recordings", "surge-config", "tinyvoice-banks",
                        "vial-config", "weird_dreams_kits.dat", "webstream_search_history.json", "yt_search_history.json"};
    const Names beside {"UserLibrary", "breakbeat-samples", "pianoteq", "war_bells_loop.wav", "war_bells_presets"};
    auto with = [](Names names, const Names& more) { names.insert(more.begin(), more.end()); return names; };
    const Names code {"host", "shadow", "shared"}, bare {"move-anything", "schwung"};
    CHECK(card_kept());
    CHECK(names(view) == bare && names(own) == code && link_of(view / "move-anything") == "schwung");
    CHECK(link_of(own / "shared") == run / "root/shared" && link_of(own / "host") == run / "root/host");
    CHECK(schwung::card_folder().empty() && schwung::device().modules_root().empty());

    // stage copies libraries and links data: the view first, Schwung's folder in it with its links to the card's
    // folder, beside it the card's UserData. Nothing made on the card: it has a module, but none is loaded yet.
    schwung::set_card(card.string());
    CHECK(schwung::card_folder() == schwung.string() && schwung::device().modules_root() == (schwung / "modules").string());
    CHECK(names(view) == with(with(bare, beside), {"Extra"}) && fs::is_directory(fs::symlink_status(own)));
    CHECK(names(own) == with(wanted, code));
    CHECK(link_of(own / "forge_kits.dat") == schwung / "forge_kits.dat" && !there(schwung / "forge_kits.dat"));
    CHECK(link_of(view / "war_bells_loop.wav") == schwung / "UserData/war_bells_loop.wav" && link_of(view / "pianoteq") == schwung / "UserData/pianoteq");
    CHECK(link_of(own / "modules") == schwung / "modules" && link_of(own / "cache") == schwung / "cache");
    CHECK(link_of(own / "presets") == schwung / "presets" && !there(schwung / "presets"));
    CHECK(link_of(view / "Extra") == schwung / "UserData/Extra");
    CHECK(link_of(view / "UserLibrary") == schwung / "UserData/UserLibrary" && !there(schwung / "UserData/UserLibrary"));
    // Breakbeat's folder (where it makes links) one in RAM, linking to what the card's has (none yet).
    CHECK(fs::is_directory(fs::symlink_status(view / "breakbeat-samples")) && fs::is_empty(view / "breakbeat-samples"));
    CHECK(schwung::schwung_path("/data/UserData/schwung/modules/sound_generators/fake/module.json") == (own / "modules/sound_generators/fake/module.json").string());
    CHECK(fs::is_regular_file(schwung::schwung_path("/data/UserData/schwung/modules/sound_generators/fake/module.json")));
    schwung::set_card(other.string()); // another card: its folder, and none of the first's; nothing made on it
    CHECK(link_of(own / "modules") == other / "Melodee/Schwung/modules" && link_of(own / "cache") == other / "Melodee/Schwung/cache"
          && !there(view / "Extra"));
    CHECK(link_of(view / "UserLibrary") == other / "Melodee/Schwung/UserData/UserLibrary" && fs::is_empty(other));
    CHECK(card_kept());
    schwung::set_card(""); // none, or lent: nothing of a card
    CHECK(schwung::card_folder().empty() && names(view) == with(bare, {"breakbeat-samples"}) && names(own) == code);
    CHECK(card_kept());
    // Without one a module makes names of its own in RAM. The card back, those it has lead to it again; the rest stay.
    fs::create_directories(view / "UserLibrary/Samples");
    std::ofstream(view / "UserLibrary/Samples/y") << "y";
    fs::create_directories(own / "presets");
    fs::create_directories(view / "new");
    fs::create_directories(own / "made");
    schwung::set_card(card.string());
    CHECK(link_of(view / "UserLibrary") == schwung / "UserData/UserLibrary" && link_of(own / "presets") == schwung / "presets");
    CHECK(fs::is_directory(fs::symlink_status(view / "new")) && fs::is_directory(fs::symlink_status(own / "made")));
    CHECK(card_kept());

    auto found = schwung::scan_modules(schwung::device().modules_root());
    CHECK(found.size() == 1);
    if (found.size() != 1) return;
    std::string error;
    const fs::path mark = run / "opened";
    setenv("FAKE_MODULE_LOADED", mark.c_str(), 1);
    // A module's own script naming /data/UserData: copied into RAM with the alias in its place, the card's left as it is.
    std::ofstream(module / "tool.py") << "open('/data/UserData/schwung/x')\n";
    error.clear();
    auto first = schwung::LoadedModule::load(found[0], error);
    CHECK(first && error.empty() && fs::exists(mark)); // the mark: made when a library is opened
    // A module opened on the MPC: a pipe its helper program closed (Webstream's daemon, gone) fails its write, and
    // Melodee goes on.
    CHECK(!pipes_end_it());
    if (first && !pipes_end_it()) {
        first->set_now("pipe", "1");
        CHECK(first->get_now("pipe") == std::to_string(EPIPE));
    }
    // The card's folders a module wants made with the first one loaded: what it makes through the view is on the card.
    CHECK(fs::is_directory(schwung / "presets") && fs::is_directory(schwung / "UserData/UserLibrary")
          && fs::is_directory(schwung / "UserData/breakbeat-samples") && fs::is_directory(view / "UserLibrary"));
    CHECK(fs::is_directory(schwung / "cache") && fs::is_directory(schwung / "surge-config") && fs::is_directory(schwung / "UserData/pianoteq")
          && fs::is_directory(schwung / "UserData/war_bells_presets") && !there(schwung / "forge_kits.dat")
          && !there(schwung / "UserData/war_bells_loop.wav"));
    unsetenv("FAKE_MODULE_LOADED");
    const fs::path copy = run / "stage/1";
    auto text_of = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    CHECK(fs::is_regular_file(copy / "tool.py") && !fs::is_symlink(copy / "tool.py")
          && text_of(copy / "tool.py") == "open('" + std::string(schwung::user_data_alias()) + "/schwung/x')\n"
          && text_of(module / "tool.py") == "open('/data/UserData/schwung/x')\n");
    // What still names /data/UserData is refused once guarded; nothing else is.
    CHECK(schwung::in_user_data("/data/UserData") && schwung::in_user_data("//data/./UserData/schwung/x")
          && schwung::in_user_data("/data/x/../UserData/y") && !schwung::in_user_data("/data/UserData2")
          && !schwung::in_user_data("/data/TempProjects") && !schwung::in_user_data("data/UserData")
          && !schwung::in_user_data("/data/UserData/.."));
    CHECK(fs::is_regular_file(copy / "dsp.so") && !fs::is_symlink(copy / "dsp.so") && mapped((copy / "dsp.so").string()));
    CHECK(fs::is_directory(copy / "lib") && !fs::is_symlink(copy / "lib") && !fs::is_symlink(copy / "lib/libextra.so")
          && fs::file_size(copy / "lib/libextra.so") == fs::file_size(module / "lib/libextra.so"));
    CHECK(fs::read_symlink(copy / "module.json") == module / "module.json" && fs::read_symlink(copy / "presets") == module / "presets");
    // A key saved on the page once it is laid out (installer.h set_secret(), into secrets/ on the card, not there as it
    // was laid out) is read through the copy, where a module with a program of its own reads it.
    {
        CHECK(!fs::exists(module / "secrets"));
        std::string said;
        CHECK(schwung::set_secret(module.string(), "token", "abc", said) && said.empty());
        std::ifstream in(copy / "secrets/token.txt");
        std::string key;
        std::getline(in, key);
        CHECK(key == "abc");
        CHECK(schwung::set_secret(module.string(), "token", "", said) && !fs::exists(copy / "secrets/token.txt"));
    }
    // A module with no program of its own, its libraries named by its code, is told its folder as Schwung names it:
    // through the view, to the card.
    const std::string told = (alias / "schwung/modules/sound_generators/fake").string();
    CHECK(first && first->get_now("dir") == told && fs::equivalent(told, found[0].dir));
    auto second = schwung::LoadedModule::load(found[0], error); // a second track: the same copy
    CHECK(second && !fs::exists(run / "stage/2") && second->get_now("dir") == told);

    // the copy goes when the module is closed: with the last one, and again after it is opened again.
    first.reset();
    CHECK(fs::is_regular_file(copy / "dsp.so"));
    second.reset();
    CHECK(!fs::exists(copy));
    auto again = schwung::LoadedModule::load(found[0], error);
    CHECK(again && fs::is_regular_file(copy / "dsp.so") && !fs::exists(run / "stage/2"));
    again.reset();
    CHECK(!fs::exists(copy));

    // Laid out only with MemAvailable (meminfo_file, the tests' here) at least what it copies (its library and the one
    // beside it) and memory_reserve: a kB short, refused, nothing laid out; exactly that, loaded. Unreadable, /run's
    // room alone.
    {
        const fs::path meminfo = run / "meminfo";
        const uintmax_t needed = fs::file_size(module / "dsp.so") + fs::file_size(module / "lib/libextra.so") + schwung::memory_reserve;
        const uintmax_t needed_kb = (needed + 1023) / 1024; // the kernel's unit
        auto available = [&](uintmax_t kb) {
            std::ofstream(meminfo) << "MemTotal:        3887372 kB\nMemFree:          212340 kB\nMemAvailable:   " << kb
                                   << " kB\nBuffers:            1024 kB\nHugePages_Total:       0\n";
        };
        setenv("MELODEE_SCHWUNG_MEMINFO", meminfo.c_str(), 1);
        available(needed_kb - 1);
        error.clear();
        auto short_of = schwung::LoadedModule::load(found[0], error);
        CHECK(!short_of && error == "Not enough memory for it" && !fs::exists(copy) && !fs::exists(run / "stage/2"));
        available(needed_kb);
        error.clear();
        auto fits = schwung::LoadedModule::load(found[0], error);
        CHECK(fits && error.empty() && fs::is_regular_file(copy / "dsp.so") && !fs::exists(run / "stage/2"));
        fits.reset();
        fs::remove(meminfo);
        auto unread = schwung::LoadedModule::load(found[0], error);
        CHECK(unread && error.empty() && fs::is_regular_file(copy / "dsp.so"));
        unread.reset();
        unsetenv("MELODEE_SCHWUNG_MEMINFO");
        CHECK(!fs::exists(copy));
    }

    // a module with a program of its own is told the RAM copy: a script, then an ELF program.
    std::ofstream(module / "tool.sh") << "#!/bin/sh\necho made\n";
    auto scripted = schwung::LoadedModule::load(found[0], error);
    CHECK(scripted && scripted->get_now("dir") == (run / "stage/2").string() && !fs::is_symlink(run / "stage/2/tool.sh"));
    scripted.reset();
    CHECK(!fs::exists(run / "stage/2"));
    fs::remove(module / "tool.sh");
    fs::create_directories(module / "bin");
    fs::copy_file("build/test-builds/helper", module / "bin/helper");
    auto helped = schwung::LoadedModule::load(found[0], error);
    CHECK(helped && helped->get_now("dir") == (run / "stage/3").string() && fs::is_regular_file(run / "stage/3/bin/helper"));
    helped.reset();
    CHECK(!fs::exists(run / "stage/3"));
    fs::remove_all(module / "bin");
    // A library its code does not name, one it opens itself by its place in its folder (as Clap's plug-ins): told the
    // RAM copy, as the card's cannot be mapped.
    fs::create_directories(module / "plugins");
    fs::copy_file("build/test-modules/audio_fx/fake-fx/fake-fx.so", module / "plugins/one.clap");
    auto plugged = schwung::LoadedModule::load(found[0], error);
    CHECK(plugged && plugged->get_now("dir") == (run / "stage/4").string() && fs::is_regular_file(run / "stage/4/plugins/one.clap")
          && !fs::is_symlink(run / "stage/4/plugins/one.clap"));
    plugged.reset();
    CHECK(!fs::exists(run / "stage/4"));
    fs::remove_all(module / "plugins");

    // A load that fails after the copy (a synth whose library is not one: the effect's) leaves none.
    const fs::path broken = schwung / "modules/sound_generators/broken";
    fs::create_directories(broken);
    fs::copy_file("build/test-modules/audio_fx/fake-fx/fake-fx.so", broken / "dsp.so");
    std::ofstream(broken / "module.json") << R"({"id": "broken", "name": "Broken", "api_version": 2, "dsp": "dsp.so"})";
    found = schwung::scan_modules(schwung::device().modules_root());
    const auto at = std::find_if(found.begin(), found.end(), [](const schwung::ModuleInfo& m) { return m.id == "broken"; });
    CHECK(at != found.end());
    if (at != found.end()) {
        CHECK(!schwung::LoadedModule::load(*at, error) && error == "no move_plugin_init_v2" && !fs::exists(run / "stage/5"));
        found.erase(at);
    }
    fs::remove_all(broken);

    // A module.json naming no API version (Libpo32's): the entry its library has for its kind says which, read from
    // the file, none of it run. A synth's library with a synth's entry: v2; one without (an effect's): v1, refused
    // before anything is copied; an effect's with an effect's: v2.
    const fs::path unnamed = schwung / "modules/sound_generators/unnamed", unlike = schwung / "modules/sound_generators/unlike",
                   unnamed_fx = schwung / "modules/audio_fx/unnamed-fx";
    for (const auto& folder : {unnamed, unlike, unnamed_fx}) fs::create_directories(folder);
    fs::copy_file(module / "dsp.so", unnamed / "dsp.so");
    fs::copy_file("build/test-modules/audio_fx/fake-fx/fake-fx.so", unlike / "dsp.so");
    fs::copy_file("build/test-modules/audio_fx/fake-fx/fake-fx.so", unnamed_fx / "dsp.so");
    for (const auto& folder : {unnamed, unlike, unnamed_fx})
        std::ofstream(folder / "module.json") << R"({"id": ")" << folder.filename().string() << R"(", "name": "Unnamed"})";
    auto scanned = [&](const std::string& kind, const std::string& id) {
        for (auto& m : schwung::scan_modules(schwung::device().modules_root(), kind))
            if (m.id == id) return m;
        return schwung::ModuleInfo {};
    };
    CHECK(scanned("sound_generators", "unnamed").api == 2 && scanned("audio_fx", "unnamed-fx").api == 2);
    const auto refused = scanned("sound_generators", "unlike");
    CHECK(refused.api == 1 && !schwung::LoadedModule::load(refused, error) && error == "needs Schwung's v2 API"
          && !fs::exists(run / "stage/5"));
    for (const auto& folder : {unnamed, unlike, unnamed_fx}) fs::remove_all(folder);

    // A new build copied onto the card while the old one plays: a copy of its own, loaded as itself (its square half
    // as long), the old one playing on.
    CHECK(found.size() == 1 && found[0].id == "fake");
    auto old_build = schwung::LoadedModule::load(found[0], error);
    CHECK(old_build && fs::exists(copy) && period_of(*old_build) == 100);
    fs::copy_file("build/test-builds/dsp-50.so", module / "dsp.so", fs::copy_options::overwrite_existing);
    fs::last_write_time(module / "dsp.so", fs::last_write_time(module / "dsp.so") + std::chrono::seconds(10));
    auto new_build = schwung::LoadedModule::load(found[0], error);
    CHECK(new_build && fs::exists(run / "stage/6/dsp.so") && mapped((run / "stage/6/dsp.so").string()));
    CHECK(new_build && period_of(*new_build) == 50 && old_build && period_of(*old_build) == 100);
    new_build.reset();
    old_build.reset();
    CHECK(fs::is_empty(run / "stage"));

    // The kind tells the rack it plays at 44.1 kHz, whatever the device's rate (the rack converts).
    melodee::PluginFile file;
    file.path = module.string();
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind && kind->describe(file.path, file) && file.fixed_rate == 44100);
    CHECK(kind && kind->folders("") == (std::vector<std::pair<std::string, std::string>> {{(schwung / "modules").string(), "Schwung"}}));
    CHECK(kind && kind->folders((schwung / "modules").string())
                      == (std::vector<std::pair<std::string, std::string>> {{(schwung / "modules/sound_generators").string(), "Synths"}}));
    // A MIDI effect on the card: MIDI FX too, at the device's rate, as the MPC has MIDI FX slots; a device without them
    // (the Move's) lists none.
    const fs::path arp = schwung / "modules/midi_fx/fake-arp";
    fs::create_directories(arp);
    fs::copy_file("build/test-modules/midi_fx/fake-arp/dsp.so", arp / "dsp.so");
    fs::copy_file("build/test-modules/midi_fx/fake-arp/module.json", arp / "module.json");
    using Folders = std::vector<std::pair<std::string, std::string>>;
    CHECK(kind && kind->folders((schwung / "modules").string())
                      == (Folders {{(schwung / "modules/sound_generators").string(), "Synths"}, {arp.parent_path().string(), "MIDI FX"}}));
    file = {};
    file.path = arp.string();
    CHECK(kind && kind->describe(file.path, file) && file.note_fx == 1 && file.fixed_rate == 0 && file.loadable());
    std::string arp_why;
    auto arp_open = kind ? kind->open(file, 48000.0, 128, arp_why) : nullptr;
    CHECK(arp_open && arp_why.empty() && !fs::is_empty(run / "stage")); // through the device's stage, as any
    if (!arp_open) std::cerr << "fake MIDI effect on the MPC: " << arp_why << '\n';
    arp_open.reset();
    CHECK(fs::is_empty(run / "stage"));
    schwung::Device without = schwung::mpc_device();
    without.midi_fx = false;
    schwung::use_device(without);
    CHECK(kind && kind->folders((schwung / "modules").string()) == (Folders {{(schwung / "modules/sound_generators").string(), "Synths"}}));
    schwung::use_device(schwung::mpc_device());
    fs::remove_all(arp.parent_path());
    schwung::set_card("");
    CHECK(card_kept());
    // The next start: what a module made in the view is gone with the RAM it was in; what is on the card stays.
    CHECK(schwung::make_view(view.string(), (run / "root").string(), why));
    CHECK(names(view) == bare && names(own) == code);
    CHECK(card_kept() && fs::is_directory(fs::symlink_status(schwung / "UserData/UserLibrary")));

    // A module put a link to the card where Schwung's folder is (rm -r and ln -s through /data/UserData/schwung): at
    // the next card change it is a folder in RAM again with its code's links, and nothing it led to is removed or
    // replaced.
    schwung::set_card(card.string());
    fs::remove_all(own); // its links, never what they lead to
    fs::create_directory_symlink(schwung, own);
    schwung::set_card(other.string());
    CHECK(card_kept() && fs::is_directory(fs::symlink_status(own)) && link_of(own / "shared") == run / "root/shared");
    CHECK(link_of(own / "modules") == other / "Melodee/Schwung/modules" && fs::is_empty(other));

    // A card not read whole (its UserData no folder, as a card read part-way while it goes): what was linked stays, and
    // the same card given again is read again.
    schwung::set_card(card.string());
    fs::create_directories(other / "Melodee/Schwung");
    std::ofstream(other / "Melodee/Schwung/UserData") << "";
    schwung::set_card(other.string());
    CHECK(link_of(view / "Extra") == schwung / "UserData/Extra" && link_of(own / "modules") == other / "Melodee/Schwung/modules");
    fs::remove(other / "Melodee/Schwung/UserData");
    fs::create_directories(other / "Melodee/Schwung/UserData/Theirs");
    schwung::set_card(other.string());
    CHECK(!there(view / "Extra") && link_of(view / "Theirs") == other / "Melodee/Schwung/UserData/Theirs");

    // The card's folders each tried, the first failure kept: with presets a file there, the others made all the same.
    const fs::path scratch = run / "scratch-card";
    fs::create_directories(scratch);
    std::ofstream(scratch / "presets") << "";
    std::error_code made;
    CHECK(!schwung::make_card_folders(scratch.string(), made) && made == std::errc::file_exists);
    CHECK(fs::is_directory(scratch / "modules") && fs::is_directory(scratch / "UserData/UserLibrary")
          && fs::is_directory(scratch / "UserData/breakbeat-samples"));
    schwung::set_card("");
    CHECK(card_kept());
    unsetenv("MELODEE_SCHWUNG_RUN");
    schwung::use_device(tests_device());
}

} // namespace

// Audio effects built against Schwung's table before it had on_midi (tests/schwung/fake_fx/old-table.c): six fields, and
// after them what the library keeps there (CloudSeed's table ends its segment, Clap's is followed by a count). The host
// takes on_midi from a table that has it, whether the library keeps its symbols or not, and from no other.
void test_old_effect_tables() {
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr);
    if (!kind) return;
    const std::string root = "build/test-modules-old/audio_fx/";
    std::map<std::string, schwung::ModuleInfo> infos;
    for (const auto& info : schwung::scan_modules("build/test-modules-old", "audio_fx")) infos[info.id] = info;
    CHECK(infos.size() == 3);
    // What the stand-in counts, read through another instance of the same library (its counts are the library's).
    auto param = [&](const std::string& id, const char* key) {
        std::string error;
        auto other = infos.count(id) ? schwung::LoadedModule::load_audio_fx(infos[id], error) : nullptr;
        char value[64] = "?";
        if (other && other->get_param) other->get_param(other->instance, key, value, int(sizeof value));
        return std::string(value);
    };
    for (const auto& [id, takes] : {std::pair<const char*, bool> {"old-code", false}, {"old-count", false}, {"full-table", true}}) {
        melodee::PluginFile file;
        file.path = root + id;
        std::string why;
        CHECK(kind->describe(file.path, file) && file.loadable());
        auto fx = kind->open(file, 44100.0, 128, why);
        CHECK(fx && why.empty());
        if (!fx) { std::cerr << id << ": " << why << '\n'; continue; }
        CHECK(param(id, "after") == "1"); // the stand-in laid out as it means to be
        fx->prepareToPlay(44100.0, 128);
        CHECK(fx->acceptsMidi() == takes);
        if (fx->acceptsMidi() != takes) { std::cerr << id << ": its on_midi " << (takes ? "not taken" : "taken") << '\n'; continue; }
        juce::AudioBuffer<float> buffer(2, 128);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
        std::thread([&] { fx->processBlock(buffer, midi); }).join();
        CHECK(param(id, "wrong") == "0");
        CHECK(param(id, "notes") == (takes ? "1" : "0"));
    }
}

// The stand-in synth in a folder of its own whose name ends in -slow (tests/schwung/fake_module/dsp.c: a preset set
// takes it a second), with its own id and name, and its page.
std::string slow_synth(const std::string& id) {
    const std::string dir = "build/test-modules-slow/sound_generators/" + id;
    std::filesystem::create_directories(dir);
    for (const char* name : {"dsp.so", "page.js"})
        std::filesystem::copy_file(std::string("build/test-modules/sound_generators/fake/") + name, dir + "/" + name,
                                   std::filesystem::copy_options::overwrite_existing);
    std::ifstream in("build/test-modules/sound_generators/fake/module.json");
    std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const std::string was : {"\"id\": \"fake\"", "\"name\": \"Fake Synth\""})
        if (auto at = json.find(was); at != std::string::npos) json.replace(at, was.size(), was.substr(0, was.find(':')) + ": \"" + id + "\"");
    std::ofstream(dir + "/module.json") << json;
    return dir;
}

// Issue 6 of the final review at its bound: notes for blocks refused while another thread holds the synth (a preset
// set, a second long) are kept for its next block within a fixed number, nothing allocated. Past it, a note-off is
// still kept (a note-on is not): a key pressed first and let go past the bound, and the last note-on kept whose off
// came past it, both end, so no note is left on.
void test_kept_notes_bound() {
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr);
    if (!kind) return;
    melodee::PluginFile file;
    file.path = slow_synth("bound-slow");
    CHECK(kind->describe(file.path, file) && file.instrument == 1);
    std::string why;
    auto plugin = kind->open(file, 44100.0, 128, why);
    CHECK(plugin && why.empty());
    if (!plugin) { std::cerr << "slow synth: " << why << '\n'; return; }
    plugin->prepareToPlay(44100.0, 128);
    std::this_thread::sleep_for(std::chrono::milliseconds(60)); // no block lately: the preset goes to it directly
    std::thread holder([&] { plugin->setCurrentProgram(5); });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    midi.ensureSize(16384);
    float held = 0, after = 0;
    allocations = 0;
    std::thread([&] { // as the rack's audio thread
        auto block = [&](const std::vector<std::pair<uint8_t, uint8_t>>& notes) {
            midi.clear();
            for (const auto& [status, key] : notes) {
                const uint8_t bytes[3] {status, key, uint8_t(status == 0x90 ? 100 : 0)};
                midi.addEvent(bytes, 3, 0);
            }
            buffer.clear();
            counting = true;
            plugin->processBlock(buffer, midi);
            counting = false;
            return buffer.getMagnitude(0, 0, 128);
        };
        // 60 first; then pairs of on and off up to the bound, the last of them an on, its off past it; 60's off last.
        held = std::max(held, block({{0x90, 60}}));
        for (unsigned pair = 0; pair < 200; pair += 8) {
            std::vector<std::pair<uint8_t, uint8_t>> notes;
            for (unsigned n = pair; n < pair + 8 && n < 200; ++n) {
                notes.push_back({0x90, uint8_t(61 + n % 10)});
                notes.push_back({0x80, uint8_t(61 + n % 10)});
            }
            held = std::max(held, block(notes));
        }
        held = std::max(held, block({{0x80, 60}}));
    }).join();
    holder.join();
    std::thread([&] { // let go: each kept, in order, then the offs past the bound
        for (int b = 0; b < 20; ++b) {
            midi.clear();
            buffer.clear();
            counting = true;
            plugin->processBlock(buffer, midi);
            counting = false;
            if (b >= 10) after = std::max(after, buffer.getMagnitude(0, 0, 128));
        }
    }).join();
    CHECK(held == 0.0f);   // refused while held
    CHECK(after == 0.0f);  // and none left on
    CHECK(allocations == 0);
    if (held != 0.0f || after != 0.0f || allocations != 0)
        std::cerr << "kept notes at the bound: " << held << " while held, " << after << " after, " << allocations << " allocations\n";
    plugin.reset();
}

// Extra round, the module's own state emptied: one that answers in time that it has none (the stand-in on preset 9)
// has none, and its next save keeps none, not the one read before; the same once a project without one is opened on
// it, with its state then not answered in time (the thread that plays it held up a second).
void test_state_emptied() {
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr);
    if (!kind) return;
    melodee::PluginFile file;
    file.path = slow_synth("emptied-slow");
    CHECK(kind->describe(file.path, file) && file.instrument == 1);
    std::string why;
    auto plugin = kind->open(file, 44100.0, 128, why);
    CHECK(plugin && why.empty());
    if (!plugin) { std::cerr << "emptied: " << why << '\n'; return; }
    plugin->prepareToPlay(44100.0, 128);
    auto state_of = [&] {
        juce::MemoryBlock block;
        plugin->getStateInformation(block);
        return juce::JSON::parse(block.toString());
    };
    const auto first = state_of();
    CHECK(first.hasProperty("state"));
    plugin->setCurrentProgram(9); // none of its own now
    const auto emptied = state_of();
    CHECK(!emptied.hasProperty("state"));
    if (emptied.hasProperty("state")) std::cerr << "emptied: the old state saved again: " << emptied["state"].toString() << '\n';

    plugin->setCurrentProgram(1);
    const auto with = juce::JSON::toString(first).toStdString();
    plugin->setStateInformation(with.data(), int(with.size()));
    const std::string without = R"({"values": {"level": "0.3"}})";
    plugin->setStateInformation(without.data(), int(without.size()));
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(1)), 0); // velocity 1: a second in its block
    std::thread stuck([&] { plugin->processBlock(buffer, midi); }); // as the rack's audio thread
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto opened = state_of();
    stuck.join();
    CHECK(!opened.hasProperty("state"));
    if (opened.hasProperty("state")) std::cerr << "emptied: a state from before the one opened saved: " << opened["state"].toString() << '\n';
}


// Issue 3 of the final review, a module with many values: its values read back (a preset picked on its card since)
// are asked 32 to a block, each block's worth waiting 100 ms. Its audio thread stuck (a block a second long), a state
// read still ends by its 200 ms, not 100 ms for each 32 values.
void test_state_bounded_many_values() {
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr);
    if (!kind) return;
    const std::string dir = slow_synth("many-slow");
    {
        std::ifstream in(dir + "/module.json");
        std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string more;
        for (int n = 0; n < 200; ++n)
            more += "{\"key\": \"p" + std::to_string(n) + "\", \"name\": \"P" + std::to_string(n) + "\", \"type\": \"float\", \"min\": 0, \"max\": 1},";
        const std::string list = "\"chain_params\": [";
        if (auto at = json.find(list); at != std::string::npos) json.insert(at + list.size(), more);
        std::ofstream(dir + "/module.json") << json;
    }
    melodee::PluginFile file;
    file.path = dir;
    CHECK(kind->describe(file.path, file) && file.instrument == 1);
    std::string why;
    auto plugin = kind->open(file, 44100.0, 128, why);
    CHECK(plugin && why.empty());
    if (!plugin) { std::cerr << "many values: " << why << '\n'; return; }
    plugin->prepareToPlay(44100.0, 128);
    CHECK(plugin->getParameters().size() > 200);
    juce::AudioProcessorParameter* preset = nullptr;
    for (auto* p : plugin->getParameters())
        if (p->getName(32) == "Preset") preset = p;
    CHECK(preset != nullptr);
    if (!preset) return;
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    preset->setValueNotifyingHost(0.05f);
    std::thread([&] { plugin->processBlock(buffer, midi); }).join(); // as the rack's audio thread: the preset set
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(1)), 0);    // velocity 1: a second in its block
    std::thread stuck([&] { plugin->processBlock(buffer, midi); });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    juce::MemoryBlock out;
    const auto start = std::chrono::steady_clock::now();
    plugin->getStateInformation(out);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    stuck.join();
    CHECK(took < 0.3);
    CHECK(out.toString().contains("\"values\""));
    std::cout << "state read, 200 values, its audio thread stuck: " << took << " s\n";
}


// Issues 3 and 8 of the final review: a module's state read (a save, an autosave, a freeze, a copy) while another
// thread holds the module: its pages starting, waiting a second and a half on a value they asked it for (the file
// FAKE_PAGE_STALL names, tests/schwung/fake_module/dsp.c), then a preset set that takes it a second. The read waits
// 200 ms at most, then gives the last state kept for it (the one it was opened with counts), and the log says so once
// for the module, not at each read (tests/test_schwung_host.py counts the line). Its state over Schwung's 64 KB: the
// one kept before, said once too.
void test_state_held() {
    using Clock = std::chrono::steady_clock;
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    CHECK(kind != nullptr && !schwung::SchwungPages::shared_folder().empty());
    if (!kind || schwung::SchwungPages::shared_folder().empty()) return;
    melodee::PluginFile file;
    file.path = slow_synth("held-slow");
    CHECK(kind->describe(file.path, file) && file.instrument == 1);
    std::string why;
    auto plugin = kind->open(file, 44100.0, 128, why);
    CHECK(plugin && why.empty());
    auto* screen = dynamic_cast<melodee::ScreenSource*>(plugin.get());
    CHECK(screen && screen->hasScreen());
    if (!plugin || !screen) { std::cerr << "held module: " << why << '\n'; return; }
    plugin->prepareToPlay(44100.0, 128);
    auto state_of = [&](double& took) {
        const auto from = Clock::now();
        juce::MemoryBlock block;
        plugin->getStateInformation(block);
        took = std::chrono::duration<double>(Clock::now() - from).count();
        return block.toString().toStdString();
    };
    double took = 0;
    const std::string opened = state_of(took); // a project's, opened with it
    plugin->setStateInformation(opened.data(), int(opened.size()));

    // Its pages start, and wait on the module.
    const std::string flag = std::filesystem::absolute("build/test-page-stall").string();
    setenv("FAKE_PAGE_STALL", flag.c_str(), 1);
    std::ofstream(flag).put('\n');
    double longest = 0;
    std::thread page([&] { // the rack's screen thread
        std::vector<uint32_t> pixels(128 * 64, 0);
        sample_screen_frame frame {};
        frame.pixels = pixels.data();
        frame.width = 128;
        frame.height = 64;
        frame.stride = 128;
        frame.area = SAMPLE_SCREEN_PAGE;
        frame.redraw_all = 1;
        for (int n = 0; n < 100; ++n) {
            bool changed = false;
            const auto from = Clock::now();
            screen->screenDraw(frame, changed);
            longest = std::max(longest, std::chrono::duration<double>(Clock::now() - from).count());
            frame.redraw_all = 0;
            if (!std::filesystem::exists(flag)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
    for (int n = 0; n < 500 && std::filesystem::exists(flag); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!std::filesystem::exists(flag)); // asked: the module waits now, held by the page
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const std::string held = state_of(took);
    page.join();
    unsetenv("FAKE_PAGE_STALL");
    CHECK(longest > 1.2); // the page did hold it
    CHECK(took < 0.35);
    CHECK(held == opened);
    if (took >= 0.35 || held != opened) std::cerr << "state read while its page waits: " << took << " s, " << held.size() << " bytes\n";

    // A preset set that takes a second: the same, its values as they are now (the preset being set among them, beside
    // the one they were read for: opened again, that one's values and the newer preset over them), not said again.
    std::thread program([&] { plugin->setCurrentProgram(5); });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const std::string again = state_of(took);
    program.join();
    const auto was = juce::JSON::parse(juce::String(opened)), late = juce::JSON::parse(juce::String(again));
    CHECK(took < 0.35 && late["values"]["preset"].toString() == "5" && int(late["preset"]) == int(was["preset"])
          && late["state"] == was["state"] && late["values"]["level"] == was["values"]["level"]);
    // Let go: its state as it is now, kept from here.
    const std::string now = state_of(took);
    CHECK(now != opened && has(now, "\"preset\": 5"));

    // A state over 64 KB: the one before it, said once.
    const std::string large = R"({"state": "{\"level\":0.5,\"size\":70000}"})";
    plugin->setStateInformation(large.data(), int(large.size()));
    const std::string kept = state_of(took);
    CHECK(has(kept, R"(\"level\":0.5,\"size\":70000)"));
    CHECK(state_of(took) == kept);
    plugin.reset();
}

int main(int argc, char** argv) {
    code_folder = argc > 1 ? std::filesystem::absolute(argv[1]).string() : std::string();
    // A build without Schwung's code for the MPC linked in (this one, as the Brick's and melodee-move's): use_mpc(),
    // called by every product's main(), leaves the device as it is, before any other was given.
    CHECK(!schwung::use_mpc());
    schwung::use_device(tests_device());
    test_device_paths();
    test_null_device();
    test_device_midi_out();
    test_device_stage();
    test_mpc_device();
    test_schwung_modules();
    test_old_effect_tables();
    test_midi_fx();
    test_midi_fx_clock();
    test_sound_clock();
    test_module_input();
    test_kept_notes_bound();
    test_state_held();
    test_state_bounded_many_values();
    test_state_emptied();
    test_module_fork();
    test_module_pages_shown();
    test_schwung_display();
    test_schwung_pages();
    test_canvas_page();
    std::cout << "schwung-host: " << checks - failures << " of " << checks << " checks passed\n";
    return failures ? 1 : 0;
}
