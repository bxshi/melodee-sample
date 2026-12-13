// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/motion_points.h"
#include "melodee/model/limits.h"
#include "melodee/shell/context.h"
#include "melodee/shell/mod_jobs.h"
#include "melodee/shell/motion_cursor.h"
#include "melodee/shell/undo_scope.h"
#include <algorithm>
#include <cstdlib>

namespace melodee {
namespace {

constexpr uint32_t move_gesture = 0x40710000u;  // Shift + wheel's moves, one undo while they go on
constexpr uint32_t value_gesture = 0x40720000u; // a control's turns of a point's value (^ its card's key)

// A lane of picks, not of a value that moves: its points hold, no lines between.
bool lane_holds(unsigned param) { return param == motion_pad_mute || param == motion_track_mute || param == motion_flex; }

int hand_lane(Context& c) { return motion_hand_lane(c.project, c.ui, c.pattern()); }

// The lane's own points (locks aside) strictly between `from` and `to`, the nearest to `from`; -1 for none.
int64_t point_between(const Pattern& p, int lane, uint32_t from, uint32_t to) {
    if (lane < 0 || from == to) return -1;
    unsigned lp = lane_param(lane), lk = lane_pad(lane) % sampler_pads;
    if (to > from) {
        for (size_t n = p.motion_lower(from + 1); n < p.motion.size() && p.motion[n].tick < to; ++n)
            if (p.motion[n].on(lp, lk) && !p.motion[n].lock()) return p.motion[n].tick;
    } else {
        for (size_t n = p.motion_lower(from); n-- > 0 && p.motion[n].tick > to;)
            if (p.motion[n].on(lp, lk) && !p.motion[n].lock()) return p.motion[n].tick;
    }
    return -1;
}

void cursor_to(Context& c, uint32_t tick) {
    c.ui.motion_lane = hand_lane(c); // the point there stays the cursor's when draw mode goes off
    if (c.ui.motion_tick == int32_t(tick)) return;
    c.ui.motion_tick = int32_t(tick);
    release_pots(c.ui); // a new value under the knobs: picked up again
}

// `lane` in hand (it is listed: it holds points, or it is the lane a first point begins on), its card the knob in hand.
void take_lane(Context& c, int lane) {
    auto lanes = motion_lane_list(c.project, c.ui, c.pattern());
    auto it = std::find(lanes.begin(), lanes.end(), lane);
    if (it == lanes.end()) return;
    motion_take(c.ui, lanes, unsigned(it - lanes.begin()));
    c.ui.last_pot = int8_t((it - lanes.begin()) % 3); c.ui.last_pot_shift = false; c.ui.last_pot_page = c.ui.page; c.ui.turning = -1;
}

bool lane_editable(Context& c, int lane) {
    if (lane < 0 || !motion_param(c.track(), lane, &c.project).info) { c.notice(ui::Icon::Ban, "No lane here"); return false; }
    return !c.frozen_edit(c.ui.track); // freeze plan F2b: asks to unfreeze first
}

} // namespace

bool motion_too_many_ramps(Context& c, const Pattern& p) {
    if (p.ramps_at_once() <= motion_ramps_at_once) return false;
    c.notice(ui::Icon::Motion, std::to_string(motion_ramps_at_once) + " lines max"); // lanes going in a line at once (model/limits.h)
    return true;
}

const MotionPoint* motion_point_here(Context& c) {
    if (!c.ui.motion_draw) return nullptr;
    return motion_point_at_cursor(c.ui, c.pattern(), hand_lane(c));
}

void motion_cursor_wheel(Context& c, int delta) {
    const auto& p = c.pattern();
    uint32_t length = std::max<uint32_t>(p.length, 1), q = std::max(p.q(), 1u);
    int lane = hand_lane(c);
    uint32_t at = motion_cursor(c.ui, p);
    for (int n = 0; n < std::abs(delta); ++n) {
        uint32_t next = delta > 0 ? (at / q + 1) * q : at == 0 ? 0 : (at - 1) / q * q;
        next = std::min(next, length); // the end is a place too
        int64_t point = point_between(p, lane, at, next); // a point on the way: there first
        at = point >= 0 ? uint32_t(point) : next;
    }
    if (at != motion_cursor(c.ui, p)) c.close_gesture(); // turns on another point are another undo step
    cursor_to(c, at);
}

bool motion_point_move(Context& c, int delta) {
    const auto* here = motion_point_here(c);
    if (!here) return false;
    int lane = hand_lane(c);
    if (!lane_editable(c, lane)) return true;
    auto& p = c.pattern();
    uint32_t length = std::max<uint32_t>(p.length, 1), q = std::max(p.q(), 1u);
    unsigned lp = lane_param(lane), lk = lane_pad(lane) % sampler_pads;
    uint32_t at = here->tick;
    c.touch_scope(pattern_scope(c.project, c.ui), move_gesture);
    bool moved = false;
    for (int n = 0; n < std::abs(delta); ++n) {
        // A step of Q that way, past any other point of the lane (it keeps its place); at the ends it stays.
        for (uint32_t to = at;;) {
            if (delta > 0) { if (to >= length) break; to = std::min((to / q + 1) * q, length); }
            else { if (to == 0) break; to = (to - 1) / q * q; }
            if (!p.move_point(at, to, lp, lk)) continue;
            if (motion_too_many_ramps(c, p)) { p.move_point(to, at, lp, lk); n = std::abs(delta); break; } // back, and no further
            at = to; moved = true;
            break;
        }
    }
    cursor_to(c, at);
    if (moved) c.sync_pattern(c.ui.track, c.track().pattern);
    return true;
}

void motion_draw_toggle(Context& c) {
    auto& ui = c.ui;
    ui.motion_draw = !ui.motion_draw;
    if (ui.motion_draw) {
        const int lane = motion_draw_lane(c.project, ui, c.pattern()); // a lane with no points yet: in hand, to begin on
        if (lane >= 0 && !c.pattern().has_lane(lane_param(lane), lane_pad(lane) % sampler_pads)) take_lane(c, lane);
        if (ui.motion_tick < 0) ui.motion_tick = 0;
    }
    ui.motion_lane = hand_lane(c); // off: the point under the cursor stays the cursor's
    release_pots(ui); // the cards may show the points' values now
    c.notice(ui::Icon::Motion, ui.motion_draw ? "Draw on" : "Draw off");
}

void motion_point_push(Context& c) {
    if (!c.ui.motion_draw || c.ui.erase) return; // Erase held: its tap takes the point out
    int lane = hand_lane(c);
    if (!lane_editable(c, lane)) return;
    unsigned lp = lane_param(lane), lk = lane_pad(lane) % sampler_pads;
    uint32_t at = motion_cursor(c.ui, c.pattern());
    if (const auto* here = motion_point_here(c)) { // Push on a point: a line to the next, or hold
        bool ramp = !here->ramp && !lane_holds(lp);
        if (ramp == here->ramp) { c.notice(ui::Icon::Ban, lp == motion_flex ? "FLEX points hold" : "MUTE points hold"); return; }
        if (!ramp && here->tick >= c.pattern().length) { c.notice(ui::Icon::Ban, "End cannot hold"); return; } // the end's point is a line: held there, it would hide
        bool kept = false;
        c.edit_pattern(c.ui.track, c.track().pattern, ramp ? "Motion point: line" : "Motion point: hold", [&] {
            MotionPoint was = *here, m = was;
            m.ramp = ramp;
            if (!c.pattern().write_motion(m)) return;
            if (motion_too_many_ramps(c, c.pattern())) { c.pattern().write_motion(was); return; }
            kept = true;
            c.sync_pattern(c.ui.track, c.track().pattern);
        });
        if (kept) c.notice(ui::Icon::Motion, ramp ? "Line to next" : "Point holds");
        return;
    }
    if (c.pattern().lock_at(at, lp, lk)) { c.notice(ui::Icon::Lock, "Lock here"); return; } // a lock stays a lock (a new point would replace it)
    MotionPoint m; // a new point at the value the lane has there
    m.tick = at; m.param = uint8_t(lp); m.pad = uint8_t(lk);
    m.value = int16_t(c.pattern().lane_value(at, lp, lk, motion_param(c.track(), lane, &c.project).value));
    m.ramp = !lane_holds(lp); // a mute is on or off, a Flex Beat pad picked: it holds
    if (!m.ramp && at >= c.pattern().length) { c.notice(ui::Icon::Ban, "End cannot hold"); return; } // only a line sits on the end, a MUTE or FLEX BEAT point holds
    bool kept = false, full = false;
    c.edit_pattern(c.ui.track, c.track().pattern, "Add motion point", [&] {
        if (!c.pattern().write_motion(m)) { full = true; return; }
        if (motion_too_many_ramps(c, c.pattern())) { c.pattern().erase_point(m.tick, lp, lk); return; }
        kept = true;
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    if (full) c.notice(ui::Icon::Motion, "Motion full");
    if (!kept) return;
    take_lane(c, lane); // it holds points now: listed, and kept in hand
    c.ui.motion_lane = lane;
    release_pots(c.ui); // the cards show the new point's value now, the lane's there: picked up afresh, no jump
    c.notice(ui::Icon::Motion, notice_name(lane_name(c.track(), lane, &c.project)) + " point");
}

const MotionPoint* motion_point_for(Context& c, const Binding& b) {
    if (!c.ui.motion_draw || c.ui.recording || c.ui.page != PageId::Motion || !b.bound()) return nullptr; // most of the time
    int lane = turned_lane(c.project, c.ui.track, b);
    if (lane < 0) return nullptr;
    auto shown = motion_lanes(c.project, c.ui, c.pattern()); // a lane K1-K3 do not show is set as on any page
    if (std::find(shown.begin(), shown.end(), lane) == shown.end()) return nullptr;
    return motion_point_on(c.ui, c.pattern(), lane);
}

bool motion_point_take(Context& c, const Binding& b, int value) {
    const auto* here = motion_point_for(c, b);
    if (!here) return false;
    learn_lane(c, b); // the lane a first point begins on from now: the one turned
    if (here->value == value || c.frozen_edit(c.ui.track)) return true;
    c.touch_scope(pattern_scope(c.project, c.ui), value_gesture ^ b.key(c.ui.track)); // one undo per control's turns
    MotionPoint m = *here;
    m.value = int16_t(value);
    if (c.pattern().write_motion(m)) c.sync_motion(c.ui.track, c.track().pattern);
    return true;
}

} // namespace melodee
