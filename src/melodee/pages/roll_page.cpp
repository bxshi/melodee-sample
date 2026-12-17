// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// ROLL (B2 on a sequence page, or Seq held + B2): a piano roll of the
// selected track's pattern, read from its events (shell/roll.h); on a kit a
// lane per pad, numbered as the pads are (the kit's bank in view). Each
// note sits at its own tick for its own length, over bar lines, any number
// to a step. The cursor is a step of Q (the wheel: through each chord's
// notes, then the next step) and a pitch (Minus / Plus: the chord in the step, then a semitone);
// the note there is in focus, drawn white, and the cards edit it (K1 length,
// K2 velocity, K3 chance; B2 again the TRIG row: K1 a ratchet's hits, drawn
// along the note, K2 their velocity ramp, Shift + K2 a kit pad's pitch ramp).
// Shift + K3 ZOOM: the view's width, 16 steps of Q until set (shell/roll.h roll_view_steps).
// The cursor's tick is a quarter of Q or a note's start between (the wheel
// stops on each; turned fast it crosses empty ones, halting on notes); a pad
// writes there. The rows reach from the lowest note to
// the highest, down to 4 px each (shell/roll.h roll_fit); thinner rows keep
// the notes as plain bars and the note in focus shows its accent, Motion lock,
// condition and mute as header icons. The view scrolls with the cursor a step
// at a time; past the rows' floor dots on the top and bottom edges mark notes
// above and below it. Pads write
// their note at the cursor, NEW NOTE long, or focus it; Pad Bank moves their
// octave (Shift: down). Erase tapped alone deletes the note in focus. Push
// opens its sheet: Accent, Slide, Tie and Delete as cards, Accent lit. The
// wheel moves, Push does the card (the three switches stay open to see them
// change), B1 back; a pad or a pot closes it. With Seq Record on while
// playing, pads play in live.
// Shift + wheel marks notes one by one along the wheel's walk (drawn with a
// white outline). Shift let go, the marked notes take the controls: the wheel
// moves them a step of Q, Shift + wheel a row, Erase deletes, Mute mutes
// (drawn hollow; again plays them), Note Repeat steps their ratchet, K1 and
// K3 set all of them, K2 moves their velocities together; a Shift tap clears
// the marks.
#include "melodee/engine/engine_host.h"
#include "melodee/model/scales.h"
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/note_jobs.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/step_lane.h"
#include "melodee/ui/widgets.h"
#include <algorithm>

