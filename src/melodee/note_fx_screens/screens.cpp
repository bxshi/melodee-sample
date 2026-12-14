// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/note_fx_screens/screens.h"
#include "melodee/model/scales.h"
#include "melodee/ui/font_data.h"
#include "melodee/ui/paint.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace melodee {
namespace note_fx_screens {
namespace {

constexpr float pots_x[3] {56, 160, 264}; // over K1-K3
constexpr float scale_w = 80;             // a value's scale
constexpr uint32_t strip_rows = 144;      // as many or fewer: the strip's layout

// Two weights of the face, for the screens alone: one thread draws them. Never freed, as ui/paint.cpp's.
const juce::Typeface::Ptr& typeface(bool bold) {
    static const auto& faces = *new std::array<juce::Typeface::Ptr, 2>([] {
        auto base = juce::Typeface::createSystemTypefaceFor(melodee_nationalpark_start, size_t(melodee_nationalpark_end - melodee_nationalpark_start));
        if (!base) throw std::runtime_error("Cannot load the embedded font National Park");
        std::array<juce::Typeface::Ptr, 2> out;
        for (size_t n = 0; n < 2; ++n) {
            juce::FontVariableSetting setting {"wght", n ? 700.0f : 500.0f};
            auto face = base->cloneWithVariableSettings(juce::Span<const juce::FontVariableSetting>(&setting, 1));
            out[n] = face ? face : base;
        }
        return out;
    }());
    return faces[bold];
}

juce::Font font_of(const Sheet::Type& type) {
    auto options = juce::FontOptions(typeface(type.bold)).withPointHeight(std::max(type.size, ui::type::floor));
    if (type.tracking > 0) options = options.withKerningFactor(type.tracking / juce::Font(options).getHeight()); // a share of the font's height
    return juce::Font(options);
}

// "VELOCITY" as "Velocity".
std::string sentence(const char* capitals) {
    std::string out = capitals;
    for (size_t n = 1; n < out.size(); ++n) if (out[n] >= 'A' && out[n] <= 'Z') out[n] = char(out[n] - 'A' + 'a');
    return out;
}

// A value's text as its number and its unit, which is set smaller: "18 ms", "-40%".
struct Split { std::string number, unit; };
Split split(std::string text) {
    Split out;
    for (const char* unit : {" ms", "%"}) {
        const size_t size = std::strlen(unit);
        if (text.size() <= size || text.compare(text.size() - size, size, unit)) continue;
        out.unit = std::string(unit[0] == ' ' ? "" : " ") + unit;
        text.resize(text.size() - size);
        break;
    }
    if (text.size() > 1 && text[0] == '-') text.replace(0, 1, "\xe2\x88\x92"); // a minus, as wide as the plus
    out.number = std::move(text);
    return out;
}

const Look& look_of(NoteFxKind kind) {
    static const Look looks[] {
        {juce::Colour(0xffe3a52c), juce::Colour(0xff2b190c), juce::Colour(0xffb67c17)}, // STRUM
        {juce::Colour(0xff16455b), juce::Colour(0xfff4ead5), juce::Colour(0xff3f6c80)}, // ECHO
        {juce::Colour(0xfff2e9d7), juce::Colour(0xff2a2933), juce::Colour(0xffcfc3aa)}, // SCALE
        {juce::Colour(0xff6b2340), juce::Colour(0xfff7ebda), juce::Colour(0xff95506b)}, // RANDOM
    };
    return looks[unsigned(kind) - unsigned(NoteFxKind::Strum)];
}

Look shown(const Look& look, bool bypass) {
    if (!bypass) return look;
    const auto dim = look.ground.interpolatedWith(look.ink, 0.5f);
    return {look.ground, dim, dim};
}

} // namespace

bool has_second(NoteFxKind kind, bool kit) { return note_fx_has(kind, 3, kit) || note_fx_has(kind, 4, kit) || note_fx_has(kind, 5, kit); }

Sheet::Sheet(juce::Graphics& graphics, float width, float height, const NoteFxScreenState& shown_state, const sample_screen_frame_t& drawn_frame, const Look& asked)
    : g(graphics), w(width), h(height), page(height > float(strip_rows)), bypass(shown_state.slot.bypass), state(shown_state),
      look(shown(asked, shown_state.slot.bypass)), k(width / 320), frame(drawn_frame) {
    g.fillAll(look.ground);
}

void Sheet::line(float x0, float y0, float x1, float y1, juce::Colour c, float thick) const {
    g.setColour(c);
    g.drawLine(x0, y0, x1, y1, thick);
}

void Sheet::stroke(const juce::Path& path, juce::Colour c, float thick) const {
    g.setColour(c);
    g.strokePath(path, juce::PathStrokeType(thick));
}

float Sheet::width_of(const std::string& words, const Type& type) const {
    return juce::GlyphArrangement::getStringWidth(font_of(type), juce::String::fromUTF8(words.c_str()));
}

// The previews' audit: no string under the floor, wider than its room, over the edge or over another one.
void Sheet::seen(const std::string& words, float asked, float needed, float most, juce::Rectangle<float> box) {
    const auto name = juce::String::fromUTF8(words.c_str());
    if (asked < ui::type::floor || needed > most + 0.5f) ui::report_text_issue({name, asked, needed, most});
    if (!juce::Rectangle<float>(0, 0, w, h).expanded(0.5f).contains(box)) ui::report_text_issue({name, asked, needed, most, "off the screen"});
    for (const auto& other : inks) {
        const auto both = other.box.getIntersection(box);
        if (both.getWidth() > 1 && both.getHeight() > 1)
            ui::report_text_issue({name, asked, both.getWidth(), both.getHeight(), "overlaps", juce::String::fromUTF8(other.words.c_str())});
    }
    inks.push_back({box, words});
}

// As filled outlines: JUCE's glyph cache has no lock, and the screen thread may be using it.
float Sheet::text(const std::string& words, float left, float y, Type type, float most) {
    const float asked = type.size;
    float width = width_of(words, type);
    while (width > most && type.size > ui::type::floor) {
        type.size = std::max(ui::type::floor, std::min(type.size - 0.25f, type.size * most / width));
        width = width_of(words, type);
    }
    if (type.at != At::Left) left -= type.at == At::Centre ? width / 2 : width;
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(font_of(type), juce::String::fromUTF8(words.c_str()), left, y);
    juce::Path path;
    glyphs.createPath(path);
    if (type.halo > 0) {
        g.setColour(look.ground);
        g.strokePath(path, juce::PathStrokeType(type.halo, juce::PathStrokeType::curved));
    }
    g.setColour(type.colour);
    g.fillPath(path);
    seen(words, asked, width, most, path.getBounds());
    return width;
}

void Sheet::note(unsigned pitch_class, bool flats, float at, float y, float size, juce::Colour c, float most) {
    const bool natural = !std::strchr(note_letter(pitch_class), '#');
    const std::string letter(1, note_letter(flats && !natural ? pitch_class + 1 : pitch_class)[0]); // a flat is the next note's
    Type type {size, true, c};
    if (natural) { text(letter, at, y, type, most); return; }
    const float wide = 15 * size / 13.5f; // the letter, and its sign 3 to the right of the middle
    if (wide > most) type.size = std::max(ui::type::floor, size * most / wide);
    const float s = type.size / 13.5f;
    text(letter, at - 3 * s, y, type);
    juce::Path sign;
    if (flats) {
        sign.startNewSubPath(0, 0);
        sign.lineTo(0, 12);
        sign.cubicTo(5, 9, 5.5f, 5, 3, 5);
        sign.cubicTo(1.5f, 5, 0.6f, 5.8f, 0, 6.6f);
    } else {
        for (float bar : {1.4f, 4.2f}) { sign.startNewSubPath(bar, 2); sign.lineTo(bar, 11); }
        for (float bar : {5.2f, 8.4f}) { sign.startNewSubPath(0, bar); sign.lineTo(5.6f, bar - 0.8f); }
    }
    sign.applyTransform(juce::AffineTransform::scale(s).translated(at + 3 * s, y - 12 * s));
    stroke(sign, c, (flats ? 1.5f : 1.1f) * s);
}

void Sheet::title() { text(sentence(note_fx_info(state.slot.kind).name), x(12), 23, {21, true, look.ink, At::Left}); }

float Sheet::share(unsigned param) const {
    const auto& p = note_fx_info(state.slot.kind).params[param];
    return p.high > p.low ? juce::jlimit(0.0f, 1.0f, float(value(param) - p.low) / float(p.high - p.low)) : 0;
}

// A value's scale, and under it where the pot waits while it has not met the value. A pick from a list gets its scale
// only then.
void Sheet::scale(unsigned knob, unsigned param, float y, bool choice, bool turns, juce::Colour ink) {
    const bool waits = turns && !frame.pots_live[knob] && frame.pots[knob] >= 0;
    if (choice && !waits) return;
    const auto& p = note_fx_info(state.slot.kind).params[param];
    const float wide = x(scale_w), left = x(pots_x[knob]) - wide / 2, at = share(param);
    const float from = choice ? at : p.low < 0 && p.low == -p.high ? 0.5f : 0.0f;
    const float a = std::min(from, at) * wide, length = std::max(3.0f, std::abs(at - from) * wide);
    g.setColour(look.soft);
    g.fillRect(left, y, wide, 2.0f);
    g.setColour(ink);
    g.fillRect(left + std::min(a, wide - length), y - 1, length, 4.0f);
    if (!waits) return;
    const float pot = left + wide * float(std::min<int>(frame.pots[knob], 127)) / 127;
    juce::Path mark;
    mark.addTriangle(pot, y + 3, pot - 4, y + 7, pot + 4, y + 7);
    g.fillPath(mark);
}

void Sheet::control(unsigned knob, unsigned param, bool choice, bool turns, juce::Colour ink) {
    const float at = x(pots_x[knob]), most = x(100);
    text(note_fx_info(state.slot.kind).params[param].label, at, h - 37, {11.5f, true, ink, At::Centre, 0.5f}, most);
    const auto parts = split(note_fx_value(state.slot.kind, param, value(param), state.root));
    const Type big {23, true, ink, At::Left}, small {13, false, ink, At::Left};
    if (parts.unit.empty()) {
        text(parts.number, at, h - 14, {23, true, ink}, most);
    } else {
        const float number = width_of(parts.number, big), unit = width_of(parts.unit, small);
        text(parts.number, at - (number + unit) / 2, h - 14, big);
        text(parts.unit, at - (number + unit) / 2 + number, h - 14, small);
    }
    scale(knob, param, h - 8, choice, turns, ink);
}

// One of SHIFT's values in a page's row: the key's arrow, the name and the value.
void Sheet::second(unsigned knob, unsigned param, bool choice) {
    const float at = x(pots_x[knob]), y = h - 65, left = at - 41;
    juce::Path arrow;
    arrow.startNewSubPath(left, y + 1);
    constexpr float corners[][2] {{4.5f, -4}, {9, 1}, {6.6f, 1}, {6.6f, 5}, {2.4f, 5}, {2.4f, 1}};
    for (const auto& corner : corners) arrow.lineTo(left + corner[0], y + corner[1]);
    arrow.closeSubPath();
    const bool idle = state.slot.kind == NoteFxKind::Scale && param == 4 && ScaleMode(value(0)) != ScaleMode::Steps; // HOME is for Steps
    const auto ink = idle ? look.ground.interpolatedWith(look.ink, 0.5f) : look.ink;
    g.setColour(ink);
    g.strokePath(arrow, juce::PathStrokeType(1.1f, juce::PathStrokeType::curved));
    const auto parts = split(note_fx_value(state.slot.kind, param, value(param), state.root));
    const std::string name = sentence(note_fx_info(state.slot.kind).params[param].label) + " ";
    std::string words = parts.number + parts.unit;
    if (state.slot.kind == NoteFxKind::Random) words += value(param) == 1 ? " octave" : " octaves"; // RANGE
    Type plain {12.5f, false, ink, At::Left}, strong {12.5f, true, ink, At::Left};
    const bool next = knob < 2 && has(param + 1);
    const float room = (next ? x(pots_x[knob + 1]) - 45 : w - 4) - (at - 27); // to the next one's arrow
    while (plain.size > ui::type::floor && width_of(name, plain) + width_of(words, strong) > room) plain.size = strong.size = plain.size - 0.5f;
    const float name_width = width_of(name, plain);
    text(name, at - 27, y + 5, plain);
    text(words, at - 27 + name_width, y + 5, strong, room - name_width);
    if (frame.shift) scale(knob, param, y + 10, choice, true, ink);
}

void Sheet::controls(unsigned choices) {
    const bool held = frame.shift && has_second(state.slot.kind, state.kit);
    const auto rest = look.ground.interpolatedWith(look.ink, 0.5f); // while the knobs turn SHIFT's values
    for (unsigned n = 0; n < 3; ++n) {
        const bool own = held && has(n + 3);
        if (page && has(n + 3)) second(n, n + 3, choices >> (n + 3) & 1);
        if (own && !page) control(n, n + 3, choices >> (n + 3) & 1, true, look.ink);
        else if (has(n)) control(n, n, choices >> n & 1, !frame.shift, held ? rest : look.ink);
    }
}

namespace {

// What a picture was drawn from: the same again, and there is nothing to draw. The colour, the clock and a pot that
// drives its value are in no picture.
using Drawn = std::array<int32_t, 17>;
Drawn drawn_of(const NoteFxScreenState& state, const sample_screen_frame_t& frame) {
    Drawn out {};
    size_t n = 0;
    out[n++] = int32_t(frame.width);
    out[n++] = int32_t(frame.height);
    out[n++] = state.slot.bypass;
    for (auto value : state.slot.params) out[n++] = value;
    const bool scale = state.slot.kind == NoteFxKind::Scale;
    out[n++] = scale ? state.root : 0; // HOME's name has it in every mode
    out[n++] = scale_follows(state.slot, false) ? state.scale : 0;
    out[n++] = scale && state.drums;
    out[n++] = state.kit;
    for (unsigned k = 0; k < 3; ++k) out[n++] = note_fx_has(state.slot.kind, k + (frame.shift ? 3 : 0), state.kit) && !frame.pots_live[k] && frame.pots[k] >= 0 ? frame.pots[k] + 1 : 0;
    out[n++] = frame.shift && has_second(state.slot.kind, state.kit);
    return out;
}

void draw_whole(const NoteFxScreenState& state, const sample_screen_frame_t& frame) {
    // A host gives a pixel a unit, 320 across at most (SAMPLE_SCREEN_MAX_WIDTH). More than that (a preview at twice the
    // panel's size) is the same picture with more pixels to the unit.
    const int width = int(frame.width), height = int(frame.height), dense = (width - 1) / SAMPLE_SCREEN_MAX_WIDTH + 1;
    static juce::Image image; // the four's: one is drawn at a time
    if (image.getWidth() != width || image.getHeight() != height)
        image = juce::Image(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
    {
        juce::Graphics g(image);
        g.addTransform(juce::AffineTransform::scale(float(dense)));
        Sheet sheet(g, float(width) / float(dense), float(height) / float(dense), state, frame, look_of(state.slot.kind));
        if (state.slot.kind == NoteFxKind::Strum) draw_strum(sheet);
        if (state.slot.kind == NoteFxKind::Echo) draw_echo(sheet);
        if (state.slot.kind == NoteFxKind::Scale) draw_scale(sheet);
        if (state.slot.kind == NoteFxKind::Random) draw_random(sheet);
    }
    const juce::Image::BitmapData bits(image, juce::Image::BitmapData::readOnly);
    for (int row = 0; row < height; ++row) {
        const auto* from = reinterpret_cast<const juce::PixelARGB*>(bits.getLinePointer(row));
        uint32_t* to = frame.pixels + size_t(row) * frame.stride;
        for (int col = 0; col < width; ++col) to[col] = uint32_t(from[col].getRed()) << 16 | uint32_t(from[col].getGreen()) << 8 | from[col].getBlue();
    }
}

template <NoteFxKind kind> struct Screen {
    static inline Drawn last {};
    static inline bool shift = false; // in the last frame: controls() is told nothing

    static bool draw(const void* plugin, const sample_screen_frame_t* frame) {
        NoteFxScreenState state = *static_cast<const NoteFxScreenState*>(plugin);
        state.slot.kind = kind;
        clamp_note_fx(state.slot);
        for (unsigned n = 0; state.kit && n < state.slot.params.size(); ++n) // drawn as it plays: without what a kit does not have
            if (!note_fx_has(kind, n, true)) state.slot.params[n] = note_fx_info(kind).params[n].initial;
        shift = frame->shift != 0;
        const Drawn now = drawn_of(state, *frame);
        if ((!frame->redraw_all && now == last) || !frame->pixels || !frame->width || !frame->height) return false;
        last = now;
        draw_whole(state, *frame);
        return true;
    }
    // The wheel, Push, Minus and Plus are left to the page.
    static bool input(const void*, const sample_screen_input_t*) { return false; }
    static void controls(const void* plugin, uint32_t ids[3]) {
        const bool kit = static_cast<const NoteFxScreenState*>(plugin)->kit;
        for (unsigned n = 0; n < 3; ++n) {
            const unsigned param = n + (shift ? 3 : 0);
            ids[n] = note_fx_has(kind, param, kit) ? param : SAMPLE_SCREEN_NO_CONTROL;
        }
    }
    static constexpr sample_screen_t table {draw, input, controls};
};

} // namespace
} // namespace note_fx_screens

void load_note_fx_font() { note_fx_screens::typeface(false); }

const sample_screen_t* note_fx_screen(NoteFxKind kind) {
    using namespace note_fx_screens;
    switch (kind) {
    case NoteFxKind::Strum: return &Screen<NoteFxKind::Strum>::table;
    case NoteFxKind::Echo: return &Screen<NoteFxKind::Echo>::table;
    case NoteFxKind::Scale: return &Screen<NoteFxKind::Scale>::table;
    case NoteFxKind::Random: return &Screen<NoteFxKind::Random>::table;
    default: return nullptr;
    }
}

} // namespace melodee
