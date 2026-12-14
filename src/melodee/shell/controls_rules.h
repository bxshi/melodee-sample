// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/key_marks.h"
#include "melodee/shell/note_repeat.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/ui_state.h"
#include <array>
#include <string>
#include <vector>

// The controls audit of the --melodee-preview run (tools.cpp): each preview's B1-B3 and K1-K3 labels as drawn
// (ui::ControlsSeen), checked against the rules the screens keep, so a new page or sheet cannot break them unseen.
// A break is printed as MELODEE_CONTROLS and fails the run, as text under the floor does; every row goes into the
// preview folder's controls.tsv.
//
//   back:  BACK (or a key drawn with the Back icon) is B1 only.
//   sends: the cards go SEND, BUS, RETURN from K1 (a kit's KIT SEND counts as SEND); not on Motion, whose cards
//          are the lanes it holds, in lane order.
//   seq:   a page of the SEQ hub keeps its row: B1 SCENES or CLIPS, B2 ROLL or TRIG, B3 MOTION, MOD, MACRO or none.
//          B2 has dots, as it always has two pages (B1 has one with Scenes off, B3 none in Basic).
//   mix:   a page of the MIX hub keeps its row: B1 MIXER, B2 empty, B3 FX. Loop and submix chains have their own row.
//   repeat: Note Repeat latched (on, NOTE REPEAT not held) draws its rates (1/8, 1/16 ...) on B1-B3 only where the
//          pads write notes (shell/note_repeat.h repeat_latched_page); elsewhere B1 keeps BACK or the hub's key.
// The hub rows, Shift and the bar count only when nothing is over the page's own row (controls_overlay); these marks
// and the dots only where Melodee draws the row (ControlsRow::own_marks).
// Same idea, same knob ((b) step 7, 2026-12-09), the stock profile's own pages aside where it words them otherwise:
//   knob:  START is K1 and END K2 (Trim, Chop, the browser's trim sheet, an audio clip; ZOOM START / ZOOM END too);
//          Q is K2 (Patterns, Seq held, Time Correct: "Q" or "A2 Q", not a plug-in's "Low Q"); RATIO is K2 (the
//          strip COMP and the Compressor insert, THRESH / AMOUNT on K1); where CUTOFF and RESO both show, CUTOFF
//          K1, RESO K2 and K3 TYPE or nothing (the filter cards; Motion's lanes keep lane order).
//   key:   PREVIEW is B2 (Chop, Samples).
//   shift: a key with a Shift job shows the Shift arrow, one without it has none (the row drawn again with Shift held).
//          A key may go blank with Shift held, and a job may keep the page's own word (TUNE). The arrows stay on the
//          same keys while Shift is held.
//   bar:   a key with an LED has no bar, on the row with Shift held too, Stage's FOLLOW, CLOUD, ARP, CHORD and MIDI FX
//          aside.
//   wide:  a key's glyph, label, LED and arrow fit it, 2 px free at each side.
//   word:  a level is LEVEL, not VOLUME (the stock profile prints VOLUME); what records is SOURCE, not INPUT.
//
// Once a run, every engine's Stage table as the profile gives it (shell/stage_map.h stage_table), stage_table_breaks:
//   stage: FX is on B3 (where the sound goes); FILTER and FILT ENV are under one key, FILT ENV just after FILTER; a
//          sound has one filter page (F4-B, 2026-12-09: no KIT FILT beside a kit's FILTER, the kit's filter is
//          FILTER's Shift + K1-K3); a key has one to five pages. A kit and a keygroup do not keep FILTER under the
//          same key: a kit's is on B3 with its pads' mix and FX (the stock app's Mix, Filter, Filt Env), a
//          keygroup's on B1 with its one sound's envelopes, and F4-B left both where they are.
#include "melodee/engine/engine_info.h"