namespace melodee {
namespace {
using namespace ui;
constexpr float gutter = 23, ruler = 13, rows_height = roll_rows * 10.5f, view_width = roll_columns * 18.5f, label_h = 11.5f;
constexpr float thin_row = 7;    // thinner rows: plain bars, the marks in the header
constexpr float narrow_note = 6; // narrower notes (zoomed out) the same
constexpr float label_room = 34; // a ruler label's room
constexpr float line_room = 5;   // a grid line's room: closer lines are left out
enum SheetRow : uint8_t { RowAccent, RowSlide, RowTie, RowDelete, sheet_rows };

bool black(int key) { return (0x54A >> (key % 12)) & 1; } // C#, D#, F#, G#, A#

juce::String where(const Snapshot& s, uint32_t tick) {
    return juce::String(roll_position(tick, s.project.bar_ticks(s.track().pattern), s.project.beat_ticks(s.track().pattern), s.pattern.q()));
}

void draw(Paint& p, const Snapshot& s) {
    const auto& pattern = s.pattern;
    UiState ui = s.ui;
    const auto& track = s.track();
    const int lane = roll_lane(track); // 16 Levels on a kit: a row a pitch of its pad, as a synth's
    roll_follow(pattern, ui, lane); // the view onto the cursor, even when it came from another page
    auto c = colour_of(s);
    unsigned q = pattern.q(), cursor = roll_cursor(pattern, ui), first = roll_first(pattern, ui);
    unsigned bar = s.project.bar_ticks(s.track().pattern), beat = s.project.beat_ticks(s.track().pattern);
    const unsigned columns = roll_view_steps(pattern, ui); // Shift + K3's zoom: 16 until one is set
    const float column = view_width / float(columns);
    uint32_t from = first * q, to = (first + columns) * q, at_tick = roll_tick(pattern, ui, lane);
    const auto fit = roll_fit(pattern, ui, lane);
    const unsigned rows = fit.rows;
    const float row_h = rows_height / float(rows);
    const bool thin = row_h < thin_row;
    const int named_by = lane >= 0 ? levels_root_shift(s.project, track) : 0; // its rows named from its sample's note
    int focus = roll_focus(pattern, ui, lane), top_key = ui.roll_top;
    const Event* focused = focus >= 0 ? &pattern.events[size_t(focus)] : nullptr;

    const bool marks = roll_selection(ui, track.pattern); // Shift + wheel's marks (shell/roll.h)
    bool kit = lane < 0 && (track.engine == EngineKind::Sampler || drum_pads(track)); // lanes of pads, not keys (Drums pads too: 36 is A01)
    Header h = header_of(s);
    h.left.push_back(edit_pattern_chip(s));
    // What has the controls comes right after the clip's chip: the header draws two chips, and behind the note's name it
    // was cut (issue 198). With a state first (Seq Record armed), it takes the clip's place.
    auto holds = [&](HeaderItem it) {
        if (h.left.size() > 1) h.left.pop_back();
        h.left.push_back(std::move(it));
    };
    const unsigned marked = marks ? unsigned(roll_marked_events(pattern, ui).size()) : 0;
    if (ui.copying == UiState::Copying::Notes) holds(pill("COPY", c));                                           // Push pastes the marked notes
    else if (ui.roll_select) holds(pill(marked ? "SELECT " + juce::String(marked) : juce::String("SELECT"), c)); // a double Shift tap: Push marks notes
    else if (marked) holds(ui.roll_marking ? pill(juce::String(marked) + " SEL") : pill(juce::String(marked) + " SEL", c)); // grey while Shift still marks
    else if (ui.edit_loop && ui.edit_loop_track == ui.track) holds(pill("LOOP", c));                             // the bars in view play over and over
    if (!ui.recording) {
        if (focused && ui.held_note >= 0) h.left.push_back(pill("LOCK", c)); // its pad held: the pots lock it (roadmap P1)
        if (focused) { // where it sits: the place bar's; a slice hit's slice after its pad (issue 24)
            h.left.push_back(chip(Icon::Note, juce::String(lane >= 0 ? note_name(roll_row(*focused, lane) + named_by) : key_label(track, focused->key)) +
                                                  (focused->slice ? juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(int(focused->slice)) : juce::String()), c));
            if (thin || float(focused->length) / float(q) * column - 1 < narrow_note) { // rows too thin or the note too narrow for its own marks: here
                const bool kit_lane = track.engine == EngineKind::Sampler;
                if (focused->flags & step_accent) h.left.push_back(pill(Icon::Accent, "", c));
                if (lock_in(pattern, focused->tick, focused->tick + 1, kit_lane ? int(focused->key) - int(sampler_first_note) : -1)) h.left.push_back(pill(Icon::Motion, "", c));
                if (focused->condition != trig_always) h.left.push_back(pill(Icon::Ring, "", c));
                if (focused->flags & step_mute) h.left.push_back(pill(Icon::SpeakerOff, "", c));
            }
        } else h.left.push_back(pill("BAR " + juce::String(cursor * q / bar + 1) + " / " + juce::String((pattern.length + bar - 1) / bar)));
    }
    h.right.push_back(tag_of(s, ui.track));
    bool sheet = ui.sheet_open && focused;
    SoftKeys keys = seq_keys(s); // ROLL again: TRIG, the note's other cards
    if (sheet) keys = SoftKeys {{"BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}; // the cards: wheel and Push
    frame(p, s, keys, h);

    float top = zone::picture_y + ruler, height = rows_height, right = gutter + columns * column;
    auto x_of = [&](uint32_t tick) { return gutter + (float(tick) - float(from)) / float(q) * column; };
    // The ruler: a label over each step where a step has room for one (bar.beat.step), else over each beat
    // (bar.beat), else over each bar (its number), each a label's room from the last.
    const uint32_t each = column >= label_room ? q : float(beat) / float(q) * column >= label_room ? beat : bar;
    // The cursor's own place over it, whatever the zoom (issue 198); the ruler's labels keep clear of it.
    const float cursor_label = std::min(x_of(at_tick), zone::width - label_room - 8);
    p.text(where(s, at_tick), cursor_label + 2, zone::picture_y, label_room + 6, 13, plain(c, type::small, Weight::SemiBold));
    float last_label = -100;
    for (unsigned k = 0; k < columns; ++k) {
        uint32_t tick = (first + k) * q;
        if (tick % each || gutter + k * column < last_label + label_room) continue;
        if (std::abs(gutter + k * column - cursor_label) < label_room + 4) continue;
        last_label = gutter + k * column;
        juce::String label = each == bar ? juce::String(tick / bar + 1) : juce::String(roll_position(tick, bar, beat, each == q ? q : beat));
        p.text(label, last_label + 2, zone::picture_y, label_room + 6, 13, plain(colour::mid, type::small, Weight::SemiBold));
    }
    // Between the rows: a line the panel's 16-bit colour still shows in every palette, as the two shades are (issue 198).
    p.fill(0, top, zone::width, height, colour::dim.withAlpha(0.75f));
    for (unsigned r = 0; r < rows; ++r) {
        int key = top_key - int(r);
        bool shade = kit ? (key - int(sampler_first_note)) / 4 % 2 != 0 : key + named_by >= 0 && black(key + named_by); // a kit: pads in fours
        p.fill(0, top + r * row_h, zone::width, row_h - 0.5f, shade ? colour::quiet : colour::surf);
    }
    // The rows' names, each a label's height clear of the others, so thin rows name fewer: first the cursor's pad and
    // the root and C, then the rest. A kit: the pads' numbers in their bank; a synth: names on C, F, G and A.
    std::vector<float> named_at;
    auto name_row = [&](unsigned r, const juce::String& text, juce::Colour colour) {
        float mid = top + (float(r) + 0.5f) * row_h;
        for (float y : named_at) if (std::abs(y - mid) < label_h) return;
        named_at.push_back(mid);
        p.text(text, 0, mid - label_h / 2 - 0.5f, gutter - 4, label_h + 1, plain(colour, type::small, Weight::SemiBold), juce::Justification::centredRight);
    };
    int root = int(s.project.root % 12);
    for (int pass = 0; pass < 2; ++pass) {
        for (unsigned r = 0; r < rows; ++r) {
            int key = top_key - int(r);
            if (kit) {
                int pad = key - int(sampler_first_note);
                bool first_pass = key == int(ui.roll_key);
                if (pad >= 0 && first_pass == (pass == 0)) name_row(r, juce::String(pad % 16 + 1), first_pass ? c : colour::dim);
                continue;
            }
            key += named_by;
            if (key < 0) break;
            int pitch = key % 12;
            bool first_pass = pitch == root || pitch == 0;
            bool named = first_pass || ((pitch == 5 || pitch == 7 || pitch == 9) && std::abs(pitch - root) > 1 && std::abs(pitch - root) < 11);
            if (black(key) || !named || first_pass != (pass == 0)) continue;
            name_row(r, note_name(key), pitch == root ? c : colour::dim);
        }
    }
    p.fill(gutter - 1, top, 1, height, colour::line);
    // The grid: bars, beats and steps, each where its lines have room; zoomed in, the wheel's quarter stops too.
    const float beat_w = float(beat) / float(q) * column, bar_w = float(bar) / float(q) * column;
    for (unsigned k = 1; k < columns; ++k) {
        uint32_t tick = (first + k) * q;
        bool on_bar = tick % bar == 0, on_beat = tick % beat == 0;
        if (on_bar ? bar_w < line_room : on_beat ? beat_w < line_room : column < line_room) continue;
        p.fill(gutter + k * column, top, on_beat ? 1 : 0.5f, height, on_bar ? colour::mid.withAlpha(0.45f) : on_beat ? colour::line : colour::bg);
    }
    if (column / float(roll_quarters) >= 2 * line_room)
        for (unsigned k = 0; k < columns; ++k)
            for (unsigned n = 1; n < roll_quarters; ++n)
                p.fill(gutter + (float(k) + float(n) / float(roll_quarters)) * column, top, 0.5f, height, colour::line.withAlpha(0.8f));
    // The cursor: its step's column, its tick's quarter of it brighter, and its pitch's row (a pixel at least).
    if (cursor >= first && cursor < first + columns) {
        p.fill(gutter + (cursor - first) * column, top, std::max(column, 1.0f), height, c.withAlpha(0.07f));
        p.fill(x_of(at_tick), top, std::max(column / float(roll_quarters), 1.0f), height, c.withAlpha(0.2f));
    }
    int cursor_row = top_key - int(ui.roll_key);
    if (cursor_row >= 0 && cursor_row < int(rows)) p.fill(gutter, top + cursor_row * row_h, right - gutter, row_h - 0.5f, c.withAlpha(0.09f));
    // The notes, each at its own tick and for its own length; those above or below the rows are dots on the edge.
    constexpr float dot_room = 4; // a dot to a column, or zoomed out to each 4 px
    const float dot_w = std::max(column, dot_room);
    std::array<uint8_t, size_t(view_width / dot_room) + 1> above {}, below {};
    auto dot_at = [&](uint32_t tick) { return std::min(size_t((x_of(tick) - gutter) / dot_w), above.size() - 1); };
    for (size_t n = 0; n < pattern.events.size(); ++n) {
        const auto& e = pattern.events[n];
        if (e.tick >= pattern.length) break;
        uint32_t end = std::min<uint32_t>(e.tick + e.length, pattern.length);
        if (end <= from || e.tick >= to) continue;
        int row = roll_row(e, lane);
        if (row < 0) continue; // another pad's, under 16 Levels
        int r = top_key - row;
        if (r < 0 || r >= int(rows)) {
            if (e.tick >= from) (r < 0 ? above : below)[dot_at(e.tick)] = 1;
            continue;
        }
        const float inset = thin ? 0.5f : 1.0f;
        float x = std::max(x_of(e.tick), gutter) + 1, xe = std::min(x_of(end), right + 1), y = top + r * row_h + inset;
        float w = std::max(xe - x - 1, 2.0f), hgt = std::max(row_h - inset * 2 - 0.5f, 1.5f);
        bool on = int(n) == focus, muted = e.flags & step_mute, marked = marks && roll_is_marked(pattern, ui, n);
        unsigned hits = e.hits();
        if (muted && thin) { // kept, not played: dim (no room for hollow)
            p.fill(x, y, w, hgt, on ? colour::text.withAlpha(0.5f) : c.withAlpha(0.25f), 1);
        } else if (muted) { // kept, not played: hollow
            p.ring(x, y, w, hgt, on ? colour::text : c.withAlpha(0.6f), 2.5f, 1.0f);
        } else if (hits == 1) {
            p.fill(x, y, w, hgt, on ? colour::text : c.withAlpha(0.4f + e.velocity / 127.0f * 0.6f), 2.5f);
        } else { // a ratchet: its hits along the note, each as strong as it plays (the ramp)
            float each = float(e.length) / float(hits) / float(q) * column;
            for (unsigned k = 0; k < hits; ++k) {
                float hx = x_of(e.tick) + 1 + k * each, hxe = std::min(hx + std::max(each - 1.0f, 1.0f), right + 1);
                if (hxe <= gutter || hx >= right + 1) continue;
                hx = std::max(hx, gutter + 1);
                float v = e.hit_velocity(e.velocity, k) / 127.0f;
                p.fill(hx, y, std::max(hxe - hx, 1.0f), hgt, on ? colour::text : c.withAlpha(0.4f + v * 0.6f), 1.5f);
            }
        }
        if (on) p.ring(x - 1, y - 1, w + 2, hgt + 2, c, 3, 1.2f);
        else if (marked) p.ring(x - 1, y - 1, w + 2, hgt + 2, colour::text, 3, 1.2f);
        bool kit_lane = track.engine == EngineKind::Sampler;
        if (thin) continue; // the marks: in the header for the note in focus
        if (w > 6 && lock_in(pattern, e.tick, e.tick + 1, kit_lane ? int(e.key) - int(sampler_first_note) : -1)) // a Motion lock on it
            p.fill(x + 1, y + 1, 3, 3, on ? c : colour::bg, 0.5f);
        if (e.condition != trig_always && w > 8) // a trig condition: a ring at its end
            p.ring(x + w - 6, y + hgt / 2 - 2.5f, 5, 5, on ? c : colour::bg, 2.5f, 1.2f);
        if ((e.flags & step_accent) && w > 6) p.fill(x + 1.5f, y + 1.5f, 2, hgt - 3, on ? c : colour::bg, 1);
    }
    for (size_t k = 0; k < above.size() && float(k) * dot_w < view_width; ++k) {
        float cx = gutter + float(k) * dot_w + dot_w / 2;
        if (above[k]) p.circle(cx, top + 2, 1.8f, colour::mid);
        if (below[k]) p.circle(cx, top + height - 2.5f, 1.8f, colour::mid);
    }
    if (s.playing && pattern.length) {
        uint32_t at = uint32_t(s.position % pattern.length);
        if (at >= from && at < to) p.fill(x_of(at), top - 3, 1, height + 3, colour::text);
    }
    // Where the view sits: the whole pattern along the bottom with its notes, pitch along the right edge.
    float tw = zone::width - gutter - 3, by = top + height + 3.5f;
    p.fill(gutter, by, tw, 2, colour::line, 1);
    for (const auto& e : pattern.events) {
        if (e.tick >= pattern.length) break;
        if (roll_row(e, lane) < 0) continue;
        p.fill(gutter + tw * float(e.tick) / float(pattern.length), by, 1, 2, colour::dim);
    }
    float steps = float(pattern.steps());
    p.fill(gutter + tw * first / steps, by, tw * std::min<float>(columns, steps) / steps, 2, colour::mid.withAlpha(0.7f), 1);
    if (!fit.all) { // past the rows' floor: where the rows sit in pitch
        float place = std::clamp((top_key - 12) / 115.0f, 0.0f, 1.0f);
        p.fill(zone::width - 3, top, 2, height, colour::line, 1);
        p.fill(zone::width - 3, top + height * (1 - place) * 0.74f, 2, height * 0.26f, colour::mid, 1);
    }

    if (sheet) { // the note's jobs as cards: the wheel moves, Push does it (Accent first)
        CardSheet m;
        m.chip = "NOTE"; m.chip_colour = c; m.accent = c;
        m.title = juce::String(lane >= 0 ? note_name(roll_row(*focused, lane) + named_by) : key_label(track, focused->key)) + juce::String::fromUTF8(" \xc2\xb7 ") +
                  (focused->slice ? juce::String(int(focused->slice)) + juce::String::fromUTF8(" \xc2\xb7 ") : juce::String()) + where(s, focused->tick);
        auto flag = [&](uint8_t f) { return bool(focused->flags & f); };
        m.items[RowAccent] = card_toggle(Icon::Accent, "ACCENT", flag(step_accent));
        m.items[RowSlide] = card_toggle(Icon::Slide, "SLIDE", flag(step_slide));
        m.items[RowTie] = card_toggle(Icon::Tie, "TIE TO NEXT", flag(step_tie));
        m.items[RowDelete] = card_item(Icon::Trash, "DELETE NOTE", "", false, true);
        m.count = sheet_rows; m.current = ui.sheet_row % sheet_rows;
        card_sheet(p, m);
    }
}

void pad(Context& c, unsigned pad, uint8_t velocity, bool down) {
    if (down && c.ui.erase) { // Erase + pad: every note of its key, once B3 says so (as on Step Edit)
        c.ui.sheet_open = false;
        int key = pad_key(c.project, c.track(), pad);
        if (c.track().used() && key >= 0) ask(c, UiState::Ask::EraseKeyEvents, key);
        return;
    }
    c.play_pad(pad, velocity, down);
    if (!down && c.ui.held_note == int(pad)) c.ui.held_note = -1; // its cards back from the locks
    if (c.ui.roll_pad_wrote == int(pad)) c.ui.roll_pad_wrote = -1; // a new press, or let go: its note stays
    if (!down || !c.track().used()) return;
    if (c.ui.sheet_open) c.ui.sheet_open = false; // a pad leaves the sheet and does its job
    if (c.ui.recording && c.host.playing()) return; // played in live by Seq Record
    const auto& t = c.track();
    const int lane = roll_lane(t);
    if (lane >= 0) { // 16 Levels on a kit: its pad at this pad's pitch, velocity and cutoff, as Seq Record keeps it
        auto level = levels_of(c.project, t, pad);
        if (level.none) return; // Zones: a pad past the instrument's last key
        roll_play(c, lane, uint8_t(level.velocity ? level.velocity : velocity), level.semitones, level.cutoff);
    } else {
        int v = t.layout == PadLayout::Levels ? level_velocity(pad) : velocity;
        const size_t before = c.pattern().events.size();
        roll_play(c, pad_key(c.project, t, pad), uint8_t(v));
        if (c.pattern().events.size() > before) { // written: Shift while it is held takes it back (issue 110)
            int at = roll_focus(c.pattern(), c.ui, lane);
            if (at >= 0) {
                const auto& e = c.pattern().events[size_t(at)];
                c.ui.roll_pad_wrote = int8_t(pad);
                c.ui.roll_wrote = {e.tick, e.key, e.pitch};
            }
        }
    }
    if (roll_focus(c.pattern(), c.ui, lane) >= 0) c.ui.held_note = int8_t(pad); // held on its note: the pots lock it (roadmap P1)
}

void wheel(Context& c, int delta) {
    if (c.ui.sheet_open) {
        c.ui.sheet_row = uint8_t(std::clamp<int>(c.ui.sheet_row + delta, 0, int(sheet_rows) - 1));
        return;
    }
    if (roll_selection_wheel(c, delta)) return; // Shift: marks notes; marked, the wheel moves them (Shift: their pitch)
    if (seq_following(c)) return;               // Settings > SEQ > Follow has the cursor while it plays
    roll_step(c.pattern(), c.ui, delta, roll_lane(c.track()), roll_wheel_gain(c, delta)); // fast: over empty stops
}

void do_row(Context& c) {
    switch (c.ui.sheet_row % sheet_rows) {
    case RowAccent: roll_flag(c, step_accent); break;
    case RowSlide: roll_flag(c, step_slide); break;
    case RowTie: roll_flag(c, step_tie); break;
    case RowDelete: c.ui.sheet_open = false; roll_erase(c); break;
    default: break;
    }
}

void push(Context& c) {
    if (c.ui.sheet_open) { do_row(c); return; }
    if (roll_pick(c)) return;  // SELECT: Push marks or unmarks the note in focus
    if (roll_paste(c)) return; // Shift + Erase copied the marked notes: here they go
    if (roll_focus(c.pattern(), c.ui, roll_lane(c.track())) < 0) { c.notice(ui::Icon::Ban, "No note here"); return; }
    c.ui.sheet_open = true;
    c.ui.sheet_row = RowAccent; // the likely job lit
}

void soft(Context& c, int key) {
    if (c.ui.sheet_open) { // the cards: B1 BACK; the wheel and Push do the rest
        if (key == 0) c.ui.sheet_open = false;
        return;
    }
    if (key == 1) { c.ui.trig_cards = !c.ui.trig_cards; return; } // ROLL again: the note's TRIG cards, or back
    seq_hub_soft(c, key);
}

void pitch(Context& c, int way) {
    if (c.ui.sheet_open) { wheel(c, way); return; }
    if (!c.ui.roll_select && roll_marks_octave(c, way)) return; // the marked notes an octave (SELECT: −/+ walk)
    roll_pitch(c.pattern(), c.ui, way, roll_lane(c.track()));
}
} // namespace

const PageSpec roll_page {draw, pad, wheel, push, soft, pitch};

} // namespace melodee
