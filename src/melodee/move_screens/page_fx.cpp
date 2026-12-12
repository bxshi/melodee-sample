// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The effects on the Move: Knob FX, Pad FX (the punches), Flex Beat, a chain's effects (a pad's, a track's, a bus's,
// the master's) and the master compressor.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/pages.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/pad_fx_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/sampler_common.h"
#include "melodee/engine/punch.h"
#include "melodee/shell/bindings.h"
#include <algorithm>

namespace melodee::move_screens {

namespace {

// Sixteen names as the pads sit (pad 1 bottom left), the one sounding inverted, the one waiting framed.
void name_grid(Screen& s, const std::array<std::string, 16>& names, int on, int waiting, int y = 0, int h = 52) {
    const int cw = 25, ch = h / 4 - 1;
    for (int k = 0; k < 16; ++k) {
        const int row = 3 - k / 4, col = k % 4, x = body_x + col * (cw + 1), cy = y + row * (ch + 1);
        if (k == on) s.fill(x, cy, cw, ch);
        else if (k == waiting) s.frame(x, cy, cw, ch);
        s.label(x, cy + (ch - 7) / 2, cw, fit_label(names[size_t(k)], cw), Align::Centre, k != on);
    }
}

std::string effect_name(const EffectSlot& slot) {
    return slot.used() ? std::string(effect_info(EffectKind(slot.kind)).name) : std::string();
}

} // namespace

// Knob FX: the effect turned to (a push loads it while it is another), A or B in hand, its cells.
void draw_knob_fx(Screen& s, const Snapshot& snap) {
    const auto& k = snap.project.knob_fx;
    const unsigned count = knob_fx_count(), cursor = std::min<unsigned>(snap.ui.knob_cursor, count - 1);
    rail(s, "KFX", k.editing ? "B" : "A", k.bypass ? "BYP" : number(int(cursor) + 1));
    if (knob_view(s, snap, "KFX")) return;
    const auto& entry = knob_fx_entry(cursor);
    const bool loaded = cursor == k.choice;
    title(s, name_case(entry.name).toStdString(), loaded ? number(int(cursor) + 1) + "/" + number(int(count)) : "PUSH");
    cells(s, body_x, 11, body_w, 44, knob_cells(snap));
    detail(s, snap.track().engine == EngineKind::Sampler ? track_name(snap, snap.ui.track) : "Tracks", k.bypass ? "BYPASS" : "A TO B");
}

// Pad FX: the bank's sixteen punches as the pads sit, those sounding inverted.
void draw_punch(Screen& s, const Snapshot& snap) {
    const unsigned bank = snap.project.punch_bank % punch_banks;
    static const char* const banks[] {"MLD1", "MLD2", "MPC"};
    rail(s, "PFX", {}, banks[bank]);
    if (knob_view(s, snap, "PFX")) return;
    std::array<std::string, 16> names;
    int on = -1;
    for (unsigned n = 0; n < 16; ++n) {
        const int kind = punch_on_pad(bank, n);
        if (kind < 0) continue;
        names[n] = punch_title(PunchKind(kind));
        if (snap.ui.punch_sounding(kind)) on = int(n);
    }
    name_grid(s, names, on, -1, 0, 52);
    detail(s, snap.project.punch_target == 0 ? "Master" : track_name(snap, snap.ui.track), snap.project.punch_quantize ? "" : "Q OFF");
}

// Flex Beat: its sixteen as the pads sit, the one playing inverted, the one chosen (waiting for its sixteenth) framed.
void draw_flex(Screen& s, const Snapshot& snap) {
    const auto& f = snap.project.flex;
    rail(s, "FLEX", snap.flex_playing ? number(int(snap.flex_playing) + 1) : "", f.mode ? "LOOP" : "1SHT");
    if (knob_view(s, snap, "FLEX")) return;
    std::array<std::string, 16> names;
    for (unsigned n = 0; n < flex_pads; ++n) names[n] = flex_beat(n).name;
    name_grid(s, names, int(snap.flex_playing), snap.ui.flex_chosen && snap.ui.flex_chosen != snap.flex_playing ? int(snap.ui.flex_chosen) : -1, 0, 52);
    detail(s, snap.playing ? name_case(flex_beat(snap.flex_playing).name).toStdString() : "Press Play", f.quantize ? "Q" : "");
}

// A chain (Pad FX, a track's FX, a bus's, the master's): its effects along the top as the Device View draws them,
// the one in hand inverted, its name, its cells.
void draw_chain(Screen& s, const Snapshot& snap) {
    if (snap.ui.fx_panel && own_picture(s, snap)) return; // an effect's full page drawn for the Move (a Schwung effect's)
    const auto look = page_look(snap);
    const auto& ui = snap.ui;
    const auto& t = snap.track();
    const unsigned chain = page_chain(snap.project, ui); // the chain the page edits, as its bindings read it
    std::string where = track_name(snap, ui.track);
    if (ui.page == PageId::PadFx && t.engine == EngineKind::Sampler) where = kit_pad_name(snap, t.last_pad);
    else if (chain >= bus_chain(0) && chain < master_chain) where = std::string("Bus ") + char('A' + (chain - bus_chain(0)));
    else if (chain == master_chain) where = "Master";
    else if (ui.fx_loop >= 0) where = "Loop " + number(ui.fx_loop + 1);
    else if (chain == input_chain) where = "Input";
    else if (ui.fx_sub >= 0) where = "Submix " + number(ui.fx_sub + 1);
    const Chain& c = snap.project.chain(chain);
    const unsigned cursor = std::min<unsigned>(ui.fx_cursor[UiState::cursor_of(chain)], c.size - 1);
    rail(s, "FX", number(int(cursor) + 1), look.tag);
    if (knob_view(s, snap, "FX")) return;
    int x = body_x;
    for (unsigned n = 0; n < c.size && x < width; ++n) {
        const bool on = n == cursor, used = c.slots[n].used();
        if (!used && n > c.count()) break; // the plus after the last, then nothing
        const std::string word = used ? fit_label(effect_name(c.slots[n]), 18) : "+";
        const int w = std::min(text_width(word, Face::Narrow), 18) + 4;
        if (on) s.fill(x, 0, w, 9);
        else if (used && c.slots[n].bypass) { s.dotted_h(x, 0, w); s.dotted_h(x, 8, w); }
        else s.frame(x, 0, w, 9);
        s.text(x + 2, 1, std::string(fitting(word, w - 4, Face::Narrow)), Face::Narrow, 1, !on);
        x += w + 1;
    }
    const auto& slot = c.slots[cursor];
    s.name(body_x + 1, 11, body_w - 1, slot.used() ? name_case(effect_name(slot)).toStdString() + (slot.bypass ? " (off)" : "") : "Add an effect");
    cells(s, body_x, 20, body_w, 34, knob_cells(snap));
    detail(s, where, "");
}

} // namespace melodee::move_screens
