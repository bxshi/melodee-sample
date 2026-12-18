// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// --melodee-store WORK LISTS SERVED KEY (tests/test_store.py): Ellic Studio's plug-in list in GET MORE
// (pages/modules_page.cpp) on a real shell, pressed and turned as a musician would, with the plug-in store
// (store/store.h) and Schwung's manager beside it against the stand-in servers (tests/schwung/catalog_server.py). LISTS
// holds the signed lists shop-1 and shop-2 (2: Melodee Poly 1.1.0), SERVED is where the one served goes, KEY the public
// key, a folder in WORK the card. The Get more row ending the main Plugins list, and where there is none; the lists for
// an instrument and an effect, the GreasyCratez folder; an install while Schwung's manager installs too; LOAD for each
// shape a plug-in's folder has; an update; a panel missing; REMOVE; the card pulled; offline; Schwung's list as it was.
#include "melodee/tools.h"
#include "melodee/engine/engine_host.h"
#include "melodee/net/https.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/shell.h"
#include "melodee/store/store.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace melodee {
namespace {
namespace fs = std::filesystem;
std::string modules_at, data_at; // the device's folders (its functions take no arguments): "" no card

void use_tests_device() { // the MPC's, with the tests' card
    schwung::Device device = schwung::mpc_device();
    device.modules_root = [] { return modules_at; };
    device.data_root = [] { return data_at; };
    device.held_back = nullptr;
    device.stage = nullptr;
    device.unstage = nullptr;
    device.on_card = true;
    schwung::use_device(device);
    if (!plugin_kind(schwung::device().tag)) schwung::register_modules();
}
std::string env(const char* name) { const char* v = std::getenv(name); return v ? v : ""; }
std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
bool ends_with(const std::string& text, const std::string& end) { return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0; }
std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& i : items) out += (out.empty() ? "" : "|") + i;
    return out;
}
} // namespace

