// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/project_store.h"
#include "melodee/shell/ui_state.h"
#include <cstdint>

// The Set Overview (PageId::Overview; Ableton Move's Shift + Step 1, docs/MOVE_CONTROLS.md, Kerem's mockup
// docs/ui/projects.png): the projects and folders of the folder in view on 32 pads a page, each keeping its pad as a
// Set keeps its slot (ProjectEntry::pad, the folder's `.move-pads`). A pad picks (pulsing); Back (B1) or a track
// button opens the one picked, a folder goes in, an empty pad makes a new project that takes that pad at its first
// save. The wheel walks the pads with something on them, Plus / Minus the pages; the wheel's push (B2) opens the
// picked one's sheet, the Project page's. Copy held + two pads copies a project onto an empty pad; Delete held + a
// pad (or Delete, the one picked) asks, the pad again (or the push) deletes. A pad held + the Volume knob turns the
// open project's every track; Play opens the picked one and plays it, the overview staying. Each way out that opens
// another project or makes a new one does as the Project list's LOAD and NEW (pages/project_page.cpp): the open project
// saved first where autosave is on, and asked about first where its changes would go (Autosave Off, no file yet, a save
// that came late), the Project list's question; its yes goes on as asked (overview_yes), its No leaves all as it was.
// MIDI thread.
namespace melodee {

class Context;

constexpr unsigned overview_pads = 32;

// The entry on pad `pad` (page * 32 + pad) of the view, or null.
const ProjectEntry* overview_entry(const ProjectStore::View& v, int pad);

void overview_open(Context& c);                             // the folder in view's, the open project picked
void overview_pick(Context& c, unsigned pad);               // a pad (0-31) of the page in view
void overview_wheel(Context& c, int delta);                 // the next or previous pad holding something
void overview_page_step(Context& c, int way);               // Plus / Minus: the next or previous 32
void overview_enter(Context& c, int track = -1);            // Back, or a track button (`track` the one it selects)
void overview_options(Context& c);                          // the push, Shift + a pad: the picked one's sheet
void overview_copy(Context& c, unsigned from, unsigned to); // pads (0-31) of the page in view
void overview_delete(Context& c, unsigned pad);             // asks; the same pad again deletes
void overview_confirm(Context& c);                          // the push while Delete asks: deleted
void overview_volume(Context& c, int delta);
void overview_preview(Context& c);
void overview_tick(Context& c);                             // a project Play opened, played once in if it came in here
// The yes (`kit`: KIT) of a question one of the above asked (shell/ask.cpp): the way out it asked about, gone on with.
// False when the question was not the Overview's.
bool overview_yes(Context& c, UiState::Ask kind, bool kit = false);

} // namespace melodee
