// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/limits.h"
#include <cstdint>
#include <cstring>
#include <vector>

// Issue 187: the track selected when a project was saved, so it opens on it again (the sequence in hand is in the
// file's SEQL section). A section of its own after the project's, as the jams are (model/jam_log.h): older builds
// skip it. Pure, for the shell and the tests.
namespace melodee {

inline void write_selected_track(std::vector<uint8_t>& file, unsigned track) {
    const uint8_t section[] {'S', 'E', 'L', 'T', 1, 0, 0, 0, uint8_t(track % track_count)};
    file.insert(file.end(), section, section + sizeof(section));
}

// The track a project file was saved on; track 1 for a file without it.
inline unsigned read_selected_track(const std::vector<uint8_t>& file) {
    if (file.size() < 8 || std::memcmp(file.data(), "MELODEE1", 8) != 0) return 0;
    for (size_t at = 8; at + 8 <= file.size();) {
        const size_t size = size_t(file[at + 4]) | size_t(file[at + 5]) << 8 | size_t(file[at + 6]) << 16 | size_t(file[at + 7]) << 24;
        if (size > file.size() - at - 8) return 0;
        if (std::memcmp(file.data() + at, "SELT", 4) == 0) return size ? file[at + 8] % track_count : 0;
        at += 8 + size;
    }
    return 0;
}

} // namespace melodee
