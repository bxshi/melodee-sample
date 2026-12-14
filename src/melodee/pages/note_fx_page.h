// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Stage's MIDI FX page (shell/note_fx_view.h), as pages/stage_page.cpp hands it on: what it draws, and its keys.
// Those return false where Stage's own job stands.
#pragma once
#include "melodee/pages/common.h"
#include <sample_screen.h>

namespace melodee {

// Its sheet, its picker or the effect's full page, where one is open: all of the screen. `keys`: Stage's row.
bool draw_note_fx_over(ui::Paint& p, const Snapshot& s, const ui::SoftKeys& keys, const ui::Header& header);
void draw_note_fx(ui::Paint& p, const Snapshot& s); // the slots and the effect in hand, under Stage's keys and header
// An effect's own screen is in view and K1-K3 are its: nothing of Melodee's goes over it.
bool note_fx_screen_shown(const Snapshot& s);

bool note_fx_soft(Context& c, int key);
bool note_fx_wheel(Context& c, int delta);
void note_fx_push(Context& c);
void note_fx_nudge(Context& c, int way, const sample_screen_t* screen = nullptr); // `screen`: in place of the effect's own (a test's)

} // namespace melodee
