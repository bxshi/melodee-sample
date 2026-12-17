// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// --melodee-schwung-nav MODULES CODE [OUT [SYNTH]] (tests/test_schwung_host.py): a Schwung module's own pages by the
// MPC's own controls, pressed and turned on a real shell as a person would, the stand-ins (tests/schwung/fake_*) in
// MODULES as Schwung lays its modules out, Schwung's screen code from CODE, the MPC's device (schwung/mpc_device.h)
// with the tests' folders. On a PLUGIN track's PANEL: B1 goes up a level wherever a push led, BACK on its key, and
// keeps its own job at the top; Minus / Plus take K1-K3 over the page's knobs three at a time and on to the next page;
// K1 on the second set turns the fourth knob, as Melodee's card of a plug-in's value, a pot picking its value up; a
// name the page asks for is asked on Melodee's naming screen, typed and answered, or cancelled; Shift with the
// encoder's push reaches the module. The same B1 and K1 on an effect's full page and on a MIDI FX's; outside those full
// pages, under their slots, the module's picture at its own size above the cards. OUT: the pages
// as previews. SYNTH: another synth in MODULES (sound_generators/SYNTH) in place of the stand-in, its first page's
// two first sets shot into OUT, nothing checked.
#include "melodee/tools.h"
#include "melodee/engine/engine_host.h"
#include "melodee/engine/engine_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/page.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_users.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/model/project_file.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/track_colours.h"
#include "melodee/ui/paint.h"
#include "drivers/platform.h"
#include "runtime/screen.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace melodee {
namespace {

std::string modules_at, code_at, data_at; // the device's folders (its functions take no arguments)
// The clock a pot's touch is let go by (Device::touch_clock): still, but for elapse() in the check, so the second
// after a pot rests goes by when the check says, however slow the machine.
std::atomic<uint64_t> touch_ms {1000000};

// The MPC's device, its controls and naming screen as on the MPC, its folders the tests'.
void use_tests_mpc() {
    schwung::Device device = schwung::mpc_device();
    device.modules_root = [] { return modules_at; };
    device.code_root = [] { return code_at; };
    device.data_root = [] { return data_at; };
    device.held_back = nullptr;
    device.stage = nullptr;
    device.unstage = nullptr;
    device.on_card = false;
    device.touch_clock = [] { return touch_ms.load(); };
    schwung::use_device(device);
    schwung::register_modules();
}

void draw(juce::Graphics& g, const Snapshot& s) {
    show_track_colours(s.project);
    ui::use_palette(s.ui.settings.palette);
    ui::use_face(ui::palette().face >= 0 ? unsigned(ui::palette().face) : s.ui.settings.font);
    ui::Paint p(g);
    g.fillAll(ui::colour::bg);
    page_spec(s.ui.page).draw(p, s);
    draw_overlays(p, s);
}

} // namespace

