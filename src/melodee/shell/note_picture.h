// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/pattern.h"
#include <array>
#include <cstdint>
#include <vector>

// Record to notes: what Record draws once a take became a clip (pages/record_page.cpp), made as the clip is written
// (shell/note_take.cpp) and shared with the screen.
namespace melodee {

struct NotePicture {
    Pattern clip;                    // as written
    std::vector<Event> left_out;     // heard, but too faint for SENSITIVITY
    uint32_t bar_ticks = 3840;
    int bend_lane = -1, bend_centre = 0; // the Motion lane its bends are in, and what is no bend there
    unsigned semitones = 2;          // the lane's full throw
    std::array<uint8_t, 128> wave {}; // the take's level across the clip, 255 its loudest
};

} // namespace melodee
