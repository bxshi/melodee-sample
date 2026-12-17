// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/ui_state.h"
#include "surface/controls.h"
#include <array>
#include <string>

// A device's options over the page (UiState::options; Ableton Move's Shift + the wheel's push, melodee/move/): a short
// list of what can be done with the thing chosen, so nothing is only on a key combination (Kerem, 2026-12-17). The
// wheel walks it, Push does the row (most close it; settings step on and stay; TRANSPOSE and LENGTH take the wheel
// until pushed again), B1 closes it. MIDI thread, under the shell's lock.
//
//   Browser   STAR / UNSTAR (the file under the cursor), SAVE SAMPLE, SAVE BANK (the bank in view), SAVE KIT
//   Punch     LATCH, the target (MASTER or TRACK), QUANTIZE, SNAP, TAIL
//   Slice     EXTRACT, SPLIT, MERGE, REMOVE ALL CUTS
//   Sample    CHOP, REVERSE, LOOP, LOOP LOCK, PLAY (One shot, Note On), TRIM, NORMALIZE, SAVE
//   Device    the Device View's item: SWAP, BYPASS, REMOVE; the arp or chords on or off; the plus: ADD EFFECT
//   KnobFx    ALL TRACKS (a kit's pads), BYPASS
//   MixPages  KNOB FX, PAD FX, FLEX BEAT: the pages behind the Mixer
//   Track     COLOUR, NAME, COPY, MOVE, PRINT, CLEAR, of `options_track`
//   Clip      STEP EDIT, ROLL, MOTION, MOD, HALF SPEED, DOUBLE SPEED, TRANSPOSE, LENGTH, SCENES
//   Song      MARKER, COPY PART, MOVE CLIP, INSERT SCENE
namespace melodee {

class Context;
struct Pattern;
struct Project;

enum class OptionJob : uint8_t {
    None, Star, SaveSample, SaveBank, SaveKit,
    Latch, Target, Quantize, Snap, Tail,
    Extract, Split, Merge, RemoveCuts,
    Chop, Reverse, Loop, LoopLock, PlayMode, Trim, Normalize,
    Swap, Bypass, Remove, AddEffect,
    AllTracks, KnobBypass, KnobFx, PadFx, FlexBeat,
    Colour, Name, CopyTrack, MoveTrack, Print, ClearTrack,
    StepEdit, Roll, Motion, Mod, HalfSpeed, DoubleSpeed, Transpose, Length, Scenes,
    Marker, CopyPart, MoveClip, InsertScene
};

constexpr unsigned options_most = 9;
struct OptionRows {
    std::array<std::string, options_most> names {};  // as it reads in full, a setting's value after its name
    std::array<uint8_t, options_most> value_at {};   // where that value starts in it, 0 none
    std::array<OptionJob, options_most> jobs {};
    unsigned count = 0;
};
// The rows of the sheet open, as the screen names them. `pattern` the clip in hand, for LENGTH's value.
OptionRows option_rows(const Project& project, const UiState& ui, const Pattern* pattern = nullptr);
const char* options_title(UiState::Options which); // "Pad", "Track" ...

void options_open(Context& c, UiState::Options which);
void options_open_here(Context& c);                  // Play's: the clip's on a SEQ editor, an effect's, the pad's or the sound's
void options_open_track(Context& c, unsigned track); // that track's, the one selected staying so
void options_follow(Context& c);                     // after a job: another page or track under the sheet closes it
void options_wheel(Context& c, int delta);
void options_push(Context& c);
// B1 closes it; Play, Stop, Shift and Push leave it open (Push acts as it is let go); any other button closes it and
// does its own job (false).
bool options_button(Context& c, SurfaceButton b);

} // namespace melodee
