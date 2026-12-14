// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Sequence sheet (Seq held a moment, shell/seq_layer.h): over any page,
// the selected track's patterns of the bank in view (with Shift held: the sequences, shell/sequences.h), Pad Bank
// steps the bank, the
// header names it, laid out as the pads are (pad 1 bottom left), the one playing filled, the one waiting for the bar
// blinking, those with notes tinted; beside them NOW and NEXT, then a track on a pattern of its own (OWN) or the chain (round 2,
// seq-sheet2 B): what plays now, over what comes next, over what follows
// (a chain of more than three shows its first three and a count; each
// chained pad carries its place), and the tempo the wheel turns under them.
// B1-B3 name the editors they open, the knob strip the pattern's length, Q
// and swing.
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/sequences.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/ui/pad_grid.h"
#include <cmath>

namespace melodee {
using namespace ui;

void draw_seq_sheet(Paint& p, const Snapshot& s) {
    auto c = colour_of(s);
    unsigned t = s.ui.track % track_count;
    const auto& track = s.project.tracks[t];
    unsigned live = s.playing ? s.playing_patterns[t] % pattern_count : track.pattern % pattern_count;
    int queued = s.playing && track.pattern % pattern_count != live ? int(track.pattern % pattern_count) : -1;
    bool blink = (s.now / 150) % 2;

    p.fill(0, zone::soft_y, zone::width, zone::soft_h + zone::header_h + zone::picture_h, colour::bg);
    soft_keys(p, seq_keys(s, true));
    const bool every = sequences_lit(s.ui); // the pads are sequences: every track
    Header h = header_of(s);
    // the pads chip names it: CLIPS, the selected track's (shell/pad_job.h)
    const bool printing = s.ui.seq_print; // freeze plan F2c: Seq held + Sample Record, the pads freeze or thaw
    const auto& frozen = s.freeze[t];
    h.left.push_back(printing ? chip(Icon::Snow, "PRINT", colour::ice) : bank_pill(s));
    h.right.push_back(tag_of(s, t));
    header(p, h);

    // The patterns as the pads sit: pads 13-16 along the top, 1-4 along the bottom.
    constexpr float cell = 31, gap = 3, grid = 4 * cell + 3 * gap;
    float gx = zone::pad, gy = zone::picture_y + (zone::picture_h - grid) / 2;
    const PadGrid pads {gx, gy, cell, cell, gap, gap};
    for (unsigned k = 0; k < pattern_pads; ++k) {
        unsigned n = s.ui.pad_pattern(k);
        const PadCell at = pads.at(k);
        const float x = at.x, y = at.y;
        bool notes = s.sketches[t][n].notes, playing = n == live, waiting = int(n) == queued;
        if (every) { // a sequence (model/scene_links.h): the one in hand white, the rest brighter the more tracks play
                     // notes there, plain when it keeps nothing; its chain place as a pattern's
            unsigned with = 0;
            bool kept = false;
            for (unsigned o = 0; o < track_count; ++o) {
                const auto& other = s.project.tracks[o];
                const int target = other.used() ? scene_target(other, n) : scene_plays_on;
                kept |= target != scene_plays_on;
                if (target >= 0) with += s.sketches[o][unsigned(target)].notes;
            }
            playing = n == s.project.scene % pattern_count;
            juce::Colour ink = kept ? colour::sec : colour::dim;
            if (playing && kept) { p.fill(x, y, cell, cell, colour::text, 5); ink = colour::bg; }
            else if (kept) p.fill(x, y, cell, cell, colour::text.withAlpha(0.10f + 0.02f * float(std::min(with, 8u))), 5);
            else p.fill(x, y, cell, cell, colour::quiet, 5);
            if (playing && !kept) p.ring(x, y, cell, cell, colour::text, 5, 1.5f); // in hand, keeping nothing
            p.text(juce::String(n + 1), x, y, cell, cell, plain(ink, type::body, Weight::SemiBold), juce::Justification::centred);
            if (s.project.scenes[n].tempo) p.fill(x + cell - 7, y + 5, 3, 3, playing ? colour::bg : colour::text, 1.5f); // a tempo of its own
            if (track.chained())
                for (unsigned k = 0; k < track.chain_count; ++k)
                    if (track.chain[k] == n) {
                        p.text(juce::String(k + 1), x + 2, y + 1, 12, 12, plain(playing ? colour::bg : colour::amber, type::small, Weight::Bold));
                        break;
                    }
            continue;
        }
        bool copying = s.ui.copying == UiState::Copying::Patterns && s.ui.copy_track == t && s.ui.copy_from == int(n);
        juce::Colour text = colour::dim;
        bool ice = clip_prints(s.project, t, n, notes) && (printing ? s.ui.seq_frozen_at(n) : frozen.frozen() && frozen.plays(n)); // frozen, or to be
        if (ice && !playing) { p.fill(x, y, cell, cell, colour::ice.withAlpha(0.2f), 5); text = colour::ice; }
        else if (playing) { p.fill(x, y, cell, cell, c, 5); text = colour::bg; }
        else if (waiting) { p.fill(x, y, cell, cell, c.withAlpha(blink ? 0.5f : 0.15f), 5); p.ring(x, y, cell, cell, c, 5, 1.5f); text = colour::text; }
        else if (notes) { p.fill(x, y, cell, cell, c.withAlpha(0.22f), 5); text = c; }
        else p.fill(x, y, cell, cell, colour::quiet, 5);
        if (copying) p.ring(x - 1, y - 1, cell + 2, cell + 2, colour::text, 6, 1.5f);
        p.text(juce::String(pattern_cell_name(n)), x, y, cell, cell, plain(text, type::body, Weight::SemiBold), juce::Justification::centred);
        if (ice && frozen.state == FreezeState::Deep && !printing) { // freeze plan F2d
            if (playing) deep_snow(p, x + cell - 12.5f, y + 2.5f, 10, colour::bg, c, 1.3f);
            else icon(p, Icon::DeepSnow, x + cell - 12.5f, y + 2.5f, 10, colour::ice, 1.3f);
        } else if (ice) icon(p, Icon::Snow, x + cell - 11.5f, y + 2.5f, 9, playing ? colour::bg : colour::ice, 1.4f);
        if (track.chained()) // its place in the chain, small in the corner
            for (unsigned k = 0; k < track.chain_count; ++k)
                if (track.chain[k] == n) {
                    p.text(juce::String(k + 1), x + 2, y + 1, 12, 12, plain(playing ? colour::bg : colour::amber, type::small, Weight::Bold));
                    break;
                }
    }

    float x = gx + grid + 14, w = zone::width - zone::pad - x, y = gy + 2;
    if (printing) { // beside them: how many are frozen, what that saves, the tempo
        unsigned with = 0, ice = 0;
        for (unsigned n = 0; n < pattern_count; ++n) { const bool prints = clip_prints(s.project, t, n, s.sketches[t][n].notes); with += prints; ice += prints && s.ui.seq_frozen_at(n); }
        fact(p, x, y, w, "FROZEN", juce::String(ice), "of " + juce::String(with), colour::ice);
        float load = s.machine.track_load[t];
        float saved = frozen.frozen() ? (s.live_load[t] > 0 ? std::max(0.0f, s.live_load[t] - load) : -1) : ice ? load : -1; // live: what freezing saves
        fact(p, x, y + 44, w, "CPU", saved < 0 ? juce::String::fromUTF8("\xe2\x80\x94") : juce::String::fromUTF8("\xe2\x88\x92") + juce::String(int(std::lround(saved * 100))),
              saved < 0 ? juce::String() : juce::String("% of a block"), colour::ice);
        juce::String tempo = juce::String(s.tempo / 10) + "." + juce::String(s.tempo % 10);
        fact(p, x, y + 88, w, "TEMPO", tempo, "BPM", colour::text);
        knob_strip(p, cards_of(s));
        return;
    }
    // Beside them, the tempo; under it what the cells cannot say: the track off in the sequence in hand, a track on a
    // pattern of its own. What plays, what waits and the chain's order are the cells' (lit, blinking, the corner
    // numbers); the pattern in hand's length is K1's card.
    const unsigned hand = s.project.scene % pattern_count;
    juce::String tempo = juce::String(s.tempo / 10) + "." + juce::String(s.tempo % 10);
    fact(p, x, y, w, s.project.seq_tempo ? juce::String(pattern_name(s.ui.lead_pattern)) + " TEMPO" : juce::String("TEMPO"),
         tempo, s.ui.bpm_tenths ? "BPM, by 0.1" : "BPM", colour::text); // amber is for waiting
    if (!every && track.off) // off in the sequence in hand (Sequences Off: none to name)
        fact(p, x, y + 44, w, "NOW", "OFF", sequences_on(s.ui) ? "SCENE " + juce::String(hand + 1) : juce::String(), c);
    int own = -1;
    unsigned owns = every && !track.chained() ? own_patterns(s.project, s.ui, own) : 0;
    if (owns) { // a track off the sequence, on a pattern of its own (made on the Patterns page): its number and its pattern
        p.text("OWN", x, y + 46, 48, 18, caps_text(colour::mid));
        juce::String number = "T" + juce::String(own + 1);
        float tw = p.text(number, x + 48, y + 46, 40, 18, plain(track_colour(unsigned(own)), type::list, Weight::SemiBold));
        juce::String rest = juce::String(pattern_name(s.project.tracks[size_t(own)].pattern)) + (owns > 1 ? "  +" + juce::String(owns - 1) : juce::String());
        p.text(rest, x + 53 + tw, y + 48, w - 53 - tw, 14, p.fit(rest, plain(colour::sec, type::small, Weight::Medium), w - 53 - tw, type::floor));
    }

    knob_strip(p, cards_of(s)); // K1-K3: the pattern's (shell/bindings.cpp)
}

} // namespace melodee
