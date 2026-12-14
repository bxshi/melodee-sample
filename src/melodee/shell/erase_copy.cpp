// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/erase_copy.h"
#include "melodee/shell/motion_points.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/engine/engine_host.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/context.h"
#include "melodee/shell/mod_jobs.h"
#include "melodee/shell/motion_cursor.h"
#include "melodee/shell/note_copy.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/record_place.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/step_lane.h"
#include "melodee/shell/track_copy.h"
#include "melodee/model/scene_links.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <string>

namespace melodee {

namespace {
std::string step_name(unsigned s) { return "Step " + std::to_string(s + 1); }
bool key_has_events(const Pattern& p, int key) {
    return std::any_of(p.events.begin(), p.events.end(), [&](const Event& e) { return e.key == key; });
}

// Step Edit in STEPS mode: the caret's step (on a kit, the last pad's lane).
bool erase_step(Context& c) {
    auto& ui = c.ui;
    if (ui.sheet_open) return false;
    auto& p = c.pattern();
    unsigned st = edit_caret(ui, p); // a spare step (shell/spare_bar.h) is empty
    int lane = steps_lane(c.track());
    if (in_spare(ui, p) || !step_has_notes(p, st, lane)) { c.notice(ui::Icon::Ban, step_name(st) + " empty"); return true; }
    const std::string what = "Erase " + step_name(st);
    c.edit_pattern(ui.track, c.track().pattern, what.c_str(), [&] {
        if (lane < 0) c.set_step(ui.track, st, Step {});
        else if (clear_lane(c.pattern(), st, lane)) c.sync_pattern(ui.track, c.track().pattern);
    });
    c.notice(ui::Icon::Trash, step_name(st));
    return true;
}

// Chop: the slice in hand joins its neighbour, as Erase + its pad (Context::chop_erase); a new chop leaves its cut out.
bool erase_slice(Context& c) {
    if (!c.ui.slices.count) return false;
    if (c.ui.slices.count == 1) return true; // one slice: nothing to join
    const unsigned slice = c.ui.chop_slice;
    c.chop_change(slice ? slice - 1 : 0, [&c, slice] { c.chop_erase(slice); }); // slice hits from there on: said or asked first (issue 24, chop_change)
    return true;
}
} // namespace

void ask_clear_track(Context& c) {
    const unsigned t = c.ui.track % track_count;
    if (c.ui.recording) c.notice(ui::Icon::Ban, "Not in take");
    else if (!track_clearable(c.project.tracks[t], c.patterns.at[t])) c.notice(ui::Icon::Ban, "Track " + std::to_string(t + 1) + " empty");
    else ask(c, UiState::Ask::ClearTrack, int(t));
}

bool erase_tap(Context& c) {
    auto& ui = c.ui;
    if (ui.ask != UiState::Ask::None || ui.name.open() || ui.exit_open || ui.seq_held || ui.pad_bank || ui.mute_mode()) return false;
    if (c.plugin_screen_key(ScreenKey::Erase)) return true; // a plug-in's own page that takes Erase (sample_screen.h)
    unsigned t = ui.track % track_count;
    switch (ui.page) {
    case PageId::Roll: return !ui.sheet_open && roll_erase(c);
    case PageId::StepEdit:
        if (ui.step_pads()) return erase_step(c); // the pads on the steps: the caret's step, as Steps had it
        if (selected_event(c.pattern(), ui) < 0) return false;
        erase_event(c);
        return true;
    case PageId::Patterns: {
        if (ui.patterns_cards == 1) { // SCENE: the sequence in hand (one undo)
            c.clear_scene(c.project.scene % pattern_count);
            return true;
        }
        unsigned n = c.track().pattern % pattern_count;
        if (c.patterns.at[t][n].empty()) c.notice(ui::Icon::Ban, pattern_name(n) + " empty");
        else ask(c, UiState::Ask::ClearPattern, int(n));
        return true;
    }
    case PageId::Scenes: c.clear_scene(c.project.scene % pattern_count); return true; // the sequence in hand (one undo)
    case PageId::Mixer: return mixer_fx_lit(ui) && chain_erase(c); // its FX block: the lit effect out
    case PageId::Stage: return fx_door_chain(c.project, ui) >= 0 ? chain_erase(c) : note_fx_erase(c); // its FX and its MIDI FX: the effect in hand out ((b) step 6)
    case PageId::Looper: {
        unsigned loop = ui.loop % loop_tracks;
        if (c.host.looper().view(loop).state == Looper::State::Empty) c.notice(ui::Icon::Ban, "L" + std::to_string(loop + 1) + " empty");
        else ask(c, UiState::Ask::ClearLoop, int(loop));
        return true;
    }
    case PageId::Rack: case PageId::Bus: case PageId::Master: case PageId::PadFx: return chain_erase(c);
    case PageId::Chop: return erase_slice(c);
    case PageId::LayersPage: c.layer_clear(); return true;
    case PageId::ModPage: mod_remove(c); return true;
    case PageId::Motion: return motion_point_erase(c); // the point under the cursor (shell/motion_cursor.h), drawing or not
    case PageId::Project: return project_erase(c);
    case PageId::Samples: // the trim sheet up: both its ends back; else the file goes from the card
        if (c.ui.browse.up()) { c.browse_erase(-1); return true; }
        return samples_erase(c);
    case PageId::Plugins: return plugins_erase(c);
    default: return false;
    }
}

void copy_off_notice(Context& c) {
    if (c.ui.moving) c.notice(ui::Icon::Swap, "Move off");
    else c.notice(ui::Icon::Copy, "Copy off");
}

void copy_press(Context& c, bool kit_pads, bool key_pads) {
    auto& ui = c.ui;
    auto arm = [&](UiState::Copying kind) { ui.stop_copying(); ui.copying = kind; ui.copy_from = -1; };
    if (ui.page == PageId::Roll && roll_selected(ui, c.track().pattern)) { // Roll's marked notes: Push pastes them at the cursor
        arm(UiState::Copying::Notes);
        ui.sheet_open = false;
        c.notice(ui::Icon::Push, "Pastes at cursor");
        return;
    }
    switch (copy_here(c.project, ui, kit_pads, key_pads)) {
    case CopyHere::Tracks: start_track_pick(ui, false); return;
    case CopyHere::Patterns: arm(UiState::Copying::Patterns); return;
    case CopyHere::Pads: arm(UiState::Copying::Pads); return;
    case CopyHere::Keys: arm(UiState::Copying::Keys); ui.sheet_open = false; return;
    case CopyHere::Steps: arm(UiState::Copying::Steps); ui.sheet_open = false; return;
    case CopyHere::Scenes: arm(UiState::Copying::Scenes); return;
    case CopyHere::Clip: song_copy(c); return;
    case CopyHere::Bars: song_copy_bars(c); return; // issue 60: in hand, Push places them
    case CopyHere::Project: if (!project_copy(c)) c.notice(ui::Icon::Ban, "Projects only"); return; // the cursor on a project
    case CopyHere::Effect: if (!note_fx_copy(c)) chain_copy(c); return;
    case CopyHere::Slice: c.extract_slice(); return;
    case CopyHere::None: break;
    }
    c.notice(ui::Icon::Ban, "Nothing to copy");
}

void key_copy_pad(Context& c, unsigned pad) {
    auto& ui = c.ui;
    const auto& t = c.track();
    int key = pad_key(c.project, t, pad);
    if (key < 0) return;
    if (ui.copy_from < 0) { // first the key to copy
        if (!key_has_events(c.pattern(), key)) { c.notice(ui::Icon::Ban, "No " + key_label(t, key) + " notes"); return; }
        ui.copy_from = int16_t(key);
        return;
    }
    int from = ui.copy_from;
    if (from == key) return; // then where its notes go
    const std::string what = key_label(t, from) + " to " + key_label(t, key); // "A01 to A02"
    bool all = true;
    c.edit_pattern(ui.track, t.pattern, ("Copy to " + key_label(t, key)).c_str(), [&] { // the History's row and Undo's notice
        all = copy_key_events(c.pattern(), from, key);
        c.sync_pattern(ui.track, c.track().pattern);
    });
    if (all) c.notice(ui::Icon::Copy, what);
    else c.notice(ui::Icon::Pattern, "Clip full");
    ui.stop_copying();
}

void step_copy_pad(Context& c, unsigned pad) {
    auto& ui = c.ui;
    auto& p = c.pattern();
    unsigned st = unsigned(ui.steps_bar) * bar_steps + pad % 16;
    if (st >= p.steps()) return;
    int lane = steps_lane(c.track());
    if (ui.copy_from < 0) { // first the step to copy
        if (!step_has_notes(p, st, lane)) { c.notice(ui::Icon::Ban, step_name(st) + " empty"); return; }
        ui.copy_from = int16_t(st);
        ui.step_cursor = int16_t(st);
        return;
    }
    unsigned from = unsigned(ui.copy_from);
    if (from == st) return; // then where
    const std::string what = "To step " + std::to_string(st + 1); // the History's row and Undo's notice: three words at most
    bool all = true;
    c.edit_pattern(ui.track, c.track().pattern, what.c_str(), [&] {
        all = copy_step_notes(c.pattern(), from, st, lane);
        c.sync_pattern(ui.track, c.track().pattern);
    });
    ui.step_cursor = int16_t(st);
    if (all) c.notice(ui::Icon::Copy, "To step " + std::to_string(st + 1)); // the step copied was picked first
    else c.notice(ui::Icon::Pattern, "Clip full");
    ui.stop_copying();
}

void scene_copy_pad(Context& c, unsigned pad) {
    auto& ui = c.ui;
    const unsigned n = ui.pad_pattern(pad); // in the bank in view: Pad Bank between the two takes it to another
    if (ui.copy_from < 0) { // first the sequence to copy
        if (c.project.scenes[n].plain() && !scene_kept(c.project, n)) { c.notice(ui::Icon::Ban, "Scene " + std::to_string(n + 1) + " empty"); return; }
        ui.copy_from = int16_t(n);
        return;
    }
    if (unsigned(ui.copy_from) == n) return; // then where
    c.copy_scene(unsigned(ui.copy_from), n);
    ui.stop_copying();
}

bool erase_selected_pad(Context& c) {
    const auto& t = c.track();
    if (t.engine != EngineKind::Sampler || !t.used()) { c.notice(ui::Icon::Ban, "Kit tracks only"); return false; }
    unsigned kit = (t.levels ? t.levels_pad : t.last_pad) % sampler_pads;
    int key = int(sampler_first_note + kit);
    if (!key_has_events(c.pattern(), key)) { c.notice(ui::Icon::Ban, "No " + key_label(t, key) + " events", "No events in this pad"); return false; }
    ask(c, UiState::Ask::EraseKeyEvents, key);
    return true;
}

// Erase + kit pad while playing. Its notes go from where the press was heard on, as the playhead passes them, a
// little ahead of it (live_erase_tick) so a note the frame would reach is not heard. Let go of either, it stops.
void Context::live_erase_press(unsigned pad, unsigned kit) {
    pad %= 16;
    live_motion_erase_cancel(); // on Motion, Erase was held for this pad's notes, not for the lane in hand's points
    const unsigned t = ui.track % track_count, p = track().pattern % pattern_count;
    if ((live_erase.pads || live_erase.motion >= 0) && (live_erase.track != t || live_erase.pattern != p)) live_erase_end();
    if (!live_erase.pads && live_erase.motion < 0) { // a pass going on (Motion's lane) keeps its edit: one undo for both
        live_erase = {};
        live_erase.track = uint8_t(t); live_erase.pattern = uint8_t(p);
        if (!in_take(t, p)) live_erase.edit = std::make_unique<Edit>(begin_edit("Erase notes", t, int(p), false));
        int position = 0;
        uint32_t ticks = 0;
        if (!host.heard_place(t, hit_ns, position, ticks)) position = host.position_of(t);
        live_erase.from = position < 0 ? -1 : int(wrap_tick(position, patterns.at[t][p].length));
    }
    live_erase.pads = uint16_t(live_erase.pads | 1u << pad);
    live_erase.keys[pad] = int16_t(sampler_first_note + kit % sampler_pads);
    char label[4];
    pad_label(kit % sampler_pads, label);
    notice(ui::Icon::Trash, std::string(label) + " notes");
    live_erase_tick();
}

// Erase down on Motion while playing: the lane in hand's points go from where the press was heard on, as the playhead
// passes them (Motion pick 2026-11-29, as held pads' notes go). Let go, it stops: one undo.
bool Context::live_motion_erase_press() {
    if (!host.playing()) return false;
    const int lane = motion_hand_lane(project, ui, pattern());
    if (lane < 0) return false;
    const unsigned t = ui.track % track_count, p = track().pattern % pattern_count;
    if (live_erase.pads || live_erase.motion >= 0) live_erase_end();
    live_erase = {};
    live_erase.track = uint8_t(t); live_erase.pattern = uint8_t(p);
    live_erase.motion = lane;
    if (!in_take(t, p)) live_erase.edit = std::make_unique<Edit>(begin_edit("Erase motion", t, int(p), false));
    const int position = host.position_of(t);
    live_erase.from = position < 0 ? -1 : int(wrap_tick(position, patterns.at[t][p].length));
    ui.motion_erase_from = live_erase.from;
    notice(ui::Icon::Trash, notice_name(lane_name(track(), lane, &project)));
    live_erase_tick();
    return true;
}

// Erase held for Erase + K, not for a pass: what the pass took of the lane in hand so far goes back (outside a take,
// where the edit still holds the pattern as it was), and the pass ends with nothing kept of it.
void Context::live_motion_erase_cancel() {
    auto& le = live_erase;
    if (le.motion < 0) return;
    if (le.edit && le.edit->pattern_before) {
        auto& p = patterns.at[le.track][le.pattern];
        const unsigned param = lane_param(le.motion), pad = lane_pad(le.motion) % sampler_pads;
        p.clear_lane(param, pad);
        for (const auto& m : le.edit->pattern_before->motion)
            if (m.on(param, pad)) p.write_motion(m);
        sync_pattern(le.track, le.pattern);
    }
    le.motion = -1;
    ui.motion_erase_from = -1;
    if (!le.pads) le = {};
}

void Context::live_erase_release(unsigned pad) {
    if (!(live_erase.pads & 1u << (pad % 16))) return;
    live_erase.pads = uint16_t(live_erase.pads & ~(1u << (pad % 16)));
    if (!live_erase.pads && live_erase.motion < 0) live_erase_end();
}

void Context::live_erase_end() {
    auto edit = std::move(live_erase.edit);
    live_erase.pads = 0;
    live_erase.motion = -1;
    ui.motion_erase_from = -1;
    if (edit) commit_edit(std::move(*edit));
    else if (live_erase.found) dirty = true; // part of the take
}

void Context::live_erase_tick() {
    auto& le = live_erase;
    if (!le.pads && le.motion < 0) return;
    if (!ui.erase || !host.playing() || ui.track % track_count != le.track || track().pattern % pattern_count != le.pattern) {
        live_erase_end();
        return;
    }
    auto& p = patterns.at[le.track][le.pattern];
    const int now = host.position_of(le.track);
    if (now < 0 || p.length == 0) return;
    // A little past the playhead: what the audio thread reaches before the next frame looks again (40 ms).
    const Speed sp = speed_of(track().speed);
    const uint64_t ahead = std::max<uint64_t>(2, (uint64_t(tempo_now()) * ticks_per_quarter * sp.num * 4 + 60000u * sp.den - 1) / (60000u * sp.den));
    const uint32_t to = wrap_tick(int(uint64_t(now) + ahead), p.length);
    const uint32_t from = le.from < 0 ? uint32_t(now) % p.length : uint32_t(le.from);
    le.from = int(to);
    if (from == to) return;
    auto passed = [&](uint32_t tick) { return from < to ? tick >= from && tick < to : tick >= from || tick < to; };
    auto held = [&](int key) {
        for (unsigned n = 0; n < 16; ++n)
            if (le.pads & 1u << n && le.keys[n] == key) return true;
        return false;
    };
    auto before = p.events.size();
    p.events.erase(std::remove_if(p.events.begin(), p.events.end(), [&](const Event& e) { return held(e.key) && passed(e.tick); }), p.events.end());
    bool gone = p.events.size() != before;
    if (le.motion >= 0) { // Motion's lane in hand: its points (locks too) where the playhead passed
        const unsigned param = lane_param(le.motion), pad = lane_pad(le.motion) % sampler_pads;
        const auto points = p.motion.size();
        p.motion.erase(std::remove_if(p.motion.begin(), p.motion.end(), [&](const MotionPoint& m) { return m.on(param, pad) && passed(m.tick); }), p.motion.end());
        gone = gone || p.motion.size() != points;
    }
    if (!gone) return;
    le.found = true;
    sync_pattern(le.track, le.pattern);
}

void key_erase_pad(Context& c, unsigned pad) {
    const auto& t = c.track();
    int key = pad_key(c.project, t, pad);
    if (key < 0) return;
    if (!key_has_events(c.pattern(), key)) { c.notice(ui::Icon::Ban, "No " + key_label(t, key) + " notes"); return; }
    ask(c, UiState::Ask::EraseKeyEvents, key);
}

} // namespace melodee
