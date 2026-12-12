// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/console/console.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/menu.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/features.h"
#include "melodee/shell/stage_map.h"
#include "surface/controls.h"
#include "surface/pads.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace melodee::console {
namespace {

using B = SurfaceButton;
using K = GamepadKey;
// A held key's repeat, slow, normal and fast (Settings' Key repeat): the wait, the pace, the pace after fast_after_ms.
constexpr uint32_t repeat_delay[] {520, 380, 260}, repeat_every[] {110, 70, 45}, repeat_fast[] {60, 35, 22};
constexpr uint32_t fast_after_ms = 1200;
constexpr float dial_engage = 0.5f, dial_release = 0.35f; // the right stick turns its card out past the one, stops under the other
constexpr float stick_dead = 0.3f;                 // the left stick scrolls past it; the hold gesture turns past it
constexpr uint8_t live_velocity = 100;             // LIVE's pads play at one velocity (no pressure on the keys)
constexpr double pi = 3.14159265358979323846;

// The page state the console decides by, read under the shell's lock.
struct Facts {
    PageId page = PageId::Stage;
    uint8_t menu = 0;
    bool sheet = false;  // a sheet whose B1 is back or cancel: a question, the MENU, Name, Exit, the undo list, a colour or 16 Levels' sheet
    bool ask = false, name = false, exit = false;
    bool lesson = false, playing = false;
    bool back_by_page = false; // Shift + Push is not Back here (Song's marker, the mixer's Name sheet)
};

Facts facts_of(Shell& shell, uint32_t now) {
    return shell.console(now, [](Context& c) {
        const auto& ui = c.ui;
        Facts f;
        f.page = ui.page;
        f.menu = ui.menu;
        f.ask = ui.ask != UiState::Ask::None;
        f.name = ui.name.open();
        f.exit = ui.exit_open;
        f.sheet = f.ask || ui.menu || f.name || f.exit || ui.history || ui.colour_sheet || ui.levels_sheet;
        f.lesson = ui.lesson;
        f.playing = c.host.playing();
        f.back_by_page = ui.page == PageId::Song || (ui.page == PageId::Mixer && ui.mixer_bank == 0 && c.track().used());
        return f;
    });
}

bool dpad(K k) { return k == K::Up || k == K::Down || k == K::Left || k == K::Right; }
// A hub: its soft keys each open one of its pages, so L1 / R1 go from key to key.
bool hub(PageId page) {
    return page == PageId::Stage || page == PageId::Scenes || page == PageId::Patterns || page == PageId::Mixer;
}
int soft_button(unsigned key) { return int(key == 0 ? B::TopLeft : key == 1 ? B::TopMiddle : B::TopRight); }

} // namespace

int live_pad_of(GamepadKey key, unsigned half) {
    int pad = -1;
    switch (key) {
    case K::Left: pad = 0; break;
    case K::Down: pad = 1; break;
    case K::Up: pad = 2; break;
    case K::Right: pad = 3; break;
    case K::Y: pad = 4; break;
    case K::B: pad = 5; break;
    case K::X: pad = 6; break;
    case K::A: pad = 7; break;
    default: return -1;
    }
    return pad + (half ? 8 : 0);
}

bool Console::home(uint32_t now) {
    if (state.used) return true; // the hand has taken over
    if (!home_started) { home_started = true; home_since = now; }
    const bool loading = shell.console(now, [](Context& c) {
        if (!c.ui.loading && !c.ui.menu && c.ui.ask == UiState::Ask::None && c.ui.page != PageId::StepEdit) {
            c.open(PageId::StepEdit);
            c.ui.set_step_pads(true); // STEPS: the pads (A on the caret) are the bar's steps
        }
        return c.ui.loading;
    });
    if (loading) home_since = now; // the card's project loads over it: kept until it has been in a while
    return int32_t(now - home_since) >= 15000;
}

void Console::set_gesture(Gesture g) { gesture_asked.store(uint8_t(g), std::memory_order_relaxed); }

