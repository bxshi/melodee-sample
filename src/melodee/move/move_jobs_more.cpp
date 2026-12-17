// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Move layer's jobs, second part (melodee/move/move_layer.h): a held step's edits, Session's patterns, the
// Looper, Song and PRINT, on melodee-sample's shell as docs/MOVE_CONTROLS.md says them.
#include "melodee/move/move_layer.h"
#include "melodee/engine/arp.h"
#include "melodee/engine/command.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/bar_jobs.h"
#include "melodee/shell/context.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/note_copy.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/session_grid.h"
#include "melodee/shell/step_lane.h"
#include "melodee/model/sampler.h"
#include "melodee/model/slice_banks.h"
#include "melodee/model/scales.h"
#include "melodee/model/scene_links.h"
#include "runtime/app.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>

namespace melodee::move {

using namespace bindings;
using B = SurfaceButton;
using J = Job;

namespace {

// The held step's notes (Step Edit's lane: a kit's last pad), each changed by `change`; the pattern kept in
// order and sent. False when the step holds none.
template <class Change> bool held_step_notes(Context& c, Change&& change) {
    if (c.ui.held_step < 0) return false;
    auto& p = c.pattern();
    const bool any = edit_lane(p, unsigned(c.ui.held_step), steps_lane(c.track()), change);
    if (!any) return false;
    std::stable_sort(p.events.begin(), p.events.end(), [](const Event& a, const Event& b) {
        return a.tick != b.tick ? a.tick < b.tick : a.key < b.key;
    });
    c.sync_pattern(c.ui.track, c.track().pattern);
    c.ui.held_edited = true;
    return true;
}


// The Looper's grid for a Move pad of the left 16: the MPC's own sixteen, as move_lights.cpp lights them, a column a
// loop (L1 the left one), a row a job (record on top, clear at the bottom: loop_grid_pad). -1 for the right 16.
int looper_mpc_pad(int physical) {
    const unsigned pad = kit_pad(uint8_t(physical));
    return pad < 16 ? int(pad) : -1;
}

} // namespace

bool MoveLayer::more_job(Job job, const Use& u, const Where& w, uint32_t now) {
    switch (job) {
    // ------------------------------------------------ a held step
    case J::StepVelocity:
        edit_steps(now, [&](Context& c) { held_step_notes(c, [&](Event& e) { e.velocity = uint8_t(std::clamp(int(e.velocity) + u.delta, 1, 127)); }); });
        return true;
    case J::StepLength:
        edit_steps(now, [&](Context& c) {
            const int tenth = std::max<int>(int(c.pattern().q()) / 10, 1);
            held_step_notes(c, [&](Event& e) { e.length = uint32_t(std::max<int>(int(e.length) + u.delta * tenth, tenth)); });
        });
        return true;
    case J::StepLengthTo: // the held step's notes up to this step
        edit_steps(now, [&](Context& c) {
            if (c.ui.held_step < 0) return;
            const unsigned to = (unsigned(c.ui.held_step) / 16) * 16 + unsigned(u.index) % 16;
            if (to < unsigned(c.ui.held_step)) return;
            const uint32_t length = (to - unsigned(c.ui.held_step) + 1) * c.pattern().q();
            held_step_notes(c, [&](Event& e) { e.length = length; });
        });
        return true;
    case J::TransposeStep: case J::TransposeStepOctave: {
        const int by = (u.control == Control::Minus ? -1 : 1) * (job == J::TransposeStepOctave ? 12 : 1);
        edit_steps(now, [&](Context& c) {
            const bool kit = c.track().engine == EngineKind::Sampler;
            held_step_notes(c, [&](Event& e) {
                if (kit) e.pitch = int8_t(std::clamp(int(e.pitch) + by, -64, 63));
                else e.key = uint8_t(std::clamp(int(e.key) + by, 0, 127));
            });
        });
        return true;
    }
    case J::NudgeStep: case J::NudgeStepFine: case J::NudgeStepWhole: {
        const int way = u.control == Control::Left ? -1 : 1;
        edit_steps(now, [&](Context& c) {
            const int q = int(c.pattern().q());
            const int by = way * (job == J::NudgeStepWhole ? q : job == J::NudgeStepFine ? std::max(q / 100, 1) : std::max(q / 10, 1));
            const int length = int(c.pattern().length);
            held_step_notes(c, [&](Event& e) { e.tick = uint32_t(((int(e.tick) + by) % length + length) % length); });
        });
        return true;
    }
    case J::NoteOnStep: // step held + a pad: that pad's note (a kit's pad, a note track's note) on the step, or off
        edit_steps(now, [&](Context& c) {
            auto& t = c.track();
            if (c.ui.held_step < 0 || !t.used()) return;
            int key = -1;
            if (t.engine == EngineKind::Sampler) key = int(sampler_first_note + view_kit_pad(t, c.ui, kit_pad(uint8_t(u.index))));
            else key = shifted_pad_note(c.project, t, kit_pad(uint8_t(u.index)), c.ui.pad_shift).key;
            if (key < 0 || key > 255) return;
            auto& p = c.pattern();
            const unsigned st = unsigned(c.ui.held_step);
            if (step_velocity(p, st, key)) clear_lane(p, st, key);
            else if (!add_lane_note(p, st, uint8_t(key), 100)) { c.notice(ui::Icon::Pattern, "Clip full"); return; }
            c.sync_pattern(c.ui.track, t.pattern);
            c.ui.held_edited = true;
        });
        return true;
    case J::CopyStep: // Copy held: the first step the source, the next the copy
        if (copy_step < 0) { copy_step = u.index; return true; }
        edit_steps(now, [&](Context& c) {
            const unsigned bar = (std::max<int>(c.ui.step_cursor, 0) / 16) * 16;
            auto& p = c.pattern();
            if (copy_step_notes(p, bar + unsigned(copy_step), bar + unsigned(u.index) % 16, steps_lane(c.track())))
                c.sync_pattern(c.ui.track, c.track().pattern);
        });
        copy_step = -1;
        return true;

    // ------------------------------------------------ Loop Mode: the pattern's bars on the steps
    case J::LoopMode:
        look(now, [](Context& c) {
            c.ui.loop_mode = !c.ui.loop_mode;
            if (c.ui.loop_mode) c.ui.loop_bar = c.ui.steps_bar;
        });
        return true;
    case J::SelectBar:
        look(now, [&](Context& c) { c.ui.loop_bar = c.ui.steps_bar = uint8_t(u.index % 16); });
        return true;
    case J::LoopRange:
        edit_steps(now, [&](Context& c) { if (u.held_step >= 0) bar_loop(c, unsigned(u.held_step), unsigned(u.index)); });
        return true;
    case J::OneBarLoop: edit_steps(now, [&](Context& c) { bar_loop(c, unsigned(u.index), unsigned(u.index)); }); return true;
    case J::BarLength: case J::BarVelocity: case J::TransposeBar: case J::NudgeBar:
    case J::TransposeBarOctave: case J::NudgeBarFine: case J::NudgeBarWhole: {
        const int held = u.held_step >= 0 ? u.held_step : -1;
        if (held < 0) return true;
        edit(now, [&](Context& c) {
            const unsigned bar = unsigned(held);
            const int way = u.control == Control::Minus || u.control == Control::Left ? -1 : 1;
            const int q = int(c.pattern().q());
            if (job == J::BarLength) bar_length(c, bar, u.delta);
            else if (job == J::BarVelocity) bar_velocity(c, bar, u.delta);
            else if (job == J::TransposeBar || job == J::TransposeBarOctave) bar_transpose(c, bar, way * (job == J::TransposeBarOctave ? 12 : 1));
            else bar_nudge(c, bar, way * (job == J::NudgeBarWhole ? q : job == J::NudgeBarFine ? std::max(q / 100, 1) : std::max(q / 10, 1)));
        });
        return true;
    }
    case J::CopyBar:
        if (copy_step < 0) { copy_step = u.index; return true; }
        edit(now, [&](Context& c) { bar_copy(c, unsigned(copy_step), unsigned(u.index)); });
        copy_step = -1;
        return true;
    case J::ClearBar: edit(now, [&](Context& c) { bar_clear(c, unsigned(u.index)); }); return true;
    case J::NoteOnBar: // a step held + a pad: that pad's note on every step of the bar
        edit(now, [&](Context& c) {
            if (u.held_step < 0) return;
            auto& t = c.track();
            int key = -1;
            if (t.engine == EngineKind::Sampler) key = int(sampler_first_note + view_kit_pad(t, c.ui, kit_pad(uint8_t(u.index))));
            else key = shifted_pad_note(c.project, t, kit_pad(uint8_t(u.index)), c.ui.pad_shift).key;
            bar_note(c, unsigned(u.held_step), key, 100);
        });
        return true;

    // ------------------------------------------------ Session: the track's patterns
    case J::CopyPattern:
        if (copy_from < 0) { copy_from = u.index; return true; }
        edit(now, [&](Context& c) { // Session's cells: another track's pattern too
            const unsigned ft = session_track(c.ui, row_from_top(copy_from)), fp = session_pattern(c.ui, column_of(copy_from));
            const unsigned tt = session_track(c.ui, row_from_top(u.index)), tp = session_pattern(c.ui, column_of(u.index));
            c.edit_pattern(tt, tp, "Copy clip", [&] { c.copy_pattern(tt, fp, tp, int(ft)); });
        });
        copy_from = -1;
        return true;
    case J::DeletePattern:
        edit(now, [&](Context& c) {
            const unsigned t = session_track(c.ui, row_from_top(u.index)), p = session_pattern(c.ui, column_of(u.index));
            c.edit_pattern(t, p, "Clear clip", [&] { c.clear_pattern(t, p); });
        });
        return true;
    case J::ChainPattern: // a pad held + another: the held one's pattern, then the next ones, in turn
        if (held_pad >= 0 && row_from_top(held_pad) != row_from_top(u.index)) // another row: launched as alone (a scene slid)
            return pad_job(J::LaunchPattern, u, w, now);
        edit(now, [&](Context& c) {
            if (held_pad < 0) return; // a row's own patterns
            c.select_track(session_track(c.ui, row_from_top(held_pad)));
            c.chain_start(session_pattern(c.ui, column_of(held_pad)));
            c.chain_add(session_pattern(c.ui, column_of(u.index)));
        });
        return true;

    case J::CopyColumn: case J::ClearColumn: // Shift + Copy / Delete: the selected pattern's column, a sequence
        edit(now, [&](Context& c) {
            const unsigned from = c.track().pattern % pattern_count;
            if (job == J::ClearColumn) { c.clear_scene(from); return; }
            for (unsigned n = 1; n < pattern_count; ++n) { // into the next empty column
                const unsigned to = (from + n) % pattern_count;
                if (c.project.scenes[to].plain() && !scene_kept(c.project, to)) { c.copy_scene(from, to); return; }
            }
            c.notice(ui::Icon::Ban, "No empty column");
        });
        return true;

    // ------------------------------------------------ the Looper
    case J::ClearLoop: // Delete held + a pad of a loop's column: that loop cleared, at once
        look(now, [&](Context& c) {
            const unsigned l = column_of(u.index) % loop_tracks;
            looper_do(c, looper::Do::Clear, l);
            c.notice(ui::Icon::Trash, "L" + std::to_string(l + 1) + " cleared");
        });
        return true;
    case J::LoopPad: case J::LoopPadNow: {
        if (u.gesture != Gesture::Press) return true;
        const int pad = looper_mpc_pad(u.index);
        if (pad < 0) return true;
        mpc_pad(unsigned(pad), true, 100, now);
        sounding[size_t(u.index)] = int8_t(pad + 1);
        return true;
    }
    case J::MuteLoop:
        edit(now, [&](Context& c) {
            const unsigned l = u.control == Control::Pad ? column_of(u.index) % loop_tracks : c.ui.loop % loop_tracks; // a pad of its column, or the one in hand
            set_loop_mute(c, l, !c.project.loop_mix[l].mute);
        });
        return true;
    case J::SoloLoop:
        edit(now, [&](Context& c) { const unsigned l = column_of(u.index) % loop_tracks; set_loop_solo(c, l, !c.project.loop_mix[l].solo); });
        return true;
    case J::LoopRecord: tap_unshifted(int(B::WheelPush), now); return true;
    case J::LoopSheet: tap_unshifted(int(B::TopRight), now); return true;

    // ------------------------------------------------ Song: the bank's four lanes over eight bars
    case J::SongPick:
        look(now, [&](Context& c) {
            c.select_track(track_bank * 4 + row_from_top(u.index));
            c.ui.song_cursor = uint16_t(song_page * 8 + column_of(u.index));
        });
        return true;
    case J::SongBar:
        look(now, [&](Context& c) { c.ui.song_cursor = uint16_t((c.ui.song_cursor / 16) * 16 + unsigned(u.index) % 16); });
        return true;
    case J::SongDeleteClip: case J::SongMuteClip: case J::SongDelete:
        edit(now, [&](Context& c) {
            if (u.control == Control::Pad) {
                c.select_track(track_bank * 4 + row_from_top(u.index));
                c.ui.song_cursor = uint16_t(song_page * 8 + column_of(u.index));
            }
            auto& song = c.project.song;
            const int at = song.clip_at(c.ui.track, c.ui.song_cursor);
            if (at < 0) return;
            if (job == J::SongMuteClip) song.clips[unsigned(at)].muted = !song.clips[unsigned(at)].muted;
            else song.erase(unsigned(at));
            c.sync_song();
        });
        return true;
    case J::SongDuplicate: edit(now, [](Context& c) { song_copy(c); }); return true;
    case J::SongMarkerDelete: // Delete held + push: the marker under the cursor removed
        edit(now, [](Context& c) {
            auto& song = c.project.song;
            const int at = song.marker_at(c.ui.song_cursor);
            if (at < 0) { c.notice(ui::Icon::Ban, "No marker here"); return; }
            for (unsigned m = unsigned(at) + 1; m < song.marker_count; ++m) song.markers[m - 1] = song.markers[m];
            --song.marker_count;
            c.sync_song();
            c.notice(ui::Icon::Trash, "Marker removed");
        });
        return true;
    case J::SongLoopClip:
        edit(now, [](Context& c) {
            auto& song = c.project.song;
            const int at = song.clip_at(c.ui.track, c.ui.song_cursor);
            const bool same = at >= 0 && song.loop_start == song.clips[unsigned(at)].bar && song.loop_end == song.clips[unsigned(at)].end();
            if (at < 0 || same) song.loop_start = song.loop_end = 0;
            else { song.loop_start = song.clips[unsigned(at)].bar; song.loop_end = song.clips[unsigned(at)].end(); }
            c.sync_song();
        });
        return true;
    case J::SongLoopRange: // a step held + another: the brace over their bars
        edit(now, [&](Context& c) {
            if (u.held_step < 0) return;
            const unsigned base = (c.ui.song_cursor / 16) * 16;
            const unsigned a = base + unsigned(u.held_step) % 16, b = base + unsigned(u.index) % 16;
            c.project.song.loop_start = uint16_t(std::min(a, b));
            c.project.song.loop_end = uint16_t(std::max(a, b) + 1);
            c.sync_song();
        });
        return true;
    case J::SongPage: {
        const int way = u.control == Control::Left ? -1 : 1;
        song_page = unsigned(std::max(0, int(song_page) + way));
        look(now, [&](Context& c) { c.ui.song_cursor = uint16_t(song_page * 8 + c.ui.song_cursor % 8); });
        return true;
    }
    case J::SongMarkerJump: tap_unshifted(int(u.control == Control::Left ? B::Minus : B::Plus), now); return true;
    case J::SongExport: tap_unshifted(int(B::TopLeft), now); return true;
    case J::TakeJam: edit(now, [](Context& c) { c.ui.jam_pick = 0; c.take_jam(); }); return true;

    // ------------------------------------------------ PRINT
    case J::PrintPattern:
        look(now, [&](Context& c) {
            auto& sheet = c.ui.print_sheet;
            const unsigned p = (c.ui.pattern_bank / 2u * 2u * pattern_pads + logical_pad(uint8_t(u.index), pad_layout())) % pattern_count; // the bank of 32 in view
            if (sheet.printing) return;
            if (c.patterns.at[sheet.track % track_count][p].empty()) { c.notice(ui::Icon::Ban, "Clip " + pattern_name(p) + " empty"); return; }
            sheet.pick(p, !sheet.picked(p));
        });
        return true;
    case J::PrintTurn: print_choice = unsigned((int(print_choice) + (u.delta > 0 ? 1 : 4)) % 5); return true;
    case J::PrintPush:
        edit(now, [&](Context& c) {
            switch (print_choice) {
            case 0: c.print_sheet_go(); break;
            case 1: c.print_sheet_go(true); break;
            case 2: c.print_sheet_all(); break;
            case 3: c.ui.print_sheet.picks = {}; break;
            default: c.print_sheet_unfreeze(); break;
            }
        });
        return true;

    // ------------------------------------------------ levels on the Volume knob, a pad's solo, a pad's quantize
    case J::TrackLevel: // a track button held + the Volume knob: that track's level
        if (held_track < 0) return true;
        edit(now, [&](Context& c) {
            c.select_track(track_bank * 4 + unsigned(held_track));
            melodee::Binding b; b.kind = melodee::Binding::Kind::Level; b.max = 127; b.value = c.track().mix.level;
            c.apply(b, std::clamp(int(c.track().mix.level) + u.delta, 0, 127));
        });
        return true;
    case J::PadLevel: // a kit pad held + the Volume knob: its level (the pad pressed is the last pad)
        edit(now, [&](Context& c) {
            if (c.track().engine != EngineKind::Sampler) return;
            melodee::Binding b; b.kind = melodee::Binding::Kind::PadLevel; b.max = 127; b.value = c.pad().level;
            c.apply(b, std::clamp(int(c.pad().level) + u.delta, 0, 127));
        });
        return true;
    case J::SoloPad: // Shift + Mute held + a kit pad: every other pad with a sound muted; the same pad again, the kit back
        edit(now, [&](Context& c) {
            auto& t = c.track();
            const unsigned kit = view_kit_pad(t, c.ui, kit_pad(uint8_t(u.index)));
            if (!t.pads[kit].used()) return;
            bool alone = !t.pad_muted(kit);
            for (unsigned n = 0; n < sampler_pads && alone; ++n) if (n != kit && t.pads[n].used() && !t.pad_muted(n)) alone = false;
            for (unsigned n = 0; n < sampler_pads; ++n) if (t.pads[n].used()) set_pad_mute(c, c.ui.track, n, alone ? false : n != kit);
            soloed_pad[c.ui.track % track_count] = int16_t(alone ? 0 : kit + 1); // Shift + Mute's solos first (move_jobs.cpp)
            c.notice(ui::Icon::Speaker, alone ? "Solo off" : "Solo");
        });
        return true;
    case J::QuantizePad: // Shift + Step 16 held + a pad: Time Correct on that pad's notes
        edit(now, [&](Context& c) {
            auto& ui = c.ui;
            const auto keys = ui.tc_keys;
            const bool all = ui.tc_all;
            const auto& t = c.track();
            const unsigned kit = view_kit_pad(t, c.ui, kit_pad(uint8_t(u.index)));
            ui.tc_all = false; ui.tc_keys = {};
            ui.tc_toggle(sampler_first_note + kit);
            c.time_correct();
            ui.tc_keys = keys; ui.tc_all = all;
        });
        return true;
    case J::KnobFxTrack: // a step on Knob FX: that track's Knob FX on or off
        edit(now, [&](Context& c) {
            auto& k = c.project.knob_fx;
            const unsigned n = unsigned(u.index) % track_count;
            k.set_track(n, !k.track_on(n));
            c.send_knob_targets();
        });
        return true;

    // ------------------------------------------------ the rest
    case J::RecordPadUp: // a Sampling pad held past a tap: the take ends as it is let go
        if (!u.tap) look(now, [](Context& c) { if (c.ui.page == PageId::Record) c.send(Command {Command::Type::RecordStop}); });
        return true;
    case J::RemoveCut: { // Delete + a Chop pad: its slice's cut out, any of the 32 in view (the right bank's as chop_pad())
        const unsigned pad = kit_pad(uint8_t(u.index));
        bool there = true;
        look(now, [&](Context& c) {
            auto& ui = c.ui;
            const unsigned slice = ui.chop_slice / slice_page_pads * slice_page_pads + pad;
            if (slice >= ui.slices.count) { there = pad < 16; return; }
            if (slice_bank(slice) != slice_bank(ui.chop_slice)) ui.chop_slice = uint8_t(slice_bank(slice) * 16);
        });
        if (!there) return true;
        button(int(B::Erase), true, now); mpc_pad(pad % 16, true, 100, now); mpc_pad(pad % 16, false, 0, now); button(int(B::Erase), false, now);
        return true;
    }
    case J::DeleteFile: tap_unshifted(int(B::Erase), now); return true; // asks, as the MPC's Erase on Samples
    // ------------------------------------------------ Loop held: the clip's length, alone (its speed and transpose: Clip options)
    case J::HalfLength: edit(now, [](Context& c) { c.half_length(); }); return true;
    case J::DoubleLength: edit(now, [](Context& c) { c.double_length(); }); return true;
    case J::RepeatRate: // Shift + Step 11 held + the wheel: Repeat's rate and the arp's, one rate
        edit(now, [&](Context& c) {
            auto& t = c.track();
            const uint8_t rate = uint8_t(std::clamp(int(t.repeat_rate) + (u.delta > 0 ? 1 : u.delta < 0 ? -1 : 0), 0, int(arp_rates) - 1));
            t.repeat_rate = t.arp_rate = rate;
            c.send({Command::Type::Repeat, c.ui.track, 0, 2, int16_t(rate)});
            c.send({Command::Type::Arp, c.ui.track, 0, 2, int16_t(rate)});
            c.dirty = true;
            c.notice(ui::Icon::Clock, std::string("Rate ") + arp_rate_name(rate));
        });
        return true;
    case J::LoopLength: case J::LoopLengthFine:
        look(now, [&](Context& c) { // a turn's detents one undo step, as K1's LENGTH
            c.touch_gesture(melodee::Binding {melodee::Binding::Kind::PatternLength});
            auto& p = c.pattern();
            const int unit = job == J::LoopLength ? int(c.project.bar_ticks()) : int(p.q());
            const int length = std::clamp(int(p.length) + u.delta * unit, unit, int(c.project.max_length()));
            c.set_length(uint32_t(length));
        });
        return true;
    default: return false;
    }
    (void)w;
}

} // namespace melodee::move
