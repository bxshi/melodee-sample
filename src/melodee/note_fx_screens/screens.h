// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The four built-in MIDI FX draw their own screens, through the interface a plug-in has (sdk/sample-plugin-sdk,
// sample_screen.h): the strip under the slots (144 rows or fewer) and the full page. Each has its own colours and
// picture, set in National Park; none of Melodee's palette or cards. One thread at a time draws them, whichever it
// is: ui::Paint's caches are the screen thread's, so nothing of it is used here.
#pragma once
#include "melodee/model/note_fx.h"
#include <juce_graphics/juce_graphics.h>
#include <sample_screen.h>
#include <string>
#include <vector>

namespace melodee {

struct NoteFxScreenState {
    NoteFxSlot slot;
    uint8_t root = 0, scale = 0; // the project's, for SCALE
    bool drums = false;          // the track's pads are on the Drums layout: SCALE does nothing there
    bool kit = false;            // the track is a kit: fewer values (note_fx_has())
};
// Null for None and Plugin. `plugin` of its calls is a const NoteFxScreenState*; the controls are note_fx_info()'s
// parameters: 0-2, and 3-5 while the last frame drawn had SHIFT; none where a kit has no such value.
const sample_screen_t* note_fx_screen(NoteFxKind kind);
// Loads their typeface, else loaded at the first draw. Called before any thread starts: on Linux JUCE makes every
// typeface from one FreeType library, without a lock.
void load_note_fx_font();

namespace note_fx_screens {

struct Look { juce::Colour ground, ink, soft; }; // soft: lines behind, a scale's track

// One picture on its way, in the mocks' units: 320 across, whatever the area's width (x() scales), rows as they are.
class Sheet {
public:
    enum class At { Left, Centre, Right };
    struct Type { float size; bool bold; juce::Colour colour; At at = At::Centre; float tracking = 0, halo = 0; };

    Sheet(juce::Graphics& graphics, float width, float height, const NoteFxScreenState& state, const sample_screen_frame_t& frame, const Look& look);

    juce::Graphics& g;
    const float w, h;
    const bool page, bypass;
    const NoteFxScreenState& state;
    const Look look;  // bypassed: the ground and one dim ink
    const float k;    // width against the mocks'
    float x(float units) const { return units * k; }
    int value(unsigned param) const { return state.slot.params[param]; }
    // An effect's other colours, the dim ink when it is bypassed.
    juce::Colour own(uint32_t rgb) const { return bypass ? look.ink : juce::Colour(0xff000000u | rgb); }

    void line(float x0, float y0, float x1, float y1, juce::Colour c, float thick) const;
    void stroke(const juce::Path& path, juce::Colour c, float thick) const;
    // On the baseline `y`, shrunk to fit `most` (never under ui::type::floor); the width drawn.
    float text(const std::string& words, float x, float y, Type type, float most = 1000);
    float width_of(const std::string& words, const Type& type) const;
    // A note's letter with its sharp or flat drawn small and close to it, centred, at most `most` wide.
    void note(unsigned pitch_class, bool flats, float x, float y, float size, juce::Colour c, float most = 1000);
    void title(); // a page's: the effect's name
    // K1-K3's values over their pots, and SHIFT's: on a page in a row of their own, on a strip in their place while
    // SHIFT is held. `choices`: a bit for each parameter that is a pick from a list, drawn without a scale.
    void controls(unsigned choices);

private:
    bool has(unsigned param) const { return note_fx_has(state.slot.kind, param, state.kit); }
    struct Ink { juce::Rectangle<float> box; std::string words; };
    std::vector<Ink> inks; // the strings drawn, for the previews' text audit
    const sample_screen_frame_t& frame;
    float share(unsigned param) const; // 0..1 of its range
    void control(unsigned knob, unsigned param, bool choice, bool turns, juce::Colour ink);
    void scale(unsigned knob, unsigned param, float y, bool choice, bool turns, juce::Colour ink);
    void second(unsigned knob, unsigned param, bool choice);
    void seen(const std::string& words, float asked, float needed, float most, juce::Rectangle<float> box);
};

void draw_strum(Sheet& s);
void draw_echo(Sheet& s);
void draw_scale(Sheet& s);
void draw_random(Sheet& s);

// Whether a key and scale (Scale::mask) is spelled with flats.
bool with_flats(unsigned root, unsigned mask);

// Whether SHIFT changes what the knobs turn.
bool has_second(NoteFxKind kind, bool kit);

} // namespace note_fx_screens
} // namespace melodee
