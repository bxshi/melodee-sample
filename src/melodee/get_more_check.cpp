// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// --melodee-get-more WORK ARCHIVES (tests/test_get_more.py): GET MORE (pages/modules_page.cpp) on a real shell, pressed
// and turned as a musician would, with the manager the web page uses (schwung/manager.h) against the stand-in catalog
// and release server ($MELODEE_SCHWUNG_*, tests/schwung/catalog_server.py; ARCHIVES its module archives), a folder in
// WORK as the card: the Get more row in an empty Schwung folder and without a card, the list for each kind of slot,
// an install's progress on its row, leaving the page while it runs and queueing another meanwhile, LOAD into the
// slot it was opened for, an update, REMOVE refused while another needs it and asked first, a module loaded in the
// project removed, the card pulled during an install, offline with the catalog kept and with none, Move-only and
// not-working modules, and no row on the Move.
#include "melodee/tools.h"
#include "melodee/engine/engine_host.h"
#include "melodee/net/https.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/shell.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace melodee {
namespace {
namespace fs = std::filesystem;
std::string modules_at, data_at; // the device's folders (its functions take no arguments): "" no card
bool on_card = true;

// The MPC's device with the tests' card; on_card off: as the Move, whose own Schwung Manager installs.
void use_tests_device() {
    schwung::Device device = schwung::mpc_device();
    device.modules_root = [] { return modules_at; };
    device.data_root = [] { return data_at; };
    device.held_back = nullptr;
    device.stage = nullptr;
    device.unstage = nullptr;
    device.on_card = on_card;
    schwung::use_device(device);
    if (!plugin_kind(schwung::device().tag)) schwung::register_modules();
}

std::string get(const std::string& url) {
    std::string out;
    const std::atomic<bool> never {false};
    net::fetch(url, 10, 1 << 20, [&](const char* data, size_t n) { out.append(data, n); return true; }, never);
    return out;
}
std::string env(const char* name) { const char* v = std::getenv(name); return v ? v : ""; }
bool ends_with(const std::string& text, const std::string& end) { return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0; }
std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& i : items) out += (out.empty() ? "" : "|") + i;
    return out;
}

} // namespace

