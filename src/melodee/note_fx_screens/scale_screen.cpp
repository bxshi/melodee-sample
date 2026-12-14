// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// SCALE: a glockenspiel, one colour a note, higher notes the shorter bars. What each key plays comes from the engine's own
// rule (scale_key()).
// Steps and Convert, and the other modes with MOVE: the twelve keys from the root over the bars of the scale, and a line
// from each key to the bar it plays. A bar no line comes to has no colour; a key that Drop leaves out has a cross on it.
// Nearest, Up, Down and Drop without MOVE: thirteen bars, the keys C to C, in colour on the scale, hollow off it, with an
// arrow to the bar the note goes to or Drop's cross. On the Drums layout the effect does nothing: each key is its note.
#include "melodee/model/scales.h"
#include "melodee/note_fx_screens/screens.h"
#include "melodee/ui/paint.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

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

namespace {

void cross(const Sheet& s, float x, float y, juce::Colour c, float r = 3.5f) {
    s.line(x - r, y - r, x + r, y + r, c, 1.8f);
    s.line(x - r, y + r, x + r, y - r, c, 1.8f);
}

void pins(const Sheet& s, float centre, float y, float tall, float in, float size = 4.4f) {
    s.g.setColour(s.look.ground);
    for (float pin : {y + in, y + tall - in}) s.g.fillEllipse(centre - size / 2, pin - size / 2, size, size);
}

juce::Colour letter_of(const Sheet& s) { return s.bypass ? s.look.ground : juce::Colours::white; }

// A letter's size on a bar: a sharp is 17 wide at 13.5, and reaches further to the right (letter_at()).
float letter_size(float wide) { return juce::jlimit(ui::type::floor, 13.5f, (wide - 6) * 0.9f); }

bool black(int key) { return std::strchr(note_letter(unsigned((key % 12 + 12) % 12)), '#') != nullptr; }

float letter_at(float centre, int key) { return black(key) ? centre - 0.8f : centre; }

// The twelve keys from `first`, a piano's with every key as wide as the others, round the middles `at`.
void piano(const Sheet& s, int first, const std::array<float, 12>& at, float column, float y, float tall) {
    const float left = at[0] - column / 2, right = at[11] + column / 2, half = tall * 0.6f;
    s.g.setColour(s.bypass ? s.look.ground : juce::Colour(0xfffffdf7));
    s.g.fillRect(left, y, right - left, tall);
    s.g.setColour(s.look.ink);
    s.g.drawRect(left, y, right - left, tall, 1.2f);
    for (int n = 0; n < 12; ++n) {
        if (black(first + n)) {
            s.g.fillRect(at[size_t(n)] - column * 0.36f, y, column * 0.72f, half);
            if (n && n < 11) s.line(at[size_t(n)], y + half, at[size_t(n)], y + tall, s.look.ink, 1);
        } else if (n && !black(first + n - 1)) {
            s.line(at[size_t(n)] - column / 2, y, at[size_t(n)] - column / 2, y + tall, s.look.ink, 1);
        }
    }
}

void draw_lines(Sheet& s, unsigned root, unsigned mask, bool flats) {
    const auto mode = ScaleMode(s.value(0));
    const unsigned project = s.state.root % 12u, from = scales()[s.state.scale % scales().size()].mask;
    const bool steps = mode == ScaleMode::Steps, convert = mode == ScaleMode::Convert;
    const int first = steps ? scale_home(s.value(4), project) : 60 + int(convert ? project : root); // the octave counts in Steps alone
    auto plays = [&](int n) { return scale_key(s.state.slot, first + n, project, s.state.scale); };
    std::array<int, 12> to {};
    int low = INT32_MAX, high = INT32_MIN; // the notes to draw: those played, and from the one the root plays without MOVE
    auto reach = [&](int key) { low = std::min(low, key); high = std::max(high, key); };
    auto still = s.state.slot;
    still.params[3] = 0;
    if (const int key = scale_key(still, first, project, s.state.scale); key != scale_no_key) reach(key);
    for (int n = 0; n < 12; ++n) {
        to[size_t(n)] = convert && !(from >> n & 1) ? scale_no_key : plays(n);
        if (to[size_t(n)] != scale_no_key) reach(to[size_t(n)]);
    }
    std::vector<int> notes;
    for (int key = low; key <= high; ++key) if (mask >> (((key - int(root)) % 12 + 12) % 12) & 1) notes.push_back(key);
    // A far MOVE: only so many of the bars it passes over that the others keep their letters.
    auto played = [&](int key) { return std::find(to.begin(), to.end(), key) != to.end(); };
    while (notes.size() > 14 && !played(notes.front())) notes.erase(notes.begin());
    while (notes.size() > 14 && !played(notes.back())) notes.pop_back();

    const float top = s.page ? 31 : 2, bottom = s.h - (s.page ? 82 : 54), room = bottom - top;
    const float keys = room * (s.page ? 0.23f : 0.25f), gap = room * 0.2f, start = top + keys + gap, full = bottom - start - 2;
    const float column = s.x(24.6f), left = (s.w - 12 * column) / 2;
    std::array<float, 12> at {};
    for (size_t n = 0; n < 12; ++n) at[n] = left + (float(n) + 0.5f) * column;
    piano(s, first, at, column, top, keys);

    const float apart = 12 * column / float(notes.size()), wide = std::min(s.x(21), apart * 0.78f);
    const float octave = steps ? 1 - 0.03f * float(s.value(4) + 1) : 1; // a lower HOME has longer bars
    auto middle = [&](size_t bar) { return left + (float(bar) + 0.5f) * apart; };
    auto tall = [&](size_t bar) { return full * octave * (1 - 0.34f * float(bar) / float(std::max<size_t>(notes.size() - 1, 12))); };
    const float least = tall(notes.size() - 1);
    const bool pinned = wide > 8 && least > 22, lettered = wide > 14.2f && least > 14; // all the bars alike
    for (size_t bar = 0; bar < notes.size(); ++bar) {
        const bool sounds = played(notes[bar]) && notes[bar] >= 0 && notes[bar] < 128;
        const float height = tall(bar), y = start + (full - height) / 2, x = middle(bar);
        const unsigned pitch = unsigned((notes[bar] % 12 + 12) % 12);
        s.g.setColour(sounds ? s.own(colours[pitch]) : s.look.soft);
        if (sounds) s.g.fillRoundedRectangle(x - wide / 2, y, wide, height, 3);
        else s.g.drawRoundedRectangle(x - wide / 2 + 1, y + 1, wide - 2, height - 2, 3, 1.4f);
        if (!sounds) continue;
        if (pinned) pins(s, x, y, height, std::min(7.0f, height * 0.15f), s.page ? 4.4f : 3.4f);
        if (lettered) s.note(pitch, flats, letter_at(x, notes[bar]), y + height / 2 + 5, letter_size(wide), letter_of(s));
    }
    for (size_t n = 0; n < 12; ++n) {
        const bool dark = black(first + int(n));
        const float tip = keys * (dark ? 0.6f : 1.0f), y = top + tip;
        if (to[n] == scale_no_key && !convert) cross(s, at[n], top + tip / 2, dark ? s.look.ground : s.look.ink, std::min(3.5f, tip * 0.3f));
        if (to[n] < 0 || to[n] > 127) continue; // not played, as in the engine
        const size_t bar = size_t(std::find(notes.begin(), notes.end(), to[n]) - notes.begin());
        if (bar == notes.size()) continue;
        const float end = start + (full - tall(bar)) / 2;
        const auto colour = s.own(colours[unsigned(to[n]) % 12]);
        juce::Path path;
        path.startNewSubPath(at[n], y);
        path.lineTo(at[n], top + keys);
        path.lineTo(middle(bar), end + 1);
        s.stroke(path, colour, 2.2f);
        s.g.setColour(colour);
        s.g.fillEllipse(at[n] - 2.4f, y - 2.4f, 4.8f, 4.8f);
    }
}

void draw_arrows(Sheet& s, unsigned root, unsigned mask, bool flats) {
    const bool drums = s.state.drums;
    const float top = s.page ? 58 : 18, bottom = s.h - (s.page ? 82 : 54), full = bottom - top - 2, middle = (top + bottom) / 2;
    const float slope = 0.032f, wide = s.x(20);
    auto on = [&](int bar) { return drums || (mask >> ((bar - int(root)) % 12 + 12) % 12 & 1) != 0; };
    auto left = [&](int bar) { return s.x(10 + float(bar) * 23.2f); };
    auto over = [&](int bar) { return top - 2 + float(bar) * slope / 2 * full; }; // just over a bar
    for (int n = 0; n < bars; ++n) {
        const float tall = full * (1 - float(n) * slope), y = middle - tall / 2, x = left(n), centre = x + wide / 2;
        if (on(n)) {
            const unsigned pitch = unsigned(n % 12);
            s.g.setColour(s.own(colours[pitch]));
            s.g.fillRoundedRectangle(x, y, wide, tall, 3);
            if (!s.page || tall > 34) pins(s, centre, y, tall, std::min(7.0f, tall * 0.22f));
            if (s.page && tall > 12) s.note(pitch, flats, letter_at(centre, n), middle + 5, letter_size(wide), letter_of(s));
            continue;
        }
        s.g.setColour(s.look.soft);
        s.g.drawRoundedRectangle(x + 1, y + 1, wide - 2, tall - 2, 3, 1.6f);
        const int key = scale_key(s.state.slot, 60 + n, s.state.root, s.state.scale);
        if (key == scale_no_key) { cross(s, centre, over(n) - 4.5f, s.look.ink); continue; }
        const int to = key - 60;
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
}

} // namespace

void draw_scale(Sheet& s) {
    const unsigned root = s.value(1) ? unsigned(s.value(1) - 1) : s.state.root % 12u;
    const unsigned mask = scales()[(s.value(2) ? unsigned(s.value(2) - 1) : s.state.scale) % scales().size()].mask;
    const bool flats = !s.state.drums && with_flats(root, mask);
    if (s.page) s.title();
    if (s.state.drums || (s.value(0) >= int(ScaleMode::Nearest) && !s.value(3))) draw_arrows(s, root, mask, flats);
    else draw_lines(s, root, mask, flats);
    s.controls(7u);
}

} // namespace melodee::note_fx_screens
