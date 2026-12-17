// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Stage on the Move: the Device View (shell/device_view.h, Ableton Move's Note Mode). Along the top the track's items
// as the wheel walks them (the track, ARP and CHORD, its sound, a kit pad's effects, the track's, the plus), the one
// in focus inverted. Under them the page in view: a kit pad's sample as its waveform, its region lit (melodee-move's
// "Play, a kit track"); a sound's name large on PRESET; else the page's name over its knob cells. The rail: the
// engine, the track, the pattern's pages of sixteen steps (more than one), and the kit's pad or the page's place in
// its cycle. An empty track: its types, then sources.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/pages.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/engine_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/sampler_common.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/device_view.h"
#include "melodee/shell/features.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/sound_list.h"
#include "melodee/shell/spare_bar.h"
#include "melodee/shell/stage_map.h"
#include <algorithm>
#include <cstdio>

namespace melodee::move_screens {

namespace {

std::string effect_word(const EffectSlot& slot) {
    if (!slot.used()) return "+";
    return fit_label(effect_info(EffectKind(slot.kind)).name, 22);
}

// The Device View's items along the top, the one in focus inverted, kept in view.
void device_strip(Screen& s, const Snapshot& snap) {
    const auto items = device_items(snap.project, snap.ui);
    if (items.empty()) return;
    const auto& t = snap.track();
    const unsigned focus = std::min<unsigned>(snap.ui.device_focus, unsigned(items.size() - 1));
    std::vector<std::string> words;
    std::vector<bool> off;
    for (const auto& item : items) {
        using Kind = DeviceItem::Kind;
        bool dim = false;
        std::string w;
        switch (item.kind) {
        case Kind::Track: w = "TRK"; break;
        case Kind::Arp: w = "ARP"; dim = !t.arp; break;
        case Kind::Chord: w = "CHD"; dim = !t.chord; break;
        case Kind::Sound: w = engine_tag(snap.project, t); break;
        case Kind::PadFx: case Kind::TrackFx: {
            const Chain& chain = item.kind == Kind::PadFx ? snap.project.chain(pad_chain(snap.ui.track % track_count, t.last_pad % sampler_pads)) : t.fx;
            const auto& slot = chain.slots[item.slot % max_slots];
            w = item.plus ? (item.kind == Kind::PadFx ? "+P" : "+") : effect_word(slot); // the pad's plus, the track's
            dim = !item.plus && slot.bypass;
            break;
        }
        }
        words.push_back(w);
        off.push_back(dim);
    }
    std::vector<int> widths;
    for (const auto& w : words) widths.push_back(std::min(text_width(w, Face::Narrow), 22) + 4);
    // The first item drawn: as many before the focus as leave it in view.
    size_t first = 0;
    auto span = [&](size_t from, size_t to) { int w = 0; for (size_t n = from; n <= to; ++n) w += widths[n] + 1; return w; };
    while (first < focus && span(first, focus) > body_w) ++first;
    int x = body_x;
    for (size_t n = first; n < items.size() && x < width; ++n) {
        const bool on = n == focus;
        const int w = widths[n];
        if (on) s.fill(x, 0, w, 9);
        else if (off[n]) { s.dotted_h(x, 0, w); s.dotted_h(x, 8, w); s.dotted_v(x, 0, 9); s.dotted_v(x + w - 1, 0, 9); } // off or bypassed
        else s.frame(x, 0, w, 9);
        s.text(x + 2, 1, std::string(fitting(words[n], w - 4, Face::Narrow)), Face::Narrow, 1, !on);
        x += w + 1;
    }
}

std::string seconds(uint32_t frames) {
    char text[16];
    std::snprintf(text, sizeof text, "%.2fs", frames / 44100.0);
    return text;
}

// A kit pad (or a keygroup's sound) as its waveform: the region from START to END lit, the rest half lit.
void wave(Screen& s, const Snapshot& snap, int y, int h) {
    const auto& pad = sampler_pad(snap);
    const auto& t = snap.track();
    if (!pad.used() || !snap.sample.frames) {
        s.label(body_x, y + h / 2 - 8, body_w, t.engine == EngineKind::Keygroup ? "" : pad_label(t.last_pad), Align::Centre);
        s.label(body_x, y + h / 2 + 2, body_w, !pad.used() ? "EMPTY" : snap.sample.error.empty() ? "LOADING" : "CAN'T READ", Align::Centre);
        return;
    }
    const uint32_t frames = snap.sample.frames, end = pad.end ? std::min(pad.end, frames) : frames, start = std::min(pad.start, end);
    const auto& o = snap.sample.overview;
    // The whole file as a strip along the top, the region on it lit; under it the region alone, close up.
    const int from = int(uint64_t(start) * uint64_t(body_w) / frames), to = std::max(from + 1, int(uint64_t(end) * uint64_t(body_w) / frames));
    s.dotted_h(body_x, y + 1, body_w);
    s.fill(body_x + from, y, to - from, 3);
    const size_t a = size_t(uint64_t(start) * o.size() / frames), b = std::max(a + 1, size_t(uint64_t(end) * o.size() / frames));
    waveform(s, body_x, y + 5, body_w, h - 5, o.data() + a, std::min(b, o.size()) - a);
}

void preset(Screen& s, const Snapshot& snap, int y) {
    const auto& t = snap.track();
    std::string name, place;
    if (t.engine == EngineKind::Plugin) {
        const auto& list = snap.presets.list;
        int at = -1;
        for (size_t n = 0; n < list.size(); ++n) if (list[n].index == snap.presets.current) at = int(n);
        name = at >= 0 ? list[size_t(at)].name : plugin_name(snap, t.plugin).toStdString();
        if (!list.empty()) place = (at >= 0 ? number(at + 1) : "-") + "/" + number(int(list.size()));
    } else {
        const auto& info = engine_info(t.engine);
        std::array<uint16_t, max_listed> listed {};
        const unsigned count = sound_list(t, snap.ui, listed);
        int at = 0;
        if (snap.ui.preset_due) at = std::min<int>(snap.ui.preset_cursor, int(count) - 1);
        else for (unsigned n = 0; n < count; ++n) if (listed[n] == t.preset) at = int(n);
        if (!count) { s.label(body_x, y + 12, body_w, "NOTHING LOADED", Align::Centre); return; }
        const unsigned sound = listed[size_t(at)];
        name = sound < info.sound_count ? name_case(info.sounds[sound].name).toStdString() : "Own sound " + number(int(sound - info.sound_count) + 1);
        place = number(at + 1) + "/" + number(int(count));
        if (snap.ui.settings.favourite(unsigned(t.engine), sound)) sign(s, width - sign_w, y, Sign::Star);
    }
    // The name as large as it fits: twice the size on one line, else two lines.
    if (text_width(name, Face::Regular, 2) <= body_w - 1) s.text(body_x + 1, y + 6, name, Face::Regular, 2);
    else paragraph(s, body_x + 1, y + 4, body_w - 1, name, 2, 10);
    if (!place.empty()) s.label(body_x + 1, y + 26, body_w - 1, place);
}

// The pattern's pages of sixteen steps in the rail, under the track's number, when it has more than one: a box a
// page, the one the steps show filled, a tick under the playhead's; more than the rail holds, "2/12".
void page_strip(Screen& s, const Snapshot& snap) {
    const auto& p = snap.pattern;
    const unsigned pages = (p.steps() + bar_steps - 1) / bar_steps;
    if (pages < 2) return;
    const unsigned t = snap.ui.track % track_count, page = edit_caret(snap.ui, p) / bar_steps;
    const int playing = snap.playing && snap.positions[t] >= 0 && snap.playing_patterns[t] == snap.track().pattern
                      ? int(unsigned(snap.positions[t]) / (std::max(1u, p.q()) * bar_steps)) : -1;
    constexpr int y = 43, h = 6, most = 6;
    if (pages > unsigned(most)) {
        s.label(0, y, rail_w, number(int(page) + 1) + "/" + number(int(pages)), Align::Centre, false);
        return;
    }
    const int n = int(pages), bw = std::min(5, (rail_w - (n - 1)) / n), x0 = (rail_w - (n * bw + n - 1)) / 2;
    for (int b = 0; b < n; ++b) {
        const int x = x0 + b * (bw + 1);
        if (b == int(page)) s.fill(x, y, bw, h, false);
        else s.frame(x, y, bw, h, false);
        if (b == playing) s.hline(x, y + h + 1, bw, false);
    }
}

void new_track(Screen& s, const Snapshot& snap) {
    rail(s, "NEW", number(snap.ui.track % track_count + 1), "TRK");
    std::vector<Row> rows;
    if (!snap.ui.new_sources) {
        title(s, "New track");
        rows = {{"Drum", "PADS"}, {"Keygroup", "INST"}, {"Plug-in", "SYN"}, {"MIDI", "OUT"}, {"Audio", "REC"}};
    } else {
        static const char* const types[] {"Drum", "Keygroup", "Plug-in", "MIDI", "Audio"};
        title(s, types[snap.ui.new_type % 5]);
        const auto list = type_sources(NewType(snap.ui.new_type % new_type_count));
        const std::string channel = "CH " + number(std::clamp<int>(snap.ui.new_channel, 1, 16));
        for (unsigned n = 0; n < list.count; ++n) switch (list.items[n]) {
            case NewChoice::Samples: rows.push_back({"Card samples", {}}); break;
            case NewChoice::Kit: rows.push_back({"Empty kit", {}}); break;
            case NewChoice::Record: rows.push_back({"Record input", {}}); break;
            case NewChoice::MidiOut: rows.push_back({"Out jack", channel}); break;
            case NewChoice::MidiUsb: rows.push_back({"USB-C", channel}); break;
            case NewChoice::MidiAllUsb: rows.push_back({"All USB", channel}); break;
            default: break;
        }
    }
    const int count = std::max(1, int(rows.size()));
    list(s, body_x, 10, body_w, 45, rows, int(snap.ui.new_pick % unsigned(count)));
    detail(s, "", "PUSH MAKE");
}

} // namespace

void draw_stage(Screen& s, const Snapshot& snap) {
    const auto& t = snap.track();
    if (!t.used()) { new_track(s, snap); return; }
    if (own_picture(s, snap)) return; // PANEL of a plug-in drawn for the Move (a Schwung module's pages)
    const auto& page = stage_page_now(snap.ui, t, stage_skip(snap.project, snap.ui, t));
    const bool kit = t.engine == EngineKind::Sampler;
    // Where the page sits in its key's cycle, as the MPC's dots under a soft key say it.
    const auto& groups = stage_groups(t.engine);
    const auto at = stage_at(snap.ui, t, stage_skip(snap.project, snap.ui, t));
    const unsigned count = stage_count(groups, at.group);
    const std::string bottom = kit ? pad_label(t.last_pad) : count > 1 ? number(int(at.sub) + 1) + "/" + number(int(count)) : "";
    rail(s, engine_tag(snap.project, t), number(snap.ui.track % track_count + 1), bottom);
    if (knob_view(s, snap, bottom)) { page_strip(s, snap); return; }
    page_strip(s, snap);
    device_strip(s, snap);
    const bool frozen = snap.freeze[snap.ui.track % track_count].frozen() && page.picture != StagePicture::Sends && page.picture != StagePicture::Colours;
    if (frozen) {
        s.label(body_x, 14, body_w, "FROZEN", Align::Centre, true, 2);
        s.label(body_x, 34, body_w, "PADS PLAY THE PRINT", Align::Centre);
        detail(s, track_name(snap, snap.ui.track));
        return;
    }
    // A kit pad's PLAY: a value on each of the eight knobs, so their cells, not the waveform.
    const bool own_knobs = pad_play_knobs(snap.project, snap.ui).on;
    switch (own_knobs ? StagePicture::Bars : page.picture) {
    case StagePicture::Wave:
        if (snap.sample.instrument) break; // an instrument's map: its cells
        wave(s, snap, 11, 42);
        if (sampler_pad(snap).used() && snap.sample.frames) detail(s, name_case(snap.sample.name).toStdString(), seconds(snap.sample.frames));
        else detail(s, page.key);
        return;
    case StagePicture::Preset: case StagePicture::PluginSound:
        preset(s, snap, 11);
        detail(s, upper(page.key), "");
        return;
    default: break;
    }
    // The page's name, then its knob cells.
    s.label(body_x + 1, 11, body_w - 1, upper(page.key));
    if (page.kind == StageKind::Arp || page.kind == StageKind::Chord) {
        const bool on = page.kind == StageKind::Arp ? t.arp : t.chord;
        const int w = text_width(on ? "ON" : "OFF", Face::Narrow) + 4;
        s.fill(width - w, 10, w, 9, on);
        if (!on) s.frame(width - w, 10, w, 9);
        s.text(width - w + 2, 11, on ? "ON" : "OFF", Face::Narrow, 1, !on);
    }
    cells(s, body_x, 20, body_w, 34, knob_cells(snap));
    detail(s, kit ? kit_pad_name(snap, t.last_pad) : track_name(snap, snap.ui.track));
}

} // namespace melodee::move_screens
