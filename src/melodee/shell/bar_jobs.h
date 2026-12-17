// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>

// A bar of the selected track's pattern at once: sixteen steps of its Q, as a device with step buttons shows
// one (Ableton Move's Loop Mode, docs/MOVE_CONTROLS.md, Steps; melodee/move/). Each is one undo step and is
// sent to the audio thread. Bar 0 is the pattern's first.
namespace melodee {

class Context;

unsigned bar_span(const Context& c); // the ticks of one bar of sixteen steps of the pattern's Q

void bar_velocity(Context& c, unsigned bar, int by);     // every note's velocity by `by` (1..127)
void bar_length(Context& c, unsigned bar, int tenths);   // every note's length by tenths of a step
void bar_transpose(Context& c, unsigned bar, int semitones); // a synth's keys; a kit pad's pitch
void pattern_transpose(Context& c, int semitones);           // the same on every note of the pattern; the undo step is the caller's
void bar_nudge(Context& c, unsigned bar, int ticks);     // every note moved within the pattern
void bar_clear(Context& c, unsigned bar);                // every note out
void bar_copy(Context& c, unsigned from, unsigned to);   // the bar's notes onto another, the pattern grown to hold it
// `key` (a kit pad's note, or a synth's key) on every step of the bar; on every one already: off from all.
void bar_note(Context& c, unsigned bar, int key, uint8_t velocity);
// The pattern's length from its first bar through `last` (Loop Mode's two steps, its double press: one bar).
// From a later bar the shell has no loop of its own: false, said in a notice.
bool bar_loop(Context& c, unsigned first, unsigned last);

} // namespace melodee