int store_check(const std::string& work_folder, const std::string& lists, const std::string& served, const std::string& key_file) {
    using B = SurfaceButton;
    using Target = UiState::PluginTarget;
    const fs::path work = fs::absolute(work_folder);
    fs::remove_all(work);
    const fs::path card = work / "card", empty_card = work / "empty-card", plugins_at = card / "Melodee/Plugins";
    fs::create_directories(plugins_at);
    fs::create_directories(empty_card / "Melodee/Plugins");
    modules_at = (card / "Melodee/Schwung/modules").string();
    data_at = (work / "data").string();
    fs::create_directories(data_at);
    use_tests_device();

    const std::string plain = env("MELODEE_TEST_PLAIN"), dead = env("MELODEE_TEST_DEAD"), key_pem = read(key_file);
    auto control = [&](const std::string& what) {
        const std::atomic<bool> never {false};
        net::fetch(plain + "/control?" + what, 10, 1 << 20, [](const char*, size_t) { return true; }, never);
    };
    auto serve = [&](const std::string& list) {
        for (const char* end : {"", ".sig"}) write(served + "/plugins.json" + end, read(lists + "/" + list + ".json" + end));
    };
    serve("shop-1");
    schwung::ManagerLimits manager_limits;
    manager_limits.mounted = [](int) { return true; }; // the tests' cards are folders
    manager_limits.ram = (work / "ram").string();
    schwung::Manager manager(schwung::schwung_sources(), manager_limits);
    manager.start();
    manager.set_card(card.string());
    store::StoreLimits limits;
    limits.mounted = manager_limits.mounted;
    limits.run = work.string();
    auto shop = std::make_unique<store::Store>(key_pem.c_str(), store::store_sources(), limits);
    shop->start();
    shop->set_card(card.string());

    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    auto rack = std::make_unique<PluginRack>(*owned_host, "store-");
    rack->set_card(card.string());
    uint32_t now = 1000;
    unsigned failed = 0, passed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (ok) ++passed;
        else { std::printf("STORE failed: %s\n", what.c_str()); ++failed; }
        std::fflush(stdout);
    };
    SurfaceLights lights;
    // The shell's context, held once: a question asked within another (until()'s, below) uses the context it holds.
    Context* held = nullptr;
    auto with = [&](auto&& what) {
        if (held) return what(*held);
        return shell.console(now, [&](Context& c) { held = &c; auto r = what(c); held = nullptr; return r; });
    };
    // A tick of the shell and of the service thread's part (MelodeeApp::modules_service()); each notice put up is kept.
    std::array<int32_t, 2 * EngineHost::block> audio {};
    std::vector<std::string> notices;
    uint32_t notice_at = 0;
    auto tick = [&] {
        owned_host->render(audio.data(), EngineHost::block, 1.0f);
        shell.lights(lights, now += 60);
        const bool modules_changed = manager.take_changed(), shop_changed = shop->take_changed();
        if (modules_changed || shop_changed) rack->card_changed();
        with([&](Context& c) {
            if (c.ui.notice[0] && c.ui.notice_at != notice_at) { notice_at = c.ui.notice_at; notices.push_back(c.ui.notice); }
            return 0;
        });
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
    auto listed = [&] { // the picker's rows by name
        std::vector<std::string> names;
        for (const auto& f : view().files) names.push_back(f.name);
        return names;
    };
    auto is_store_row = [](const PluginFile& f) { return f.more && f.store; };
    auto store_rows = [&] { const auto v = view(); return std::count_if(v.files.begin(), v.files.end(), is_store_row); };
    auto settled = [&] { return until([&](Context&) { return !view().looking; }, 10); };
    // GET MORE's state, whichever catalog it shows, and the store's.
    auto shown = [&] { return with([](Context& c) { return c.catalog_view() ? *c.catalog_view() : schwung::ManagerState {}; }); };
    auto state = [&] { return with([](Context& c) { return c.plugin_store_view ? *c.plugin_store_view : schwung::ManagerState {}; }); };
    auto rows = [&] { // its rows by name, a folder's in brackets with how many it holds
        const auto s = shown();
        std::vector<std::string> names;
        const auto [kind, group] = with([](Context& c) { return std::pair<unsigned, unsigned>(c.ui.modules_kind, c.ui.modules_group); });
        for (unsigned n : module_rows(s, kind, group)) names.push_back(s.modules[n].name);
        for (const auto& f : module_folders(s, kind, group)) names.push_back("[" + f.name + " " + std::to_string(f.holds) + "]");
        return names;
    };
    auto plugin = [&](const std::string& id) { const auto s = state(); const auto* m = s.find(id); return m ? *m : schwung::ModuleState {}; };
    auto key_of = [&](const std::string& id, bool opened = false) { const auto s = state(); const auto* m = s.find(id); return m ? module_key(s, *m, opened) : ModuleKey::None; };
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
    auto says = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    auto said = [&] { return with([](Context& c) { return std::string(c.ui.notice); }); };
    auto was_said = [&](const std::string& words) { return std::find(notices.begin(), notices.end(), words) != notices.end(); };
    auto opened = [&] { return with([](Context& c) { return c.ui.modules_open; }); };
    auto group = [&] { return with([](Context& c) { return unsigned(c.ui.modules_group); }); };
    // The picker's row `which` names in hand, then Push.
    auto pick_row = [&](auto&& which) {
        if (!until([&](Context&) { const auto v = view(); return !v.looking && std::any_of(v.files.begin(), v.files.end(), which); }, 20)) return false;
        const auto files = view().files;
        const int at = int(std::find_if(files.begin(), files.end(), which) - files.begin());
        const int cursor = with([](Context& c) { return int(c.ui.plugins_cursor); });
        if (at != cursor) wheel(at - cursor);
        press(B::WheelPush);
        return true;
    };
    auto named = [](std::string name) { return [name](const PluginFile& f) { return f.name == name && !f.store; }; };
    // The picker for a slot, in the Plugins folder itself.
    auto picker = [&](Target target, unsigned chain = 0, unsigned slot = 0) {
        with([&](Context& c) { c.open_plugin_picker(target, chain, slot); return 0; });
        settled();
        if (view().note_fx) { // the MIDI FX list: ALL PLUG-INS
            pick_row([](const PluginFile& f) { return f.folder; });
            until([&](Context&) { return !view().looking && !view().note_fx; }, 10);
        }
        for (int n = 0; n < 4 && !view().home; ++n) { press(B::TopLeft); settled(); }
        // Listed anew for this slot: the same folder's rows stay until then.
        const unsigned before = rack->changes();
        rack->relist();
        return until([&](Context&) { return rack->changes() > before + 1 && view().home && !view().looking; }, 10);
    };
    auto get_more = [&](Target target, unsigned chain = 0, unsigned slot = 0) {
        if (!picker(target, chain, slot) || !pick_row(is_store_row)) return false;
        return until([&](Context& c) { const auto& s = c.plugin_store_view; return c.ui.page == PageId::Modules && s && (s->live || s->network == "offline") && !s->refreshing(); }, 30);
    };
    auto cursor_to = [&](const std::string& name) {
        const auto names = rows();
        const int at = int(std::find(names.begin(), names.end(), name) - names.begin());
        const int cursor = with([](Context& c) { return int(c.ui.modules_cursor); });
        if (at != cursor) wheel(at - cursor);
        return at < int(names.size()) && with([&](Context& c) { return int(c.ui.modules_cursor) == at; });
    };
    auto open_group = [&] { if (!cursor_to("[GreasyCratez 3]")) return false; press(B::WheelPush); return group() == 1; };
    auto installed = [&](const std::string& id) { return until([&](Context& c) {
        const auto* m = c.plugin_store_view ? c.plugin_store_view->find(id) : nullptr;
        return m && m->installed && !module_busy(*c.plugin_store_view, id); }, 60); };
    auto leave = [&] { // out of GET MORE, its group and its sheet, by B1, then out of the picker
        for (int n = 0; n < 4 && page() == PageId::Modules; ++n) press(B::TopLeft);
        settled();
        with([](Context& c) { if (c.ui.page == PageId::Plugins) c.close_plugin_picker(); return 0; });
        tick();
    };
    // Track 1 a keygroup: one that takes an instrument, effects and MIDI FX.
    with([&](Context& c) { c.plugins = rack.get(); c.load_sound(0, EngineKind::Keygroup, 0); c.select_track(0); return 0; });
    shell.set_modules(&manager);

    // ---- The row: none without a store; last in the main list for an instrument and an effect; none for a MIDI FX slot.
    check(picker(Target::Instrument) && joined(listed()) == "Schwung", "no store: no row (" + joined(listed()) + ")");
    leave();
    shell.set_plugin_store(shop.get());
    check(picker(Target::Instrument) && joined(listed()) == "Schwung|Get more" && store_rows() == 1, "an empty Plugins folder: Get more last (" + joined(listed()) + ")");
    leave();
    write(plugins_at / "Zed - VST - Zebra/plugin.json", R"({"name": "Zebra", "isInstrument": true})");
    write(plugins_at / "Below/Zed - VST - Under/plugin.json", R"({"name": "Under", "isInstrument": true})");
    for (const Target target : {Target::Instrument, Target::Effect}) {
        check(picker(target) && joined(listed()) == "Schwung|Below|Zebra|Get more" && view().files.back().store,
              "after the plug-ins, last (" + joined(listed()) + ")");
        check(pick_row(named("Below")) && until([&](Context&) { return !view().looking && !view().home; }, 10) && joined(listed()) == "Under",
              "not in a folder below (" + joined(listed()) + ")");
        leave();
    }
    check(picker(Target::NoteFx) && joined(listed()) == "Schwung|Below|Zebra", "a MIDI FX slot: no row (" + joined(listed()) + ")");
    leave();

    // ---- The instruments, and back to the row.
    check(picker(Target::Instrument), "the picker");
    check(pick_row(named("Schwung")) && until([&](Context&) { return view().name == "Schwung" && !view().looking; }, 10), "into the Schwung folder");
    press(B::TopLeft); // up: on the Schwung row, the first
    check(until([&](Context&) { return view().home && !view().looking; }, 10) && pick_row(is_store_row) && page() == PageId::Modules, "Push on Get more opens GET MORE");
    check(until([&](Context& c) { return c.plugin_store_view && c.plugin_store_view->live && !c.plugin_store_view->refreshing(); }, 30), "the list fetched as it opens");
    if (!with([](Context& c) { return bool(c.plugin_store_view); })) { std::printf("STORE: no list, nothing more to check\n"); rack.reset(); return 1; }
    check(joined(rows()) == "Melodee Poly|Melodee PD|Melodee Chip|Melodee Modules|MPC Plaits", "the five instruments (" + joined(rows()) + ")");
    check(with([](Context& c) { return c.ui.modules_count; }) == 5, "counted");
    check(says(module_catalog_words(state()), "List up to date, checked "), "the list's line: " + module_catalog_words(state()));
    check(cursor_to("Melodee Poly") && key_of("melodee-poly") == ModuleKey::Install && fact_of("melodee-poly") == "1.0.0", "Melodee Poly: INSTALL, its version");
    press(B::WheelPush);
    check(opened() && lines_of("melodee-poly") == "Melodee Poly\nEllic Studio\nVersion 1.0.0\nPolysynth\n", "Push reads about it (" + lines_of("melodee-poly") + ")");
    press(B::TopLeft);
    check(!opened() && page() == PageId::Modules, "B1 back to the list");
    press(B::TopLeft);
    check(page() == PageId::Plugins && until([&](Context& c) { const auto v = view(); return !v.looking && v.home && v.files.size() == 4 && c.ui.plugins_cursor == 3; }, 10),
          "B1 again: the picker, on Get more (row " + std::to_string(with([](Context& c) { return int(c.ui.plugins_cursor); })) + ")");
    leave();

    // ---- The effects: the GreasyCratez folder after the rest, opened and left.
    check(get_more(Target::Effect, 0, 0), "GET MORE for a track's effect slot");
    check(joined(rows()) == "Neural Amp Modeler|[GreasyCratez 3]", "the effects, then the folder (" + joined(rows()) + ")");
    check(cursor_to("[GreasyCratez 3]") && with([](Context& c) { return !c.module_in_hand() && c.ui.modules_count == 2; }), "the folder in hand");
    press(B::TopMiddle);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::None; }), "no REMOVE on it");
    press(B::WheelPush);
    check(group() == 1 && !opened() && joined(rows()) == "Backspinz|Bathhouse|Bugz", "Push opens it (" + joined(rows()) + ")");
    check(with([](Context& c) { return c.ui.modules_cursor == 0 && c.ui.modules_count == 3; }), "on its first");
    wheel(2);
    press(B::WheelPush);
    check(opened() && with([](Context& c) { const auto* m = c.module_in_hand(); return m && m->name == "Bugz"; }), "Push there opens the effect");
    press(B::TopLeft);
    check(!opened() && group() == 1, "B1: the folder's list");
    press(B::TopLeft);
    check(group() == 0 && page() == PageId::Modules && with([](Context& c) { return c.ui.modules_cursor == 1 && c.ui.modules_count == 2; }), "B1: back on the folder's row");
    press(B::TopRight);
    check(group() == 1, "B3 OPEN opens it too");
    leave();

    // ---- An install, Schwung's manager at work at the same time: each result said, the header's pill elsewhere.
    control("fake=slow");
    control("zips=slow");
    check(get_more(Target::Instrument), "GET MORE for the instrument");
    check(cursor_to("Melodee Poly"), "Melodee Poly in hand");
    with([](Context& c) { c.play(); return 0; });
    press(B::TopRight);
    check(until([&](Context& c) { const auto& s = c.plugin_store_view; return s->working && s->job.id == "melodee-poly" && s->job.step == "download" && s->job.done > 0; }, 20), "INSTALL: it downloads");
    check(says(fact_of("melodee-poly"), "Downloading ") && ends_with(fact_of("melodee-poly"), " MB") && key_of("melodee-poly") == ModuleKey::None, "its row (" + fact_of("melodee-poly") + ")");
    check(with([](Context& c) { return c.ui.job_page == uint8_t(PageId::Modules); }), "no pill over its own page");
    check(cursor_to("Melodee PD"), "Melodee PD in hand");
    press(B::TopRight);
    check(until([&](Context&) { return fact_of("melodee-pd") == "Queued"; }, 5), "another queued (" + fact_of("melodee-pd") + ")");
    leave();
    check(with([](Context& c) { return std::string(c.ui.job).rfind("Installing", 0) == 0; }), "the header's pill elsewhere (" + with([](Context& c) { return std::string(c.ui.job); }) + ")");
    check(picker(Target::Instrument) && pick_row(named("Schwung")) && until([&](Context&) { return view().name == "Schwung" && !view().looking; }, 10)
              && pick_row([](const PluginFile& f) { return f.more; }), "Schwung's own Get more");
    check(until([&](Context& c) { return c.ui.page == PageId::Modules && c.modules_view && c.modules_view->live; }, 30), "its catalog");
    check(joined(rows()) == "Fake|Webstream|Samplerobot", "lists only Schwung's (" + joined(rows()) + ")");
    check(says(module_catalog_words(shown()), "Catalog up to date"), "and says catalog (" + module_catalog_words(shown()) + ")");
    check(until([&](Context& c) { return c.plugin_store_view->working && c.ui.job[0] && c.ui.job_page != uint8_t(PageId::Modules); }, 5), "the store's job is said over Schwung's page");
    press(B::TopRight);
    check(until([&](Context& c) { return c.modules_view->working && c.modules_view->job.id == "fake" && c.plugin_store_view->working; }, 20), "Schwung's manager and the store at work at once");
    leave();
    check(until([&](Context& c) {
        const auto *a = c.modules_view.get(), *b = c.plugin_store_view.get();
        return !a->working && a->queue.empty() && !b->working && b->queue.empty() && a->find("fake")->installed && b->find("melodee-pd")->installed; }, 60), "both done, the page left");
    check(until([&](Context&) { return was_said("Installed Fake") && was_said("Installed Melodee Poly") && was_said("Installed Melodee PD"); }, 5), "each said (" + joined(notices) + ")");
    check(with([](Context& c) { return c.host.playing(); }), "the song plays on");
    with([](Context& c) { c.stop(); return 0; });
    control("fake=good");
    control("zips=good");

    // ---- LOAD, for each shape a plug-in's folder has; into the slot the picker was opened for.
    auto load = [&](const std::string& id, const char* name, const char* path, bool instrument) {
        if (!cursor_to(name)) { check(false, std::string(name) + " in hand"); return; }
        if (key_of(id) == ModuleKey::Install) press(B::TopRight);
        check(installed(id) && key_of(id) == ModuleKey::Load && fact_of(id) == "Installed", std::string(name) + " installed: LOAD (" + fact_of(id) + ")");
        check(page() == PageId::Modules, "nothing loaded by itself");
        press(B::TopRight);
        check(until([&](Context& c) { return c.ui.page != PageId::Modules; }, 10), std::string(name) + ": LOAD leaves GET MORE (" + said() + ")");
        const std::string at = with([&](Context& c) {
            const auto& slot = c.project.chain(0).slots[0];
            const bool there = instrument ? c.track().engine == EngineKind::Plugin && c.track().plugin < max_plugins : slot.kind == plugin_effect_kind;
            return there ? std::string(c.project.plugins[instrument ? size_t(c.track().plugin) : size_t(slot.params[0])].path) : std::string();
        });
        check(ends_with(at, std::string("/Melodee/Plugins/") + path), std::string(name) + " in its slot (" + at + ")");
    };
    check(get_more(Target::Instrument), "GET MORE for the instrument");
    check(cursor_to("Melodee Poly") && key_of("melodee-poly") == ModuleKey::Load, "Melodee Poly: LOAD");
    with([](Context& c) { c.module_b3(); c.select_track(1); return 0; }); // another track in hand before the rack has listed it
    check(until([&](Context&) { return said() == "Not loaded"; }, 5) && with([](Context& c) {
        return c.project.tracks[0].engine != EngineKind::Plugin && c.project.tracks[1].engine != EngineKind::Plugin; }), "another track in hand: loaded on neither (" + said() + ")");
    with([](Context& c) { c.select_track(0); return 0; });
    load("melodee-poly", "Melodee Poly", "Ellic Studio - VST - Melodee Poly", true);
    check(get_more(Target::Instrument), "GET MORE for the instrument again");
    load("melodee-modules", "Melodee Modules", "Melodee Modules/Melodee Modules.clap", true);
    // Over a plug-in in use, where that is asked first (the stock profile): the rows LOAD goes by are those of the listing it
    // asked for, with a folder copied there since the last one, and the yes loads what was asked about, wherever its row is.
    check(get_more(Target::Instrument) && cursor_to("Melodee Poly"), "Melodee Poly in hand, Melodee Modules in the slot");
    const auto in_slot = [&] { return with([](Context& c) { return std::string(c.project.plugins[size_t(c.track().plugin)].path); }); };
    const size_t rows_before = view().files.size();
    write(plugins_at / "AAA - VST - Aardvark/plugin.json", R"({"name": "Aardvark", "isInstrument": true})");
    const AppProfile profile = app_profile();
    app_profile().stock_sequencer = true;
    press(B::TopRight);
    check(until([&](Context& c) { return c.ui.ask == UiState::Ask::ReplacePlugin; }, 10) && view().files.size() == rows_before + 1, "the question, once the folder is listed anew");
    check(with([&](Context& c) { return c.ui.plugins_cursor < view().files.size() && view().files[c.ui.plugins_cursor].name == "Melodee Poly"; }), "its row in hand");
    write(plugins_at / "AAA - VST - Abalone/plugin.json", R"({"name": "Abalone", "isInstrument": true})");
    rack->relist();
    check(until([&](Context&) { return view().files.size() == rows_before + 2; }, 10) && with([](Context& c) { return c.ui.ask == UiState::Ask::ReplacePlugin; }), "another folder above it meanwhile");
    press(B::TopRight);
    check(ends_with(in_slot(), "VST - Melodee Poly"), "the yes loads the one asked about (" + in_slot() + ")");
    // The one asked about gone from the card by the yes: nothing replaced.
    check(get_more(Target::Instrument) && cursor_to("Melodee Modules"), "Melodee Modules in hand");
    press(B::TopRight);
    check(until([&](Context& c) { return c.ui.ask == UiState::Ask::ReplacePlugin; }), "asked again (" + said() + ")");
    fs::rename(plugins_at / "Melodee Modules", card / "away");
    rack->relist();
    check(until([&](Context&) { const auto v = view(); return std::none_of(v.files.begin(), v.files.end(), named("Melodee Modules")); }, 10), "its folder gone meanwhile");
    press(B::TopRight);
    check(ends_with(in_slot(), "VST - Melodee Poly") && said() == "Not found", "nothing loaded (" + said() + ", " + in_slot() + ")");
    fs::rename(card / "away", plugins_at / "Melodee Modules");
    app_profile() = profile;
    for (const char* name : {"AAA - VST - Aardvark", "AAA - VST - Abalone"}) fs::remove_all(plugins_at / name);
    leave();
    check(get_more(Target::Effect, 0, 0), "GET MORE for the effect");
    load("neural-amp-modeler", "Neural Amp Modeler", "Neural Amp Modeler/NeuralAmpModeler.vst3", false);
    check(get_more(Target::Effect, 0, 0) && open_group(), "the GreasyCratez folder");
    load("backspinz", "Backspinz", "GreasyCratez/GreasyCratez - VST - Backspinz", false);
    check(fs::exists(card / "Melodee/Plugin Screens/Backspinz Panel/screen.json"), "its panel with it");

    // ---- A panel missing: LOAD in the list, INSTALL AGAIN once opened, with the reason.
    fs::remove_all(card / "Melodee/Plugin Screens/Backspinz Panel");
    shop->refresh();
    check(get_more(Target::Effect, 0, 0) && open_group() && cursor_to("Backspinz"), "Backspinz in hand");
    check(until([&](Context&) { return !plugin("backspinz").again.empty(); }, 10) && key_of("backspinz") == ModuleKey::Load && fact_of("backspinz") == "Its panel is missing", "its panel missing: LOAD in the list (" + fact_of("backspinz") + ")");
    press(B::WheelPush);
    check(key_of("backspinz", true) == ModuleKey::Again && says(lines_of("backspinz"), "Its panel is missing."), "INSTALL AGAIN once opened, and why (" + lines_of("backspinz") + ")");
    press(B::TopRight);
    check(until([&](Context& c) { return c.plugin_store_view->find("backspinz")->again.empty() && !c.plugin_store_view->working; }, 30)
              && fs::exists(card / "Melodee/Plugin Screens/Backspinz Panel/screen.json") && page() == PageId::Modules, "B3 there brings it back");
    check(opened() && key_of("backspinz", true) == ModuleKey::Load, "then LOAD there too");
    leave();

    // ---- An update: the row, the words, UPDATE; a copy of no known version.
    serve("shop-2");
    shop->refresh();
    check(get_more(Target::Instrument) && until([&](Context&) { return plugin("melodee-poly").update; }, 20), "Melodee Poly 1.1.0 out");
    check(cursor_to("Melodee Poly") && fact_of("melodee-poly") == "Update" && key_of("melodee-poly") == ModuleKey::Update, "its row says Update, B3 UPDATE");
    check(plugin("melodee-poly").installed_version.empty() && says(lines_of("melodee-poly"), "\nVersion 1.1.0 out\n"), "the version there not known: not said (" + lines_of("melodee-poly") + ")");
    press(B::TopRight);
    check(until([&](Context&) { return !plugin("melodee-poly").update && key_of("melodee-poly") == ModuleKey::Load; }, 30) && says(lines_of("melodee-poly"), "Version 1.1.0 installed"), "UPDATE: 1.1.0, then LOAD");

    // ---- REMOVE: asked first, saying what goes; one the project uses too.
    press(B::TopMiddle);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::RemoveModule && std::string(c.ui.ask_name.data()) == "Melodee Poly" && RemoveAsks(c.ui.ask_target) == RemoveAsks::Plugin; }), "REMOVE asks first");
    check(with([](Context& c) { return ask_detail(c.project, c.ui, Pattern {}); }) == "The plug-in goes. Get more brings it back. Undo can't. Files you added stay.", "what goes");
    press(B::TopLeft);
    check(with([](Context& c) { return c.ui.ask == UiState::Ask::None; }) && plugin("melodee-poly").installed, "CANCEL: still there");
    const unsigned told = rack->card_changes();
    press(B::TopMiddle);
    press(B::TopRight);
    check(until([&](Context&) { return !plugin("melodee-poly").installed; }, 20) && !fs::exists(plugins_at / "Ellic Studio - VST - Melodee Poly/melodee_poly.so"), "REMOVE: gone from the card");
    check(until([&](Context&) { return rack->card_changes() != told && was_said("Removed Melodee Poly"); }, 5), "said, and the rack told");
    leave();
    check(get_more(Target::Effect, 0, 0) && open_group() && cursor_to("Backspinz"), "Backspinz in hand");
    press(B::TopMiddle);
    press(B::TopRight);
    check(until([&](Context&) { return !plugin("backspinz").installed; }, 20) && group() == 1, "a GreasyCratez effect removed, its folder still open");
    check(with([](Context& c) { const auto& slot = c.project.chain(0).slots[0]; return slot.kind == plugin_effect_kind && ends_with(c.project.plugins[size_t(slot.params[0])].path, "VST - Backspinz"); }),
          "the project still names it");
    leave();
    // Copied there by hand: no record of its files, so a removal takes them all.
    for (const char* file : {"plugin.json", "melodee_chip.so"}) write(plugins_at / "Ellic Studio - VST - Melodee Chip" / file, read(fs::path(served) / "by-hand" / file));
    shop->refresh();
    check(get_more(Target::Instrument) && cursor_to("Melodee Chip") && until([&](Context&) { return plugin("melodee-chip").installed; }, 10), "Melodee Chip copied by hand: installed");
    press(B::TopMiddle);
    check(with([](Context& c) { return ask_detail(c.project, c.ui, Pattern {}); }) == "The plug-in goes. Get more brings it back. Undo can't. Files you added go too.", "the question says files added go too");
    press(B::TopLeft);

    // ---- The question said that files added stay, and the copy there has no record of its files by the yes: not removed.
    const fs::path pd = plugins_at / "Ellic Studio - VST - Melodee PD";
    const auto asked_of_files = [&] { return with([](Context& c) { return c.ui.ask == UiState::Ask::RemoveModule ? int(c.ui.ask_target) : -1; }); };
    check(cursor_to("Melodee PD"), "Melodee PD in hand");
    write(pd / "mine.txt", "mine");
    press(B::TopMiddle);
    check(asked_of_files() == int(RemoveAsks::Plugin), "files added stay");
    fs::rename(pd / ".melodee-files", card / "record");
    shop->refresh();
    check(until([&](Context&) { return plugin("melodee-pd").takes_all; }, 20) && asked_of_files() == int(RemoveAsks::Plugin), "the card changes behind the question");
    const auto jobs_before = state().lasts;
    press(B::TopRight);
    check(said() == "Card changed" && state().lasts == jobs_before && !state().working && state().queue.empty() && fs::exists(pd / "mine.txt"), "the yes removes nothing (" + said() + ")");
    fs::rename(card / "record", pd / ".melodee-files");
    shop->refresh();
    check(until([&](Context&) { return !plugin("melodee-pd").takes_all && !state().refreshing(); }, 20), "its record back");
    press(B::TopMiddle);
    fs::remove(pd / ".melodee-files"); // not seen by the store yet: its own look refuses it
    press(B::TopRight);
    check(until([&](Context&) { return state().lasts > jobs_before && !state().working; }, 20) && said() == "Not removed" && fs::exists(pd / "mine.txt"), "nor does the store's job (" + said() + ")");
    check(says(lines_of("melodee-pd"), "Not removed: Melodee PD. The card changed. Look again."), "and why (" + lines_of("melodee-pd") + ")");
    press(B::TopMiddle);
    check(asked_of_files() == int(RemoveAsks::PluginAndFiles), "asked again: files added go too");
    press(B::TopRight);
    check(until([&](Context&) { return !plugin("melodee-pd").installed; }, 20) && !fs::exists(pd), "then it goes");
    leave();

    // ---- Another list while the page is open: the group opened, and the plug-in opened, not in it.
    check(get_more(Target::Effect, 0, 0) && open_group() && cursor_to("Bathhouse"), "Bathhouse in hand");
    press(B::WheelPush);
    serve("shop-3");
    shop->refresh();
    check(opened() && until([&](Context&) { return !plugin("bathhouse").in_catalog; }, 20), "a list with none of GreasyCratez's");
    check(group() == 0 && !opened() && joined(rows()) == "Neural Amp Modeler" && with([](Context& c) { return c.ui.modules_cursor == 0 && c.ui.modules_count == 1; }), "back at the top (" + joined(rows()) + ")");
    serve("shop-4");
    shop->refresh();
    check(until([&](Context&) { return rows().size() == 2; }, 20), "the folder back with the next list");
    leave();
    check(get_more(Target::Instrument) && cursor_to("Melodee PD"), "Melodee PD in hand");
    press(B::WheelPush);
    with([](Context& c) { c.ui.modules_scroll = 1; return 0; });
    serve("shop-5");
    shop->refresh();
    check(opened() && until([&](Context&) { return rows().size() == 4; }, 20), "a list without it");
    check(!opened() && with([](Context& c) { return c.ui.modules_count == 4 && c.ui.modules_scroll == 0; }), "its page closed, not another's shown");
    press(B::WheelPush);
    serve("shop-6");
    shop->refresh();
    check(until([&](Context&) { return rows().size() == 5; }, 20) && opened() && with([](Context& c) { const auto* m = c.module_in_hand(); return m && m->name == "Melodee Chip"; }), "one still listed stays open, on its own row");
    press(B::TopLeft);

    // ---- The card pulled during an install: one row in the picker for both catalogs.
    control("zips=slow");
    check(cursor_to("MPC Plaits"), "MPC Plaits in hand");
    press(B::TopRight);
    check(until([&](Context& c) { const auto& s = c.plugin_store_view; return s->working && s->job.step == "download" && s->job.done > 0; }, 20), "it downloads");
    manager.set_card("");
    shop->set_card("");
    rack->set_card("");
    modules_at.clear();
    check(until([&](Context& c) { return !c.plugin_store_view->working && c.plugin_store_view->card.empty(); }, 20), "the job ends with the card");
    check(module_catalog_words(state()) == "No SD card in the MPC. Put one in to install plug-ins.", "the page says a card is needed (" + module_catalog_words(state()) + ")");
    check(group() == 0 && cursor_to("MPC Plaits"), "its row still in hand");
    press(B::TopRight);
    check(said() == "Needs a card" && state().queue.empty(), "INSTALL without a card: says so (" + said() + ")");
    press(B::TopLeft);
    check(until([&](Context&) { const auto v = view(); return !v.looking && v.root.empty() && v.files.size() == 1 && v.files[0].more && v.files[0].why == "Needs a card"; }, 10),
          "no card: one Get more row, for both (" + joined(listed()) + ")");
    press(B::WheelPush);
    check(page() == PageId::Plugins && said() == "Needs a card", "Push on it: says so, stays");
    control("zips=good");
    modules_at = (card / "Melodee/Schwung/modules").string();
    leave();

    // ---- Offline: the list kept is browsed, INSTALL says how to go online; with none, the same words and TRY AGAIN.
    auto offline = [&](const fs::path& on) {
        shell.set_plugin_store(nullptr);
        shop->stop();
        with([](Context& c) { c.plugin_store_view.reset(); c.plugin_store_said = ~0ull; return 0; });
        shop = std::make_unique<store::Store>(key_pem.c_str(), store::StoreSources {dead + "/files/plugins.json", dead + "/files"}, limits);
        shop->start();
        shop->set_card(on.string());
        manager.set_card(on.string());
        rack->set_card(on.string());
        shell.set_plugin_store(shop.get());
    };
    offline(card);
    check(get_more(Target::Instrument), "GET MORE offline");
    check(until([&](Context&) { return state().network == "offline" && !state().refreshing(); }, 30) && rows().size() == 5, "the card's copy listed (" + joined(rows()) + ")");
    check(says(module_catalog_words(state()), "Saved copy of the list, from "), "and says so: " + module_catalog_words(state()));
    check(cursor_to("MPC Plaits") && key_of("mpc-plaits") == ModuleKey::Install, "MPC Plaits: INSTALL");
    press(B::TopRight);
    check(with([](Context& c) { return c.ui.modules_offline; }) && state().queue.empty() && !state().working, "INSTALL offline: how to go online, nothing queued");
    press(B::TopRight);
    check(until([&](Context& c) { return c.ui.modules_trying == 2; }, 30), "TRY AGAIN: still no answer");
    press(B::TopLeft);
    check(with([](Context& c) { return !c.ui.modules_offline && c.ui.page == PageId::Modules; }), "B1: the list again");
    leave();
    offline(empty_card);
    check(get_more(Target::Effect, 0, 0), "GET MORE offline, no list ever");
    check(until([&](Context&) { return state().network == "offline" && !state().refreshing(); }, 30) && rows().empty() && module_catalog_words(state()) == "No list yet",
          "none listed, and said (" + module_catalog_words(state()) + ")");
    press(B::TopRight);
    check(with([](Context& c) { return int(c.ui.modules_trying); }) != 0, "TRY AGAIN there too");
    leave();

    std::printf("STORE %u of %u checks passed\n", passed, passed + failed);
    shell.set_plugin_store(nullptr);
    shop->stop();
    manager.stop();
    rack.reset();
    return failed ? 1 : 0;
}

} // namespace melodee
