// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A device's options over the page (shell/options_sheet.h).
#include "melodee/shell/options_sheet.h"
#include "melodee/engine/punch.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/bar_jobs.h"
#include "melodee/shell/context.h"
#include "melodee/shell/device_view.h"
#include "melodee/shell/erase_copy.h"
#include "melodee/shell/page_stack.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/shell/sample_mode.h"
#include "melodee/shell/sequences.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/track_colours.h"
#include <algorithm>
#include <cstdio>

namespace melodee {

namespace {
using O = UiState::Options;
using J = OptionJob;

DeviceItem item_in_focus(const Project& project, const UiState& ui) {
    const auto items = device_items(project, ui);
    return items.empty() ? DeviceItem {} : items[std::min<size_t>(ui.device_focus, items.size() - 1)];
}

const char* loop_name_of(LoopWay way) {
    switch (way) {
    case LoopWay::On: return "ON";
    case LoopWay::PingPong: return "PING-PONG";
    case LoopWay::Quantum: return "QUANTUM";
    default: return "OFF";
    }
}

bool clip_editor(PageId page) { return page == PageId::StepEdit || page == PageId::Roll || page == PageId::Motion || page == PageId::ModPage; }

void close(UiState& ui) {
    ui.options = O::None;
    ui.options_row = 0;
    ui.options_turning = false;
    ui.options_by = 0;
}

void star(Context& c) { // the file under the cursor starred, or no longer (the Samples page's Shift + B3)
    if (!c.library) return;
    const auto files = c.library->files();
    const auto at = c.ui.files_cursor;
    const bool file = at < files.size() && !files[at].folder && !files[at].list && !files[at].expansion && !part_of_file(files[at].path);
    if (file) c.library->star(files[at].path);
    else c.notice(ui::Icon::Ban, "Files only");
}

// A setting of the last pad's, one undo step on any page.
template <class Change> void pad_setting(Context& c, Change&& change) {
    c.touch_gesture(Binding {Binding::Kind::PadLoop});
    change();
    c.close_gesture();
}

void open_editor(Context& c, PageId page) {
    if (page == PageId::StepEdit && c.ui.page == PageId::Roll) roll_select(c.pattern(), c.ui, roll_lane(c.track())); // the note in focus is the event chosen
    if (c.ui.page != page) c.open(page);
}

void pick_track(Context& c, bool move) { // the sixteen tracks, for where it goes (melodee/move/)
    c.ui.track_pick_from = int8_t(c.ui.options_track);
    c.ui.track_pick_move = move;
    c.ui.tracks_shown = UiState::TracksShown::Latched;
    const std::string from = std::to_string(c.ui.options_track + 1);
    if (move) c.notice(ui::Icon::Swap, "Move T" + from + " to");
    else c.notice(ui::Icon::Copy, "Copy T" + from + " to");
}
} // namespace

const char* options_title(O which) {
    switch (which) {
    case O::Browser: return "Options";
    case O::Punch: return "Pad FX settings";
    case O::Slice: return "Slice";
    case O::Sample: return "Pad options";
    case O::Device: return "Device";
    case O::KnobFx: return "Knob FX options";
    case O::MixPages: return "Effects to play";
    case O::Track: return "Track options";
    case O::Clip: return "Clip options";
    case O::Song: return "Song options";
    case O::None: break;
    }
    return "";
}

OptionRows option_rows(const Project& project, const UiState& ui, const Pattern* pattern) {
    OptionRows out;
    auto add = [&](J job, const std::string& name, const std::string& value = {}) {
        if (out.count >= options_most) return;
        out.jobs[out.count] = job;
        out.value_at[out.count] = value.empty() ? 0 : uint8_t(name.size() + 1);
        out.names[out.count++] = value.empty() ? name : name + " " + value;
    };
    const auto& track = project.tracks[ui.track % track_count];
    switch (ui.options) {
    case O::Browser: // STAR / UNSTAR on Samples only (its files the cursor's)
        if (ui.page == PageId::Samples) add(J::Star, "STAR / UNSTAR");
        add(J::SaveSample, "SAVE SAMPLE"); add(J::SaveBank, "SAVE BANK"); add(J::SaveKit, "SAVE KIT");
        break;
    case O::Punch:
        add(J::Latch, "LATCH");
        add(J::Target, "TO", project.punch_target ? "TRACK" : "MASTER");
        add(J::Quantize, "QUANTIZE", project.punch_quantize ? "ON" : "OFF");
        add(J::Snap, "SNAP", punch_snaps[project.punch_snap % punch_snap_count]);
        add(J::Tail, "TAIL", punch_tails[project.punch_tail % 3]);
        break;
    case O::Slice: add(J::Extract, "EXTRACT"); add(J::Split, "SPLIT"); add(J::Merge, "MERGE"); add(J::RemoveCuts, "REMOVE ALL CUTS"); break;
    case O::Sample: {
        const auto& pad = track.pads[track.last_pad % sampler_pads];
        add(J::Chop, "CHOP"); add(J::Reverse, "REVERSE");
        add(J::Loop, "LOOP", loop_name_of(pad.loop_way()));
        add(J::LoopLock, "LOOP LOCK", pad.loop_lock ? "ON" : "OFF");
        add(J::PlayMode, "PLAY", pad.play == PadPlay::OneShot ? "ONE SHOT" : "NOTE ON");
        add(J::Trim, "TRIM"); add(J::Normalize, "NORMALIZE"); add(J::SaveSample, "SAVE");
        break;
    }
    case O::Device: {
        const DeviceItem item = item_in_focus(project, ui);
        using K = DeviceItem::Kind;
        if (item.plus) { add(J::AddEffect, "ADD EFFECT"); break; }
        if (item.kind == K::Arp || item.kind == K::Chord) {
            const bool on = item.kind == K::Arp ? track.arp : track.chord;
            add(J::Bypass, item.kind == K::Arp ? "ARP" : "CHORD", on ? "ON" : "OFF");
            break;
        }
        const bool effect = item.kind == K::TrackFx || item.kind == K::PadFx;
        const bool swaps = effect ? item.kind == K::TrackFx && track.fx.slots[item.slot % max_slots].kind == plugin_effect_kind
                                  : track.engine != EngineKind::Audio;
        if (swaps) add(J::Swap, "SWAP");
        if (effect || track.engine == EngineKind::Plugin) add(J::Bypass, "BYPASS");
        add(J::Remove, "REMOVE");
        break;
    }
    case O::KnobFx: add(J::AllTracks, track.engine == EngineKind::Sampler ? "ALL PADS / TRACKS" : "ALL TRACKS"); add(J::KnobBypass, "BYPASS"); break;
    case O::MixPages: add(J::KnobFx, "KNOB FX"); add(J::PadFx, "PAD FX"); add(J::FlexBeat, "FLEX BEAT"); break;
    case O::Track:
        add(J::Colour, "COLOUR"); add(J::Name, "NAME"); add(J::CopyTrack, "COPY"); add(J::MoveTrack, "MOVE");
        add(J::Print, "PRINT"); add(J::ClearTrack, "CLEAR");
        break;
    case O::Clip: {
        add(J::StepEdit, "STEP EDIT"); add(J::Roll, "ROLL"); add(J::Motion, "MOTION"); add(J::Mod, "MOD");
        add(J::HalfSpeed, "HALF SPEED"); add(J::DoubleSpeed, "DOUBLE SPEED");
        add(J::Transpose, "TRANSPOSE", ui.options_by ? (ui.options_by > 0 ? "+" : "") + std::to_string(int(ui.options_by)) : std::string());
        std::string bars;
        if (pattern) {
            const double n = double(pattern->length) / double(std::max(1u, unsigned(project.bar_ticks())));
            char text[16];
            std::snprintf(text, sizeof text, n == double(int(n)) ? "%.0f" : "%.2f", n);
            bars = std::string(text) + (n == 1.0 ? " BAR" : " BARS");
        }
        add(J::Length, "LENGTH", bars);
        if (sequences_on(ui)) add(J::Scenes, "SCENES"); // and each clip's follow action
        break;
    }
    case O::Song: {
        const int at = project.song.marker_at(ui.song_cursor);
        add(J::Marker, "MARKER", at >= 0 ? std::string(project.song.markers[size_t(at)].name) : std::string());
        add(J::CopyPart, "COPY PART"); add(J::MoveClip, "MOVE CLIP");
        add(J::InsertScene, "INSERT SCENE", std::to_string(unsigned(project.scene) % pattern_count + 1));
        break;
    }
    case O::None: break;
    }
    return out;
}

void options_open(Context& c, O which) {
    close(c.ui);
    c.ui.options = which;
    c.ui.options_page = c.ui.page;
    c.ui.options_on = uint8_t(c.ui.track);
}

void options_follow(Context& c) {
    if (c.ui.options != O::None && (c.ui.page != c.ui.options_page || c.ui.track != c.ui.options_on)) close(c.ui);
}

void options_open_here(Context& c) {
    auto& ui = c.ui;
    const auto& t = c.track();
    if (clip_editor(ui.page)) { options_open(c, O::Clip); return; }
    if (!t.used()) return;
    const DeviceItem item = item_in_focus(c.project, ui);
    using K = DeviceItem::Kind;
    if (t.engine == EngineKind::Sampler) {
        // An effect of the kit's only while its page is in view: the pages turned since, the pad is what is chosen.
        const bool fx = item.kind == K::PadFx ? ui.page == PageId::PadFx
                      : item.kind == K::TrackFx && ui.page == PageId::Stage && stage_page_now(ui, t, stage_skip(c.project, ui, t)).kind == StageKind::Fx;
        options_open(c, fx ? O::Device : O::Sample);
        return;
    }
    if (item.kind == K::Track) { // the track's own item: its sound
        const auto items = device_items(c.project, ui);
        for (size_t n = 0; n < items.size(); ++n) if (items[n].kind == K::Sound) ui.device_focus = uint8_t(n);
    }
    options_open(c, O::Device);
}

void options_open_track(Context& c, unsigned track) {
    track %= track_count;
    if (!c.project.tracks[track].used()) { c.notice(ui::Icon::Ban, "Track " + std::to_string(track + 1) + " empty"); return; }
    options_open(c, O::Track);
    c.ui.options_track = uint8_t(track);
}

void options_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    const auto rows = option_rows(c.project, ui);
    if (!rows.count || !delta) return;
    if (ui.options_turning) { // a turn's detents one undo step
        const bool transpose = rows.jobs[ui.options_row % options_most] == J::Transpose;
        if (transpose) {
            const int to = std::clamp(int(ui.options_by) + delta, -48, 48), by = to - int(ui.options_by);
            if (!by || c.pattern().events.empty()) return;
            c.touch_scope(pattern_scope(c.project, ui), 0x7A4E5905u);
            pattern_transpose(c, by);
            ui.options_by = int8_t(to);
        } else {
            c.touch_gesture(Binding {Binding::Kind::PatternLength});
            const int bar = int(c.project.bar_ticks());
            c.set_length(uint32_t(std::clamp(int(c.pattern().length) + delta * bar, bar, int(c.project.max_length()))));
        }
        return;
    }
    ui.options_row = uint8_t(std::clamp(int(ui.options_row) + delta, 0, int(rows.count) - 1));
}

