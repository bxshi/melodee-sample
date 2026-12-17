// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/pages/page.h"
#include "melodee/ui/chrome.h"

// Each page file defines one of these; pages.cpp maps PageId to them.
namespace melodee {
// Shift + Push on Song: a marker at the cursor, or its next name (the one
// place Shift + Push is not Back; Kerem's choice).
void song_marker(Context& c);
// Song's printed buttons, with no Shift and the export sheet closed (shell/shell.cpp):
// Chop splits the clip at the cursor, Erase deletes it, Note Repeat repeats it to the next marker.
void song_chop(Context& c);
void song_erase(Context& c);
void song_copy(Context& c); // Shift + Erase: the clip after itself, as DUPLICATE
// In hand on Song, for Push or B3 PLACE to place at the cursor, again and again, until B1 CANCEL, Erase or another page:
void song_copy_bars(Context& c);                   // Shift + Erase with a loop range: its bars (issue 60)
void song_insert_sequence(Context& c, unsigned n); // the Menu on Sequences: sequence n, Song opened at its end (issue 129)
void song_move_clip(Context& c);                   // the Menu on Song: the clip at the cursor in hand, to move (issue 121)
void song_copy_part(Context& c);                   // the Menu on Song: the part at the cursor, on every track (issue 129)
// The clip on lane `from_track` at bar `from_bar` copied onto lane `to_track` at `to_bar` (a device's Copy held + two
// pads); onto another track's lane its pattern goes too, into that track's first empty one. False when none moved.
bool song_copy_clip(Context& c, unsigned from_track, unsigned from_bar, unsigned to_track, unsigned to_bar);
void song_view_all(Context& c);  // PAD BANK tap on Song: every lane at once, or the selected track's again (issue 60)
// Erase tapped and Shift + Erase on the page in view (shell/erase_copy.h): a chain's effect in focus out, or again
// after itself; the project under Project's cursor deleted (asked first) or duplicated. False with nothing there.
bool chain_erase(Context& c);
bool chain_copy(Context& c);
bool note_fx_erase(Context& c); // the same on Stage's MIDI FX (pages/note_fx_page.cpp)
bool note_fx_copy(Context& c);
bool project_erase(Context& c);
bool project_copy(Context& c);
// B3 on the Project list's questions (UiState::Ask::DeleteProject, RevertProject, LoadLoses): the job asked about.
void project_ask_yes(Context& c, UiState::Ask kind);
// The Project list's folder listed: the cursor onto the entry it was to land on (Context::project_row_path).
void project_listed(Context& c);
// Project's list up a folder (BACK, Shift + Push), on the folder it came out of: from the list's top to the card's
// own top (":card"); false at the card's top or the internal drive's, where BACK leaves the list.
bool project_folder_up(Context& c);
void song_repeat(Context& c);
// Loop: the brace on the clip's bars, or off. False when there was nothing to do.
bool song_loop(Context& c);
extern const PageSpec stage_page, keys_page, sounds_page, edit_page, roll_page, motion_page, patterns_page, song_page, input_config_page,
    rack_page, bus_page, master_page,
    pads_page, samples_page, chop_page,
    record_page, project_page, tempo_page,
    pad_edit_page, play_edit_page, envelope_page, filter_page, follow_page, cloud_page, layers_page, mod_page, scenes_page,
    punch_page, settings_page, system_page, pad_fx_page, time_correct_page, step_edit_page,
    pad_mix_page, pad_filter_page, filter_env_page, knob_fx_page, compressor_page, flex_beat_page,
    fader_page, midi_config_page, card_access_page, looper_page, plugins_page,
    plugin_presets_page, print_page, auto_sample_page, stems_page,
    mixer_page, overview_page, workflow_page, usb_device_page, modules_page, network_page;
// A step button of the bar in view (step 0-15), as Step Edit's STEPS pads: a note put on its press, cleared by
// its tap (a device with step buttons of its own: Ableton Move, melodee/move/); and a step held turned by the wheel.
void step_button(Context& c, unsigned step, uint8_t velocity, bool down);
// Chop's slice in hand cut in two, or joined to the one before (Shift + B2, Shift + B3; a device's Slice options).
void chop_split(Context& c);
void chop_merge(Context& c);
bool step_held_wheel(Context& c, int delta);
// Chop's B3 TO PADS (D10-C, shell/slices_to_pads.h): tapped, the slices laid the way picked last; held, the sheet.
void chop_to_pads_now(Context& c);
void chop_to_pads_sheet(Context& c);
// Shift + pad on Samples: the file under the cursor onto the next empty pad (false elsewhere).
bool samples_shift_pad(Context& c);
// The sampler's ten pages share their soft keys: B1 / B2 / B3 their groups, as the MPC (sampler_common.cpp, shell/sampler_map.h).
ui::SoftKeys sampler_keys(PageId page, juce::Colour colour);
void sampler_soft(Context& c, int key);
}
