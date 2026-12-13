// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Set Overview, Song and the mixer on the Move.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/pages.h"
#include "melodee/pages/common.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/set_overview.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <cmath>

namespace melodee::move_screens {

// The Set Overview (shell/set_overview.h; melodee-move's docs/ui/projects.png): the project on the pad picked, its
// name large, its tracks and tempo, whether it is the one open; a folder, its projects; an empty pad, a new project.
// The rail: the pad picked and the page of 32.
void draw_overview(Screen& s, const Snapshot& snap) {
    const auto& v = snap.projects;
    const int pick = snap.ui.overview_pick;
    int last = 0; // the last pad holding something: how many pages of 32
    for (const auto& entry : v.entries) last = std::max(last, entry.pad);
    const unsigned pages = unsigned(last) / overview_pads + 1;
    const std::string page = number(int(snap.ui.overview_page) + 1) + "/" + number(int(std::max(pages, unsigned(snap.ui.overview_page) + 1)));
    rail(s, "PROJ", pick >= 0 ? number(pick % int(overview_pads) + 1) : "", page);
    if (snap.dirty) s.fill(rail_w - 4, 1, 3, 3, false); // the open project has changes
    title(s, v.folder.empty() ? "Projects" : v.folder);
    const auto* e = pick >= 0 ? overview_entry(v, pick) : nullptr;
    if (snap.ui.overview_asks >= 0 && e) { // Delete asks about it
        paragraph(s, body_x + 1, 12, body_w - 1, "Delete " + e->name + "?", 2);
        s.fill(body_x + 1, 32, text_width("NO UNDO") + 4, 9);
        s.text(body_x + 3, 33, "NO UNDO", Face::Regular, 1, false);
        detail(s, "PAD: YES", "BACK NO");
        return;
    }
    auto name_large = [&](const std::string& name, int y) {
        if (text_width(name, Face::Regular, 2) <= body_w - 2) s.text(body_x + 1, y, name, Face::Regular, 2);
        else paragraph(s, body_x + 1, y, body_w - 2, name, 2);
    };
    if (pick < 0) {
        name_large(number(int(v.entries.size())), 13);
        s.label(body_x + 1, 31, body_w - 1, v.entries.size() == 1 ? "THING HERE" : "THINGS HERE");
        detail(s, "A PAD PICKS");
        return;
    }
    if (!e) {
        name_large("Empty", 13);
        s.label(body_x + 1, 31, body_w - 1, "A NEW PROJECT");
        detail(s, "BACK: NEW");
        return;
    }
    if (e->kind == ProjectEntry::Kind::Folder) {
        name_large(e->name, 13);
        s.label(body_x + 1, 33, body_w - 1, number(int(e->projects)) + (e->projects == 1 ? " PROJECT" : " PROJECTS"));
        detail(s, "BACK: IN");
        return;
    }
    name_large(e->name, 12);
    const bool open = e->path == snap.project_path;
    std::string facts = e->mpc() ? "MPC" : number(int(e->tracks)) + " TRK";
    if (e->tempo) facts += "  " + bpm_text(e->tempo) + " BPM";
    s.label(body_x + 1, 32, body_w - 1, facts);
    if (open) s.label(body_x + 1, 42, body_w - 1, snap.dirty ? "OPEN  UNSAVED" : "OPEN");
    else if (e->mpc()) s.label(body_x + 1, 42, body_w - 1, "OPENS AS A COPY");
    detail(s, open ? "PUSH: OPTIONS" : "BACK: OPEN", open ? "" : "PLAY");
}

// Song: the bank's four lanes over the eight bars the pads hold (the cursor's), a clip filled from its first bar
// with its pattern's number, a muted one dotted, the cursor's bar framed on the selected track's lane; the bars'
// numbers and the playhead under them.
void draw_song(Screen& s, const Snapshot& snap) {
    const auto& song = snap.project.song;
    const unsigned cursor = snap.ui.song_cursor, first = cursor / 8 * 8;
    rail(s, "SONG", number(int(cursor) + 1), "BAR");
    if (knob_view(s, snap, "SONG")) return;
    constexpr int row_h = 11, label_w = 12, cell = 11;
    const unsigned bank = (snap.ui.track % track_count) / 4;
    for (unsigned row = 0; row < 4; ++row) {
        const unsigned t = bank * 4 + row;
        const int y = int(row) * row_h;
        const bool selected = t == snap.ui.track % track_count;
        if (selected) s.fill(body_x, y, label_w - 1, row_h - 1);
        s.label(body_x, y + 2, label_w - 1, number(int(t) + 1), Align::Centre, !selected);
        for (unsigned col = 0; col < 8; ++col) {
            const unsigned bar = first + col;
            const int x = body_x + label_w + int(col) * (cell + 1);
            const int at = song.clip_at(t, bar);
            if (at >= 0) {
                const auto& clip = song.clips[unsigned(at)];
                const bool starts = clip.bar == bar;
                if (clip.muted) { s.dotted_h(x, y, cell + 1); s.dotted_h(x, y + row_h - 2, cell + 1); }
                else s.fill(x, y, cell + (bar + 1 < clip.end() && col < 7 ? 1 : 0), row_h - 1);
                if (starts) s.label(x, y + 2, cell, number(clip.pattern % pattern_count + 1), Align::Centre, clip.muted);
            } else {
                s.set(x + cell / 2, y + row_h / 2);
            }
            if (selected && bar == cursor) { s.frame(x - 1, y - 1, cell + 2, row_h + 1, false); s.frame(x - 2, y - 2, cell + 4, row_h + 3); }
        }
    }
    // The bars' numbers, the loop's brace, the playhead.
    const int ny = 4 * row_h + 1;
    for (unsigned col = 0; col < 8; col += 2) s.label(body_x + label_w + int(col) * (cell + 1), ny, cell * 2, number(int(first + col) + 1));
    if (song.loop_end > song.loop_start)
        for (unsigned col = 0; col < 8; ++col)
            if (first + col >= song.loop_start && first + col < song.loop_end) s.hline(body_x + label_w + int(col) * (cell + 1), ny - 1, cell + 1);
    if (snap.song_playing && snap.song_bar >= first && snap.song_bar < first + 8)
        s.fill(body_x + label_w + int(snap.song_bar - first) * (cell + 1), ny + 8, cell, 2);
    // The cursor's clip, or the marker there.
    const int at = song.clip_at(snap.ui.track % track_count, cursor);
    std::string marker;
    for (unsigned n = 0; n < song.marker_count; ++n) if (song.markers[n].bar <= cursor) marker = song.markers[n].name;
    if (at >= 0) {
        const auto& clip = song.clips[unsigned(at)];
        detail(s, track_name(snap, snap.ui.track), pattern_name(unsigned(clip.pattern)) + " " + number(clip.bars) + "B");
    } else {
        detail(s, marker.empty() ? track_name(snap, snap.ui.track) : marker, "EMPTY");
    }
}

namespace {
float meter_fraction(float linear) { return linear > 1e-5f ? std::clamp((20 * std::log10(linear) + 48) / 48, 0.0f, 1.0f) : 0.0f; }

std::string channel_word(const Snapshot& snap, unsigned strip) {
    switch (channel_kind(strip)) {
    case ChannelKind::Track: return number(int(strip) + 1);
    case ChannelKind::Bus: return std::string(1, char('A' + channel_bus(strip)));
    case ChannelKind::Submix: return "S" + number(int(channel_sub(strip)) + 1);
    case ChannelKind::Input: return "IN";
    case ChannelKind::Master: return "M";
    }
    (void)snap;
    return {};
}
} // namespace

// The mixer: eight channels of the half in view side by side (each its number, its level as a bar and its meter
// beside it, M or S under it), the one in hand inverted; its knob cells under them (the lit block's: sends, EQ,
// compressor), its name and level along the foot.
void draw_mixer(Screen& s, const Snapshot& snap) {
    const unsigned strip = mixer_strip(snap.ui);
    static const char* const blocks[] {"SEND", "EQ", "COMP", "FX", "IN"};
    const unsigned block = mixer_block_of(snap.ui, channel_kind(strip));
    rail(s, "MIX", channel_word(snap, strip), blocks[std::min(block, 4u)]);
    if (knob_view(s, snap, "MIX")) return;
    const unsigned count = mixer_row_count(snap.ui), at = mixer_row_at(snap.ui);
    const unsigned first = std::min(at / 8 * 8, count > 8 ? count - 8 : 0);
    constexpr int sw = 12, top = 0, h = 19;
    for (unsigned n = 0; n < 8 && first + n < count; ++n) {
        const unsigned ch = mixer_row_strip(snap.ui, first + n);
        const int x = body_x + int(n) * (sw + 1);
        const bool on = ch == strip;
        if (on) s.fill(x, top, sw, 9);
        s.label(x, top + 1, sw, channel_word(snap, ch), Align::Centre, !on);
        const auto& shown = snap.strips[ch % strip_channels];
        const float meter = meter_fraction(std::max(shown.left, shown.right));
        const int mh = int(std::lround(meter * float(h - 10)));
        s.fill(x + 7, top + h - mh, 3, mh);
        if (channel_kind(ch) == ChannelKind::Track) {
            const auto& mix = snap.project.tracks[ch % track_count].mix;
            const int lh = std::min(h - 10, int(mix.level) * (h - 10) / 127);
            s.frame(x + 1, top + 10, 4, h - 10);
            s.fill(x + 2, top + h - lh, 2, lh);
            if (snap.track_muted(ch)) s.invert(x, top + 10, sw, h - 10);
            if (mix.solo) s.frame(x, top + 9, sw, h - 8);
        }
    }
    cells(s, body_x, h + 1, body_w, 34, knob_cells(snap));
    std::string name = channel_kind(strip) == ChannelKind::Track ? track_name(snap, strip % track_count) : channel_word(snap, strip);
    detail(s, name, channel_kind(strip) == ChannelKind::Track ? number(snap.project.tracks[strip % track_count].mix.level) : "");
}

} // namespace melodee::move_screens
