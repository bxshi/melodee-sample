// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// STAGE (Sample): the selected track's quick pages, as the MPC's Sample Mode.
// B1-B3 each hold a cycle of pages (engine/engine_info.h, stage_groups()):
// the lit one again steps to the next page, another jumps to its first; the
// soft keys name each button's page, with a dot a page under a cycle. Every
// track gives the buttons the same jobs: B1 the source, B2 how it plays, B3
// where it goes. A kit: B1 Trim / Layers / Tune / Amp Env, B2 Play / Colour /
// Follow / Cloud, B3 Mix / Sends / FX (the pad's own chain) / Filter (the kit's on Shift + K) / Filt Env, on the last pad hit;
// a PLUGIN track (a synth: Melodee Poly, PD and Chip are plug-ins): B1 its
// presets (or its face when it has none), its own screen and its parameters,
// where Shift + B1-B3 are PLUG-INS, PRESETS and TRANSPORT; B2 arp and chord,
// B3 mix, sends, effects; a MIDI track: B1 device, program, CC, B2 arp and
// chord, B3 EDIT (the Edit page); an empty track what it becomes. The wheel fine-edits the card touched last
// (PRESETS: walks the presets; EDIT: the rows; an empty track: walks its list), Push moves to the next card
// (PRESETS: the whole list; an empty track: makes it), Shift + Push is Back. FX keeps the mixer's FX block's map
// ((b) step 6): Minus / Plus the effect before or after and the open slot after the last, Push the effect in hand on
// its FX page (the plus: the effect picker, back here once one is in), a MUTE tap switches it off or on, ERASE takes
// it out.
// The pads play the track; on a kit the pad played is the pad edited.
#include "melodee/shell/ask.h"
#include "melodee/engine/arp.h"
#include "melodee/shell/features.h"
#include "melodee/engine/dsp.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/midi_engine.h"
#include "melodee/engine/sampler.h"
#include "melodee/model/chords.h"
#include "melodee/model/print.h"
#include "melodee/model/scales.h"
#include "melodee/pages/input_meter.h"
#include "melodee/pages/note_fx_page.h"
#include "melodee/pages/sampler_common.h"
#include "melodee/shell/key_marks.h"
#include "melodee/shell/key_pick.h"
#include "melodee/shell/meter_lights.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/pad_tuner.h"
#include "melodee/shell/sound_list.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/zoom_view.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/waveform.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/free_length.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/ui/pad_grid.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <vector>

namespace melodee {
namespace {
using namespace ui;

// The picture zone at device size.
constexpr float px = zone::pad, pw = zone::width - 2 * zone::pad, top = zone::picture_y, bottom = zone::picture_y + zone::picture_h;
const juce::String dot = juce::String::fromUTF8(" \xc2\xb7 ");

juce::String shown_value(const Track& t, int id) {
    if (id < 0) return {};
    const auto& info = engine_info(t.engine);
    auto v = show(info.params[id], t.params[size_t(id)]);
    return juce::String(v.value) + (v.unit.empty() ? "" : " " + juce::String(v.unit));
}

// Rows of a label, a bar and the value, centred in the picture: MIX, PERFORM, CC and the plain pages.
struct Row {
    juce::String label, sub, value;
    float fill = 0;
    bool bipolar = false;
    juce::Colour colour;
};
void rows(Paint& p, const juce::String& head, const std::vector<Row>& list, float label_w, float y0 = top, float y1 = bottom) {
    float rh = 20, gap = 15, h = list.size() * rh + (list.size() - 1) * gap + (head.isNotEmpty() ? 22 : 0);
    float y = y0 + (y1 - y0 - h) / 2;
    if (head.isNotEmpty()) { p.text(head, px, y, pw, 14, caps_text(colour::mid)); y += 22; }
    for (const auto& r : list) {
        float x = px;
        p.text(r.label, x, y, label_w, rh, p.fit(r.label, caps_text(r.colour), label_w, type::floor));
        x += label_w + 6;
        if (r.sub.isNotEmpty()) {
            p.text(r.sub, x, y, 92, rh, p.fit(r.sub, plain(colour::sec, type::body, Weight::Medium), 92, type::floor));
            x += 98;
        }
        float vw = 58, bw = px + pw - vw - 6 - x;
        p.fill(x, y + rh / 2 - 3, bw, 6, colour::line, 3);
        float f = std::clamp(r.fill, 0.0f, 1.0f);
        if (r.bipolar) {
            p.fill(x + bw / 2 - 0.5f, y + rh / 2 - 6, 1, 12, colour::dim);
            p.fill(x + f * bw - 2, y + rh / 2 - 5, 4, 10, r.colour, 2);
        } else if (f > 0) p.fill(x, y + rh / 2 - 3, bw * f, 6, r.colour, 3);
        p.text(r.value, px + pw - vw, y, vw, rh, p.fit(r.value, plain(colour::text, type::body, Weight::SemiBold), vw, type::floor),
               juce::Justification::centredRight);
        y += rh + gap;
    }
}

Row param_row(const Snapshot& s, int id, unsigned knob, bool shade = true) {
    const auto& t = s.track();
    const auto& info = engine_info(t.engine);
    const auto& pi = info.params[id];
    return {pi.label, {}, shown_value(t, id), gauge_of(pi, t.params[size_t(id)]), bipolar(pi),
            shade ? knob_shade(s.ui.track, knob) : colour::mid};
}

void axis(Paint& p, float y, const juce::String& left, const juce::String& middle, const juce::String& right) {
    auto style = caps_text(colour::mid);
    p.text(left, px, y, pw / 3, 14, p.fit(left, style, pw / 3, type::floor));
    p.text(middle, px + pw / 3, y, pw / 3, 14, p.fit(middle, caps_text(colour::sec), pw / 3, type::floor), juce::Justification::centred);
    p.text(right, px + 2 * pw / 3, y, pw / 3, 14, p.fit(right, style, pw / 3, type::floor), juce::Justification::centredRight);
}

// PRESET (round 2, stage-preset B "sound poster"): the sound's name at poster size, a star when it is
// starred; while pads are held the chord they make and its notes under it; the sounds before and after it, small,
// in the corners. The wheel or K1 walks them (the one turned to loads once the turning stops).
void preset_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const auto& info = engine_info(t.engine);
    auto c = colour_of(s);
    std::array<uint16_t, max_listed> list {};
    unsigned count = sound_list(t, s.ui, list);
    if (!count) {
        p.text(s.ui.sounds_filter == 1 ? "No starred sounds yet" : "Nothing loaded yet", px, top, pw, zone::picture_h,
               plain(colour::sec, type::body, Weight::Medium), juce::Justification::centred);
        return;
    }
    int at = 0;
    if (s.ui.preset_due) at = std::min<int>(s.ui.preset_cursor, int(count) - 1);
    else for (unsigned n = 0; n < count; ++n) if (list[n] == t.preset) at = int(n);
    auto name_of = [&](unsigned sound) { return sound < info.sound_count ? name_case(info.sounds[sound].name) : "Own sound " + juce::String(sound - info.sound_count + 1); };
    // The name at poster size, the star after it.
    unsigned sound = list[size_t(at)];
    bool starred = s.ui.settings.favourite(unsigned(t.engine), sound);
    auto name = name_of(sound);
    auto poster = p.fit(name, plain(s.ui.preset_due ? colour::amber : colour::text, type::hero, Weight::SemiBold), pw - 30, type::title);
    float nw = std::min(p.width(name, poster), pw - 30);
    p.text(name, px + 4, top + 14, nw, 36, poster);
    if (starred) icon(p, Icon::Star, px + 4 + nw + 8, top + 22, 16, c, 1.5f);
    // The chord the pads hold, and its notes.
    std::array<int, 16> held {};
    unsigned heard = 0;
    for (unsigned n = 0; n < 16; ++n) if (s.held_keys[n] >= 0 && (s.ui.held_pads & (1u << n))) held[heard++] = s.held_keys[n];
    if (heard) {
        std::sort(held.begin(), held.begin() + heard);
        juce::String chord = name_chord(held.data(), heard), notes;
        for (unsigned n = 0; n < heard; ++n) notes += (n ? "  " : "") + juce::String(note_name(held[n]));
        float x = px + 6;
        if (chord.isNotEmpty()) {
            auto cs = plain(c, type::list, Weight::SemiBold);
            p.text(chord, x, top + 54, 90, 18, cs);
            x += std::min(p.width(chord, cs), 90.0f) + 8;
        }
        p.text(notes, x, top + 55, px + pw - x, 16, p.fit(notes, plain(colour::sec, type::body), px + pw - x, type::floor));
    }
    // The sounds either side, small, in the corners.
    auto side = plain(colour::mid, type::body);
    if (at > 0) {
        icon(p, Icon::ChevronLeft, px, bottom - 16, 10, colour::dim, 1.6f);
        auto before = name_of(list[size_t(at - 1)]);
        p.text(before, px + 13, bottom - 19, pw / 2 - 20, 16, p.fit(before, side, pw / 2 - 20, type::floor));
    }
    if (at + 1 < int(count)) {
        icon(p, Icon::ChevronRight, px + pw - 10, bottom - 16, 10, colour::dim, 1.6f);
        auto after = name_of(list[size_t(at + 1)]);
        p.text(after, px + pw / 2, bottom - 19, pw / 2 - 13, 16, p.fit(after, side, pw / 2 - 20, type::floor), juce::Justification::centredRight);
    }
}

// TONE on a filter: the curve from 20 Hz to 20 kHz with the cutoff marked.
void filter_picture(Paint& p, const Snapshot& s, const StagePage& page, float y0 = top, float y1 = bottom) {
    const auto& t = s.track();
    int cut = t.params[size_t(page.params[0])], res = t.params[size_t(page.params[1])];
    float hz = 20.0f * std::exp2(cut / 100.0f * 9.97f), q = 0.7f + res * 0.06f;
    draw_filter_curve(p, px, y0 + 6, pw, (y1 - y0) - 26, 0, 2, hz, q, colour_of(s), knob_shade(s.ui.track, 0));
}

// An envelope: attack, decay, sustain on K1-K3, release on Shift + K1; times on a square-root scale.
void envelope_picture(Paint& p, const Snapshot& s, const StagePage& page, float top_y = top, float bottom_y = bottom) {
    const auto& t = s.track();
    const auto& info = engine_info(t.engine);
    auto time = [&](int id) {
        if (id < 0) return 0.3f;
        const auto& pi = info.params[id];
        return pi.format == Format::Time ? time_seconds(t.params[size_t(id)]) : 0.02f + 2.0f * t.params[size_t(id)] / std::max<float>(pi.max, 1);
    };
    int a = page.params[0], d = page.params[1], su = page.params[2], r = page.shift[0];
    float level = su >= 0 ? t.params[size_t(su)] / float(std::max<int>(info.params[su].max, 1)) : 1;
    float wa = std::sqrt(time(a)), wd = std::sqrt(time(d)), wr = std::sqrt(time(r)), hold = 0.35f, total = wa + wd + wr + hold;
    float x0 = px + 2, scale = (pw - 4) / total, y0 = top_y + 8, y1 = bottom_y - 8;
    float x1 = x0 + wa * scale, x2 = x1 + wd * scale, x3 = x2 + hold * scale, x4 = x3 + wr * scale;
    auto y_of = [&](float l) { return y1 - l * (y1 - y0); };
    juce::Path area;
    area.startNewSubPath(x0, y1); area.lineTo(x1, y_of(1)); area.lineTo(x2, y_of(level)); area.lineTo(x3, y_of(level)); area.lineTo(x4, y1);
    area.closeSubPath();
    p.fill(px, y1, pw, 1, colour::line);
    p.g.setColour(colour_of(s).withAlpha(0.14f)); p.g.fillPath(area);
    auto line = [&](float ax, float ay, float bx, float by, juce::Colour c) { p.g.setColour(c); p.g.drawLine(ax, ay, bx, by, 2); };
    line(x0, y1, x1, y_of(1), knob_shade(s.ui.track, 0));
    line(x1, y_of(1), x2, y_of(level), knob_shade(s.ui.track, 1));
    line(x2, y_of(level), x3, y_of(level), knob_shade(s.ui.track, 2));
    line(x3, y_of(level), x4, y1, colour::mid); // the cards hold the numbers: the shape alone here
}

// LFO: its shape at its depth, the rate under it.
void lfo_picture(Paint& p, const Snapshot& s, const StagePage& page, float y0 = top, float y1 = bottom) {
    const auto& t = s.track();
    int shape = t.params[size_t(page.params[1])], amount = t.params[size_t(page.params[2])];
    float mid = (y0 + y1) / 2.0f, amp = ((y1 - y0) - 20) / 2.0f * std::max(0.15f, amount / 100.0f);
    juce::Path line;
    for (int n = 0; n <= 300; ++n) {
        float phase = std::fmod(n / 100.0f, 1.0f), y;
        switch (shape) {
        case 1: y = 2 * phase - 1; break;
        case 2: y = phase < 0.5f ? 1 : -1; break;
        case 3: y = std::sin(float(n / 25) * 12.9898f); break;
        default: y = 1 - 4 * std::fabs(phase - 0.5f);
        }
        float x = px + pw * n / 300.0f;
        if (n == 0) line.startNewSubPath(x, mid - y * amp); else line.lineTo(x, mid - y * amp);
    }
    p.fill(px, mid, pw, 1, colour::line);
    p.g.setColour(colour_of(s));
    p.g.strokePath(line, juce::PathStrokeType(2, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded)); // the cards hold the numbers
}

// SENDS: the track's level on the left, a line from it to each of the four buses as thick as its send, each bus
// with its first effect's glyph and name and a bar of what it receives. The bus in view (K2) wears its letter on a
// chip in K2's shade, its line and bar in K1's (the send); the other three grey. Only a kit has it since the mixer
// (docs/MIXER_PLAN.md step 6): the last pad's own sends, under its name (the kit's own send is the mixer's).
void sends_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const auto& m = t.mix;
    auto c = colour_of(s);
    const bool pad_view = t.engine == EngineKind::Sampler;
    const auto& pad = t.pads[t.last_pad % sampler_pads];
    auto send_of = [&](unsigned b) { return pad_view ? (pad.used() ? pad.sends[b] : 0) : m.sends[b]; };
    juce::String title = pad_view ? pad_name(s, t.last_pad % sampler_pads) : name_case(juce::String(t.name));
    if (pad_view && title.isEmpty()) { char label[4]; pad_label(t.last_pad % sampler_pads, label); title = label; } // an empty pad: its place
    p.text(title, px, top + 4, 140, 20, p.fit(title, plain(colour::text, type::list, Weight::SemiBold), 140, type::floor));
    if (pad_view && pad.used() && pad.out) { // sent to a submix (Shift + K2): its name in its colour
        const auto& sub = s.project.subs[(pad.out - 1) % sub_count];
        juce::String to = juce::String::fromUTF8("\xe2\x86\x92 ") + (sub.name[0] ? juce::String(sub.name) : "SUB " + juce::String(pad.out));
        p.text(to, px, top + 21, 140, 14, p.fit(to, plain(sub_colour((pad.out - 1) % sub_count), type::body, Weight::Bold), 140, type::floor));
    }
    float mx = px + 4, my = top + 36, mh = zone::picture_h - 44;
    p.fill(mx, my, 6, mh, colour::line, 3);
    float meter = s.meters[s.ui.track % track_count];
    float heard = meter > 0 && !m.mute ? std::clamp((20 * std::log10(meter) + 48) / 48, 0.0f, 1.0f) : 0;
    if (heard > 0) p.fill(mx, my + mh * (1 - heard), 6, mh * heard, c, 3);
    float ox = mx + 14, oy = my + mh / 2;
    p.fill(mx + 8, oy - 1, ox - mx - 8, 2.5f, c, 1);
    constexpr float bx = zone::pad + 144, bw = zone::width - zone::pad - bx, bh = 30, gap = 4.5f;
    unsigned in_view = s.ui.sends_bus % bus_count;
    for (unsigned n = 0; n < bus_count; ++n) {
        unsigned b = n == bus_count - 1 ? in_view : n < in_view ? n : n + 1; // the bus in view last, its line on top
        bool picked = b == in_view;
        float by = top + 4 + b * (bh + gap), mid = by + bh / 2, amount = send_of(b) / 100.0f;
        auto shade = picked ? knob_shade(s.ui.track, 0) : colour::mid;
        const auto& bus = s.project.buses[b];
        bool has_fx = bus.fx.slots[0].used();
        juce::Path line;
        line.startNewSubPath(ox, oy); line.cubicTo(ox + 40, oy, bx - 44, mid, bx - 2, mid);
        if (amount > 0) {
            p.g.setColour(shade);
            p.g.strokePath(line, juce::PathStrokeType(0.8f + 5 * amount, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        } else {
            juce::Path dashed;
            const float dash[] {2, 3};
            juce::PathStrokeType(1).createDashedStroke(dashed, line, dash, 2);
            p.g.setColour(colour::dim); p.g.fillPath(dashed);
        }
        p.fill(bx, by, bw, bh, picked ? colour::raised : colour::surf, 4);
        if (has_fx) icon(p, family_icon(effect_info(EffectKind(bus.fx.slots[0].kind)).family), bx + 8, by + 7, 16, amount > 0 ? shade : colour::mid, 1.5f);
        else p.circle(bx + 16, mid, 2, colour::dim);
        auto letter = juce::String::charToString(juce::juce_wchar('A' + b));
        if (picked) {
            p.fill(bx + 29, mid - 8, 16, 16, knob_shade(s.ui.track, 1), 3);
            p.text(letter, bx + 29, mid - 8, 16, 16, plain(colour::bg, type::body, Weight::Bold), juce::Justification::centred);
        } else {
            p.text(letter, bx + 31, by, 14, bh, plain(has_fx ? colour::text : colour::dim, type::body, Weight::Bold));
        }
        if (has_fx) {
            juce::String fx(effect_info(EffectKind(bus.fx.slots[0].kind)).name);
            p.text(fx, bx + 46, by, bw - 66, bh, p.fit(fx, plain(colour::mid, type::body), bw - 66, type::floor));
        }
        float bar = (bh - 8) * amount; // what it receives
        p.fill(bx + bw - 10, by + 4, 4, bh - 8, colour::line, 2);
        if (bar > 0) p.fill(bx + bw - 10, by + 4 + (bh - 8) - bar, 4, bar, shade, 2);
    }
}

// ARP: a keyboard along the foot, the keys held filled (none held: an example chord, faint); the notes to come
// hang over their keys as dots, the next one white and largest, falling toward the keys as they near, joined in
// the order they play, so the run reads like hands on an instrument.
void arp_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    auto c = colour_of(s);
    std::vector<int> held;
    for (auto k : s.held_keys) if (k >= 0 && k <= 127) held.push_back(k);
    bool example = held.empty();
    if (example) held = {48, 52, 55};
    std::sort(held.begin(), held.end());
    held.erase(std::unique(held.begin(), held.end()), held.end());
    std::vector<int> notes;
    for (unsigned o = 0; o < std::max<unsigned>(t.arp_octaves, 1); ++o) for (int k : held) notes.push_back(k + int(o) * 12);
    std::vector<int> order = notes;
    switch (ArpMode(t.arp_mode % unsigned(ArpMode::Count))) {
    case ArpMode::Down: std::reverse(order.begin(), order.end()); break;
    case ArpMode::UpDown: for (int n = int(notes.size()) - 2; n > 0; --n) order.push_back(notes[size_t(n)]); break;
    case ArpMode::Random: for (size_t n = 0; n < order.size(); ++n) std::swap(order[n], order[(n * 7 + 3) % order.size()]); break;
    default: break;
    }
    // Two octaves of white keys from the held notes' lowest octave (three when the run climbs further).
    int from = held.front() / 12 * 12, span = notes.back() - from >= 24 ? 3 : 2;
    static const int whites[] {0, 2, 4, 5, 7, 9, 11};
    unsigned white_keys = unsigned(7 * span + 1);
    float ky = bottom - 36, kh = 34, ww = pw / white_keys;
    auto x_of = [&](int key) { // a key's middle along the keyboard
        int octave = (key - from) / 12, n = ((key - from) % 12 + 12) % 12;
        int w = 0; while (w < 6 && whites[w + 1] <= n) ++w;
        bool black = whites[w] != n;
        return std::min(px + pw - 4, px + (octave * 7 + w) * ww + (black ? ww : ww / 2));
    };
    auto is_held = [&](int key) { return std::find(held.begin(), held.end(), key) != held.end(); };
    auto fill = example ? c.withAlpha(0.45f) : c;
    for (unsigned k = 0; k < white_keys; ++k) {
        int key = from + 12 * int(k / 7) + whites[k % 7];
        p.fill(px + k * ww + 0.5f, ky, ww - 1, kh, is_held(key) ? fill : colour::sec.withAlpha(0.85f), 2);
    }
    for (unsigned k = 0; k + 1 < white_keys; ++k) {
        int white = whites[k % 7];
        if (white == 4 || white == 11) continue; // no black key after E or B
        int key = from + 12 * int(k / 7) + white + 1;
        p.fill(px + (k + 1) * ww - ww * 0.3f, ky, ww * 0.6f, kh * 0.58f, is_held(key) ? fill : colour::bg, 2);
    }
    // The next eight notes over their keys, the next lowest (nearest the keys), joined in their order.
    constexpr unsigned ahead = 8;
    float step = (ky - top - 14) / ahead;
    juce::Path run;
    std::array<juce::Point<float>, ahead> at {};
    for (unsigned k = 0; k < ahead; ++k) {
        int key = order[k % order.size()];
        at[k] = {x_of(key), ky - 10 - k * step};
        if (k == 0) run.startNewSubPath(at[k]); else run.lineTo(at[k]);
    }
    p.g.setColour(colour::dim);
    p.g.strokePath(run, juce::PathStrokeType(1));
    for (unsigned k = ahead; k-- > 0;) {
        auto dot = k == 0 ? colour::text : k < 4 ? knob_shade(s.ui.track, 0) : knob_shade(s.ui.track, 1);
        float alpha = (example ? 0.5f : 1.0f) * (1 - k * 0.07f);
        p.circle(at[k].x, at[k].y, k == 0 ? 4.6f : 3.6f, dot.withAlpha(alpha));
    }
}

// CHORD: the chord the last pad plays (pad 1 before any), its notes, and two octaves of keys with them lit;
// faint while chords are off (Shift + K1).
void chord_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    auto c = colour_of(s);
    unsigned pad = s.ui.chord_pad >= 0 ? unsigned(s.ui.chord_pad) : 0;
    std::array<int, notes_per_step> keys {};
    unsigned n = chord_notes(s.project, t, pad, keys);
    auto ink = t.chord ? c : c.withAlpha(0.35f);
    juce::String name(chord_name(s.project, t, pad));
    float w = p.text(name, px, top + 2, 150, 32, plain(t.chord ? colour::text : colour::mid, type::hero, Weight::SemiBold));
    juce::String notes;
    for (unsigned k = 0; k < n; ++k) notes += (k ? "  " : "") + juce::String(note_name(keys[k]));
    p.text(notes, px + w + 10, top + 10, pw - w - 10, 20, plain(ink, type::body, Weight::Medium));
    int from = keys[0] / 12 * 12;
    float ky = top + 46, kh = bottom - 6 - ky, ww = pw / 14;
    auto lit = [&](int k) { for (unsigned q = 0; q < n; ++q) if (keys[q] == k) return true; return false; };
    static const int whites[] {0, 2, 4, 5, 7, 9, 11};
    for (unsigned k = 0; k < 14; ++k) {
        int key = from + 12 * int(k / 7) + whites[k % 7];
        float kx = px + k * ww;
        p.fill(kx + 0.5f, ky, ww - 1, kh, lit(key) ? ink : colour::sec.withAlpha(t.chord ? 1.0f : 0.5f), 2);
        if (whites[k % 7] == 0 || lit(key))
            p.text(note_name(key), kx, ky + kh - 14, ww, 12, plain(colour::bg, type::small, Weight::SemiBold), juce::Justification::centred);
    }
    for (unsigned k = 0; k < 14; ++k) {
        int white = whites[k % 7];
        if (white == 4 || white == 11) continue; // no black key after E or B
        int key = from + 12 * int(k / 7) + white + 1;
        p.fill(px + (k + 1) * ww - ww * 0.3f, ky, ww * 0.6f, kh * 0.55f, lit(key) ? ink : colour::bg, 2);
    }
}

