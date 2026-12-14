// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// SCALE: a glockenspiel of thirteen bars, the keys C to C. A bar is the note its key plays: in colour on the scale,
// hollow off it, with an arrow to the bar FIT takes it to or a cross where Drop leaves it out. TRANSPOSE moves the notes
// along under the keys; higher notes are shorter bars. On the Drums layout the effect does nothing: each key is its note.
#include "melodee/model/scales.h"
#include "melodee/note_fx_screens/screens.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace melodee::note_fx_screens {
namespace {

constexpr int bars = 13;
constexpr uint32_t colours[12] {0xc8352b, 0xd4502b, 0xe0702a, 0xe6a62a, 0xa3a038, 0x5e9a46, 0x45936a, 0x2b8c8c, 0x2f62a6, 0x4e55a2, 0x6c479b, 0x9a3f66};

} // namespace

// Flats when they name fewer of the scale's notes by one letter. As many either way: a minor third takes flats, but not
// where the fifth is a sharp (B's, F#). A key the app calls a sharp keeps sharps.
bool with_flats(unsigned root, unsigned mask) {
    if (std::strchr(note_letter(root), '#')) return false;
    unsigned sharp = 0, flat = 0, sharps = 0, flats = 0;
    for (unsigned n = 0; n < 12; ++n) {
        if (!(mask >> n & 1)) continue;
        const unsigned pitch = (root + n) % 12;
        sharp |= 1u << (note_letter(pitch)[0] - 'A');
        flat |= 1u << (note_letter(std::strchr(note_letter(pitch), '#') ? pitch + 1 : pitch)[0] - 'A');
    }
    for (unsigned n = 0; n < 7; ++n) { sharps += sharp >> n & 1; flats += flat >> n & 1; }
    if (flats != sharps) return flats > sharps;
    return (mask >> 3 & 1) && !(mask >> 4 & 1) && !std::strchr(note_letter(root + 7), '#');
}

void draw_scale(Sheet& s) {
    const bool drums = s.state.drums;
    const int fit = s.value(0), by = drums ? 0 : s.value(3);
    const unsigned root = s.value(1) ? unsigned(s.value(1) - 1) : s.state.root % 12u;
    const unsigned mask = scales()[(s.value(2) ? unsigned(s.value(2) - 1) : s.state.scale) % scales().size()].mask;
    const bool flats = !drums && with_flats(root, mask);
    const float top = s.page ? 58 : 18, bottom = s.h - (s.page ? 82 : 54), full = bottom - top - 2, middle = (top + bottom) / 2;
    const float slope = 0.032f * (1 + float(by) / 48), wide = s.x(20);
    auto on = [&](int bar) { return drums || (mask >> ((bar + by - int(root)) % 12 + 12) % 12 & 1) != 0; };
    auto left = [&](int bar) { return s.x(10 + float(bar) * 23.2f); };
    auto over = [&](int bar) { return top - 2 + float(bar) * slope / 2 * full; }; // just over a bar
    if (s.page) s.title();

    for (int n = 0; n < bars; ++n) {
        const float tall = full * (1 - float(n) * slope), y = middle - tall / 2, x = left(n), centre = x + wide / 2;
        if (on(n)) {
            const unsigned pitch = unsigned(((n + by) % 12 + 12) % 12);
            s.g.setColour(s.own(colours[pitch]));
            s.g.fillRoundedRectangle(x, y, wide, tall, 3);
            if (const float in = std::min(7.0f, tall * 0.22f); !s.page || tall > 34) { // the pins
                s.g.setColour(s.look.ground);
                for (float pin : {y + in, y + tall - in}) s.g.fillEllipse(centre - 2.2f, pin - 2.2f, 4.4f, 4.4f);
            }
            if (s.page && tall > 12) s.note(pitch, flats, centre, middle + 5, 13.5f, s.bypass ? s.look.ground : juce::Colours::white, wide - 1);
            continue;
        }
        s.g.setColour(s.look.soft);
        s.g.drawRoundedRectangle(x + 1, y + 1, wide - 2, tall - 2, 3, 1.6f);
        if (fit == 3) {
            s.line(centre - 3.5f, over(n) - 8, centre + 3.5f, over(n) - 1, s.look.ink, 1.8f);
            s.line(centre - 3.5f, over(n) - 1, centre + 3.5f, over(n) - 8, s.look.ink, 1.8f);
            continue;
        }
        int to = n; // as the engine looks: down first, a tie goes down
        for (int d = 1; d < 12 && to == n; ++d) {
            if (fit != 1 && on(n - d)) to = n - d;
            else if (fit != 2 && on(n + d)) to = n + d;
        }
        const float way = to < n ? -1.0f : 1.0f, ay = over(n), end = juce::jlimit(6.0f, s.w - 6, left(to) + wide / 2), ey = over(to) - 1;
        const float lift = std::min(15 + 3.0f * float(std::abs(to - n) - 1), 2 * (ay - (s.page ? 30.0f : 1.0f)));
        juce::Path arrow, head;
        arrow.startNewSubPath(centre, ay);
        arrow.quadraticTo((centre + end) / 2, ay - lift, end, ey);
        s.stroke(arrow, s.look.ink, 1.8f);
        head.addTriangle(end + way * 3.5f, ey - 4.5f, end + way, ey + 3, end - way * 5.5f, ey - 1.5f);
        s.g.setColour(s.look.ink);
        s.g.fillPath(head);
    }
    s.controls(7u);
}

} // namespace melodee::note_fx_screens
