// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Freeze plan F2c: the PRINT sheet, Seq held + Sample Record, and the
// question an edit of a frozen track asks first ("Unfreeze track N?").
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_sleep.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/context.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/pattern_name.h"
#include <cstring>
#include <string>

namespace melodee {

namespace {
std::string track_word(unsigned t) { return "Track " + std::to_string(t % track_count + 1); }

bool none_of(const ClipSet& bits) {
    for (auto b : bits) if (b) return false;
    return true;
}
} // namespace

// ---- the question before an edit of a frozen track

bool Context::print_covers(const UndoScope& s) const {
    if (s.kind == UndoScope::Kind::Pattern && has_clip(added_prints[s.track % track_count].adding, s.index)) return true; // its print is being made
    return melodee::print_covers(prints.freeze, s); // shell/undo_scope.h
}

void Context::ask_unfreeze(unsigned track) {
    ask(*this, UiState::Ask::Unfreeze, int(track % track_count));
}

bool Context::frozen_edit(const UndoScope& scope) {
    if (!print_covers(scope)) return false;
    ask_unfreeze(scope.track);
    return true;
}

bool Context::frozen_edit(unsigned track) {
    if (!frozen(track)) return false;
    ask_unfreeze(track);
    return true;
}

bool Context::edit_covers(const Edit& e) const {
    if (e.swap_a >= 0 || e.track_before) return false; // a move or a copy: the tracks are printed again (freeze plan F2b)
    const unsigned t = e.track % track_count;
    auto pattern_frozen = [&](unsigned track, unsigned p) {
        track %= track_count;
        return frozen(track) && (prints.freeze[track].plays(p) || has_clip(added_prints[track].adding, p));
    };
    if (frozen(t)) {
        auto differ = [](const auto& a, const auto& b) { return std::memcmp(&a, &b, sizeof(a)) != 0; }; // copies of model data, as undo compares them
        if (e.pad >= 0 && (differ(e.pad_after.sound, e.pad_before.sound) || differ(e.pad_after.chain, e.pad_before.chain) || !same_trims(e.pad_after, e.pad_before)))
            return true;
        if (!e.pads_before.empty() || e.sound_before || e.motion_before || e.note_fx_before) return true;
        if (e.plugin && plugin_plays_notes(project, e.plugin->entry)) return true; // a MIDI FX's plug-in, another in its place
    }
    if (e.pattern >= 0 && e.pattern_before && pattern_frozen(t, unsigned(e.pattern))) return true;
    if (e.chain >= 0 && e.chain_before) {
        UndoScope chain {UndoScope::Kind::Chain, uint8_t(t), uint16_t(e.chain)};
        if (print_covers(chain)) return true;
    }
    if (e.column >= 0)
        for (const auto& [track, value] : e.column_before) if (pattern_frozen(track, unsigned(e.column))) return true;
    for (const auto& p : e.patterns_before) if (pattern_frozen(p.track, p.pattern)) return true;
    return false;
}

unsigned Context::edit_track(const Edit& edit) const {
    unsigned t = edit.track % track_count;
    if (!frozen(t) && edit.chain >= int(pad_chain_base)) t = unsigned(edit.chain - int(pad_chain_base)) / sampler_pads % track_count;
    if (!frozen(t) && edit.chain >= 0 && edit.chain < int(track_count)) t = unsigned(edit.chain);
    if (!frozen(t))
        for (const auto& p : edit.patterns_before) if (frozen(p.track)) { t = p.track; break; }
    if (!frozen(t) && edit.column >= 0)
        for (const auto& [track, value] : edit.column_before) if (frozen(track)) { t = track; break; }
    return t;
}

bool Context::edit_gate(void* owner, Edit& edit) {
    auto& c = *static_cast<Context*>(owner);
    if (!c.edit_covers(edit)) return true;
    // What the edit changed goes back as it was, and nothing is kept: unfreeze first, then edit.
    c.apply_edit(edit, false);
    c.ask_unfreeze(c.edit_track(edit));
    return false;
}

// ---- the PRINT sheet

void Context::open_print_sheet() {
    const unsigned t = ui.track % track_count;
    const auto& tr = project.tracks[t];
    if (!tr.used()) { notice(ui::Icon::Ban, "Empty track"); return; }
    auto& sheet = ui.print_sheet;
    if (!(sheet.track == t && sheet.printing)) { // a sheet under way comes back as it is
        sheet = UiState::PrintSheet {};
        sheet.track = uint8_t(t);
        const auto& f = frozen(t) ? prints.freeze[t] : freeze_last[t];
        sheet.tap = f.tap;
        sheet.tail = f.tail;
        const ClipSet printable = clips_to_print(project, patterns, t);
        sheet.picks = frozen(t) ? f.patterns : printable; // as it is frozen, else every pattern that prints
        for (size_t n = 0; n < printable.size(); ++n) sheet.picks[n] &= printable[n];
    }
    // The bank in view: the one the track plays.
    ui.pattern_bank = uint8_t(tr.pattern % pattern_count / pattern_pads);
    if (ui.page != PageId::Print) open(PageId::Print);
}

void Context::print_sheet_pad(unsigned pad) {
    auto& sheet = ui.print_sheet;
    if (sheet.printing) return;
    unsigned p = ui.pad_pattern(pad);
    if (!has_clip(clips_to_print(project, patterns, sheet.track), p)) { notice(ui::Icon::Ban, pattern_name(p) + " empty"); return; }
    sheet.pick(p, !sheet.picked(p));
}

void Context::print_sheet_all() {
    auto& sheet = ui.print_sheet;
    if (sheet.printing) return;
    const ClipSet printable = clips_to_print(project, patterns, sheet.track);
    sheet.picks = sheet.picks == printable ? ClipSet {} : printable; // all, or (all lit already) none
}

void Context::print_sheet_go(bool deep_freeze) {
    auto& sheet = ui.print_sheet;
    const unsigned t = sheet.track % track_count;
    if (sheet.printing) return;
    if (project.tracks[t].engine == EngineKind::Midi) { notice(ui::Icon::Ban, "Not for MIDI"); return; }
    if (project_path.empty()) { notice(ui::Icon::Ban, "Save first"); return; }
    if (!printer) return;
    if (deep_freeze && deep(t)) { notice(ui::Icon::DeepSnow, "Deep frozen"); return; }
    // Nothing lit on a frozen track: it plays live again, as Seq held + Sample Record does with no pattern left.
    if (!deep_freeze && frozen(t) && none_of(sheet.picks)) { print_sheet_unfreeze(); return; }
    // Freeze plan F2d: a deep freeze takes every pattern that prints, lit or not, at Post FX.
    if (none_of(deep_freeze ? clips_to_print(project, patterns, t) : sheet.picks)) { notice(ui::Icon::Ban, deep_freeze ? "No notes" : "No clip lit"); return; }
    print_was = prints.freeze[t];
    PrintAsk ask;
    ask.track = uint8_t(t);
    ask.patterns = sheet.picks;
    ask.tap = sheet.tap;
    ask.tail = sheet.tail;
    ask.mode = PrintAsk::Freeze;
    ask.deep = deep_freeze;
    if (deep_freeze) { sheet.picks = clips_to_print(project, patterns, t); sheet.tap = PrintTap::PostFx; }
    if (!frozen(t)) live_load[t] = host.track_load(t); // what it takes live now: what freezing saves
    freeze(ask);
    if (!frozen(t)) return; // refused (notes went with the printer)
    freeze_last[t] = prints.freeze[t];
    sheet.printing = true;
    sheet.serial = freeze_serial[t];
}

void Context::print_sheet_cancel() {
    auto& sheet = ui.print_sheet;
    const unsigned t = sheet.track % track_count;
    if (!sheet.printing) { back(); return; }
    // The prints called off: the freeze as it was before B3 (still playing, if it was frozen), else live.
    ++freeze_serial[t];
    freeze_waiting &= ~(1u << t);
    if (printer && printer->busy()) {
        auto now = printer->progress();
        if (now.track == t && now.freeze) printer->cancel();
    }
    if (print_was.frozen()) prints.freeze[t] = print_was;
    else go_live(t); // nothing was let go yet (freeze plan F2d: a deep freeze's plug-ins wait for its print)
    sheet.printing = false;
    notice(ui::Icon::Stop, "Print called off");
    back();
}

// The track live again from the sheet, without asking: the key says what it does. Its prints stay for the next freeze.
void Context::print_sheet_unfreeze() {
    auto& sheet = ui.print_sheet;
    const unsigned t = sheet.track % track_count;
    if (sheet.printing) return;
    if (!frozen(t)) { notice(ui::Icon::Ban, "Already live"); return; }
    bool thaw = deep(t) && !((deep_hold >> t) & 1); // freeze plan F2d: its plug-ins load first
    unfreeze(t);
    if (!thaw) notice(ui::Icon::Check, track_word(t) + " live"); // a thaw: the header's job pill shows it while it runs (Context::job_tick)
    back();
}

// ---- Seq held + Sample Record

void Context::seq_print_start() {
    const unsigned t = ui.track % track_count;
    const auto& tr = project.tracks[t];
    ui.seq_used = true;
    if (!tr.used() || tr.engine == EngineKind::Midi) { notice(ui::Icon::Ban, tr.used() ? "Not for MIDI" : "Empty track"); return; }
    if (project_path.empty()) { notice(ui::Icon::Ban, "Save first"); return; }
    if (deep(t)) { notice(ui::Icon::DeepSnow, "Deep frozen"); return; } // freeze plan F2d: the whole track, no pattern alone

    ui.seq_print = true;
    ui.seq_frozen = frozen(t) ? prints.freeze[t].patterns : decltype(ui.seq_frozen) {};
}

void Context::seq_print_pad(unsigned pad) {
    const unsigned t = ui.track % track_count, p = ui.pad_pattern(pad);
    ui.seq_used = true;
    if (!has_clip(clips_to_print(project, patterns, t), p)) { notice(ui::Icon::Ban, pattern_name(p) + " empty"); return; }
    uint64_t bit = uint64_t(1) << (p % 64);
    ui.seq_frozen[p / 64] ^= bit;
}

void Context::seq_print_end() {
    if (!ui.seq_print) return;
    ui.seq_print = false;
    const unsigned t = ui.track % track_count;
    auto want = ui.seq_frozen;
    if (frozen(t) && want == prints.freeze[t].patterns) return; // as it was
    const ClipSet printable = clips_to_print(project, patterns, t);
    for (size_t n = 0; n < want.size(); ++n) want[n] &= printable[n];
    if (none_of(want)) {
        if (frozen(t)) { unfreeze(t); notice(ui::Icon::Check, track_word(t) + " live"); }
        return;
    }
    const auto& f = frozen(t) ? prints.freeze[t] : freeze_last[t];
    PrintAsk ask;
    ask.track = uint8_t(t);
    ask.patterns = want;
    ask.tap = f.tap;
    ask.tail = f.tail;
    ask.mode = PrintAsk::Freeze;
    if (!frozen(t)) live_load[t] = host.track_load(t);
    freeze(ask);
    if (frozen(t)) freeze_last[t] = prints.freeze[t]; // the header's job pill shows it while it runs (Context::job_tick)
}

// ---- freeze plan F2d: Shift + B3 DEEP FREEZE on a frozen track's Stage

void Context::deep_freeze(unsigned track) {
    const unsigned t = track % track_count;
    const auto& tr = project.tracks[t];
    if (!tr.used() || tr.engine == EngineKind::Midi) { notice(ui::Icon::Ban, tr.used() ? "Not for MIDI" : "Empty track"); return; }
    if (project_path.empty()) { notice(ui::Icon::Ban, "Save first"); return; }
    if (deep(t)) { notice(ui::Icon::DeepSnow, "Deep frozen"); return; }
    if (none_of(clips_to_print(project, patterns, t))) { notice(ui::Icon::Ban, "No notes"); return; }
    const auto& f = frozen(t) ? prints.freeze[t] : freeze_last[t];
    PrintAsk ask;
    ask.track = uint8_t(t);
    ask.all = true;
    ask.tail = f.tail;
    ask.mode = PrintAsk::Freeze;
    ask.deep = true;
    if (!frozen(t)) live_load[t] = host.track_load(t);
    freeze(ask);
    if (deep(t)) freeze_last[t] = prints.freeze[t]; // the header's job pill shows it while it runs (Context::job_tick)
}

} // namespace melodee
