// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// ECHO: a note's sound wave and its repeats over a ruler of sixteenths. TIME sets how far apart, DECAY how large each
// is, PITCH how much higher or lower, GATE how thick.
#include "melodee/engine/effect_info.h"
#include "melodee/note_fx_screens/screens.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace melodee::note_fx_screens {

void draw_echo(Sheet& s) {
    const float top = s.page ? 34 : 8, bottom = s.h - (s.page ? 82 : 54), ruler = bottom - (s.page ? 22 : 10);
    const float middle = (top + ruler) / 2 - 1, tall = ruler - top - 6;
    const double quarters = delay_sync_quarters(s.value(0));
    const unsigned repeats = unsigned(s.value(1));
    const int decay = s.value(2), pitch = s.value(3);
    const auto hot = s.own(0xf2694a);
    if (s.page) s.title();

    // From 1/32 to a bar the repeats move apart, by the note value's octave; more than three share three's width.
    const float octave = juce::jlimit(0.0f, 1.0f, float(std::log2(quarters) + 3) / 5), over = std::max(0.0f, (octave - 0.4f) / 0.6f);
    const float part = octave < 0.4f ? 0.45f + octave / 0.4f * 0.41364f : 0.86364f + over * 0.13636f;
    const float first = s.x(34 - 18 * over), step = s.x(std::min(88.0f, 264.0f / float(repeats)) * part);

    // What the engine plays: each repeat DECAY softer than the one before, none after one that is silent.
    std::array<int, 9> level {100};
    unsigned played = 0;
    while (played < repeats && level[played] * (100 - decay) / 100 > 0) { level[played + 1] = level[played] * (100 - decay) / 100; ++played; }
    // PITCH: the whole rise by its size; the waves shrink until it fits over the ruler.
    auto rise = [&](unsigned n) { return pitch ? tall * (0.1f + 0.5f * float(std::abs(pitch)) / 12) * float(n) / float(repeats) : 0.0f; };
    float reach = tall / 2;
    for (unsigned n = 1; n <= played; ++n) reach = std::max(reach, rise(n) + tall * float(level[n]) / 200);
    const float shrink = tall / (tall / 2 + reach), up = pitch < 0 ? -1.0f : 1.0f, source = middle + up * (tall - tall * shrink) / 2;

    // Each wave half an ellipse, narrower where the next one or the edge is close.
    const float thin = std::min(1.0f, tall / 66) * float(s.value(4)) / 80;
    auto stroke_of = [&](unsigned n) { return juce::jlimit(1.0f, std::max(1.0f, step * 0.3f), (2 + 7 * float(level[n]) / 100) * thin); };
    float narrow = std::min(s.k, 0.72f * step / (tall * shrink / 2 * 0.62f));
    for (unsigned n = 1; n <= played; ++n)
        narrow = std::min(narrow, (s.x(314) - first - float(n) * step - stroke_of(n) / 2) / (tall * shrink * float(level[n]) / 200 * 0.62f));
    for (unsigned n = 0; n <= played; ++n) {
        const float at = first + float(n) * step, half = tall * shrink * float(level[n]) / 200, y = source - up * rise(n) * shrink;
        juce::Path wave;
        wave.addCentredArc(at, y, half * 0.62f * narrow, half, 0, 0, juce::MathConstants<float>::pi, true);
        if (n) { s.stroke(wave, s.look.ink, stroke_of(n)); continue; }
        wave.closeSubPath();
        s.g.setColour(hot);
        s.g.fillPath(wave);
    }

    // The ruler: a long mark at each repeat, short ones at sixteenths, at fewer where those would run together.
    s.line(s.x(14), ruler, s.x(306), ruler, s.look.soft, 1.5f);
    float mark = step / float(quarters * 4);
    while (mark < 5) mark *= 2;
    for (float at = first; at <= s.x(306); at += mark) {
        const float place = (at - first) / step;
        if (place > float(repeats) + 0.02f || std::abs(place - std::round(place)) * step > 1) s.line(at, ruler, at, ruler + 3, s.look.soft, 1.5f);
    }
    for (unsigned n = 0; n <= repeats; ++n) s.line(first + float(n) * step, ruler, first + float(n) * step, ruler + 6, n <= played ? s.look.ink : s.look.soft, 1.5f);

    if (s.page) { // the velocities, left out where there is no room between two
        float free = 0;
        for (unsigned n = 0; n <= played; ++n) {
            const Sheet::Type type {12.5f, true, n ? s.look.ink : hot};
            const std::string words = std::to_string(level[n]);
            const float half = s.width_of(words, type) / 2, at = std::max(first + float(n) * step + 2, half + 2);
            if (at - half < free) continue;
            s.text(words, at, ruler + 19, type);
            free = at + half + 4;
        }
    }
    s.controls(0);
}

} // namespace melodee::note_fx_screens