void Console::prefs(uint32_t now) {
    const uint8_t asked = gesture_asked.exchange(255, std::memory_order_relaxed);
    const auto got = shell.console(now, [&](Context& c) {
        c.ui.console = true; // Settings shows CONTROLLER in MIDI's door
        auto& set = c.ui.settings;
        if (asked != 255 && set.stick_gesture != asked) {
            set.stick_gesture = asked;
            if (c.store) c.store->save_settings(set.text());
        }
        return std::pair<uint8_t, uint8_t> {set.stick_gesture, set.key_repeat};
    });
    state.gesture = got.first ? Gesture::Hold : Gesture::Circle;
    repeat_speed = uint8_t(got.second % 3);
}

View Console::view() const {
    std::lock_guard<std::mutex> guard(lock);
    return shown;
}

void Console::soft_row(const SoftRow& row) {
    std::lock_guard<std::mutex> guard(lock);
    seen = row;
}

void Console::publish() {
    std::lock_guard<std::mutex> guard(lock);
    shown = state;
}

void Console::gamepad(const GamepadEvent& event, uint32_t now) {
    state.used = true;
    prefs(now);
    if (event.kind == GamepadEvent::Kind::Key) key(event.key, event.down, now);
    else stick(event.stick, event.x, event.y, now);
    publish();
}

void Console::send(const SurfaceEvent& event, uint32_t now) {
    if (record) record(event);
    if (deliver) shell.surface(event, now);
}

void Console::button(int b, bool down, uint32_t now) {
    SurfaceEvent event;
    event.input.kind = SurfaceInput::Kind::Button;
    event.input.index = uint8_t(b);
    event.input.pressed = down;
    send(event, now);
}

void Console::tap(int b, uint32_t now) {
    button(b, true, now);
    button(b, false, now);
}

void Console::tap_unshifted(int b, uint32_t now) {
    if (state.select) button(int(B::Shift), false, now);
    tap(b, now);
    if (state.select) button(int(B::Shift), true, now);
}

void Console::wheel(int delta, uint32_t now) {
    SurfaceEvent event;
    event.input.kind = SurfaceInput::Kind::Control;
    event.input.index = uint8_t(SurfaceControl::Wheel);
    event.input.delta = delta;
    send(event, now);
}

void Console::pad(unsigned index, bool down, uint32_t now) {
    SurfaceEvent event;
    event.pad = int(index % 16);
    event.midi = {uint8_t(down ? 0x99 : 0x89), surface_pad_notes[index % 16], uint8_t(down ? live_velocity : 0)};
    send(event, now);
    if (down) state.live_down |= uint16_t(1u << (index % 16));
    else state.live_down &= uint16_t(~(1u << (index % 16)));
}

