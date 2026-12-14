// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// STRUM: strings, and a chord's notes on them in the order they are played, left to right by TIME, as large as TILT
// leaves their velocity, with the plectrum where the stroke ends. Alternate has the stroke back too.
#include "melodee/note_fx_screens/screens.h"
#include <algorithm>
#include <string>

namespace melodee::note_fx_screens {

void draw_strum(Sheet& s) {
    constexpr unsigned strings = 6, notes = 4;
    constexpr unsigned chord[notes] {0, 3, 7, 10}; // C minor seventh
    const float top = s.page ? 34 : 8, bottom = s.h - 54, gap = (bottom - top) / strings;
    const float fits = std::min(1.0f, gap / (s.page ? 21.0f : 13.0f)); // a lower area: smaller dots
    const int time = s.value(0), dir = s.value(1);
    auto y_of = [&](unsigned string) { return bottom - gap * (float(string) + 0.5f); };

    if (s.page) s.title();
    for (unsigned n = 0; n < strings; ++n) {
        const bool lit = n < notes;
        s.line(s.page ? s.x(34) : 0, y_of(n), s.w, y_of(n), lit ? s.look.ink : s.look.soft, 3.2f - float(n) * 0.42f);
        if (s.page && lit) s.note(chord[n], true, s.x(19), y_of(n) + 4.5f, 13.5f, s.look.ink);
    }

    // How far apart: much for the first milliseconds, less and less towards TIME's end, where the stroke fills the width.
    struct Room { float step, most, bend, first; };
    const Room room = s.page ? Room {50, 68.5f, 8.38f, 76} : Room {54, 80, 11.14f, 58}; // step, first: at 18 ms
    const float single = room.step * (18 + room.bend) / 18 * float(time) / (float(time) + room.bend);
    const bool both = dir == 2;
    const float step = s.x(both ? single * (s.page ? 26 : 30) / room.most : single);
    const float first = s.x(both ? (s.page ? 56 : 24) : room.first - (s.page ? 26 : 44) * std::max(0.0f, (single - room.step) / (room.most - room.step)));
    const float back = s.x(s.page ? 172 : 156); // Alternate: where the stroke back starts

    const float tilt = 0.9f * float(s.value(2)) / 100, radius = (s.page ? 10.5f : 8.5f) * fits;
    auto chord_dots = [&](float from, bool down) {
        for (unsigned n = 0; n < notes; ++n) {
            const float at = from + float(n) * step, y = y_of(down ? notes - 1 - n : n);
            const float part = (1 + tilt * float(n) / (notes - 1)) / std::max(1.0f, 1 + tilt); // the loudest is the full size
            const float r = std::max(1.8f, radius * part);
            s.g.setColour(s.look.ground);
            s.g.fillEllipse(at - r - 2.5f, y - r - 2.5f, 2 * r + 5, 2 * r + 5);
            s.g.setColour(s.own(0xa62b14));
            s.g.fillEllipse(at - r, y - r, 2 * r, 2 * r);
            if (!s.page) continue;
            const std::string ms = std::to_string(int(n) * time);
            if (step >= s.x(22) && gap > 18) s.text(ms, at, y - r - 5, {12, true, s.look.ink, Sheet::At::Centre, 0, 5}); // over its note
            else if (gap > 10 && (time || !n)) s.text(ms, at + r + 5, y + 4, {12, true, s.look.ink, Sheet::At::Left, 0, 5}); // close together: beside it
        }
    };
    chord_dots(first, dir == 1);
    if (both) chord_dots(back, true);

    // The plectrum, off the last string.
    const bool down = dir != 0;
    const float last = (both ? back : first) + 3 * step, off = (s.page ? gap * 0.88f - 4 : gap * 0.815f - 8);
    const float y = down ? std::min(y_of(0) + off, bottom - 9 * fits) : std::max(y_of(notes - 1) - off, top + 12 * fits);
    juce::Path plectrum;
    plectrum.startNewSubPath(0, 15);
    plectrum.cubicTo(-6, 9, -13, -1, -12, -8);
    plectrum.cubicTo(-11, -15, 11, -15, 12, -8);
    plectrum.cubicTo(13, -1, 6, 9, 0, 15);
    plectrum.closeSubPath();
    const float size = (s.page ? 1.15f : 0.95f) * fits;
    s.g.setColour(s.look.ink);
    s.g.fillPath(plectrum, juce::AffineTransform::scale(size).rotated(juce::degreesToRadians(38.0f)).scaled(1, down ? -1.0f : 1.0f)
                               .translated(last + s.x(s.page ? 44 : 46), y));
    s.controls(1u << 1);
}

} // namespace melodee::note_fx_screens
