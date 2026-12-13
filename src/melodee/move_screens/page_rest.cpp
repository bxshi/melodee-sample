// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The rest of the pages on the Move: a kit pad's own pages, Edit, Roll, Motion, Input Config, the modulators, Time
// Correct, the master compressor, the fader, MIDI Config, SD card access, AUTO SAMPLE, STEMS and About. Each a small
// picture of what its knobs change over its cells, the rail saying where.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/move_screens.h"
#include "melodee/move_screens/pages.h"
#include "melodee/model/scales.h"
#include "melodee/engine/engine_info.h"
#include "melodee/engine/take_recorder.h"
#include "melodee/model/input_config.h"
#include "melodee/pages/common.h"
#include "melodee/pages/sampler_common.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/midi_config_rows.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/stems.h"
#include "melodee/shell/update.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <cmath>

namespace melodee::move_screens {

namespace {

// An envelope's shape in a box: attack up, decay to the sustain, a hold, release down (each 0..100).
void envelope(Screen& s, int x, int y, int w, int h, int a, int d, int sus, int r) {
    const int hold = 25, total = std::max(1, a + d + hold + r);
    auto px = [&](int v) { return x + v * (w - 1) / total; };
    const int top = y, bottom = y + h - 1, level = bottom - sus * (h - 1) / 100;
    const int x1 = px(a), x2 = px(a + d), x3 = px(a + d + hold), x4 = px(total);
    s.line(x, bottom, x1, top);
    s.line(x1, top, x2, level);
    s.line(x2, level, x3, level);
    s.line(x3, level, x4, bottom);
    s.dotted_h(x, bottom, w);
}

// A filter's response in a box: flat, a bump at the cutoff for the resonance, then falling (low pass), rising (high
// pass) or both (band pass). `type`: 0 low, 1 high, 2 band; `cut` and `res` 0..100.
void filter_curve(Screen& s, int x, int y, int w, int h, int type, int cut, int res) {
    const int cx = x + cut * (w - 1) / 100, mid = y + h / 3, bottom = y + h - 1;
    int last = -1;
    for (int col = 0; col < w; ++col) {
        const int px = x + col;
        const float d = float(px - cx) / float(std::max(1, w / 6));
        float v = 0; // 0 the flat line, 1 the bottom
        if (type == 0) v = d > 0 ? std::min(1.0f, d * 0.6f) : 0;
        else if (type == 1) v = d < 0 ? std::min(1.0f, -d * 0.6f) : 0;
        else v = std::min(1.0f, std::abs(d) * 0.6f);
        const float bump = float(res) / 100.0f * std::exp(-d * d * 4) * float(mid - y);
        const int yy = std::clamp(int(std::lround(mid + v * float(bottom - mid) - bump)), y, bottom);
        if (last >= 0) s.line(px - 1, last, px, yy);
        else s.set(px, yy);
        last = yy;
    }
    s.vline(cx, y, 2);
}

std::string pct(int v) { return number(v) + "%"; }

} // namespace

// A kit pad's own pages (PAD, PLAY, AMP ENV, FILTER, FILT ENV, FOLLOW, CLOUD, LAYERS, the MPC's pad MIX): the pad's
// envelope, filter or region over the cells, the rail PAD over the pad.
void draw_pad_page(Screen& s, const Snapshot& snap) {
    const auto look = page_look(snap);
    const auto& t = snap.track();
    const auto& pad = sampler_pad(snap);
    rail(s, look.tag, pad_label(t.last_pad), "PAD");
    if (knob_view(s, snap, look.tag)) return;
    const int y = 0, h = 17;
    switch (snap.ui.page) {
    case PageId::EnvelopePage: envelope(s, body_x + 1, y, body_w - 2, h, pad.attack, pad.decay, pad.sustain, pad.release); break;
    case PageId::FilterEnvPage:
        envelope(s, body_x + 1, y, body_w - 2, h, pad.filter_attack, pad.filter_decay, pad.filter_sustain, pad.filter_release);
        break;
    case PageId::FilterPage: case PageId::PadFilterPage: {
        if (pad.filter == PadFilter::Off) { s.label(body_x, y + 5, body_w, "FILTER OFF", Align::Centre); break; }
        const int type = pad.filter == PadFilter::Hpf2 || pad.filter == PadFilter::Hpf4 ? 1 : pad.filter == PadFilter::Bpf2 || pad.filter == PadFilter::Bpf4 ? 2 : 0;
        filter_curve(s, body_x + 1, y, body_w - 2, h, type, pad.cutoff, pad.resonance);
        break;
    }
    default:
        if (pad.used() && snap.sample.frames) {
            const uint32_t frames = snap.sample.frames, end = pad.end ? std::min(pad.end, frames) : frames, start = std::min(pad.start, end);
            const auto& o = snap.sample.overview;
            const size_t a = size_t(uint64_t(start) * o.size() / frames), b = std::max(a + 1, size_t(uint64_t(end) * o.size() / frames));
            waveform(s, body_x, y, body_w, h, o.data() + a, std::min(b, o.size()) - a);
        } else {
            s.label(body_x, y + 5, body_w, pad.used() ? "LOADING" : "EMPTY PAD", Align::Centre);
        }
        break;
    }
    cells(s, body_x, 19, body_w, 34, knob_cells(snap));
    detail(s, upper(look.name), pad.used() ? name_case(snap.sample.name).toStdString() : "");
}

// Edit: the engine's page in view, its rows of three as cells, the row K1-K3 turn inverted along its names.
void draw_edit(Screen& s, const Snapshot& snap) {
    const auto& t = snap.track();
    const auto& info = engine_info(t.engine);
    const unsigned count = edit_page_count(info);
    if (!count) { draw_generic(s, snap); return; }
    const unsigned index = snap.ui.edit_page[snap.ui.track % track_count] % count;
    const auto& page = edit_page_at(info, index);
    rail(s, "EDIT", number(snap.ui.track % track_count + 1), number(int(index) + 1) + "/" + number(int(count)));
    if (knob_view(s, snap, "EDIT")) return;
    title(s, name_case(page.title).toStdString());
    const unsigned rows = std::max(page.row_count(), 1u), in_hand = snap.ui.edit_row[snap.ui.track % track_count] % rows;
    const int cw = body_w / 3, rh = 15;
    for (unsigned r = 0; r < rows && r < 3; ++r) {
        for (unsigned c = 0; c < 3; ++c) {
            const int id = page.rows[r][c];
            const int x = body_x + int(c) * cw, y = 10 + int(r) * rh;
            if (id < 0) continue;
            const auto& p = track_param_info(t.engine, t.params, unsigned(id));
            const int v = t.params[size_t(id)];
            const auto shown = show(p, v);
            const bool on = r == in_hand;
            if (on) s.fill(x, y, cw - 1, 8);
            s.label(x + 1, y, cw - 3, fit_label(p.label, cw - 3), Align::Left, !on);
            const std::string value = shown.value + (upper(shown.unit) == "%" ? "%" : "");
            s.name(x + 1, y + 8, cw - 3, value, Align::Left);
            const int g = int(std::lround(gauge_of(p, v) * float(cw - 3)));
            s.hline(x + 1, y + 7 - 0, std::max(1, g), !on);
        }
    }
    detail(s, track_name(snap, snap.ui.track), page.key);
}

// Roll: the notes round the cursor as bars over sixteen steps from the view's first, the note in focus framed, the
// cursor's step and row marked. A synth's rows are keys (a dot for the white ones, a bar for the black); a kit's are
// its pads, each named in the gutter (the cursor's inverted), as the MPC's Roll gives a kit a lane a pad; 16 Levels on
// a kit has a row a pitch of its pad.
void draw_roll(Screen& s, const Snapshot& snap) {
    const auto& p = snap.pattern;
    const auto& t = snap.track();
    const auto& ui = snap.ui;
    const unsigned q = std::max(1u, p.q());
    const int lane = roll_lane(t);
    const bool kit = lane < 0 && (t.engine == EngineKind::Sampler || drum_pads(t));
    const int cursor = int(roll_cursor(p, ui)), first = int(roll_first(p, ui)), focus = roll_focus(p, ui, lane);
    const int key = ui.roll_key;
    // A row's name: a kit's pad (its label, and its sample's short name where it has one), else the key.
    auto pad_of = [&](int k) {
        const int pad = t.engine == EngineKind::Sampler ? k - int(sampler_first_note) : drum_pad_of(k);
        return pad >= 0 && pad < int(sampler_pads) ? pad : -1;
    };
    auto row_name = [&](int k, bool long_form) -> std::string {
        if (!kit) return note_name(k);
        const int pad = pad_of(k);
        if (pad < 0) return note_name(k);
        if (t.engine != EngineKind::Sampler) return key_label(t, k);
        const auto name = melodee::pad_name(snap, unsigned(pad) % sampler_pads);
        if (long_form) return pad_label(unsigned(pad)) + (name.isEmpty() ? std::string() : " " + name_case(name).toStdString());
        // The gutter's: the name, else without its spaces ("Brk9"), else the pad's label: never two rows alike.
        std::string shown = name.isEmpty() ? pad_label(unsigned(pad)) : name_case(name).toStdString();
        if (text_width(shown, Face::Narrow) > 20) shown.erase(std::remove(shown.begin(), shown.end(), ' '), shown.end());
        return text_width(shown, Face::Narrow) > 20 ? pad_label(unsigned(pad)) : shown;
    };
    rail(s, "ROLL", number(cursor + 1), kit && pad_of(key) >= 0 ? pad_label(unsigned(pad_of(key))) : note_name(key));
    if (knob_view(s, snap, "ROLL")) return;
    const int rows = kit ? 6 : 8, rh = kit ? 8 : 6, gutter = kit ? 22 : 4, steps = 16, sw = kit ? 5 : 6;
    const int lx = body_x + gutter + 1, y0 = kit ? 2 : 1;
    const int top = std::clamp(int(ui.roll_top), key, key + rows - 1); // the cursor's row always in view
    for (int r = 0; r < rows; ++r) {
        const int k = top - r, ry = y0 + r * rh;
        if (kit) { // the pad's name, the cursor's inverted; pads in fours, every other four's rows dotted under
            const bool on = k == key;
            if (on) s.fill(body_x, ry, gutter, rh);
            if (k >= 0) s.name(body_x + 1, ry + 1, gutter - 2, row_name(k, false), Align::Left, !on, Face::Narrow);
            if (pad_of(k) >= 0 && pad_of(k) / 4 % 2) s.dotted_h(lx, ry + rh - 1, steps * sw);
        } else {
            const int pc = ((k % 12) + 12) % 12;
            if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10) s.fill(body_x, ry + 1, 3, rh - 2);
            else s.set(body_x + 1, ry + rh / 2);
            if (k == key) s.dotted_h(lx, ry + rh / 2, steps * sw);
        }
    }
    for (int st = 0; st <= steps; st += 4) s.dotted_v(lx + st * sw, y0, rows * rh);
    const int cursor_col = cursor - first;
    if (cursor_col >= 0 && cursor_col < steps) s.dotted_v(lx + cursor_col * sw + sw / 2, y0, rows * rh);
    const uint32_t from = uint32_t(first) * q, to = from + steps * q;
    for (size_t n = 0; n < p.events.size(); ++n) {
        const auto& e = p.events[n];
        const int row = roll_row(e, lane);
        if (row < 0 || e.tick + e.length <= from || e.tick >= to || row > top || row <= top - rows) continue;
        const int ry = y0 + (top - row) * rh;
        const int ex = lx + int((int64_t(e.tick) - int64_t(from)) * sw / int64_t(q));
        const int ew = std::max(2, int(int64_t(e.length) * sw / int64_t(q)) - 1);
        if (int(n) == focus) { s.fill(ex - 1, ry, ew + 2, rh, false); s.frame(ex - 1, ry, ew + 2, rh); }
        else s.fill(ex, ry + 1, ew, rh - 2);
    }
    if (snap.playing && snap.positions[ui.track % track_count] >= 0) {
        const int col = int(unsigned(snap.position) / q) - first;
        if (col >= 0 && col < steps) s.vline(lx + col * sw, y0, rows * rh);
    }
    detail(s, kit ? row_name(key, true) : note_name(key) + " step " + number(cursor + 1), pattern_name(unsigned(t.pattern)));
}

