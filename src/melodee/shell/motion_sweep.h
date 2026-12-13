// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/pattern.h"
#include <algorithm>
#include <cstdint>

// Seq Record over Motion a lane already holds (issue 123): while a control keeps moving, the points between its last
// write and this one are the pass before's, and go; a lane with both played the two moves by turns. Where the control
// rests, the lane keeps what it had.
namespace melodee {

struct MotionSweep {
    static constexpr uint32_t rest_ms = 500;                // longer than this between two writes: the control rested
    static constexpr uint32_t reach = ticks_per_quarter;    // and no more than a beat is cleared at once
    int where = -1, lane = -1;                              // track << 8 | pattern, and the lane, of the last write
    uint32_t tick = 0, at = 0;

    // A write on `lane` of `pattern` at `to`, at `now` ms: the older points it passed are taken out (locks stay, they
    // are steps' own). The pattern may play either way round (DIR) and over its end. Returns how many went.
    unsigned pass(Pattern& pattern, int where_now, int lane_now, unsigned param, unsigned pad, uint32_t to, uint32_t now) {
        const uint32_t length = std::max<uint32_t>(pattern.length, 1);
        const bool going = where == where_now && lane == lane_now && now - at <= rest_ms && tick < length && to < length;
        uint32_t from = tick;
        where = where_now; lane = lane_now; tick = to; at = now;
        if (!going || from == to) return 0;
        uint32_t end = to;
        if ((to + length - from) % length > length / 2) std::swap(from, end); // it plays backwards
        const uint32_t span = (end + length - from) % length;
        if (span > reach) return 0;
        const size_t before = pattern.motion.size();
        pattern.motion.erase(std::remove_if(pattern.motion.begin(), pattern.motion.end(), [&](const MotionPoint& m) {
            if (!m.on(param, pad) || m.lock() || m.tick >= length) return false;
            const uint32_t in = (m.tick + length - from) % length;
            return in > 0 && in < span; // neither end: both are this move's
        }), pattern.motion.end());
        if (pattern.motion.size() != before) pattern.ramp_plan.planned = false;
        return unsigned(before - pattern.motion.size());
    }
};

} // namespace melodee
