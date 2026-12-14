// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// PRINT (freeze plan F2c, shell/print_sheet.cpp): Sample Record on a plug-in
// or MIDI track, B3 PRINT on a kit's Record. The pads are the track's
// patterns of the bank in view, laid out as the pads sit: lit ones get
// printed (a snowflake in the corner), a tap leaves one out, B2 ALL. K1
// TAP (Post FX, Pre FX), K2 TAIL (Loop, Ring, Cut); K3 stays empty. Beside
// the pads: how many patterns, what the prints take on the card, and what
// freezing saves of a block. B3 FREEZE prints them: then each pad shows its
// print's progress, the column the speed and the time left; B1 calls it off
// and nothing changes. Minus / Plus: the bank in view. A MIDI track's prints
// need its audio back in real time: not yet. Shift + B3 DEEP FREEZE (freeze
// plan F2d): every pattern with notes at Post FX, then the track's plug-ins
// and its chain's are let go; its pads play nothing until it is unfrozen.
// On a frozen track Shift + B1 UNFREEZE plays it live again (a deep freeze
// thaws), as does B3 with no pattern lit (it reads UNFREEZE then).
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/ui/pad_grid.h"
#include "melodee/ui/widgets.h"
#include <cmath>

namespace melodee {
using namespace ui;

namespace {
constexpr float cell = 31, gap = 3, grid = 4 * cell + 3 * gap;

juce::String clock(float seconds) {
    int s = int(std::lround(std::max(0.0f, seconds)));
    return juce::String(s / 60) + ":" + juce::String(s % 60).paddedLeft('0', 2);
}

// A pattern's print on the card, bytes: a pass at the device's rate in 32-bit float stereo; a Ring tail counted a second.
double print_bytes(const Snapshot& s, unsigned t, unsigned p, PrintTail tail) {
    double ticks = s.sketches[t][p].length, bpm = std::max(1u, s.tempo) / 10.0;
    double seconds = ticks / ticks_per_quarter * 60.0 / bpm + (tail == PrintTail::Ring ? 1.0 : 0.0);
    return seconds * s.audio_rate * 8.0;
}

void draw(Paint& p, const Snapshot& s) {
    const auto& sheet = s.ui.print_sheet;
    const unsigned t = sheet.track % track_count;
    const auto& track = s.project.tracks[t];
    const auto c = track_colour(t);
    const bool midi = track.engine == EngineKind::Midi, printing = sheet.printing;
    const bool deep = s.freeze[t].state == FreezeState::Deep; // freeze plan F2d
    const bool frozen = s.freeze[t].frozen();
    const auto& job = s.print;
    const bool ours = job.busy && job.track == t && job.freeze; // the print engine works on this sheet's track
    // Freeze plan F2d: with Shift held (DEEP FREEZE on B3) every pattern that prints is lit, as a deep freeze takes them all.
    const bool all_lit = s.ui.shift && !printing;
    auto lit_at = [&](unsigned n) { return all_lit || sheet.picked(n); };
    auto prints = [&](unsigned n) { return clip_prints(s.project, t, n, s.sketches[t][n].notes); }; // it has notes, or a MIDI FX plug-in plays in it
    unsigned picked = 0, printable = 0;
    for (unsigned n = 0; n < pattern_count; ++n) { printable += prints(n); picked += prints(n) && lit_at(n); }

    Header h = header_of(s);
    if (printing) h.left.push_back(pill(Icon::Snow, ours ? "PRINTING " + juce::String(job.through + (job.pattern >= 0)) + "/" + juce::String(job.count)
                                                        : juce::String("PRINTING"), colour::ice));
    else h.left.push_back(chip(deep ? Icon::DeepSnow : Icon::Snow, deep ? "DEEP" : "PRINT", colour::ice));
    h.left.push_back(bank_pill(s));
    h.right.push_back(tag_of(s, t));
    SoftKeys keys {{"CANCEL", printing ? "" : "ALL", printing ? "" : "FREEZE"}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    if (!printing) {
        keys.glyphs[2] = Icon::Snow;
        keys.tints[2] = midi || !picked ? colour::dim : colour::ice;
        if (frozen && !picked) { keys.labels[2] = "UNFREEZE"; keys.glyphs[2] = Icon::None; keys.tints[2] = colour::text; } // nothing lit: live again
        SoftKeys shift {{frozen ? "UNFREEZE" : "", "", "DEEP FREEZE"}, -1, c}; // freeze plan F2d: the whole track, its plug-ins let go after; B1 live again
        shift.glyphs[2] = Icon::DeepSnow;
        shift.tints[2] = midi || !printable || deep ? colour::dim : colour::ice;
        keys = key_rows(s, std::move(keys), std::move(shift));
    }
    frame(p, s, keys, h);

    // The patterns as the pads sit: pads 13-16 along the top, 1-4 along the bottom.
    float gx = zone::pad, gy = zone::picture_y + (zone::picture_h - grid) / 2;
    unsigned live = s.playing ? s.playing_patterns[t] % pattern_count : track.pattern % pattern_count;
    const PadGrid pads {gx, gy, cell, cell, gap, gap};
    for (unsigned k = 0; k < pattern_pads; ++k) {
        unsigned n = s.ui.pad_pattern(k);
        const PadCell at = pads.at(k);
        const float x = at.x, y = at.y;
        bool has = prints(n), lit = has && lit_at(n);
        juce::Colour text = colour::dim;
        bool snow = false;
        if (printing && lit && ours && job.is_done(n)) { p.fill(x, y, cell, cell, c.withAlpha(0.8f), 5); text = colour::bg; snow = true; }
        else if (printing && lit && ours && job.is_failed(n)) { p.fill(x, y, cell, cell, colour::rec.withAlpha(0.22f), 5); p.ring(x, y, cell, cell, colour::rec, 5, 1.5f); text = colour::rec; }
        else if (printing && lit && ours && job.pattern == int(n)) { // its progress, a ring filling
            p.fill(x, y, cell, cell, c.withAlpha(0.18f), 5);
            float cx = x + cell / 2, cy = y + cell / 2, r = cell / 2 - 3.5f;
            juce::Path back, done;
            back.addCentredArc(cx, cy, r, r, 0, 0, juce::MathConstants<float>::twoPi, true);
            p.g.setColour(colour::line);
            p.g.strokePath(back, juce::PathStrokeType(2));
            done.addCentredArc(cx, cy, r, r, 0, 0, juce::MathConstants<float>::twoPi * std::clamp(job.fraction, 0.02f, 1.0f), true);
            p.g.setColour(colour::ice);
            p.g.strokePath(done, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            text = colour::text;
        } else if (lit && !printing) { p.fill(x, y, cell, cell, c, 5); text = colour::bg; snow = true; }
        else if (printing && lit) { p.fill(x, y, cell, cell, c.withAlpha(0.35f), 5); text = colour::text; } // waits its turn
        else if (has && !printing) { p.fill(x, y, cell, cell, c.withAlpha(0.22f), 5); text = c; }
        else p.fill(x, y, cell, cell, colour::quiet, 5);
        if (!printing && lit && n == live) p.ring(x, y, cell, cell, colour::text, 5, 1.5f); // the one playing
        p.text(juce::String(n + 1), x, y, cell, cell, plain(text, type::body, Weight::SemiBold), juce::Justification::centred);
        if (snow && deep) deep_snow(p, x + cell - 12.5f, y + 2.5f, 10, colour::bg, c, 1.3f);
        else if (snow) icon(p, Icon::Snow, x + cell - 11.5f, y + 2.5f, 9, colour::bg, 1.4f);
    }

    // Beside them: what it costs and saves, or how the prints go.
    float x = gx + grid + 14, w = zone::width - zone::pad - x, y = zone::picture_y + 6;
    if (printing) {
        if (ours && job.times_real > 0) {
            fact(p, x, y, w, "SPEED", juce::String::fromUTF8("\xc3\x97") + juce::String(job.times_real, 1), "real time", colour::ice);
            fact(p, x, y + 44, w, "LEFT", clock(job.seconds_left), "", colour::text);
        } else {
            fact(p, x, y, w, "SPEED", juce::String::fromUTF8("\xe2\x80\x94"), "", colour::dim);
            fact(p, x, y + 44, w, "LEFT", juce::String::fromUTF8("\xe2\x80\x94"), "", colour::dim);
        }
        juce::String now = ours && job.pattern >= 0 ? juce::String(pattern_name(unsigned(job.pattern))) : juce::String(ours ? "MAPPING" : "WAITING");
        p.text(now, x, y + 92, w, 12, caps_text(colour::mid));
        float by = y + 108, bw = w;
        p.fill(x, by, bw, 6, colour::quiet, 3);
        float done = ours && job.count ? (float(job.through) + (job.pattern >= 0 ? job.fraction : 0)) / float(job.count) : 0;
        if (done > 0) p.fill(x, by, bw * std::clamp(done, 0.0f, 1.0f), 6, colour::ice, 3);
    } else if (midi) {
        fact(p, x, y, w, "MIDI TRACKS", "Later", "", colour::amber);
    } else { // as System draws them: the card's room and the CPU as bars, the share the prints take or free in ice.
        // Which patterns and how many: the cells' (lit, the snowflake).
        auto meter = [&](float my, Icon glyph, const char* caps, const juce::String& value, juce::Colour value_colour, float kept, float part) {
            icon(p, glyph, x, my + 1, 12, colour::sec, 1.4f);
            p.text(caps, x + 17, my, 60, 14, caps_text(colour::mid));
            const auto vs = plain(value_colour, type::body, Weight::SemiBold);
            const float vw = p.width(value, vs);
            p.text(value, x + w - vw, my - 1, vw + 1, 16, vs);
            const float by = my + 20;
            p.fill(x, by, w, 6, colour::line, 3);
            kept = std::clamp(kept, 0.0f, 1.0f); part = std::clamp(part, 0.0f, 1.0f - kept);
            if (kept > 0) p.fill(x, by, w * kept, 6, colour::sec, 3);
            if (part > 0) p.fill(x + w * kept, by, std::max(2.0f, w * part), 6, colour::ice, 3);
        };
        double bytes = 0;
        for (unsigned n = 0; n < pattern_count; ++n) if (prints(n) && lit_at(n)) bytes += print_bytes(s, t, n, sheet.tail);
        const double mb = bytes / (1024.0 * 1024.0);
        const auto& m = s.machine;
        const float total = m.card && m.card_total ? float(m.card_total) : 0;
        const float used = total > 0 ? 1 - float(m.card_free) / total : 0;
        meter(y, Icon::Card, "CARD", (mb >= 10 ? juce::String(int(std::lround(mb))) : juce::String(mb, 1)) + " MB", colour::text, used,
              total > 0 ? float(bytes) / total : 0);
        // CPU: the track's share of a block, the part freezing frees in ice (frozen: what it freed).
        const float load = m.track_load[t];
        const float live = frozen ? s.live_load[t] : load;
        const float saved = frozen ? (s.live_load[t] > 0 ? std::max(0.0f, s.live_load[t] - load) : -1) : load;
        meter(y + 44, Icon::Chip, "CPU", saved < 0 ? juce::String::fromUTF8("\xe2\x80\x94") : juce::String::fromUTF8("\xe2\x88\x92") + juce::String(int(std::lround(saved * 100))) + " %",
              saved < 0 ? colour::dim : colour::ice, saved < 0 ? load : std::max(0.0f, live - saved), std::max(0.0f, saved));
    }
    knob_strip(p, cards_of(s)); // K1 TAP, K2 TAIL (shell/bindings.cpp)
}

void pad(Context& c, unsigned pad, uint8_t, bool down) { if (down) c.print_sheet_pad(pad); }

void soft(Context& c, int key) {
    if (c.ui.shift) { // freeze plan F2d: DEEP FREEZE; B1 UNFREEZE
        if (key == 0) c.print_sheet_unfreeze();
        if (key == 2) c.print_sheet_go(true);
        return;
    }
    if (key == 0) c.print_sheet_cancel();
    if (key == 1) c.print_sheet_all();
    if (key == 2) c.print_sheet_go();
}

void push(Context& c) { c.print_sheet_go(); }

// Minus / Plus: the bank of patterns in view.
void nudge(Context& c, int way) {
    if (c.ui.print_sheet.printing) return;
    int bank = std::clamp(int(c.ui.pattern_bank) + way, 0, int(pattern_banks) - 1);
    c.ui.pattern_bank = uint8_t(bank);
    c.notice(ui::Icon::Pattern, std::string("Bank ") + char('A' + bank));
}
} // namespace

const PageSpec print_page {draw, pad, no_wheel, push, soft, nudge};

} // namespace melodee
