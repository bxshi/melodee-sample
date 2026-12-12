// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/features.h"
#include "melodee/shell/sequences.h"
#include <array>
#include <cstdint>
#include <string>

// The marks on B1-B3 (docs/superpowers/specs/2026-12-12-key-and-card-marks-design.md): which keys have a Shift job,
// decided from labels alone, and the SEQ pages' row. ui::soft_keys draws them, pages/common.h key_rows() and seq_keys()
// set them.
namespace melodee {

constexpr uint8_t no_dot = 0xff; // ui::SoftKeys::dot_at of a key none of whose pages is in view

// The widest a key's glyph, label, LED and arrow may be: a third of the screen less 2 px at each side. ui::soft_keys
// leaves the glyph out above it, the controls audit reports what is still wider.
constexpr float key_group_max = 320.0f / 3.0f - 4.0f;

// The keys with a Shift job, a bit each (B1 1, B2 2, B3 4): the Shift row's label is not empty, and is another than the
// page's own or has its `same_name` bit set (a job under the page's own word).
inline uint8_t shift_jobs(const std::array<std::string, 3>& now, const std::array<std::string, 3>& shift, uint8_t same_name = 0) {
    uint8_t out = 0;
    for (unsigned k = 0; k < 3; ++k)
        if (!shift[k].empty() && (shift[k] != now[k] || ((same_name >> k) & 1))) out = uint8_t(out | 1u << k);
    return out;
}

// B1-B3 on the SEQ pages (Scenes, Clips, Roll, Motion, MOD, MACRO): a key whose page is in view names it, another the
// page a press opens (Roll keeps its TRIG cards); dots under a key of two or more pages.
struct SeqRow {
    std::array<const char*, 3> labels;
    std::array<uint8_t, 3> dots, dot_at;
    int active;
};
// `held`: Seq held, over any page: where its keys go (shell/seq_layer.cpp), none of their pages in view.
inline SeqRow seq_row(const UiState& ui, const Pattern& pattern, bool held = false) {
    const PageId page = held ? PageId::Count : ui.page;
    const bool clips = page == PageId::Patterns, roll = page == PageId::Roll, motion = page == PageId::Motion, mod = page == PageId::ModPage;
    const bool macros = ui.mod_view == 1, scenes = sequences_on(ui) || page == PageId::Scenes; // the page open keeps its name
    SeqRow row {{clips || !scenes ? "CLIPS" : "SCENES", ui.trig_cards ? "TRIG" : "ROLL",
                 mod ? (macros ? "MACRO" : "MOD") : motion || motion_shown(ui, pattern) ? "MOTION" : ""},
                {uint8_t(scenes ? 2 : 0), 2, uint8_t((held ? full_features(ui) : mod_shown(ui)) ? 3 : 0)},
                {no_dot, no_dot, no_dot}, -1};
    if (clips || page == PageId::Scenes) { row.active = 0; row.dot_at[0] = clips ? 1 : 0; }
    else if (roll) { row.active = 1; row.dot_at[1] = ui.trig_cards ? 1 : 0; }
    else if (motion || mod) { row.active = 2; row.dot_at[2] = uint8_t(motion ? 0 : macros ? 2 : 1); }
    return row;
}

} // namespace melodee
