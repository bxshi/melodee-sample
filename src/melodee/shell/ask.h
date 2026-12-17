// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include "melodee/shell/ui_state.h"
#include "surface/controls.h"
#include <string>

// Questions asked before an erase, as the MPC asks them: B1 Cancel, B3 Do
// it. While one is open the other controls wait, except Play and Stop.
namespace melodee {

class Context;
struct HeldLeave;

// Questions about what undo restores (D1-A): asked by the stock profile only (`stock`, asks_before_undoable()).
// Elsewhere ask() does it at once and says what went, with the undo keys (Context::undo_notice).
inline bool undo_restores(UiState::Ask kind) {
    using A = UiState::Ask;
    return kind == A::EraseKeyEvents || kind == A::EraseLane || kind == A::ClearPattern || kind == A::ErasePunches
        || kind == A::ClearTrack || kind == A::ReplacePlugin || kind == A::Rechop;
}
inline bool acts_at_once(UiState::Ask kind, bool stock) { return !stock && undo_restores(kind); }

void ask(Context& c, UiState::Ask kind, int target);

// Task 8F: a way out of the open project (the Project list's LOAD, NEW and its KIT, the Set Overview's open, Play and
// empty pad, LEARN's lesson) goes on only once the project is on the card, and is asked about only once no save of it
// is on its way (fix round 1: a question's yes never runs ahead of a save that may yet be refused). True: go on now
// (nothing to save, nothing on its way, or its yes leaving the changes). False: asked (where the changes would go;
// NEW always), held until its save, or a save already on its way, ends (leave_tick()); or refused, another way out
// being held already ("Still saving"), so a press meanwhile neither leaves twice nor changes what was asked.
bool leave_saved(Context& c, const HeldLeave& leave);
// Each tick, after the store's news (Context::save_ends()): the way out held is decided as leave_saved() decides it,
// now that the save has ended: goes on once its save is written (its question's yes, nothing saved twice; changed
// again meanwhile: saved again first, once), or asks its question where the card refused it or the changes would go
// (as a late save asks: leave without saving, or stay), never while another question is open.
void leave_tick(Context& c);
// A press while a question is open: true when it was taken (answered or
// ignored), false for the ones that still do their job (Play, Stop).
bool ask_button(Context& c, SurfaceButton button);
// What the open question asks ("Erase A03 events?"), and how much Do it
// erases ("12 events in P1"; `pattern` is the selected track's playing one).
std::string ask_title(const Project& project, const UiState& ui);
std::string ask_detail(const Project& project, const UiState& ui, const Pattern& pattern);

} // namespace melodee
