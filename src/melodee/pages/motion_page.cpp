// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// MOTION (B3 on a sequence page, or Seq held + B3; B3 again: MOD, then MACRO, pages/mod_page.cpp): pot moves recorded
// over the pattern, one lane per parameter. Seq Record + turn a pot records (here or on any page). Layout B (picked
// 2026-11-29): every lane holding points is listed, one row each in a fixed order (shell/bindings.h
// motion_lane_list()), its name on the left and its line across the pattern on the right; nothing is picked for the
// player, so a stray lane shows at once. Seven rows show; more scroll with the lane in hand, a count of the rest
// under them. The lane in hand (shell/motion_cursor.h) has the tall row; K1-K3 are the row of three it is in, each
// marked with a tab in its knob's colour, the rest grey. Minus / Plus step the lane in hand through the list, a K
// turn takes that card's lane, a kit pad hit its pad's first lane. The encoder walks the lane in hand's points, the
// one under its cursor white and placed in the header; Erase on its own takes it out. Erase + a K: that lane gone at
// once (one undo). Erase held while playing: the lane in hand's points go as the playhead passes, drawn as a red band.
// Motion is the pattern's own (roadmap P1), at tick resolution; a lock (a pot turned with a step held on Step Edit
// or a note on Roll) is a short raised bar at its value for as long as it holds. Shift + B3 turns draw mode on or off
// (shell/motion_points.h): points set by hand on the lane in hand, joined by straight lines. The encoder moves a
// cursor a step of Q, Push adds a point there (Push on a point: line or hold), Erase takes it out, Shift + encoder
// moves it, its knob or the fader sets its value (Seq Record off).
#include "melodee/model/limits.h"
#include "melodee/model/pad_params.h"
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/features.h"
#include "melodee/shell/motion_cursor.h"
#include "melodee/shell/motion_points.h"
#include "melodee/shell/roll.h"
#include "melodee/ui/app_look.h"
#include <algorithm>
#include <cmath>