// Motion: the pattern across, each of K1-K3's lanes as its line (the one turned last solid, the others dotted), its
// locks as bars, where it plays; the cells under it.
void draw_motion(Screen& s, const Snapshot& snap) {
    const auto& t = snap.track();
    rail(s, "MOTN", number(snap.ui.track % track_count + 1), number(int(snap.pattern.motion.size())));
    if (knob_view(s, snap, "MOTN")) return;
    const int x = body_x, y = 0, w = body_w, h = 18;
    const unsigned length = std::max<unsigned>(snap.pattern.length, 1), bar = std::max(1u, snap.project.bar_ticks());
    for (unsigned b = bar; b < length; b += bar) s.dotted_v(x + int(uint64_t(b) * uint64_t(w) / length), y, h);
    s.frame(x, y, w, h);
    const auto lanes = motion_lanes(snap.project, snap.ui, snap.pattern);
    const int hand = snap.ui.last_pot >= 0 ? snap.ui.last_pot % 3 : 0;
    for (unsigned lane = 0; lane < 3; ++lane) {
        const int param = lanes[lane];
        if (param < 0) continue;
        const auto mp = motion_param(t, param, &snap.project);
        if (!mp.info) continue;
        const auto& pi = *mp.info;
        auto y_of = [&](int v) { return y + h - 2 - int(std::lround(gauge_of(pi, v) * float(h - 3))); };
        const unsigned lp = lane_param(param), lk = lane_pad(param);
        int value = mp.value;
        int px = x + 1, py = y_of(value);
        const bool solid = int(lane) == hand;
        auto run = [&](int to_x, int to_y) {
            for (int c = px; c <= to_x; ++c) if (solid || (c & 1)) s.set(c, py);
            if (to_y != py) for (int r = std::min(py, to_y); r <= std::max(py, to_y); ++r) if (solid || (r & 1)) s.set(to_x, r);
            px = to_x; py = to_y;
        };
        for (const auto& m : snap.pattern.motion) {
            if (!m.on(lp, lk) || m.lock() || m.tick >= length) continue;
            run(x + int(uint64_t(m.tick) * uint64_t(w - 2) / length), y_of(m.value));
            value = m.value;
        }
        run(x + w - 2, py);
        for (const auto& m : snap.pattern.motion) { // locks: a bar for as long as each holds
            if (!m.on(lp, lk) || !m.lock() || m.tick >= length) continue;
            const int lx = x + int(uint64_t(m.tick) * uint64_t(w) / length), lw = std::max(2, int(uint64_t(m.hold) * uint64_t(w) / length));
            s.fill(lx, y_of(m.value) - (solid ? 1 : 0), lw, solid ? 2 : 1);
        }
    }
    if (snap.playing) s.vline(x + int(uint64_t(snap.position % length) * uint64_t(w) / length), y, h);
    cells(s, body_x, 20, body_w, 34, knob_cells(snap));
    detail(s, track_name(snap, snap.ui.track), pattern_name(unsigned(t.pattern)));
}

