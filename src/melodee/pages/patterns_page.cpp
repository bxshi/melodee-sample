// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// CLIPS (the SEQ hub's B1; with Sequences on, B1 pressed again after Sequences): the selected track's sixteen patterns of the bank in view, drawn
// as the pads sit (pad 1 bottom left, 13 top left), so a cell is the pad that launches it. The pads launch them
// as Seq held does (shell/seq_layer.h): at the next bar (stopped, at once), hold one and tap another to copy,
// Erase + pad clears (asked first); they light as the cells. Pad Bank steps the bank (A-H), as Seq held + Pad Bank.
// In each cell: the number, ▶ playing, NEXT queued, a tinted cell for notes, an arrow for a follow action, and the
// sequences that keep the pattern (S1 S2; model/scene_links.h): an edit reaches each of them.
// Right: the eight tracks in view, each with the pattern it plays and how far along it is, OFF for a track off in
// its sequence; a track off what the sequence in hand keeps for it carries a not-equal mark (shell/sequences.h).
// The wheel selects the track (the list on the right follows it, eight at a time). The header shows the sequence in
// hand, and Push launches it again (every track back on what it keeps); Shift + wheel moves the playhead by Q (stopped: where Shift + Play carries on from). Minus / Plus move the track. K1-K3: the pattern's length, Q and swing (Shift: the length in
// sixteenths, time signature, the track's speed). B1-B3 CLIPS / ROLL / MOTION (B1 again: Sequences, with Sequences
// on); Shift + B1 SCENE, with Sequences on (K1 the sequence's tempo, K2 its colour, Push names it), Shift + B2
// FOLLOW (the pattern's follow action, Shift + K1 OR, Push puts it on its column), Shift + B3
// VARY (a variation of the pattern into the next empty one; the wheel picks, Push or B3 makes it).
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/model/generators.h"
#include "melodee/shell/empty_pad.h"
#include "melodee/shell/features.h"
#include "melodee/shell/sequences.h"
#include "melodee/shell/step_lane.h"
#include "melodee/model/step_order.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/ui/pad_grid.h"
#include <algorithm>
#include <iterator>