// FX: the track's whole chain (a kit's: the last pad's own) as a strip of six slots, then the one in hand: its name,
// family, and what it does drawn (pages/fx_drawing.cpp, as FX Select draws it). The open slot after the last (an empty
// chain's first): Push and a plus.
void fx_picture(Paint& p, const Snapshot& s) {
    const unsigned chain = stage_fx_chain(s.track(), s.ui.track);
    const auto& fx = s.project.chain(chain);
    const unsigned count = fx.count(), last = count < fx.size ? count : count - 1;
    const unsigned slot = std::min<unsigned>(s.ui.fx_cursor[UiState::cursor_of(chain)], last);
    fx_strip(p, fx, slot, colour_of(s), top + 6);
    fx_in_hand(p, s, fx, slot, colour_of(s), top + 54, bottom - 4);
}

juce::String seconds(uint32_t frames) {
    char text[24];
    std::snprintf(text, sizeof(text), "%.3f s", frames / double(dsp::model_rate));
    return text;
}

// LAYERS (roadmap P3): the last pad's eight layers, four rows in view (they scroll with the one in
// hand, K1, lit; a bar at the right edge shows where once a layer past 4 is used), a sounding one tinted; each its
// sample, its tune and level over the pad's, and on the right how a hit reaches it: Velocity its range across
// 1-127 (K2 and K3 its ends), Cycle a dot a layer with its own turn lit, Random every dot half lit.
void layers_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const auto& pad = sampler_pad(s);
    auto c = colour_of(s);
    const unsigned kit = t.last_pad % sampler_pads, hand = s.ui.pad_layer % pad_layers;
    std::array<unsigned, pad_layers> turn {};
    unsigned used = 0;
    for (unsigned n = 0; n < pad_layers; ++n) turn[n] = pad.layer(n).used() ? used++ : pad_layers;
    constexpr float gap = 4;
    constexpr unsigned rows = 4;
    const unsigned first = hand < rows ? 0 : hand - (rows - 1);
    const float rh = (zone::picture_h - 6 - gap * (rows - 1)) / rows, lane_x = px + 168, lane_w = pw - 172;
    bool past = first > 0;
    for (unsigned n = rows; n < pad_layers; ++n) past |= pad.layer(n).used();
    if (past) {
        const float bar_h = zone::picture_h - 6, step = bar_h / pad_layers;
        p.fill(px + pw - 2, top + 3, 2, bar_h, colour::line, 1);
        p.fill(px + pw - 2, top + 3 + first * step, 2, rows * step, colour::mid, 1);
    }
    for (unsigned n = first; n < first + rows; ++n) {
        const PadLayer l = pad.layer(n);
        const float y = top + 3 + (n - first) * (rh + gap);
        const bool in_hand = n == hand, sounding = l.used() && pad_voices(s.heads, int(kit), l.sample).sounding > 0;
        ListRow r; // a list row (ui::list_row): the one in hand raised with the accent bar, a sounding one tinted
        r.number = juce::String(n + 1); r.current = in_hand; r.accent = c; r.h = rh; r.lane = px + pw - lane_x - 1; // the names end 6 px before the lane
        if (sounding) r.played = 1;
        if (!l.used()) { r.name = juce::String::fromUTF8("\xe2\x80\x94"); r.dim = true; list_row(p, px, y, pw, r); continue; }
        r.name = name_case(juce::String(s.project.samples[l.sample % sample_slots].name));
        if (n && (l.pitch || l.fine || l.gain)) { // its tune and level over the pad's
            juce::String tune = l.pitch || l.fine ? (l.pitch >= 0 ? "+" : "") + juce::String(l.pitch) + " st" : juce::String();
            juce::String level = l.gain ? (l.gain > 0 ? "+" : "") + juce::String(l.gain / 100.0, 1) + " dB" : juce::String();
            r.sub = tune + (tune.isNotEmpty() && level.isNotEmpty() ? dot : juce::String()) + level;
        }
        list_row(p, px, y, pw, r);
        const float ly = y + rh / 2;
        if (pad.layer_play == LayerPlay::Velocity || pad.layer_play == LayerPlay::Cc) { // 1..127 across the lane (CC, issue 66: the controller's values), the range filled, its ends in K2's and K3's shades
            auto x_of = [&](int v) { return lane_x + lane_w * float(v - 1) / 126.0f; };
            p.fill(lane_x, ly - 1, lane_w, 2, colour::line, 1);
            float x0 = x_of(l.low), x1 = x_of(l.high);
            p.fill(x0, ly - 5, std::max(3.0f, x1 - x0), 10, (in_hand ? c : colour::mid).withAlpha(in_hand ? 0.55f : 0.35f), 3);
            p.fill(x0 - 1, ly - 7, 2, 14, in_hand ? knob_shade(s.ui.track, 1) : colour::mid);
            p.fill(x1 - 1, ly - 7, 2, 14, in_hand ? knob_shade(s.ui.track, 2) : colour::mid);
        } else { // a dot a sounding layer: Cycle lights this one's turn, Random every one at half
            const float dx = 12, dw = dx * float(used - 1), x0 = lane_x + lane_w / 2 - dw / 2;
            const bool cycle = pad.layer_play == LayerPlay::Cycle || pad.layer_play == LayerPlay::CycleHold;
            for (unsigned k = 0; k < used; ++k) {
                bool mine = k == turn[n];
                auto ink = cycle ? (mine ? (in_hand ? c : colour::sec) : colour::dim) : (in_hand ? c : colour::sec).withAlpha(0.5f);
                p.circle(x0 + dx * k, ly, mine || !cycle ? 3.5f : 2.5f, ink);
            }
        }
    }
}

