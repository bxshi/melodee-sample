// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Stage's MIDI FX page (B2, after CHORD; a kit's after CLOUD, for all its pads): the selected track's chain
// (model/note_fx.h) in its four slots and the effect in hand under them, drawn by the effect (note_fx_screens/screens.h).
//   K1-K3      the effect's first three values, Shift + K1-K3 the next three
//   Minus/Plus the effect before or after, the + after the last
//   Wheel      a plug-in's rows
//   Push       the effect's full page (again, or B2, closes it); on the + the picker
//   Shift+Push its sheet: CHANGE, BYPASS, MOVE LEFT, MOVE RIGHT, REMOVE; a plug-in's PRESETS and TRANSPORT too
//   MUTE       tapped: off or on; ERASE tapped: out; Shift + ERASE: again, after itself
// What is in hand and what K1-K3 turn is here, pure, for the shell, the pages and the tests. The jobs are Context's
// (shell/note_fx_edits.cpp), the page is pages/note_fx_page.cpp.
#pragma once
#include "melodee/model/note_fx.h"
#include "melodee/model/scales.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/device_jobs.h"
#include "melodee/shell/features.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/ui_state.h"
#include <algorithm>
#include <array>

namespace melodee {

// What the picker's cursor walks: the built-in effects (on a kit no SCALE), then Plug-ins, which opens the card's
// (pages/plugins_page.cpp).
constexpr unsigned note_fx_built_in(bool kit) { return kit ? 3 : 4; }
constexpr unsigned note_fx_picks(bool kit) { return note_fx_built_in(kit) + 1; }
constexpr NoteFxKind note_fx_pick(unsigned row, bool kit) {
    const auto kind = NoteFxKind(unsigned(NoteFxKind::Strum) + row % note_fx_built_in(kit));
    return kit && kind == NoteFxKind::Scale ? NoteFxKind::Random : kind;
}

inline bool note_fx_page_shown(const Project& project, const UiState& ui) {
    const auto& t = project.tracks[ui.track % track_count];
    return ui.page == PageId::Stage && t.used() && stage_page_now(ui, t, stage_skip(project, ui, t)).kind == StageKind::NoteFx;
}
// The slot under the cursor (the effects, then the +), and the effect in it: -1 on the +, with the picker open and on
// any other page.
inline unsigned note_fx_at(const Project& project, const UiState& ui) {
    const unsigned t = ui.track % track_count;
    return std::min<unsigned>(ui.note_fx_cursor[t], note_fx_last(project.tracks[t].note_fx));
}
inline int note_fx_hand(const Project& project, const UiState& ui) {
    if (ui.picker_open || !note_fx_page_shown(project, ui)) return -1;
    const unsigned at = note_fx_at(project, ui);
    return project.tracks[ui.track % track_count].note_fx.slots[at].used() ? int(at) : -1;
}
// The plug-in in hand, its entry in Project::plugins; -1 a built-in effect, or none.
inline int note_fx_entry(const Project& project, const UiState& ui) {
    const int slot = note_fx_hand(project, ui);
    if (slot < 0) return -1;
    const auto& effect = project.tracks[ui.track % track_count].note_fx.slots[size_t(slot)];
    return effect.kind == NoteFxKind::Plugin && unsigned(effect.params[0]) < max_plugins ? int(effect.params[0]) : -1;
}
// Its sheet's cards.
inline unsigned note_fx_jobs(const Project& project, const UiState& ui, DeviceJobs& out) { return device_jobs(ui.plugin_panel, note_fx_entry(project, ui), out); }
// Whether its full page is in view.
inline bool note_fx_full(const Project& project, const UiState& ui) {
    return ui.note_fx_panel && !ui.sheet_open && note_fx_hand(project, ui) >= 0;
}
// Whether an effect that does something on this track is on: the LED after MIDI FX.
inline bool note_fx_lit(const Track& track) {
    const bool pads = note_fx_kit(track.engine) || drum_pads(track);
    for (const auto& s : track.note_fx.slots) if (s.used() && !s.bypass && note_fx_does(s.kind, pads)) return true;
    return false;
}
// Minus / Plus: the effect before or after, held at both ends.
inline void note_fx_step(const Project& project, UiState& ui, int way) {
    const unsigned t = ui.track % track_count;
    ui.note_fx_cursor[t] = uint8_t(std::clamp(int(note_fx_at(project, ui)) + way, 0, int(note_fx_last(project.tracks[t].note_fx))));
}

// What is open over the page, closed. An app without MIDI FX may have a sheet of its own on Stage: left alone.
inline void close_note_fx(UiState& ui) {
    if (!app_profile().midi_fx) return;
    ui.note_fx_panel = false;
    if (ui.page == PageId::Stage) ui.sheet_open = ui.picker_open = false;
}
// Each tick: what is open goes once the page or what it was opened on (an effect; the + for ADD) is gone, whatever took
// it: a B key, another track, an undo.
inline void keep_note_fx_view(const Project& project, UiState& ui) {
    if (ui.page != PageId::Stage) { ui.note_fx_panel = false; return; }
    if (!ui.note_fx_panel && !ui.sheet_open && !ui.picker_open) return;
    const bool effect = project.tracks[ui.track % track_count].note_fx.slots[note_fx_at(project, ui)].used();
    if (!note_fx_page_shown(project, ui) || effect != (!ui.picker_open || ui.picker_replaces)) close_note_fx(ui);
}

// PLUG-INS open for a slot: whether that is still there as it was. Not on another track (an effect: when it goes into the
// chain of the track in hand), nor once an undo filled the free slot or emptied the one to change.
inline bool plugin_place_there(const Project& project, const UiState& ui) {
    if (ui.plugin_target == UiState::PluginTarget::Instrument) return true;
    if (ui.plugin_target == UiState::PluginTarget::NoteFx) {
        const auto& t = project.tracks[ui.track % track_count];
        return ui.track == ui.plugin_track && note_fx_takes(t.engine) && ui.plugin_slot < note_fx_slots && t.note_fx.slots[ui.plugin_slot].used() != ui.plugin_adds;
    }
    if (ui.plugin_chain >= mix_chain_count || (ui.plugin_chain == ui.plugin_track && ui.track != ui.plugin_track)) return false;
    const auto& chain = project.chain(ui.plugin_chain);
    return ui.plugin_slot < chain.size && chain.slots[ui.plugin_slot].used() != ui.plugin_adds;
}

// A card's id: the effect, its slot and its value's number. The effect is in it so that a pot meets the value again
// once another effect is in the slot.
constexpr int32_t note_fx_binding(NoteFxKind kind, unsigned slot, unsigned param) { return int32_t(unsigned(kind) << 8 | slot << 4 | param); }
constexpr NoteFxKind note_fx_binding_kind(int32_t id) { return NoteFxKind(unsigned(id) >> 8 & 0xff); }
constexpr unsigned note_fx_binding_slot(int32_t id) { return unsigned(id) >> 4 & 0xf; }
constexpr unsigned note_fx_binding_param(int32_t id) { return unsigned(id) & 0xf; }

// K1-K3, as the effect's screen names them (sample_screen.h controls()): none on the +, under the sheet or the picker,
// and where the effect has no such value (on a kit fewer: note_fx_has()). A plug-in's are its own, once it is open.
inline std::array<Binding, 3> note_fx_cards(const Project& project, const UiState& ui, bool shift_row) {
    std::array<Binding, 3> out;
    const int slot = note_fx_hand(project, ui);
    if (slot < 0 || ui.sheet_open) return out;
    if (const int entry = note_fx_entry(project, ui); entry >= 0) return shift_row && !plugin_takes_shift(ui.plugin_panel) ? out : plugin_cards(ui, unsigned(entry));
    const auto& track = project.tracks[ui.track % track_count];
    const auto& effect = track.note_fx.slots[size_t(slot)];
    for (unsigned k = 0; k < 3; ++k) {
        const unsigned q = k + (shift_row ? 3 : 0);
        const auto& info = note_fx_info(effect.kind).params[q];
        if (note_fx_has(effect.kind, q, note_fx_kit(track.engine))) out[k] = {Binding::Kind::NoteFxValue, note_fx_binding(effect.kind, unsigned(slot), q), info.low, info.high, effect.params[q]};
    }
    return out;
}

// Whether K1-K3 are the effect's now: not under a held key's cards (16 Levels, Seq, Pad Bank, Sample), on the + or
// under the sheet. Without Shift, whose row may have nothing for a pot. A plug-in's slot with no cards (still loading,
// or it has no parameters) has them too, while no other cards are there.
inline bool note_fx_pots(const Project& project, const UiState& ui, const Pattern& pattern) {
    if (note_fx_hand(project, ui) < 0 || ui.sheet_open) return false;
    const auto cards = page_bindings(project, ui, pattern, false);
    if (note_fx_entry(project, ui) >= 0)
        return !ui.levels_sheet && std::all_of(cards.begin(), cards.end(), [](const Binding& b) {
            return !b.bound() || b.kind == Binding::Kind::PluginParam || b.kind == Binding::Kind::PluginTurn;
        });
    return std::any_of(cards.begin(), cards.end(), [](const Binding& b) { return b.kind == Binding::Kind::NoteFxValue; });
}

} // namespace melodee