void Console::key(GamepadKey k, bool down, uint32_t now) {
    if (k >= K::Count) return;
    auto& h = held[size_t(k)];
    if (down == h.down) return; // a repeat the driver sent, or a release of a key never seen down
    h.down = down;
    h.since = now;
    h.next = now + repeat_delay[repeat_speed % 3];
    if (down && k != K::Select) select_alone = false;
    // Both layers: Select is Shift, F1 / F2 the transport, Start the layer, Menu the places.
    switch (k) {
    case K::Select:
        state.select = down;
        button(int(B::Shift), down, now);
        if (down) select_alone = true;
        else if (select_alone && state.layer == Layer::Nav && shell.console(now, [](Context& c) { return c.ui.name.open() && c.ui.ask == UiState::Ask::None; }))
            tap(int(B::TopMiddle), now); // a tap on the Name sheet: B2, Aa
        return;
    case K::Start:
        if (down && state.grid) grid_end(now);
        if (down) {
            if (state.layer == Layer::Live) leave_live(now);
            else { state.layer = Layer::Live; state.actions = false; state.help = false; }
        }
        return;
    case K::F1:
        if (!down) return;
        if (state.select) tap(int(B::Play), now); // Shift + Play: continue
        else tap(int(facts_of(shell, now).playing ? B::Stop : B::Play), now);
        return;
    case K::F2:
        if (!down) return;
        if (state.select) tap_unshifted(int(B::SampleRecord), now);
        else tap(int(B::SeqRecord), now);
        return;
    case K::Menu:
        if (!down) return;
        state.actions = false;
        if (state.select) { // Tempo
            shell.console(now, [](Context& c) { if (c.ui.menu) c.ui.menu = menu_closed; if (c.ui.page == PageId::Tempo) c.back(); else c.open(PageId::Tempo); });
            return;
        }
        places(now);
        return;
    default: break;
    }
    if (state.layer == Layer::Live) { live_key(k, down, now); return; }
    if (state.help && down) { // the map: L3 or B closes it, any other key closes it and does its job
        state.help = false;
        if (k == K::L3 || k == K::B) return;
    } else if (k == K::L3 && down && !state.actions) {
        state.help = true;
        return;
    }
    if ((k == K::L1 || k == K::R1) && !down && k == tab_key) { // Stage's list: let go, the page in focus opens
        tab_key = K::Count;
        if (state.tabs) {
            state.tabs = false;
            const uint8_t g = state.tab_group[state.tab_at % 16], sub = state.tab_sub[state.tab_at % 16];
            shell.console(now, [&](Context& c) { if (c.ui.page == PageId::Stage) stage_go(c.ui, g, sub); });
        }
        return;
    }
    if (state.tabs) { // the list: up and down
        if (down && (k == K::Up || k == K::Down))
            state.tab_at = uint8_t(std::clamp(int(state.tab_at) + (k == K::Up ? -1 : 1), 0, std::max(0, int(state.tab_count) - 1)));
        return;
    }
    if (k == K::A) state.a_held = down;
    if (profile_key(k, down, now)) return; // the page's own (console/profiles.cpp)
    if (down) nav_key(k, now);
}

void Console::leave_live(uint32_t now) {
    for (size_t k = 0; k < live_pad.size(); ++k)
        if (live_pad[k]) { pad(unsigned(live_pad[k] - 1), false, now); live_pad[k] = 0; }
    if (state.repeat) { button(int(B::NoteRepeat), false, now); state.repeat = false; }
    if (state.mute) { button(int(B::Mute), false, now); state.mute = false; }
    if (l2_erasing) button(int(B::Erase), false, now);
    l2_held = l2_erasing = false;
    if (punch_held >= 0 || bend_sent) { // the sticks let go with the layer
        shell.console(now, [&](Context& c) {
            if (punch_held >= 0) c.punch_pad(unsigned(punch_held), false);
            const auto& t = c.track();
            if (bend_sent && (t.engine == EngineKind::Plugin || t.engine == EngineKind::Keygroup || t.sampled()))
                c.apply(Binding {Binding::Kind::PitchBend, 0, -64, 63, t.bend}, 0);
        });
        punch_held = -1; bend_sent = 0; state.punch = -1;
    }
    state.layer = Layer::Nav;
}

void Console::live_key(GamepadKey k, bool down, uint32_t now) {
    const int index = live_pad_of(k, state.half);
    if (index >= 0 || live_pad[size_t(k)]) {
        if (down && l2_held && !l2_erasing) { // L2 held: Erase + the pads
            if (state.select) button(int(B::Shift), false, now);
            button(int(B::Erase), true, now);
            l2_erasing = true;
        }
        if (down) { live_pad[size_t(k)] = int8_t(index + 1); pad(unsigned(index), true, now); }
        else if (live_pad[size_t(k)]) { pad(unsigned(live_pad[size_t(k)] - 1), false, now); live_pad[size_t(k)] = 0; }
        return;
    }
    switch (k) {
    case K::L1: if (down) state.half ^= 1u; return;  // pads 1-8 or 9-16; a pad held keeps its own until let go
    case K::L2: // a tap: the next bank (Select: Shift + Pad Bank); held, the pads played erase (Erase + pad)
        if (down) { l2_held = true; l2_erasing = false; return; }
        if (!l2_held) return;
        l2_held = false;
        if (l2_erasing) {
            button(int(B::Erase), false, now);
            if (state.select) button(int(B::Shift), true, now);
            l2_erasing = false;
        } else {
            tap(int(B::PadBank), now);
        }
        return;
    case K::R1: button(int(B::NoteRepeat), down, now); state.repeat = down; return; // held, or a tap that latches
    case K::R2: button(int(B::Mute), down, now); state.mute = down; return;         // held: the pads mute
    default: return;
    }
}

