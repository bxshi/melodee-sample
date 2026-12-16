// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// SCENES (roadmap P5's scenes; Seq's home, B1's first page, B1 again: Patterns): the bank's sixteen sequences laid out
// as the pads sit (pad 1 bottom left; Pad Bank another bank of
// them), each keeping a pattern or off for each track (model/scene_links.h). A pad launches its sequence at the next
// bar: each track on its kept pattern, a track kept off stops, a track it keeps nothing for plays on
// (shell/sequences.h), the scene's tempo with it. A cell is tinted when the sequence keeps patterns, plain when it
// keeps nothing, and marked – when it keeps only silence. Erase + pad clears it (one undo). Shift + Erase, then two pads,
// copies one onto another with copies of its patterns (shell/erase_copy.h). Push names the scene in hand,
// the wheel sets its tempo (below 30 BPM: none of its own), Shift + wheel its
// colour (issue 19: its cell and pad in it; Shift held shows it). The cards are the
// selected track's pattern's follow action (model/follow.h): K1 FOLLOW, K2
// AFTER (bars or plays), K3 CHANCE, Shift + K1 OR (the second action, on the
// odds the first leaves); Shift + B3 ALL puts it on every track's pattern in its
// column. Minus / Plus move the track. Beside the grid: the scene in hand's
// name and tempo, the follow action in glyphs, and a mark a track (a dot on
// what the sequence keeps, dim off it, red when muted, a square kept off, a
// red ring stopped by a follow action).
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/short_name.h"
#include "melodee/shell/erase_copy.h"
#include "melodee/shell/features.h"
#include "melodee/shell/sequences.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/ui/pad_grid.h"
#include <algorithm>

