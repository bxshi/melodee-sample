// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// What opening the card's plug-ins once found, kept on the card so the picker's lists need not open them again at the
// next start: Melodee/Plugin Data/plug-in-index.txt. A line a file: its path from the card's top, the size and time it
// had, what it is, whether it stopped Melodee while it was opened, and how many lines follow, one for each plug-in in
// it. It may be deleted: the plug-ins are looked at again. Beside it, plug-in-opening.txt names the one being looked
// at; one still named there at a start stopped Melodee (PluginRack::load_index()). The app's own rack alone has these
// files (PluginRack::keep_index()). Plain C++, no JUCE: the host tests read it too.
#pragma once
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_watch.h"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace melodee {

struct PluginClass { int32_t id = 0; std::string name; int8_t instrument = 0, note_fx = 0; };
struct PluginKnown {
    std::string path, name; // the path absolute, as PluginFile::path
    int8_t instrument = 0, note_fx = 0;
    bool stopped = false;   // opening it stopped Melodee: nothing else is known of it
    FileStamp stamp;        // its library's when it was opened
    std::vector<PluginClass> classes;
};

inline std::string plugin_data_file(const std::string& card_top, const char* name) {
    return (std::filesystem::path(card_top) / "Melodee" / "Plugin Data" / name).string();
}
inline std::string plugin_index_file(const std::string& card_top) { return plugin_data_file(card_top, "plug-in-index.txt"); }
inline std::string plugin_opening_file(const std::string& card_top) { return plugin_data_file(card_top, "plug-in-opening.txt"); }

// A path as a line of these files has it, from the card's top; empty for one a line cannot hold (a tab or a new line
// in it) and one off the card.
inline std::string card_line_path(const std::string& path, const std::string& card_top) {
    const std::string line = std::filesystem::path(path).lexically_relative(card_top).generic_string();
    return line.find_first_of("\t\r\n") == std::string::npos ? folder_path_in(line) : std::string();
}

// A small file of the card, whole; empty when there is none. False: there is one, and it could not be read.
inline bool read_card_text(const std::string& path, std::string& text) {
    namespace fs = std::filesystem;
    text.clear();
    std::error_code e;
    const auto status = fs::status(path, e);
    if (status.type() == fs::file_type::not_found) return true;
    const auto size = fs::file_size(path, e);
    if (e) return false;
    std::ifstream in(path, std::ios::binary);
    text.assign(std::istreambuf_iterator<char>(in), {});
    return in.is_open() && text.size() == size;
}

constexpr std::string_view plugin_index_head = "plug-ins 1"; // another number: another version's, not read

inline std::string plugin_index_text(const std::vector<PluginKnown>& known, const std::string& card_top) {
    auto word = [](std::string s) { for (char& c : s) if (c == '\t' || c == '\r' || c == '\n') c = ' '; return s; };
    auto number = [](int64_t n) { return std::to_string(n) + "\t"; };
    std::string out = std::string(plugin_index_head) + "\n";
    for (const auto& k : known) {
        const std::string path = card_line_path(k.path, card_top);
        if (path.empty()) continue;
        out += "file\t" + path + "\t" + number(k.stamp.size) + number(k.stamp.time) + number(k.instrument) + number(k.note_fx) + number(k.stopped) + number(int64_t(k.classes.size())) + word(k.name) + "\n";
        for (const auto& c : k.classes) out += "has\t" + number(c.id) + number(c.instrument) + number(c.note_fx) + word(c.name) + "\n";
    }
    return out;
}

// A line that is none of these, or is cut short, is passed over; a file without all its plug-ins is left out.
inline std::vector<PluginKnown> plugin_index_in(std::string_view text, const std::string& card_top) {
    std::vector<PluginKnown> out;
    bool first = true, filling = false; // filling: `has` lines are the last file's, `wanted` of them
    size_t wanted = 0;
    auto filled = [&] { if (filling && out.back().classes.size() != wanted) out.pop_back(); filling = false; };
    for (size_t end; (end = text.find('\n')) != std::string_view::npos;) {
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end + 1);
        if (first) { if (line != plugin_index_head) return out; first = false; continue; }
        std::vector<std::string> part;
        for (size_t from = 0; from <= line.size();) {
            const size_t tab = std::min(line.find('\t', from), line.size());
            part.emplace_back(line.substr(from, tab - from));
            from = tab + 1;
        }
        bool good = true;
        auto number = [&](size_t n, int64_t low, int64_t high) {
            char* stop = nullptr;
            errno = 0;
            const long long value = std::strtoll(part[n].c_str(), &stop, 10);
            good = good && !part[n].empty() && !*stop && !errno && value >= low && value <= high;
            return good ? int64_t(value) : 0;
        };
        if (part[0] == "file") {
            filled();
            PluginKnown k;
            const std::string path = part.size() == 9 ? folder_path_in(part[1]) : std::string();
            if (path.empty()) continue;
            k.path = (std::filesystem::path(card_top) / path).string(); k.name = part[8];
            k.stamp.size = number(2, 0, INT64_MAX); k.stamp.time = number(3, INT64_MIN, INT64_MAX);
            k.instrument = int8_t(number(4, -1, 1)); k.note_fx = int8_t(number(5, -1, 1)); k.stopped = number(6, 0, 1) != 0;
            wanted = size_t(number(7, 0, INT32_MAX));
            if (good) { out.push_back(std::move(k)); filling = true; }
        } else if (part[0] == "has" && filling) {
            PluginClass c;
            good = part.size() == 5;
            if (good) { c.id = int32_t(number(1, INT32_MIN, INT32_MAX)); c.instrument = int8_t(number(2, 0, 1)); c.note_fx = int8_t(number(3, 0, 1)); c.name = part[4]; }
            if (good) out.back().classes.push_back(std::move(c));
        }
    }
    filled();
    return out;
}

} // namespace melodee