void Console::nav_key(GamepadKey k, uint32_t now) {
    if (dpad(k)) { move(k, now); return; }
    switch (k) {
    case K::A: {
        if (state.actions) { run_action(now); return; }
        if (state.select && state.zone == Zone::Soft && !facts_of(shell, now).sheet) { tap(soft_button(state.soft), now); return; } // Shift + B: the row's Shift layer, as drawn
        if (state.select) { tap(int(B::Erase), now); return; } // Shift + Erase: copy what has focus
        const Facts f = facts_of(shell, now);
        if (f.sheet) { tap(int(B::WheelPush), now); return; } // the sheet's lit choice
        if (state.zone == Zone::Soft) { tap(soft_button(state.soft), now); return; }
        if (state.zone == Zone::Cards) return; // A held + up or down steps the card
        tap(int(B::WheelPush), now);
        return;
    }
    case K::B:
        if (state.select && state.zone == Zone::Cards && erase_card(now)) return;
        if (state.select) { tap_unshifted(int(B::Erase), now); return; } // Erase: what has focus goes (asked where the MPC asks)
        if (state.actions) { state.actions = false; return; }
        back(now);
        return;
    case K::X:
        if (state.select) { if (!state.actions && facts_of(shell, now).name) open_actions(now); return; } // the Name sheet's X saves
        if (state.select) return;
        if (state.actions) { state.actions = false; return; }
        open_actions(now);
        return;
    case K::L1: case K::R1:
        if (state.actions || state.select) return;
        if (facts_of(shell, now).menu) { tap(int(k == K::L1 ? B::TopMiddle : B::TopRight), now); return; } // HERE, GO
        tab(k == K::L1 ? -1 : 1, now);
        if (facts_of(shell, now).page == PageId::Stage) { tab_key = k; tab_at_ms = now; } // held: the list (tick)
        return;
    case K::L2: case K::R2:
        state.actions = false;
        track(k == K::L2 ? -1 : 1, now);
        return;
    case K::R3: next_card(state.select ? -1 : 1); return;
    default: return; // Y hears on the pages whose profile has a sound (console/profiles.cpp)
    }
}