int get_more_check(const std::string& work_folder, const std::string& archives) {
    const fs::path work = fs::absolute(work_folder);
    fs::remove_all(work);
    const fs::path card = work / "card", empty_card = work / "empty-card";
    fs::create_directories(card / "Melodee/Plugins");
    fs::create_directories(empty_card / "Melodee/Plugins");
    const std::string schwung_root = (card / "Melodee/Schwung/modules").string();
    modules_at = schwung_root;
    data_at = (work / "data").string();
    fs::create_directories(data_at);
    use_tests_device();

    const std::string plain = env("MELODEE_TEST_PLAIN"), dead = env("MELODEE_TEST_DEAD");
    auto control = [&](const std::string& what) { get(plain + "/control?" + what); };
    schwung::ManagerLimits limits;
    limits.mounted = [](int) { return true; }; // the tests' cards are folders
    limits.ram = (work / "ram").string();
    auto manager = std::make_unique<schwung::Manager>(schwung::schwung_sources(), limits);
    manager->start();
    manager->set_card(card.string());

    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    auto rack = std::make_unique<PluginRack>(*owned_host, "get-more-");
    rack->set_card(card.string());
    uint32_t now = 1000;
    unsigned failed = 0, passed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (ok) ++passed;
        else { std::printf("GET_MORE failed: %s\n", what.c_str()); ++failed; }
        std::fflush(stdout);
    };
    using B = SurfaceButton;
    SurfaceLights lights;
    // The shell's context, held once: a question asked within another (until()'s, below) uses the context it holds.
    Context* held = nullptr;
    auto with = [&](auto&& what) {
        if (held) return what(*held);
        return shell.console(now, [&](Context& c) { held = &c; auto r = what(c); held = nullptr; return r; });
    };
    // A tick of the shell (its ticks, GET MORE's look at the manager among them) and of the service thread's part:
    // a module installed or removed, the rack told (MelodeeApp::modules_service()).
    std::array<int32_t, 2 * EngineHost::block> audio {};
    auto tick = [&] {
        owned_host->render(audio.data(), EngineHost::block, 1.0f); // what the shell sent, taken in
        shell.lights(lights, now += 60);
        if (manager->take_changed()) rack->card_changed();
    };
    auto send = [&](const SurfaceEvent& e) { shell.surface(e, now += 20); tick(); };
    auto key = [&](B b, bool down) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(b); e.input.pressed = down; send(e); };
    auto press = [&](B b) { key(b, true); key(b, false); };
    auto wheel = [&](int delta) {
        SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(SurfaceControl::Wheel); e.input.delta = delta;
        send(e);
    };
    auto until = [&](auto&& ready, int seconds = 30) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        for (;;) {
            tick();
            if (with([&](Context& c) { return bool(ready(c)); })) return true;
            if (std::chrono::steady_clock::now() > end) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };
    auto page = [&] { return with([](Context& c) { return c.ui.page; }); };
    auto view = [&] { return rack->view(); };
    auto listed = [&] { // the picker's rows by name, once listed
        std::vector<std::string> names;
        for (const auto& f : view().files) names.push_back(f.name);
        return names;
    };
    auto state = [&] { return with([](Context& c) { return c.modules_view ? *c.modules_view : schwung::ManagerState {}; }); };
    auto rows = [&] { // GET MORE's rows by name
        const auto s = state();
        std::vector<std::string> names;
        const unsigned kind = with([](Context& c) { return unsigned(c.ui.modules_kind); });
        for (unsigned n : module_rows(s, kind)) names.push_back(s.modules[n].name);
        return names;
    };
    auto module = [&](const std::string& id) { const auto s = state(); const auto* m = s.find(id); return m ? *m : schwung::ModuleState {}; };
    auto key_of = [&](const std::string& id) { const auto s = state(); const auto* m = s.find(id); return m ? module_key(s, *m) : ModuleKey::None; };
    auto fact_of = [&](const std::string& id) {
        const auto s = state();
        const auto* m = s.find(id);
        bool dim = false;
        return m ? module_fact(s, *m, dim) : std::string();
    };
    auto lines_of = [&](const std::string& id) {
        const auto s = state();
        const auto* m = s.find(id);
        std::string out;
        if (m) for (const auto& line : module_lines(s, *m)) out += line.text + "\n";
        return out;
    };
    auto said = [&] { return with([](Context& c) { std::string n = c.ui.notice; n.erase(std::remove(n.begin(), n.end(), '\x1f'), n.end()); return n; }); };
    // The picker's row named `name` in hand, then Push.
    auto pick_row = [&](const std::string& name) {
        if (!until([&](Context&) { const auto v = view(); return !v.looking && std::any_of(v.files.begin(), v.files.end(), [&](const PluginFile& f) { return f.name == name; }); }, 20))
            return false;
        const auto names = listed();
        const int at = int(std::find(names.begin(), names.end(), name) - names.begin());
        const int cursor = with([](Context& c) { return int(c.ui.plugins_cursor); });
        if (at != cursor) wheel(at - cursor);
        press(B::WheelPush);
        return true;
    };
    // GET MORE for a slot, as the musician gets there: the picker for it, up to Plugins, the Schwung folder, Get more.
    auto get_more = [&](UiState::PluginTarget target, unsigned chain = 0, unsigned slot = 0) {
        with([&](Context& c) { c.open_plugin_picker(target, chain, slot); return 0; });
        until([&](Context&) { return !view().looking; }, 10);
        if (view().note_fx) { // the MIDI FX list: ALL PLUG-INS
            const auto files = view().files;
            for (const auto& f : files) if (f.folder) { pick_row(f.name); break; }
            until([&](Context&) { return !view().looking && !view().note_fx; }, 10);
        }
        for (int n = 0; n < 4 && !view().home; ++n) { press(B::TopLeft); until([&](Context&) { return !view().looking; }, 10); } // up to Plugins
        if (!pick_row("Schwung")) return false;
        until([&](Context&) { return !view().looking && view().name == "Schwung"; }, 10);
        if (!pick_row("Get more")) return false;
        return until([&](Context& c) { return c.ui.page == PageId::Modules && c.modules_view && (c.modules_view->live || c.modules_view->network == "offline"); }, 30);
    };
    auto cursor_to = [&](const std::string& name) {
        const auto names = rows();
        const int at = int(std::find(names.begin(), names.end(), name) - names.begin());
        const int cursor = with([](Context& c) { return int(c.ui.modules_cursor); });
        if (at != cursor) wheel(at - cursor);
        return with([&](Context& c) { const auto* m = c.module_in_hand(); return m && m->name == name; });
    };
    auto installed = [&](const std::string& id) { return until([&](Context& c) {
        const auto* m = c.modules_view ? c.modules_view->find(id) : nullptr;
        return m && m->installed && !module_busy(*c.modules_view, id); }, 60); };
    // Out of GET MORE by its B1 (to the picker), then out of the picker.
    auto leave = [&] {
        if (page() == PageId::Modules) press(B::TopLeft);
        until([&](Context&) { return !view().looking; }, 10);
        with([](Context& c) { if (c.ui.page == PageId::Plugins) c.close_plugin_picker(); return 0; });
        tick();
    };
    // Track 1 a keygroup: one that takes an instrument, effects and MIDI FX.
    with([&](Context& c) { c.plugins = rack.get(); c.load_sound(0, EngineKind::Keygroup, 0); c.select_track(0); return 0; });
    shell.set_modules(manager.get());

    // ---- An empty Schwung folder: there, with its Get more row alone.
    with([](Context& c) { c.open_plugin_picker(UiState::PluginTarget::Instrument); return 0; });
    check(until([&](Context&) { const auto v = view(); return !v.looking && v.home; }, 20), "the picker lists the Plugins folder");
    check(joined(listed()) == "Schwung", "no module yet: the Schwung folder at the top all the same (" + joined(listed()) + ")");
    check(pick_row("Schwung") && until([&](Context&) { return !view().looking && view().name == "Schwung"; }, 10), "into the Schwung folder");
    check(joined(listed()) == "Get more", "an empty Schwung folder: Get more alone (" + joined(listed()) + ")");
    check(pick_row("Get more") && page() == PageId::Modules, "Push on Get more opens GET MORE");
    check(until([&](Context& c) { return c.modules_view && c.modules_view->live; }, 30), "the catalog fetched as it opens");

    // ---- Each kind of slot: its own kind, installed ones too, then what runs in no slot here.
    check(joined(rows()) == "Fake|Webstream|Samplerobot", "an instrument: the synths, then Move only (" + joined(rows()) + ")");
    check(key_of("samplerobot") == ModuleKey::None && fact_of("samplerobot") == "Move only", "Move only: said, no install key");
    check(lines_of("samplerobot").find("Runs only on Ableton Move: it takes over the Move's pads, steps and screen.") != std::string::npos,
          "Move only: why, as on the page (" + lines_of("samplerobot") + ")");
    check(lines_of("webstream").find("Comes with Python 3.13 of its own: ") != std::string::npos && lines_of("webstream").find(" MB more to download, about ") != std::string::npos,
          "what else it needs: Python and its size (" + lines_of("webstream") + ")");
    check(cursor_to("Fake") && key_of("fake") == ModuleKey::Install, "Fake: INSTALL");
    press(B::WheelPush);
    check(with([](Context& c) { return c.ui.modules_open; }), "Push opens the module");
    press(B::TopLeft);
    check(with([](Context& c) { return !c.ui.modules_open && c.ui.page == PageId::Modules; }), "B1 back to the list");
    leave();
    check(get_more(UiState::PluginTarget::Effect, 0, 0), "GET MORE for a track's effect slot");
    check(joined(rows()) == "One|Flat|Future|Samplerobot", "an effect: the audio effects (" + joined(rows()) + ")");
    check(key_of("future") == ModuleKey::None && fact_of("future") == "Can't run here", "not working: said, no install key");
    check(lines_of("future").find("Needs Schwung 9.0.0 or later; Melodee carries Schwung ") != std::string::npos, "not working: why (" + lines_of("future") + ")");
    leave();
    check(get_more(UiState::PluginTarget::NoteFx, 0, 0), "GET MORE for a MIDI FX slot");
    check(joined(rows()) == "Two|Samplerobot", "a MIDI FX: the MIDI effects (" + joined(rows()) + ")");
    check(lines_of("two").find("Installs One first.") != std::string::npos, "what it installs first (" + lines_of("two") + ")");
    leave();

    // ---- An install: its progress on its row while the song plays, the page left meanwhile, another queued.
    control("fake=slow");
    with([](Context& c) { c.play(); return 0; });
    check(get_more(UiState::PluginTarget::Instrument), "GET MORE for the instrument again");
    check(cursor_to("Fake"), "Fake in hand");
    press(B::TopRight);
    check(until([&](Context& c) {
        const auto& s = c.modules_view;
        return s && s->working && s->job.id == "fake" && s->job.step == "download" && s->job.total > 0 && s->job.done > 0; }, 20),
        "INSTALL: Fake downloads");
    {
        const std::string fact = fact_of("fake");
        const auto s = state();
        const float done = module_progress(s, *s.find("fake"));
        check(fact.rfind("Downloading ", 0) == 0 && fact.find(" of ") != std::string::npos && ends_with(fact, " MB") && done > 0 && done < 1,
              "its row: the step and the bytes (" + fact + ", " + std::to_string(done) + ")");
        check(key_of("fake") == ModuleKey::None, "no key on it while it installs");
        check(with([](Context& c) { return c.host.playing(); }), "the song plays on");
    }
    {
        schwung::ManagerState::Job unknown {"install", "fake", "download", 0, 0};
        check(module_job_words(unknown) == "Installing", "a download of no known size: installing, never 0 of 0");
    }
    leave(); // out of GET MORE and the picker
    check(page() != PageId::Modules && page() != PageId::Plugins, "the page left");
    check(with([](Context& c) { return std::string(c.ui.job).rfind("Installing", 0) == 0; }), "the header's job pill says it elsewhere (" + with([](Context& c) { return std::string(c.ui.job); }) + ")");
    check(get_more(UiState::PluginTarget::Effect, 0, 0), "GET MORE for the effect while Fake installs");
    check(cursor_to("One") && key_of("one") == ModuleKey::Install, "One: INSTALL");
    press(B::TopRight);
    check(until([&](Context&) { return fact_of("one") == "Queued"; }, 5), "One queued behind Fake (" + fact_of("one") + ")");
    check(until([&](Context&) { return state().working && state().job.id == "fake"; }, 2), "Fake still installing");
    check(installed("fake") && installed("one"), "both installed, one after the other");
    check(until([&](Context&) { return said().find("Installed") == 0; }, 5), "a notice when one is in (" + said() + ")");
    with([](Context& c) { c.stop(); return 0; });
    control("fake=good");

    // ---- LOAD: the same key, into the slot the picker was opened for, only on the press.
    check(until([&](Context&) { return key_of("one") == ModuleKey::Load; }, 5), "One installed: LOAD");
    { // the stand-in says no API version: given Schwung's v2, as a module that runs would
        std::ofstream(schwung_root + "/audio_fx/one/module.json") << R"({"id": "one", "name": "One", "version": "1.0.0", "component_type": "audio_fx", "api_version": 2})";
    }
    press(B::TopRight);
    check(until([&](Context& c) { return c.ui.page != PageId::Modules; }, 10), "LOAD leaves GET MORE");
    check(with([](Context& c) {
        const auto& slot = c.project.chain(0).slots[0];
        return slot.kind == plugin_effect_kind && ends_with(c.project.plugins[size_t(slot.params[0])].path, "/audio_fx/one"); }),
        "One in track 1's first effect slot");
    check(get_more(UiState::PluginTarget::Instrument), "GET MORE for the instrument");
    check(cursor_to("Fake") && key_of("fake") == ModuleKey::Load, "Fake installed: LOAD");
    check(with([](Context& c) { return c.track().engine != EngineKind::Plugin; }), "nothing loaded by itself");
    // Another track taken in hand between LOAD and the rack's list: it loads on neither.
    with([](Context& c) { c.module_b3(); c.select_track(1); return 0; });
    check(until([&](Context&) { return said() == "Not loaded"; }, 5), "another track in hand: not loaded (" + said() + ")");
    check(with([](Context& c) { return c.project.tracks[0].engine != EngineKind::Plugin && c.project.tracks[1].engine != EngineKind::Plugin
                                       && c.ui.page == PageId::Modules; }), "on neither track, GET MORE still open");
    with([](Context& c) { c.select_track(0); return 0; });
    check(cursor_to("Fake"), "Fake in hand on track 1 again");
    press(B::TopRight);
    check(until([&](Context& c) { return c.track().engine == EngineKind::Plugin && c.track().plugin < max_plugins
                                         && ends_with(c.project.plugins[c.track().plugin].path, "/sound_generators/fake"); }, 10),
          "Fake on track 1, its instrument");

    // ---- REMOVE: refused while another needs it, asked first, then gone.
    check(get_more(UiState::PluginTarget::NoteFx, 0, 0), "GET MORE for a MIDI FX slot again");
    check(cursor_to("Two"), "Two in hand");
    press(B::TopRight);
    check(installed("two"), "Two installed");
    leave();
    check(get_more(UiState::PluginTarget::Effect, 0, 1), "GET MORE for the effect");
    check(cursor_to("One"), "One in hand");
    press(B::TopMiddle);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::None; }) && said() == "Needed by Two", "One needed by Two: refused (" + said() + ")");
    check(lines_of("one").find("Two needs it: remove Two first.") != std::string::npos, "and says so, as the page (" + lines_of("one") + ")");
    leave();
    check(get_more(UiState::PluginTarget::NoteFx, 0, 0), "GET MORE for the MIDI FX slot");
    check(cursor_to("Two"), "Two in hand");
    press(B::TopMiddle);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::RemoveModule && std::string(c.ui.ask_name.data()) == "Two"; }), "REMOVE asks first");
    press(B::TopLeft);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::None; }) && module("two").installed, "CANCEL: still there");
    press(B::TopMiddle);
    press(B::TopRight);
    check(until([&](Context&) { return !module("two").installed && !fs::exists(schwung_root + "/midi_fx/two"); }, 20), "REMOVE: gone from the card");
    leave();

    // A module loaded in the project, removed: as from the page (the project keeps it; the rack is told).
    check(get_more(UiState::PluginTarget::Instrument), "GET MORE for the instrument");
    check(cursor_to("Fake"), "Fake in hand");
    const unsigned told = rack->card_changes();
    press(B::TopMiddle);
    press(B::TopRight);
    check(until([&](Context&) { return !module("fake").installed; }, 20), "Fake, loaded on track 1, removed");
    check(until([&](Context&) { return rack->card_changes() != told; }, 5), "the rack told, as after the page");
    check(with([](Context& c) { return c.track().engine == EngineKind::Plugin && ends_with(c.project.plugins[c.track().plugin].path, "/sound_generators/fake"); }),
          "track 1 still names it");

    // ---- An update: an older Fake on the card, UPDATE, then LOAD.
    {
        std::string id, why;
        check(schwung::install_archive(archives + "/good-1.tar.gz", schwung_root, "fake", "1.0.0", id, why), "an older Fake on the card: " + why);
        manager->refresh();
    }
    check(until([&](Context&) { return module("fake").installed_version == "1.0.0" && module("fake").update; }, 20), "Fake 1.0.0: an update");
    check(fact_of("fake") == "Update" && key_of("fake") == ModuleKey::Update, "its row says Update, B3 UPDATE");
    press(B::TopRight);
    check(until([&](Context&) { return module("fake").installed_version == "2.0.0" && !module("fake").update; }, 30), "UPDATE: 2.0.0");
    check(until([&](Context&) { return key_of("fake") == ModuleKey::Load; }, 5), "then LOAD");

    // ---- The card pulled during an install.
    press(B::TopMiddle); // Fake off again, to install it slowly
    press(B::TopRight);
    check(until([&](Context&) { return !module("fake").installed; }, 20), "Fake removed");
    control("fake=slow");
    press(B::TopRight);
    check(until([&](Context& c) { return c.modules_view && c.modules_view->working && c.modules_view->job.step == "download" && c.modules_view->job.done > 0; }, 20),
          "Fake downloading");
    manager->set_card("");
    rack->set_card("");
    modules_at.clear();
    check(until([&](Context& c) { return c.modules_view && !c.modules_view->working && c.modules_view->card.empty(); }, 20), "the job ends with the card");
    check(fact_of("fake") == "Not installed" && lines_of("fake").find("Not installed: Fake.") != std::string::npos, "its row says it was not installed (" + lines_of("fake") + ")");
    check(module_catalog_words(state()).rfind("No SD card in the MPC", 0) == 0, "the page says a card is needed");
    press(B::TopRight);
    check(said() == "Needs a card" && state().queue.empty(), "INSTALL without a card: says so, nothing queued (" + said() + ")");
    press(B::TopLeft); // to the picker: no card
    check(until([&](Context&) { const auto v = view(); return !v.looking && v.root.empty() && v.files.size() == 1 && v.files[0].more; }, 10),
          "no card: the picker's Get more row alone");
    check(view().files.size() == 1 && view().files[0].why == "Needs a card", "saying a card is needed");
    press(B::WheelPush);
    check(page() == PageId::Plugins && said() == "Needs a card", "Push on it: says so, stays");
    control("fake=good");
    modules_at = schwung_root;
    manager->set_card(card.string());
    rack->set_card(card.string());
    leave();

    // ---- Offline, the catalog kept: browsed, saying so; INSTALL says how to go online; TRY AGAIN.
    auto offline_manager = [&](const fs::path& on) {
        shell.set_modules(nullptr);
        manager->stop();
        schwung::ManagerSources sources {dead + "/catalog/module-catalog.json", dead + "/catalog/release-metadata.json", dead + "/raw", dead + "/github"};
        manager = std::make_unique<schwung::Manager>(sources, limits);
        manager->start();
        manager->set_card(on.string());
        with([](Context& c) { c.modules_view.reset(); c.modules_said = ~0ull; return 0; });
        shell.set_modules(manager.get());
    };
    offline_manager(card);
    check(get_more(UiState::PluginTarget::Instrument), "GET MORE offline");
    check(until([&](Context&) { return state().network == "offline" && !state().refreshing(); }, 30), "the catalog not reached: offline");
    check(state().catalog_at > 0 && joined(rows()) == "Fake|Webstream|Samplerobot", "the card's copy listed (" + joined(rows()) + ")");
    check(module_catalog_words(state()).rfind("Saved copy of the catalog, from ", 0) == 0, "and says so: " + module_catalog_words(state()));
    check(cursor_to("Fake") && key_of("fake") == ModuleKey::Install, "Fake: INSTALL");
    press(B::TopRight);
    check(with([](Context& c) { return c.ui.modules_offline; }) && state().queue.empty() && !state().working, "INSTALL offline: how to go online, nothing queued");
    press(B::TopRight); // TRY AGAIN
    check(until([&](Context& c) { return c.ui.modules_trying == 2; }, 30), "TRY AGAIN: asked again, still no answer");
    press(B::TopLeft);
    check(with([](Context& c) { return !c.ui.modules_offline && c.ui.page == PageId::Modules; }), "B1: the list again");
    leave();

    // ---- Offline, no catalog at all: the same words, and TRY AGAIN.
    offline_manager(empty_card);
    rack->set_card(empty_card.string());
    modules_at = (empty_card / "Melodee/Schwung/modules").string();
    check(get_more(UiState::PluginTarget::Instrument), "GET MORE offline, no catalog ever");
    check(until([&](Context&) { return state().network == "offline" && !state().refreshing(); }, 30), "offline");
    check(rows().empty() && state().catalog_at == 0 && module_catalog_words(state()) == "No catalog yet", "no catalog: none listed, said");
    const auto tries = [&] { return with([](Context& c) { return int(c.ui.modules_trying); }); };
    press(B::TopRight); // TRY AGAIN
    check(tries() != 0, "TRY AGAIN there too");
    leave();

    // ---- The Move: its own Schwung Manager installs; no Get more row, no Schwung folder for nothing.
    shell.set_modules(nullptr);
    on_card = false;
    use_tests_device();
    with([](Context& c) { c.open_plugin_picker(UiState::PluginTarget::Instrument); return 0; });
    check(until([&](Context&) { const auto v = view(); return !v.looking && v.home; }, 20), "the Move's picker");
    const auto without = listed(); // one copy: begin() and end() of two calls are two lists
    check(std::none_of(without.begin(), without.end(), [](const std::string& n) { return n == "Schwung"; }),
          "no module: no Schwung folder (" + joined(without) + ")");
    rack->set_card(card.string());
    modules_at = schwung_root;
    with([](Context& c) { c.plugins->browse(""); return 0; });
    check(until([&](Context&) { const auto v = view(); return !v.looking && v.home && !v.files.empty(); }, 20), "the card with modules");
    check(pick_row("Schwung") && until([&](Context&) { return !view().looking && view().name == "Schwung"; }, 10), "its Schwung folder");
    const auto with_modules = view();
    check(std::none_of(with_modules.files.begin(), with_modules.files.end(), [](const PluginFile& f) { return f.more; }),
          "no Get more row (" + joined(listed()) + ")");

    std::printf("GET_MORE %u of %u checks passed\n", passed, passed + failed);
    manager->stop();
    rack.reset();
    return failed ? 1 : 0;
}

} // namespace melodee