namespace melodee {

struct ControlsRow {
    PageId page = PageId::Stage;
    bool overlay = false; // controls_overlay(): a held key, Shift, a sheet, a question or the MENU over the page
    bool loop_chain = false; // a Looper loop's chain (or a mixer submix's) on the Rack page, not the MIX hub's
    bool keys_drawn = true;  // the frame drew a soft-key row (a full-screen sheet may not): the hub rules need one
    bool repeat_latched = false; // Note Repeat on for the track and NOTE REPEAT not held (Melodee's rules, not the stock app's)
    bool repeat_page = false;    // repeat_latched_page(): the rates may be drawn over the row
    bool stock_words = false;    // stock_volume_word(): VOLUME as the stock app prints it
    bool stock_preview = false;  // stock_browser(): the stock browser's PREVIEW on B3
    std::array<std::string, 3> keys, knobs;
    std::array<bool, 3> back {};
    // The row's marks as drawn (ui::ControlsSeen). own_marks: Melodee's own row (ui::own_marks()), not an app's.
    bool own_marks = true;
    int active = -1;
    uint8_t toggles = 0, shift = 0;      // a bit a key: an LED, the Shift arrow
    std::array<uint8_t, 3> dots {};
    std::array<float, 3> group {};       // each key's drawn width, the wider of the row and the one with Shift held
    bool shift_drawn = false;            // the row was drawn with Shift held too: its labels, bar, LEDs and arrows
    std::array<std::string, 3> shift_keys;
    int shift_active = -1;
    uint8_t shift_toggles = 0, shift_arrows = 0;
};

// Whether something other than the page's own B1-B3 row may be drawn: held keys and Shift redraw it, sheets,
// questions, pickers, the MENU, the undo list, a device's options, the tracks, Name, Exit and the update draw their own.
inline bool controls_overlay(const UiState& ui) {
    return ui.shift || ui.ask != UiState::Ask::None || ui.menu || ui.history || ui.exit_open || ui.sheet_open || ui.map_open || ui.picker_open
        || ui.scene_capture || ui.sample_held || ui.seq_held || ui.move_open || ui.settings_look || ui.loop_sheet || ui.loop_held
        || ui.levels_held || ui.levels_sheet || ui.colour_sheet || ui.pad_bank || ui.erase || ui.repeat_held || ui.copying != UiState::Copying::Off
        || ui.name.open() || ui.loading || ui.lesson || ui.options != UiState::Options::None || track_overlay_shown(ui) || ui.update.phase;
}

inline bool controls_seq_hub(PageId page) {
    return page == PageId::Scenes || page == PageId::Patterns || page == PageId::Roll || page == PageId::Motion || page == PageId::ModPage;
}
inline bool controls_mix_hub(PageId page) {
    return page == PageId::Rack || page == PageId::Bus || page == PageId::Master
        || page == PageId::PadFx;
}

// The page and its state, from what the preview drew over (the labels come from ui::ControlsSeen). `repeat_on`: the
// selected track's Note Repeat.
inline ControlsRow controls_row(const UiState& ui, bool repeat_on = false) {
    ControlsRow row;
    row.page = ui.page;
    row.overlay = controls_overlay(ui);
    row.repeat_latched = repeat_on && !ui.repeat_held && !stock_controls();
    row.repeat_page = repeat_latched_page(ui);
    row.loop_chain = ui.page == PageId::Rack && (ui.fx_loop >= 0 || ui.fx_sub >= 0);
    row.stock_words = stock_volume_word();
    row.stock_preview = stock_browser();
    return row;
}

// What the row breaks, a line each ("back: BACK on B3"); none when it keeps every rule.
inline std::vector<std::string> controls_breaks(const ControlsRow& row) {
    std::vector<std::string> out;
    auto is = [](const std::string& label, std::initializer_list<const char*> any) {
        for (const char* a : any) if (label == a) return true;
        return false;
    };
    for (unsigned k = 1; k < 3; ++k)
        if (row.keys[k] == "BACK" || row.back[k]) out.push_back("back: BACK on B" + std::to_string(k + 1));
    int send = -1, bus = -1, ret = -1;
    for (int k = 2; k >= 0; --k) {
        const auto& l = row.knobs[size_t(k)];
        if (l == "SEND" || l.rfind("SEND ", 0) == 0 || l.rfind("KIT SEND", 0) == 0) send = k; // not SENDING (SysEx)
        if (l == "BUS") bus = k;
        if (l == "RETURN") ret = k;
    }
    if (row.page != PageId::Motion && ((send >= 0 && bus >= 0 && send > bus) || (bus >= 0 && ret >= 0 && bus > ret) || (send >= 0 && ret >= 0 && send > ret)))
        out.push_back("sends: " + row.knobs[0] + " / " + row.knobs[1] + " / " + row.knobs[2]);
    const bool rates = row.repeat_latched && row.repeat_page; // Note Repeat's rates over the row, as Shift's
    if (row.repeat_latched && !row.repeat_page)
        for (unsigned k = 0; k < 3; ++k)
            if (row.keys[k].rfind("1/", 0) == 0) { out.push_back("repeat: " + row.keys[k] + " on B" + std::to_string(k + 1)); break; }
    if (!row.overlay && !rates && row.keys_drawn && controls_seq_hub(row.page)
        && !(is(row.keys[0], {"SCENES", "CLIPS"}) && is(row.keys[1], {"ROLL", "TRIG"}) && is(row.keys[2], {"MOTION", "MOD", "MACRO", ""})))
        out.push_back("seq: " + row.keys[0] + " / " + row.keys[1] + " / " + row.keys[2]);
    else if (!row.overlay && !rates && row.keys_drawn && row.own_marks && controls_seq_hub(row.page) && row.dots[1] < 2)
        out.push_back("seq: no dots on B2");
    if (!row.overlay && !rates && row.keys_drawn && !row.loop_chain && controls_mix_hub(row.page)
        && !(row.keys[0] == "MIXER" && row.keys[1].empty() && row.keys[2] == "FX"))
        out.push_back("mix: " + row.keys[0] + " / " + row.keys[1] + " / " + row.keys[2]);
    if (row.own_marks && row.keys_drawn) { // the marks: shell/key_marks.h
        const uint8_t jobs = shift_jobs(row.keys, row.shift_keys);
        const bool stage = row.page == PageId::Stage || row.page == PageId::FollowPage || row.page == PageId::CloudPage; // these two: Stage's own, opened alone
        for (unsigned k = 0; k < 3; ++k) {
            const auto key = "B" + std::to_string(k + 1);
            const bool arrow = (row.shift >> k) & 1;
            if (!row.overlay && row.shift_drawn) {
                if (((jobs >> k) & 1) && !arrow) out.push_back("shift: " + row.shift_keys[k] + " on " + key + " without an arrow");
                else if (arrow && row.shift_keys[k].empty()) out.push_back("shift: an arrow on " + key + " without a job");
                else if (arrow != bool((row.shift_arrows >> k) & 1)) out.push_back("shift: the arrow on " + key + " is not the same with Shift held");
            }
            const auto barred = [&](const std::string& label, int active, uint8_t toggles) {
                return !row.overlay && active == int(k) && ((toggles >> k) & 1) && !(stage && is(label, {"FOLLOW", "CLOUD", "ARP", "CHORD", "MIDI FX"}));
            };
            if (barred(row.keys[k], row.active, row.toggles)) out.push_back("bar: LED and bar on " + key + " " + row.keys[k]);
            else if (row.shift_drawn && barred(row.shift_keys[k], row.shift_active, row.shift_toggles))
                out.push_back("bar: LED and bar on " + key + " " + row.shift_keys[k] + " with Shift held");
            if (row.group[k] > key_group_max) out.push_back("wide: " + key + " " + std::to_string(int(row.group[k] + 0.5f)));
        }
    }
    // Same idea, same knob: a label on another pot than its own, a word the rules give another.
    auto quantize = [](const std::string& l) { // "Q" or a pattern's "A2 Q" / "H16 Q"
        if (l == "Q") return true;
        if (l.size() < 4 || l.size() > 5 || l[0] < 'A' || l[0] > 'H' || l.compare(l.size() - 2, 2, " Q") != 0) return false;
        for (size_t i = 1; i + 2 < l.size(); ++i) if (l[i] < '0' || l[i] > '9') return false;
        return true;
    };
    const std::array<std::string, 3> pots {"K1", "K2", "K3"};
    bool cutoff = false, reso = false;
    for (unsigned k = 0; k < 3; ++k) {
        const auto& l = row.knobs[k];
        const auto on = [&](unsigned want, const char* what) { if (k != want) out.push_back("knob: " + std::string(what) + " on " + pots[k]); };
        if (l == "START" || l == "ZOOM START") on(0, "START");
        if (l == "END" || l == "ZOOM END") on(1, "END");
        if (quantize(l)) on(1, "Q");
        if (l == "RATIO") on(1, "RATIO");
        if (l == "THRESH" && is(row.knobs[1], {"RATIO"})) on(0, "THRESH");
        cutoff |= l == "CUTOFF"; reso |= l == "RESO";
        if (!row.stock_words && (l == "VOLUME" || l == "KIT VOLUME")) out.push_back("word: " + l + " on " + pots[k] + " (LEVEL)");
        if (l == "INPUT") out.push_back("word: INPUT on " + pots[k] + " (SOURCE)");
    }
    if (cutoff && reso && row.page != PageId::Motion
        && !(row.knobs[0] == "CUTOFF" && row.knobs[1] == "RESO" && is(row.knobs[2], {"TYPE", ""})))
        out.push_back("knob: " + row.knobs[0] + " / " + row.knobs[1] + " / " + row.knobs[2] + " (CUTOFF / RESO / TYPE)");
    for (unsigned k = 0; k < 3; ++k)
        if (row.keys[k] == "PREVIEW" && k != (row.stock_preview ? 2u : 1u)) out.push_back("key: PREVIEW on B" + std::to_string(k + 1));
    return out;
}

// What a Stage table breaks, a line each ("stage: FX on B1"); none when it keeps the rules above.
inline std::vector<std::string> stage_table_breaks(const StageGroups& g) {
    std::vector<std::string> out;
    int filter_group = -1, filter_at = -1, env_group = -1, env_at = -1, filters = 0;
    for (unsigned k = 0; k < 3; ++k) {
        const auto& group = g.groups[k];
        if (group.count > 5) out.push_back("stage: " + std::to_string(group.count) + " pages on B" + std::to_string(k + 1));
        for (unsigned n = 0; n < std::min<unsigned>(group.count, 5); ++n) {
            const auto kind = group.pages[n].kind;
            if (kind == StageKind::Fx && k != 2) out.push_back("stage: FX on B" + std::to_string(k + 1));
            if (kind == StageKind::Filter || kind == StageKind::KitFilter) {
                ++filters;
                if (kind == StageKind::Filter) { filter_group = int(k); filter_at = int(n); }
            }
            if (kind == StageKind::FiltEnv) { env_group = int(k); env_at = int(n); }
        }
    }
    if (filters > 1) out.push_back("stage: " + std::to_string(filters) + " filter pages");
    if (env_group >= 0 && (env_group != filter_group || env_at != filter_at + 1))
        out.push_back("stage: FILT ENV not just after FILTER");
    return out;
}

} // namespace melodee