void Console::move(GamepadKey k, uint32_t now) {
    const int way = k == K::Left || k == K::Up ? -1 : 1;
    const bool vertical = k == K::Up || k == K::Down;
    if (state.actions) {
        const int n = std::max(1, int(state.list.count));
        state.action = uint8_t(std::clamp(int(state.action) + (vertical ? way : way * 5), 0, n - 1));
        constexpr int rows = 7;
        if (state.action < state.action_top) state.action_top = state.action;
        if (state.action >= state.action_top + rows) state.action_top = uint8_t(state.action - rows + 1);
        return;
    }
    if (state.select) { // undo, redo; the MPC's Plus and Minus (octave, bank)
        if (k == K::Left) tap(int(B::Minus), now);
        else if (k == K::Right) tap(int(B::Plus), now);
        else tap_unshifted(int(k == K::Up ? B::Plus : B::Minus), now);
        return;
    }
    const Facts f = facts_of(shell, now);
    if (f.menu == menu_go_view) { // GO's tiles as drawn, pads 13-16 on top: a row is four
        shell.console(now, [&](Context& c) {
            auto& ui = c.ui;
            unsigned tile = vertical ? menu_tile_turn(ui.menu_tile, way * 4) : ui.menu_tile;
            if (!vertical || !menu_tile_shown(ui, tile)) tile = menu_tile_turn(ui, tile, way); // past a tile Basic leaves out
            ui.menu_tile = uint8_t(tile);
        });
        return;
    }
    if (f.sheet || f.menu) {
        if (f.name && vertical) { // Name: the character under the cursor (the MPC's Shift + wheel)
            button(int(B::Shift), true, now);
            wheel(-way, now);
            button(int(B::Shift), false, now);
            return;
        }
        wheel(way, now); // the MENU's cards, a question's choices, the Name sheet's cursor, the undo list's rows
        return;
    }
    switch (state.zone) {
    case Zone::Soft:
        if (k == K::Down) { state.zone = Zone::Picture; return; }
        if (!vertical) state.soft = uint8_t(std::clamp(int(state.soft) + way, 0, 2));
        return;
    case Zone::Cards:
        if (state.a_held && vertical) { step_card(-way, now); return; } // A held + up: one value up
        if (k == K::Up) { state.zone = Zone::Picture; return; }
        if (!vertical) {
            const int was = state.card;
            state.card = uint8_t(std::clamp(int(std::min<uint8_t>(state.card, 2)) + way, 0, 2));
            if (state.card != was) carry = 0;
        }
        return;
    case Zone::Picture:
        if (!vertical) { wheel(way, now); return; }
        if (!shell.console_wheel(way, now)) state.zone = way < 0 ? Zone::Soft : Zone::Cards; // the cursor at its end: out
        return;
    }
}

void Console::back(uint32_t now) {
    const Facts f = facts_of(shell, now);
    if (f.sheet) { tap(int(B::TopLeft), now); return; } // B1: back, cancel, stay
    if (state.zone != Zone::Picture) { state.zone = Zone::Picture; return; }
    const bool moved = shell.console_changes([&] {
        if (f.back_by_page) { shell.console(now, [](Context& c) { c.back(); }); return; }
        if (!state.select) button(int(B::Shift), true, now); // Shift + Push: the MPC's Back (Project: up a folder first)
        tap(int(B::WheelPush), now);
        if (!state.select) button(int(B::Shift), false, now);
    });
    // Nowhere back from here (Stage, a page opened from Places): home, Step Edit (D7).
    if (!moved && f.page != PageId::StepEdit) shell.console(now, [](Context& c) { c.open(PageId::StepEdit); });
}

void Console::tab(int way, uint32_t now) {
    SoftRow row;
    {
        std::lock_guard<std::mutex> guard(lock);
        row = seen;
    }
    if (!row.drawn) return;
    const int cycle_key = row.cycle_key();
    const bool cycle = cycle_key >= 0;
    const int k = cycle ? cycle_key : row.active;
    if (cycle) {
        const int n = row.dots[size_t(k)], at = row.page_of(k);
        if (way > 0 && at < n - 1) { tap(soft_button(unsigned(k)), now); return; }
        if (way < 0 && at > 0) { for (int i = 0; i < n - 1; ++i) tap(soft_button(unsigned(k)), now); return; }
    }
    if (!hub(facts_of(shell, now).page) || k < 0) { // its own cycle, round again
        if (cycle && way > 0) tap(soft_button(unsigned(k)), now);
        else if (cycle) for (int i = 0; i < row.dots[size_t(k)] - 1; ++i) tap(soft_button(unsigned(k)), now);
        return;
    }
    for (int j = k + way; j >= 0 && j < 3; j += way)
        if (row.labelled[size_t(j)] && !((row.toggles >> j) & 1)) { tap(soft_button(unsigned(j)), now); return; }
}

void Console::track(int way, uint32_t now) {
    if (state.select) { // the track's pattern before or after: the MPC's Seq + Minus / Plus
        button(int(B::Shift), false, now);
        button(int(B::Seq), true, now);
        tap(int(way < 0 ? B::Minus : B::Plus), now);
        button(int(B::Seq), false, now);
        button(int(B::Shift), true, now);
        return;
    }
    shell.console(now, [&](Context& c) { c.select_track(unsigned(int(c.ui.track) + int(track_count) + way) % track_count); });
}