namespace melodee {
namespace {
using namespace ui;

constexpr float cell_w = 47, cell_h = 32.5f, cell_gap = 3, grid_x = zone::pad, grid_y = zone::picture_y + 3;
constexpr float list_x = 214, list_w = zone::width - zone::pad - list_x;

// A track's direction as its play mark: forward, backward (REV), shuffled (RND, Shift + Loop).
Icon direction_icon(const Track& track) {
    switch (direction_of(track.direction)) {
    case PlayDirection::Reverse: return Icon::PlayBack;
    case PlayDirection::Random: return Icon::Dice;
    default: return Icon::Play;
    }
}

// The sequence in view: the sequence in hand.
unsigned scene_of(const Project& project, const UiState& ui) { return sequence_in_view(project, ui); }

void draw_cell(Paint& p, const Snapshot& s, unsigned k) {
    unsigned t = s.ui.track % track_count, n = s.ui.pad_pattern(k);
    constexpr PadGrid grid {grid_x, grid_y, cell_w, cell_h, cell_gap, cell_gap};
    const PadCell at = grid.at(k);
    const float x = at.x, y = at.y;
    report_cell(k, x, y, cell_w, cell_h); // the console's cursor over the pads (melodee/console/)
    auto c = track_colour(t);
    const auto& track = s.project.tracks[t];
    const auto& sketch = s.sketches[t][n];
    bool notes = track.used() && sketch.notes;
    unsigned live = s.playing ? s.playing_patterns[t] : track.pattern;
    bool playing = notes && n == live && !track.off && (!s.playing || s.positions[t] >= 0);
    bool queued = track.used() && s.playing && n == track.pattern && n != live;
    juce::Colour ink = notes ? colour::text : colour::dim;
    if (playing) {
        p.fill(x, y, cell_w, cell_h, c, 4);
        ink = colour::bg;
    } else if (queued) {
        bool blink = (s.now / 150) % 2;
        p.fill(x, y, cell_w, cell_h, c.withAlpha(blink ? 0.35f : 0.15f), 4);
        p.ring(x + 0.75f, y + 0.75f, cell_w - 1.5f, cell_h - 1.5f, c, 4, 1.5f);
    } else if (notes) {
        p.fill(x, y, cell_w, cell_h, c.withAlpha(0.22f), 4);
    } else {
        p.fill(x, y, cell_w, cell_h, colour::quiet, 4);
    }
    auto number = juce::String(pattern_cell_name(n)); // A1-H16 (D4-A)
    auto style = plain(ink, type::small, Weight::Bold);
    p.text(number, x + 5, y + 3, 24, 13, style);
    if (playing) icon(p, direction_icon(track), x + cell_w - 12, y + 4, 8, colour::bg, 1.4f);
    else if (queued) icon(p, Icon::Clock, x + cell_w - 13, y + 3.5f, 9, c, 1.4f); // waits for its launch: no room for NEXT beside A12
    else if (notes && sketch.follows) icon(p, Icon::ArrowRight, x + cell_w - 12, y + 4, 8, colour::sec, 1.4f); // a follow action
    if (notes && sketch.follows && playing) icon(p, Icon::ArrowRight, x + cell_w - 22, y + 4, 8, colour::bg, 1.4f);
    // The sequences that keep this pattern: the first two, then how many more.
    unsigned keeping[2] {};
    unsigned count = track.used() && sequences_on(s.ui) ? scenes_keeping(track, n, keeping, 2) : 0; // Sequences Off: none shown
    if (count) {
        juce::String text = "S" + juce::String(keeping[0] + 1);
        if (count == 2) text += " S" + juce::String(keeping[1] + 1);
        else if (count > 2) text += " +" + juce::String(count - 1);
        auto foot = plain(playing ? colour::bg : colour::sec, type::small, Weight::SemiBold);
        p.text(text, x + 5, y + cell_h - 15, cell_w - 8, 13, p.fit(text, foot, cell_w - 8, type::floor));
    }
    if (s.ui.pattern_held == int(n)) p.ring(x - 1.5f, y - 1.5f, cell_w + 3, cell_h + 3, colour::text, 5, 2);
}

// The eight tracks in view: number, ▶ the pattern it plays (– none), how far along.
void draw_tracks(Paint& p, const Snapshot& s, unsigned first) {
    float rh = (zone::picture_h - 4) / 8.0f, y0 = grid_y - 1;
    for (unsigned r = 0; r < 8; ++r) {
        unsigned t = first + r;
        const auto& track = s.project.tracks[t];
        auto c = track_colour(t);
        float y = y0 + r * rh, cy = y + rh / 2;
        bool selected = t == s.ui.track;
        if (selected) { p.fill(list_x, y + 1, list_w, rh - 2, colour::surf, 3); p.fill(list_x + 2, y + 2.5f, 15, rh - 5, c, 3); }
        p.text(juce::String(t + 1), list_x + 2, y, 15, rh, plain(selected ? colour::bg : c, type::small, Weight::Bold), juce::Justification::centred);
        if (!track.used()) continue;
        unsigned live = s.playing ? s.playing_patterns[t] : track.pattern;
        if (track.off) { // off in its sequence (SEQ + STOP, or the sequence keeps it off)
            p.fill(list_x + 22, cy - 3, 6, 6, colour::sec, 1);
            p.text("OFF", list_x + 31, y, 30, rh, plain(colour::sec, type::small, Weight::SemiBold));
            if (own_pattern(s.project, s.ui, t)) icon(p, Icon::NotEqual, list_x + 56, cy - 4.5f, 9, colour::text, 1.3f);
            continue;
        }
        bool stopped = s.playing && s.positions[t] < 0;
        if (!s.sketches[t][live].notes || stopped) {
            p.text(juce::String::fromUTF8("\xe2\x80\x93"), list_x + 22, y, 20, rh, plain(colour::dim, type::small));
            continue;
        }
        icon(p, direction_icon(track), list_x + 21, cy - 3.5f, 7, c, 1.2f); // its direction: forward, REV, RND
        float nw = p.text(juce::String(pattern_name(live)), list_x + 31, y, 22, rh, plain(colour::text, type::small, Weight::SemiBold));
        float after = list_x + 33 + nw;
        if (track.speed != speed_normal) // its speed when not x1 (Shift + K3)
            after += 2 + p.text(juce::String::fromUTF8(speed_name(track.speed)), after, y, 40, rh, plain(colour::sec, type::small, Weight::SemiBold));
        bool own = own_pattern(s.project, s.ui, t); // off what the sequence in hand keeps for it
        if (own) { icon(p, Icon::NotEqual, after, cy - 4.5f, 9, colour::text, 1.3f); after += 11; }
        float bx = std::max(list_x + 54, after + 4), bw = list_x + list_w - 4 - bx;
        if (bw < 12) continue; // no room left for how far along
        p.fill(bx, cy - 1, bw, 2, colour::line, 1);
        uint32_t length = std::max<uint32_t>(s.sketches[t][live].length, 1);
        float done = s.playing && s.positions[t] >= 0 ? float(uint32_t(s.positions[t]) % length) / length : 0;
        if (direction_of(track.direction) == PlayDirection::Random) { // shuffled: where it plays, as a mark
            if (s.playing && s.positions[t] >= 0) p.fill(bx + (bw - 3) * done, cy - 2, 3, 4, c, 1);
        } else if (done > 0) p.fill(bx, cy - 1, bw * done, 2, c, 1);
    }
}

void draw(Paint& p, const Snapshot& s) {
    unsigned first = s.ui.track / 8 * 8, column = scene_of(s.project, s.ui);
    auto c = colour_of(s);
    Header h = header_of(s);
    // After the pads chip (CLIPS) the header has room for one more: the sequence in view (FOLLOW: the pattern in
    // hand). The bank follows and shows only where there is room; the cells' numbers say it too (1-16 is bank A).
    const auto& scene = s.project.scenes[column];
    if (s.ui.patterns_cards == 2) // FOLLOW: the pattern in hand's
        h.left.push_back(chip("T" + juce::String(s.ui.track + 1) + " " + juce::String(pattern_name(s.track().pattern)), c));
    else if (sequences_on(s.ui)) { // Sequences Off: no sequence in hand, none named
        juce::String id = "SCENE " + juce::String(column + 1), name(scene.name);
        h.left.push_back(chip(name.isEmpty() || name == id ? id : id + " " + name, colour::text)); // a name of its own beside its number
    }
    h.left.push_back(bank_pill(s));
    // Rec Quantize (Shift + Pad 10) on or off, after the scene: the header leaves it out when there is no room. Q is K2's card.
    h.left.push_back(pill(Icon::Magnet, s.ui.settings.rec_quantize ? "ON" : "OFF", s.ui.settings.rec_quantize ? colour::mid : colour::dim));
    const auto direction = direction_of(s.track().direction); // its speed (Shift + K3) and direction (Shift + Loop)
    if (s.track().speed != speed_normal || direction != PlayDirection::Forward) {
        juce::String speed = s.track().speed != speed_normal ? juce::String::fromUTF8(speed_name(s.track().speed)) : juce::String(direction_name(direction));
        h.right.push_back(direction == PlayDirection::Forward ? pill(speed, c) : pill(direction_icon(s.track()), speed, c));
    }
    h.right.push_back(tag_of(s, s.ui.track));
    SoftKeys keys = seq_keys(s);
    if (s.ui.sheet_open) {
        keys = SoftKeys {{"BACK", "", "DO IT"}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
        keys.bright = 4; // a Push does it too
    } else {
        SoftKeys shift {{sequences_on(s.ui) ? "SCENE" : "", follow_shown(s.ui) ? "FOLLOW" : "", vary_shown(s.ui) ? "VARY" : ""}, -1, c}; // FOLLOW and VARY are Full's
        if (s.ui.patterns_cards == 1 || s.ui.patterns_cards == 2) shift.active = int(s.ui.patterns_cards) - 1; // whose cards K1-K3 hold: its bar
        keys = key_rows(s, std::move(keys), std::move(shift));
    }
    frame(p, s, keys, h);

    for (unsigned k = 0; k < pattern_pads; ++k) draw_cell(p, s, k);
    draw_tracks(p, s, first);

    if (s.ui.sheet_open) { // Shift + B3: VARY, a variation of the pattern into the next empty one (roadmap P1)
        static const Icon icons[] {Icon::Minus, Icon::Plus, Icon::Dice, Icon::PlayBack, Icon::ArrowUp, Icon::ArrowDown};
        static_assert(std::size(icons) == unsigned(Variation::Count));
        CardSheet m;
        m.chip = "VARY"; m.chip_colour = c; m.accent = c;
        m.knobs = true; // K1 the amount stays in view, its one place
        const unsigned t = s.ui.track % track_count;
        const int into = next_empty_pattern(s.track().pattern, [&](unsigned n) { return !s.sketches[t][n].notes; });
        m.title = into >= 0 ? "Into " + juce::String(pattern_name(unsigned(into))) : juce::String("No empty clip");
        bool kit = s.track().engine == EngineKind::Sampler || drum_pads(s.track());
        for (unsigned v = 0; v < unsigned(Variation::Count); ++v) {
            bool here = variation_on_kit(Variation(v)) || !kit;
            m.items[v] = card_item(icons[v], variation_name(Variation(v)), {}, false, false, !here);
        }
        m.count = unsigned(Variation::Count); m.current = s.ui.sheet_row % m.count;
        card_sheet(p, m);
    }
}

void do_vary(Context& c) {
    c.ui.sheet_open = false;
    c.vary(Variation(c.ui.sheet_row % unsigned(Variation::Count)));
}

// Push: the sequence in hand again (every track back on what it keeps); on SCENE its name, on FOLLOW the follow
// action onto the patterns the other tracks are on; on VARY the variation.
void push(Context& c) {
    auto& ui = c.ui;
    if (ui.sheet_open) { do_vary(c); return; }
    const unsigned scene = scene_of(c.project, ui);
    if (ui.patterns_cards == 1) { c.name_scene(scene); return; }
    if (ui.patterns_cards == 2) { c.follow_to_column(); return; }
    if (sequences_on(ui)) c.launch_scene(scene); // Sequences Off: no sequence to go back to
}

// The wheel: the track (the VARY sheet: its rows; Shift: the playhead).
void wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (ui.sheet_open) { ui.sheet_row = uint8_t(std::clamp<int>(ui.sheet_row + delta, 0, int(Variation::Count) - 1)); return; }
    if (ui.shift) { ui.shift_used = true; c.locate(delta); return; } // Shift: the playhead by Q (stopped: where Shift + Play carries on)
    c.select_track(unsigned(std::clamp<int>(int(ui.track) + delta, 0, int(track_count) - 1)));
}

// The pads launch patterns before the page sees them (shell/pad_context.h SeqLayer); nothing is left for it.
void pad(Context&, unsigned, uint8_t, bool) {}

void nudge(Context& c, int way) { c.select_track(unsigned(std::clamp<int>(c.ui.track + way, 0, int(track_count) - 1))); }

void soft(Context& c, int key) {
    auto& ui = c.ui;
    if (ui.sheet_open) { // BACK, -, DO IT
        if (key == 0) ui.sheet_open = false;
        if (key == 2) do_vary(c);
        return;
    }
    if (ui.shift) { // SCENE, FOLLOW: their cards (again: the pattern's); VARY: its sheet
        ui.shift_used = true;
        if (key == 0 && sequences_on(ui)) ui.patterns_cards = ui.patterns_cards == 1 ? 0 : 1;
        if (key == 1 && follow_shown(ui)) ui.patterns_cards = ui.patterns_cards == 2 ? 0 : 2;
        if (key == 2 && vary_shown(ui)) { ui.patterns_cards = 0; ui.sheet_open = true; }
        return;
    }
    if (key == 0) { // B1 again: round to its first page, Sequences (Sequences Off: Patterns stays)
        ui.patterns_cards = 0;
        if (sequences_on(ui)) c.open(PageId::Scenes);
        return;
    }
    seq_hub_soft(c, key);
}
} // namespace

const PageSpec patterns_page {draw, pad, wheel, push, soft, nudge};

} // namespace melodee
