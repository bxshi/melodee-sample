// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/whole_file.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace melodee {

// Strips any `usb_host_boot=...` lines from a settings file's text while preserving every other line verbatim.
// Sets `last_boot_val` to the parsed value of the last `usb_host_boot=` line found (false if none).
// Returns true if at least one `usb_host_boot=` line was removed.
inline bool strip_usb_host_boot_lines(const std::string& text, std::string& cleaned, bool& last_boot_val) {
    cleaned.clear();
    cleaned.reserve(text.size());
    last_boot_val = false;
    bool found = false;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t nl = text.find('\n', pos);
        const size_t end = (nl == std::string::npos) ? text.size() : nl;
        std::string line = text.substr(pos, end - pos);
        const bool had_nl = (nl != std::string::npos);
        std::string trimmed = line;
        if (!trimmed.empty() && trimmed.back() == '\r') trimmed.pop_back();
        if (trimmed.rfind("usb_host_boot=", 0) == 0) {
            last_boot_val = std::atoi(trimmed.c_str() + 14) != 0;
            found = true;
        } else {
            cleaned += line;
            if (had_nl) cleaned.push_back('\n');
        }
        if (!had_nl) break;
        pos = nl + 1;
    }
    return found;
}

// Atomically removes only `usb_host_boot=` lines from `path`, preserving start=, last=, and all other
// settings lines verbatim (including external edits made while the card was away).
// Returns true if the file is missing, had no `usb_host_boot=` line, or was updated atomically on disk.
inline bool clear_usb_host_boot_file(const std::string& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return !ec;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    const std::string before((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.eof() && in.fail()) return false;
    in.close();
    std::string cleaned;
    bool last_boot_val = false;
    if (!strip_usb_host_boot_lines(before, cleaned, last_boot_val)) return true;
    return write_whole(path, cleaned.data(), cleaned.size(), true);
}

// Reads Melodee/settings beside `root`, separating start= and last= while keeping usb_host_boot=
// lines in `settings` for early boot (Settings::read() in start_settings()) and setting `usb_host_boot`.
inline void read_card_settings_file(const std::string& root, std::string& start, std::string& last,
                                    std::string& settings, bool& usb_host_boot) {
    start.clear();
    last.clear();
    settings.clear();
    usb_host_boot = false;
    if (root.empty()) return;
    std::ifstream file(std::filesystem::path(root).parent_path() / "settings");
    std::string line, stripped;
    while (std::getline(file, line)) {
        if (line.rfind("start=", 0) == 0) start = line.substr(6);
        else if (line.rfind("last=", 0) == 0) last = line.substr(5);
        else if (!line.empty()) settings += line + '\n';
    }
    strip_usb_host_boot_lines(settings, stripped, usb_host_boot);
}

} // namespace melodee
