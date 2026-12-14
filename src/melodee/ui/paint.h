// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/ui/tokens.h"
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

// The drawing primitives every component uses: Rubik text at a weight, with
// the capitals' letter spacing, and filled rounded shapes. Screen thread (and
// the host preview tool) only.
namespace melodee::ui {

enum class Weight { Regular, Medium, SemiBold, Bold };

// The face in use (Rubik unless Settings > SCREEN > Font picks another), embedded
// in the binary, at its four weights (one variable font). Loaded on first use;
// throws when the embedded data cannot be read.
juce::Font font(float size, Weight weight = Weight::Regular, bool caps = false);
// The face every later string is set in (ui/font_data.h's order; the screen
// thread sets it before each frame from Settings).
void use_face(unsigned face);
unsigned face_count();
const char* face_name(unsigned face);
// An app built from Melodee's code with a typeface of its own (sample-purist's Purist), drawn in place of Settings'
// Font from then on: one variable font, whose wght axis gives the four weights, or four files, Regular, Medium,
// SemiBold and Bold. `scale`: its size against the size asked for; `tracking`: letter spacing added to every string,
// in em; `ligatures` false: the face's standard ligatures ("liga": "ff", "fi") off, each letter drawn on its own. Set
// once, before anything is drawn; Melodee sets none.
struct FaceFile { const unsigned char* data; size_t size; };
void use_app_face(std::vector<FaceFile> files, float scale = 1, float tracking = 0, bool ligatures = true);

class Paint {
public:
    explicit Paint(juce::Graphics& graphics) : g(graphics) {}
    juce::Graphics& g;

    struct Text {
        float size = type::body;
        Weight weight = Weight::Regular;
        juce::Colour colour = colour::text;
        bool caps = false; // capitals: semibold weight is the caller's, tracking is added here
    };
    // Draws `value` in the box; returns the drawn width.
    float text(const juce::String& value, float x, float y, float w, float h, const Text& style,
               juce::Justification justify = juce::Justification::centredLeft);
    float width(const juce::String& value, const Text& style) const;
    unsigned narrow_for(const juce::String& value, const Text& style, float w) const;
    // The style shrunk until `value` fits `w`, down to `smallest` (never
    // under type::floor): text is never cut or ellipsised (the boards' rule).
    Text fit(const juce::String& value, Text style, float w, float smallest) const;
    // `value` broken at spaces into at most `most` lines that each fit `w`,
    // `style` shrunk (never under type::floor) until they do. A line that
    // still does not fit is left for the audit to report when drawn.
    juce::StringArray wrap(const juce::String& value, Text& style, float w, int most) const;

    void fill(float x, float y, float w, float h, juce::Colour c, float radius = 0);
    void ring(float x, float y, float w, float h, juce::Colour c, float radius, float thickness = 1);
    void circle(float cx, float cy, float r, juce::Colour c);
    // Lays BG over a zone, as if what is there had CSS opacity 1 - amount.
    void dim_zone(int y, int h, float amount = behind_overlay);
};

// Host checks (the preview tool): while a sink is set, Paint::text reports
// each string asked for under type::floor (it is drawn at the floor), each
// one wider than its box, which would be cut, and an ellipsis. With `why`
// set, the other checks, on the ink of each string as drawn (the FM-1 render
// lint's): "overlaps" another string drawn before it that no opaque fill has
// covered since (`with`), "partly covered" by a later opaque fill, "cut by the
// clip", "off the screen", "shortened" (a word cut to fit: a longer string
// that starts with it, `with`, was measured in the same style and did not fit
// the box), "box shorter" than its size (`box` the box's height). A frame
// starts when the sink is set; nullptr stops reporting. The ink checks are
// reported as the frame ends (the next audit_text call), for the strings no
// later fill covered whole (a page's text under a sheet is not its fault).
struct TextIssue {
    juce::String text;
    float size = 0, needed = 0, box = 0; // asked size; drawn width against the box's
    juce::String why, with;
    TextIssue(juce::String t, float s, float n, float b, juce::String w = {}, juce::String o = {})
        : text(std::move(t)), size(s), needed(n), box(b), why(std::move(w)), with(std::move(o)) {}
};
void audit_text(std::vector<TextIssue>* sink);
// For layouts that find their own text does not fit (pieces that overlap).
void report_text_issue(const TextIssue& issue);
// The preview tool's controls audit (shell/controls_rules.h): while a sink is set, the soft-key row and the knob
// strip say what they drew, the last of each in the frame (a sheet's row over the page's). nullptr stops it.
struct ControlsSeen {
    bool keys_drawn = false, knobs_drawn = false;
    std::array<juce::String, 3> keys, knobs;
    std::array<bool, 3> back {}; // a key drawn with the Back icon
    // The soft row's tabs as drawn (ui::SoftKeys), for the console's L1 / R1 (melodee/console/): the page's own key,
    // each key's cycle of pages and the one in view, the toggles.
    int active = -1;
    std::array<uint8_t, 3> dots {}, dot_at {};
    uint8_t toggles = 0, lit = 0;   // and the LEDs that are on
    uint8_t shift = 0;              // keys with the Shift arrow, a bit each
    std::array<float, 3> group {};  // each key's drawn width: glyphs, label, LED and arrow
    // A grid of cells laid out as the pads (Patterns, Sequences, the tracks), each pad's (0-15) at 320 x 240, for
    // the console's cursor over them; a bit each drawn.
    std::array<juce::Rectangle<float>, 16> cells {};
    uint16_t cells_drawn = 0;
};
void audit_controls(ControlsSeen* sink);
ControlsSeen* controls_sink();
// A page's grid: pad `pad`'s cell where it is drawn (nothing unless a sink is set).
inline void report_cell(unsigned pad, float x, float y, float w, float h) {
    if (auto* seen = controls_sink()) { seen->cells[pad % 16] = {x, y, w, h}; seen->cells_drawn = uint16_t(seen->cells_drawn | 1u << (pad % 16)); }
}

// Style shorthands that match the boards.
inline Paint::Text caps_text(juce::Colour c, float size = type::caps) { return {size, Weight::SemiBold, c, true}; }
inline Paint::Text plain(juce::Colour c, float size = type::body, Weight weight = Weight::Regular) { return {size, weight, c, false}; }

} // namespace melodee::ui