// Input Config: the input's two sides, its threshold across them; the cells (source, gain, threshold) under them.
void draw_input_config(Screen& s, const Snapshot& snap) {
    const auto& in = snap.ui.settings.input;
    const std::string source = in.source == InputSource::Track ? "T" + number(in.track % track_count + 1) : fit_label(input_source_name(in.source), rail_w);
    rail(s, "IN", {}, source);
    if (knob_view(s, snap, "IN")) return;
    auto level = [](float linear) { return linear > 1e-5f ? std::clamp((20 * std::log10(linear) + 60) / 60, 0.0f, 1.0f) : 0.0f; };
    const float threshold = in.at_once() ? -1.0f : float(in.threshold - InputConfig::threshold_min) / float(-InputConfig::threshold_min);
    meter(s, body_x + 1, 2, body_w - 2, 14, level(snap.take.left), level(snap.take.right), threshold);
    cells(s, body_x, 20, body_w, 34, knob_cells(snap));
    detail(s, input_name(snap, true).toStdString(), in.monitor == Monitor::Off ? "MON OFF" : in.monitor == Monitor::On ? "MON ON" : "MON AUTO");
}

// The modulators (MOD) or macros (MACRO): the eight as columns of where each is now, the one in hand inverted.
void draw_mod(Screen& s, const Snapshot& snap) {
    const bool macro = snap.ui.mod_view == 1;
    const unsigned in_hand = (macro ? snap.ui.macro_index : snap.ui.mod_index) % 8;
    rail(s, macro ? "MACR" : "MOD", number(int(in_hand) + 1), macro ? "MAC" : "LFO");
    if (knob_view(s, snap, macro ? "MACR" : "MOD")) return;
    const int cw = 12, h = 17;
    for (unsigned n = 0; n < 8; ++n) {
        const int x = body_x + int(n) * (cw + 1);
        const bool on = n == in_hand;
        if (on) s.fill(x, 0, cw, 8);
        s.label(x, 0, cw, number(int(n) + 1), Align::Centre, !on);
        if (!macro && n < snap.mod_values.size()) {
            const float v = std::clamp(snap.mod_values[n], -1.0f, 1.0f);
            const int mid = 9 + (h - 9) / 2, len = int(std::lround(std::abs(v) * float((h - 9) / 2)));
            s.fill(x + 3, v >= 0 ? mid - len : mid, cw - 6, std::max(1, len));
        } else {
            s.dotted_h(x, 13, cw);
        }
    }
    cells(s, body_x, 19, body_w, 34, knob_cells(snap));
    detail(s, macro ? "Macro " + number(int(in_hand) + 1) : "Modulator " + number(int(in_hand) + 1), "");
}