// A kit whose last pad holds a multisampled instrument (round 3 "instrument C": its TRIM is ZONES).
bool instrument_pad(const Snapshot& s) { return stage_instrument(s.project, s.track()); }
// What Stage passes over for the track in view: LAYERS on an instrument pad, and what Basic leaves out (shell/features.h).
StageSkip skip_of(const Snapshot& s) { return stage_skip(s.project, s.ui, s.track()); }

// How the pad's layers play, as an LED-less pill in the header (Shift + K1 turns it).
HeaderItem layers_pill(const Snapshot& s) {
    const auto& pad = sampler_pad(s);
    unsigned count = 0;
    for (unsigned n = 0; n < pad_layers; ++n) count += pad.layer(n).used();
    const juce::String play = pad.layer_play == LayerPlay::Cc ? "CC " + juce::String(pad.layer_cc) : juce::String(layer_play_name(pad.layer_play)); // issue 66
    return pill(play, count > 1 ? colour_of(s) : colour::mid);
}

// Shift on LAYERS: B1 LOAD onto the layer in hand, B2 CLEAR it (dim on layer 1 or an empty layer).
// TUNE's tuner (shell/pad_tuner.h): a kit pad holding a sample, or a keygroup of one sample (issue 127), Melodee's
// own pages (the stock app's have none).
bool tuner_shown(const Snapshot& s) {
    return !stock_sample_mode() && s.track().sampled() && !instrument_pad(s) && sampler_pad(s).used();
}
// Warp by Pitch: the pad's pitch follows the tempo, Pitch and Fine are not turned, nor is it tuned.
bool warped_by_pitch(const Snapshot& s) { return sampler_pad(s).warped() && s.track().params[sampler::FollowHow] == 2; }
// TUNE with Shift held: B1 TUNE <note>, the note the pad plays put in tune; drawn off with no note found.
ui::SoftKeys tune_keys(const Snapshot& s) {
    const auto& pad = sampler_pad(s);
    const auto tuning = pad_tuning(s.project.samples[pad.sample % sample_slots], pad);
    ui::SoftKeys keys {{tuning.known ? "TUNE " + juce::String(note_letter(unsigned(tuning.pitch_class))) : juce::String("TUNE"), "", ""}, -1, colour_of(s)};
    keys.same_name = 1; // no note found: TUNE, the page's own word, and still a Shift job
    if (!tuning.known || warped_by_pitch(s)) keys.tints[0] = colour::dim;
    return keys;
}

ui::SoftKeys layers_keys(const Snapshot& s) {
    const auto& pad = sampler_pad(s);
    unsigned n = s.ui.pad_layer % pad_layers;
    SoftKeys keys {{"LOAD", "CLEAR", ""}, -1, colour_of(s)};
    if (!n || !pad.layers[n - 1].used()) keys.tints[1] = colour::dim;
    if (n && !pad.used()) keys.tints[0] = colour::dim;
    return keys;
}

