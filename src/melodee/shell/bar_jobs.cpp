// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/bar_jobs.h"
#include "melodee/model/limits.h"
#include "melodee/shell/context.h"
#include <algorithm>
#include <vector>

namespace melodee {

namespace {

// Every note of bar `bar` of the selected track's pattern changed by `change`, as one edit; then kept in order.
template <class Change> void each_note(Context& c, unsigned bar, const char* what, Change&& change) {
    const unsigned t = c.ui.track, p = c.track().pattern;
    const uint32_t from = bar * bar_span(c), to = from + bar_span(c);
    c.edit_pattern(t, p, what, [&] {
        auto& pattern = c.pattern();
        bool any = false;
        for (auto& e : pattern.events)
            if (e.tick >= from && e.tick < to) { change(e); any = true; }
        if (!any) return;
        std::stable_sort(pattern.events.begin(), pattern.events.end(), [](const Event& a, const Event& b) {
            return a.tick != b.tick ? a.tick < b.tick : a.key < b.key;
        });
        c.sync_pattern(t, p);
    });
}

} // namespace

unsigned bar_span(const Context& c) {
    const auto& p = c.patterns.at[c.ui.track % track_count][c.project.tracks[c.ui.track % track_count].pattern % pattern_count];
    return bar_steps * p.q();
}

void bar_velocity(Context& c, unsigned bar, int by) {
    each_note(c, bar, "Bar velocity", [&](Event& e) { e.velocity = uint8_t(std::clamp(int(e.velocity) + by, 1, 127)); });
}

void bar_length(Context& c, unsigned bar, int tenths) {
    const int tenth = std::max<int>(int(c.pattern().q()) / 10, 1);
    each_note(c, bar, "Bar length", [&](Event& e) { e.length = uint32_t(std::max(int(e.length) + tenths * tenth, tenth)); });
}

void bar_transpose(Context& c, unsigned bar, int semitones) {
    const bool kit = c.track().engine == EngineKind::Sampler;
    each_note(c, bar, "Transpose bar", [&](Event& e) {
        if (kit) e.pitch = int8_t(std::clamp(int(e.pitch) + semitones, -64, 63));
        else e.key = uint8_t(std::clamp(int(e.key) + semitones, 0, 127));
    });
}

void pattern_transpose(Context& c, int semitones) {
    const bool kit = c.track().engine == EngineKind::Sampler;
    auto& pattern = c.pattern();
    if (pattern.events.empty()) return;
    for (auto& e : pattern.events) {
        if (kit) e.pitch = int8_t(std::clamp(int(e.pitch) + semitones, -64, 63));
        else e.key = uint8_t(std::clamp(int(e.key) + semitones, 0, 127));
    }
    std::stable_sort(pattern.events.begin(), pattern.events.end(), [](const Event& a, const Event& b) {
        return a.tick != b.tick ? a.tick < b.tick : a.key < b.key;
    });
    c.sync_pattern(c.ui.track, c.track().pattern);
}

void bar_nudge(Context& c, unsigned bar, int ticks) {
    const int length = std::max<int>(int(c.pattern().length), 1);
    each_note(c, bar, "Nudge bar", [&](Event& e) { e.tick = uint32_t(((int(e.tick) + ticks) % length + length) % length); });
}

void bar_clear(Context& c, unsigned bar) {
    const unsigned t = c.ui.track, p = c.track().pattern;
    const uint32_t from = bar * bar_span(c), to = from + bar_span(c);
    c.edit_pattern(t, p, "Clear bar", [&] {
        auto& events = c.pattern().events;
        const auto before = events.size();
        events.erase(std::remove_if(events.begin(), events.end(), [&](const Event& e) { return e.tick >= from && e.tick < to; }), events.end());
        if (events.size() != before) c.sync_pattern(t, p);
    });
}

void bar_copy(Context& c, unsigned from, unsigned to) {
    if (from == to) return;
    const unsigned t = c.ui.track, p = c.track().pattern;
    const uint32_t span = bar_span(c);
    c.edit_pattern(t, p, "Copy bar", [&] {
        auto& pattern = c.pattern();
        if ((to + 1) * span > pattern.length) {
            const uint32_t grown = std::min<uint32_t>((to + 1) * span, c.project.max_length());
            if (grown <= to * span) return;
            pattern.length = grown;
            pattern.free = false;
        }
        std::vector<Event> copied;
        for (const auto& e : pattern.events)
            if (e.tick >= from * span && e.tick < (from + 1) * span) { Event moved = e; moved.tick = e.tick - from * span + to * span; copied.push_back(moved); }
        auto& events = pattern.events;
        events.erase(std::remove_if(events.begin(), events.end(), [&](const Event& e) { return e.tick >= to * span && e.tick < (to + 1) * span; }), events.end());
        events.insert(events.end(), copied.begin(), copied.end());
        std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
            return a.tick != b.tick ? a.tick < b.tick : a.key < b.key;
        });
        c.sync_pattern(t, p);
    });
}

void bar_note(Context& c, unsigned bar, int key, uint8_t velocity) {
    if (key < 0 || key > 127) return;
    const unsigned t = c.ui.track, p = c.track().pattern;
    const uint32_t q = c.pattern().q(), from = bar * bar_span(c);
    c.edit_pattern(t, p, "Bar notes", [&] {
        auto& pattern = c.pattern();
        auto& events = pattern.events;
        auto on_step = [&](unsigned s) {
            return std::any_of(events.begin(), events.end(), [&](const Event& e) { return e.key == key && e.tick == from + s * q; });
        };
        bool all = true;
        for (unsigned s = 0; s < bar_steps && from + s * q < pattern.length; ++s) all = all && on_step(s);
        if (all) {
            events.erase(std::remove_if(events.begin(), events.end(), [&](const Event& e) {
                return e.key == key && e.tick >= from && e.tick < from + bar_steps * q && (e.tick - from) % q == 0;
            }), events.end());
        } else {
            for (unsigned s = 0; s < bar_steps && from + s * q < pattern.length; ++s) {
                if (on_step(s)) continue;
                Event e;
                e.tick = from + s * q;
                e.length = q;
                e.key = uint8_t(key);
                e.velocity = velocity;
                events.push_back(e);
            }
            std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
                return a.tick != b.tick ? a.tick < b.tick : a.key < b.key;
            });
        }
        c.sync_pattern(t, p);
    });
}

bool bar_loop(Context& c, unsigned first, unsigned last) {
    if (first > last) std::swap(first, last);
    if (first != 0) { c.notice(ui::Icon::Ban, "Starts bar 1"); return false; }
    c.set_length(std::min<uint32_t>((last + 1) * bar_span(c), c.project.max_length()));
    return true;
}

} // namespace melodee
