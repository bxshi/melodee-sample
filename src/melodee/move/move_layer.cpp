// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/move/move_layer.h"
#include "melodee/move/move_lights.h"
#include "melodee/shell/context.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/engine/command.h"
#include "runtime/app.h"
#include "surface/pads.h"
#include <algorithm>

namespace melodee::move {

using namespace bindings;
using B = SurfaceButton;

namespace {
// The layer's clock for Gestures: milliseconds as the MIDI thread counts them.
Gestures::Clock::time_point at(uint32_t now) { return Gestures::Clock::time_point(std::chrono::milliseconds(now)); }
} // namespace

// ---------------------------------------------------------------- MPC surface events

void MoveLayer::send(const SurfaceEvent& event, uint32_t now) {
    if (record) record(event);
    if (deliver) shell.surface(event, now);
}

void MoveLayer::button(int b, bool down, uint32_t now) {
    SurfaceEvent event;
    event.input.kind = SurfaceInput::Kind::Button;
    event.input.index = uint8_t(b);
    event.input.pressed = down;
    send(event, now);
}

void MoveLayer::tap(int b, uint32_t now) {
    button(b, true, now);
    button(b, false, now);
}

void MoveLayer::tap_unshifted(int b, uint32_t now) {
    if (shift_down) button(int(B::Shift), false, now);
    tap(b, now);
    if (shift_down) button(int(B::Shift), true, now);
}

void MoveLayer::wheel(int delta, uint32_t now) {
    SurfaceEvent event;
    event.input.kind = SurfaceInput::Kind::Control;
    event.input.index = uint8_t(SurfaceControl::Wheel);
    event.input.delta = delta;
    send(event, now);
}

void MoveLayer::mpc_pad(unsigned pad, bool down, uint8_t velocity, uint32_t now) {
    pad %= 16;
    SurfaceEvent event;
    event.pad = int(pad);
    event.midi = {uint8_t(down ? 0x99 : 0x89), surface_pad_notes[pad], uint8_t(down ? velocity : 0)};
    send(event, now);
}

void MoveLayer::pot(unsigned card, bool shift, int delta, bool fine, uint32_t now) {
    if (deliver) shell.console_turn(card, shift, delta, fine, now);
}

void MoveLayer::edit(uint32_t now, const std::function<void(Context&)>& job) {
    if (!deliver) return;
    shell.console(now, [&](Context& c) {
        PageEdit step(c, B::WheelPush, false);
        job(c);
        options_follow(c);
        step.finish();
    });
}

void MoveLayer::edit_steps(uint32_t now, const std::function<void(Context&)>& job) {
    if (!deliver) return;
    shell.console(now, [&](Context& c) {
        const UndoScope scope = pattern_scope(c.project, c.ui);
        if (c.held(scope) || c.take_keeps(scope)) { job(c); return; } // the held step's (or a take's) step takes it in
        c.close_gesture();
        auto step = c.scope_edit(scope, scope_name(c.project, c.ui, scope));
        const unsigned pushes = c.edits.pushes;
        job(c);
        if (step && c.edits.pushes == pushes && !c.take_keeps(scope) && c.finish_scope(*step)) { c.edits.push(std::move(*step)); c.dirty = true; }
    });
}

void MoveLayer::look(uint32_t now, const std::function<void(Context&)>& job) {
    if (deliver) shell.console(now, [&](Context& c) { job(c); options_follow(c); });
}

// ---------------------------------------------------------------- where the app is

Where MoveLayer::where(uint32_t now) {
    Where w;
    if (!deliver) return w;
    shell.console(now, [&](Context& c) { w = where_in(c); });
    return w;
}

Where MoveLayer::where_in(const Context& c) {
    Where w;
    [&] {
        const auto& ui = c.ui;
        const auto& t = c.project.tracks[ui.track % track_count];
        track_bank = ui.track_bank;
        bank_seen.store(ui.track_bank, std::memory_order_relaxed);
        w.track = t.engine == EngineKind::Sampler ? (ui.pitches ? Track::Pitches : Track::Kit)
                : t.engine == EngineKind::Audio ? Track::Audio : Track::Synth;
        if (ui.name.open()) { w.screen = Screen::Typing; return; }
        if (ui.ask != UiState::Ask::None || ui.menu || ui.history || ui.colour_sheet || ui.levels_sheet || ui.exit_open
            || ui.options != UiState::Options::None) {
            w.screen = Screen::List;
            return;
        }
        // A plug-in's own page (a Schwung module's, entered from the Device View): its jog, click and Back.
        if (const auto at = plugin_screen_place(c.project, ui); at.entry >= 0 && at.area == 0) { w.screen = Screen::Canvas; return; }
        switch (ui.page) {
        case PageId::Patterns: case PageId::Scenes: w.screen = Screen::Session; return;
        case PageId::Overview: w.screen = Screen::Overview; return;
        case PageId::Project: case PageId::Workflow: w.screen = Screen::List; return; // the project sheet, the Workflow list
        case PageId::Samples: case PageId::Sounds: case PageId::Plugins: case PageId::PluginPresets: w.screen = Screen::Browser; return;
        case PageId::Chop: w.screen = ui.sheet_open ? Screen::ToPads : Screen::Chop; return;
        case PageId::Record: w.screen = Screen::Sampling; return;
        case PageId::Mixer: case PageId::Rack: case PageId::Bus: case PageId::Master: w.screen = Screen::Mixer; return;
        case PageId::KnobFx: w.screen = Screen::KnobFx; return;
        case PageId::Punch: w.screen = Screen::PadFx; return;
        case PageId::FlexBeat: w.screen = Screen::Flex; return;
        case PageId::Looper: w.screen = Screen::Looper; return;
        case PageId::Song: w.screen = Screen::Song; return;
        case PageId::Print: w.screen = Screen::Print; return;
        case PageId::SettingsPage: case PageId::MidiConfig: case PageId::Tempo: case PageId::Keys: case PageId::System:
        case PageId::TimeCorrect: case PageId::FaderPage: case PageId::CardAccess: case PageId::AutoSample:
        case PageId::Stems: case PageId::InputConfig:
            w.screen = Screen::List;
            return;
        default: break;
        }
        w.screen = ui.tracks_shown == UiState::TracksShown::Latched ? Screen::Tracks : ui.loop_mode ? Screen::Loop : Screen::Play;
    }();
    return w;
}

// ---------------------------------------------------------------- input

void MoveLayer::input(const MoveInput& e, uint32_t now) {
    const uint32_t played = e.kind == MoveInput::Kind::Pad && e.down && e.index < handed.size() ? handed[e.index].exchange(0, std::memory_order_relaxed) : 0;
    if (page_input(e, now)) {
        end_handed(played, now);
        processed_ns.store(e.timestamp_ns, std::memory_order_release);
        return;
    }
    // Shift is the MPC's Shift as it goes down and up (the table reads it held too; its lock is Gestures').
    if (e.kind == MoveInput::Kind::Button && e.button() == move_surface::Button::Shift) {
        shift_down = e.down;
        button(int(B::Shift), e.down, now);
    }
    // The first pad held (Session's chain: a pad held + another).
    if (e.kind == MoveInput::Kind::Pad) {
        if (e.down && held_pad < 0) held_pad = e.index;
        else if (!e.down && held_pad == e.index) held_pad = -1;
    }
    // The track button held first, as it goes down and up; let go, the sixteen tracks it showed go.
    if (e.kind == MoveInput::Kind::Button) {
        const Mapped m = map(e);
        if (m.control == Control::TrackButton) {
            if (e.down && held_track < 0) held_track = m.index;
            else if (!e.down && held_track == m.index) {
                held_track = -1;
                look(now, [](Context& c) { if (c.ui.tracks_shown == UiState::TracksShown::Held) c.ui.tracks_shown = UiState::TracksShown::None; });
            }
        }
    }
    // The Volume knob let go: its meter stays a moment (move_screens/overlays.cpp).
    if (e.kind == MoveInput::Kind::Touch && e.index == move_surface::touch_volume && !e.down)
        look(now, [&](Context& c) {
            if (c.ui.volume_touched) c.ui.volume_shown_at = std::max(now, 1u);
            c.ui.volume_touched = false;
        });
    // Copy let go: no copy waits for its target any more.
    if (e.kind == MoveInput::Kind::Button && e.button() == move_surface::Button::Copy && !e.down) {
        copy_from = copy_step = copy_track_from = -1;
        look(now, [](Context& c) { c.ui.fx_copied_chain = -1; }); // the Device View's effect kept for a paste
    }
    // A pad let go ends what it started, whatever the table says now.
    if (e.kind == MoveInput::Kind::Pad && !e.down && e.index < sounding.size() && sounding[e.index]) {
        const unsigned pad = unsigned(sounding[e.index] - 1);
        sounding[e.index] = 0;
        if (pad < 16) mpc_pad(pad, false, 0, now);
        else look(now, [&](Context& c) { c.play_pad(pad, 0, false); });
    }
    // Capture let go ends Fill.
    if (filling && e.kind == MoveInput::Kind::Button && e.button() == move_surface::Button::Capture && !e.down) {
        filling = false;
        look(now, [](Context& c) { c.fill(false); });
    }
    // Note/Session let go after a peek: back to where it was.
    if (peeking && e.kind == MoveInput::Kind::Button && e.button() == move_surface::Button::Menu && !e.down) {
        peeking = false;
        look(now, [](Context& c) { c.back(); });
    }
    for (const auto& u : gestures.feed(e, at(now))) use(u, now);
    // A step let go: its hold (one undo step from its press, edits meanwhile with it) kept, if it changed anything.
    if (e.kind == MoveInput::Kind::Step && !e.down) look(now, [&](Context& c) { c.close_hold(step_hold + e.index); });
    // What the pads do now, for the audio thread's next press; and this control taken.
    if (deliver) shell.view([&](const Context& c) { publish_direct(c, where_in(c)); return 0; });
    processed_ns.store(e.timestamp_ns, std::memory_order_release);
}

// A module's own page (Canvas: a Schwung module's, entered from the Device View), as Schwung's shim hands the Move to
// its shadow UI: the knobs' touches to it (its knob overlay), the pads too, and while its keyboard has them
// (screen_key_pads) to it alone, playing nothing; their pressure then too. True: the page took it alone. A press it
// took alone has its let-go and pressure go to it alone, wherever the app is by then; a let-go whose press it did not
// take (it played the track, or came before the page opened) is never its alone, so the track's note ends.
bool MoveLayer::page_input(const MoveInput& e, uint32_t now) {
    using Kind = MoveInput::Kind;
    const bool knob_touch = e.kind == Kind::Touch && e.index < move_surface::knobs;
    if (!deliver || !(knob_touch || e.kind == Kind::Pad || e.kind == Kind::Pressure)) return false;
    const uint32_t bit = e.kind != Kind::Touch && e.index < move_surface::pads ? 1u << e.index : 0u;
    bool taken = false;
    look(now, [&](Context& c) {
        if (where_in(c).screen != Screen::Canvas) return;
        if (knob_touch) { c.plugin_screen_touch(e.index, e.down); return; }
        const bool pressure = e.kind == Kind::Pressure;
        const int value = pressure ? e.value : e.down ? std::max<int>(1, e.value) : 0;
        taken = c.plugin_screen_pad(pressure, e.index, value);
    });
    if (e.kind == Kind::Pad && e.down && taken) page_pads |= bit;
    if (bit && (page_pads & bit)) {
        if (e.kind == Kind::Pad && !e.down) page_pads &= ~bit;
        return true;
    }
    if (e.kind == Kind::Pad && !e.down) return false;
    return taken;
}

void MoveLayer::tick(uint32_t now) {
    for (const auto& u : gestures.tick(at(now))) use(u, now);
}

// Note Repeat and the arp on the Move (2026-12-11): one rate, and never both on. Whatever a job did to the selected
// track's (a knob on ARP, Shift + Step 11, a page's own key), the other follows: a rate this job set is both rates, one
// this job turned on turns the other off. Only what the job changed: a track that had both on, or two rates, stays so
// until one is touched, and Undo, Redo and the undo list put back what was, untouched.
namespace {
struct ArpRepeat { int track = -1; bool arp = false, repeat = false; uint8_t arp_rate = 0, repeat_rate = 0; };
ArpRepeat arp_repeat(const Context& c) {
    const auto& t = c.project.tracks[c.ui.track % track_count];
    return {int(c.ui.track % track_count), t.arp, t.repeat, t.arp_rate, t.repeat_rate};
}
void one_arp(Context& c, const ArpRepeat& was) {
    const ArpRepeat is = arp_repeat(c);
    if (is.track != was.track) return;
    auto& t = c.track();
    const uint8_t n = uint8_t(is.track);
    const bool repeat_rate_set = is.repeat_rate != was.repeat_rate, arp_rate_set = is.arp_rate != was.arp_rate;
    if (repeat_rate_set && !arp_rate_set) {
        t.arp_rate = t.repeat_rate;
        c.send({Command::Type::Arp, n, 0, 2, int16_t(t.arp_rate)});
    } else if (arp_rate_set && !repeat_rate_set) {
        t.repeat_rate = t.arp_rate;
        c.send({Command::Type::Repeat, n, 0, 2, int16_t(t.repeat_rate)});
    }
    if (!is.arp || !is.repeat) return;
    if (is.arp && !was.arp) c.set_repeat(n, false);       // the arp turned on: Repeat off
    else if (is.repeat && !was.repeat) c.set_arp(n, false); // Repeat turned on: the arp off
}
} // namespace

void MoveLayer::use(const Use& u, uint32_t now) {
    const Where w = where(now);
    const Job job = resolve(w, u);
    if (job == Job::Nothing) return;
    // A pad only plays: the rest may turn Repeat or the arp on or set a rate.
    bool arp_watch = deliver && u.control != Control::Pad && u.control != Control::PadPressure && job != Job::Undo
        && job != Job::Redo && job != Job::UndoList;
    ArpRepeat was;
    if (arp_watch) shell.view([&](const Context& c) { was = arp_repeat(c); arp_watch = !c.ui.history; return 0; }); // the undo list's own
    const bool done = run(job, u, w, now);
    if (arp_watch) look(now, [&](Context& c) { one_arp(c, was); });
    if (done) {
        last_done.store(uint16_t(job), std::memory_order_relaxed);
        // A press whose job is done: its let-go is no tap. Shift's own press only holds it (its Hold has jobs); Back's
        // keeps its hold (a press goes up a level, held all the way out to Play); Back's other jobs (a module page's,
        // Chop's) spend it all, so holding on leaves nothing else.
        if (u.gesture == Gesture::Press && u.control == Control::Back && job == Job::Back) gestures.spend_tap(u.control, u.index);
        else if (u.gesture == Gesture::Press && u.control != Control::Pad && u.control != Control::Step && u.control != Control::Shift)
            gestures.spend(u.control, u.index);
    } else {
        missing.fetch_add(1, std::memory_order_relaxed);
        last_absent.store(uint16_t(job), std::memory_order_relaxed);
    }
}

bool MoveLayer::run(Job job, const Use& u, const Where& w, uint32_t now) {
    return new_track_job(job, u, w, now) || pad_job(job, u, w, now) || step_job(job, u, w, now) || door_job(job, u, w, now) || track_job(job, u, w, now)
        || knob_job(job, u, w, now) || wheel_job(job, u, w, now) || key_job(job, u, w, now) || more_job(job, u, w, now)
        || rest_job(job, u, w, now);
}

void MoveLayer::lights(MoveLights& out, uint32_t now) {
    if (!deliver) return;
    shell.view([&](const Context& c) {
        LightScene scene {c, where_in(c)};
        scene.held = gestures.held();
        scene.held_track = held_track;
        scene.shift = shift_down || gestures.shift_locked();
        scene.shift_locked = gestures.shift_locked();
        scene.now = now;
        scene.sounding = &sounding;
        scene.mpc_pads = &shell.pads_lit();
        move_lights(scene, out);
        publish_direct(c, scene.where);
        return 0;
    });
}

std::string MoveLayer::last_job() const { return job_name(Job(last_done.load(std::memory_order_relaxed))); }
std::string MoveLayer::last_missing() const { return job_name(Job(last_absent.load(std::memory_order_relaxed))); }

} // namespace melodee::move