// Time Correct (the pattern's feel): sixteen steps, each where its notes land with this strength and swing.
void draw_time_correct(Screen& s, const Snapshot& snap) {
    const auto& f = snap.pattern.feel;
    rail(s, "TC", pct(f.strength), "FEEL");
    if (knob_view(s, snap, "TC")) return;
    const int sw = 6, y = 2, h = 12;
    for (int st = 0; st < 16; ++st) {
        const float late = (st % 2) ? float(f.swing - 50) / 50.0f * float(f.strength) / 100.0f : 0.0f; // of a step
        const int x = body_x + 3 + st * sw + int(std::lround(late * float(sw)));
        s.dotted_v(body_x + 3 + st * sw, y, h);
        s.fill(x, y + (st % 4 ? 4 : 0), 2, h - (st % 4 ? 4 : 0));
    }
    cells(s, body_x, 19, body_w, 34, knob_cells(snap));
    detail(s, "Swing " + number(f.swing) + "%", f.strength ? "" : "OFF");
}

// The master compressor: what it took off of late as columns hanging from the top, how much now in the rail.
void draw_compressor(Screen& s, const Snapshot& snap) {
    char now[16];
    std::snprintf(now, sizeof now, "%.0f", double(std::min(snap.compression, 99.0f)));
    rail(s, "COMP", now, "DB");
    if (knob_view(s, snap, "COMP")) return;
    const int h = 16;
    const auto& trail = snap.comp_trail;
    for (int col = 0; col < body_w; ++col) {
        const auto& c = trail[size_t(col) * trail.size() / size_t(body_w)];
        const int took = std::min(h, int(std::lround(c.reduce * 1.5f)));
        if (took) s.vline(body_x + col, 0, took);
        const int heard = std::clamp(int(std::lround((c.level + 60) / 60 * float(h))), 0, h);
        if (heard) s.set(body_x + col, h - heard);
    }
    s.dotted_h(body_x, h + 1, body_w);
    cells(s, body_x, 19, body_w, 34, knob_cells(snap));
    detail(s, "Master", snap.project.compressor.on ? "" : "OFF");
}