int schwung_nav_check(const std::string& modules, const std::string& code, const std::string& out, const std::string& synth_id) {
    namespace fs = std::filesystem;
    modules_at = fs::absolute(modules).string();
    code_at = fs::absolute(code).string();
    data_at = (fs::temp_directory_path() / "melodee-schwung-nav").string();
    fs::remove_all(data_at);
    fs::create_directories(data_at);
    if (!out.empty()) fs::create_directories(out);
    use_tests_mpc();

    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    uint32_t now = 1000;
    unsigned failed = 0, passed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (ok) ++passed;
        else { std::printf("SCHWUNG_NAV failed: %s\n", what.c_str()); ++failed; }
        std::fflush(stdout);
    };
    using B = SurfaceButton;
    SurfaceLights lights;
    auto send = [&](const SurfaceEvent& e) { shell.surface(e, now += 20); shell.lights(lights, now); };
    auto key = [&](B b, bool down) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(b); e.input.pressed = down; send(e); };
    // The same, what was found said once `ok` is known (`found` is asked after it).
    auto check_found = [&](bool ok, const std::string& what, auto&& found) { check(ok, what + " (" + found() + ")"); };
    auto with = [&](auto&& what) { return shell.console(now, what); };
    std::array<int32_t, 2 * EngineHost::block> audio {};
    auto play = [&] { for (int n = 0; n < 4; ++n) owned_host->render(audio.data(), EngineHost::block, 1.0f); }; // what K1-K3 set, sent
    auto rack = std::make_unique<PluginRack>(*owned_host, "schwung-nav-");
    auto tick = [&] {
        now += 60;
        play();
        with([](Context& c) { c.plugins_tick(c.now); return 0; });
    };
    // The module's pages answer on the rack's screen thread: ticks go by, each a frame's time of the shell's clock,
    // until `ready` (asked between them), for at most `most` of the real clock: a slow machine takes longer, it does
    // not fail sooner. wait(): `ready` asked of the shell.
    auto until = [&](auto&& ready, std::chrono::seconds most = std::chrono::seconds(60)) {
        const auto end = std::chrono::steady_clock::now() + most;
        for (;;) {
            tick();
            if (ready()) return true;
            if (std::chrono::steady_clock::now() > end) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    };
    auto wait = [&](auto&& ready) { return until([&] { return with([&](Context& c) { return ready(c); }); }); };
    // Every input handed to the page and a frame drawn after it (PluginRack::screen_settled()), then a tick: the panel
    // as the page has it now.
    auto calm = [&] { until([&] { return rack->screen_settled(); }); tick(); };
    auto press = [&](B b) { key(b, true); key(b, false); calm(); };
    auto shifted = [&](B b) { key(B::Shift, true); key(b, true); key(b, false); key(B::Shift, false); calm(); };
    auto control = [&](SurfaceControl c, int delta, int value) {
        SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(c); e.input.delta = delta; e.input.value = uint8_t(value);
        send(e);
    };
    auto wheel = [&](int delta) { control(SurfaceControl::Wheel, delta, 0); calm(); };
    auto pot = [&](unsigned k, int value) { control(SurfaceControl(unsigned(SurfaceControl::K1) + k), 0, value); };
    auto panel = [&] { return with([](Context& c) { return c.ui.plugin_panel; }); };
    auto deep = [&] { return (panel().screen_keys & screen_key_up) != 0; };
    auto page = [&] { return std::string(panel().screen_set.page); };
    auto set = [&] { return int(panel().screen_set.set); };
    auto sets = [&] { return int(panel().screen_set.sets); };
    auto cell = [&](unsigned k) { return std::string(panel().screen_set.cells[k].name); };
    auto stage_kind = [&] { return with([](Context& c) { return stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())).kind; }); };
    auto said = [&](const std::string& where) {
        const auto p = panel();
        std::printf("SCHWUNG_NAV %s: page \"%s\" set %d of %d (%d knobs) [%s|%s|%s] %s\n", where.c_str(), p.screen_set.page,
                    int(p.screen_set.set) + 1, int(p.screen_set.sets), int(p.screen_set.count), p.screen_set.cells[0].name,
                    p.screen_set.cells[1].name, p.screen_set.cells[2].name, p.screen_keys & screen_key_up ? "below its top" : "at its top");
        std::fflush(stdout);
    };
    // Outside the full page (an effect's strip under its chain's slots, a MIDI FX's under its slots), the module's
    // picture at its own size in the room above the K1-K3 cards, which stay whole.
    auto strip_clear = [&](const std::string& what) {
        auto picture = [&] {
            auto s = std::make_unique<Snapshot>();
            shell.snapshot(*s, now);
            return plugin_screen_shown(*s, 1) ? std::make_unique<ScreenPicture>(*s->plugin_picture) : nullptr;
        };
        check_found(until([&] { return picture() != nullptr; }, std::chrono::seconds(10)), what + ": its picture under the slots", [&] {
            auto s = std::make_unique<Snapshot>();
            shell.snapshot(*s, now);
            const auto at = plugin_screen_place(s->project, s->ui);
            return "place " + std::to_string(at.entry) + "/" + std::to_string(at.area) + ", picture " +
                   (s->plugin_picture ? std::to_string(s->plugin_picture->entry) + "/" + std::to_string(s->plugin_picture->area) + " " +
                                            std::to_string(s->plugin_picture->width) + "x" + std::to_string(s->plugin_picture->height) : std::string("none")) +
                   ", screen " + std::to_string(int(s->ui.plugin_panel.screen)) + ", page " + std::to_string(int(s->ui.page));
        });
        const auto shown = picture();
        if (!shown) return;
        const auto box = screen_strip_box(*shown);
        check(box.getBottom() <= float(ui::zone::knobs_y) && box.getWidth() == float(shown->width) && box.getHeight() == float(shown->height),
              what + ": the picture at its own size above the cards (" + std::to_string(int(box.getX())) + ", " + std::to_string(int(box.getY())) +
              ", " + std::to_string(int(box.getWidth())) + " x " + std::to_string(int(box.getHeight())) + ")");
    };
    auto shoot = [&](const std::string& name) {
        if (out.empty()) return;
        calm();
        auto s = std::make_unique<Snapshot>();
        shell.snapshot(*s, now);
        for (int scale : {1, 2}) {
            juce::Image image(juce::Image::ARGB, screen_width * scale, screen_height * scale, true);
            {
                juce::Graphics g(image);
                g.addTransform(juce::AffineTransform::scale(float(scale)));
                draw(g, *s);
            }
            save_png(image, out + "/" + name + (scale == 1 ? std::string() : "@2x") + ".png");
        }
    };

    const bool own = synth_id.empty() || synth_id == "fake";
    const std::string synth = modules_at + "/sound_generators/" + (own ? std::string("fake") : synth_id), effect = modules_at + "/audio_fx/fake-fx",
                      arp = modules_at + "/midi_fx/fake-arp";
    unsigned entry = 0;
    auto entry_for = [](Project& project, const std::string& path, const char* name) {
        const unsigned e = unsigned(free_plugin_entry(project));
        std::snprintf(project.plugins[e].path, plugin_path_length, "%s", path.c_str());
        std::snprintf(project.plugins[e].name, sizeof project.plugins[e].name, "%s", name);
        return e;
    };
    with([&](Context& c) {
        c.plugins = rack.get();
        c.ui.settings.plugin_skins = true;
        c.ui.settings.knob_takeover = Takeover::Pickup;
        entry = entry_for(c.project, synth, own ? "Fake Synth" : synth_id.c_str());
        c.select_track(0);
        auto& t = c.track();
        t.plugin = uint8_t(entry); // as choose_plugin() puts one on a track, the audio thread told
        c.send({Command::Type::TrackPlugin, 0, 0, 0, int16_t(entry)});
        c.load_sound(0, EngineKind::Plugin, 0);
        c.sync_plugins();
        std::snprintf(t.name, sizeof t.name, "SYNTH");
        c.open(PageId::Stage);
        stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen);
        return 0;
    });
    const bool opened = wait([&](Context& c) {
        const auto& p = c.ui.plugin_panel;
        return p.entry == entry && p.status == PluginStatus::Ready && p.screen;
    });
    check(opened, "the synth opens on PANEL");
    if (!opened) {
        std::printf("SCHWUNG_NAV %u of %u checks passed\n", passed, passed + failed);
        return 1;
    }
    wait([](Context& c) { return c.ui.plugin_panel.screen_set.sets > 0; }); // its knobs, once its pages have drawn
    for (unsigned k = 0; k < 3; ++k) { // where the pots sit, as the MPC tells at the start: all the way down
        SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(unsigned(SurfaceControl::K1) + k); e.input.value = 0;
        e.syncing = true;
        send(e);
    }
    said("opened");
    if (!own) { // another synth's first page, set 1 and set 2: previews alone
        shoot(synth_id + "-set1");
        press(B::Plus);
        said("Plus");
        shoot(synth_id + "-set2");
        rack.reset();
        return 0;
    }

    // The pages as Schwung lays them out (the jog a page a detent): out to the first, then on to the one named, a
    // detent at a time, each once the page has changed.
    auto to = [&](const std::string& name) {
        wheel(-24);
        for (int n = 0; n < 24 && page() != name; ++n) {
            const std::string was = page();
            wheel(1);
            if (!until([&] { return page() != was; }, std::chrono::seconds(10))) break; // its last page
        }
        return page() == name;
    };
    auto values = [&] { return with([&](Context& c) { c.close_gesture(); return std::string(c.ui.plugin_panel.params[0].text); }); };
    // What a module keeps of itself (its state's "state"), asked until it answers: it answers between audio blocks, a
    // while at most each time.
    auto own_state = [&](unsigned at) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        for (;;) {
            const auto bytes = rack->state(at);
            const auto kept = juce::JSON::parse(juce::String::fromUTF8(reinterpret_cast<const char*>(bytes.data()), int(bytes.size())));
            if (kept.hasProperty("state")) {
                const auto own = juce::JSON::parse(kept["state"].toString());
                if (own.isObject() || std::chrono::steady_clock::now() > end) return own;
            } else if (std::chrono::steady_clock::now() > end) return juce::var();
            tick();
        }
    };
    auto searched = [&] { return own_state(entry)["searched"].toString().toStdString(); }; // what its page was answered
    const std::string first = page();

    // Its first page: the root's knobs, level and wave on set 1 (the third a hole), voices and preset on set 2.
    check(until([&] { return stage_kind() == StageKind::PluginScreen && !deep() && set() == 0 && sets() == 2 && cell(0) == "Level"
                             && (cell(1) == "Waveform" || cell(1) == "Wave") && cell(2).empty(); }),
          "PANEL: the first page, set 1 of 2, at its top");
    shoot("knobs-set1");
    // Minus / Plus: the sets, then the next page, from its first set; Minus from there, the page before on its last.
    press(B::Plus);
    said("Plus");
    check(until([&] { return set() == 1 && cell(0) == "Voices" && cell(1).empty() && cell(2).empty() && page() == first; }), "Plus: set 2, knob 4 alone");
    shoot("knobs-set2");
    // K1 on set 2 turns knob 4 (Voices) as Melodee's own card of a plug-in's value: through the pot's pickup, nothing
    // until it meets the value. (No plug-in's value is an undo step in Melodee: binding_scope(), undo_scope.cpp.)
    const std::string voices = values();
    check(with([](Context& c) { return page_bindings(c.project, c.ui, c.pattern())[0].kind == Binding::Kind::PluginParam; }),
          "K1 on Voices: Melodee's card of a plug-in's value");
    pot(0, 10);
    pot(0, 20);
    calm();
    check(values() == voices, "K1 away from Voices' value: picked up, not jumped (" + values() + ")");
    for (int at = 30; at <= 127; at += 8) pot(0, at);
    pot(0, 127);
    calm();
    check(until([&] { return values() == "8"; }), "K1 on set 2: Voices turned to its top (" + values() + ")");
    check(wait([](Context& c) { return std::string(c.ui.plugin_panel.screen_set.cells[0].value) == "8"; }),
          "and its page shows it (" + std::string(panel().screen_set.cells[0].value) + ")");
    press(B::Plus);
    said("Plus past the last set");
    check(until([&] { return page() != first && set() == 0; }), "Plus past the last set: the next page, its first set");
    press(B::Minus);
    said("Minus");
    check(until([&] { return page() == first && set() == 1; }), "Minus from there: the page before, on its last set");
    press(B::Minus);
    check(until([&] { return page() == first && set() == 0; }), "Minus: set 1");
    // The encoder to another page starts it on 1-3.
    press(B::Plus);
    wheel(1);
    wheel(-1);
    check(until([&] { return page() == first && set() == 0; }), "the encoder to another page and back: set 1");

    // B1 at the top: what it is today (the next of its pages: never BACK).
    check(!deep(), "at its top");
    press(B::TopLeft);
    check(stage_kind() != StageKind::PluginScreen, "B1 at its top: B1's own job, off PANEL as before");
    auto picture = [&] { const auto p = rack->screen_picture(); return p ? p->serial : 0u; };
    const uint32_t shown = picture();
    with([](Context& c) { stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen); return 0; });
    check(until([&] { return picture() > shown; }), "PANEL again: its page drawn anew");
    // The push: Schwung's section picker, below the top; B1 BACK closes it, PANEL kept.
    press(B::WheelPush);
    said("push");
    check(until([&] { return deep(); }), "the push: its section picker, below its top");
    press(B::TopLeft);
    check(until([&] { return !deep() && stage_kind() == StageKind::PluginScreen && page() == first; }), "B1 BACK: the picker closed, PANEL kept");
    // Shift + the push reaches it too (Schwung's Shift + click), not Melodee's way back.
    shifted(B::WheelPush);
    check(until([&] { return deep() && stage_kind() == StageKind::PluginScreen; }), "Shift + the push: to the module");
    press(B::TopLeft);
    check(until([&] { return !deep(); }), "B1 BACK again");
    // Shift + K1 turns its knob too.
    {
        const std::string level = values();
        key(B::Shift, true);
        for (int at = 0; at <= 127; at += 9) pot(0, at);
        pot(0, 127);
        key(B::Shift, false);
        calm();
        check(until([&] { return values() != level; }), "Shift + K1: the module's knob turned (" + level + " -> " + values() + ")");
    }
    // Its Module menu: in (BACK on B1), a row pushed to its list, and B1 out a level at a time, to its top.
    check(to("Module"), "the Module page");
    said("Module");
    check(until([&] { return !deep() && sets() == 0; }), "a menu at its top: no knobs");
    press(B::WheelPush);
    check(until([&] { return deep(); }), "the menu entered: below its top");
    shoot("menu-back");
    press(B::TopLeft);
    check(until([&] { return !deep() && stage_kind() == StageKind::PluginScreen && page() == "Module"; }), "B1 BACK: out of the menu, at its top");
    // A row's list (Swap Module's), two levels down: B1 goes where Schwung's Back goes (its chain editor sends it
    // back to the grid's presets, entered), a level a press, to the top, PANEL kept throughout.
    press(B::WheelPush);
    wheel(1);
    press(B::WheelPush);
    said("Swap Module's list");
    check(until([&] { return deep() && page() == "compselect" && stage_kind() == StageKind::PluginScreen; }), "a row's list: below its top, PANEL kept");
    int presses = 0;
    for (; presses < 4 && deep(); ++presses) {
        press(B::TopLeft);
        said("B1");
        if (stage_kind() != StageKind::PluginScreen) break;
    }
    check(until([&] { return !deep() && stage_kind() == StageKind::PluginScreen; }) && presses <= 3,
          "B1 BACK from the list: to its top, PANEL kept (" + std::to_string(presses) + " presses)");

    // A name its page asks for (the Browse page's search): Melodee's naming screen, its title and text the page's; OK
    // answers it, CANCEL cancels.
    check(to("Browse"), "the Browse page");
    said("Browse");
    auto asked = [&] { return with([](Context& c) { return c.ui.name.target == NameTarget::Plugin ? std::string(c.ui.name.title) + ":" + std::string(c.ui.name.text, c.ui.name.length) : std::string(); }); };
    // Entered (below its top), the drawn page's knobs are still the page's (the whole set of more than three: the
    // second synth's below).
    if (!deep()) press(B::WheelPush);
    said("Browse entered");
    check(until([&] { return deep() && sets() == 1 && cell(0) == "Level"; }), "Browse entered: its knobs in reach (" + std::to_string(sets()) + " sets)");
    if (asked().empty()) press(B::WheelPush);
    check(until([&] { return asked() == "Search:ab"; }), "the push on its search: the naming screen, \"Search\", \"ab\" (" + asked() + ")");
    shoot("naming-search");
    with([](Context& c) { c.ui.name.set("Drums"); return 0; });
    press(B::TopRight);
    check(until([&] { return asked().empty() && searched() == "Drums"; }), "OK: the page answered \"Drums\" (" + searched() + ")");
    press(B::WheelPush);
    check(until([&] { return asked() == "Search:ab"; }), "asked again");
    press(B::TopLeft);
    check_found(until([&] { return asked().empty(); }) && searched() == "Drums" && stage_kind() == StageKind::PluginScreen,
                "CANCEL: cancelled, nothing answered, PANEL kept", [&] { return searched() + ", " + asked() + (stage_kind() == StageKind::PluginScreen ? ", PANEL" : ", not PANEL"); });
    // A text is never changed by opening and confirming it: every printable kind on the naming screen as it is; an
    // accented letter, or more than a name holds, Schwung's own keyboard (its knobs none while it types).
    const std::string wide = " a/b: c?[]~#@!\"$%^&*+=<>{}|\\`; ";
    press(B::WheelPush);
    check(until([&] { return asked() == "Search:" + wide; }), "every printable kind: the naming screen, the text as it is (" + asked() + ")");
    press(B::TopRight);
    check(until([&] { return asked().empty() && searched() == wide; }), "OK: the page answered it unchanged (" + searched() + ")");
    press(B::WheelPush);
    said("an accented letter");
    check(until([&] { return deep() && sets() == 0; }) && asked().empty(), "an accented letter: Schwung's keyboard, not the naming screen");
    press(B::TopLeft);
    check_found(until([&] { return sets() == 1; }) && asked().empty() && searched() == wide, "B1: its keyboard cancelled, nothing answered",
                [&] { return searched() + ", " + asked() + ", " + std::to_string(sets()) + " sets"; });
    press(B::WheelPush);
    said("a long text");
    check(until([&] { return deep() && sets() == 0; }) && asked().empty(), "a text longer than a name holds: Schwung's keyboard");
    press(B::TopLeft);
    check_found(until([&] { return sets() == 1; }) && asked().empty() && searched() == wide, "B1: cancelled, nothing answered",
                [&] { return searched() + ", " + asked() + ", " + std::to_string(sets()) + " sets"; });
    for (int n = 0; n < 8 && deep(); ++n) press(B::TopLeft);
    check(until([&] { return !deep() && stage_kind() == StageKind::PluginScreen; }), "B1 BACK out of the page, to its top");

    // An effect's full page (a chain's slot, the push on it), and a MIDI FX's (Stage's MIDI FX page): K1 its first
    // knob, the push its picker, B1 BACK up, B1 at the top what it is today.
    unsigned fx = 0;
    with([&](Context& c) {
        fx = entry_for(c.project, effect, "Fake FX");
        c.open(PageId::Rack);
        const unsigned n = page_chain(c.project, c.ui);
        c.project.chain(n).slots[0] = {plugin_effect_kind, false, {int16_t(fx), 0, 0, 0, 0, 0}};
        c.sync_chain(n);
        c.sync_plugins();
        c.ui.fx_cursor[UiState::cursor_of(n)] = 0;
        return 0;
    });
    check(wait([&](Context& c) { return c.ui.plugin_panel.entry == fx && c.ui.plugin_panel.status == PluginStatus::Ready && c.ui.plugin_panel.has_screen; }),
          "the effect opens in the chain");
    press(B::WheelPush);
    check(wait([&](Context& c) { return c.ui.fx_panel && c.ui.plugin_panel.screen && c.ui.plugin_panel.screen_set.sets > 0; }), "the push: its full page");
    said("effect");
    check(until([&] { return cell(0) == "Gain"; }), "its knob on K1");
    {
        const std::string gain = values();
        for (int at = 0; at <= 127; at += 9) pot(0, at);
        pot(0, 127);
        calm();
        check(until([&] { return values() != gain; }), "K1 on its full page: Gain turned (" + gain + " -> " + values() + ")");
        check(wait([&](Context& c) { return std::string(c.ui.plugin_panel.screen_set.cells[0].value).rfind("0.5", 0) != 0; }),
              "and its page shows it (" + std::string(panel().screen_set.cells[0].value) + ")");
    }
    shoot("effect-full-page");
    check(to("Module"), "its Module page");
    press(B::WheelPush);
    check(until([&] { return deep(); }), "the push on its full page: into its menu");
    press(B::TopLeft);
    check(until([&] { return !deep(); }) && with([](Context& c) { return c.ui.fx_panel; }), "B1 BACK: up, the full page kept");
    press(B::TopLeft);
    check(wait([](Context& c) { return !c.ui.fx_panel; }), "B1 at its top: out of the full page, as before");
    with([](Context& c) { // its chain's page, the slot in hand, not pushed
        c.open(PageId::Rack);
        c.ui.fx_panel = false;
        c.ui.fx_cursor[UiState::cursor_of(page_chain(c.project, c.ui))] = 0;
        return 0;
    });
    strip_clear("the effect in its chain");
    shoot("effect-strip");

    unsigned midi = 0;
    with([&](Context& c) {
        midi = entry_for(c.project, arp, "Fake Arp");
        NoteFxSlot slot = new_note_fx(NoteFxKind::Plugin);
        slot.params[0] = int16_t(midi);
        const NoteFxChain was = c.track().note_fx;
        c.track().note_fx.slots[0] = slot;
        for (const auto& command : note_fx_commands(c.ui.track, was, c.track().note_fx)) c.send(command);
        c.sync_plugins();
        c.ui.note_fx_cursor[c.ui.track] = 0;
        c.open(PageId::Stage);
        stage_go(c.ui, EngineKind::Plugin, StageKind::NoteFx);
        return 0;
    });
    check(wait([&](Context& c) { return c.ui.plugin_panel.entry == midi && c.ui.plugin_panel.status == PluginStatus::Ready && c.ui.plugin_panel.has_screen; }),
          "the MIDI FX opens");
    press(B::WheelPush);
    check(wait([&](Context& c) { return c.ui.note_fx_panel && c.ui.plugin_panel.screen && c.ui.plugin_panel.screen_set.sets > 0; }), "the push: its full page");
    said("MIDI FX");
    check(until([&] { return cell(0) == "Octave"; }), "its knob on K1");
    {
        const std::string octave = values();
        for (int at = 0; at <= 127; at += 9) pot(0, at);
        pot(0, 127);
        calm();
        check(until([&] { return values() != octave; }), "K1 on a MIDI FX's full page: Octave turned (" + octave + " -> " + values() + ")");
    }
    shoot("midi-fx-full-page");
    check(to("Module"), "its Module page");
    press(B::WheelPush);
    check(until([&] { return deep(); }), "the push on its full page: into its menu");
    press(B::TopLeft);
    check(until([&] { return !deep(); }) && with([](Context& c) { return c.ui.note_fx_panel; }), "B1 BACK: up, the full page kept");
    shifted(B::WheelPush);
    check(until([&] { return deep(); }) && with([](Context& c) { return c.ui.note_fx_panel && !c.ui.sheet_open; }), "Shift + the push: to the module, not its sheet");
    press(B::TopLeft);
    check(until([&] { return !deep(); }) && with([](Context& c) { return c.ui.note_fx_panel; }), "B1 BACK");
    press(B::TopLeft);
    check(wait([](Context& c) { return !c.ui.note_fx_panel; }), "B1 at its top: out of the full page, as before");
    with([](Context& c) { // the MIDI FX page, the slot in hand, not pushed
        c.open(PageId::Stage);
        stage_go(c.ui, EngineKind::Plugin, StageKind::NoteFx);
        c.ui.note_fx_panel = false;
        c.ui.note_fx_cursor[c.ui.track] = 0;
        return 0;
    });
    strip_clear("the MIDI FX on its page");
    shoot("midi-fx-strip");

    // A module no longer on the card (removed, the project kept): its slot says so, NOT INSTALLED, on the FX page's line
    // as on its page.
    {
        unsigned gone = 0;
        with([&](Context& c) {
            gone = entry_for(c.project, modules_at + "/audio_fx/gone", "gone");
            c.open(PageId::Rack);
            const unsigned n = page_chain(c.project, c.ui);
            c.project.chain(n).slots[0] = {plugin_effect_kind, false, {int16_t(gone), 0, 0, 0, 0, 0}};
            c.sync_chain(n);
            c.sync_plugins();
            c.ui.fx_panel = false;
            c.ui.fx_cursor[UiState::cursor_of(n)] = 0;
            return 0;
        });
        const bool failed_here = wait([&](Context& c) { return c.ui.plugin_panel.entry == gone && c.ui.plugin_panel.status == PluginStatus::Failed; });
        check_found(failed_here && plugin_trouble(panel(), false) == "NOT INSTALLED" && plugin_trouble(panel(), true) == "NOT INSTALLED",
                    "a module removed: NOT INSTALLED", [&] {
                        return plugin_trouble(panel(), false).toStdString() + " / " + plugin_trouble(panel(), true).toStdString() + ", " + panel().error;
                    });
        shoot("missing-module");
    }

    // The synth again (the test's fake-files) with a file cell on its first page's second set, on another track: a
    // pot on the file cell opens its list and scrolls it, the list stays while the pot moves, the file loads once a
    // second after the pot rests (the touch clock's), and the set in hand stays the second; B1 in such a list cancels
    // it, nothing loaded then or a second later. Minus with no page before changes nothing the next page opens on.
    const std::string files_at = modules_at + "/sound_generators/fake-files";
    if (std::filesystem::is_directory(files_at)) {
        unsigned files = 0;
        with([&](Context& c) {
            files = entry_for(c.project, files_at, "Fake Files");
            c.select_track(1);
            auto& t = c.track();
            t.plugin = uint8_t(files);
            c.send({Command::Type::TrackPlugin, 1, 0, 0, int16_t(files)});
            c.load_sound(1, EngineKind::Plugin, 0);
            c.sync_plugins();
            c.open(PageId::Stage);
            stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen);
            return 0;
        });
        check(wait([&](Context& c) { const auto& p = c.ui.plugin_panel; return p.entry == files && p.status == PluginStatus::Ready && p.screen && p.screen_set.sets > 0; }),
              "a synth with a file cell opens on PANEL");
        auto loads = [&] { return int(own_state(files)["sets"]); }; // how many times its file was set
        said("files");
        const std::string top = page();
        check(until([&] { return set() == 0 && sets() == 2 && cell(0) == "Level"; }), "its first page, set 1 of 2");
        press(B::Minus);
        check(page() == top && set() == 0, "Minus on the first set of the first page: nothing before it");
        wheel(1);
        said("the next page");
        check(until([&] { return page() != top && set() == 0 && sets() == 2; }), "the encoder to the next page: its first set (" + std::to_string(set() + 1) + ")");
        wheel(-1);
        press(B::Plus);
        check(until([&] { return page() == top && set() == 1 && cell(0) == "Sample"; }), "Plus: the file cell on K1");
        { // K1 at the bottom, as the MPC tells where a pot sits
            SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(SurfaceControl::K1); e.input.value = 0;
            e.syncing = true;
            send(e);
        }
        const int before = loads();
        for (int at = 3; at <= 18; at += 3) pot(0, at);
        calm();
        check(until([&] { return deep(); }), "a pot on the file cell: its file list, below its top");
        said("the file list");
        check(set() == 1 && loads() == before, "the list open, nothing loaded, the set in hand kept (set " + std::to_string(set() + 1) + ", " +
              std::to_string(loads() - before) + " loads)");
        for (int at = 21; at <= 60; at += 3) pot(0, at);
        calm();
        check(deep() && loads() == before, "the pot moving on: the list stays, nothing loaded (" + std::to_string(loads() - before) + " loads)");
        touch_ms += 1100; // the second after it rests
        check(until([&] { return !deep(); }), "the pot at rest: the list closed");
        check(until([&] { return loads() == before + 1; }) && page() == top && set() == 1,
              "the file loaded once, a second after the pot rested, set 2 still in hand (" + std::to_string(loads() - before) + " loads, set " +
              std::to_string(set() + 1) + ")");
        // Again, and B1 there: the list cancelled, nothing loaded, nor a second later when the touch ends.
        for (int at = 63; at <= 90; at += 3) pot(0, at);
        calm();
        check(until([&] { return deep(); }), "a pot on the file cell again: its list");
        press(B::TopLeft);
        check_found(until([&] { return !deep(); }) && loads() == before + 1, "B1 in the list: cancelled, nothing loaded",
                    [&] { return std::to_string(loads() - before) + " loads, " + (deep() ? "below its top" : "at its top"); });
        const uint64_t frames = rack->screen_frames();
        touch_ms += 1100;
        check(until([&] { return rack->screen_frames() >= frames + 3; }), "frames drawn a second on");
        calm();
        check_found(loads() == before + 1 && !deep() && page() == top, "and a second later: nothing loaded",
                    [&] { return std::to_string(loads() - before) + " loads, page " + page(); });
        // A drawn page of four knobs, entered: Plus and Minus step its sets, not its jog.
        check(to("Draw"), "its drawn page");
        press(B::WheelPush);
        said("Draw entered");
        check(until([&] { return deep() && sets() == 2 && set() == 0; }), "Draw entered: its four knobs, set 1 of " + std::to_string(sets()));
        press(B::Plus);
        check(until([&] { return deep() && set() == 1 && cell(0) == "Sample"; }), "Plus on the entered page: its set 2, not its jog");
        press(B::Minus);
        check(until([&] { return deep() && set() == 0 && cell(0) == "Level"; }), "Minus: its set 1 again");
        for (int n = 0; n < 4 && deep(); ++n) press(B::TopLeft);
        check(until([&] { return !deep(); }), "B1 out of it");
    }

    // Extra round, a save while a synth is held (tests/schwung/fake_module/dsp.c: a page that waits on the network,
    // a second and a half): SAVE writes the project with that synth's values as they are now, a value turned on its
    // card included, says a plug-in was busy and leaves the project changed (leaving it asks); once it is let go, SAVE
    // writes it whole and the project is saved.
    const std::string slow_at = modules_at + "/sound_generators/fake-slow";
    if (std::filesystem::is_directory(slow_at)) {
        namespace fs = std::filesystem;
        const fs::path top = fs::path(data_at) / "saves";
        fs::create_directories(top / "Projects");
        ::setenv("MELODEE_PROJECTS", (top / "Projects").c_str(), 1);
        const Platform platform(top / "sys", top / "proc");
        auto store = std::make_unique<ProjectStore>();
        shell.set_store(store.get());
        auto card = [&] { for (int n = 0; n < 8; ++n) store->service(platform); tick(); };
        // Blocks play only as the check ticks: none for a while, a module answers its state itself, not in a block.
        auto quiet = [] { std::this_thread::sleep_for(std::chrono::milliseconds(60)); };
        const std::string path = (top / "Projects" / "Held.mldp").string();
        unsigned slow = 0;
        with([&](Context& c) {
            c.ui.settings.autosave = false;
            slow = entry_for(c.project, slow_at, "Fake Slow");
            c.select_track(2);
            auto& t = c.track();
            t.plugin = uint8_t(slow);
            c.send({Command::Type::TrackPlugin, 2, 0, 0, int16_t(slow)});
            c.load_sound(2, EngineKind::Plugin, 0);
            c.sync_plugins();
            c.open(PageId::Stage);
            stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen);
            return 0;
        });
        check(wait([&](Context& c) { const auto& p = c.ui.plugin_panel; return p.entry == slow && p.status == PluginStatus::Ready && p.screen; }),
              "a slow synth opens on PANEL");
        card();
        quiet();
        with([&](Context& c) { c.save_project_to(path); return 0; });
        card();
        check(!with([](Context& c) { return c.dirty; }), "saved at first: nothing changed");
        // What the file keeps of the slow synth: its values' level, as a number.
        auto saved_level = [&](std::string& own) {
            std::ifstream in(path, std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            auto project = std::make_unique<Project>();
            auto patterns = std::make_unique<PatternBank>();
            auto states = std::make_unique<std::array<std::vector<uint8_t>, max_plugins>>();
            if (bytes.empty() || !load_project(bytes, *project, *patterns, nullptr, states.get()).empty()) return -1.0;
            const auto& state = (*states)[slow];
            const auto kept = juce::JSON::parse(juce::String::fromUTF8(reinterpret_cast<const char*>(state.data()), int(state.size())));
            own = kept["state"].toString().toStdString();
            return kept["values"]["level"].toString().getDoubleValue();
        };
        // Its page held: no block for a while, so the page's next read goes to the module itself, which waits.
        const std::string flag = (top / "page-stall").string();
        ::setenv("FAKE_PAGE_STALL", flag.c_str(), 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        std::ofstream(flag).put('\n');
        for (int n = 0; n < 300 && fs::exists(flag); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(!fs::exists(flag), "the slow synth's page waits on it");
        with([&](Context& c) { c.set_plugin_param(plugin_binding(slow, 0), 900); return 0; }); // its Level card turned
        const auto from = std::chrono::steady_clock::now();
        with([](Context& c) { c.save_and_say(); return 0; });
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
        for (int n = 0; n < 8; ++n) store->service(platform);
        std::string own;
        const double held_level = saved_level(own);
        const bool still = with([](Context& c) { return c.dirty && leaving_loses_changes(c.ui.settings.autosave, c.dirty, c.project_path); });
        const std::string said = with([](Context& c) { return std::string(c.ui.notice); });
        check_found(held_level > 0.85 && held_level < 0.95, "saved while held: the value turned in the file",
                    [&] { return "level " + std::to_string(held_level) + ", " + std::to_string(took) + " s"; });
        check(still, "saved while held: the project still changed, leaving it asks");
        check_found(said == "Plug-in was busy", "saved while held: SAVE says a plug-in was busy", [&] { return said; });
        check(took < 0.5, "saved while held: 200 ms or so, not the page's wait");
        std::this_thread::sleep_for(std::chrono::milliseconds(1600)); // the page done waiting
        ::unsetenv("FAKE_PAGE_STALL");
        for (int n = 0; n < 10; ++n) tick();
        quiet();
        with([](Context& c) { c.save_and_say(); return 0; });
        for (int n = 0; n < 8; ++n) store->service(platform);
        const double free_level = saved_level(own);
        const bool clean = !with([](Context& c) { return c.dirty; });
        const std::string said_free = with([](Context& c) { return std::string(c.ui.notice); });
        check_found(free_level > 0.85 && free_level < 0.95 && own.find("\"level\":0.9") != std::string::npos,
                    "saved once let go: the value and its own state as it is now", [&] { return std::to_string(free_level) + ", " + own; });
        check(clean, "saved once let go: the project saved");
        check_found(said_free == "Held", "saved once let go: SAVE names the project", [&] { return said_free; });

        // Last round, LOAD of another project while the synth is held, Autosave on: saved first, late, so asked as with
        // Autosave Off once that save has ended (task 8F), the project still open; leaving anyway opens the other.
        const std::string other = (top / "Projects" / "Other.mldp").string();
        fs::copy_file(path, other, fs::copy_options::overwrite_existing);
        ::setenv("FAKE_PAGE_STALL", flag.c_str(), 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        std::ofstream(flag).put('\n');
        for (int n = 0; n < 300 && fs::exists(flag); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(!fs::exists(flag), "the slow synth's page waits on it again");
        with([&](Context& c) {
            c.set_plugin_param(plugin_binding(slow, 0), 800);
            c.ui.settings.autosave = true;
            c.open(PageId::Project);
            c.ui.project_list = true;
            c.project_folder.clear();
            c.store->list("");
            return 0;
        });
        for (int n = 0; n < 8; ++n) store->service(platform);
        const int row = with([&](Context& c) {
            ProjectStore::View v;
            c.store->view(v);
            sort_projects(v, c.ui.settings.project_sort);
            for (size_t n = 0; n < v.entries.size(); ++n)
                if (v.entries[n].path == other) return int(n) + 1; // under SD card access
            return -1;
        });
        check(row > 0, "the other project listed");
        with([&](Context& c) { c.ui.project_cursor = uint16_t(std::max(row, 0)); c.ui.sheet_open = true; c.ui.sheet_row = 0; return 0; });
        key(B::WheelPush, true); // its LOAD
        key(B::WheelPush, false);
        bool asked = false;
        for (int n = 0; n < 400 && !asked; ++n) { // its save written, as the shell hears of it
            store->service(platform);
            shell.lights(lights, now += 20);
            asked = with([&](Context& c) { return c.ui.ask == UiState::Ask::LoadLoses && c.project_path == path && c.dirty; });
        }
        check(asked, "LOAD while held, Autosave on: saved late, asked as with Autosave Off, the project still open");
        key(B::TopRight, true); // leave anyway
        key(B::TopRight, false);
        bool opened = false;
        for (int n = 0; n < 400 && !opened; ++n) {
            store->service(platform);
            shell.lights(lights, now += 20);
            opened = with([&](Context& c) { return c.project_path == other; });
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(opened, "leaving anyway: the other project opens");
        std::this_thread::sleep_for(std::chrono::milliseconds(1600)); // the page done waiting
        ::unsetenv("FAKE_PAGE_STALL");
        shell.set_store(nullptr);
        ::unsetenv("MELODEE_PROJECTS");
    }

    std::printf("SCHWUNG_NAV %u of %u checks passed\n", passed, passed + failed);
    rack.reset();
    return failed ? 1 : 0;
}

} // namespace melodee
