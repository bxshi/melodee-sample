// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The built-in MIDI FX's own screens (src/melodee/note_fx_screens/), drawn as a host draws a plug-in's.
#include "melodee/model/scales.h"
#include "melodee/note_fx_screens/screens.h"
#include "melodee/ui/paint.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

using namespace melodee;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace {

constexpr NoteFxKind kinds[] {NoteFxKind::Strum, NoteFxKind::Echo, NoteFxKind::Scale, NoteFxKind::Random};
constexpr std::pair<uint32_t, uint32_t> sizes[] {{320, 144}, {320, 218}, {240, 96}, {240, 160}};
constexpr uint32_t guard = 0xdeadbeefu;

struct Drawn {
    uint32_t w, h, stride;
    std::vector<uint32_t> all; // three rows over and under, seven pixels past each row's end
    sample_screen_frame_t frame {};
    Drawn(uint32_t width, uint32_t height) : w(width), h(height), stride(width + 7), all(size_t(stride) * (height + 6), guard) {
        frame.pixels = all.data() + 3 * stride;
        frame.width = w; frame.height = h; frame.stride = stride;
        frame.area = h <= 144 ? SAMPLE_SCREEN_STRIP : SAMPLE_SCREEN_PAGE;
        frame.redraw_all = 1;
        for (int k = 0; k < 3; ++k) frame.pots[k] = -1;
    }
    uint32_t at(uint32_t x, uint32_t y) const { return all[size_t(y + 3) * stride + x]; }
    bool draw(const NoteFxScreenState& state) { return note_fx_screen(state.slot.kind)->draw(&state, &frame); }
    bool guarded() const {
        for (size_t n = 0; n < all.size(); ++n) {
            const size_t row = n / stride, col = n % stride;
            const bool inside = row >= 3 && row < h + 3 && col < w;
            if (inside ? all[n] > 0xffffffu : all[n] != guard) return false; // and every pixel of the area is drawn
        }
        return true;
    }
    unsigned count(uint32_t colour, uint32_t y0, uint32_t y1) const {
        unsigned n = 0;
        for (uint32_t y = y0; y < y1; ++y) for (uint32_t x = 0; x < w; ++x) n += at(x, y) == colour;
        return n;
    }
};

NoteFxScreenState state_of(NoteFxKind kind) { return {new_note_fx(kind), 0, 1}; } // C minor

void sizes_and_guards() {
    CHECK(!note_fx_screen(NoteFxKind::None) && !note_fx_screen(NoteFxKind::Plugin) && !note_fx_screen(NoteFxKind::Count));
    for (auto kind : kinds) for (auto [w, h] : sizes) {
        Drawn d(w, h);
        CHECK(d.draw(state_of(kind)));
        CHECK(d.guarded());
    }
    for (auto kind : kinds) { // the rows choose the layout, not the area's name
        Drawn strip(320, 144), named(320, 144), page(320, 145);
        named.frame.area = SAMPLE_SCREEN_PAGE;
        strip.draw(state_of(kind)); named.draw(state_of(kind)); page.draw(state_of(kind));
        CHECK(strip.all == named.all);
        bool same = true;
        for (uint32_t y = 0; y < 60; ++y) for (uint32_t x = 0; x < 320; ++x) same = same && strip.at(x, y) == page.at(x, y);
        CHECK(!same);
        Drawn dense(640, 288); // more pixels a unit: the same picture, finer
        CHECK(dense.draw(state_of(kind)) && dense.guarded());
        CHECK(dense.at(4, 284) == strip.at(2, 142));
    }
}

void draws_only_changes() {
    for (auto kind : kinds) {
        Drawn d(320, 218);
        auto state = state_of(kind);
        CHECK(d.draw(state));
        d.frame.redraw_all = 0;
        const auto before = d.all;
        d.frame.time_ms = 500; d.frame.playing = 1; d.frame.colour = 0x123456; // not in its picture
        CHECK(!d.draw(state) && d.all == before);
        const auto& info = note_fx_info(kind);
        for (unsigned n = 0; n < 6; ++n) {
            if (!info.params[n].label) continue;
            auto& value = state.slot.params[n];
            value = int16_t(value < info.params[n].high ? value + 1 : value - 1);
            CHECK(d.draw(state) && d.all != before && !d.draw(state));
            value = info.params[n].initial;
            CHECK(d.draw(state) && d.all == before);
        }
        state.slot.bypass = true;
        CHECK(d.draw(state) && d.all != before);
        state.slot.bypass = false;
        CHECK(d.draw(state));
        // A pot that has not met its value is marked; one that drives it is not, wherever it is.
        d.frame.pots[1] = 90;
        CHECK(d.draw(state) && d.all != before);
        const auto marked = d.all;
        d.frame.pots[1] = 40;
        CHECK(d.draw(state) && d.all != marked);
        d.frame.pots_live[1] = 1;
        CHECK(d.draw(state) && d.all == before);
        d.frame.pots[1] = 41;
        CHECK(!d.draw(state));
        d.frame.redraw_all = 1;
        CHECK(d.draw(state));
        d.frame.redraw_all = 0;
        Drawn other(320, 144);
        other.frame.redraw_all = 0;
        CHECK(other.draw(state)); // another size
    }
    Drawn d(320, 144); // the project's key at all times (HOME is its root), its scale only where it changes what plays
    auto state = state_of(NoteFxKind::Scale);
    d.draw(state);
    d.frame.redraw_all = 0;
    state.root = 3;
    CHECK(d.draw(state));
    state.scale = 0;
    CHECK(d.draw(state));
    state.slot.params[1] = state.slot.params[2] = 1;
    CHECK(d.draw(state));
    state.scale = 4; // Steps with a scale of its own
    CHECK(!d.draw(state));
    state.root = 5;
    CHECK(d.draw(state));
    state.slot.params[0] = 1; // Convert reads both
    CHECK(d.draw(state));
    state.scale = 2;
    CHECK(d.draw(state));
    state.slot.params[0] = 2; // Nearest with its own
    CHECK(d.draw(state));
    state.scale = 3;
    CHECK(!d.draw(state));
}

void values_fit() {
    std::vector<ui::TextIssue> issues;
    unsigned drawn = 0;
    auto look = [&](const NoteFxScreenState& state) {
        for (auto [w, h] : sizes) for (int held = 0; held < 2; ++held) {
            Drawn d(w, h);
            d.frame.shift = uint8_t(held);
            for (int k = 0; k < 3; ++k) d.frame.pots[k] = int16_t(64 * k - (k == 2)); // all three marked
            ui::audit_text(&issues);
            CHECK(d.draw(state) && d.guarded());
            ui::audit_text(nullptr);
            for (const auto& i : issues)
                std::fprintf(stderr, "%s %ux%u shift %d: '%s' size %.1f needs %.1f box %.1f %s %s\n", note_fx_info(state.slot.kind).name, w, h, held,
                             i.text.toRawUTF8(), i.size, i.needed, i.box, i.why.toRawUTF8(), i.with.toRawUTF8());
            CHECK(issues.empty());
            ++drawn;
        }
    };
    for (bool kit : {false, true}) for (auto kind : kinds) {
        const auto& info = note_fx_info(kind);
        for (unsigned n = 0; n < 6; ++n) // every value of every parameter
            for (int v = info.params[n].low; note_fx_has(kind, n, kit) && v <= info.params[n].high; ++v) {
                auto state = state_of(kind);
                state.kit = kit;
                state.slot.params[n] = int16_t(v);
                look(state);
            }
        for (unsigned mask = 0; mask < 64; ++mask) { // and their ends together
            auto state = state_of(kind);
            state.kit = kit;
            for (unsigned n = 0; n < 6; ++n) if (info.params[n].label) state.slot.params[n] = mask >> n & 1 ? info.params[n].high : info.params[n].low;
            look(state);
        }
    }
    for (unsigned root = 0; root < 12; ++root) for (unsigned scale = 0; scale < scales().size(); ++scale) for (int mode = 0; mode < 6; ++mode) for (int move : {0, 2}) {
        if (move && mode == 2 && scale % 3) continue; // enough of them
        auto state = state_of(NoteFxKind::Scale);
        state.root = uint8_t(root); state.scale = uint8_t(scale); state.slot.params[0] = int16_t(mode); state.slot.params[3] = int16_t(move);
        look(state);
    }
    CHECK(drawn > 1000);
}

void controls() {
    for (auto kind : kinds) {
        const auto* screen = note_fx_screen(kind);
        const auto state = state_of(kind);
        Drawn d(320, 218);
        uint32_t ids[3];
        d.draw(state);
        screen->controls(&state, ids);
        CHECK(ids[0] == 0 && ids[1] == 1 && ids[2] == 2);
        d.frame.redraw_all = 0;
        d.frame.shift = 1;
        CHECK(d.draw(state) == (note_fx_info(kind).params[3].label != nullptr)); // STRUM has nothing on SHIFT to show
        screen->controls(&state, ids);
        for (unsigned n = 0; n < 3; ++n) CHECK(ids[n] == (note_fx_info(kind).params[n + 3].label ? n + 3 : SAMPLE_SCREEN_NO_CONTROL));
        d.frame.shift = 0;
        d.draw(state);
        screen->controls(&state, ids);
        CHECK(ids[0] == 0 && ids[1] == 1 && ids[2] == 2);
        for (uint32_t key = 0; key < 5; ++key) { const sample_screen_input_t in {key, 1, 0}; CHECK(!screen->input(&state, &in)); }
    }
}

// The picture itself, not only the words under it, follows each value.
void pictures_follow() {
    for (auto kind : kinds) for (uint32_t h : {144u, 218u}) {
        const auto& info = note_fx_info(kind);
        const uint32_t rows = h == 144 ? h - 54 : h - 82;
        for (unsigned n = 0; n < 6; ++n) {
            if (!info.params[n].label) continue;
            Drawn low(320, h), high(320, h);
            auto state = state_of(kind);
            if (kind == NoteFxKind::Random) state.slot.params[2] = 50; // RANGE is seen on notes that move
            if (kind == NoteFxKind::Scale) state.slot.params[2] = 2;
            state.slot.params[n] = kind == NoteFxKind::Scale && n < 3 ? 1 : info.params[n].low;
            low.draw(state);
            state.slot.params[n] = info.params[n].high;
            high.draw(state);
            unsigned moved = 0;
            for (uint32_t y = 0; y < rows; ++y) for (uint32_t x = 0; x < 320; ++x) moved += low.at(x, y) != high.at(x, y);
            CHECK(moved > 40);
        }
    }
    const uint32_t dark = 0x2a2933, cream = 0xf4ead5, dice = 0xf7ebda, pip = 0xb3262e;
    Drawn d(320, 144);
    auto scale = state_of(NoteFxKind::Scale);
    scale.slot.params[0] = 2;
    d.draw(scale);
    CHECK(d.count(dark, 0, 16) > 20); // arrows over the bars
    scale.slot.params[0] = 5;
    d.draw(scale);
    const unsigned crosses = d.count(dark, 0, 18);
    CHECK(crosses > 5);
    for (int mode = 2; mode < 6; ++mode) {
        scale.slot.params = {int16_t(mode), 3, int16_t(chromatic_scale + 1), 0, 2, 0};
        d.draw(scale);
        CHECK(d.count(dark, 0, 90) == 0); // Chromatic: nothing moves
    }
    auto echo = state_of(NoteFxKind::Echo);
    d.draw(echo);
    CHECK(d.count(cream, 0, 78) > 200);
    echo.slot.params[2] = 100;
    d.draw(echo);
    CHECK(d.count(cream, 0, 78) == 0); // no repeat is left
    auto random = state_of(NoteFxKind::Random);
    random.slot.params[1] = 0;
    d.draw(random);
    CHECK(d.count(pip, 0, 90) == 0 && d.count(dice, 0, 90) > 0);
    random.slot.params[1] = 100;
    d.draw(random);
    CHECK(d.count(dice, 0, 90) > 2000);
}

// Steps and Convert, and MOVE: the lines from the keys and the bars they go to, by their colours.
void lines_to_bars() {
    constexpr uint32_t colours[12] {0xc8352b, 0xd4502b, 0xe0702a, 0xe6a62a, 0xa3a038, 0x5e9a46, 0x45936a, 0x2b8c8c, 0x2f62a6, 0x4e55a2, 0x6c479b, 0x9a3f66};
    Drawn d(640, 288);
    // The notes by their colours from left to right on a row: of lines just under the keys, of bars under their letters.
    // A letter or a pin in a bar does not make it two.
    auto near = [](uint32_t a, uint32_t b) { for (int n = 0; n < 24; n += 8) if (std::abs(int(a >> n & 255) - int(b >> n & 255)) > 8) return false; return true; };
    auto found = [&](uint32_t y) {
        std::vector<unsigned> notes;
        uint32_t last = 0;
        for (uint32_t x = 0; x < 640; ++x) for (unsigned n = 0; n < 12; ++n) {
            if (!near(d.at(x, y), colours[n])) continue;
            if (notes.empty() || notes.back() != n || x - last > 20) notes.push_back(n);
            last = x;
        }
        return notes;
    };
    auto state = state_of(NoteFxKind::Scale);
    std::vector<unsigned> lines, feet;
    auto look = [&](int mode, int key, int scale, int move, unsigned root, unsigned project, int home = 2) {
        state.slot.params = {int16_t(mode), int16_t(key), int16_t(scale), int16_t(move), int16_t(home), 0};
        state.root = uint8_t(root); state.scale = uint8_t(project);
        d.draw(state);
        lines = found(52); feet = found(141);
    };
    using Notes = std::vector<unsigned>;
    const Notes minor {0, 2, 3, 5, 7, 8, 10};
    look(0, 1, 2, 0, 0, chromatic_scale); // Steps: twelve keys, twelve bars, in the scale's order
    CHECK((lines == Notes {0, 2, 3, 5, 7, 8, 10, 0, 2, 3, 5, 7}) && feet == lines);
    look(1, 1, 2, 0, 0, 0); // Convert: the project scale's keys alone
    CHECK(lines == minor && feet == minor);
    look(1, 0, 0, 0, 0, 1);
    CHECK(lines == minor && feet == minor);
    look(1, 1, 11, 0, 0, 0); // a scale of five: two keys to one bar, twice
    CHECK(lines.size() == 7 && (feet == Notes {0, 3, 5, 7, 10}));
    look(0, 1, 2, 2, 0, chromatic_scale); // MOVE: each key's line to the note two further
    CHECK((lines == Notes {3, 5, 7, 8, 10, 0, 2, 3, 5, 7, 8, 10}));
    look(5, 1, 1, 1, 0, chromatic_scale); // Drop with MOVE: the keys left out have no line
    CHECK((lines == Notes {2, 4, 5, 7, 9, 11, 0}));
    // Drop's crosses are on the keys themselves: on the row under the keys there is no ink but the lines' colours.
    for (int move : {2, -1}) {
        look(5, 1, 1, move, 0, chromatic_scale);
        CHECK(d.count(0x2a2933, 56, 84) == 0 && d.count(0xf2e9d7, 8, 24) > 20); // and the black keys' are cut out of them
    }
    // A far MOVE: the bars stay as wide, and have their letters.
    auto white = [&] { return d.count(0xffffff, 110, 150); };
    look(0, 1, 2, 2, 0, chromatic_scale);
    const unsigned letters = white();
    CHECK(letters > 400);
    for (int move : {7, 14, -7, -14}) { look(0, 1, 2, move, 0, chromatic_scale, 4); CHECK(white() > letters / 2 && feet.size() == 12); }
    // A letter keeps a margin in its bar, a sharp too: no white beside the ground.
    for (int key = 1; key <= 12; ++key) for (int move : {0, 2, 5}) for (int mode : {0, 1}) {
        look(mode, key, 2, move, 0, 1);
        for (uint32_t y = 100; y < 160; ++y) for (uint32_t x = 4; x < 636; ++x)
            if (d.at(x, y) == 0xffffff) for (int by : {-4, 4}) CHECK(d.at(uint32_t(int(x) + by), y) != 0xf2e9d7);
    }
    look(0, 1, 1, -14, 0, chromatic_scale, -1); // every note under 0: none played, no line
    CHECK(lines.empty() && feet.empty());
}

// HOME does something in Steps alone: dim on the page in the other modes.
void home_is_dim() {
    for (int held = 0; held < 2; ++held) for (int mode = 0; mode < 6; ++mode) {
        Drawn d(320, 218);
        d.frame.shift = uint8_t(held);
        auto state = state_of(NoteFxKind::Scale);
        state.slot.params[0] = int16_t(mode);
        d.draw(state);
        unsigned move = 0, home = 0;
        for (uint32_t y = 142; y < 162; ++y) for (uint32_t x = 0; x < 320; ++x) if (d.at(x, y) == 0x2a2933) ++(x < 110 ? move : home);
        CHECK(move > 10 && (home > 10) == (mode == 0));
    }
}

// The Drums layout: SCALE leaves every note as it is, so the bars are the keys, whatever its values.
void scale_on_drums() {
    for (uint32_t h : {144u, 218u}) {
        Drawn keys(320, h), d(320, h);
        auto state = state_of(NoteFxKind::Scale);
        state.slot.params = {2, 1, int16_t(chromatic_scale + 1), 0, 2, 0}; // what moves nothing looks so too
        keys.draw(state);
        const uint32_t rows = h == 144 ? h - 54 : h - 82;
        d.draw(state_of(NoteFxKind::Scale));
        d.frame.redraw_all = 0;
        auto drums = state_of(NoteFxKind::Scale);
        drums.drums = true;
        CHECK(d.draw(drums) && !d.draw(drums));
        for (int mode = 0; mode < 6; ++mode) for (int move : {-14, 0, 7}) for (int scale : {0, 2, 11}) {
            drums.slot.params = {int16_t(mode), 3, int16_t(scale), int16_t(move), 2, 0};
            d.draw(drums);
            for (uint32_t y = h == 144 ? 0 : 30; y < rows; ++y) for (uint32_t x = 0; x < 320; ++x) CHECK(d.at(x, y) == keys.at(x, y));
        }
    }
    auto strum = state_of(NoteFxKind::Strum); // no other effect's picture has it
    Drawn d(320, 144);
    d.draw(strum);
    d.frame.redraw_all = 0;
    strum.drums = true;
    CHECK(!d.draw(strum));
}

// On a kit another key would be another pad: no PITCH, OCTAVE or RANGE, in the controls, the words or the picture.
void kits() {
    constexpr uint32_t none = SAMPLE_SCREEN_NO_CONTROL;
    auto kit_of = [](NoteFxKind kind) { auto state = state_of(kind); state.kit = true; return state; };
    auto ids_are = [&](NoteFxKind kind, bool shift, std::array<uint32_t, 3> wanted) {
        for (uint32_t h : {144u, 218u}) {
            Drawn d(320, h);
            d.frame.shift = shift;
            const auto state = kit_of(kind);
            std::array<uint32_t, 3> ids {};
            CHECK(d.draw(state) && d.guarded());
            note_fx_screen(kind)->controls(&state, ids.data());
            CHECK(ids == wanted);
        }
    };
    ids_are(NoteFxKind::Strum, false, {0, 1, 2}); ids_are(NoteFxKind::Strum, true, {none, none, none});
    ids_are(NoteFxKind::Echo, false, {0, 1, 2}); ids_are(NoteFxKind::Echo, true, {none, 4, none});
    ids_are(NoteFxKind::Random, false, {0, 1, none}); ids_are(NoteFxKind::Random, true, {none, none, none});
    ids_are(NoteFxKind::Scale, false, {none, none, none}); ids_are(NoteFxKind::Scale, true, {none, none, none});
    for (auto [w, h] : sizes) for (int held = 0; held < 2; ++held) {
        // A value the engine ignores there is in no picture, nor is a pot over it.
        for (auto [kind, param] : {std::pair<NoteFxKind, unsigned> {NoteFxKind::Echo, 3}, {NoteFxKind::Random, 2}, {NoteFxKind::Random, 3}}) {
            Drawn d(w, h);
            d.frame.shift = uint8_t(held);
            auto state = kit_of(kind);
            CHECK(d.draw(state));
            d.frame.redraw_all = 0;
            state.slot.params[param] = note_fx_info(kind).params[param].high;
            CHECK(!d.draw(state));
            state.kit = false;
            CHECK(d.draw(state)); // another track has it
            state.kit = true;
            CHECK(d.draw(state));
            if (held || kind == NoteFxKind::Random) { d.frame.pots[2] = 90; CHECK(!d.draw(state)); }
        }
        Drawn kit(w, h), other(w, h); // STRUM has nothing to leave out
        kit.frame.shift = other.frame.shift = uint8_t(held);
        kit.draw(kit_of(NoteFxKind::Strum)); other.draw(state_of(NoteFxKind::Strum));
        CHECK(kit.all == other.all);
    }
    for (uint32_t h : {144u, 218u}) { // RANDOM: K3 has no words; nothing over the line the dice are on
        Drawn kit(320, h), other(320, h);
        auto state = kit_of(NoteFxKind::Random);
        kit.draw(state);
        state.kit = false;
        other.draw(state);
        const uint32_t ground = kit.at(0, h - 1), line = h == 144 ? 8 : 30;
        bool words = false, lifted = false, dots = false;
        for (uint32_t y = h - 50; y < h; ++y) for (uint32_t x = 212; x < 320; ++x) { CHECK(kit.at(x, y) == ground); words = words || other.at(x, y) != ground; }
        for (uint32_t y = line; y < line + 20; ++y) { lifted = lifted || kit.count(ground, y, y + 1) != 320; dots = dots || other.count(ground, y, y + 1) != 320; }
        CHECK(words && dots && !lifted);
    }
}

void names() {
    auto flats = [](unsigned root, const char* name) {
        for (const auto& scale : scales()) if (std::string(scale.name) == name) return note_fx_screens::with_flats(root, scale.mask);
        CHECK(false);
        return false;
    };
    CHECK(flats(0, "Minor") && flats(0, "Minor pent") && flats(7, "Minor pent") && flats(9, "Blues") && flats(5, "Major"));
    CHECK(!flats(0, "Major") && !flats(7, "Major") && !flats(4, "Minor") && !flats(11, "Minor pent") && !flats(3, "Minor") && !flats(0, "Chromatic"));
}

// SHIFT's marks keep clear of the labels under them at a pixel a unit.
void marks_are_clear() {
    for (auto kind : {NoteFxKind::Echo, NoteFxKind::Scale, NoteFxKind::Random}) {
        Drawn d(320, 218);
        d.frame.shift = 1;
        for (auto& pot : d.frame.pots) pot = 64;
        auto state = state_of(kind);
        if (kind == NoteFxKind::Random) state.slot.params[3] = 2;
        d.draw(state);
        const uint32_t ground = d.at(0, 217), top = 218 - 48;
        for (uint32_t y = top; y < top + 2; ++y) CHECK(d.count(ground, y, y + 1) == 320);
        bool marked = false;
        for (uint32_t x = 50; x < 64; ++x) marked = marked || d.at(x, top - 1) != ground;
        CHECK(marked);
    }
}

// Bypassed: the ground, one dim ink and the pixels between them at edges.
void bypassed_is_dim() {
    for (auto kind : kinds) for (auto [w, h] : sizes) for (int mode = 0; mode < (kind == NoteFxKind::Scale ? 6 : 1); ++mode) {
        Drawn on(w, h), d(w, h);
        auto state = state_of(kind);
        if (kind == NoteFxKind::Scale) state.slot.params[0] = int16_t(mode);
        on.draw(state);
        state.slot.bypass = true;
        d.draw(state);
        const uint32_t ground = d.at(w - 1, h - 1);
        CHECK(ground == on.at(w - 1, h - 1));
        auto channel = [](uint32_t c, int n) { return int(c >> (8 * n) & 255); };
        uint32_t ink = ground;
        auto far = [&](uint32_t c) { int sum = 0; for (int n = 0; n < 3; ++n) sum += std::abs(channel(c, n) - channel(ground, n)); return sum; };
        for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) if (far(d.at(x, y)) > far(ink)) ink = d.at(x, y);
        CHECK(far(ink) > 90);
        for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
            const double part = double(far(d.at(x, y))) / far(ink);
            for (int n = 0; n < 3; ++n) CHECK(std::abs(channel(d.at(x, y), n) - (channel(ground, n) + part * (channel(ink, n) - channel(ground, n)))) < 4);
        }
    }
}

} // namespace

int main() {
    load_note_fx_font();
    sizes_and_guards();
    draws_only_changes();
    controls();
    pictures_follow();
    lines_to_bars();
    home_is_dim();
    scale_on_drums();
    kits();
    names();
    marks_are_clear();
    bypassed_is_dim();
    values_fit();
    std::puts("note fx screens ok");
    return 0;
}