// A kit page: the last pad's sample, its volume on the left and pan on the right, chips for how it plays,
// the region tinted; TRIM draws its handles (zoomed as Shift + K asks), the envelopes and the filter lie over it.
void wave_picture(Paint& p, const Snapshot& s, const StagePage& page) {
    const auto& t = s.track();
    const auto& pad = sampler_pad(s);
    auto c = colour_of(s);
    float wx = px + 13, ww = pw - 26, wy = top + 20, wh = zone::picture_h - 40;
    char label[4];
    pad_label(t.last_pad, label);
    if (t.engine == EngineKind::Keygroup) label[0] = 0; // one sound: no pad to name
    if (pad.used() && s.sample.instrument) { instrument_picture(p, s, page.kind); return; }
    if (page.kind == StageKind::Layers && pad.used()) { layers_picture(p, s); return; }
    if (!pad.used() || !s.sample.frames) {
        p.text(label, px, wy + 14, pw, 26, plain(colour::text, type::title, Weight::SemiBold), juce::Justification::centred);
        juce::String why = !pad.used() ? juce::String("EMPTY") : s.sample.error.empty() ? juce::String("LOADING") : juce::String(s.sample.error);
        p.text(why, px, wy + 42, pw, 18, p.fit(why, pad.used() && !s.sample.error.empty() ? plain(colour::amber, type::body, Weight::Medium)
                                                                                         : caps_text(colour::mid, type::body), pw, type::floor), juce::Justification::centred);
        if (!pad.used()) { // where a sound comes from: the printed buttons, glyph and name
            struct Way { Icon glyph; const char* name; };
            Way ways[2] {{Icon::Folder, "SAMPLE SELECT"}, {Icon::Rec, "SAMPLE RECORD"}};
            unsigned count = t.engine == EngineKind::Sampler ? 2 : 1; // a keygroup records nothing in
            float col = pw / float(count), gy = wy + 74;
            for (unsigned n = 0; n < count; ++n) {
                float cx = px + col * (float(n) + 0.5f);
                icon(p, ways[n].glyph, cx - 8, gy, 16, c, 1.4f);
                p.text(ways[n].name, cx - col / 2, gy + 20, col, 14, caps_text(colour::sec), juce::Justification::centred);
            }
        }
        return;
    }
    // How it plays, as glyphs on the bottom row (lit when on): one shot or note on, loop (locked: the lock), reverse;
    // Cloud and Follow their LED; Trim's zoom as its factor.
    auto modes = [&] {
        float gx = px, gy = bottom - 14;
        auto glyph = [&](Icon i, bool on) { icon(p, i, gx, gy, 12, on ? c : colour::dim, 1.6f); gx += 18; };
        glyph(pad.play == PadPlay::Gate ? Icon::Fader : Icon::OneShot, true);
        const LoopWay loops = pad.loop_way();
        glyph(loops == LoopWay::PingPong ? Icon::Swap : loops == LoopWay::Quantum ? Icon::Endless : Icon::Loop, pad.loop);
        if (pad.loop && pad.loop_lock && !pad.quantum) glyph(Icon::Lock, true);
        glyph(Icon::Reverse, pad.reverse);
        if (page.kind == StageKind::Trim && s.ui.trim_zoom) {
            double times = zoom_factor(s.sample.frames, s.ui.trim_zoom);
            zoom_readout(p, times, gx, gy - 1, 44, 14, c);
        }
    };
    // Volume and pan, as two thin meters at the sides.
    side_meters(p, px, wy, pw, wh, pad.level / 127.0f, pad.pan / 50.0f, c, knob_shade(s.ui.track, 2));

    // Filter and Kit filter: the wave gives a third of its height to the filter's own band below it (frequency, not time).
    const bool band = page.kind == StageKind::Filter || page.kind == StageKind::KitFilter;
    // Tune: the wave gives its foot to the tuner (shell/pad_tuner.h), the note a hit plays and its cents.
    const bool tuner = page.kind == StageKind::Tune && tuner_shown(s);
    // Play: the wave gives a third of its height to its three values, each under its card's column.
    const bool play_band = page.kind == StageKind::Play && !stock_sample_mode();
    const float full_h = wh;
    if (band || play_band) wh = std::floor(full_h * 0.64f);
    if (tuner) wh = full_h - 27;
    uint32_t frames = s.sample.frames, end = pad.end ? std::min(pad.end, frames) : frames, start = std::min(pad.start, end);
    float region_from = float(start) / frames, region_to = float(end) / frames;
    float from = 0, to = 1;
    // The pad's own pages look at its region alone, the whole file a strip above with the region bracketed:
    // an envelope or a filter on a short slice stays readable.
    bool zoomed = (page.kind == StageKind::AmpEnv || page.kind == StageKind::FiltEnv || page.kind == StageKind::Filter
                   || page.kind == StageKind::Tune || page.kind == StageKind::Play || page.kind == StageKind::PadMix)
               && region_to - region_from < 0.95f && region_to > region_from;
    if (zoomed) {
        from = region_from; to = region_to;
        float my = top + 2, mh = 12, bx0 = wx + region_from * ww, bx1 = wx + region_to * ww;
        waveform(p, wx, my, ww, mh, s.sample.overview, 0, 1, region_from, region_to, colour::mid);
        p.fill(bx0, my - 1, std::max(2.0f, bx1 - bx0), mh + 2, c.withAlpha(0.22f), 2);
        p.ring(bx0, my - 1, std::max(2.0f, bx1 - bx0), mh + 2, c, 2, 1);
        juce::Path rays;
        rays.startNewSubPath(bx0, my + mh + 1); rays.lineTo(wx, wy - 2);
        rays.startNewSubPath(bx1, my + mh + 1); rays.lineTo(wx + ww, wy - 2);
        p.g.setColour(c.withAlpha(0.45f));
        p.g.strokePath(rays, juce::PathStrokeType(0.8f));
    }
    WaveDetail detail;
    if (page.kind == StageKind::Trim && s.ui.trim_zoom) { // the view round the handle in focus (shell/zoom_view.h), its own peaks that close
        FrameView view = trim_view(s.project, s.ui);
        if (view.width()) { from = float(view.from) / frames; to = float(view.to) / frames; }
        if (s.detail_to > s.detail_from) detail = {&s.detail, float(s.detail_from) / frames, float(s.detail_to) / frames};
    }
    auto x_of = [&](float at) { return wx + (at - from) / (to - from) * ww; };
    p.g.saveState();
    p.g.reduceClipRegion(juce::Rectangle<int>(int(wx), int(wy) - 3, int(ww + 1), int(wh + 6)));
    float sx = x_of(region_from), ex = x_of(region_to);
    p.fill(sx, wy, ex - sx, wh, c.withAlpha(0.12f));
    // The pad as it is heard: a head a voice, the newest with its wake (not on Cloud, whose grains are the picture).
    StageHeads heads = page.kind != StageKind::Cloud ? stage_heads(s, t.last_pad % sampler_pads, pad, frames) : StageHeads {};
    const PlayHead* heard = heads.newest;
    // Cloud (mock 6): its grains as heard; the bars a live grain covers lighten.
    CloudGrains cloud = page.kind == StageKind::Cloud ? cloud_grains(s, t.last_pad % sampler_pads, pad, frames, from, to, ww) : CloudGrains {};
    if (page.kind == StageKind::Cloud)
        waveform(p, wx, wy, ww, wh, s.sample.overview, wave_sides(s), from, to, region_from, region_to, c, cloud.wakes.data(),
                 cloud.wake_count, WaveDetail {});
    else waveform(p, wx, wy, ww, wh, s.sample.overview, wave_sides(s), from, to, region_from, region_to, c, heads.wave.data(), heads.count,
                  detail);
    // A loop going round: for a moment a ghost stays at the place the head left (drawn last), so the jump reads as one.
    const float wrap = heard && (heard->flags & tap::Loop) ? heard->wrap : 0.0f;
    float loop_x = -1;
    if (page.kind == StageKind::Follow && end > start) { // follow A: the grid on the wave
        // The project's beats over the pad's region in amber (the bar's first brighter), as many as # Beats says or
        // its length at the tempo; the sample's own hits as dots above, each joined to the beat it is moved onto.
        double beat_frames = dsp::model_rate * 600.0 / std::max(1u, s.tempo);
        unsigned beats = pad.beats ? pad.beats : unsigned(std::max(1L, std::lround((end - start) / beat_frames)));
        beats = std::min(beats, max_pad_beats);
        unsigned per_bar = std::max(1u, s.project.bar_ticks(s.track().pattern) / std::max(1u, s.project.beat_ticks(s.track().pattern)));
        auto x_of = [&](double frame) { return wx + ww * float((frame / frames - from) / (to - from)); };
        float xs = x_of(start), xe = x_of(end);
        for (unsigned b = 0; b <= beats; ++b) {
            float bx = xs + (xe - xs) * float(b) / float(beats);
            p.fill(bx - 0.5f, wy, 1, wh, colour::amber.withAlpha(b % per_bar == 0 ? 0.85f : 0.4f));
        }
        for (unsigned n = 0; n < std::min<unsigned>(s.sample.hit_count, max_hits); ++n) {
            const auto& hit = s.sample.hits[n];
            if (hit.frame < start || hit.frame >= end) continue;
            float hx = x_of(hit.frame);
            unsigned onto = unsigned(std::lround(double(hit.frame - start) / double(end - start) * beats));
            float bx = xs + (xe - xs) * float(onto) / float(beats);
            juce::Path join;
            join.startNewSubPath(hx, wy - 5); join.lineTo(bx, wy + 3);
            p.g.setColour(c);
            p.g.strokePath(join, juce::PathStrokeType(1.0f));
            p.circle(hx, wy - 5, 2.6f, c);
        }
    }
    if (page.kind == StageKind::Trim) { // start, end and loop, each in the colour of its card (the flags over the wave)
        p.fill(sx, wy, 1.5f, wh, knob_shade(s.ui.track, 0));
        p.fill(ex - 1.5f, wy, 1.5f, wh, knob_shade(s.ui.track, 1));
        if (pad.loop && pad.quantum) { // Quantum: the stretch of the tail that is held, as a band
            if (pad.tail_held()) {
                loop_x = x_of(float(pad.tail.start) / frames);
                const float to_x = x_of(float(pad.tail.end) / frames);
                p.fill(loop_x, wy, std::max(2.0f, to_x - loop_x), wh, knob_shade(s.ui.track, 2).withAlpha(0.22f + 0.2f * float(wrap)));
                for (float d = wy; d < wy + wh; d += 6) p.fill(loop_x, d, 1.4f, 3, knob_shade(s.ui.track, 2));
            }
        } else if (!pad.loop_lock || pad.loop) { // the loop point: dashed
            loop_x = x_of(float(std::clamp(pad.loop_point(), start, end)) / frames);
            auto lc = pad.loop ? knob_shade(s.ui.track, 2) : knob_shade(s.ui.track, 2).withAlpha(0.5f);
            for (float d = wy; d < wy + wh; d += 6) p.fill(loop_x, d, 1.4f, 3, lc);
            if (wrap > 0) p.fill(loop_x - 3, wy, 7, wh, knob_shade(s.ui.track, 2).withAlpha(0.25f * wrap)); // lit as it goes round
        }
    }
    double length = (end - start) / double(dsp::model_rate);
    float ox = sx, ow = std::max(ex - sx, 8.0f);
    if (page.kind == StageKind::AmpEnv || page.kind == StageKind::FiltEnv) {
        bool amp = page.kind == StageKind::AmpEnv;
        bool gate = pad.play == PadPlay::Gate, from_end = !gate && !pad.decay_from_start;
        int a = amp ? pad.attack : pad.filter_attack, d = amp ? pad.decay : pad.filter_decay, rl = amp ? pad.release : pad.filter_release;
        // A one shot from the start falls to silence over its decay (issue 64): its sustain is Note On's.
        float sustain = amp && !gate ? 0.0f : (amp ? pad.sustain : pad.filter_sustain) / 100.0f;
        bool hold = amp && d >= 100;
        double decay = time_seconds(d) * (amp ? t.params[sampler::Decay] / 100.0 : 1.0);
        float soft = amp ? 1.0f - 0.6f * pad.velocity_sense / 100.0f : 1.0f; // K3: how much softer a soft hit plays
        draw_envelope(p, ox, wy, ow, wh, length, time_seconds(a) * 0.3, hold ? length : decay, hold ? 1.0f : sustain,
                      time_seconds(rl) * 0.5, from_end && !hold, s.ui.track, soft);
    }

    float cloud_x = -1;
    if (page.kind == StageKind::Cloud) { // POSITION the line (K1), SIZE the band round it (K2), Spread a paler band, Scan an arrow
        cloud_x = x_of(region_from + (region_to - region_from) * pad.cloud_position / 100.0f);
        float size = std::max(3.0f, ww / (to - from) * float(0.01 * std::pow(100.0, pad.cloud_size / 100.0) * dsp::model_rate / frames));
        float spread = size * (1 + 3 * pad.cloud_spread / 100.0f);
        auto shade = pad.cloud ? 1.0f : 0.5f;
        // While a cloud is heard its window travels with the grains (Scan); K1's line stays where K1 put it.
        float centre = cloud.centre >= 0 ? x_of(float(cloud.centre / frames)) : cloud_x;
        p.fill(centre - spread / 2, wy, spread, wh, knob_shade(s.ui.track, 1).withAlpha(0.08f * shade));
        p.fill(centre - size / 2, wy, size, wh, knob_shade(s.ui.track, 1).withAlpha(0.18f * shade));
        p.fill(cloud_x - 0.75f, wy, 1.5f, wh, knob_shade(s.ui.track, 0).withMultipliedAlpha(shade));
        if (cloud.view.count || cloud.view.voice) draw_grains(p, wx, wy, ww, wh, from, to, frames, cloud, knob_shade(s.ui.track, 1));
        else
            for (unsigned g = 0; g < 14; ++g) { // still: grains as dots inside the window, a picture of what it does
                float gx = centre + std::sin(g * 2.3f) * 0.45f * size, gy = wy + 6 + (wh - 12) * std::fmod(g * 0.37f + 0.11f, 1.0f);
                p.circle(gx, gy, 1.2f + 0.8f * std::fmod(g * 0.61f, 1.0f), knob_shade(s.ui.track, 1).withMultipliedAlpha(shade * (0.4f + 0.6f * std::fmod(g * 0.29f, 1.0f))));
            }
    }
    if (wrap > 0) p.fill(x_of(float(wrap_left(*heard)) / frames) - 0.75f, wy, 1.5f, wh, colour::text.withAlpha(0.55f * wrap));
    p.g.restoreState();
    draw_heads(p, wx, wy, ww, wh, from, to, heads.wave.data(), heads.count);
    if (page.kind == StageKind::Trim) { // the flags, in the cards' colours: no letters needed
        icon(p, Icon::Flag, sx - 2, wy - 14, 12, knob_shade(s.ui.track, 0), 1.5f);
        icon(p, Icon::Flag, ex - 2, wy - 14, 12, knob_shade(s.ui.track, 1), 1.5f);
        if (loop_x >= 0) icon(p, Icon::Flag, loop_x - 2, wy - 14, 12, knob_shade(s.ui.track, 2).withAlpha(pad.loop ? 1.0f : 0.5f), 1.5f);
    }
    if (page.kind == StageKind::Cloud && pad.cloud_scan > 0) { // Scan: the way the window travels
        juce::Path arrow;
        float ay = wy - 7, ax = cloud_x + 6, bx = ax + 8 + 18 * pad.cloud_scan / 100.0f;
        arrow.startNewSubPath(ax, ay); arrow.lineTo(bx, ay);
        arrow.startNewSubPath(bx - 4, ay - 3.5f); arrow.lineTo(bx, ay); arrow.lineTo(bx - 4, ay + 3.5f);
        p.g.setColour(knob_shade(s.ui.track, 0));
        p.g.strokePath(arrow, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    if (band) { // the filter's own band: what it does to each frequency, low to high
        float by = wy + wh + 4, bh = full_h - wh - 4;
        p.fill(wx, by, ww, bh, colour::panel, 2);
        struct Curve { float hz, q; unsigned shape, poles; bool on; };
        const Curve own {20.0f * std::exp2(pad.cutoff / 100.0f * 9.97f), 0.7f + pad.resonance * 0.06f,
                         pad.filter == PadFilter::Hpf2 || pad.filter == PadFilter::Hpf4 ? 2u : pad.filter == PadFilter::Bpf2 || pad.filter == PadFilter::Bpf4 ? 1u : 0u,
                         pad.filter == PadFilter::Lpf4 || pad.filter == PadFilter::Hpf4 || pad.filter == PadFilter::Bpf4 ? 4u : 2u, pad.filter != PadFilter::Off};
        // The one filter after every pad (2-pole), K1-K3 on the sampler pages' Kit filter, Shift + K1-K3 on Stage's FILTER.
        const Curve kit {20.0f * std::exp2(t.params[sampler::Filter] / 100.0f * 9.97f), 0.7f + t.params[sampler::Resonance] * 0.06f,
                         unsigned(t.params[sampler::FilterType]) % 3, 2, true};
        auto curve = [&](const Curve& f, bool dashed) {
            if (f.on) draw_filter_curve(p, wx, by, ww, bh, f.shape, f.poles, f.hz, f.q, dashed ? colour::sec : knob_shade(s.ui.track, 1),
                                        knob_shade(s.ui.track, 0), false, dashed);
            else if (!dashed) p.fill(wx, by + bh / 2, ww, 1, colour::dim);
        };
        // F4-B: Stage's FILTER on a kit draws both, the one the pots set bright (the pad's; Shift held, the kit's), the
        // other dashed.
        const bool both = page.kind == StageKind::Filter && s.ui.page == PageId::Stage && stage_kit_filter(s.ui, t);
        const bool kit_hand = page.kind == StageKind::KitFilter || (both && s.ui.shift);
        if (both) curve(kit_hand ? own : kit, true);
        curve(kit_hand ? kit : own, false);
    }
    if (play_band) { // K1 VOICES as heads (Mono one, Poly four), K2 MUTE GROUP as its pads in the bank, K3 OFFSET in a sixteenth
        const float by = wy + wh + 4, bh = full_h - wh - 4, gap = 4, cw = (ww - 2 * gap) / 3;
        for (unsigned k = 0; k < 3; ++k) p.fill(wx + float(k) * (cw + gap), by, cw, bh, colour::panel, 2);
        const auto shade = [&](unsigned k) { return knob_shade(s.ui.track, k); };
        { // VOICES: a head a voice, the newest bright
            const unsigned n = pad.mono ? 1 : 4;
            const float cx = wx + cw / 2, step = 9;
            for (unsigned v = 0; v < n; ++v) {
                const float hx = cx + (float(v) - float(n - 1) / 2) * step, top_y = by + 6 + float(n - 1 - v) * 3;
                const auto ink = v + 1 == n ? shade(0) : shade(0).withAlpha(0.45f);
                p.fill(hx - 1, top_y, 2, by + bh - 6 - top_y, ink, 1);
                p.circle(hx, top_y, 2.5f, ink);
            }
        }
        { // MUTE GROUP: the bank's pads as they sit, the group's lit, the pad in hand white; none: all dim
            const unsigned bank = (t.last_pad % sampler_pads) / 16, self = t.last_pad % sampler_pads;
            const float cell = std::floor((bh - 8 - 3 * 2) / 4);
            const float gw = 4 * cell + 3 * 2;
            const PadGrid mini {wx + cw + gap + (cw - gw) / 2, by + (bh - gw) / 2, cell, cell, 2, 2};
            for (unsigned k = 0; k < 16; ++k) {
                const unsigned n = bank * 16 + k;
                const auto& other = t.pads[n];
                const bool in_group = pad.group && other.group == pad.group;
                const PadCell at = mini.at(k);
                p.fill(at.x, at.y, cell, cell, n == self ? colour::text : in_group ? shade(1) : colour::line, 1.5f);
            }
        }
        { // OFFSET: the sixteenth after the hit, quarters ticked, where the start waits
            const float ox = wx + 2 * (cw + gap) + 8, ow = cw - 16, oy = by + bh / 2;
            p.fill(ox, oy - 0.5f, ow, 1, colour::line);
            for (int q = 0; q <= 4; ++q) p.fill(ox + ow * float(q) / 4 - 0.5f, oy - (q % 4 ? 3.0f : 6.0f), 1, q % 4 ? 6.0f : 12.0f, colour::dim);
            const float at = ox + ow * float(pad.offset) / 100.0f;
            p.fill(ox, oy - 1, at - ox, 2, shade(2), 1);
            p.fill(at - 1, oy - 9, 2, 18, shade(2), 1);
        }
    }
    if (page.kind == StageKind::Tune && !tuner) { // a pitch ruler under the wave: two octaves each way, the pad's pitch marked (K1)
        float ry = wy + wh - 8, cx = wx + ww / 2, per = ww / 50;
        p.fill(wx, ry - 6, ww, 14, colour::bg.withAlpha(0.85f));
        p.fill(wx, ry, ww, 1, colour::line);
        for (int st = -24; st <= 24; ++st) {
            float tx = cx + st * per, th = st % 12 == 0 ? 7.0f : 3.0f;
            p.fill(tx - 0.5f, ry - th / 2, 1, th, st == 0 ? colour::sec : colour::dim);
        }
        float at = cx + (pad.pitch + pad.fine / 100.0f) * per;
        juce::Path mark;
        mark.addTriangle(at - 4.5f, ry - 7, at + 4.5f, ry - 7, at, ry);
        p.g.setColour(knob_shade(s.ui.track, 0)); p.g.fillPath(mark);
    }
    if (tuner) { // the note a hit plays, a needle over -50 .. +50 cents, and the cents: amber off, green within 3
        const float ty = wy + wh + 4, th = full_h - wh - 4;
        p.fill(wx, ty, ww, th, colour::panel, 2);
        const auto tuning = pad_tuning(s.project.samples[pad.sample % sample_slots], pad);
        const bool on = tuning.known && !warped_by_pitch(s);
        const bool in = on && std::abs(tuning.cents) <= 3;
        const juce::Colour mark = in ? colour::play : colour::amber;
        const float sx0 = wx + 40, sw = ww - 40 - 56, mid = sx0 + sw / 2, cy = ty + th / 2;
        const juce::String note = on ? juce::String(note_letter(unsigned(tuning.pitch_class))) : juce::String("-");
        p.text(note, wx + 8, ty, 30, th, plain(on ? colour::text : colour::dim, type::list, Weight::SemiBold), juce::Justification::centredLeft);
        if (on) {
            const float per = sw / 100;
            p.fill(mid - 5 * per, ty + 3, 10 * per, th - 6, colour::play.withAlpha(0.18f));
            p.fill(sx0, cy - 0.5f, sw, 1, colour::line);
            for (int ct = -50; ct <= 50; ct += 10) {
                const float tick = ct ? 7.0f : th - 6;
                p.fill(sx0 + (ct + 50) * per - 0.5f, cy - tick / 2, 1, tick, ct ? colour::dim : colour::sec);
            }
            p.fill(mid + tuning.cents * per - 1, ty + 2, 2, th - 4, mark, 1);
        }
        const juce::String cents = !tuning.known ? juce::String("No note") : !on ? juce::String("Warp")
                                 : (tuning.cents > 0 ? "+" : tuning.cents < 0 ? juce::String::fromUTF8("\xe2\x88\x92") : "") + juce::String(std::abs(tuning.cents)) + " ct";
        p.text(cents, wx + ww - 60, ty, 54, th, plain(on ? mark : colour::mid, type::small, Weight::SemiBold), juce::Justification::centredRight);
    }
    modes();
    // The cards carry the values; the row says only what they cannot: on Trim the file's length (dim; the length kept
    // too while Shift's zoom row hides START and END, as it is END less START), on Cloud where the grains come from.
    juce::String middle;
    const bool kept_shown = s.ui.shift || stock_sample_mode();
    auto right_pair = [&](const juce::String& lead, const juce::String& rest) {
        auto a_style = plain(colour::text, type::small, Weight::SemiBold), b_style = plain(colour::dim, type::small, Weight::SemiBold);
        float bw = p.width(rest, b_style), aw = p.width(lead, a_style), rx = px + pw;
        p.text(rest, rx - bw, bottom - 16, bw + 1, 14, b_style);
        p.text(lead, rx - bw - 8 - aw, bottom - 16, aw + 1, 14, a_style);
    };
    // While it plays, the middle label in two parts: what is happening in the text colour, the rest in mid.
    auto two_part = [&](const juce::String& lead_text, const juce::String& rest_text) {
        axis(p, bottom - 16, "", "", seconds(uint32_t((to - from) * frames)));
        auto lead = caps_text(colour::text), rest = caps_text(colour::mid);
        float a = p.width(lead_text, lead), b = p.width(rest_text, rest), x0 = px + (pw - a - b) / 2;
        p.text(lead_text, x0, bottom - 16, a + 1, 14, lead);
        p.text(rest_text, x0 + a, bottom - 16, b + 1, 14, rest);
    };
    if (page.kind == StageKind::Trim && heard) { // the time heard, of the time kept; going round, which pass
        double into = heard->reverse() ? double(end) - heard->at : heard->at - double(start);
        if (heard->slot != pad.sample) into = double(head_through(*heard)) * double(end - start); // another layer's voice: as far through as it is
        juce::String now = seconds(uint32_t(std::clamp(into, 0.0, double(end - start))));
        if ((heard->flags & tap::Loop) && heard->pass) two_part("PASS " + juce::String(heard->pass + 1), dot + now);
        else two_part(now, kept_shown ? " OF " + seconds(end - start) : juce::String());
        return;
    }
    if (page.kind == StageKind::Cloud) { // where the grains come from (or are now), at the line; the file's length dim
        double at = cloud.centre >= 0 && cloud.view.sounding() ? cloud.centre : double(start) + (end - start) * pad.cloud_position / 100.0;
        juce::String place = seconds(uint32_t(at)), whole = seconds(zoomed ? end - start : uint32_t((to - from) * frames));
        auto a_style = plain(colour::text, type::small, Weight::SemiBold), b_style = plain(colour::dim, type::small, Weight::SemiBold);
        float aw = p.width(place, a_style), bw = p.width(whole, b_style);
        float lx = std::clamp(cloud_x - aw / 2, px + 70, px + pw - bw - 10 - aw);
        p.text(place, lx, bottom - 16, aw + 1, 14, a_style);
        p.text(whole, px + pw - bw, bottom - 16, bw + 1, 14, b_style);
        return;
    }
    if (page.kind == StageKind::Trim) { right_pair(kept_shown ? seconds(end - start) : juce::String(), seconds(frames)); return; }
    if (page.kind == StageKind::Play && heads.sounding) { // how many voices sound
        two_part(juce::String(heads.sounding), heads.sounding == 1 ? " VOICE" : " VOICES");
        return;
    }
    axis(p, bottom - 16, "", middle, seconds(zoomed ? end - start : uint32_t((to - from) * frames)));
}

// DEVICE (MIDI; round 2, midi-track A): the route, alive (common.cpp's midi_route(), Edit's DEVICE alike).
void route_picture(Paint& p, const Snapshot& s) { midi_route(p, s, px, top + 4, pw, bottom - top - 8); }

// PROGRAM (MIDI): where the program sent sits among the 128, sixteen a row (K3's card says its number, K1 and K2
// the bank's). Off: none lit.
void program_picture(Paint& p, const Snapshot& s) {
    const int program = s.track().params[midi_track::Program]; // 1-128, 0 Off
    constexpr float gap = 2, cw = (pw - 15 * gap) / 16, ch = 13, gy = top + (bottom - top - 8 * ch - 7 * gap) / 2;
    const auto c = colour_of(s);
    for (int n = 0; n < 128; ++n) {
        const float x = px + float(n % 16) * (cw + gap), y = gy + float(n / 16) * (ch + gap);
        p.fill(x, y, cw, ch, n + 1 == program ? c : n % 8 == 0 ? colour::raised : colour::panel, 2); // every eighth a shade up: counting
    }
}

// CC (MIDI): each controller over its card, its General MIDI name and its level as a fader's (the cards say the
// numbers).
void cc_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    using namespace midi_track;
    constexpr float gap = 4, cw = (pw - 2 * gap) / 3, ft = top + 26, fh = bottom - 8 - ft;
    for (unsigned n = 0; n < 3; ++n) {
        const int number = t.params[size_t(CcNumber1 + int(n))], value = t.params[size_t(Cc1 + int(n))];
        const char* name = cc_name(unsigned(number));
        const juce::String title = name ? juce::String(name) : juce::String("Controller");
        const float x = px + float(n) * (cw + gap);
        const auto shade = knob_shade(s.ui.track, n);
        p.text(title, x + 2, top + 6, cw - 4, 16, p.fit(title, plain(colour::sec, type::body, Weight::Medium), cw - 4, type::floor));
        p.fill(x, ft, cw, fh, colour::panel, 4);
        const float lh = fh * float(std::clamp(value, 0, 127)) / 127.0f;
        if (lh > 0) p.fill(x, ft + fh - lh, cw, lh, shade.withAlpha(0.35f), 4);
        p.fill(x, ft + fh - lh - 1, cw, 2, shade, 1);
    }
}

// An empty track: what it can become, as a carousel in two steps (shell/new_track.h): the track types in the MPC's
// order, then the sources of the type opened. The wheel moves along it, Push opens or makes the card in the middle.
// Freeze plan F3, an audio track's pattern in hand. Its bars across the picture (numbered over a frame), and in it
// the take as long as it plays at the tempo now: CLIP and FADES draw it, its fades over it; INPUT draws what Seq Record
// + Play will do (glyphs on an empty pattern; armed, a dashed red frame; recording, the take so far in red over the old
// one), then the input's level, left over right.
constexpr float take_x = px + 6, take_w = pw - 12, take_y = top + 22;
void take_frame(Paint& p, const Snapshot& s, float h) {
    const unsigned bar = std::max(1u, s.project.bar_ticks(s.track().pattern)), bars = std::max(1u, (s.pattern.length + bar - 1) / bar);
    p.fill(take_x, take_y, take_w, h, colour::panel, 3);
    const unsigned every = bars <= 8 ? 1 : bars <= 16 ? 2 : 4;
    for (unsigned b = 0; b < bars; ++b) {
        float bx = take_x + take_w * float(b * bar) / s.pattern.length;
        if (b) p.fill(bx, take_y, 1, h, colour::line);
        if (b % every == 0) p.text(juce::String(b + 1), bx + 3, take_y - 16, 30, 14, plain(colour::mid, type::small, Weight::SemiBold));
    }
}
// The take's width in the pattern's frame: its frames at the tempo playing now, no wider than the pattern.
float take_span(const Snapshot& s, const AudioRegion& r) {
    const float ticks = float(frames_to_ticks(r.frames, r.warp ? r.tempo : s.tempo)); // warped, it keeps its bars
    return std::min(take_w, take_w * ticks / std::max<uint32_t>(s.pattern.length, 1));
}
void glyph_hint(Paint& p, float cy, const juce::String& words, bool armed) {
    float x = zone::width / 2.0f;
    if (!armed) {
        p.circle(x - 30, cy, 6, colour::rec);
        p.text("+", x - 22, cy - 9, 18, 18, plain(colour::mid, type::body, Weight::SemiBold), juce::Justification::centred);
        icon(p, Icon::Play, x - 2, cy - 7, 14, colour::text, 1.6f);
    } else {
        icon(p, Icon::Play, x - 7, cy - 7, 14, colour::text, 1.6f);
    }
    p.text(words, 0, cy + 12, zone::width, 14, caps_text(armed ? colour::rec : colour::sec), juce::Justification::centred);
}
// An audio pattern with no take: what Seq Record and Play do to it, one pass or bar by bar (D13-B).
juce::String records_hint(const Snapshot& s) {
    return "RECORDS " + juce::String(pattern_name(s.track().pattern)) + (audio_take_free(s) ? " BAR BY BAR" : " ONCE");
}
void region_picture(Paint& p, const Snapshot& s, const StagePage& page) {
    const auto& r = s.pattern.audio;
    auto c = colour_of(s);
    const float h = 92;
    take_frame(p, s, h);
    if (!r.used()) { glyph_hint(p, take_y + h / 2 - 8, records_hint(s), false); return; }
    const float w = take_span(s, r);
    region_wave(p, s, r, take_x + 2, take_y + 2, w - 4, h - 4, c);
    if (page.kind == StageKind::Fades || page.kind == StageKind::Clip) {
        p.g.setColour(colour::text);
        if (r.fade_in) { float fw = w * float(r.fade_in) / r.frames; p.g.drawLine(take_x, take_y + h - 2, take_x + fw, take_y + 2, 1.4f); }
        if (r.fade_out) { float fw = w * float(r.fade_out) / r.frames; p.g.drawLine(take_x + w - fw, take_y + 2, take_x + w, take_y + h - 2, 1.4f); }
    }
    if (r.reverse) icon(p, Icon::Reverse, take_x + w - 16, take_y + 3, 12, colour::text, 1.4f);
    if (s.playing && s.has_notes[s.ui.track % track_count]) { // where the pattern plays
        float at = take_x + take_w * float(s.position % std::max<uint32_t>(s.pattern.length, 1)) / std::max<uint32_t>(s.pattern.length, 1);
        p.fill(at, take_y - 2, 1, h + 4, colour::text);
    }
    // Under it, which take: the header's pattern pill counts the bars (unless it says FREE: then here), K1 WARP and
    // K2 BPM say whether and at what tempo it keeps time.
    const unsigned bar = std::max(1u, s.project.bar_ticks(s.track().pattern)), bars = std::max(1u, (s.pattern.length + bar - 1) / bar);
    juce::String what = (audio_take_free(s) ? juce::String(bars) + (bars == 1 ? " BAR" : " BARS") + juce::String::fromUTF8(" \xc2\xb7 ") : juce::String())
                      + "TAKE " + juce::String(r.take);
    if (page.kind == StageKind::Warp) { // its beats at its BPM
        const unsigned beat = std::max(1u, s.project.beat_ticks(s.track().pattern)), ticks = unsigned(frames_to_ticks(r.frames, r.warp ? r.tempo : s.tempo));
        const float w = take_span(s, r);
        if (ticks / beat <= 128)
            for (unsigned b = 0; b * beat <= ticks; ++b) {
                const bool line = (b * beat) % bar == 0;
                p.fill(take_x + w * float(b * beat) / std::max(1u, ticks), take_y + h - (line ? 9 : 5), 1, line ? 9 : 5, line ? colour::mid : colour::line);
            }
    }
    auto style = plain(colour::mid, type::small, Weight::SemiBold);
    float ww = p.width(what, style);
    p.text(what, px + pw - ww - 4, take_y + h + 6, ww + 1, 14, style);
}
void input_picture(Paint& p, const Snapshot& s) {
    const unsigned t = s.ui.track % track_count;
    const auto& r = s.pattern.audio;
    auto c = colour_of(s);
    const bool armed = s.ui.audio_rec_track == int(t) || (s.ui.rec_armed && !s.ui.recording);
    const bool running = s.ui.audio_rec_track == int(t) && s.ui.audio_rec_running;
    const float h = 72;
    take_frame(p, s, h);
    const uint32_t length = std::max<uint32_t>(s.pattern.length, 1);
    const float at = s.playing ? take_w * float(s.position % length) / length : 0;
    if (running) { // the old take dim, the new one so far in red over it
        if (r.used()) region_wave(p, s, r, take_x + 2, take_y + 2, take_span(s, r) - 4, h - 4, c.withAlpha(0.35f));
        p.fill(take_x, take_y, at, h, colour::panel, 3);
        const float level = std::clamp((20 * std::log10(std::max(1e-5f, std::max(s.take.left, s.take.right))) + 60) / 60, 0.05f, 1.0f);
        for (float x = take_x + 2; x < take_x + at - 1; x += 2.4f) {
            float wobble = 0.55f + 0.45f * std::sin(x * 0.7f) * std::sin(x * 0.13f + 1);
            float half = std::max(0.5f, level * wobble * (h / 2 - 2));
            p.fill(x, take_y + h / 2 - half, 1.5f, half * 2, colour::rec);
        }
        p.fill(take_x + at, take_y - 2, 1.5f, h + 4, colour::rec);
    } else if (armed) {
        if (r.used()) region_wave(p, s, r, take_x + 2, take_y + 2, take_span(s, r) - 4, h - 4, c.withAlpha(0.35f));
        juce::Path frame;
        frame.addRoundedRectangle(take_x + 0.5f, take_y + 0.5f, take_w - 1, h - 1, 3);
        juce::Path dashed;
        const float dashes[] {4, 4};
        juce::PathStrokeType(1.0f).createDashedStroke(dashed, frame, dashes, 2);
        p.g.setColour(colour::rec); p.g.fillPath(dashed);
        glyph_hint(p, take_y + h / 2 - 8, "PLAY RECORDS", true);
    } else if (r.used()) {
        region_wave(p, s, r, take_x + 2, take_y + 2, take_span(s, r) - 4, h - 4, c);
    } else {
        glyph_hint(p, take_y + h / 2 - 8, records_hint(s), false);
    }
    // The input's level, left over right; recording, which bar of how many.
    const float my = take_y + h + 10;
    auto fraction = [](float level) { return level > 0 ? std::clamp((20 * std::log10(level) + 96) / 96, 0.0f, 1.0f) : 0.0f; };
    for (int side = 0; side < 2; ++side) {
        float level = fraction(side ? s.take.right : s.take.left), sy = my + side * 4.5f;
        p.fill(px, sy, pw, 3, colour::line, 1.5f);
        if (level > 0) p.fill(px, sy, pw * level, 3, c, 1.5f);
    }
    if (running) { // a Free take counts its bars without an end (D13-B)
        const unsigned bar = std::max(1u, s.project.bar_ticks(s.track().pattern)), bars = std::max(1u, (length + bar - 1) / bar);
        juce::String where = "BAR " + juce::String(std::min(bars, s.position % length / bar + 1));
        if (!s.ui.free_growing) where += " OF " + juce::String(bars);
        auto style = plain(colour::rec, type::small, Weight::Bold);
        float ww = p.width(where, style);
        p.text(where, px + pw - ww, my + 12, ww + 1, 14, style);
    }
}

void new_track_picture(Paint& p, const Snapshot& s) {
    p.fill(0, zone::picture_y, zone::width, zone::height - zone::picture_y, colour::bg); // the knob strip too: no pots here
    juce::String channel = juce::String::fromUTF8("MIDI \xc2\xb7 CH ") + juce::String(std::clamp<int>(s.ui.new_channel, 1, 16));
    std::vector<CarouselCard> cards;
    if (!s.ui.new_sources) {
        cards = {{Icon::Pads, "", "Drum", "PADS"}, {Icon::Keyboard, "", "Keygroup", "INSTRUMENT"}, {Icon::Plug, "", "Plugin", "VST CLAP LV2"},
                 {Icon::Din, "", "MIDI", juce::String::fromUTF8("OUT \xc2\xb7 USB")}, {Icon::Wav, "", "Audio", "RECORDING"}};
    } else {
        auto list = type_sources(NewType(s.ui.new_type % new_type_count));
        for (unsigned n = 0; n < list.count; ++n) switch (list.items[n]) {
            case NewChoice::Samples: cards.push_back({Icon::Folder, "DRUM", "Card", "SAMPLES"}); break;
            case NewChoice::Kit: cards.push_back({Icon::Pads, "DRUM", "Empty", "NO SAMPLES"}); break;
            case NewChoice::Record: cards.push_back({Icon::Mic, "DRUM", "Input", "RECORD"}); break;
            case NewChoice::MidiOut: cards.push_back({Icon::Din, "MIDI", "Out jack", channel}); break;
            case NewChoice::MidiUsb: cards.push_back({Icon::Din, "MIDI", "USB-C", channel}); break;
            case NewChoice::MidiAllUsb: cards.push_back({Icon::Din, "MIDI", "All USB", channel}); break;
            default: break;
        }
    }
    carousel(p, cards, new_pick_shown(s.ui, s.now), colour_of(s), zone::picture_y + 8, zone::height - zone::picture_y - 12);
}

void bars_picture(Paint& p, const Snapshot& s, const StagePage& page, bool shift_row, float y0 = top) {
    std::vector<Row> list;
    const auto& ids = shift_row ? page.shift : page.params;
    for (unsigned n = 0; n < 3; ++n) if (ids[n] >= 0) list.push_back(param_row(s, ids[n], n, !shift_row));
    if (list.empty()) return;
    rows(p, {}, list, 96, y0, bottom);
    if (shift_row) icon(p, Icon::Shift, px, y0 + 6, 12, colour::mid, 1.4f); // the rows Shift + K1-K3 turn
}

// COLOUR (a kit): the bank as its pads sit, each filled with the colour it lights in, the last pad ringed. K1 and the
// wheel colour the last pad; a hit picks another, Minus / Plus another bank.
void colours_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const unsigned bank = t.bank % sampler_banks;
    constexpr float gap = 4, y0 = top + 4, w = (pw - 3 * gap) / 4, h = (bottom - top - 8 - 3 * gap) / 4;
    constexpr PadGrid grid {px, y0, w, h, gap, gap};
    for (unsigned n = 0; n < 16; ++n) {
        const unsigned kit = bank * 16 + n;
        const PadCell at = grid.at(n);
        const float x = at.x, y = at.y;
        const bool used = t.pads[kit].used();
        const auto fill = used ? pad_colour(s, kit) : colour::surf;
        p.fill(x, y, w, h, fill, 3);
        if (kit == t.last_pad) p.ring(x - 2, y - 2, w + 4, h + 4, colour::text, 5, 2);
        char label[4]; pad_label(kit, label);
        auto name = used ? pad_name(s, kit) : juce::String(label);
        auto style = plain(used ? ink_on(fill) : colour::dim, type::small, Weight::SemiBold);
        cell_name(p, name, x + 5, y + h - 2, w - 10, style);
    }
}