// Fader: what the fader drives here, its value large, and whether it still has to meet it.
void draw_fader(Screen& s, const Snapshot& snap) {
    const auto f = fader_shown(snap);
    rail(s, "FADR", {}, "K7");
    if (knob_view(s, snap, "FADR")) return;
    if (!f.value) {
        title(s, "Fader");
        s.label(body_x, 22, body_w, f.off ? "OFF HERE" : upper(f.what.toStdString()), Align::Centre);
        detail(s, track_name(snap, snap.ui.track));
        return;
    }
    big_value(s, body_x, 1, body_w, 52, upper(f.what.toStdString()), f.card.value.isEmpty() ? "-" : f.card.value.toStdString(),
              upper(f.card.unit.toStdString()), f.card.fill, f.card.bipolar);
    detail(s, track_name(snap, snap.ui.track), f.waiting ? "PICKUP" : "");
}

// MIDI Config: its rows with their values.
void draw_midi_config(Screen& s, const Snapshot& snap) {
    rail(s, "MIDI", number(snap.ui.track % track_count + 1), "CFG");
    if (knob_view(s, snap, "MIDI")) return;
    std::vector<Row> rows;
    for (unsigned row = 0; row < MidiRows; ++row) {
        std::string value = midi_row_value(snap.ui.settings, snap.track(), row);
        if (row == TrackChannelRow || row == TrackInRow) value = "T" + number(snap.ui.track % track_count + 1) + " " + value;
        rows.push_back({name_case(midi_row_name(row)).toStdString(), upper(value), false, false, false});
    }
    list(s, body_x, 0, body_w, 63, rows, int(snap.ui.midi_cursor % MidiRows));
}

