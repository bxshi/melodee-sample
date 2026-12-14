// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// RANDOM: seven notes as dice, the same throw each time. VELOCITY sets how far their sizes differ, CHANCE leaves some
// out (an outline), OCTAVE lifts some to a line above, and RANGE adds lines. A kit has neither: its dice stay on the line.
#include "melodee/note_fx_screens/screens.h"
#include <algorithm>
#include <string>

namespace melodee::note_fx_screens {
namespace {

// drop: plays while CHANCE is above it. lift: moves while OCTAVE is above it, to line 1 + octave * RANGE.
struct Die { uint8_t pips; float softer; uint8_t drop, lift; float octave, turn; };
constexpr Die thrown[] {
    {5, 0.00f, 0, 90, 0.9f, -9}, {3, 0.28f, 62, 45, 0.5f, 14}, {6, 0.08f, 37, 0, 0.95f, 7}, {2, 0.20f, 88, 75, 0.1f, -16},
    {4, 0.34f, 50, 30, 0.7f, 21}, {5, 0.10f, 25, 60, 0.4f, -5}, {1, 0.25f, 74, 15, 0.3f, -13},
};
// Each face's pips on a grid of three by three, a bit each from the top left.
constexpr unsigned faces[7] {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16d};

} // namespace

void draw_random(Sheet& s) {
    const float top = s.page ? 34 : 6, bottom = s.h - (s.page ? 82 : 54), fits = std::min(1.0f, (bottom - top) / 84);
    const float base = bottom - (s.page ? 20 : 22) * fits, high = top + (s.page ? 22 : 20) * fits;
    const int velocity = s.value(0), chance = s.value(1), octave = s.value(2), range = s.value(3);
    auto line_of = [&](int octaves) { return base - (base - high) * float(octaves) / float(range); };
    auto y_of = [&](const Die& die) { return chance > die.drop && octave > die.lift ? line_of(1 + int(die.octave * float(range))) : base; };
    auto size_of = [&](const Die& die) { return (s.page ? 34 : 32) * std::min(fits, s.k) * std::max(0.3f, 1 - die.softer * float(velocity) / 35); };
    if (s.page) s.title();

    s.line(0, base, s.w, base, s.look.soft, 1.5f);
    for (int n = 1; n <= range && !s.state.kit; ++n) {
        const float dash[] {2, 5};
        s.g.setColour(s.look.soft);
        s.g.drawDashedLine({0, line_of(n), s.w, line_of(n)}, dash, 2, 1.5f);
        if (!s.page || (base - high) / float(range) <= 14) continue;
        const float first = y_of(thrown[0]), line = line_of(n);
        const std::string label = "+" + std::to_string(12 * n);
        const Sheet::Type type {12.5f, true, s.look.ink, Sheet::At::Left};
        if (line - 6 < first - size_of(thrown[0]) * 0.58f) s.text(label, s.x(8), line - 6, type);
        else if (line > first + 1) s.text(label, s.x(2), line + 13, {11.5f, true, s.look.ink, Sheet::At::Left}); // the first die is above: under its line, beside the die's arrow
    }
    float x = s.x(28);
    for (const auto& die : thrown) {
        const bool plays = chance > die.drop;
        const float y = y_of(die), size = size_of(die), half = size / 2;
        const float room = base - y - half, tip = y + half + std::min(3.0f, room / 3), point = std::min(6.0f, base - tip);
        if (room > 6) {
            s.line(x, base, x, tip, s.look.ink, 1.5f);
            juce::Path head;
            head.startNewSubPath(x - point * 2 / 3, tip + point);
            head.lineTo(x, tip);
            head.lineTo(x + point * 2 / 3, tip + point);
            s.stroke(head, s.look.ink, 1.5f);
        }
        const auto turn = juce::AffineTransform::rotation(juce::degreesToRadians(die.turn)).translated(x, y);
        juce::Path body;
        body.addRoundedRectangle(-half, -half, size, size, size * 0.18f);
        body.applyTransform(turn);
        s.g.setColour(plays ? s.look.ink : s.look.ground);
        s.g.fillPath(body);
        if (!plays) {
            const float dash[] {3, 3};
            juce::Path outline;
            juce::PathStrokeType(1.6f).createDashedStroke(outline, body, dash, 2);
            s.g.setColour(s.look.ink);
            s.g.fillPath(outline);
        } else {
            s.g.setColour(s.bypass ? s.look.ground : juce::Colour(0xffb3262e));
            const float r = size * 0.085f;
            for (int n = 0; n < 9; ++n) {
                if (!(faces[die.pips] >> n & 1)) continue;
                const auto at = juce::Point<float>(float(n % 3 - 1), float(n / 3 - 1)) * (size * 0.26f);
                const auto pip = at.transformedBy(turn);
                s.g.fillEllipse(pip.x - r, pip.y - r, 2 * r, 2 * r);
            }
        }
        x += s.x(44);
    }
    s.controls(0);
}

} // namespace melodee::note_fx_screens
