// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/limits.h"
#include <cstdint>
#include <cstring>
#include <vector>

// Issue 187: the track selected when a project was saved, so it opens on it again (the sequence in hand is in the
// file's SEQL section). A section of its own after the project's, as the jams are (model/jam_log.h): older builds
// skip it. After the track, whether SEQ was open rather than SAMPLE (issue 201); older builds read the track alone.
// Pure, for the shell and the tests.
namespace melodee {

inline void write_selected_track(std::vector<uint8_t>& file, unsigned track, bool seq) {
    const uint8_t section[] {'S', 'E', 'L', 'T', 2, 0, 0, 0, uint8_t(track % track_count), uint8_t(seq)};
    file.insert(file.end(), section, section + sizeof(section));
}

// Byte `n` of a project file's section, 0 for a file without it.
inline uint8_t selected_byte(const std::vector<uint8_t>& file, size_t n) {
    if (file.size() < 8 || std::memcmp(file.data(), "MELODEE1", 8) != 0) return 0;
    for (size_t at = 8; at + 8 <= file.size();) {
        const size_t size = size_t(file[at + 4]) | size_t(file[at + 5]) << 8 | size_t(file[at + 6]) << 16 | size_t(file[at + 7]) << 24;
        if (size > file.size() - at - 8) return 0;
        if (std::memcmp(file.data() + at, "SELT", 4) == 0) return n < size ? file[at + 8 + n] : 0;
        at += 8 + size;
    }
    return 0;
}
// The track a project file was saved on; track 1 for a file without it.
inline unsigned read_selected_track(const std::vector<uint8_t>& file) { return selected_byte(file, 0) % track_count; }
// Whether it was saved in SEQ; SAMPLE for a file without it.
inline bool read_seq_mode(const std::vector<uint8_t>& file) { return selected_byte(file, 1) != 0; }

} // namespace melodee