namespace melodee {
namespace {
using namespace ui;

juce::String tempo_text(unsigned tenths) {
    return juce::String(tenths / 10) + (tenths % 10 ? "." + juce::String(tenths % 10) : juce::String());
}

// Whose follow action the cards set (K1 FOLLOW, K2 AFTER, K3 CHANCE): the track and its pattern, and the second
// action on the odds the first leaves, which only Shift + K1's card shows.
void draw_follow(Paint& p, const Snapshot& s, float x, float y, float w) {
    const auto& f = s.pattern.follow;
    p.text("T" + juce::String(s.ui.track % track_count + 1) + " " + juce::String(pattern_name(s.track().pattern)), x, y, w, 12,
           caps_text(colour::mid));
    if (f.on() && f.other && f.chance < 100 && !s.ui.shift)
        p.text(juce::String(follow_name(f.other)) + " " + juce::String(100 - f.chance) + "%", x, y + 14, w, 14, plain(colour::sec, type::small, Weight::Medium));
}

void draw(Paint& p, const Snapshot& s) {
    auto c = colour_of(s);
    unsigned hand = s.project.scene % pattern_count;
    const auto& scene = s.project.scenes[hand];
    Header h = header_of(s);
    // the pads chip names the page: SCENES (shell/pad_job.h)
    h.left.push_back(bank_pill(s));
    h.right.push_back(tag_of(s, s.ui.track));
    // B1's first page, Seq's home: B1 again is Clips. Shift + B2: what plays into a scene; Shift + B3: the follow onto
    // every track's clip.
    SoftKeys keys = key_rows(s, seq_keys(s), SoftKeys {{"", "CAPTURE", follow_shown(s.ui) ? "ALL" : ""}, -1, c});
    if (s.ui.scene_capture) keys = SoftKeys {{"CANCEL", "CAPTURE", ""}, 1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}; // a pad picks the scene
    frame(p, s, keys, h);

    // The scenes as the pads sit: pads 13-16 along the top, 1-4 along the bottom.
    constexpr float cw = 41, ch = 32, gap = 3, grid_w = 4 * cw + 3 * gap, grid_h = 4 * ch + 3 * gap;
    float gx = zone::pad, gy = zone::picture_y + (zone::picture_h - grid_h) / 2;
    bool blink = (s.now / 150) % 2;
    const PadGrid grid {gx, gy, cw, ch, gap, gap};
    for (unsigned k = 0; k < pattern_pads; ++k) {
        unsigned n = s.ui.pad_pattern(k), with = 0, waiting = 0;
        bool kept = false;
        for (unsigned t = 0; t < track_count; ++t) {
            const auto& tr = s.project.tracks[t];
            const int target = tr.used() ? scene_target(tr, n) : scene_plays_on;
            kept |= target != scene_plays_on;
            if (target < 0) continue;
            with += s.sketches[t][unsigned(target)].notes;
            // in hand: a launch of it still waiting for its bar
            waiting += n == hand && s.playing && !tr.off && tr.pattern == unsigned(target) &&
                       (s.playing_patterns[t] != unsigned(target) || (s.launches_waiting >> t & 1));
        }
        const PadCell at = grid.at(k);
        const float x = at.x, y = at.y;
        report_cell(k, x, y, cw, ch); // the console's cursor over the pads (melodee/console/)
        const auto& sc = s.project.scenes[n];
        const juce::Colour ink = sc.colour ? slot_colour(sc.colour - 1u) : colour::text; // its colour (issue 19), else white
        bool playing = kept && n == hand && !waiting; // only the sequence in hand lights
        bool silence = kept && !with;                 // it keeps only empty patterns or off
        juce::Colour text = kept ? colour::sec : colour::dim;
        if (playing) { p.fill(x, y, cw, ch, ink, 5); text = colour::bg; }
        else if (waiting) { p.fill(x, y, cw, ch, ink.withAlpha(blink ? 0.4f : 0.12f), 5); p.ring(x, y, cw, ch, ink, 5, 1.5f); text = colour::text; }
        else if (kept) p.fill(x, y, cw, ch, ink.withAlpha((sc.colour ? 0.18f : 0.10f) + 0.02f * float(std::min(with, 8u))), 5);
        else p.fill(x, y, cw, ch, sc.colour ? ink.withAlpha(0.14f) : colour::quiet, 5); // a coloured new sequence says so too
        if (n == hand) p.ring(x - 1, y - 1, cw + 2, ch + 2, c, 6, 1.5f);
        p.text(juce::String(n + 1), x + 4, y + 2, cw - 8, 13, plain(text, type::small, Weight::Bold));
        if (silence) p.fill(x + cw - 17, y + 8, 7, 1.5f, playing ? colour::bg : colour::sec); // – : silence
        if (sc.tempo) p.fill(x + cw - 7, y + 6, 3, 3, playing ? colour::bg : colour::text, 1.5f); // a tempo of its own (amber is for waiting)
        if (sc.name[0]) { // its name, shortened where the cell is too narrow (shell/short_name.h); the one in hand's is beside the grid in full
            auto style = plain(text, type::small, Weight::Medium);
            constexpr float room = cw - 3; // a name of five capitals fits ("ARR-B", issue 165)
            const auto name = juce::String::fromUTF8(short_name(sc.name, [&](const std::string& t) { return p.width(juce::String::fromUTF8(t.c_str()), style) <= room; }).c_str());
            p.text(name, x + (cw - room) / 2, y + ch - 15, room, 13, style);
        }
    }

    // Beside it: the scene in hand, its tempo, the follow action of the track's pattern, the tracks.
    float x = gx + grid_w + 10, w = zone::width - zone::pad - x, y = gy;
    juce::String title = "SCENE " + juce::String(hand + 1) + (scene.name[0] ? " " + juce::String(scene.name) : juce::String());
    p.text(title, x, y, w, 18, p.fit(title, plain(colour::text, type::list, Weight::SemiBold), w, type::floor));
    if (s.ui.shift) { // Shift + wheel: its colour, in place of its tempo
        if (scene.colour) p.fill(x, y + 22, 12, 12, slot_colour(scene.colour - 1u), 3);
        else p.ring(x, y + 22, 12, 12, colour::dim, 3, 1.2f);
        p.text(scene.colour ? juce::String(ui::track_colour_names[size_t(scene.colour - 1) % 16]) : juce::String("No colour"), x + 17, y + 19, w - 17, 16,
               plain(scene.colour ? colour::text : colour::dim, type::body, Weight::Medium));
    } else {
        icon(p, Icon::Metro, x, y + 21, 13, scene.tempo ? colour::text : colour::dim, 1.3f);
        p.text(scene.tempo ? tempo_text(scene.tempo) + " BPM" : juce::String::fromUTF8("\xe2\x80\x94"), x + 17, y + 19, w - 17, 16,
               plain(scene.tempo ? colour::text : colour::dim, type::body, Weight::Medium));
    }
    if (follow_shown(s.ui)) { // the follow action: Full's (shell/features.h)
        p.fill(x, y + 40, w, 1, colour::line);
        draw_follow(p, s, x, y + 46, w);
    }
    // A mark a track: on what the sequence in hand keeps for it (its colour), off it (dim), off in it (a square), stopped
    // by a follow action (a ring).
    float dy = gy + grid_h - 9, dot = 6, step = w / 8;
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& tr = s.project.tracks[t];
        float tx = x + (t % 8) * step, ty = dy - (t < 8 ? 10 : 0);
        if (!tr.used()) { p.fill(tx + 1, ty + 2, dot - 2, 1.5f, colour::line); continue; }
        bool stopped = s.playing && !s.song_playing && s.positions[t] < 0 && !tr.off;
        const juce::Colour ink = tr.mix.mute ? colour::rec : track_colour(t); // muted (kept in the sequence): red
        if (tr.off) p.ring(tx, ty, dot, dot, ink, 1, 1.2f);
        else if (stopped) p.ring(tx, ty, dot, dot, colour::rec, 3, 1.2f);
        else p.fill(tx, ty, dot, dot, own_pattern(s.project, s.ui, t) ? ink.withAlpha(0.3f) : ink, 3);
    }
}

void pad(Context& c, unsigned pad, uint8_t, bool down) {
    if (!down) return;
    if (c.ui.scene_capture) { c.capture_scene(c.ui.pad_pattern(pad)); return; } // CAPTURE: this sequence keeps what plays
    if (c.ui.copying == UiState::Copying::Scenes) { scene_copy_pad(c, pad); return; } // Shift + Erase: the one to copy, then where
    if (c.ui.erase) { c.clear_scene(c.ui.pad_pattern(pad)); return; } // Erase + pad: it keeps nothing, no name, tempo or colour
    c.launch_scene(c.ui.pad_pattern(pad));
}

// The wheel: the scene in hand's tempo by a BPM, from the tempo now when it has none; under 30, none of its own.
// None is the end of the range: a turn back from it stays there (issue 153), a turn on starts at the tempo now.
// Shift + wheel: its colour, none then the sixteen track colours.
void wheel(Context& c, int delta) {
    unsigned hand = c.project.scene % pattern_count;
    if (c.ui.shift) {
        c.ui.shift_used = true;
        c.set_scene_colour(hand, std::clamp(int(c.project.scenes[hand].colour) + delta, 0, 16));
        return;
    }
    if (!c.project.scenes[hand].tempo && delta < 0) return;
    int now = c.project.scenes[hand].tempo ? int(c.project.scenes[hand].tempo) : int(c.tempo_now()) / 10 * 10 - delta * 10;
    c.set_scene_tempo(hand, now + delta * 10);
}

void push(Context& c) { c.name_scene(c.project.scene); }

void soft(Context& c, int key) {
    if (c.ui.shift) { // CAPTURE, ALL
        if (key == 1) { c.ui.shift_used = true; c.ui.scene_capture = true; }
        if (key == 2 && follow_shown(c.ui)) { c.ui.shift_used = true; c.follow_to_column(); }
        return;
    }
    if (c.ui.scene_capture) { if (key == 0) c.ui.scene_capture = false; return; } // CANCEL
    if (key == 0) { c.open(PageId::Patterns); return; } // B1 again: its second page, Patterns
    seq_hub_soft(c, key);                                  // ROLL, MOTION
}

void nudge(Context& c, int way) { c.select_track(unsigned(std::clamp<int>(c.ui.track + way, 0, int(track_count) - 1))); }
} // namespace

const PageSpec scenes_page {draw, pad, wheel, push, soft, nudge};

} // namespace melodee
