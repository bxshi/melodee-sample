// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Song's export (parity phase 6), as Akai's song_mode page has it: B1
// on Song opens it; B1 Cancel, B2 Audio mixdown (the Name sheet, then
// shell/render.cpp plays the song into a WAV file), B3 New pattern.
//
// Song -> new pattern: the first pattern number empty on every track and
// used by no clip takes, track by track, the song's clips laid end to end
// (each clip its pattern repeated from the clip's start, muted clips left
// out) for the song's length, at most 128 bars. One undo. Motion and the
// song's punches stay in the song (a pattern holds neither).
//
// MPC 3 project: the project as MPC 3 opens it (MPC One, Live, Key, X, the
// MPC 3 app), Melodee/MPC 3/<name>.xpj on the card (shell/mpc3_export.h): the
// kits, their patterns, the song, the prints. Ableton Live Set (the wheel's
// last): the project as Live 12.1 or later opens it, Melodee/Ableton/<name>
// Project/ (shell/live_export.h): each pattern a Session View clip, the song
// in Arrangement View, kits as Drum Racks, plug-in tracks as their notes and
// their prints.
#include "melodee/model/slice_hits.h"
#include "melodee/model/song_flatten.h"
#include "melodee/shell/context.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/pattern_name.h"
#include <filesystem>
#include <algorithm>

namespace melodee {

// The project's bytes for the MPC 3 and Live Set exports. Neither plays a slice of a pad's chop from a note: slice hits
// (issue 24) go onto free pads of their kit first, in copies (model/slice_hits.h), the project as it is. How many found
// no free pad.
std::vector<uint8_t> Context::export_bytes(unsigned& left) {
    PluginStates states;
    if (plugins) states = plugins->states();
    left = 0;
    if (!any_slice_hits(patterns)) return melodee::save_project(project, patterns, &states, &prints);
    auto laid = std::make_unique<Project>(project);
    auto bank = std::make_unique<PatternBank>(patterns);
    left = lay_slice_hits(*laid, *bank, [this](unsigned sample) -> const Slices& { return live_chop(sample); });
    return melodee::save_project(*laid, *bank, &states, &prints);
}

// The export just handed over: the header's job pill shows it while it runs (Context::job_tick); slice hits that found no
// free pad (each plays its whole pad in the export) are said here, as a count of the pads short.
static void exporting_note(Context& c, unsigned left) {
    if (left) c.notice(ui::Icon::Pads, std::to_string(left) + (left == 1 ? " pad short" : " pads short"));
}

// The export, handed to the store's thread.
static void hand_over(ProjectStore& store, bool live, const std::string& path, std::vector<uint8_t> bytes, const std::string& name) {
    if (live) store.export_live(path, std::move(bytes), name);
    else store.export_mpc3(path, std::move(bytes), name);
}

void Context::song_export_soft(int key) {
    ui.song_export = false;
    if (key == 1) { // roadmap P4: the wheel picked what (a MIDI file needs no song: the patterns playing then)
        if (!project.song.length() && ui.export_kind < export_kinds::midi) { notice(ui::Icon::Ban, "Song empty", "Mixdown: the song is empty"); return; }
        open_name(NameTarget::Mixdown, project.name[0] ? project.name : "Song", sizeof(project.name) - 1, false);
    }
    if (key == 2) song_to_pattern();
}

// Plug-in tracks go to MPC 3 and to Live as their prints: each one with notes is printed first (the print engine skips
// a pattern whose print is up to date), a track at a time, then the export starts (export_tick()).
void Context::export_project(const std::string& name, bool live) {
    if (!store) return;
    if (store->exporting() || export_waiting) { notice(ui::Icon::Ban, "Export busy"); return; }
    uint32_t tracks = 0;
    for (unsigned t = 0; t < track_count; ++t) {
        if (project.tracks[t].engine != EngineKind::Plugin) continue;
        for (const auto& pattern : patterns.at[t]) if (!pattern.empty()) { tracks |= 1u << t; break; }
    }
    if (tracks && printer) {
        if (project_path.empty()) { notice(ui::Icon::Ban, "Save first"); return; } // its prints go beside the project
        export_name = name;
        export_live = live;
        export_pending = tracks;
        export_printing = -1;
        export_waiting = true; // the header's job pill shows it while it runs (Context::job_tick)
        return;
    }
    unsigned left = 0;
    hand_over(*store, live, project_path, export_bytes(left), name);
    exporting_note(*this, left);
}

void Context::export_tick() {
    if (!export_waiting || !printer || !store) return;
    if (printer->busy()) return; // ours, or a freeze's: its turn first
    if (export_printing >= 0) { export_printing = -1; return; } // ours finished: its results are taken on the next pass
    if (export_pending) {
        unsigned t = 0;
        while (!((export_pending >> t) & 1)) ++t;
        PrintJob job;
        job.project_path = project_path;
        job.track = t;
        for (unsigned p = 0; p < pattern_count; ++p)
            if (!patterns.at[t][p].empty()) job.patterns.push_back(uint8_t(p));
        job.project = std::make_unique<Project>(project);
        job.bank = std::make_unique<PatternBank>(patterns);
        if (plugins) job.states = plugins->states();
        if (library) job.card_top = library->card();
        job.known = prints;
        if (!printer->start(std::move(job))) return; // busy after all: the next pass
        export_pending &= ~(1u << t);
        export_printing = int(t); // the header's job pill shows it while it runs (Context::job_tick)
        return;
    }
    export_waiting = false;
    unsigned left = 0;
    hand_over(*store, export_live, project_path, export_bytes(left), export_name);
    exporting_note(*this, left);
}

void Context::song_to_pattern() {
    const auto& song = project.song;
    unsigned bars = song.length();
    if (!bars) { notice(ui::Icon::Ban, "Song empty"); return; }
    bool cut = bars > max_bars;
    bars = std::min(bars, max_bars);
    uint32_t bar = project.bar_ticks();
    int column = -1;
    for (unsigned p = 0; p < pattern_count && column < 0; ++p) {
        bool free = true;
        for (unsigned t = 0; t < track_count && free; ++t) free = patterns.at[t][p].empty();
        for (unsigned n = 0; n < song.count && free; ++n) free = song.clips[n].pattern != p;
        if (free) column = int(p);
    }
    if (column < 0) { notice(ui::Icon::Ban, "No empty clip"); return; }
    Edit edit;
    edit.what = "Song to " + pattern_name(unsigned(column));
    edit.track = ui.track;
    edit.column = int16_t(column);
    bool full = false;
    for (unsigned t = 0; t < track_count; ++t) {
        Pattern out;
        bool any = flatten_lane(song, t, patterns.at[t], bar, bars, out, full);
        if (!any) continue;
        edit.column_before.emplace_back(uint8_t(t), patterns.at[t][size_t(column)]);
        edit.column_after.emplace_back(uint8_t(t), std::move(out));
    }
    if (edit.column_after.empty()) { notice(ui::Icon::Ban, "No notes"); return; }
    for (const auto& [t, value] : edit.column_after) restore_pattern(t, unsigned(column), value);
    std::string what = edit.what;
    if (!edits.push(std::move(edit))) return;
    dirty = true;
    const std::string to = pattern_name(unsigned(column)); // "B5 · 128 bars": the song was longer; "notes full": some left out
    notice(ui::Icon::Pattern, cut ? to + " \xc2\xb7 128 bars" : full ? to + " \xc2\xb7 notes full" : what);
}

} // namespace melodee
