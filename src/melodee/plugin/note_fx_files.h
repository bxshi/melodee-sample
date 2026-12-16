// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Which plug-ins of the card the MIDI FX picker lists: those that say they are MIDI FX (PluginFile::note_fx: a CLAP
// with the note-effect feature, a VST2 that sends MIDI and is no synth) and those marked by hand, then ALL PLUG-INS,
// a row that opens the Plugins folder as the other pickers list it. One picked there is marked. The marks are a file on
// the card, Melodee/Plugin Data/midi-fx.txt, a line each: the plug-in's path from the card's top and, after a tab, its
// id in a bundle of several (left out: 0). One whose path a line cannot hold is not marked. Plain C++, no JUCE: the rack (plugin/plugin_rack.h) and the host tests read it.
#pragma once
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_index.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace melodee {

struct NoteFxMark {
    std::string path; // absolute, as PluginFile::path
    int32_t id = 0;
    bool operator==(const NoteFxMark& o) const { return path == o.path && id == o.id; }
};

inline std::string note_fx_marks_file(const std::string& card_top) {
    return plugin_data_file(card_top, "midi-fx.txt");
}

inline std::string note_fx_marks_text(const std::vector<NoteFxMark>& marks, const std::string& card_top) {
    std::string out;
    for (const auto& m : marks) {
        const std::string path = card_line_path(m.path, card_top);
        if (path.empty()) continue;
        out += path;
        if (m.id) out += "\t" + std::to_string(m.id);
        out += "\n";
    }
    return out;
}

// A line that leads out of the card is left out.
inline std::vector<NoteFxMark> note_fx_marks_in(std::string_view text, const std::string& card_top) {
    std::vector<NoteFxMark> out;
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t tab = std::min(line.find('\t'), line.size());
        const std::string path = folder_path_in(std::string(line.substr(0, tab)));
        if (path.empty()) continue;
        NoteFxMark m;
        m.path = (std::filesystem::path(card_top) / path).string();
        if (tab < line.size()) m.id = int32_t(std::strtol(std::string(line.substr(tab + 1)).c_str(), nullptr, 10));
        out.push_back(std::move(m));
    }
    return out;
}

// Marked, or no longer. False when it was so already, or its path is one a line cannot hold.
inline bool mark_note_fx(std::vector<NoteFxMark>& marks, const PluginFile& file, bool on) {
    const NoteFxMark mark {file.path, file.id};
    const auto at = std::find(marks.begin(), marks.end(), mark);
    if (on == (at != marks.end())) return false;
    if (on && file.path.find_first_of("\t\r\n") != std::string::npos) return false;
    if (on) marks.push_back(mark);
    else marks.erase(at);
    return true;
}

// Why it cannot go in a MIDI FX slot, for its row; empty when it can. Melodee takes no notes from these formats yet; a
// device's own kind says itself which are MIDI FX (a Schwung MIDI effect).
inline std::string note_fx_why(const PluginFile& file) {
    if (file.folder || !file.why.empty()) return file.why;
    switch (file.format) {
    case PluginFormat::Clap: case PluginFormat::Vst2: return {};
    case PluginFormat::Vst3: return "VST3: not yet";
    case PluginFormat::Lv2: return "LV2: not yet";
    case PluginFormat::Vst2Arm32: return "32-bit: not yet";
    case PluginFormat::Device: return file.note_fx == 1 ? std::string() : "Not a MIDI FX";
    }
    return "Not yet";
}

// Why it cannot be an instrument or an effect in a chain, for its row; empty when it can: a device's MIDI FX goes in
// a MIDI FX slot alone.
inline std::string insert_why(const PluginFile& file) {
    if (file.folder || !file.why.empty()) return file.why;
    return file.format == PluginFormat::Device && file.note_fx == 1 ? "MIDI FX only" : std::string();
}

// Whether opening it once can tell if it is a MIDI FX: not one that is an instrument by its own folder's word, nor a
// device's own (its kind said so when it was listed).
inline bool note_fx_unknown(const PluginFile& file) {
    return !file.folder && file.format != PluginFormat::Device && note_fx_why(file).empty()
           && (file.format == PluginFormat::Clap || file.instrument != 1);
}

// The picker's rows, of `files` (a bundle's plug-ins each on its own), in their order; ALL PLUG-INS last.
inline std::vector<PluginFile> note_fx_rows(const std::vector<PluginFile>& files, const std::vector<NoteFxMark>& marks, const std::string& plugins) {
    std::vector<PluginFile> out;
    for (PluginFile f : files) {
        if (f.folder || !note_fx_why(f).empty()) continue;
        f.marked = f.note_fx != 1 && std::find(marks.begin(), marks.end(), NoteFxMark {f.path, f.id}) != marks.end();
        if (f.note_fx == 1 || f.marked) out.push_back(std::move(f));
    }
    PluginFile all;
    all.path = plugins; all.name = "ALL PLUG-INS"; all.folder = true;
    out.push_back(std::move(all));
    return out;
}

// The list is put in order again as its plug-ins are opened, between one look of the shell at it and the next: `seen`
// its rows as the cursor was on them, path and id. The row now the one at `cursor` there, -1 gone. `sorting` false, any
// other list: by its place.
using PluginRowsSeen = std::vector<std::pair<std::string, int32_t>>;
inline int seen_row(const std::vector<PluginFile>& files, const PluginRowsSeen& seen, size_t cursor, bool sorting) {
    if (!sorting) return cursor < files.size() ? int(cursor) : -1;
    if (cursor >= seen.size()) return -1;
    for (size_t n = 0; n < files.size(); ++n) if (files[n].path == seen[cursor].first && files[n].id == seen[cursor].second) return int(n);
    return -1;
}

} // namespace melodee
