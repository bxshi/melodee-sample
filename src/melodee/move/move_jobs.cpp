// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Move layer's jobs (melodee/move/move_layer.h): each table row's job (melodee/move/bindings.h) on
// melodee-sample's shell, as docs/MOVE_CONTROLS.md says it. A job the MPC has is its own surface events where
// the page reads them (the page and its undo see the press they know); else the shell's jobs, under its lock.
// A job that returns false is not done yet (the plan's phase 2): the layer counts it (jobs_missing()).
#include "melodee/move/move_layer.h"
#include "melodee/pages/common.h"
#include "melodee/pages/page.h"
#include "melodee/pages/pages.h"
#include "melodee/model/sampler.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/erase_copy.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/context.h"
#include "melodee/shell/device_view.h"
#include "melodee/shell/set_overview.h"
#include "melodee/shell/history_jobs.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/page_stack.h"
#include "melodee/shell/pad_gap.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/session_grid.h"
#include "melodee/shell/shift_pads.h"
#include "melodee/shell/spare_bar.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/track_colours.h"
#include "melodee/shell/track_copy.h"
#include "runtime/app.h"
#include <algorithm>

namespace melodee::move {

using namespace bindings;
using B = SurfaceButton;
using J = Job;

namespace {

// The shell's pad (0-31) a Move pad plays: a kit's two banks side by side, notes up the layout's pads.
unsigned shell_pad(int physical) { return kit_pad(uint8_t(physical)); }

// The track a track button picks in the bank of four (Row 1 the top button: the bank's first track).
unsigned bank_track(unsigned bank, int button) { return (bank * 4 + unsigned(button)) % track_count; }

// The first pattern of `t` with nothing in it, or -1.
int empty_pattern(const Context& c, unsigned t) {
    for (unsigned p = 0; p < pattern_count; ++p)
        if (c.patterns.at[t % track_count][p].empty() && p != c.project.tracks[t % track_count].pattern) return int(p);
    return -1;
}

// Session's grid, Patterns or Sequences (Scenes): Note/Session leaves it, a track button goes to Play from it.
bool session_page(PageId page) { return page == PageId::Patterns || page == PageId::Scenes; }

// Where the Mixer's pages (the Mixer, Knob FX, Pad FX, Flex Beat) are left for: the page it was opened from, Play when none.
PageId mixer_round_out(const UiState& ui) {
    auto round = [](PageId p) {
        return p == PageId::Mixer || p == PageId::Rack || p == PageId::Bus || p == PageId::Master || p == PageId::KnobFx
            || p == PageId::Punch || p == PageId::FlexBeat || p == PageId::PadFx;
    };
    for (unsigned n = ui.back_depth; n > 0; --n)
        if (!round(ui.back_stack[n - 1])) return ui.back_stack[n - 1];
    return PageId::Stage;
}

// Shift + Mute (the Move's): with anything soloed (a track, a submix, a kit pad), only the solos go, a pad's solo
// giving the kit its pads back; false when nothing was soloed (then every mute goes: unmute_all()). A kit pad soloed
// is one Shift + Mute + a pad soloed (`soloed`: the kit pad + 1 by track) and still the only one sounding: pads muted by
// hand down to one are no solo.
bool solos_off(Context& c, std::array<int16_t, track_count>& soloed) {
    bool any = false;
    for (unsigned t = 0; t < track_count; ++t) {
        auto& track = c.project.tracks[t];
        if (track.mix.solo) { c.set_solo(t, false); any = true; }
        const int kit = soloed[t] - 1;
        soloed[t] = 0;
        if (track.engine != EngineKind::Sampler || kit < 0 || !pad_soloed(track, unsigned(kit))) continue;
        for (unsigned n = 0; n < sampler_pads; ++n)
            if (track.pads[n].used() && track.pad_muted(n)) set_pad_mute(c, t, n, false);
        any = true;
    }
    for (unsigned sub = 0; sub < sub_count; ++sub)
        if (c.project.subs[sub].mix.solo) { c.set_channel_solo(strip_sub(sub), false); any = true; }
    if (any) c.notice(ui::Icon::Speaker, "Solos off");
    return any;
}

} // namespace

// ---------------------------------------------------------------- pads

bool MoveLayer::pad_job(Job job, const Use& u, const Where& w, uint32_t now) {
    if (u.control != Control::Pad && u.control != Control::PadPressure) return false;
    const unsigned pad = shell_pad(u.index);
    const uint8_t velocity = uint8_t(std::clamp(u.delta > 0 ? u.delta : 100, 1, 127));
    if (job == J::PlaySlice) return chop_pad(u, velocity, now); // move_jobs_rest.cpp: 32 slices in view
    switch (job) {
    case J::LaunchPattern: // Session's grid: the bank's four tracks over eight patterns
        if (u.gesture != Gesture::Press) return true;
        look(now, [&](Context& c) {
            session_launch(c, 3u - unsigned(u.index) / move_surface::pad_columns, unsigned(u.index) % move_surface::pad_columns);
            if (!c.host.playing()) c.play(); // stopped: the transport starts with it, as the Move's clip launch
        });
        return true;
    case J::PlayPad: case J::PlayNote: case J::PlayPitch: case J::RecordPad: case J::KnobFxPad:
    case J::Punch: case J::FlexPad:
        if (u.gesture != Gesture::Press) return true; // its let-go: input() ended it
        if (pad < 16) mpc_pad(pad, true, velocity, now); // the page's own pad: lights, modifiers, Seq Record
        else if (job == J::PlayPad || job == J::PlayNote || job == J::PlayPitch) look(now, [&](Context& c) { c.play_pad(pad, c.ui.settings.velocity(velocity), true); }); // the pad response, as Shell::pad()
        else return false; // the right 16 on the pages that take 16 pads: with those pages' own drawing (phase 3)
        sounding[size_t(u.index)] = int8_t(pad + 1);
        return true;
    case J::Aftertouch:
        if (!sounding[size_t(u.index)]) return true;
        look(now, [&](Context& c) { c.pressure(unsigned(sounding[size_t(u.index)] - 1), uint8_t(std::clamp(u.delta, 0, 127))); });
        return true;
    case J::SelectPadQuietly: // the MPC's Sample held + pad: the last pad, unheard
        look(now, [&](Context& c) { auto& t = c.track(); t.last_pad = uint8_t(view_kit_pad(t, c.ui, pad)); });
        return true;
    case J::TypeKey: {
        const char key = typing_key(uint8_t(u.index), pad_layout());
        if (!key) return true;
        look(now, [&](Context& c) {
            if (key == '\b') c.ui.name.erase();
            else c.ui.name.insert(shift_down || gestures.shift_locked() ? NameEntry::upper(key) : key);
        });
        return true;
    }
    case J::ClearPad: // Delete + pad: its notes, then the pad (as the Move: at once); an empty pad stays (Shift + Delete
        // + it closes the gap)
        edit(now, [&](Context& c) {
            auto& t = c.track();
            const unsigned kit = view_kit_pad(t, c.ui, pad);
            const int key = int(sampler_first_note + kit);
            const auto& events = c.pattern().events;
            if (std::any_of(events.begin(), events.end(), [&](const Event& e) { return e.key == key; })) c.erase_pad_notes(kit);
            else if (t.pads[kit].used()) {
                c.delete_pad(kit);
                char label[4]; pad_label(kit, label);
                c.undo_notice(ui::Icon::Trash, label); // the Move's own words, whatever the profile says
            }
            else c.notice(ui::Icon::Ban, "Pad empty");
        });
        return true;
    case J::ClosePadGap: // Shift + Delete + an empty pad: the pads after it down one, with their notes (one undo step)
        edit(now, [&](Context& c) {
            auto& t = c.track();
            const unsigned kit = view_kit_pad(t, c.ui, pad);
            if (t.pads[kit].used()) c.notice(ui::Icon::Ban, "Pad not empty");
            else if (!gap_closes(t, kit)) c.notice(ui::Icon::Ban, "No gap");
            else c.close_pad_gap(kit);
        });
        return true;
    case J::MutePad:
        edit(now, [&](Context& c) {
            auto& t = c.track();
            const unsigned kit = view_kit_pad(t, c.ui, pad);
            set_pad_mute(c, c.ui.track, kit, !t.pad_muted(kit));
        });
        return true;
    case J::CopyPad: // Copy held: the first pad the source (the kit's pad, 0-127: Plus and Minus may page meanwhile), the
        // next the copy, at once (one undo step, a used pad too)
        if (copy_from < 0) { look(now, [&](Context& c) { copy_from = int(view_kit_pad(c.track(), c.ui, pad)); }); return true; }
        edit(now, [&](Context& c) { c.copy_pad(c.ui.track, unsigned(copy_from), view_kit_pad(c.track(), c.ui, pad)); });
        copy_from = -1;
        return true;
    case J::ClearKept: // Delete + pad on Pad FX
        if (pad >= 16) return true;
        button(int(B::Erase), true, now); mpc_pad(pad, true, 100, now); mpc_pad(pad, false, 0, now); button(int(B::Erase), false, now);
        return true;
    default: return false;
    }
    (void)w;
}

// ---------------------------------------------------------------- steps

bool MoveLayer::step_job(Job job, const Use& u, const Where& w, uint32_t now) {
    if (u.control != Control::Step) return false;
    const unsigned step = unsigned(u.index) % 16;
    switch (job) {
    case J::ToggleStep: // held, one undo step of the pattern until it is let go (input() closes it): the note it put
        // and what the knobs, the wheel and the other keys do to it meanwhile
        look(now, [&](Context& c) {
            if (!c.hold.edit && !c.ui.recording && c.ui.ask == UiState::Ask::None) {
                const UndoScope scope = pattern_scope(c.project, c.ui);
                c.close_gesture();
                c.hold.edit = c.scope_edit(scope, scope_name(c.project, c.ui, scope));
                c.hold.scope = scope; c.hold.pad = step_hold + unsigned(u.index); c.hold.pushes = c.edits.pushes;
            }
            step_button(c, step, 100, true);
        });
        return true;
    case J::ClearStep: look(now, [&](Context& c) { step_button(c, step, 0, false); }); return true; // the hold's
    case J::EraseStep: // Delete held + a step: its notes on the lane, one undo step (the page's own Erase + step)
        look(now, [&](Context& c) {
            const bool erase = c.ui.erase;
            c.ui.erase = true;
            step_button(c, step, 100, true);
            c.ui.erase = erase;
        });
        return true;
    case J::PickTrack:
        if (track_picked(step, now)) return true;
        look(now, [&](Context& c) {
            if (w.screen == Screen::Mixer) { // the Mixer's steps: the half in view's channels, an empty track selected only
                // (a track button held: the sixteen tracks, whichever half is in view)
                if (c.ui.mixer_bank && held_track < 0) { if (step < sub_count) pick_other(c.ui, strip_sub(step)); }
                else c.select_track(step);
                return;
            }
            c.select_track(step);
            if (!c.track().used()) offer_new_track(c);
        });
        return true;
    case J::MuteStep: case J::SoloStep:
        edit(now, [&](Context& c) {
            const bool mute = job == J::MuteStep;
            if (w.screen == Screen::Mixer && c.ui.mixer_bank && held_track < 0) { // the submixes S1-S8 (no track button held)
                if (step >= sub_count) return;
                const auto& mix = c.project.subs[step].mix;
                if (mute) c.set_channel_mute(strip_sub(step), !mix.mute);
                else c.set_channel_solo(strip_sub(step), !mix.solo);
                return;
            }
            if (mute) c.set_mute(step, !c.track_muted(step));
            else c.set_solo(step, !c.project.tracks[step].mix.solo);
        });
        return true;
    case J::TypeDigit: look(now, [&](Context& c) { c.ui.name.insert(char(step == 9 ? '0' : '1' + step)); }); return true;
    case J::CopyTrack: case J::MoveTrack: { // a track button held + Copy (Shift + Copy: move) + step: from that track to the step's
        bool submixes = false;
        look(now, [&](Context& c) { submixes = w.screen == Screen::Mixer && c.ui.mixer_bank && held_track < 0; });
        if (submixes) return true; // the Mixer's submixes, no track button held: no track to copy
        int from = held_track >= 0 ? int(bank_track(track_bank, held_track)) : copy_track_from;
        if (from < 0) { // no track button held (the sixteen tracks, the Mixer): the first step the source, the next the copy
            copy_track_from = int(step);
            look(now, [&](Context& c) { c.notice(ui::Icon::Copy, "From T" + std::to_string(step + 1)); });
            return true;
        }
        copy_track_from = -1;
        if (job == J::CopyTrack) edit(now, [&](Context& c) { copy_track(c, unsigned(from), step); });
        else edit(now, [&](Context& c) { move_track(c, unsigned(from), step); });
        return true;
    }
    case J::ClearTrack: // asked (a list over the page): the step that asked says yes, any other step nothing
        look(now, [&](Context& c) {
            if (w.screen == Screen::List) {
                if (c.ui.ask == UiState::Ask::ClearTrack && unsigned(c.ui.ask_target) % track_count == step) ask_button(c, B::TopRight);
                return;
            }
            if (w.screen == Screen::Mixer && c.ui.mixer_bank && held_track < 0) return; // the Mixer's submixes: no track to clear
            c.select_track(step);
            ask_clear_track(c);
        });
        return true;
    default: return false;
    }
}

// ---------------------------------------------------------------- Shift + steps: the doors

bool MoveLayer::door_job(Job job, const Use& u, const Where& w, uint32_t now) {
    (void)u; (void)w;
    switch (job) {
    case J::Projects: // the Set Overview (shell/set_overview.h); on it, closed (back, nothing opened)
        look(now, [](Context& c) { if (c.ui.page == PageId::Overview) c.back(); else overview_open(c); });
        return true;
    case J::Workflow:
        look(now, [](Context& c) { if (c.ui.page == PageId::Workflow) c.back(); else c.open(PageId::Workflow); });
        return true;
    case J::Setup: look(now, [](Context& c) { shift_pad(c, 7); }); return true;      // Shift + Pad 8
    case J::Mixer: // the Mixer; on it, Knob FX, Pad FX and Flex Beat by name; on that list, out, where it was opened
        look(now, [](Context& c) {
            if (c.ui.options == UiState::Options::MixPages) { c.ui.options = UiState::Options::None; c.open(mixer_round_out(c.ui)); }
            else if (c.ui.page == PageId::Mixer) options_open(c, UiState::Options::MixPages);
            else { c.ui.options = UiState::Options::None; c.open(PageId::Mixer); }
        });
        return true;
    case J::Tempo: case J::Groove: // Tempo with the tempo (Step 5) or the swing (Step 7) on the wheel; the same step closes it
        look(now, [&](Context& c) {
            const bool swing = job == J::Groove;
            if (c.ui.page == PageId::Tempo && c.ui.tempo_swing == swing) { c.back(); return; }
            if (c.ui.page != PageId::Tempo) c.open(PageId::Tempo);
            c.ui.tempo_swing = swing;
        });
        return true;
    case J::Metronome: edit(now, [](Context& c) { c.set_click(c.ui.settings.click ? 0 : 1); }); return true;
    case J::KeysAndScales:
        look(now, [](Context& c) { if (c.ui.page == PageId::Keys) c.back(); else c.open(PageId::Keys); });
        return true;
    case J::SixteenPitches: // a kit's right 16 the last pad up the key, or the kit's next bank again
        look(now, [](Context& c) { if (c.track().engine == EngineKind::Sampler) c.ui.pitches = !c.ui.pitches; });
        return true;
    case J::FullVelocity: look(now, [](Context& c) { shift_pad(c, 0); }); return true;  // Shift + Pad 1: Full Level
    case J::Repeat: tap_unshifted(int(B::NoteRepeat), now); return true;
    case J::Looper:
        look(now, [](Context& c) { if (c.ui.page == PageId::Looper) c.back(); else c.open(PageId::Looper); });
        return true;
    case J::Song: look(now, [](Context& c) { shift_pad(c, 11); }); return true;       // Shift + Pad 12
    case J::DoubleLoop: look(now, [](Context& c) { shift_pad(c, 2); }); return true;  // Shift + Pad 3: Double Seq
    case J::Quantize: edit(now, [](Context& c) { c.time_correct(); }); return true;
    case J::NewPattern:
        edit(now, [](Context& c) {
            const int p = empty_pattern(c, c.ui.track);
            if (p >= 0) c.pick(c.ui.track, unsigned(p));
            else c.notice(ui::Icon::Ban, "No empty clip");
        });
        return true;
    default: return false; // Workflow, 16 Pitches: shell pages of their own (the plan's phase 2)
    }
}

// ---------------------------------------------------------------- track buttons

bool MoveLayer::track_job(Job job, const Use& u, const Where& w, uint32_t now) {
    if (u.control != Control::TrackButton) {
        // Plus and Minus on Session: the bank of four tracks.
        if (job == J::TrackBank) { look(now, [&](Context& c) { track_bank_step(c, u.control == Control::Plus ? 1 : -1); }); return true; }
        return false;
    }
    const unsigned t = bank_track(track_bank, u.index);
    switch (job) {
    case J::SelectTrack:
        if (track_picked(t, now)) return true;
        look(now, [&](Context& c) {
            if (c.ui.page == PageId::Overview) { // the project picked opened, as Back does; its question open: answered first
                if (c.ui.ask == UiState::Ask::None) overview_enter(c, int(t));
                return;
            }
            if (c.ui.page == PageId::Patterns || c.ui.page == PageId::Scenes || c.ui.page == PageId::Project) c.open(PageId::Stage);
            c.select_track(t);
            if (!c.track().used()) offer_new_track(c);
        });
        return true;
    case J::MuteTrack: edit(now, [&](Context& c) { c.set_mute(t, !c.track_muted(t)); }); return true;
    case J::SoloTrack:
        edit(now, [&](Context& c) { if (c.project.tracks[t].used()) c.set_solo(t, !c.project.tracks[t].mix.solo); });
        return true;
    case J::TrackOptions: look(now, [&](Context& c) { options_open_track(c, t); }); return true; // the track selected stays so
    case J::CopyTrackButton: // Copy held: the first track button the source, the next the copy (one undo step, nothing asked)
        if (copy_track_from < 0) {
            copy_track_from = int(t);
            look(now, [&](Context& c) { c.notice(ui::Icon::Copy, "From T" + std::to_string(t + 1)); });
            return true;
        }
        if (unsigned(copy_track_from) != t) edit(now, [&](Context& c) { copy_track(c, unsigned(copy_track_from), t); });
        copy_track_from = -1;
        return true;
    case J::ClearTrackButton: // Delete held: that track cleared, through the shell's question; asked, the same button says yes
        look(now, [&](Context& c) {
            if (c.ui.ask == UiState::Ask::ClearTrack) {
                ask_button(c, unsigned(c.ui.ask_target) % track_count == t ? B::TopRight : B::TopLeft);
                return;
            }
            c.select_track(t);
            ask_clear_track(c);
        });
        return true;
    default: return false;
    }
    (void)w;
}

// ---------------------------------------------------------------- knobs and the Volume knob

bool MoveLayer::knob_job(Job job, const Use& u, const Where& w, uint32_t now) {
    switch (job) {
    case J::TurnKnob: case J::TurnKnobFine: case J::StepMotion: {
        const bool fine = job == J::TurnKnobFine;
        const int n = u.index;
        if (w.screen == Screen::Canvas && job != J::StepMotion) { // a module's page that moves its own values: all eight
            bool handed = false;
            look(now, [&](Context& c) { handed = c.plugin_screen_knob(unsigned(n), u.delta); });
            if (handed) return true;
        }
        if (deliver && shell.console_knob_turn(unsigned(n), u.delta, fine, now)) return true; // a kit pad's PLAY page: all eight
        if (n < 3) pot(unsigned(n), false, u.delta, fine, now);
        else if (n < 6) pot(unsigned(n - 3), true, u.delta, fine, now);
        else if (n == 6) { // the fader's job, as the MPC's absolute fader
            fader_position = std::clamp(fader_position + u.delta, 0, 127);
            SurfaceEvent event;
            event.input.kind = SurfaceInput::Kind::Control;
            event.input.index = uint8_t(SurfaceControl::Fader);
            event.input.value = uint8_t(fader_position);
            send(event, now);
        }
        return true; // knob 8: none on a page of cards (Kerem, 2026-11-30)
    }
    case J::ShowKnob: look(now, [](Context& c) { c.ui.card_fine = -1; }); return true; // drawn by the Move's pages (phase 3)
    case J::ShowMeter: look(now, [](Context& c) { c.ui.volume_touched = true; }); return true; // let go: input()
    case J::DeleteMotion: {
        if (!deliver) return true;
        bool own = false; // a knob with its own value (a kit pad's PLAY page)
        melodee::Binding b = shell.console_knob(unsigned(u.index), own);
        if (!own && u.index >= 6) return true;
        if (!own) b = shell.console_card(unsigned(u.index % 3), u.index >= 3);
        edit(now, [&](Context& c) {
            const int lane = binding_lane(c.track(), b);
            if (lane >= 0) c.clear_lane(lane);
        });
        return true;
    }
    case J::MainVolume: { // the endless knob from the place the settings keep (as the MPC's absolute pot)
        int place = 106;
        look(now, [&](Context& c) { place = c.ui.settings.main_volume; });
        place = std::clamp(place + u.delta, 0, 127);
        SurfaceEvent event;
        event.input.kind = SurfaceInput::Kind::Control;
        event.input.index = uint8_t(SurfaceControl::MainVolume);
        event.input.value = uint8_t(place);
        send(event, now);
        look(now, [&](Context& c) { c.ui.volume_shown_at = std::max(now, 1u); }); // the main meter a moment
        return true;
    }
    default: return false;
    }
    (void)w;
}

// ---------------------------------------------------------------- the wheel

// An empty track's Stage is its new-track sheet (shell/new_track.h): its wheel, push and Back are the sheet's, Shift
// held or locked or not, in place of Play's (the Device View's items, the browser, the page before): the wheel turns
// its cards, the push picks (a type's sources, then the source made), Back goes a step back (the types again, then
// the track and page it was picked from; every track empty, Back as from any page). A used track's: as they are.
bool MoveLayer::new_track_job(Job job, const Use& u, const Where& w, uint32_t now) {
    if (!deliver || w.screen != Screen::Play) return false;
    const bool turn = job == J::Focus || job == J::Page;
    const bool push = job == J::OpenBrowser || job == J::DeviceOptions || job == J::SampleOptions;
    if (!turn && !push && job != J::Back) return false;
    bool sheet = false;
    shell.view([&](const Context& c) {
        sheet = c.ui.page == PageId::Stage && !c.project.tracks[c.ui.track % track_count].used()
             && (job != J::Back || c.ui.new_sources || nearest_used_track(c) >= 0);
        return 0;
    });
    if (!sheet) return false;
    if (turn) look(now, [&](Context& c) { new_pick_turn(c.ui, u.delta, c.now); });
    else if (push) edit(now, [](Context& c) { new_track_push(c); }); // one step: the track made (or its sources opened)
    else look(now, [](Context& c) { if (c.ui.new_sources) new_track_types(c); else cancel_new_track(c); });
    return true;
}

bool MoveLayer::wheel_job(Job job, const Use& u, const Where& w, uint32_t now) {
    if (job == J::ListTurn || job == J::ListTurnFine) { // Tempo opened by Shift + Step 7: the wheel turns the swing
        bool swing = false;
        look(now, [&](Context& c) {
            const auto& ui = c.ui; // Tempo itself, no sheet over it (those take the wheel)
            const bool sheet = ui.ask != UiState::Ask::None || ui.menu || ui.history || ui.colour_sheet || ui.levels_sheet
                || ui.exit_open || ui.options != UiState::Options::None || ui.name.open();
            swing = ui.page == PageId::Tempo && ui.tempo_swing && w.screen == Screen::List && !sheet;
        });
        if (swing) {
            edit(now, [&](Context& c) {
                melodee::Binding b {melodee::Binding::Kind::Swing, 0, 50, 75, c.project.swing};
                c.apply(b, std::clamp(int(c.project.swing) + u.delta, 50, 75));
            });
            return true;
        }
    }
    switch (job) {
    case J::BrowseTurn: { // a plug-in's presets load as the wheel turns, as the Move's browser does
        wheel(u.delta, now);
        bool presets = false;
        look(now, [&](Context& c) { presets = c.ui.page == PageId::PluginPresets; });
        if (presets) look(now, [](Context& c) { if (c.ui.page == PageId::PluginPresets) page_spec(c.ui.page).push(c); });
        return true;
    }
    case J::ListTurn: case J::ToPadsChoose: case J::KnobFxChoose: case J::SongCursor: case J::PickLoop:
        wheel(u.delta, now);
        return true;
    case J::ListTurnFine: case J::JumpHit: case J::Playhead: // Shift + the wheel, as the MPC's
        if (!shift_down) button(int(B::Shift), true, now);
        wheel(u.delta, now);
        if (!shift_down) button(int(B::Shift), false, now);
        return true;
    case J::ListPush:
        if (shift_down && shell.console(now, [](Context& c) { return c.ui.page == PageId::Project && c.ui.project_list && !c.ui.sheet_open && !c.ui.move_open; })) {
            tap(int(B::TopRight), now); // the project list: STAR (issue 182), the MPC's Shift + B3
            return true;
        }
        tap_unshifted(int(B::WheelPush), now);
        return true;
    case J::BrowsePush: case J::ToPadsPlace: case J::KnobFxLoad: case J::LaunchScene: case J::SongPush:
        tap_unshifted(int(B::WheelPush), now);
        return true;
    case J::ChopAmount: pot(2, true, u.delta, false, now); return true;
    case J::ToPads: look(now, [](Context& c) { chop_to_pads_sheet(c); }); return true; // TO PADS' sheet (B3 tapped lays them at once)
    case J::BypassEffect:
        if (w.screen == Screen::KnobFx) { look(now, [](Context& c) { c.knob_fx_bypass(); }); return true; }
        edit(now, [](Context& c) { device_bypass(c); }); // the Device View's item in focus (a kit's pad: muted)
        return true;
    case J::PunchBank: tap_unshifted(int(u.delta < 0 || u.control == Control::Minus ? B::Minus : B::Plus), now); return true;
    case J::KeepPunches: tap_unshifted(int(B::TopRight), now); return true;
    case J::OpenChain: look(now, [](Context& c) { c.open_mixer_chain(false); }); return true;
    case J::OpenBrowser:
        look(now, [&](Context& c) {
            if (device_push(c)) return; // the Device View's plus: an effect picked
            if (device_enter(c)) return; // a plug-in's own pages (a Schwung module's, as Schwung's click on its box)
            if (c.track().engine == EngineKind::Plugin) c.open_plugin_picker(UiState::PluginTarget::Instrument);
            else c.open(PageId::Samples);
        });
        return true;
    case J::TypeDone: // the strip's character typed; on OK (where it starts), done
        look(now, [&](Context& c) { if (c.ui.name.strip_push(shift_down || gestures.shift_locked())) c.finish_name(); });
        return true;
    default: return false;
    }
}

// ---------------------------------------------------------------- the transport and the other keys

// Whether a browser's B1 has somewhere to take Back: up a folder or a list, its sheet down, or CANCEL at the top. Else
// (the whole sound list; nothing to browse) Back leaves the page itself.
static bool browser_takes_back(const Context& c) {
    switch (c.ui.page) {
    case PageId::Samples: return c.library || c.ui.sheet_open;
    case PageId::Sounds: return c.ui.sounds_filter != 0;
    case PageId::Plugins: return c.plugins != nullptr;
    case PageId::PluginPresets: return true;
    default: return false;
    }
}

bool MoveLayer::key_job(Job job, const Use& u, const Where& w, uint32_t now) {
    switch (job) {
    case J::PlayStop: case J::PlaySong: {
        bool playing = false;
        look(now, [&](Context& c) {
            playing = c.host.playing();
            // A clip placed leaves the cursor at its end (pages/song_page.cpp): at or past the song's end, Play
            // plays the song from its first bar, as a song played to its end goes on from there.
            if (!playing && job == J::PlaySong && c.ui.song_cursor >= std::max(c.project.song.length(), 1u)) { c.ui.song_cursor = 0; c.ui.song_view = 0; }
        });
        tap_unshifted(int(playing ? B::Stop : B::Play), now);
        return true;
    }
    case J::Restart: case J::RestartSong:
        look(now, [](Context& c) { if (c.host.playing()) c.stop(); c.play(); });
        return true;
    case J::Record: case J::RecordAudio: case J::RecordSong: tap_unshifted(int(B::SeqRecord), now); return true;
    case J::Recall: // the MPC's Shift + Seq Record
        if (!shift_down) button(int(B::Shift), true, now);
        tap(int(B::SeqRecord), now);
        if (!shift_down) button(int(B::Shift), false, now);
        return true;
    case J::SamplingMode: tap_unshifted(int(B::SampleRecord), now); return true;
    case J::AudioRecall:
        if (!shift_down) button(int(B::Shift), true, now);
        tap(int(B::SampleRecord), now);
        if (!shift_down) button(int(B::Shift), false, now);
        return true;
    case J::ClipOptions: // the selected track's clip; Shift + Loop again, or on one of its editors: back out
        look(now, [&](Context& c) {
            auto& ui = c.ui;
            if (u.control == Control::Loop && ui.options == UiState::Options::Clip) { ui.options = UiState::Options::None; return; }
            const bool editor = (seq_editor(ui.page) && ui.page != PageId::Patterns) || ui.page == PageId::StepEdit || ui.page == PageId::ModPage;
            if (u.control == Control::Loop && editor) { ui.options = UiState::Options::None; c.back(); return; } // Patterns is Session's grid, no editor
            options_open(c, UiState::Options::Clip);
        });
        return true;
    case J::Fill: { // Capture held: only while playing; stopped, a slow press still keeps what was played
        bool playing = false;
        look(now, [&](Context& c) { playing = c.host.playing(); if (playing) { c.fill(true); filling = true; } });
        return playing || key_job(J::Recall, u, w, now);
    }
    case J::MuteSelected: edit(now, [](Context& c) { c.set_mute(c.ui.track, !c.track_muted(c.ui.track)); }); return true;
    case J::UnmuteAll: edit(now, [&](Context& c) { if (!solos_off(c, soloed_pad)) unmute_all(c); }); return true; // the solos first
    case J::Undo: look(now, [](Context& c) { c.undo(); c.ui.options_by = 0; }); return true; // TRANSPOSE's count starts again
    case J::Redo: look(now, [](Context& c) { c.redo(); c.ui.options_by = 0; }); return true;
    case J::UndoList: look(now, [](Context& c) { history_open(c); }); return true;
    case J::DeleteCurrentPattern:
        edit(now, [](Context& c) {
            const unsigned t = c.ui.track, p = c.track().pattern;
            c.edit_pattern(t, p, "Clear clip", [&] { c.clear_pattern(t, p); });
        });
        return true;
    case J::DuplicatePattern:
        edit(now, [](Context& c) {
            const unsigned t = c.ui.track, from = c.track().pattern;
            const int to = empty_pattern(c, t);
            if (to < 0) { c.notice(ui::Icon::Ban, "No empty clip"); return; }
            if (c.edit_pattern(t, unsigned(to), "Copy clip", [&] { c.copy_pattern(t, from, unsigned(to)); })) c.pick(t, unsigned(to));
        });
        return true;
    case J::ToggleSession:
        look(now, [](Context& c) { c.open(session_page(c.ui.page) ? PageId::Stage : PageId::Patterns); });
        return true;
    case J::PeekSession:
        peeking = true;
        look(now, [](Context& c) { c.open(session_page(c.ui.page) ? PageId::Stage : PageId::Patterns); });
        return true;
    case J::Back: case J::LeaveChop: {
        bool browser_up = false;
        look(now, [&](Context& c) {
            if (c.ui.tracks_shown != UiState::TracksShown::None) { c.ui.tracks_shown = UiState::TracksShown::None; return; } // the tracks first
            if (c.ui.ask != UiState::Ask::None || c.ui.menu || c.ui.name.open() || c.ui.history || c.ui.colour_sheet
                || c.ui.options != UiState::Options::None || c.ui.exit_open) return; // a sheet: its B1 below (the Exit sheet's: stay)
            if (c.ui.page == PageId::Overview) { // Delete's question: no (BACK NO); else the project picked opened
                if (c.ui.overview_asks >= 0) c.ui.overview_asks = -1; else overview_enter(c);
                return;
            }
            browser_up = w.screen == Screen::Browser && browser_takes_back(c);
            if (!browser_up) c.back();
        });
        if (browser_up || w.screen == Screen::List || w.screen == Screen::Typing) tap_unshifted(int(B::TopLeft), now); // a sheet's B1: back, cancel
        return true;
    }
    case J::BackToPlay: look(now, [](Context& c) { c.open(PageId::Stage); }); return true;
    case J::TypeBackspace: look(now, [](Context& c) { c.ui.name.erase(); }); return true;
    case J::TypeCancel: look(now, [](Context& c) { c.cancel_name(); }); return true;
    case J::Quit: // Shift + Back: back to the device's own app (Ableton's Move app), as the Exit sheet's LEAVE does it:
        // stopped, the project saved first (where autosave is on), then away. The sheet opened on LEAVE, and its push.
        look(now, [](Context& c) { c.ui.exit_open = true; c.ui.exit_asked = false; c.ui.exit_off = false; c.ui.exit_pick = 2; });
        tap_unshifted(int(B::WheelPush), now);
        return true;
    case J::ShiftSteps: case J::ShiftLock: case J::Uppercase: return true; // Shift as it is
    case J::Octave: // on Stage the octave whatever its page: the MPC's − / + step a plug-in's or an effect's there
        if (shell.view([](const Context& c) { return c.ui.page == PageId::Stage; })) {
            look(now, [&](Context& c) { octave(c, u.control == Control::Minus ? -1 : 1); });
            return true;
        }
        [[fallthrough]];
    case J::PadBank: case J::SliceStep:
        tap_unshifted(int(u.control == Control::Minus || u.control == Control::Left ? B::Minus : B::Plus), now);
        return true;
    case J::PitchesOctave:
        look(now, [&](Context& c) { c.ui.pitches_octave = int8_t(std::clamp(c.ui.pitches_octave + (u.control == Control::Minus ? -1 : 1), -3, 3)); });
        return true;
    case J::PatternPage: look(now, [&](Context& c) { session_page_step(c, u.control == Control::Left ? -1 : 1); }); return true;
    case J::Bar: case J::Bar16: {
        const int way = u.control == Control::Left ? -1 : 1;
        look(now, [&](Context& c) {
            // The page of sixteen steps in view: said when it changes ("Page 2/4"), nothing at an end.
            const unsigned before = edit_caret(c.ui, c.pattern()) / bar_steps;
            step_move(c, way * int(bar_steps) * (job == J::Bar16 ? 16 : 1));
            const auto& p = c.pattern();
            const unsigned page = edit_caret(c.ui, p) / bar_steps, pages = (p.steps() + bar_steps - 1) / bar_steps;
            const auto glyph = way < 0 ? ui::Icon::ChevronLeft : ui::Icon::ChevronRight;
            if (page != before)
                c.notice(glyph, "Page " + std::to_string(page + 1) + "/" + std::to_string(pages));
        });
        return true;
    }
    default: return false;
    }
}

} // namespace melodee::move