// Freeze plan F2c: Stage of a frozen track (its sound pages; MIX and SENDS stay live): the print of the pattern
// playing, bar by bar with the playhead, over FREEZE and PADS PLAY LIVE and what the print holds. A deep freeze
// (F2d): DEEP FREEZE and PADS OFF, or THAWING while its plug-ins load again.
bool frozen_view(const Snapshot& s, const StagePage& page) {
    const auto& f = s.freeze[s.ui.track % track_count];
    return f.frozen() && s.track().used() && page.picture != StagePicture::Mix && page.picture != StagePicture::Sends
        && page.picture != StagePicture::Colours; // a pad's colour is not in the print
}

void frozen_picture(Paint& p, const Snapshot& s) {
    const unsigned t = s.ui.track % track_count;
    const auto& f = s.freeze[t];
    const auto c = colour_of(s);
    unsigned live = (s.playing ? s.playing_patterns[t] : s.track().pattern) % pattern_count;
    const auto& sketch = s.sketches[t][live];
    const bool printed = f.plays(live) && s.print_peaks_known && (!s.playing || ((s.printing_tracks >> t) & 1)); // stopped: what will play
    const float x = 12, w = zone::width - 24, y = top + 16, h = 74;
    unsigned bar = std::max(1u, s.project.bar_ticks(live)), bars = std::max(1u, unsigned((sketch.length + bar - 1) / bar));
    unsigned every = bars <= 8 ? 1 : bars <= 16 ? 2 : bars <= 32 ? 4 : 8; // bar numbers a label's room apart
    p.fill(x, y, w, h, colour::quiet, 4);
    for (unsigned k = 0; k < bars; ++k) {
        float bx = x + w * float(k) / float(bars);
        if (k) p.fill(bx, y, 0.6f, h, colour::line);
        if (k % every == 0) p.text(juce::String(k + 1), bx + 3, top + 2, 24, 12, plain(colour::mid, type::small, Weight::SemiBold));
    }
    if (printed) {
        float cw = w / float(print_peak_columns), mid = y + h / 2;
        for (unsigned n = 0; n < print_peak_columns; ++n) {
            float level = std::sqrt(s.print_peaks[n] / 255.0f); // as loud ones are heard: soft tails still show
            float bh = std::max(1.0f, level * (h - 6));
            p.fill(x + n * cw + 0.4f, mid - bh / 2, std::max(1.0f, cw - 0.8f), bh, c.withAlpha(0.92f), 0.5f);
        }
    } else { // that pattern plays live (not frozen, or its print not ready yet)
        bool waiting = f.plays(live) && s.print.busy && s.print.track == t;
        p.text(waiting ? "PRINTING" : "LIVE", x, y, w, h, caps_text(waiting ? colour::ice : colour::mid), juce::Justification::centred);
    }
    if (s.playing && s.positions[t] >= 0 && sketch.length) { // the playhead
        float at = x + w * float(uint32_t(s.positions[t]) % sketch.length) / float(sketch.length);
        p.fill(at, y - 2, 1.2f, h + 4, colour::text);
    }
    // FREEZE and what still plays live, then what the print holds.
    auto ice = caps_text(colour::ice), mid = caps_text(colour::mid);
    const bool deep = f.state == FreezeState::Deep, thawing = (s.thawing >> t) & 1;
    juce::String freeze = deep ? "DEEP FREEZE" : "FREEZE", pads = thawing ? "THAWING" : deep ? "PADS OFF" : "PADS PLAY LIVE";
    if (thawing) mid = caps_text(colour::ice);
    float fw = p.width(freeze, ice), gw = p.width(pads, mid), lx = (zone::width - (14 + fw + 14 + gw)) / 2, ly = y + h + 8;
    icon(p, deep ? Icon::DeepSnow : Icon::Snow, lx, ly + 1, 11, colour::ice, 1.5f);
    p.text(freeze, lx + 14, ly, fw + 2, 13, ice);
    p.text(pads, lx + 14 + fw + 14, ly, gw + 2, 13, mid);
    juce::String held = juce::String(f.tap == PrintTap::PreFx ? "PRE FX" : "POST FX") + dot
                      + (f.tail == PrintTail::Ring ? "RING" : f.tail == PrintTail::Cut ? "CUT" : "LOOP") + dot + juce::String(bars) + (bars == 1 ? " BAR" : " BARS");
    p.text(held, px, ly + 17, pw, 13, mid, juce::Justification::centredTop);
}

