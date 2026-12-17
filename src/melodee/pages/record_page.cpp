// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// RECORD (Sample Record on a sampler track), the MPC's Sample Record Mode:
// tap the pad to record onto; the take starts when the level passes the
// threshold (at once at -96 dB; with rec length Seq while playing, where the
// pattern comes round). During the take the other pads tapped cut it there,
// each getting the part from its cut on. The pad again, Stop or Push ends
// it and Record stays; Sample Record ends it and goes back to the pad's
// Sample page. K1 source, K2 rec length, K3 threshold, B1 monitor, as on the
// MPC; Shift + K3 gain. Push on its own records onto the first empty pad.
// Takes are saved to Samples/Recorded on the card. With Melodee's own sound
// as the source (a track, Resample) the pads play the instrument from the tap
// until the take ends (Context::record_keys(); the shell routes them before
// this page).
// Record is Input Config too (R8-A): Shift + Sample, as printed, opens it,
// B2 is FX (the input's effect chain, the mixer's Input channel's; lit while it
// holds any), Shift + B2 KNOB FX (Knob FX on the input), and the picture is the back
// panel's sockets (pages/input_config_page.cpp) while K1 SOURCE turns, before
// a take and on a track that takes none; the take frame otherwise. On a track
// that is not a kit the pads play it, as Input Config's did. The stock app's
// (sample-purist) keeps its two pages: B2 INPUT opens its Input Config.
// On a plug-in, keygroup or MIDI track Push takes the input and it becomes notes in a clip (shell/note_take.cpp):
// Shift + B1 NOTES says what plays and how, and after a take the picture is the clip over the take.
#include "melodee/engine/take_recorder.h"
#include "melodee/pages/common.h"
#include "melodee/pages/input_meter.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/model/scales.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace melodee {
namespace {
using namespace ui;
using State = TakeRecorder::State;
constexpr uint32_t source_look_ms = 1500; // as a card shows itself turning (pages/common.cpp)

// R8-A: the sockets while K1 SOURCE (or Shift + K1, its tap) turns here, on a track that is not a kit, and before a
// take of this track; the stock app's Record always draws the take.
bool sockets_shown(const Snapshot& s, State state, bool taking) {
    if (stock_record()) return false;
    const bool noted = note_take_track(s.track()) && s.ui.note_knobs; // K1 is SOUND or SENSITIVITY
    if (!noted && s.ui.turning == 0 && s.ui.last_pot_page == PageId::Record && s.now - s.ui.turned_at < source_look_ms) return true;
    return (s.track().engine != EngineKind::Sampler && !note_take_track(s.track())) || (state == State::Idle && !taking);
}

// The take in its frame, the state and time at the corner, the input meter under it.
void draw_take(Paint& p, const Snapshot& s, juce::Colour c, State state, bool taking) {
    const auto& in = s.ui.settings.input;
    char label[4];
    float x = zone::pad, w = zone::width - 2 * zone::pad;
    // At the corner the state as a glyph (ready, waiting for the level or the loop, recording, saving) and the time so far.
    Icon glyph = state == State::Armed ? Icon::Ring : state == State::Cued ? Icon::Loop : state == State::Recording ? Icon::Rec
               : state == State::Done || (taking && state == State::Idle) ? Icon::Check : Icon::Pads;
    juce::Colour tone = state == State::Recording ? colour::rec : state == State::Armed || state == State::Cued ? colour::amber : colour::mid;
    double bar_frames = double(s.project.bar_ticks()) / ticks_per_quarter * 60.0 / (s.tempo / 10.0) * dsp::model_rate;
    unsigned bars = rec_bars(in.length);
    bool going = state == State::Recording || state == State::Done;
    // The time so far; before a take nothing (K2's REC LENGTH card says Seq; the stock app's word too).
    juce::String elapsed = going ? juce::String(s.take.frames / double(dsp::model_rate), 1) + " s"
                         : in.length == rec_seq && stock_record() ? juce::String("SEQ") : juce::String();
    auto time_style = plain(colour::text, type::body, Weight::SemiBold);
    float tw = p.width(elapsed, time_style);
    p.text(elapsed, x + w - tw, zone::picture_y + 1, tw + 1, 16, time_style);
    icon(p, glyph, x + w - tw - (tw > 0 ? 18 : 12), zone::picture_y + 3, 12, tone, 1.6f);

    // The take in its frame: with a length in bars, that many bars numbered (the one being taken lit), so what is
    // left shows; a take without one (Free, up to 60 s) grows across the frame, an eighth of it at least.
    float y = zone::picture_y + 18, wh = 62, mid = y + wh / 2;
    p.fill(x, y, w, wh, colour::panel, 3);
    uint32_t length = std::max<uint32_t>(s.take.length, 1);
    unsigned shown = TakeRecorder::columns;
    if (length >= TakeRecorder::max_frames)
        shown = std::clamp<unsigned>(unsigned((uint64_t(s.take.frames) * TakeRecorder::columns + length - 1) / length), TakeRecorder::columns / 8,
                                     TakeRecorder::columns);
    float span = float(length) * shown / TakeRecorder::columns; // the frames across the picture
    unsigned frame_bars = going && length < TakeRecorder::max_frames && bar_frames > 0 ? std::max(1u, unsigned(length / bar_frames + 0.5)) : bars;
    unsigned now_bar = going && bar_frames > 0 ? unsigned(s.take.frames / bar_frames) : 0;
    const unsigned every = (frame_bars + 15) / 16; // up to 16 bars numbered; a longer take every few bars
    if (frame_bars > 1)
        for (unsigned b = 0; b < frame_bars; b += every) {
            float bx = x + w * b / frame_bars;
            if (b) p.fill(bx, y, 1, wh, colour::line);
            bool lit = going && now_bar >= b && now_bar < b + every;
            if (bx + 20 > x + w - tw - 22) continue; // clear of the time at the corner
            p.text(juce::String(b + 1), bx + 3, zone::picture_y + 1, 24, 16, plain(lit ? colour::text : colour::dim, type::small, Weight::SemiBold));
        }
    float cw = w / shown;
    for (unsigned n = 0; n < shown; ++n) {
        float half = std::max(0.5f, s.take.peaks[n] / 255.0f * (wh / 2 - 4));
        p.fill(x + n * cw, mid - half, std::max(1.0f, cw * 0.6f), half * 2, c);
    }
    if (taking)
        for (unsigned n = 0; n < s.ui.rec_chops; ++n) { // the cuts the pads made, each with its pad as a chip
            float at = x + w * std::min(1.0f, float(s.ui.rec_chop_at[n]) / span);
            p.fill(at, y, 1.2f, wh, colour::text.withAlpha(0.8f));
            pad_label(s.ui.rec_chop_pad[n], label);
            auto style = caps_text(colour::text);
            float lw = p.width(juce::String(label), style) + 6;
            p.fill(at + 3, y + 4, lw, 13, colour::raised, 3);
            p.text(juce::String(label), at + 3, y + 4, lw, 13, style, juce::Justification::centred);
        }
    if (state == State::Recording) { // where it has come to, and what is left of the frame
        float at = x + w * std::min(1.0f, float(s.take.frames) / span);
        p.fill(at - 1, y - 1, 2, wh + 2, colour::rec);
        for (float d = at + 4; d < x + w - 2; d += 6) p.fill(d, mid - 0.6f, 2, 1.2f, colour::dim);
    }
    // The input level, with the marker it has to pass.
    input_meter(p, s, c, x, y + wh + 4, w);
}

// NOTES before a take: what plays, the one chosen glowing, as the sockets are; the input level under it.
void draw_sounds(Paint& p, const Snapshot& s, juce::Colour c) {
    static const char* const names[] {"VOICE", "GUITAR", "BASS", "PIANO", "OTHER"};
    constexpr unsigned count = unsigned(NoteSound::Count);
    static_assert(sizeof names / sizeof *names == count);
    const unsigned chosen = unsigned(s.ui.settings.input.notes.sound) % count;
    const float top = zone::picture_y + 12, step = (zone::width - 2 * zone::pad) / float(count);
    for (unsigned n = 0; n < count; ++n) {
        const float cx = zone::pad + step * (n + 0.5f);
        const bool on = n == chosen;
        const auto tone = on ? c : colour::sec;
        if (on) p.circle(cx, top + 11, 18, c.withAlpha(0.2f));
        if (n == unsigned(NoteSound::Voice)) icon(p, Icon::Mic, cx - 11, top, 22, tone, 1.4f);
        else if (n == unsigned(NoteSound::Piano)) icon(p, Icon::Keyboard, cx - 11, top, 22, tone, 1.4f);
        else if (n == unsigned(NoteSound::Other)) icon(p, Icon::Note, cx - 11, top, 22, tone, 1.4f);
        else { // its strings: six, or four thicker
            const bool bass = n == unsigned(NoteSound::Bass);
            const int strings = bass ? 4 : 6;
            for (int k = 0; k < strings; ++k) {
                const float thick = bass ? 1.4f + k * 0.6f : 0.8f + k * 0.25f;
                p.fill(cx - 11, top + 2 + k * 18.0f / (strings - 1) - thick / 2, 22, thick, tone);
            }
        }
        p.text(names[n], cx - step / 2, top + 34, step, 14, caps_text(on ? colour::text : colour::mid), juce::Justification::centred);
    }
    input_meter(p, s, c, zone::pad, zone::picture_y + 86, zone::width - 2 * zone::pad);
}

// LIVE: the note heard, how far off it, the last ones, the input level under it.
void draw_live(Paint& p, const Snapshot& s, juce::Colour c) {
    const float x = zone::pad, w = zone::width - 2 * zone::pad, y = zone::picture_y;
    const int key = s.ui.live_key;
    p.text(key >= 0 ? juce::String(note_name(key)) : juce::String("-"), x, y + 4, w, 44, plain(key >= 0 ? c : colour::dim, 36, Weight::SemiBold), juce::Justification::centred);
    const float mid = x + w / 2, wide = 100;
    p.fill(mid - wide, y + 57, wide * 2, 2, colour::line);
    p.fill(mid - 0.5f, y + 52, 1, 12, colour::mid);
    if (key >= 0) p.fill(mid + std::clamp(float(s.ui.live_off) / 50, -1.0f, 1.0f) * wide - 2, y + 51, 4, 14, colour::text, 2);
    const float step = w / float(s.ui.live_last.size());
    for (size_t k = 0; k < s.ui.live_last.size(); ++k) { // the newest at the right
        const int was = s.ui.live_last[s.ui.live_last.size() - 1 - k];
        if (was >= 0) p.text(juce::String(note_name(was)), x + step * float(k), y + 70, step, 14, plain(k + 1 == s.ui.live_last.size() ? colour::text : colour::mid, type::small, Weight::Medium), juce::Justification::centred);
    }
    input_meter(p, s, c, x, y + 90, w);
}

// After a take: the clip's notes over the take they were heard in, the faint ones left out as outlines.
void draw_notes(Paint& p, const NotePicture& n, juce::Colour c) {
    constexpr float x = 30, y = zone::picture_y + 4, w = zone::width - zone::pad - x, h = 112;
    int low = 127, high = 0;
    for (const auto* notes : {&n.clip.events, &n.left_out}) for (const auto& e : *notes) { low = std::min<int>(low, e.key); high = std::max<int>(high, e.key); }
    if (low > high) low = high = 60;
    low -= 2; high += 2;
    while (high - low < 13) { --low; if (high - low < 13) ++high; } // few keys: not taller than a roll's
    const float row = h / float(high - low + 1), span = float(std::max<uint32_t>(n.clip.length, 1));
    auto at = [&](int key) { return y + h - float(key - low + 1) * row; };
    p.fill(x, y, w, h, colour::panel, 3);
    const uint32_t bars = n.bar_ticks ? n.clip.length / n.bar_ticks : 0, every = bars / 16 + 1;
    for (uint32_t b = every; b < bars; b += every) p.fill(x + w * float(b * n.bar_ticks) / span, y, 1, h, colour::line);
    float said = y + h + 14; // the names kept apart
    for (int key = low; key <= high; ++key) {
        const bool octave = high - low < 18 ? key % 12 == 0 || key % 12 == 7 : key % 12 == 0; // C, and G where few rows show
        if (!octave) continue;
        p.fill(x, at(key) + row - 0.5f, w, 1, colour::line);
        const float ty = std::clamp(at(key) + row / 2 - 7, y, y + h - 14);
        if (said - ty < 14) continue;
        said = ty;
        p.text(juce::String(note_name(key)), 0, ty, x - 4, 14, plain(colour::mid, type::small, Weight::Medium), juce::Justification::centredRight);
    }
    const float tall = std::max(3.0f, std::min(row - 1, 8.0f));
    auto place = [&](const Event& e) { return juce::Rectangle<float>(x + w * float(e.tick) / span, at(e.key) + (row - tall) / 2, std::max(2.0f, w * float(e.length) / span - 1), tall); };
    for (const auto& e : n.left_out) { const auto r = place(e); p.ring(r.getX(), r.getY(), std::max(4.0f, r.getWidth()), r.getHeight(), colour::mid, 1.5f, 1.0f); }
    for (const auto& e : n.clip.events) { const auto r = place(e); p.fill(r.getX(), r.getY(), r.getWidth(), r.getHeight(), c, 1.5f); }
    // Its bends over the notes, where the pitch went.
    std::vector<const MotionPoint*> bends;
    for (const auto& m : n.clip.motion) if (int(m.param) == n.bend_lane) bends.push_back(&m);
    if (!bends.empty())
        for (const auto& e : n.clip.events) {
            auto from = std::lower_bound(bends.begin(), bends.end(), e.tick, [](const MotionPoint* m, uint32_t tick) { return m->tick < tick; });
            if (from == bends.end() || (*from)->tick >= e.tick + e.length) continue;
            auto rise = [&](int value) { return y + h - (float(e.key - low) + 0.5f + float(value - n.bend_centre) / 64 * float(n.semitones)) * row; };
            juce::Path curve;
            curve.startNewSubPath(x + w * float(e.tick) / span, rise(n.bend_centre));
            float before = rise(n.bend_centre);
            for (; from != bends.end() && (*from)->tick < e.tick + e.length; ++from) {
                const float px = x + w * float((*from)->tick) / span;
                curve.lineTo(px, before);
                before = std::clamp(rise((*from)->value), y, y + h);
                curve.lineTo(px, before);
            }
            curve.lineTo(x + w * float(e.tick + e.length) / span, before);
            p.g.setColour(colour::text);
            p.g.strokePath(curve, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    const float cw = w / float(n.wave.size()), middle = y + h + 14;
    for (size_t k = 0; k < n.wave.size(); ++k) {
        const float half = std::max(0.4f, n.wave[k] / 255.0f * 10);
        p.fill(x + float(k) * cw, middle - half, cw * 0.6f, half * 2, colour::mid);
    }
}

void draw(Paint& p, const Snapshot& s) {
    auto c = colour_of(s);
    auto state = State(s.take.state);
    const auto& in = s.ui.settings.input;
    Header h = header_of(s);
    h.recording = state == State::Recording;
    const bool notes = note_take_track(s.track()) && s.ui.note_state && s.ui.note_track == s.ui.track; // a take heard as notes
    bool taking = (notes && !s.ui.note_recalled) || (s.ui.rec_pad >= 0 && s.ui.rec_track == s.ui.track);
    char label[4];
    if (taking && !notes) { pad_label(unsigned(s.ui.rec_pad), label); h.left.push_back(pill(Icon::Pads, juce::String(label), c)); }
    const bool takes_notes = note_take_track(s.track()), note_view = takes_notes && s.ui.note_knobs == 1;
    if (s.ui.live) h.left.push_back(chip(Icon::Rec, "LIVE", colour::play));
    if (note_view) h.left.push_back(chip(Icon::Note, "NOTES", c));
    else if (notes) h.left.push_back(pill(Icon::Pattern, juce::String(pattern_name(s.ui.note_clip)), c)); // the clip they go into
    if (stock_record()) // the stock app's: the source in the header too (Melodee's: K1's SOURCE card and the picture say it)
        h.left.push_back(pill(source_icon(in.source), juce::String(in.source == InputSource::Track ? "T" + juce::String(in.track % track_count + 1)
                                                                                                 : juce::String(input_source_name(in.source))).toUpperCase()));
    if (source_in_use(s, in.source)) h.left.push_back(pill("IN USE", colour::amber)); // the ADC is on the other input
    else if (s.speaker_quieted) h.left.push_back(pill(Icon::SpeakerOff, "", colour::amber));
    h.right.push_back(tag_of(s, s.ui.track));
    bool kit = s.track().engine == EngineKind::Sampler;
    const bool prints = kit || (note_take_track(s.track()) && s.track().engine != EngineKind::Midi); // a MIDI track has no sound to print
    const bool merged = !stock_record(); // B2 FX here, or (the stock app's) INPUT opening Input Config
    SoftKeys keys {{"MONITOR", merged ? "FX" : "INPUT", prints ? "PRINT" : ""}, -1, c}; // B3 PRINT (freeze plan F2c): the track's PRINT sheet
    if (prints) keys.glyphs[2] = Icon::Snow;
    keys.toggles = merged ? 1 | 2 : 1;
    keys.lit = uint8_t((in.monitor != Monitor::Off ? 1 : 0) | (merged && s.project.input_fx.count() ? 2 : 0));
    keys.leds[0] = in.monitor == Monitor::Auto ? colour::amber : colour::play;
    if (!merged) keys.glyphs[1] = source_icon(in.source);
    else { // Shift + B2 KNOB FX: Knob FX on the input; B1 and B3 as they are
        SoftKeys shift = keys;
        shift.labels[1] = "KNOB FX";
        shift.lit = uint8_t((keys.lit & ~2) | (rec_fx_heard(in, s.project.knob_fx) ? 2 : 0));
        if (takes_notes) { // Shift + B1 NOTES, B3 LIVE
            shift.labels[0] = "NOTES"; shift.labels[2] = "LIVE";
            shift.glyphs[2] = Icon::None;
            shift.lit = uint8_t((shift.lit & ~5) | (note_view ? 1 : 0) | (s.ui.live ? 4 : 0));
            shift.toggles |= 4;
            shift.leds[0] = shift.leds[2] = colour::play;
        }
        keys = key_rows(s, std::move(keys), std::move(shift));
    }
    frame(p, s, keys, h);
    const bool sockets = sockets_shown(s, state, taking);
    if (notes && s.ui.note_state == 3 && s.note_picture && !(sockets && s.ui.turning == 0)) { draw_notes(p, *s.note_picture, c); return; }
    if (s.ui.live && !note_view && !(sockets && s.ui.turning == 0 && s.ui.last_pot_page == PageId::Record && s.now - s.ui.turned_at < source_look_ms)) draw_live(p, s, c);
    else if (note_view && !notes) draw_sounds(p, s, c);
    else if (sockets) input_sockets(p, s, c, zone::picture_y + 6, zone::picture_y + 86); // Input Config's picture, the legend below
    else draw_take(p, s, c, state, taking);
    if (takes_notes && s.ui.note_state < 2) { // the pads play the track: Push takes
        const bool waits = state == State::Armed || state == State::Cued;
        icon(p, Icon::Push, 140, zone::picture_y + 126, 14, colour::sec, 1.4f);
        icon(p, state == State::Recording ? Icon::Stop : waits ? Icon::Play : Icon::Rec, 164, zone::picture_y + 126, 14,
             state == State::Recording || waits ? colour::sec : colour::rec, 1.5f);
    }
    if (!kit) return; // the pads play the track
    // What the pads do now, as glyph pairs: a pad (the take's outlined, any other filled) and what it does.
    struct Pair { int pad; Icon does; }; // pad: 1 the take's pad, 2 another pad, 3 the sixteen pads, 0 none (Stop)
    std::array<Pair, 2> pairs {{{2, Icon::Rec}, {0, Icon::None}}};
    size_t count = 1;
    if (record_keys_shown(s)) pairs[0] = {3, Icon::Note};
    else if (state == State::Recording) { pairs = {{{1, Icon::Stop}, {2, Icon::Scissors}}}; count = 2; }
    else if (state == State::Armed || state == State::Cued) { pairs = {{{1, Icon::Play}, {0, Icon::Cross}}}; count = 2; }
    float total = 0;
    for (size_t n = 0; n < count; ++n) total += 12 + 6 + 12 + (n ? 20 : 0);
    float lx = zone::width / 2.0f - total / 2, ly = zone::picture_y + 130;
    for (size_t n = 0; n < count; ++n) {
        if (n) { p.circle(lx + 10, ly + 6, 1.3f, colour::dim); lx += 20; }
        const auto& pr = pairs[n];
        if (pr.pad == 1) p.ring(lx, ly, 12, 12, c, 2.5f, 1.6f);
        else if (pr.pad == 2) p.fill(lx, ly, 12, 12, colour::raised, 2.5f);
        else if (pr.pad == 3) icon(p, Icon::Pads, lx, ly, 12, colour::sec, 1.5f);
        else icon(p, Icon::Stop, lx, ly, 12, colour::sec);
        icon(p, pr.does, lx + 18, ly, 12, pr.does == Icon::Rec ? colour::rec : colour::sec, 1.5f);
        lx += 30;
    }
}

void pad(Context& c, unsigned pad, uint8_t velocity, bool down) {
    if (c.track().engine != EngineKind::Sampler) { if (!stock_record()) play_pad(c, pad, velocity, down); return; } // as Input Config's
    if (!down) return;
    if (c.ui.erase) { c.notice(ui::Icon::Ban, "Not on Record"); return; } // here the pads record, nothing is erased by accident: Pads or Trim erase a pad
    if (c.frozen_edit(c.ui.track)) return; // freeze plan F2c: a take onto a frozen kit asks first
    c.record_pad(c.track().bank % sampler_banks * 16 + pad);
}
void soft(Context& c, int key) {
    const bool held = c.ui.shift && note_take_track(c.track());
    if (key == 0 && held) { c.note_knobs_step(); return; }
    if (key == 2 && held) { c.live_toggle(); return; }
    if (key == 0) c.cycle_monitor();
    if (key == 1 && stock_record()) c.open(PageId::InputConfig);
    else if (key == 1 && c.ui.shift) c.toggle_rec_fx(); // R8-A: Input Config's B2
    else if (key == 1) c.open_input_chain(true);
    const auto& t = c.track();
    const bool prints = t.engine == EngineKind::Sampler || (note_take_track(t) && t.engine != EngineKind::Midi);
    if (key == 2 && prints && !c.host_recording()) c.open_print_sheet(); // freeze plan F2c
}
void push(Context& c) {
    if (note_take_track(c.track())) { c.note_take_press(); return; }
    if (c.track().engine == EngineKind::Sampler && !c.frozen_edit(c.ui.track)) c.record_press();
}
} // namespace

const PageSpec record_page {draw, pad, no_wheel, push, soft, [](Context&, int) {}};

} // namespace melodee