// SD card access: the card's state in a word, and what to do next.
void draw_card_access(Screen& s, const Snapshot& snap) {
    const auto& card = snap.ui.card;
    rail(s, "CARD", {}, "USB");
    std::string word = "SD CARD", next = "PUSH: LEND IT";
    switch (card.state) {
    case 1: word = "MOUNTING"; next = ""; break;
    case 3: word = "EJECTING"; next = ""; break;
    case 2:
        word = card.ejected ? "READY" : card.locked ? "STILL MOUNTED" : card.connected ? "MOUNTED" : "NO COMPUTER";
        next = card.ejected ? "PUSH: TAKE IT BACK" : "EJECT ON THE COMPUTER";
        break;
    default:
        switch (card.note) {
        case CardNote::NoCard: word = "NO CARD"; next = ""; break;
        case CardNote::InUse: word = "IN USE"; break;
        case CardNote::Camera: word = "CAMERA IN USE"; break;
        case CardNote::Network: word = "OPEN ON COMPUTER"; break;
        case CardNote::Writing: word = "WRITING"; break;
        case CardNote::Empty: word = "EMPTY"; break;
        case CardNote::Failed: word = "FAILED"; break;
        default: break;
        }
    }
    title(s, "SD card access");
    paragraph(s, body_x + 1, 16, body_w - 1, word, 2, 10);
    detail(s, next);
}

// AUTO SAMPLE: the plug-in track sampled, its cells; while it samples, the note under way and how far.
void draw_auto_sample(Screen& s, const Snapshot& snap) {
    rail(s, "AUTO", number(snap.ui.track % track_count + 1), snap.print.busy && snap.print.autosample ? "BUSY" : "SMP");
    if (knob_view(s, snap, "AUTO")) return;
    title(s, track_name(snap, snap.ui.track), "AUTO SAMPLE");
    if (snap.print.busy && snap.print.autosample) {
        s.label(body_x + 1, 14, body_w - 1, "SAMPLING " + note_name(snap.print.pattern));
        gauge(s, body_x + 1, 26, body_w - 2, 6, snap.print.count ? float(snap.print.through) / float(snap.print.count) : 0.0f);
        detail(s, number(snap.print.through) + "/" + number(snap.print.count), number(int(snap.print.seconds_left)) + "s");
        return;
    }
    cells(s, body_x, 11, body_w, 44, knob_cells(snap));
}

// STEMS: the four stems a pad's sample splits into, and how far the split has gone.
void draw_stems(Screen& s, const Snapshot& snap) {
    const auto& sheet = snap.ui.stems_sheet;
    rail(s, "STEM", pad_label(sheet.pad), number(int(sheet.track % track_count) + 1));
    if (knob_view(s, snap, "STEM")) return;
    title(s, "Stems", number(int(sheet.frames / 44100)) + "s");
    const auto parts = sheet.running && snap.stems.busy ? snap.stems.parts : stems_parts(StemsMake(snap.ui.settings.stems_make));
    for (unsigned n = 0; n < parts.count; ++n) { // four two to a row; one or two a row each, INSTRUMENTAL being long
        const bool paired = parts.count > 2;
        s.label(body_x + 1 + (paired ? int(n % 2) * 50 : 0), 12 + int(paired ? n / 2 : n) * 10, paired ? 48 : body_w - 2, stems_part_name(parts.sums[n]));
    }
    if (snap.stems.busy || sheet.running) {
        gauge(s, body_x + 1, 36, body_w - 2, 6, snap.stems.fraction);
        detail(s, "Splitting", number(int(snap.stems.seconds_left)) + "s");
        return;
    }
    detail(s, parts.count == 1 ? "Onto one pad" : parts.count == 2 ? "Onto two pads" : "Onto four pads", "PUSH");
}

// System: the version, the machine's load, the card's room and the plug-ins.
void draw_about(Screen& s, const Snapshot& snap) {
    const auto& m = snap.machine;
    rail(s, "SYS", {}, "SETP");
    std::vector<Row> rows;
    rows.push_back({"Version", melodee_version(), false, false, false});
    rows.push_back({"Audio", pct(int(std::lround(m.render_load * 100))), false, false, false});
    rows.push_back({"Dropouts", number(int(snap.audio_xruns)), false, false, false});
    rows.push_back({"Card free", m.card && m.card_total ? number(int(m.card_free / 1000000000ull)) + " GB" : "NO CARD", false, false, false});
    rows.push_back({"Plug-ins", number(m.plugins) + "  " + pct(int(std::lround(m.plugins_load * 100))), false, false, false});
    rows.push_back({"Rate", number(int(snap.audio_rate)) + " HZ", false, false, false});
    list(s, body_x, 0, body_w, 63, rows, -1);
}

} // namespace melodee::move_screens