bool plugin_has_presets(const Snapshot& s);

ui::SoftKeys stage_keys(const Snapshot& s) {
    const auto& t = s.track();
    const auto& g = stage_table(t.engine);
    const bool instrument = instrument_pad(s);
    const StageSkip skip = skip_of(s);
    auto at = stage_at(s.ui, t, skip);
    std::array<juce::String, 3> labels;
    SoftKeys keys {labels, int(at.group), colour_of(s)};
    for (unsigned n = 0; n < 3; ++n) {
        if (!stage_has(g, n)) continue; // no pages: a blank key
        unsigned sub = n == at.group ? at.sub : 0;
        while (n != at.group && sub + 1 < stage_count(g, n) && stage_skips(g, n, sub, skip)) ++sub; // its first page shown (B3: FX, MIX passed over)
        keys.labels[n] = stage_page_at(t, n, sub).key;
        if (stage_page_at(t, n, sub).kind == StageKind::PluginSound && !plugin_has_presets(s)) keys.labels[n] = "PLUG-IN"; // its face
        if (stage_page_at(t, n, sub).kind == StageKind::Trim && instrument) keys.labels[n] = "ZONES"; // round 3 "instrument C"
        if (stage_opens_edit(t, n)) keys.glyphs[n] = Icon::ArrowRight; // EDIT: a page of its own
        const unsigned shown = stage_shown(g, n, skip); // an instrument pad's B1: no LAYERS, three dots
        keys.dots[n] = uint8_t(shown > 1 ? shown : 0);
        keys.dot_at[n] = uint8_t(n == at.group ? stage_shown_at(g, n, sub, skip) : no_dot);
    }
    return keys;
}