void Console::places(uint32_t now) {
    shell.console(now, [](Context& c) {
        auto& ui = c.ui;
        if (ui.menu) { ui.menu = menu_closed; return; }
        menu_open(c);
        if (ui.menu && !ui.lesson) ui.menu = menu_go_view; // Places: GO, whatever the page lists
    });
}

void Console::open_actions(uint32_t now) {
    const auto labels = row_seen().labels;
    state.list = shell.console(now, [&](Context& c) {
        if (c.ui.menu) c.ui.menu = menu_closed;
        return actions_for(c.project, c.ui, labels);
    });
    state.actions = state.list.count > 0;
    state.action = state.action_top = 0;
}

void Console::run_action(uint32_t now) {
    state.actions = false;
    if (state.action >= state.list.count) return;
    const auto item = state.list.items[state.action];
    if (item.kind == ActionItem::Kind::Button) { // as the row says; a plain row with Select held: its Shift job
        if (item.shift && !state.select) { button(int(B::Shift), true, now); tap(item.index, now); button(int(B::Shift), false, now); }
        else tap(item.index, now);
        return;
    }
    if (item.kind == ActionItem::Kind::Chord) { // the one button held round the other, Shift up
        if (state.select) button(int(B::Shift), false, now);
        button(item.with, true, now);
        tap(item.index, now);
        button(item.with, false, now);
        if (state.select) button(int(B::Shift), true, now);
        return;
    }
    if (item.kind == ActionItem::Kind::ShiftPad) {
        if (!state.select) button(int(B::Shift), true, now);
        pad(item.index, true, now);
        pad(item.index, false, now);
        if (!state.select) button(int(B::Shift), false, now);
        return;
    }
    if (item.kind == ActionItem::Kind::Soft) { // B1-B3, Shift as the row says
        const int b = soft_button(item.index);
        if (item.shift && !state.select) { button(int(B::Shift), true, now); tap(b, now); button(int(B::Shift), false, now); }
        else if (!item.shift && state.select) tap_unshifted(b, now);
        else tap(b, now);
        return;
    }
    shell.console(now, [&](Context& c) { // HERE's job, as the MENU runs it
        menu_open(c);
        if (!c.ui.menu) return;
        c.ui.menu = menu_here_view;
        c.ui.menu_row = item.index;
        menu_button(c, B::WheelPush);
    });
}

void Console::next_card(int way) { // K1, K2, K3, then the fader where the page gives it a job
    for (int i = 1; i <= 4; ++i) {
        const int n = (int(state.card) + way * i + 16) % 4;
        if (shell.console_card(unsigned(n), state.select).bound()) {
            state.card = uint8_t(n);
            carry = 0;
            return;
        }
    }
}

void Console::turn_card(double turns, uint32_t now) {
    const Binding b = shell.console_card(state.card, state.select);
    if (!b.bound()) return;
    const double range = std::max(8, b.max - b.min); // a whole turn: the card's range (a choice of few: eighths)
    const double exact = turns * range + carry;
    const int steps = int(exact); // toward zero
    carry = exact - steps;
    state.turning = true;
    state.turned_ms = now;
    if (steps) shell.console_turn(state.card, state.select, steps, false, now);
}

void Console::tabs_open(uint32_t now) {
    shell.console(now, [&](Context& c) {
        state.tab_count = 0;
        if (c.ui.page != PageId::Stage) return;
        const auto& t = c.track();
        const auto skip = stage_skip(c.project, c.ui, t);
        const auto& groups = stage_groups(t.engine);
        const StageAt at = stage_at(c.ui, t, skip);
        for (unsigned g = 0; g < 3; ++g)
            for (unsigned sub = 0; sub < groups.groups[g].count && state.tab_count < 16; ++sub) {
                if (stage_skips(groups, g, sub, skip)) continue;
                const unsigned i = state.tab_count++;
                std::snprintf(state.tab_names[i].data(), state.tab_names[i].size(), "%s", stage_page_at(t, g, sub).key);
                state.tab_group[i] = uint8_t(g);
                state.tab_sub[i] = uint8_t(sub);
                if (g == at.group && sub == at.sub) state.tab_at = uint8_t(i);
            }
    });
    state.tabs = state.tab_count > 1;
}

