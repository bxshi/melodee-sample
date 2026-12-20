// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/seq_layer.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/context.h"
#include "melodee/shell/features.h"
#include "melodee/shell/page_stack.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/sequences.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <string>

namespace melodee {
namespace {
using B = SurfaceButton;

// The pattern the selected track plays now (stopped: the one that will play).
unsigned playing_pattern(Context& c) {
    unsigned t = c.ui.track % track_count;
    return c.host.playing() ? unsigned(c.host.pattern_of(t)) % pattern_count : c.track().pattern % pattern_count;
}

// That pattern of the selected track, on its bar while playing (`at`: Launch, or a new take's next bar). An empty one
// starts as long as the one playing, so a new idea fits what is there (Free while that one is: shell/free_length.h).
// One with Free picked by hand keeps it.
void launch_one(Context& c, unsigned pattern, LaunchAt at) {
    unsigned t = c.ui.track % track_count, now = playing_pattern(c);
    pattern %= pattern_count;
    auto& target = c.patterns.at[t][pattern];
    const auto& playing = c.patterns.at[t][now];
    uint32_t length = playing.length;
    bool free_now = playing.is_free();
    if (target.empty() && !target.grows_alone() && pattern != now && length && (target.length != length || target.free != free_now || playing.grows_alone())) {
        target.length = length;
        target.free = free_now;
        target.free_alone = playing.grows_alone();
        c.sync_pattern(t, pattern);
    }
    const bool first = c.pick(t, pattern, at); // kept in the sequence in hand (model/scene_links.h)
    c.ui.pattern_bank = uint8_t(pattern / pattern_pads); // its bank in view (−/+ cross from one to the next)
    // "B5", "B5 new", or "Scene 3 kept" when the sequence in hand kept nothing before; the clock while it waits for its
    // bar (N9-A).
    const ui::Icon glyph = c.host.playing() && pattern != now ? ui::Icon::Clock : ui::Icon::Pattern;
    c.notice(glyph, first ? "Scene " + std::to_string(c.project.scene % pattern_count + 1) + " kept"
                          : pattern_name(pattern) + (target.empty() ? " new" : ""));
}
void launch_one(Context& c, unsigned pattern) { launch_one(c, pattern, c.hand_launch(false)); }

// Shift + pad (Seq + pad with Settings > SEQ > Seq + pad on Sequences): that sequence on every used track (shell/sequences.h), its tempo with it.
void launch_column(Context& c, unsigned pattern) { c.launch_scene(pattern); }

// Seq Record held with Seq: the next empty pattern, armed (recording at once while playing). It starts on the next bar
// whatever Launch says, as an edit's launch does (shell/launch_at.cpp); notes played before it land in its last bar
// (Context::record).
void new_take(Context& c) {
    if (!c.ui.recording && c.frozen_edit(c.ui.track)) return; // as Seq Record asks
    unsigned t = c.ui.track % track_count;
    int empty = -1;
    for (unsigned n = 0; n < pattern_count && empty < 0; ++n)
        if (c.patterns.at[t][n].empty()) empty = int(n);
    if (empty < 0) { c.notice(ui::Icon::Ban, "No empty clip"); return; }
    launch_one(c, unsigned(empty), LaunchAt::NextBar);
    if (c.ui.recording) return;
    if (c.host.playing()) c.seq_record();
    else c.ui.rec_armed = true;
    c.notice(ui::Icon::Rec, "New take " + pattern_name(unsigned(empty)));
}

// Shift + Seq: Step Edit under the editor; again, back to the editor.
void step_edit(Context& c) {
    auto& ui = c.ui;
    ui.shift_used = true;
    if (ui.page == PageId::StepEdit) { c.open(seq_editor_page(ui)); return; }
    if (ui.page == PageId::Roll) roll_select(c.pattern(), ui, roll_lane(c.track())); // the note in focus is the event chosen
    c.open(PageId::StepEdit);
}
} // namespace

void seq_step_pattern(Context& c, int way) {
    int from = int(c.track().pattern % pattern_count);
    int to = std::clamp(from + (way > 0 ? 1 : -1), 0, int(pattern_count) - 1);
    if (to == from) { c.notice(ui::Icon::Pattern, pattern_name(way > 0 ? pattern_count - 1 : 0) + (way > 0 ? " last" : " first")); return; }
    launch_one(c, unsigned(to));
}

void seq_press(Context& c, bool pressed) {
    auto& ui = c.ui;
    if (stock_controls()) { // the stock app: a press, no hold layer; Shift: Step Edit, staying there
        if (!pressed) return;
        if (ui.shift) {
            ui.shift_used = true;
            if (ui.page != PageId::StepEdit) step_edit(c);
            return;
        }
        ui.mute = ui.mute_latch = false; // Seq leaves mute mode
        if (stock_levels()) c.track().levels = false; // and 16 Levels (the stock app's)
        c.open(seq_home(ui));
        return;
    }
    if (pressed) {
        if (ui.shift) { step_edit(c); return; }
        ui.seq_held = true; ui.seq_used = false; ui.seq_left = false;
        ui.seq_down = c.now;
        ui.chain_building = false; ui.sequence_held = -1; // a chain begins with a pad held (D7-A)
        return;
    }
    if (!ui.seq_held) return;
    if (ui.seq_print) { // freeze plan F2c: Seq let go after Sample Record: the patterns frozen as they stand
        ui.seq_held = false; ui.seq_left = false;
        c.seq_print_end();
        return;
    }
    bool tap = !ui.seq_used && c.now - ui.seq_down < seq_sheet_ms;
    ui.seq_held = false; ui.seq_left = false;
    if (!tap) return;
    if (ui.shift) step_edit(c); // Shift came down during the tap
    else c.open(seq_tap_page(ui));
}

bool seq_pad(Context& c, unsigned pad, bool down) {
    auto& ui = c.ui;
    if (!down) { // a pattern pad let go: a tap launches it, unless it was copied from or leads a chain (the bank may
                 // have moved meanwhile)
        if (ui.sequence_held >= 0 && unsigned(ui.sequence_held) % pattern_pads == pad % pattern_pads) { // the sequence chain's first
            ui.sequence_held = -1;
            return false;
        }
        if (ui.pattern_held < 0 || unsigned(ui.pattern_held) % pattern_pads != pad % pattern_pads) return false;
        pad = unsigned(ui.pattern_held);
        if (!ui.pattern_copied && !ui.chain_building) launch_one(c, pad); // D7-A: a tap launches, with Seq held too
        ui.pattern_held = -1;
        ui.chain_building = false; // the next chain begins with a pad held again
        return true;
    }
    unsigned under = pad;
    pad = ui.pad_pattern(pad); // the pattern under it, in the bank in view (Seq held + Pad Bank)
    if (!ui.seq_held && ui.page != PageId::Patterns) return false; // Patterns: its pads are the patterns too
    if (ui.seq_held) ui.seq_used = true;
    if (ui.seq_print) { c.seq_print_pad(under); return true; } // freeze plan F2c: that pattern frozen or thawed
    unsigned t = ui.track % track_count;
    if (ui.erase) {
        if (c.patterns.at[t][pad].empty()) c.notice(ui::Icon::Ban, pattern_name(pad) + " empty");
        else ask(c, UiState::Ask::ClearPattern, int(pad));
        return true;
    }
    if (ui.shift) ui.shift_used = true;
    if (pad_launches_sequence(ui)) { // the sequence: every track; with Seq held and the first still held, the pads
                                     // tapped chain the sequences after it (D7-A)
        if (ui.seq_held && ui.sequence_held >= 0 && ui.sequence_held != int(pad) && c.chain_lead == int(t)) {
            c.chain_sequence(pad, false);
            return true;
        }
        launch_column(c, pad);
        if (ui.seq_held) { c.chain_sequence(pad, true); ui.sequence_held = int8_t(pad); } // a chain of one until a pad joins
        return true;
    }
    if (ui.seq_held && ui.pattern_held >= 0 && ui.pattern_held != int(pad)) { // D7-A: hold one, tap others: a chain
        if (!ui.chain_building) { // the held one launches and leads, as a tap would have
            launch_one(c, unsigned(ui.pattern_held));
            c.chain_start(unsigned(ui.pattern_held));
            ui.chain_building = true;
        }
        c.chain_add(pad);
        return true;
    }
    if (ui.pattern_held >= 0 && ui.pattern_held != int(pad)) { // Patterns without Seq: hold one, tap another: copy
        unsigned from = unsigned(ui.pattern_held);
        c.edit_pattern(t, pad, "Copy clip", [&] { c.copy_pattern(t, from, pad); });
        c.notice(ui::Icon::Copy, pattern_name(from) + " to " + pattern_name(pad));
        ui.pattern_copied = true;
        return true;
    }
    ui.pattern_held = int8_t(pad);
    ui.pattern_copied = false;
    return true;
}

bool seq_button(Context& c, SurfaceButton button) {
    auto& ui = c.ui;
    if (!ui.seq_held || button == B::Seq || button == B::Shift) return false;
    ui.seq_used = true; // whatever it does, letting go of Seq then goes nowhere
    switch (button) {
    case B::TopLeft: case B::TopMiddle: case B::TopRight: {
        const PageId editors[] {seq_home(ui), PageId::Roll, PageId::Motion};
        if (button == B::TopRight && !motion_shown(ui, c.pattern())) return true; // Basic: no MOTION key
        ui.seq_left = true; // the sheet stays away: the editor is what was asked for
        c.open(editors[button == B::TopLeft ? 0 : button == B::TopMiddle ? 1 : 2]);
        return true;
    }
    case B::Minus: case B::Plus:
        if (ui.shift) return false; // undo / redo, as printed
        seq_step_pattern(c, button == B::Plus ? 1 : -1);
        return true;
    case B::Stop: { // sequence links: the selected track off in the sequence in hand (Sequences Off: off); again, back on its pattern
        if (ui.shift) return false; // as printed
        unsigned t = ui.track % track_count;
        if (!c.track().used()) { c.notice(ui::Icon::Ban, "Track " + std::to_string(t + 1) + " empty"); return true; }
        if (c.host.song_playing()) { c.notice(ui::Icon::Ban, "Song playing"); return true; }
        if (c.track().off) {
            c.pick(t, c.track().pattern % pattern_count);
            c.notice(ui::Icon::Play, track_off_notice(t, false));
        } else {
            c.pick_off(t);
            const ui::Icon glyph = c.host.playing() ? ui::Icon::Clock : ui::Icon::Stop; // the clock: off on its bar
            c.notice(glyph, track_off_notice(t, true));
        }
        return true;
    }
    case B::SeqRecord:
        if (ui.shift) return false; // Recall, as printed
        if (c.frozen_edit(ui.track)) return true; // freeze plan F2c: a take on a frozen track asks first
        new_take(c);
        return true;
    case B::SampleRecord: // freeze plan F2c: the pattern pads freeze or thaw their patterns until Seq is let go
        if (ui.shift) return false; // Audio Recall, as printed
        if (!ui.seq_print) c.seq_print_start();
        return true;
    case B::WheelPush:
        ui.bpm_tenths = !ui.bpm_tenths;
        c.notice(ui::Icon::Metro, ui.bpm_tenths ? "BPM by 0.1" : "BPM by 1");
        return true;
    default: return false; // the transport and the rest keep their jobs
    }
}

bool seq_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (!ui.seq_held) return false;
    ui.seq_used = true;
    c.set_tempo(int(c.tempo_now()) + delta * (ui.bpm_tenths ? 1 : 10));
    return true;
}