// Whether the track's plug-in is open and has presets (Stage B1's first page is PRESETS, else its face).
bool plugin_ready(const Snapshot& s) {
    const auto& panel = s.ui.plugin_panel;
    return panel.entry == s.track().plugin && panel.status == PluginStatus::Ready;
}
bool plugin_has_presets(const Snapshot& s) { return plugin_ready(s) && s.ui.plugin_panel.programs > 0; } // B1's name: PRESETS
// Shift on the plug-in's B1 pages: B1 another plug-in from the card, B2 its presets, B3 TRANSPORT (it hears Play and
// Stop: its LED).
ui::SoftKeys plugin_shift_keys(const Snapshot& s) {
    const auto& t = s.track();
    const bool chosen = t.plugin < max_plugins;
    ui::SoftKeys keys {{"PLUG-INS", plugin_has_presets(s) ? "PRESETS" : "", chosen ? "TRANSPORT" : ""}, -1, colour_of(s)};
    keys.glyphs[0] = Icon::ArrowRight; // PLUG-INS and PRESETS are pages of their own
    if (keys.labels[1].isNotEmpty()) keys.glyphs[1] = Icon::ArrowRight;
    if (chosen) { keys.toggles = 4; keys.lit = s.project.plugins[t.plugin].transport ? 4 : 0; }
    return keys;
}
bool plugin_presets(const Snapshot& s) { return plugin_has_presets(s) && !s.presets.list.empty(); }          // and the list to show
// PRESETS: the preset in view, while turning the one under the cursor, else the one it plays (-1: none yet).
int plugin_preset_at(const Snapshot& s) {
    const auto& list = s.presets.list;
    if (s.ui.preset_due && s.ui.presets_entry == s.track().plugin) return std::min<int>(s.ui.presets_cursor, int(list.size()) - 1);
    for (size_t n = 0; n < list.size(); ++n) if (list[n].index == s.presets.current) return int(n);
    return -1;
}

// PRESETS (hubs plan, PL-a): the preset's name at poster size, the plug-in under it, the presets before and after
// it small in the corners, as PRESET's sound poster. Without presets the plug-in's face: its name, its format and the
// share of each block it takes. While it opens, or when it failed, the plug-in view says so (pages/plugin_view.cpp).
void plugin_sound_picture(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const auto& panel = s.ui.plugin_panel;
    if (!plugin_ready(s)) { draw_plugin_view(p, s, t.plugin, top); return; }
    auto poster_at = [&](const juce::String& name, juce::Colour colour) {
        auto poster = p.fit(name, plain(colour, type::hero, Weight::SemiBold), pw - 12, type::title);
        p.text(name, px + 4, top + 14, pw - 12, 36, poster);
    };
    juce::String format = juce::String::fromUTF8(panel.format);
    if (!plugin_presets(s)) {
        poster_at(plugin_name(s, t.plugin), colour::text);
        p.text(format, px + 6, top + 54, pw - 12, 16, plain(colour::sec, type::body));
        float load = panel.load / 1000.0f, bar = 80;
        p.fill(px + 6, top + 80, bar, 3, colour::line, 1.5f);
        p.fill(px + 6, top + 80, bar * std::clamp(load, 0.0f, 1.0f), 3, load_colour(load), 1.5f);
        p.text(juce::String(panel.load / 10) + " %", px + 14 + bar, top + 74, 60, 14, plain(colour::mid, type::small));
        return;
    }
    const auto& list = s.presets.list;
    int at = plugin_preset_at(s);
    auto name_of = [&](int n) { return juce::String::fromUTF8(list[size_t(n)].name.c_str()); };
    if (at < 0) poster_at("No preset yet", colour::sec);
    else poster_at(name_of(at), s.ui.preset_due ? colour::amber : colour::text);
    juce::String sub = plugin_name(s, t.plugin) + (format.isNotEmpty() ? dot + format : juce::String());
    p.text(sub, px + 6, top + 54, pw - 12, 16, p.fit(sub, plain(colour::sec, type::body), pw - 12, type::floor));
    auto side = plain(colour::mid, type::body);
    if (at > 0) {
        icon(p, Icon::ChevronLeft, px, bottom - 16, 10, colour::dim, 1.6f);
        p.text(name_of(at - 1), px + 13, bottom - 19, pw / 2 - 20, 16, p.fit(name_of(at - 1), side, pw / 2 - 20, type::floor));
    }
    if (at + 1 < int(list.size())) {
        icon(p, Icon::ChevronRight, px + pw - 10, bottom - 16, 10, colour::dim, 1.6f);
        p.text(name_of(at + 1), px + pw / 2, bottom - 19, pw / 2 - 13, 16, p.fit(name_of(at + 1), side, pw / 2 - 20, type::floor),
               juce::Justification::centredRight);
    }
}

// A page that is a thing on or off (FOLLOW and CLOUD on a kit, ARP, CHORD, MIDI FX) says it with an LED after its key's label,
// lit while on (SoftKeys::toggles), and no header pill. The stock profile keeps the stock app's pills.
bool stock_pills(StageKind kind) { return kind == StageKind::Arp || kind == StageKind::Chord ? stock_controls() : stock_sample_mode(); }
void page_led(ui::SoftKeys& keys, const Snapshot& s, StageKind kind) {
    if (keys.active < 0 || keys.active > 2 || stock_pills(kind)) return;
    const auto& t = s.track();
    int on = -1;
    if (kind == StageKind::Follow) on = t.params[sampler::Follow] != 0;
    else if (kind == StageKind::Cloud) on = t.pads[t.last_pad % sampler_pads].cloud ? 1 : 0;
    else if (kind == StageKind::Arp) on = t.arp ? 1 : 0;
    else if (kind == StageKind::Chord) on = t.chord ? 1 : 0;
    else if (kind == StageKind::NoteFx) on = note_fx_lit(t) ? 1 : 0; // an effect that does something is on
    if (on < 0) return;
    const auto bit = uint8_t(1u << unsigned(keys.active));
    keys.toggles |= bit;
    if (on) keys.lit |= bit;
    keys.leds[size_t(keys.active)] = keys.accent;
}

// The stock profile's: the last pad's Cloud on or off, as an LED in the header (its K3 on Shift turns it).
HeaderItem cloud_pill(const Snapshot& s) {
    bool on = s.track().pads[s.track().last_pad % sampler_pads].cloud;
    return pill(on ? Icon::Rec : Icon::Ring, "CLOUD", on ? colour_of(s) : colour::mid);
}
// The stock profile's Follow (round 2, follow A): on or off as an LED in the header, as Cloud's.
HeaderItem follow_pill(const Snapshot& s) {
    bool on = s.track().params[sampler::Follow];
    return pill(on ? Icon::Rec : Icon::Ring, "FOLLOW", on ? colour_of(s) : colour::mid);
}

// A keygroup named after its sound already says it in its tag: no pill to say it again.
bool kit_pill_shown(const Snapshot& s) {
    const auto& t = s.track();
    if (t.engine != EngineKind::Keygroup) return true;
    auto name = pad_name(s, t.last_pad % sampler_pads);
    return name.isNotEmpty() && !name.equalsIgnoreCase(juce::String(t.name).trim());
}

// The kit header pill, Stage's and the sample pages' alike: the pad and its sample.
HeaderItem kit_pill(const Snapshot& s) {
    const auto& t = s.track();
    char label[4];
    pad_label(t.last_pad, label);
    auto name = pad_name(s, t.last_pad % sampler_pads);
    if (t.engine == EngineKind::Keygroup) return pill(name.isNotEmpty() ? name_case(name) : juce::String("EMPTY"), colour_of(s)); // one sound: no pad to name
    return pill(juce::String(label) + (name.isNotEmpty() ? dot + name_case(name) : dot + "EMPTY"), colour_of(s));
}

// The page's Shift row, as soft() answers; none: the page has no Shift jobs on B1-B3.
std::optional<SoftKeys> stage_shift_keys(const Snapshot& s, const StagePage& page, bool frozen) {
    const auto& t = s.track();
    if (!t.used()) return {}; // what it becomes: BACK or CANCEL alone
    const auto c = colour_of(s);
    std::optional<SoftKeys> keys;
    if (frozen) { // freeze plan F2d: B3 DEEP FREEZE, the plug-ins let go; nothing on a track that is deep already
        const bool deep = s.freeze[s.ui.track % track_count].state == FreezeState::Deep;
        keys = SoftKeys {{"", "", deep ? "" : "DEEP FREEZE"}, -1, c};
        if (!deep) { keys->glyphs[2] = Icon::DeepSnow; keys->tints[2] = colour::ice; }
        if (own_marks()) return keys; // on a kit's TRIM, LAYERS and TUNE too: their own jobs wait while it is frozen
    }
    const bool stock_kit = stock_sample_mode() && stage_kit_page(page.kind) != PageId::Count; // the stock app's Sample mode: on every kit page
    if ((page.kind == StageKind::Trim || stock_kit) && t.engine == EngineKind::Sampler && !instrument_pad(s)) { // the old Trim's Shift jobs on B1 and B2
        // and STEMS on B3 (shell/stems_jobs.cpp), where the pad holds a sample; the stock app's FLATTEN (Resample Pad) there
        const bool stems = sampler_pad(s).used();
        keys = SoftKeys {{"LOOP LOCK", "NORMALIZE", stock_kit ? "FLATTEN" : stems ? "STEMS" : ""}, -1, c};
        keys->toggles = 1; keys->lit = sampler_pad(s).loop_lock ? 1 : 0; keys->leds[0] = c;
        if (stems && !stock_kit) keys->glyphs[2] = Icon::Layers;
    }
    if (page.kind == StageKind::Layers && t.engine == EngineKind::Sampler) keys = layers_keys(s);
    if (page.kind == StageKind::Tune && !stock_kit && tuner_shown(s)) keys = tune_keys(s); // a kit pad, or a keygroup's one sample
    if (!frozen && t.engine == EngineKind::Plugin && stage_plugin_page(page.kind)) keys = plugin_shift_keys(s);
    return keys;
}

void draw(Paint& p, const Snapshot& s) {
    const auto& t = s.track();
    const auto& page = stage_page_now(s.ui, t, skip_of(s));
    auto c = colour_of(s);
    Header h = header_of(s);
    bool kit_sends = page.kind == StageKind::Sends && t.engine == EngineKind::Sampler; // the last pad's own sends
    bool kit_fx = page.kind == StageKind::Fx && t.engine == EngineKind::Sampler;       // and its own chain (F4-B)
    if (stage_kit_page(page.kind) != PageId::Count || page.kind == StageKind::Colour || kit_sends || kit_fx) {
        // FILTER with Shift held: the pots set the kit's filter, after every pad, so the pill names the kit (F4-B).
        if (page.kind == StageKind::Filter && s.ui.shift && stage_kit_filter(s.ui, t)) h.left.push_back(pill(Icon::Pads, "KIT", c));
        else if (kit_pill_shown(s)) h.left.push_back(kit_pill(s));
        if (page.kind == StageKind::Cloud && stock_pills(page.kind)) h.left.push_back(cloud_pill(s));
        if (page.kind == StageKind::Follow && stock_pills(page.kind)) h.left.push_back(follow_pill(s));
        if (page.kind == StageKind::Layers) h.left.push_back(layers_pill(s));
    } else if (page.kind == StageKind::PluginSound && plugin_presets(s)) { // which preset of how many
        int at = plugin_preset_at(s);
        h.left.push_back(pill((at >= 0 ? juce::String(at + 1) : juce::String::fromUTF8("\xe2\x80\x93")) + " / " + juce::String(int(s.presets.list.size()))));
    } else if ((page.kind == StageKind::PluginEdit || page.kind == StageKind::PluginScreen) && plugin_ready(s)) { // the share of each audio block it takes
        const auto& panel = s.ui.plugin_panel;
        h.left.push_back(pill(Icon::Chip, juce::String(panel.load / 10) + " %", panel.load > 700 ? colour::amber : colour::mid));
    } else if (t.is_audio() && t.used()) { // freeze plan F3: the pattern in hand and its bars; red armed, filled recording
        // An empty Free one, or one a take grows now, says FREE (D13-B); one that takes the length of its sequence's, that.
        const unsigned bar = std::max(1u, s.project.bar_ticks(s.track().pattern));
        const unsigned shown = std::max<uint32_t>(free_shown(s.pattern, s.ui.column_ticks), 1), bars = std::max(1u, (shown + bar - 1) / bar);
        juce::String name = juce::String(pattern_name(t.pattern)) + juce::String::fromUTF8(" \xc2\xb7 ")
                          + (audio_take_free(s) ? juce::String("FREE") : juce::String(bars) + (bars == 1 ? " BAR" : " BARS"));
        const bool mine = s.ui.audio_rec_track == int(s.ui.track % track_count);
        if ((mine || s.ui.rec_armed) && !s.ui.audio_rec_running && !s.ui.recording && s.pattern.audio.used())
            name += juce::String::fromUTF8(" \xc2\xb7 REPLACES"); // armed: the take goes over the one it has (step 10)
        if (mine && s.ui.audio_rec_running) h.left.push_back(chip(Icon::Pattern, name, colour::rec));
        else if (mine || (s.ui.rec_armed && !s.ui.recording)) h.left.push_back(pill(Icon::Pattern, name, colour::rec));
        else h.left.push_back(pill(Icon::Pattern, name));
        if (source_in_use(s, t.audio.source)) h.left.push_back(pill(source_icon(t.audio.source), "IN USE", colour::amber));
        else if (s.speaker_quieted) h.left.push_back(pill(Icon::SpeakerOff, "SPEAKER OFF", colour::amber));
        // Input's source is K1's SOURCE card: no pill says it again.
    } else if ((page.kind == StageKind::Arp || page.kind == StageKind::Chord) && stock_pills(page.kind)) { // the stock profile's: on or off
        bool on = page.kind == StageKind::Arp ? t.arp : t.chord;
        h.left.push_back(pill(on ? Icon::Check : Icon::None, on ? "ON" : "OFF", on ? c : colour::mid));
    }
    const bool frozen = frozen_view(s, page); // freeze plan F2c
    if (frozen) {
        h.left.clear();
        unsigned live = (s.playing ? s.playing_patterns[s.ui.track % track_count] : t.pattern) % pattern_count;
        const unsigned t = s.ui.track % track_count;
        const bool deep = s.freeze[t].state == FreezeState::Deep;
        h.left.push_back(chip(deep ? Icon::DeepSnow : Icon::Snow, juce::String(pattern_name(live)), colour::ice));
    }
    h.right.push_back(tag_of(s, s.ui.track));
    auto keys = stage_keys(s);
    if (!frozen) page_led(keys, s, page.kind);
    if (auto shift = stage_shift_keys(s, page, frozen)) keys = key_rows(s, std::move(keys), std::move(*shift));
    if (!t.used()) { // what it becomes: B1 BACK to the types, or CANCEL to the nearest track that is not empty
        bool any = s.ui.new_sources;
        for (const auto& other : s.project.tracks) any |= other.used();
        keys = SoftKeys {{any ? (s.ui.new_sources ? "BACK" : "CANCEL") : "", "", ""}, -1, c, {any ? KeyIcon::Back : KeyIcon::None, KeyIcon::None, KeyIcon::None}};
    }
    // EDIT: Melodee's pages of the plug-in under B1-B3; PANEL: its own screen there (Melodee's pages until it has drawn).
    if ((page.kind == StageKind::PluginEdit || page.kind == StageKind::PluginScreen) && t.used() && !frozen && plugin_page_shown(s, t.plugin)) {
        draw_plugin_page(p, s, t.plugin, keys);
        return;
    }
    if (page.kind == StageKind::NoteFx && draw_note_fx_over(p, s, keys, h)) return; // its sheet, its picker, an effect's full page
    frame(p, s, keys, h);
    if (!t.used()) { new_track_picture(p, s); return; }
    if (frozen) { frozen_picture(p, s); return; }
    switch (page.picture) {
    case StagePicture::Preset: preset_picture(p, s); break;
    case StagePicture::Filter: filter_picture(p, s, page); break;
    case StagePicture::Envelope: envelope_picture(p, s, page); break;
    case StagePicture::Lfo: lfo_picture(p, s, page); break;
    case StagePicture::ShiftRows: case StagePicture::Bars: bars_picture(p, s, page, page.picture == StagePicture::ShiftRows); break;
    case StagePicture::Mix: break; // MIX: gone with the mixer (step 6), Stage passes over it
    case StagePicture::Sends: sends_picture(p, s); break;
    case StagePicture::Arp: arp_picture(p, s); break;
    case StagePicture::Chord: chord_picture(p, s); break;
    case StagePicture::Fx: fx_picture(p, s); break;
    case StagePicture::NoteFx: draw_note_fx(p, s); break;
    case StagePicture::Wave: wave_picture(p, s, page); break;
    case StagePicture::Route: route_picture(p, s); break;
    case StagePicture::Program: program_picture(p, s); break;
    case StagePicture::Cc: cc_picture(p, s); break;
    case StagePicture::PluginSound: plugin_sound_picture(p, s); break;
    case StagePicture::PluginEdit: draw_plugin_view(p, s, t.plugin, top); break;
    case StagePicture::Engines: case StagePicture::Sources: case StagePicture::Ports: break; // new_track_picture
    case StagePicture::Colours: colours_picture(p, s); break;
    case StagePicture::Region: region_picture(p, s, page); break;
    case StagePicture::Input: input_picture(p, s); break;
    }
}

