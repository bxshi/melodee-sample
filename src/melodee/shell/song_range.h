// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Song (issue 60): the loop range as a section to copy, paste and take out, on the selected track's lane or, in the
// all-tracks view (PAD BANK tap), on every lane with the markers and the tempo lane. A clip the range's edge falls in
// is cut there, as Chop cuts it (the part after the edge starts its pattern again). Pure, for the page and the tests.
namespace melodee {

constexpr uint16_t song_all_lanes = 0xffff;
inline uint16_t song_lanes(bool all, unsigned track) { return all ? song_all_lanes : uint16_t(1u << (track % track_count)); }
inline bool song_lane_in(uint16_t lanes, unsigned track) { return (lanes >> (track % track_count)) & 1; }

// MOVE CLIP (issue 121): whether clip `index` fits at bar `to` of its own lane: on free bars, or on those it leaves.
inline bool song_clip_fits(const Song& song, unsigned index, unsigned to) {
    if (index >= song.count) return false;
    const Clip& clip = song.clips[index];
    const unsigned end = to + clip.bars;
    if (end > song_bars) return false;
    for (unsigned n = 0; n < song.count; ++n)
        if (n != index && song.clips[n].track == clip.track && song.clips[n].bar < end && song.clips[n].end() > to) return false;
    return true;
}

// A section to place: its clips, markers and tempo points, each bar from the section's start, how many bars it is, and
// what it is called (a sequence's or a part's name; empty for a copied loop range).
struct SongSection {
    std::vector<Clip> clips;
    std::vector<Marker> markers;   // by bar
    std::vector<TempoPoint> tempo; // by bar
    std::string name;
    uint16_t bars = 0;
    uint16_t lanes = 0;
    uint16_t tempo_now = 0; // tenths: what it starts with where the song has set no tempo yet; 0: the project's goes on
    bool empty() const { return !bars; }
};

// The tempo (tenths of a BPM) the song's tempo lane plays at `bar`; `base_tempo` the project's.
inline unsigned song_tempo_at(const TempoLane& lane, unsigned bar, unsigned base_tempo) {
    return unsigned(std::lround(lane.at(double(bar), base_tempo)));
}

// Whether an edit at `bar` cuts a ramp: the first point at or after it is one.
inline bool song_ramp_cut(const TempoLane& lane, unsigned bar) {
    for (unsigned k = 0; k < lane.count; ++k) if (lane.points[k].bar >= bar) return lane.points[k].ramp;
    return false;
}

// The last marker at or before `bar`; -1 none.
inline int song_marker_before(const Song& song, unsigned bar) {
    int last = -1;
    for (unsigned m = 0; m < song.marker_count; ++m)
        if (song.markers[m].bar <= bar && (last < 0 || song.markers[m].bar > song.markers[size_t(last)].bar)) last = int(m);
    return last;
}

// The clips of [from, to) on `lanes`, cut to it. In every lane its markers too and, when the song has tempo points, the
// tempo in play at `from` and the points after it; a ramp cut at `to` ends on the last bar, at its tempo there.
inline SongSection song_copy_range(const Song& song, unsigned from, unsigned to, uint16_t lanes, unsigned base_tempo) {
    SongSection out;
    if (to <= from) return out;
    out.bars = uint16_t(to - from);
    out.lanes = lanes;
    for (unsigned n = 0; n < song.count; ++n) {
        Clip c = song.clips[n];
        if (!song_lane_in(lanes, c.track) || c.end() <= from || c.bar >= to) continue;
        const unsigned start = std::max<unsigned>(c.bar, from), end = std::min<unsigned>(c.end(), to);
        c.bar = uint16_t(start - from);
        c.bars = uint16_t(end - start);
        out.clips.push_back(c);
    }
    if (lanes != song_all_lanes) return out;
    for (unsigned m = 0; m < song.marker_count; ++m) {
        Marker mark = song.markers[m];
        if (mark.bar < from || mark.bar >= to) continue;
        mark.bar = uint16_t(mark.bar - from);
        out.markers.push_back(mark);
    }
    std::sort(out.markers.begin(), out.markers.end(), [](const Marker& a, const Marker& b) { return a.bar < b.bar; });
    if (song.tempo.empty()) return out;
    out.tempo.push_back({0, uint16_t(song_tempo_at(song.tempo, from, base_tempo)), false});
    for (unsigned k = 0; k < song.tempo.count; ++k) {
        TempoPoint point = song.tempo.points[k];
        if (point.bar <= from || point.bar >= to) continue;
        point.bar = uint16_t(point.bar - from);
        out.tempo.push_back(point);
    }
    if (song_ramp_cut(song.tempo, to) && out.bars - 1 > out.tempo.back().bar)
        out.tempo.push_back({uint16_t(out.bars - 1), uint16_t(song_tempo_at(song.tempo, to - 1, base_tempo)), true});
    return out;
}

// How many more clips an edit at `at` would need: each clip on `lanes` that `at` falls inside is cut in two.
inline unsigned song_splits_at(const Song& song, unsigned at, uint16_t lanes) {
    unsigned splits = 0;
    for (unsigned n = 0; n < song.count; ++n) {
        const auto& c = song.clips[n];
        splits += song_lane_in(lanes, c.track) && c.bar < at && c.end() > at;
    }
    return splits;
}

// The punches written into the song lie over every lane, from a sixteenth for some sixteenths. Room made at bar `at`, or
// bars [from, to) taken out, as the clips have it: one across the edge is cut there.
inline SongPunch song_punch_part(SongPunch punch, unsigned start, unsigned end) {
    punch.bar = uint16_t(start / 16); punch.step = uint8_t(start % 16); punch.length = uint8_t(std::min(end - start, 255u));
    return punch;
}
inline bool song_insert_punches(Song& song, unsigned at, unsigned bars) { // false, nothing done: one too many, or past the last bar
    const unsigned edge = at * 16, on = bars * 16;
    unsigned more = 0;
    for (unsigned n = 0; n < song.punch_count; ++n) {
        const unsigned start = song.punches[n].bar * 16u + song.punches[n].step, end = start + song.punches[n].length;
        if (end > edge && (end + on + 15) / 16 > song_bars) return false;
        more += start < edge && end > edge;
    }
    if (song.punch_count + more > song.punches.size()) return false;
    for (unsigned n = 0, count = song.punch_count; n < count; ++n) {
        const SongPunch punch = song.punches[n];
        const unsigned start = punch.bar * 16u + punch.step, end = start + punch.length;
        if (start >= edge) song.punches[n] = song_punch_part(punch, start + on, end + on);
        else if (end > edge) { song.punches[n] = song_punch_part(punch, start, edge); song.add_punch(song_punch_part(punch, edge + on, end + on)); }
    }
    return true;
}
inline void song_remove_punches(Song& song, unsigned from, unsigned to) {
    const auto left = [&](unsigned at) { return at <= from * 16 ? at : at >= to * 16 ? at - (to - from) * 16 : from * 16; };
    unsigned kept = 0;
    for (unsigned n = 0; n < song.punch_count; ++n) {
        const SongPunch punch = song.punches[n];
        const unsigned start = punch.bar * 16u + punch.step, a = left(start), b = left(start + punch.length);
        if (b > a) song.punches[kept++] = song_punch_part(punch, a, b);
    }
    song.punch_count = uint16_t(kept);
}

// `bars` of silence at `at` on `lanes`: what starts there or after moves on, a clip across `at` is cut and its tail
// moves on. In every lane the markers, the tempo lane's points, the punches and the loop range at or after it move too (a
// range it falls inside gets longer). False (nothing done) when the song would run out of clips or punches, or a clip, a
// punch or the loop past its last bar.
inline bool song_insert_bars(Song& song, unsigned at, unsigned bars, uint16_t lanes) {
    if (!bars) return true;
    if (song.count + song_splits_at(song, at, lanes) > song.clips.size()) return false;
    for (unsigned n = 0; n < song.count; ++n) {
        const auto& c = song.clips[n];
        if (song_lane_in(lanes, c.track) && c.end() > at && c.end() + bars > song_bars) return false; // moved past the last bar
    }
    const bool loop = lanes == song_all_lanes && song.looping() && song.loop_end > at;
    if (loop && song.loop_end + bars > song_bars) return false;
    if (lanes == song_all_lanes && !song_insert_punches(song, at, bars)) return false;
    const unsigned count = song.count;
    for (unsigned n = 0; n < count; ++n) {
        auto& c = song.clips[n];
        if (!song_lane_in(lanes, c.track) || c.end() <= at) continue;
        if (c.bar >= at) { c.bar = uint16_t(c.bar + bars); continue; }
        Clip tail = c;
        tail.bar = uint16_t(at + bars);
        tail.bars = uint16_t(c.end() - at);
        c.bars = uint16_t(at - c.bar);
        song.clips[song.count++] = tail;
    }
    if (loop) {
        if (song.loop_start >= at) song.loop_start = uint16_t(song.loop_start + bars);
        song.loop_end = uint16_t(song.loop_end + bars);
    }
    if (lanes == song_all_lanes) {
        for (unsigned m = 0; m < song.marker_count; ++m)
            if (song.markers[m].bar >= at) song.markers[m].bar = uint16_t(std::min<unsigned>(song.markers[m].bar + bars, song_bars - 1));
        for (unsigned k = 0; k < song.tempo.count; ++k)
            if (song.tempo.points[k].bar >= at) song.tempo.points[k].bar = uint16_t(std::min<unsigned>(song.tempo.points[k].bar + bars, song_bars - 1));
    }
    return true;
}

// [from, to) taken out of `lanes`: the clips in it go, a clip across an edge is cut there, and what comes after
// moves back to close the gap (in every lane the markers, tempo points and punches too; those in it go, and one at its start where the bar after it has its own). False when the
// song would run out of clips.
inline bool song_remove_bars(Song& song, unsigned from, unsigned to, uint16_t lanes) {
    if (to <= from) return true;
    const unsigned bars = to - from;
    for (unsigned n = 0; n < song.count;) {
        auto& c = song.clips[n];
        if (!song_lane_in(lanes, c.track) || c.end() <= from) { ++n; continue; }
        if (c.bar >= to) { c.bar = uint16_t(c.bar - bars); ++n; continue; }
        if (c.bar >= from && c.end() <= to) { song.erase(n); continue; } // inside: gone (the next slides into n)
        if (c.bar < from) { // starts before: keeps its start, loses what is in the range
            c.bars = uint16_t(c.bars - (std::min<unsigned>(c.end(), to) - from));
            ++n;
            continue;
        }
        // starts inside, ends after: what is after the range, at its start
        c.bars = uint16_t(c.end() - to);
        c.bar = uint16_t(from);
        ++n;
    }
    if (lanes == song_all_lanes) {
        song_remove_punches(song, from, to);
        for (unsigned m = 0; m < song.marker_count;) {
            auto& mark = song.markers[m];
            if ((mark.bar > from && mark.bar < to) || (mark.bar == from && song.marker_at(to) >= 0)) { // inside, or where another moves in: gone
                for (unsigned k = m + 1; k < song.marker_count; ++k) song.markers[k - 1] = song.markers[k];
                --song.marker_count;
                continue;
            }
            if (mark.bar >= to) mark.bar = uint16_t(mark.bar - bars);
            ++m;
        }
        auto& lane = song.tempo;
        const bool moves_in = lane.at_bar(to) >= 0;
        unsigned kept = 0;
        for (unsigned k = 0; k < lane.count; ++k) {
            auto point = lane.points[k];
            if ((point.bar > from && point.bar < to) || (point.bar == from && moves_in)) continue; // as the markers
            if (point.bar >= to) point.bar = uint16_t(point.bar - bars);
            lane.points[kept++] = point;
        }
        lane.count = uint8_t(kept);
    }
    return true;
}

// LOOP on Song (issue 60), on a clip or not: the first tap the loop's start at `cursor` (kept in `waiting`), the next
// its end (the cursor's bar the last in it, either way round); two taps on one bar of a clip (`clip`, its index; -1
// none), the cursor not moved, the clip's bars. With a loop on and none waiting, a tap turns it off. What it did.
enum class SongLoopTap : uint8_t { Start, Set, Off };
inline SongLoopTap song_loop_tap(Song& song, int16_t& waiting, unsigned cursor, int clip) {
    if (waiting >= 0) {
        const unsigned a = unsigned(waiting), b = cursor;
        if (a == b && clip >= 0 && unsigned(clip) < song.count) { song.loop_start = song.clips[size_t(clip)].bar; song.loop_end = song.clips[size_t(clip)].end(); }
        else { song.loop_start = uint16_t(std::min(a, b)); song.loop_end = uint16_t(std::max(a, b) + 1); }
        waiting = -1;
        return SongLoopTap::Set;
    }
    if (song.looping()) { song.loop_start = song.loop_end = 0; return SongLoopTap::Off; }
    waiting = int16_t(cursor);
    return SongLoopTap::Start;
}

// K2 PATTERN on Song (issue 60): the track's patterns that hold notes (`used`, a bit each), the first empty one after
// the last of them (else the first empty), and `current` whatever it is, in order.
inline std::vector<uint8_t> song_pattern_list(const std::array<uint64_t, 2>& used, unsigned current) {
    auto has = [&](unsigned n) { return (used[(n / 64) % 2] >> (n % 64)) & 1; };
    std::vector<uint8_t> out;
    int last = -1;
    for (unsigned n = 0; n < pattern_count; ++n) if (has(n)) { out.push_back(uint8_t(n)); last = int(n); }
    int empty = -1;
    for (unsigned n = unsigned(last + 1); n < pattern_count && empty < 0; ++n) if (!has(n)) empty = int(n);
    for (unsigned n = 0; n < pattern_count && empty < 0; ++n) if (!has(n)) empty = int(n);
    if (empty >= 0) out.push_back(uint8_t(empty));
    current %= pattern_count;
    if (std::find(out.begin(), out.end(), uint8_t(current)) == out.end()) out.push_back(uint8_t(current));
    std::sort(out.begin(), out.end());
    return out;
}
inline unsigned song_pattern_index(const std::vector<uint8_t>& list, unsigned pattern) {
    auto at = std::find(list.begin(), list.end(), uint8_t(pattern % pattern_count));
    return at == list.end() ? 0u : unsigned(at - list.begin());
}

// The section's markers, the song's clips in place. The one at its start is left out where the part before has the same
// name already. A section put down inside a part: that part's name again after it. Those with no room are left out.
inline void song_paste_markers(Song& song, const SongSection& section, unsigned at) {
    const unsigned end = at + section.bars;
    const int last = at ? song_marker_before(song, at - 1) : -1;
    const Marker before = last < 0 ? Marker {} : song.markers[size_t(last)];
    auto put = [&](Marker mark, unsigned bar) {
        if (song.marker_count == song.markers.size() || song.marker_at(bar) >= 0) return false;
        mark.bar = uint16_t(bar);
        song.markers[song.marker_count++] = mark;
        return true;
    };
    bool placed = false;
    for (const auto& mark : section.markers) {
        if (!mark.bar && last >= 0 && !std::strcmp(mark.name, before.name)) continue;
        placed |= put(mark, at + mark.bar);
    }
    if (placed && last >= 0 && song.length() > end) put(before, end); // a marker that stood at `at` is there now: it stays
}

// A section from `at` to `end` put down across a ramp: the bars before it ramp as they did in `was`, the lane before
// room was made, and what comes after goes on from the tempo at the cut. `own` is the tempo the section starts with;
// the one at the cut is held through it. False when the points do not fit.
inline bool song_cut_ramp(TempoLane& lane, const TempoLane& was, unsigned at, unsigned end, unsigned own, unsigned base_tempo) {
    const unsigned before = song_tempo_at(was, at, base_tempo);
    if (end < song_bars && !lane.set(end, before, false)) return false;
    if (own == before) return lane.set(at, before, at > 0);
    unsigned start = 0; // the bar the ramp leaves from
    for (unsigned k = 0; k < was.count && was.points[k].bar < at; ++k) start = was.points[k].bar;
    if (at > start + 1 && !lane.set(at - 1, song_tempo_at(was, at - 1, base_tempo), true)) return false;
    return lane.set(at, own, false);
}

// The section's tempo points, the song's clips in place and room made in its tempo lane; `was` is the lane before
// that. What comes after the section keeps its tempo. A pad pressed sets the project's tempo, so where no point sets
// the song's yet the section's is always written, never compared with the project's. Nothing is placed when the points
// at its start and its end do not fit; its later ones with no room are left out.
inline void song_paste_tempo(Song& song, const SongSection& section, unsigned at, const TempoLane& was, unsigned base_tempo) {
    if (section.lanes != song_all_lanes) return;
    const unsigned end = at + section.bars, before = song_tempo_at(was, at, base_tempo);
    const auto& points = section.tempo;
    const bool starts = !points.empty() && !points[0].bar; // it sets a tempo on its first bar
    TempoLane lane = song.tempo;
    const bool set = lane.count && lane.points[0].bar <= at;
    if (song_ramp_cut(was, at)) {
        if (!song_cut_ramp(lane, was, at, end, starts ? points[0].tempo : before, base_tempo)) return;
    } else {
        const bool ramps = points.size() > 1 && points[1].ramp; // from its first bar, so that needs its point
        const unsigned own = starts ? points[0].tempo : section.tempo_now;
        const bool placed = starts ? ramps || !set || song_tempo_at(lane, at, base_tempo) != own : !set && own;
        if (!placed && points.size() <= (starts ? 1u : 0u)) return;
        if (placed && !lane.set(at, own, false)) return;
        if (song.length() > end && lane.at_bar(end) < 0 && !lane.set(end, before, false)) return;
    }
    for (const auto& point : points)
        if (point.bar) lane.set(at + point.bar, point.tempo, point.ramp);
    song.tempo = lane;
}

// Room made in [at, end) by song_insert_bars on every lane: a marker or tempo point still there was held at the song's
// last bar, with no room after the section. It goes.
inline void song_drop_held(Song& song, unsigned at, unsigned end) {
    unsigned kept = 0;
    for (unsigned m = 0; m < song.marker_count; ++m)
        if (song.markers[m].bar < at || song.markers[m].bar >= end) song.markers[kept++] = song.markers[m];
    song.marker_count = uint8_t(kept);
    kept = 0;
    auto& lane = song.tempo;
    for (unsigned k = 0; k < lane.count; ++k)
        if (lane.points[k].bar < at || lane.points[k].bar >= end) lane.points[kept++] = lane.points[k];
    lane.count = uint8_t(kept);
}

// A section pasted at `at`, room made for it first (song_insert_bars on the section's lanes), with its markers and
// tempo points; `base_tempo` is the project's. False, the song as it was, when its clips or bars do not fit.
inline bool song_paste(Song& song, const SongSection& section, unsigned at, unsigned base_tempo) {
    if (section.empty()) return false;
    if (song.count + song_splits_at(song, at, section.lanes) + section.clips.size() > song.clips.size()) return false;
    if (at + section.bars > song_bars) return false;
    Song out = song;
    if (!song_insert_bars(out, at, section.bars, section.lanes)) return false;
    if (section.lanes == song_all_lanes) song_drop_held(out, at, at + section.bars);
    for (Clip c : section.clips) {
        c.bar = uint16_t(c.bar + at);
        if (!out.place(c)) return false;
    }
    song_paste_markers(out, section, at);
    song_paste_tempo(out, section, at, song.tempo, base_tempo);
    song = out;
    return true;
}

} // namespace melodee