bool pattern_copy_pad(Context& c, unsigned pad) {
    auto& ui = c.ui;
    if (ui.copying != UiState::Copying::Patterns) return false;
    pad = ui.pad_pattern(pad); // in the bank in view: Seq held + Pad Bank between the two takes it to another
    if (ui.seq_held) ui.seq_used = true;
    if (ui.copy_from < 0) { // first the pattern to copy (this track), then where (this or another track)
        if (c.patterns.at[ui.track][pad].empty()) { c.notice(ui::Icon::Ban, pattern_name(pad) + " empty"); return true; }
        ui.copy_from = int8_t(pad); ui.copy_track = ui.track;
        return true;
    }
    if (ui.copy_track == ui.track && unsigned(ui.copy_from) == pad) return true;
    const std::string what = "Copy to " + pattern_name(pad); // the History's row and Undo's notice: three words at most
    c.edit_pattern(ui.track, pad, what.c_str(), [&] { c.copy_pattern(ui.track, unsigned(ui.copy_from), pad, ui.copy_track); });
    // Onto a track with no sound, or of another kind than the one copied from, the notes land but may play nothing
    // there: the notice says so (issue 97), "T2 no sound" or "T2 other type".
    const auto to_kind = c.project.tracks[ui.track % track_count].engine, from_kind = c.project.tracks[ui.copy_track % track_count].engine;
    const std::string here = "T" + std::to_string(ui.track % track_count + 1);
    if (to_kind == EngineKind::None) c.notice(ui::Icon::Warn, here + " no sound");
    else if (to_kind != from_kind) c.notice(ui::Icon::Warn, here + " other type");
    else c.notice(ui::Icon::Copy, pattern_name(unsigned(ui.copy_from)) + " to " + pattern_name(pad));
    ui.stop_copying();
    return true;
}

} // namespace melodee