void options_push(Context& c) {
    auto& ui = c.ui;
    const auto rows = option_rows(c.project, ui);
    if (ui.options_row >= rows.count) return;
    const J job = rows.jobs[ui.options_row];
    const unsigned track = ui.options_track % track_count;
    using K = Binding::Kind;
    switch (job) { // settings: each push the next value, the sheet stays
    case J::Target: c.set_punch_target(c.project.punch_target ? 0 : 1); return;
    case J::Quantize: c.toggle_punch_quantize(); return;
    case J::Snap: c.apply(Binding {K::PunchSnap, 0, 0, int(punch_snap_count) - 1, c.project.punch_snap}, (c.project.punch_snap + 1) % int(punch_snap_count)); return;
    case J::Tail: c.apply(Binding {K::PunchTail, 0, 0, 2, c.project.punch_tail}, (c.project.punch_tail + 1) % 3); return;
    case J::Loop: pad_setting(c, [&] { c.toggle_loop(); }); return;
    case J::LoopLock: pad_setting(c, [&] { c.toggle_loop_lock(); }); return;
    case J::PlayMode: pad_setting(c, [&] { c.toggle_note_on(); }); return;
    case J::HalfSpeed: c.half_speed(true); return;
    case J::DoubleSpeed: c.double_speed(true); return;
    case J::Transpose: case J::Length: // the wheel turns it until it is pushed again
        ui.options_turning = !ui.options_turning;
        if (!ui.options_turning) c.close_gesture();
        return;
    case J::Marker: {
        auto step = c.scope_edit({UndoScope::Kind::Song, uint8_t(ui.track % track_count), 0}, "Song");
        c.project.song.step_marker(ui.song_cursor);
        c.sync_song();
        if (step && c.finish_scope(*step)) { c.edits.push(std::move(*step)); c.dirty = true; }
        return;
    }
    default: break;
    }
    close(ui);
    switch (job) {
    case J::Star: star(c); break;
    case J::SaveSample: c.save_sample(); break;
    case J::SaveBank: c.save_bank(); break;
    case J::SaveKit: c.save_kit(); break;
    case J::Latch: c.latch_punch(); break;
    case J::Extract: c.extract_slice(); break;
    case J::Split: chop_split(c); break;
    case J::Merge: chop_merge(c); break;
    case J::RemoveCuts: c.chop_clear(); break;
    case J::Chop: if (ui.page != PageId::Chop) { const bool shift = ui.shift; ui.shift = false; chop_button(c); ui.shift = shift; } break; // as its key opens it
    case J::Reverse: pad_setting(c, [&] { c.toggle_reverse(); }); break;
    case J::Trim: c.trim_sample(); break;
    case J::Normalize: c.normalize(); break;
    case J::Swap: device_swap(c); break;
    case J::Bypass: device_bypass(c); break;
    case J::Remove: device_remove(c); break;
    case J::AddEffect: device_push(c); break;
    case J::AllTracks: c.knob_fx_all(); break;
    case J::KnobBypass: c.knob_fx_bypass(); break;
    case J::KnobFx: if (c.project.knob_fx.on) c.open(PageId::KnobFx); else c.knob_fx_button(); break; // on already: its page
    case J::PadFx: c.open(PageId::Punch); break;
    case J::FlexBeat: c.open(PageId::FlexBeat); break;
    case J::Colour: track_colour_open(c, track); break;
    case J::Name: c.name_track(track); break;
    case J::CopyTrack: pick_track(c, false); break;
    case J::MoveTrack: pick_track(c, true); break;
    case J::Print: c.select_track(track); c.open_print_sheet(); break;
    case J::ClearTrack: c.select_track(track); ask_clear_track(c); break;
    case J::StepEdit: open_editor(c, PageId::StepEdit); break;
    case J::Roll: open_editor(c, PageId::Roll); break;
    case J::Motion: open_editor(c, PageId::Motion); break;
    case J::Mod: open_editor(c, PageId::ModPage); break;
    case J::Scenes: open_editor(c, PageId::Scenes); break;
    case J::CopyPart: song_copy_part(c); break;
    case J::MoveClip: song_move_clip(c); break;
    case J::InsertScene: song_insert_sequence(c, unsigned(c.project.scene) % pattern_count); break;
    default: break;
    }
}

bool options_button(Context& c, SurfaceButton b) {
    using B = SurfaceButton;
    auto& ui = c.ui;
    if (ui.options == O::None) return false;
    switch (b) {
    case B::TopLeft: close(ui); return true; // BACK
    case B::TopMiddle: return true;
    case B::TopRight: options_push(c); return true;
    case B::Minus: options_wheel(c, -1); return true;
    case B::Plus: options_wheel(c, 1); return true;
    case B::Play: case B::Stop: case B::Shift: case B::WheelPush: return false; // Push acts as it is let go
    default: close(ui); return false;
    }
}

} // namespace melodee
