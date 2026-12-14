// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/engine/command.h"
#include "melodee/model/print.h"
#include "melodee/model/project.h"
#include "melodee/shell/ui_state.h"
#include <array>
#include <string>
#include <vector>

// What the MIDI FX jobs (Context::add_note_fx() and the rest) do to a track's chain, its cursor and the audio thread.
// Plain data, no Context, so the host tests run it. The chain stays packed: no empty slot before one in use (the
// project file keeps the slots up to the first empty one).
namespace melodee {

// An effect as it is added to track `t`, and what Erase + a knob goes back to. SCALE: Steps in a Chromatic project, else
// Convert (the pads play the project's scale already); HOME at the octave of the track's pads and, in Steps, MOVE back by
// the track's transpose, so that pad 1 plays the root.
NoteFxSlot start_note_fx(NoteFxKind kind, const Project& project, unsigned t);

// Each false, and the chain as it was, where it cannot be done.
bool insert_note_fx(NoteFxChain& chain, unsigned at, const NoteFxSlot& slot); // at most at its end; the rest one along
bool take_note_fx(NoteFxChain& chain, unsigned slot);                         // out; the rest close up
bool swap_note_fx(NoteFxChain& chain, unsigned slot, int way);                // with the one `way` from it

// The cursor's last place: the + after the effects, or the last effect of a full chain, which has no +.
unsigned note_fx_last(const NoteFxChain& chain);
// Every track's cursor within its chain, after anything that may have made one shorter.
void keep_note_fx_cursors(UiState& ui, const Project& project);

// Track `t`'s chain from `was` to `next` for the audio thread. One effect's values or bypass alone: just those, so a
// turn (and its undo) ends no note. Anything else: every slot again, the chain on at no moment when it is on at neither
// end (so a bypassed one ends no note), and off at none when it is on at both.
std::vector<Command> note_fx_commands(unsigned t, const NoteFxChain& was, const NoteFxChain& next);
// The project's key and scale, and the tracks on the Drums layout, for SCALE.
Command note_key_command(const Project& project);

// The first frozen track whose print holds a SCALE that is on and plays some key otherwise in a project of that root and
// scale (scale_changes()); -1 none.
int frozen_in_key(const Project& project, const std::array<TrackFreeze, track_count>& freeze, unsigned root, unsigned scale);

bool same_note_fx(const NoteFxChain& a, const NoteFxChain& b);
// An effect's name in a notice or an undo step, a plug-in's as one word (notice_name()).
std::string note_fx_name(const Project& project, const NoteFxSlot& slot);

} // namespace melodee