namespace melodee {
namespace {
using namespace ui;

constexpr unsigned rows_shown = 7;
constexpr float hand_h = 32, row_h = 16, row_gap = 1;
// A lane whose parameter is gone (an emptied effect slot) is drawn over 0..127 from its first point on.
const ParamInfo raw_lane {"", 0, 127, 0, Format::Number};

void draw(Paint& p, const Snapshot& s) {
    const auto& track = s.track();
    const auto& motion = s.pattern.motion;
    auto c = colour_of(s);
    const auto lanes = motion_lane_list(s.project, s.ui, s.pattern); // drawing: the lane a first point begins on too
    const unsigned at = motion_hand_at(s.ui, lanes);
    const int hand = lanes.empty() ? -1 : lanes[at];
    const auto row = motion_lanes(s.project, s.ui, s.pattern); // K1-K3
    const int cursor = motion_cursor_point(s.pattern, s.ui, hand); // the point under the encoder's cursor
    const bool drawing = s.ui.motion_draw;
    const uint32_t draw_at = motion_cursor(s.ui, s.pattern); // drawing: the cursor's place, a point there or not
    Header h = header_of(s);
    h.left.push_back(edit_pattern_chip(s));
    auto mp = cursor >= 0 ? motion_param(track, hand, &s.project) : MotionParam {};
    auto place = [&](uint32_t tick) { return juce::String(roll_position(tick, s.project.bar_ticks(s.track().pattern), s.project.beat_ticks(s.track().pattern), s.pattern.q())); };
    if (cursor >= 0) { // the point under the cursor in the count's place (two chips at most): where it sits, what it holds
        const auto& m = motion[size_t(cursor)];
        auto v = show(mp.info ? *mp.info : raw_lane, m.value);
        h.left.push_back(chip(juce::String(drawing ? "DRAW " : "") + juce::String(m.lock() ? "LOCK " : "") + place(m.tick) +
                                  juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(v.value) + (v.unit.empty() ? "" : " " + juce::String(v.unit)), c));
    } else if (drawing) { // drawing, no point under the cursor: where it is
        h.left.push_back(chip("DRAW " + place(draw_at), c));
    } else if (!lanes.empty()) {
        h.left.push_back(pill(Icon::Motion, juce::String(unsigned(lanes.size())) + (lanes.size() == 1 ? " LANE" : " LANES")));
    }
    h.right.push_back(tag_of(s, s.ui.track));
    const SoftKeys keys = seq_keys(s); // B3's cycle: MOTION, MOD, MACRO (pages/mod_page.cpp)
    SoftKeys shift = keys; // Shift + B3: draw mode, its LED lit while on (an app's own row: its bar); B1, B2 as they are
    shift.labels[2] = "DRAW"; shift.dots[2] = shift.dot_at[2] = 0;
    shift.active = drawing && !own_marks() ? 2 : -1;
    if (own_marks()) { shift.toggles = 4; shift.lit = drawing ? 4 : 0; }
    frame(p, s, key_rows(s, keys, std::move(shift)), h);

    if (lanes.empty()) { // nothing recorded: a glyph and two words, no cards
        constexpr float g = 32;
        icon(p, Icon::Motion, zone::width / 2.0f - g / 2, zone::picture_y + 40, g, colour::dim, 1.6f);
        p.text("No motion", 0, zone::picture_y + 80, zone::width, 18, plain(colour::mid, type::body, Weight::Medium), juce::Justification::centred);
        return;
    }

    // The rows in view: seven, scrolled so the lane in hand is among them.
    const unsigned count = unsigned(lanes.size());
    const unsigned first = count <= rows_shown ? 0 : std::min(at > 3 ? at - 3 : 0u, count - rows_shown);
    const unsigned last = std::min(count, first + rows_shown);
    auto knob_of = [&](int lane) { for (unsigned k = 0; k < 3; ++k) if (row[k] == lane) return int(k); return -1; };

    // The name column: as wide as the longest name in view, the lines on the rest.
    const auto name_style = caps_text(colour::sec);
    float names = 0;
    for (unsigned n = first; n < last; ++n) names = std::max(names, p.width(juce::String(lane_name(track, lanes[n], &s.project)), name_style));
    const float x0 = zone::pad + std::clamp(names + 12, 72.0f, 150.0f), w = zone::width - zone::pad - x0;
    const unsigned length = std::max<unsigned>(s.pattern.length, 1), bar = std::max(1u, s.project.bar_ticks(s.track().pattern)), beat = std::max(1u, s.project.beat_ticks(s.track().pattern));
    const unsigned beats = length / beat;
    auto x_of = [&](uint32_t tick) { return x0 + w * float(std::min<uint32_t>(tick, length)) / float(length); };
    const uint32_t play_at = s.playing ? uint32_t(s.position % length) : 0;
    const auto ends = s.pattern.ramp_ends(); // each point's ramp_end(), in one pass

    // Fewer than seven lanes: the rows grow (up to twice) to fill the picture, the lane in hand still twice the rest.
    const float rows = float(last - first), room = hand_h + (rows_shown - 1) * (row_h + row_gap);
    const float grow = std::clamp((room - (rows - 1) * row_gap) / (hand_h + (rows - 1) * row_h), 1.0f, 2.0f);
    float y = zone::picture_y + 2, top = y, playhead_y = -1;
    for (unsigned n = first; n < last; ++n) {
        const int lane = lanes[size_t(n)];
        const bool in_hand = lane == hand;
        const float rh = std::floor((in_hand ? hand_h : row_h) * grow);
        const int k = knob_of(lane);
        p.fill(zone::pad, y, zone::width - 2 * zone::pad, rh, in_hand ? colour::surf : colour::quiet, 3);
        auto shade = k >= 0 ? knob_shade(s.ui.track, unsigned(k)) : colour::mid;
        if (k >= 0) p.fill(zone::pad, y, 3, rh, shade, 1.5f); // on K1-K3: a tab in its knob's colour
        auto name = juce::String(lane_name(track, lane, &s.project));
        auto style = caps_text(k >= 0 ? shade : colour::sec);
        p.text(cell_name(p, name, style, x0 - zone::pad - 10), zone::pad + 6, y + (rh - 13) / 2, x0 - zone::pad - 8, 13, style);
        for (unsigned b = 1; b < beats && beats <= 64; ++b) // the beats, the bars bolder
            p.fill(x_of(b * beat) - 0.5f, y, b * beat % bar ? 1.0f : 1.5f, rh, colour::bg.withAlpha(b * beat % bar ? 0.5f : 1.0f));

        // The line: the track's own value until the first point (that point's, when it was set by hand), then each
        // point holds, or goes in a straight line to the next (a ramp), the last to the end (a lane whose parameter is
        // gone from its first point on); locks drawn apart, over the line.
        auto own = motion_param(track, lane, &s.project);
        const auto& pi = own.info ? *own.info : raw_lane;
        const float pad_y = in_hand ? 4 : 2.5f;
        auto y_of = [&](int v) { return y + rh - pad_y - gauge_of(pi, v) * (rh - 2 * pad_y); };
        const unsigned lp = lane_param(lane), lk = lane_pad(lane) % sampler_pads;
        juce::Path line;
        bool started = own.info != nullptr, ramping = false; // ramping: the point before goes in a line to this one
        int value = s.pattern.lane_value(0, lp, lk, own.value), value_now = s.pattern.lane_value(play_at, lp, lk, own.value);
        unsigned points = 0;
        if (started) line.startNewSubPath(x0, y_of(value));
        for (size_t n = 0; n < motion.size(); ++n) {
            const auto& m = motion[n];
            if (!m.on(lp, lk) || m.lock() || !m.within(length)) continue;
            float ex = x_of(m.tick);
            if (!started) { line.startNewSubPath(ex, y_of(m.value)); started = true; }
            else { if (!ramping) line.lineTo(ex, y_of(value)); line.lineTo(ex, y_of(m.value)); }
            value = m.value;
            ramping = ends[n] < motion.size();
            ++points;
        }
        if (started) line.lineTo(x0 + w, y_of(value));
        auto ink = k >= 0 ? shade : colour::mid.withAlpha(0.6f);
        p.g.setColour(in_hand ? shade : ink);
        p.g.strokePath(line, juce::PathStrokeType(in_hand ? 2.2f : k >= 0 ? 1.2f : 1.0f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        for (const auto& m : motion) { // locks: a bar at the value for as long as each holds
            if (!m.on(lp, lk) || !m.lock() || m.tick >= length) continue;
            float lx = x_of(m.tick), lw = std::max(x_of(m.tick + m.hold) - lx, 3.0f), ly = y_of(m.value);
            p.fill(lx, ly - (in_hand ? 2.5f : 1.5f), lw, in_hand ? 5.0f : 3.0f, in_hand ? shade : ink, 1.5f);
            if (s.playing && play_at >= m.tick && play_at < m.tick + m.hold) value_now = m.value;
        }
        if (in_hand) {
            if (s.playing && s.ui.motion_erase_from >= 0) { // Erase held: what went from where it went down to the playhead
                const uint32_t from = uint32_t(s.ui.motion_erase_from) % length;
                auto band = [&](uint32_t a, uint32_t b) { if (b > a) p.fill(x_of(a), y, x_of(b) - x_of(a), rh, colour::rec.withAlpha(0.22f)); };
                if (play_at >= from) band(from, play_at);
                else { band(from, length); band(0, play_at); }
                p.fill(x_of(from) - 0.5f, y, 1, rh, colour::rec);
            }
            if (s.playing && started) playhead_y = y_of(value_now);
            if (drawing) { // its points: those set by hand (and all, when few were recorded), the cursor's place
                for (const auto& m : motion) {
                    if (!m.on(lp, lk) || m.lock() || !m.within(length) || (!m.ramp && points > 64)) continue;
                    float px = x_of(m.tick), py = y_of(m.value);
                    p.circle(px, py, 3.5f, m.ramp ? shade : colour::bg);
                    if (!m.ramp) p.ring(px - 3.5f, py - 3.5f, 7, 7, shade, 3.5f, 1.5f);
                }
                if (cursor < 0) { // no point there: the place Push adds one
                    float cx = x_of(draw_at);
                    p.fill(cx - 0.5f, y, 1, rh, colour::text.withAlpha(0.35f));
                    p.fill(cx - 3, y, 6, 2, colour::text.withAlpha(0.8f), 1);
                }
            }
            if (cursor >= 0) { // the point under the cursor: white, a line down through the row
                const auto& m = motion[size_t(cursor)];
                float cx = x_of(m.tick);
                p.fill(cx - 0.5f, y, 1, rh, colour::text.withAlpha(0.35f));
                p.circle(cx, y_of(m.value), 5, colour::bg);
                p.circle(cx, y_of(m.value), 4, colour::text);
            }
        }
        y += rh + row_gap;
    }
    if (s.playing) { // where it plays, down the list; the lane in hand's value there
        float px = x_of(play_at);
        p.fill(px - 0.5f, top, 1, y - row_gap - top, colour::text.withAlpha(0.7f));
        if (playhead_y >= 0) p.circle(px, playhead_y, 3.5f, colour::text);
    }
    if (last < count) { // more below: how many
        auto more = caps_text(colour::mid);
        auto text = juce::String(count - last);
        float tw = p.width(text, more), gx = zone::width / 2.0f - (11 + 3 + tw) / 2;
        icon(p, Icon::ArrowDown, gx, y + 0.5f, 11, colour::mid, 1.5f);
        p.text(text, gx + 14, y - 1, tw + 1, 13, more);
    }
}

void soft(Context& c, int key) {
    if (c.ui.shift && key == 2) { c.ui.shift_used = true; motion_draw_toggle(c); return; } // Shift + B3: draw mode (B1, B2 as they are)
    if (key == 2) { // MOTION again, lit: its next page, MOD (the modulators, then MACRO; Full's, shell/features.h)
        if (mod_shown(c.ui)) { c.ui.mod_view = 0; c.open(PageId::ModPage); }
        return;
    }
    seq_hub_soft(c, key);
}
} // namespace

const PageSpec motion_page {draw, play_pad, motion_point_wheel, motion_point_push, soft, motion_lane_nudge}; // play_pad: the kit's pads stay its pads (Mute, Erase, Copy)

} // namespace melodee