void Console::set_focus(Zone zone, uint8_t index) {
    state.used = true;
    state.zone = zone;
    if (zone == Zone::Soft) state.soft = uint8_t(index % 3);
    if (zone == Zone::Cards) state.card = uint8_t(index % 3);
}

void Console::set_cell(int8_t cell, uint32_t now) {
    cell_page = uint8_t(shell.console(now, [](Context& c) { return c.ui.page; }));
    state.cell = cell;
}

bool Console::erase_card(uint32_t now) {
    if (state.card > 2) return false; // the fader: Erase + fader clears its lane, through Motion
    const unsigned n = state.card;
    const int position = shell.console(now, [&](Context& c) {
        const Binding b = page_bindings(c.project, c.ui, c.pattern(), false)[n];
        using Kind = Binding::Kind;
        const bool resets = b.bound() && (erase_resets(b) || c.ui.page == PageId::Motion || b.kind == Kind::StepSound || b.kind == Kind::StepSlice
                                          || b.kind == Kind::StepPlay || b.kind == Kind::BrowseStart || b.kind == Kind::BrowseEnd);
        if (!resets) return -1;
        return c.ui.pots[n].position >= 0 ? int(c.ui.pots[n].position) : 64;
    });
    if (position < 0) return false;
    // The shell's own Erase + pot (Shell::pot): every card it resets returns before the pot's value is used.
    button(int(B::Shift), false, now);
    button(int(B::Erase), true, now);
    SurfaceEvent event;
    event.input.kind = SurfaceInput::Kind::Control;
    event.input.index = uint8_t(int(SurfaceControl::K1) + int(n));
    event.input.value = uint8_t(position);
    send(event, now);
    button(int(B::Erase), false, now);
    button(int(B::Shift), true, now);
    return true;
}

void Console::step_card(int way, uint32_t now) {
    shell.console_turn(state.card, state.select, way, true, now);
    state.turned_ms = now;
}

void Console::stick(GamepadStick s, float x, float y, uint32_t now) {
    if (s == GamepadStick::Left) { lx = x; ly = y; return; } // scrolls in tick()
    if (state.layer == Layer::Live) { live_stick(s, x, y, now); return; }
    rx = x; ry = y;
    if (state.gesture != Gesture::Circle) return;
    const float m = std::hypot(x, y);
    const float angle = std::atan2(y, x);
    if (!dial_on) {
        if (m > dial_engage) { dial_on = true; dial_angle = angle; carry = 0; }
        return;
    }
    if (m < dial_release) { dial_on = false; state.turning = false; return; }
    double d = double(angle) - double(dial_angle);
    while (d > pi) d -= 2 * pi;
    while (d < -pi) d += 2 * pi;
    dial_angle = angle;
    turn_card(-d / (2 * pi), now); // clockwise: up
}

