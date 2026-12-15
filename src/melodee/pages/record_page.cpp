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
#include "melodee/engine/take_recorder.h"
#include "melodee/pages/common.h"
#include "melodee/pages/input_meter.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/input_choices.h"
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
    if (s.ui.turning == 0 && s.ui.last_pot_page == PageId::Record && s.now - s.ui.turned_at < source_look_ms) return true;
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

void draw(Paint& p, const Snapshot& s) {
    auto c = colour_of(s);
    auto state = State(s.take.state);
    const auto& in = s.ui.settings.input;
    Header h = header_of(s);
    h.recording = state == State::Recording;
    const bool notes = note_take_track(s.track()) && s.ui.note_state && s.ui.note_track == s.ui.track; // a take heard as notes
    bool taking = notes || (s.ui.rec_pad >= 0 && s.ui.rec_track == s.ui.track);
    char label[4];
    if (taking && !notes) { pad_label(unsigned(s.ui.rec_pad), label); h.left.push_back(pill(Icon::Pads, juce::String(label), c)); }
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
        keys = key_rows(s, std::move(keys), std::move(shift));
    }
    frame(p, s, keys, h);
    const bool sockets = sockets_shown(s, state, taking);
    if (sockets) input_sockets(p, s, c, zone::picture_y + 6, zone::picture_y + 86); // Input Config's picture, the legend below
    else draw_take(p, s, c, state, taking);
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