void soft(Context& c, int key) {
    if (note_fx_soft(c, key)) return; // MIDI FX: its sheet, its picker, an effect's full page
    const bool zones = stage_instrument(c.project, c.track()); // ZONES: no Trim jobs, no LAYERS
    const auto& page = stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track()));
    if (c.ui.shift && c.frozen(c.ui.track) && page.picture != StagePicture::Mix && page.picture != StagePicture::Sends
        && page.picture != StagePicture::Colours) {
        if (key == 2) c.deep_freeze(c.ui.track); // freeze plan F2d
        return;
    }
    const bool stock_kit = stock_sample_mode() && stage_kit_page(page.kind) != PageId::Count; // the stock app's: every kit page
    if (c.ui.shift && (page.kind == StageKind::Trim || stock_kit) && c.track().engine == EngineKind::Sampler && !zones) {
        if (key == 0) c.toggle_loop_lock(); // Shift + B1, as on the MPC's Trim
        if (key == 1) c.normalize();        // Shift + B2
        if (key == 2 && stock_kit) { if (c.pad().used()) ask(c, UiState::Ask::Flatten, c.ui.flatten_tail); } // Shift + B3 FLATTEN: the tail asked first, the last one offered
        else if (key == 2) c.open_stems_sheet(); // Shift + B3: the pad's sample into its stems
        return;
    }
    if (c.ui.shift && page.kind == StageKind::Tune && !stock_kit && c.track().sampled() && !zones) {
        if (key == 0) c.tune_pad(); // Shift + B1 TUNE, a keygroup's one sample too
        return;
    }
    if (c.ui.shift && page.kind == StageKind::Layers && c.track().engine == EngineKind::Sampler) {
        if (key == 0) c.layer_load();  // Shift + B1: Samples, Push onto the layer in hand
        if (key == 1) c.layer_clear(); // Shift + B2
        return;
    }
    // B1 BACK on a module's own page below its top (a menu, a list, its picker): up a level of it, never out of PANEL.
    if (key == 0 && !c.ui.shift && page.kind == StageKind::PluginScreen && c.plugin_screen_up()) return;
    c.stage_tick(UINT32_MAX); // a sound still waiting to load lands first
    if (c.ui.shift && c.track().engine == EngineKind::Plugin && stage_plugin_page(page.kind)) { // the plug-in's own jobs
        const auto& t = c.track();
        const bool open = t.plugin < max_plugins && c.ui.plugin_panel.entry == t.plugin;
        if (key == 0) c.open_plugin_picker(UiState::PluginTarget::Instrument); // Shift + B1 PLUG-INS: another from the card
        if (key == 1 && open && c.ui.plugin_panel.programs > 0) c.open_plugin_presets(t.plugin); // Shift + B2 PRESETS
        if (key == 2) c.toggle_plugin_transport(t.plugin); // Shift + B3 TRANSPORT
        return;
    }
    if (!c.track().used()) { // B1 BACK: the types; CANCEL: the nearest track that is not empty, on the page this one was picked on
        if (key == 0) { if (c.ui.new_sources) new_track_types(c); else cancel_new_track(c); }
        return;
    }
    if (stage_opens_edit(c.track(), unsigned(key))) { c.open(PageId::Edit); return; } // a MIDI track's B3 EDIT
    if (c.ui.chop_held && key == 0 && c.track().engine == EngineKind::Sampler) { // the stock app's Chop mode: B1 Chop, Mix, Amp Env
        const auto at = stage_at(c.ui, c.track(), stage_skip(c.project, c.ui, c.track()));
        if (at.group != 0 || at.sub + 1 >= stage_count(stage_table(c.track().engine), 0)) { c.open(PageId::Chop); return; }
    }
    stage_press(c.ui, c.track(), unsigned(key), stage_skip(c.project, c.ui, c.track()));
}

void wheel(Context& c, int delta) {
    if (note_fx_wheel(c, delta)) return;
    const auto& page = stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track()));
    auto cards = page_bindings(c.project, c.ui, c.pattern(), false);
    if (page.kind == StageKind::Preset) { // the sounds, one a detent
        if (cards[0].kind == Binding::Kind::StageSound) c.preset_turn(cards[0].value + delta);
        return;
    }
    if (page.kind == StageKind::PluginSound) { c.plugin_preset_turn(delta); return; } // its presets (none: nothing)
    if (page.kind == StageKind::PluginEdit || page.kind == StageKind::PluginScreen) { // its own screen's wheel, else its rows
        if (!c.plugin_screen_input(ScreenKey::Wheel, delta)) step_plugin_rows(c, c.track().plugin, delta);
        return;
    }
    int n = stage_focus(c.ui, c.track());
    if (!c.track().used()) { // the carousel: Push makes the card in the middle
        new_pick_turn(c.ui, delta, c.now);
        return;
    }
    const auto& b = cards[size_t(n)];
    if (!b.bound()) return;
    c.fine_edit(b, delta); // Trim's handles by the view on screen, a frame zoomed all the way in
    auto& pot = c.ui.pots[size_t(n)];
    pot.engaged = false; pot.bound = 0; // the value left the pot: it picks it up again
    c.ui.turning = int8_t(n); c.ui.turned_at = c.now;
}

void push(Context& c) {
    auto& t = c.track();
    const auto& page = stage_page_now(c.ui, t, stage_skip(c.project, c.ui, t));
    if (!t.used()) { new_track_push(c); return; } // the card in the middle: a type's sources, or the track made
    if (page.kind == StageKind::PluginScreen && c.plugin_screen_input(ScreenKey::Push, 1)) return; // its own screen's
    if (page.kind == StageKind::Preset) { c.stage_tick(UINT32_MAX); c.open(PageId::Sounds); return; }
    if (page.kind == StageKind::Fx) { // as the mixer's FX block ((b) step 6): the effect in hand to edit on its FX page;
        // the plus (an empty chain's too) the picker on that chain (a kit pad's: PadFx), back here once one is in
        const unsigned chain = stage_fx_chain(t, c.ui.track);
        c.open_stage_chain(c.ui.fx_cursor[UiState::cursor_of(chain)] >= c.project.chain(chain).count());
        return;
    }
    if (page.kind == StageKind::NoteFx) { note_fx_push(c); return; }
    if (page.kind == StageKind::PluginSound) { // the whole list (PRESETS; B1 there comes back)
        c.stage_tick(UINT32_MAX);
        if (t.plugin < max_plugins && c.ui.plugin_panel.entry == t.plugin && c.ui.plugin_panel.programs) c.open_plugin_presets(t.plugin);
        return;
    }
    auto cards = page_bindings(c.project, c.ui, c.pattern(), false);
    int from = stage_focus(c.ui, t);
    const bool back = c.ui.shift && stock_controls(); // the stock app's Shift + Push: the card before
    for (int k = 1; k <= 3; ++k) { // the next card that holds something
        int n = (from + (back ? 3 - k : k)) % 3;
        if (cards[size_t(n)].bound()) {
            c.ui.last_pot = int8_t(n); c.ui.last_pot_shift = false; c.ui.turning = int8_t(n); c.ui.turned_at = c.now;
            focus_handle(c.ui, cards[size_t(n)]); // Trim: the view zoomed in goes to that handle
            return;
        }
    }
}

// Minus / Plus: a synth's octave; a kit's bank, as on its pages.
void nudge(Context& c, int way) {
    if (stock_controls()) { wheel(c, way); return; } // the stock app: − / + step the selected value, as the wheel
    const auto kind = stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())).kind;
    if (kind == StageKind::PluginEdit || kind == StageKind::PluginScreen) { // its own screen's, else its pages
        if (!c.plugin_screen_input(ScreenKey::Step, way)) step_plugin_page(c, c.track().plugin, way);
        return;
    }
    if (kind == StageKind::NoteFx && c.track().used()) { note_fx_nudge(c, way); return; }
    if (kind == StageKind::Fx && c.track().used()) { // the effect before or after, the plus after the last (as the mixer's FX block)
        const unsigned chain = stage_fx_chain(c.track(), c.ui.track);
        fx_door_step(c.ui, c.project.chain(chain), chain, way);
        return;
    }
    if (c.track().engine == EngineKind::Sampler) sampler_bank(c, way);
    else octave(c, way);
}
} // namespace

// The ten sample pages draw with Stage's own kit picture (pages/sampler_pages.cpp and kin): one look per page,
// whichever way it was reached. `row`: the second row of cards on pages that have one, as two dots on the bottom row.
void kit_page(Paint& p, const Snapshot& s, StageKind kind, int row) {
    Header h = header_of(s);
    if (kit_pill_shown(s)) h.left.push_back(kit_pill(s));
    if (kind == StageKind::Cloud && stock_pills(kind)) h.left.push_back(cloud_pill(s));
    if (kind == StageKind::Follow && stock_pills(kind)) h.left.push_back(follow_pill(s));
    if (kind == StageKind::Layers) h.left.push_back(layers_pill(s));
    h.right.push_back(tag_of(s, s.ui.track));
    auto keys = sampler_keys(s.ui.page, colour_of(s));
    page_led(keys, s, kind);
    if (kind == StageKind::Layers) {
        auto shift = layers_keys(s);
        if (own_marks()) { shift.labels[2] = keys.labels[2]; shift.dots[2] = keys.dots[2]; shift.dot_at[2] = keys.dot_at[2]; } // B3 steps its pages with Shift held too
        keys = key_rows(s, std::move(keys), std::move(shift));
    } else if (kind == StageKind::Tune && tuner_shown(s)) {
        keys = key_rows(s, std::move(keys), tune_keys(s));
    }
    frame(p, s, keys, h);
    StagePage page {"", kind, StagePicture::Wave};
    wave_picture(p, s, page);
    if (row >= 0) page_dots(p, zone::width - zone::pad - 64, bottom - 9, 2, row, colour_of(s), true); // beside the length
}

// Stage's B1-B3 for the selected track, as Sample held's pads (Pads, Keys) name them: where each opens Stage.
ui::SoftKeys sound_keys(const Snapshot& s) {
    auto keys = stage_keys(s);
    if (s.ui.page != PageId::Stage) { keys.active = -1; keys.dot_at.fill(no_dot); } // not on Stage: none lit
    if (!s.track().used()) keys = ui::SoftKeys {{"", "", ""}, -1, colour_of(s)};
    return keys;
}

const PageSpec stage_page {draw, play_pad, wheel, push, soft, nudge};

} // namespace melodee