// LIVE's sticks: the left one up and down bends the track (a kit's, a keygroup's, a plug-in's: the fader's Pitch
// Bend, its lane too), back to the middle as it is let go; the right one pushed past halfway holds the punch of
// Pad FX it points at (up first, clockwise; 9-16 with L1's pads), deeper the further it leans.
void Console::live_stick(GamepadStick s, float x, float y, uint32_t now) {
    if (s == GamepadStick::Left) {
        const int bend = std::fabs(y) < 0.15f ? 0 : std::clamp(int(std::lround(y * 63.0f)), -64, 63); // up: up
        if (bend == bend_sent) return;
        bend_sent = bend;
        shell.console(now, [&](Context& c) {
            const auto& t = c.track();
            if (!(t.engine == EngineKind::Plugin || t.engine == EngineKind::Keygroup || t.sampled())) return;
            c.apply(Binding {Binding::Kind::PitchBend, 0, -64, 63, t.bend}, bend);
        });
        return;
    }
    const float m = std::hypot(x, y);
    int want = -1;
    if (m > 0.6f || (punch_held >= 0 && m > 0.4f)) {
        const double from_up = pi / 2 - double(std::atan2(y, x)); // clockwise from up
        const int sector = int(std::lround(from_up / (pi / 4))) & 7;
        want = sector + (state.half ? 8 : 0);
    }
    shell.console(now, [&](Context& c) {
        if (want != punch_held) {
            if (punch_held >= 0) c.punch_pad(unsigned(punch_held), false);
            if (want >= 0) c.punch_pad(unsigned(want), true);
            punch_held = want;
        }
        if (punch_held >= 0) c.punch_pressure(unsigned(punch_held), uint8_t(std::clamp(int(m * 127.0f), 0, 127)));
    });
    state.punch = int8_t(punch_held);
}

void Console::tick(uint32_t now) {
    if (!state.used) return;
    bool changed = false;
    if (gesture_asked.load(std::memory_order_relaxed) != 255) { prefs(now); changed = true; }
    if (state.layer == Layer::Nav && held[size_t(K::B)].down && !b_long && now - held[size_t(K::B)].since >= 600) {
        b_long = shell.console(now, [](Context& c) { return c.ui.name.open() && c.ui.ask == UiState::Ask::None; });
        if (b_long) { tap(int(B::TopLeft), now); changed = true; } // B held on the Name sheet: B1, CANCEL
    }
    if (state.layer == Layer::Nav)
        for (K k : {K::Up, K::Down, K::Left, K::Right}) {
            auto& h = held[size_t(k)];
            if (!h.down || int32_t(now - h.next) < 0) continue;
            if (!profile_key(k, true, now)) move(k, now);
            h.next = now + (now - h.since > fast_after_ms ? repeat_fast[repeat_speed % 3] : repeat_every[repeat_speed % 3]);
            changed = true;
        }
    if (state.layer == Layer::Nav) { const bool was = state.grid; grid_tick(now); changed |= was != state.grid; }
    if (state.layer == Layer::Nav && tab_key != K::Count && !state.tabs && held[size_t(tab_key)].down && now - tab_at_ms >= 450) {
        tabs_open(now);
        changed = true;
    }
    // The left stick scrolls: the wheel, faster the further it leans (up and left: back).
    const float lean = std::max(std::fabs(lx), std::fabs(ly));
    if (state.layer == Layer::Nav && lean > stick_dead && int32_t(now - scroll_next) >= 0) {
        const int way = std::fabs(ly) >= std::fabs(lx) ? (ly > 0 ? -1 : 1) : (lx > 0 ? 1 : -1);
        if (state.actions) move(way < 0 ? K::Up : K::Down, now);
        else wheel(way, now);
        const float t = std::min(1.0f, (lean - stick_dead) / (1 - stick_dead));
        scroll_next = now + uint32_t(140 - 115 * t);
        changed = true;
    }
    // D4's other gesture: the right stick pushed and held turns its card, faster the further it leans.
    if (state.layer == Layer::Nav && state.gesture == Gesture::Hold) {
        const float r = std::max(std::fabs(rx), std::fabs(ry));
        if (r > stick_dead && int32_t(now - hold_next) >= 0) {
            const float t = (r - stick_dead) / (1 - stick_dead);
            const float sign = std::fabs(ry) >= std::fabs(rx) ? (ry > 0 ? 1.0f : -1.0f) : (rx > 0 ? 1.0f : -1.0f);
            turn_card(double(sign * t * t) * 0.02, now); // up to a whole turn a second at 20 ms a pass
            hold_next = now + 20;
            changed = true;
        } else if (r <= stick_dead) {
            state.turning = false;
        }
    }
    if (changed) publish();
}

} // namespace melodee::console
