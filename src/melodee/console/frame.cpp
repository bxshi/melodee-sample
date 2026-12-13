// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/console/frame.h"
#include "melodee/shell/menu.h"
#include "melodee/pages/page.h"
#include "melodee/shell/roll.h"
#include "melodee/ui/glyphs.h"
#include "melodee/ui/paint.h"
#include "runtime/screen.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace melodee::console {
namespace {

using namespace melodee::ui;

constexpr uint8_t arm_up = 1, arm_down = 2, arm_left = 4, arm_right = 8, arms_all = 15;
// The card strip's cards (ui/knobs.cpp): 100 x 46, 6 px in, 4 px apart, 3 px under the strip's top.
constexpr float card_top = zone::knobs_y + 3, card_h = 46, card_w = (zone::width - 2 * zone::pad - 2 * 4) / 3.0f;
float card_x(unsigned n) { return zone::pad + n * (card_w + 4); }

void add(std::array<Hint, hint_max>& out, unsigned& n, juce::String keys, uint8_t arms, juce::String verb) {
    if (n < hint_max && verb.isNotEmpty()) out[n++] = {std::move(keys), arms, std::move(verb)};
}

juce::String tidy(const juce::String& label) { // a card's or key's name as a verb: "LEVEL" -> "Level"
    auto t = label.trim();
    return t.isEmpty() ? t : t.substring(0, 1).toUpperCase() + t.substring(1).toLowerCase();
}

} // namespace

unsigned hints(const Snapshot& s, const View& v, const SoftRow& row, const std::array<juce::String, 3>& keys,
               const std::array<juce::String, 3>& cards, std::array<Hint, hint_max>& out) {
    unsigned n = 0;
    const auto& ui = s.ui;
    if (v.layer == Layer::Live) { // the pads' keys are on the pads drawn over the cards (live_pads)
        const bool high = v.half != 0;
        add(out, n, "L1", 0, high ? "Pads 1-8" : "Pads 9-16");
        add(out, n, "L2", 0, "Bank, held: erase");
        add(out, n, "R1 R2", 0, "Repeat, mute");
        add(out, n, "STICKS", 0, "Bend, Pad FX");
        add(out, n, "F1", 0, s.playing ? "Stop" : "Play");
        add(out, n, "START", 0, "Nav");
        return n;
    }
    if (v.tabs) {
        add(out, n, {}, arm_up | arm_down, "Page");
        add(out, n, "L1 R1", 0, "Let go: open");
        return n;
    }
    if (v.help) {
        add(out, n, "L3", 0, "Close");
        add(out, n, "B", 0, "Close");
        return n;
    }
    if (v.actions) {
        add(out, n, {}, arm_up | arm_down, "Move");
        add(out, n, "A", 0, v.select ? "Shift job" : "Do it");
        add(out, n, "SELECT", 0, "Shift");
        add(out, n, "B", 0, "Close");
        return n;
    }
    if (v.grid) { // L2 / R2 held: the tracks
        add(out, n, {}, arms_all, "Track");
        add(out, n, "L2 R2", 0, "Let go: pick");
        return n;
    }
    const bool steps_page = ui.page == PageId::StepEdit && ui.sounds_step < 0;
    if (v.select && v.zone == Zone::Soft && !v.actions) { // the soft row's Shift layer, as the page draws it
        add(out, n, "A", 0, tidy(keys[v.soft % 3]));
        add(out, n, {}, arm_left | arm_right, "Undo redo");
        add(out, n, "B", 0, "Erase");
        add(out, n, "F1", 0, "Continue");
        return n;
    }
    if (v.select) {
        add(out, n, {}, arm_left | arm_right, "Undo redo");
        add(out, n, {}, arm_up | arm_down, steps_page ? juce::String(s.track().engine == EngineKind::Sampler ? "Bank" : "Octave")
                                                      : juce::String::fromUTF8("+ \xe2\x88\x92"));
        add(out, n, "A", 0, steps_page ? "Copy step" : "Copy");
        add(out, n, "B", 0, steps_page ? "Clear step" : "Erase");
        add(out, n, "L2 R2", 0, "Clip");
        add(out, n, "F1", 0, "Continue");
        add(out, n, "F2", 0, "Sample rec");
        add(out, n, "MENU", 0, "Tempo");
        return n;
    }
    if (ui.menu == menu_go_view) {
        add(out, n, {}, arms_all, "Move");
        add(out, n, "A", 0, "Open");
        add(out, n, "B", 0, "Close");
        add(out, n, "L1 R1", 0, "Here: page jobs");
        return n;
    }
    if (ui.menu) {
        add(out, n, {}, arm_up | arm_down, "Move");
        add(out, n, "A", 0, ui.menu == menu_learn_view ? "Start" : "Do it");
        add(out, n, "B", 0, "Back");
        add(out, n, "L1 R1", 0, "Here, Go");
        return n;
    }
    if (ui.ask != UiState::Ask::None) {
        add(out, n, {}, arm_left | arm_right, "Pick");
        add(out, n, "A", 0, "Answer");
        add(out, n, "B", 0, "Cancel");
        return n;
    }
    if (ui.name.open()) { // the keyboard (console/profiles.cpp name_key)
        add(out, n, {}, arms_all, "Key");
        add(out, n, "A", 0, "Type");
        add(out, n, "B", 0, "Delete, held: cancel");
        add(out, n, "L1 R1", 0, "Cursor");
        add(out, n, "SELECT", 0, "Aa");
        add(out, n, "R", 0, "Suggest");
        add(out, n, "X", 0, "Save");
        return n;
    }
    if (ui.exit_open || ui.history || ui.colour_sheet || ui.levels_sheet) {
        add(out, n, {}, arms_all, "Pick");
        add(out, n, "A", 0, "OK");
        add(out, n, "B", 0, "Back");
        return n;
    }
    const juce::String card = v.card > 2 ? juce::String("Fader") : tidy(cards[v.card % 3]);
    if (steps_page) { // Step Edit (console/profiles.cpp)
        const bool kit = s.track().engine == EngineKind::Sampler;
        if (v.clip) {
            add(out, n, {}, arm_left | arm_right, "Step");
            add(out, n, "A", 0, "Paste");
            add(out, n, "B", 0, "Cancel");
            return n;
        }
        if (v.a_held) {
            add(out, n, {}, arm_up | arm_down, kit ? "Pad" : "Pitch");
            add(out, n, {}, arm_left | arm_right, "Length");
            add(out, n, "R", 0, card.isEmpty() ? card : "Lock " + card);
            return n;
        }
        add(out, n, {}, arm_left | arm_right, "Step");
        add(out, n, {}, arm_up | arm_down, "Lane");
        add(out, n, "A", 0, s.ui.step_pads() ? "Step on/off" : "Write");
        add(out, n, "Y", 0, "Hear");
        add(out, n, "R", 0, card);
        if (row.cycle_key() >= 0) add(out, n, "L1 R1", 0, "Sets");
        add(out, n, "X", 0, "Actions");
        add(out, n, "B", 0, "Back");
        return n;
    }
    if (ui.page == PageId::Roll) {
        if (ui.sheet_open) {
            add(out, n, {}, arm_up | arm_down, "Pick");
            add(out, n, "A", 0, "Do");
            add(out, n, "B", 0, "Back");
            return n;
        }
        if (v.marking) {
            add(out, n, {}, arm_left | arm_right, "Mark");
            add(out, n, "Y", 0, "Let go: done");
            return n;
        }
        add(out, n, {}, arm_left | arm_right, "Step");
        add(out, n, {}, arm_up | arm_down, "Pitch");
        add(out, n, "A", 0, roll_focus(s.pattern, s.ui, roll_lane(s.track())) >= 0 ? "Note" : "Write");
        add(out, n, "Y", 0, "Mark, hear");
        add(out, n, "R", 0, card);
        add(out, n, "X", 0, "Actions");
        add(out, n, "L2 R2", 0, "Track");
        add(out, n, "B", 0, "Back");
        return n;
    }
    if ((ui.page == PageId::Patterns || ui.page == PageId::Scenes) && !ui.sheet_open && row.cells_drawn && v.clip) {
        add(out, n, {}, arms_all, "Move");
        add(out, n, "A", 0, "Paste here");
        add(out, n, "B", 0, "Cancel");
        return n;
    }
    if ((ui.page == PageId::Patterns || ui.page == PageId::Scenes) && !ui.sheet_open && row.cells_drawn) {
        add(out, n, {}, arms_all, "Move");
        add(out, n, "A", 0, "Launch");
        add(out, n, "R", 0, card);
        add(out, n, "L1 R1", 0, "Tabs");
        add(out, n, "L2 R2", 0, "Track");
        add(out, n, "X", 0, "Actions");
        add(out, n, "B", 0, "Back");
        return n;
    }
    // The mixer, Song, Chop, the Looper (console/profiles.cpp page_key).
    if (v.zone == Zone::Picture && !ui.sheet_open) {
        if (ui.page == PageId::Mixer) {
            add(out, n, {}, arm_left | arm_right, "Channel");
            add(out, n, {}, arm_up | arm_down, "Row");
            add(out, n, "A", 0, "Do");
            add(out, n, "Y", 0, ui.mixer_bank ? "Tracks" : "Others");
            add(out, n, "R", 0, card);
            add(out, n, "L1 R1", 0, "Block");
            add(out, n, "X", 0, "Actions");
            add(out, n, "B", 0, "Back");
            return n;
        }
        if (ui.page == PageId::Song && !ui.song_export && !ui.jam_sheet) {
            add(out, n, {}, arm_left | arm_right, "Bar");
            add(out, n, {}, arm_up | arm_down, "Lane");
            add(out, n, "A", 0, "Do");
            add(out, n, "R", 0, card);
            add(out, n, "X", 0, "Split, loop");
            add(out, n, "B", 0, "Back");
            return n;
        }
        if (ui.page == PageId::Chop) {
            add(out, n, {}, arm_left | arm_right, "Slice");
            add(out, n, "Y", 0, "Play it");
            add(out, n, "R", 0, card.isEmpty() ? juce::String("Cut") : card);
            add(out, n, "A", 0, "To pads");
            add(out, n, "X", 0, "Actions");
            add(out, n, "B", 0, "Back");
            return n;
        }
        if (ui.page == PageId::Looper) {
            add(out, n, {}, arm_left | arm_right, "Loop");
            add(out, n, "A", 0, "Rec, play");
            add(out, n, "Y", 0, "Play, stop");
            add(out, n, {}, arm_down, "Undo, redo");
            add(out, n, "R", 0, card);
            add(out, n, "X", 0, "Actions");
            add(out, n, "B", 0, "Back");
            return n;
        }
    }
    // Lists (console/profiles.cpp list_key).
    if (v.zone == Zone::Picture && !ui.sheet_open && !ui.settings_look) {
        const bool browser = ui.page == PageId::Samples && !ui.browse.up();
        const bool door = ui.page == PageId::SettingsPage && ui.settings_in;
        const bool listed = (ui.page == PageId::Project && ui.project_list) || ui.page == PageId::PluginPresets;
        if (browser || door || listed || ui.page == PageId::Sounds) {
            add(out, n, {}, arm_up | arm_down, "Row");
            if (door) {
                add(out, n, {}, arm_left | arm_right, "Value");
                add(out, n, "X", 0, "Actions");
                add(out, n, "B", 0, "Doors");
                return n;
            }
            if ((browser && !s.files_top) || listed) add(out, n, {}, arm_left, "Up");
            if (browser || listed) add(out, n, {}, arm_right, "Open");
            add(out, n, "A", 0, ui.page == PageId::Project ? "Open" : "Load");
            if (ui.page != PageId::Project) add(out, n, "Y", 0, "Hear");
            add(out, n, "X", 0, "Actions");
            add(out, n, "B", 0, "Back");
            return n;
        }
    }
    const bool tabs = row.cycle_key() >= 0 || (row.active >= 0 && (ui.page == PageId::Stage || ui.page == PageId::Scenes
                                                                    || ui.page == PageId::Patterns || ui.page == PageId::Mixer));
    switch (v.zone) {
    case Zone::Soft:
        add(out, n, {}, arm_left | arm_right, "Keys");
        add(out, n, "A", 0, tidy(keys[v.soft % 3]));
        add(out, n, {}, arm_down, "Page");
        add(out, n, "X", 0, "Actions");
        add(out, n, "MENU", 0, "Places");
        add(out, n, "B", 0, "Back");
        break;
    case Zone::Cards:
        add(out, n, {}, arm_left | arm_right, "Card");
        add(out, n, "A", arm_up | arm_down, "Step");
        add(out, n, "R", 0, card);
        add(out, n, "R3", 0, "Next card");
        add(out, n, {}, arm_up, "Page");
        add(out, n, "B", 0, "Back");
        break;
    case Zone::Picture:
        add(out, n, {}, arms_all, "Move");
        add(out, n, "A", 0, "Do");
        add(out, n, "R", 0, card);
        add(out, n, "X", 0, "Actions");
        if (tabs) add(out, n, "L1 R1", 0, "Tabs");
        add(out, n, "L2 R2", 0, "Track");
        add(out, n, "MENU", 0, "Places");
        add(out, n, "B", 0, "Back");
        break;
    }
    return n;
}

namespace {

// The D-pad as a cross `size` across, its top left at x, y, the arms in `arms` lit (the font has no arrows).
void dpad_icon(Paint& p, float x, float y, float size, uint8_t arms, juce::Colour ink, juce::Colour fill) {
    p.fill(x, y, size, size, fill, size / 4);
    const float c = size / 2, arm = size * 0.23f, t = size * 0.18f;
    auto lit = [&](uint8_t a) { return (arms & a) ? ink : colour::dim; };
    p.fill(x + c - t / 2, y + c - arm - t / 2, t, arm, lit(arm_up), t * 0.3f);
    p.fill(x + c - t / 2, y + c + t / 2, t, arm, lit(arm_down), t * 0.3f);
    p.fill(x + c - arm - t / 2, y + c - t / 2, arm, t, lit(arm_left), t * 0.3f);
    p.fill(x + c + t / 2, y + c - t / 2, arm, t, lit(arm_right), t * 0.3f);
}

// A key as the hint bar draws it, its top left at x, y; returns its width.
float key_chip(Paint& p, const Hint& h, float x, float y, bool draw) {
    constexpr float size = 28;
    const auto ink = colour::text, fill = colour::raised;
    float w = 0;
    if (h.keys.isNotEmpty()) {
        const bool round = h.keys.length() == 1;
        const auto style = caps_text(ink, round ? 17.0f : 15.0f);
        w = round ? size : p.width(h.keys, style) + 18;
        if (draw) {
            if (round) p.circle(x + size / 2, y + size / 2, size / 2, fill);
            else p.fill(x, y, w, size, fill, 7);
            p.text(h.keys, x, y, w, size, style, juce::Justification::centred);
        }
    }
    if (h.arms) { // the D-pad: a cross, its acting arms lit
        const float dx = x + w + (w > 0 ? 4 : 0);
        if (draw) dpad_icon(p, dx, y, size, h.arms, ink, fill);
        w += (w > 0 ? 4 : 0) + size;
    }
    return w;
}

void hint_bar(Paint& p, const DisplayCanvas& canvas, float top, const Snapshot& s, const View& v, const std::array<Hint, hint_max>& list, unsigned count) {
    const float h = float(canvas.height) - top;
    p.fill(0, top, float(canvas.width), h, colour::bg);
    p.fill(0, top, float(canvas.width), 1, colour::dim);
    const auto verb = plain(colour::sec, 18, Weight::Medium);
    const float chip_y = top + (h - 28) / 2;
    std::array<float, hint_max> widths {};
    float total = 0, lead = 0;
    if (v.layer == Layer::Live) lead = p.width("LIVE", caps_text(colour::bg, 15)) + 22 + 24;
    for (unsigned k = 0; k < count; ++k) {
        widths[k] = key_chip(p, list[k], 0, 0, false) + 8 + p.width(list[k].verb, verb);
        total += widths[k];
    }
    const float room = float(canvas.width) - 2 * 16 - lead;
    while (count > 1 && total + 14 * float(count - 1) > room) total -= widths[--count]; // the last ones that do not fit
    const float gap = count > 1 ? std::clamp((room - total) / float(count - 1), 14.0f, 56.0f) : 0;
    float x = 16 + lead + std::max(0.0f, (room - total - gap * float(count ? count - 1 : 0)) / 2);
    if (v.layer == Layer::Live) { // the layer, first: LIVE in the track's colour
        const auto style = caps_text(colour::bg, 15);
        const float w = p.width("LIVE", style) + 22;
        p.fill(16, chip_y, w, 28, track_colour(s.ui.track), 7);
        p.text("LIVE", 16, chip_y, w, 28, style, juce::Justification::centred);
    }
    for (unsigned k = 0; k < count; ++k) {
        const float kw = key_chip(p, list[k], x, chip_y, true);
        p.text(list[k].verb, x + kw + 8, top, widths[k] - kw - 8 + 1, h, verb);
        x += widths[k] + gap;
    }
}

void margins(Paint& p, const DisplayCanvas& canvas, float bottom, const Snapshot& s, Levels levels) {
    const float left = float(canvas.x), right = float(canvas.x + zone::width * canvas.scale);
    if (left >= 16) { // the track's colour
        p.fill(left / 2 - 5, 20, 10, bottom - 40, colour::bg);
        p.fill(left / 2 - 3, 24, 6, bottom - 48, track_colour(s.ui.track), 3);
    }
    if (float(canvas.width) - right < 16) return;
    auto fraction = [](float peak) { // -48..0 dB
        if (peak <= 0.0001f) return 0.0f;
        return std::clamp((20.0f * std::log10(peak) + 48.0f) / 48.0f, 0.0f, 1.0f);
    };
    const float top = 120, h = bottom - 24 - top;
    const float mid = (right + float(canvas.width)) / 2;
    p.fill(mid - 10, top - 2, 21, h + 4, colour::bg);
    for (int side = 0; side < 2; ++side) {
        const float x = mid - 7 + side * 9, f = fraction(side ? levels.right : levels.left);
        p.fill(x, top, 5, h, colour::surf, 2.5f);
        if (f <= 0) continue;
        const float peak = side ? levels.right : levels.left;
        const auto c = peak >= 0.944f ? colour::rec : peak >= 0.5f ? juce::Colour(0xffe0b341) : colour::play; // -0.5 dB, -6 dB
        p.fill(x, top + h * (1 - f), 5, h * f, c, 2.5f);
    }
}

// The Actions sheet over the page, at 320 x 240: the jobs as rows, the one in focus lit.
void actions_sheet(Paint& p, const Snapshot& s, const View& v) {
    const auto accent = track_colour(s.ui.track);
    constexpr float x = 6, y = 24, w = zone::width - 12, head = 20, row = 26;
    constexpr int rows = 7;
    p.fill(0, zone::header_y, zone::width, zone::height - zone::header_y, colour::bg);
    p.fill(x, y, w, head + rows * row + 4, colour::surf, 4);
    p.text("ACTIONS", x + 8, y, 120, head, caps_text(colour::sec));
    if (v.select) p.text("SHIFT", x + 72, y, 60, head, caps_text(accent));
    const juce::String count = juce::String(v.action + 1) + " / " + juce::String(v.list.count);
    p.text(count, x, y, w - 8, head, plain(colour::mid, type::small), juce::Justification::centredRight);
    for (int r = 0; r < rows; ++r) {
        const unsigned at = unsigned(v.action_top) + unsigned(r);
        if (at >= v.list.count) break;
        const auto& item = v.list.items[at];
        const float ry = y + head + float(r) * row;
        const bool lit = at == v.action;
        if (lit) p.fill(x + 3, ry + 1, w - 6, row - 2, accent, 3);
        const auto name_colour = lit ? colour::bg : item.danger ? colour::rec : colour::text;
        const auto key_colour = lit ? colour::bg : colour::mid;
        const juce::String key = juce::String::fromUTF8(item.key);
        const auto key_style = caps_text(key_colour, type::small);
        const float kw = key.isEmpty() ? 0 : p.width(key, key_style);
        const juce::String name = juce::String::fromUTF8(item.name.data());
        p.text(name, x + 10, ry, w - 30 - kw, row, p.fit(name, caps_text(name_colour, type::list), w - 30 - kw, type::floor));
        if (kw > 0) p.text(key, x + w - 10 - kw, ry, kw + 1, row, key_style);
    }
}

SoftRow row_of(const ControlsSeen& seen) {
    SoftRow row;
    row.drawn = seen.keys_drawn;
    row.active = seen.active;
    row.dots = seen.dots;
    row.dot_at = seen.dot_at;
    row.toggles = seen.toggles;
    for (size_t k = 0; k < 3; ++k) {
        row.labelled[k] = seen.keys[k].isNotEmpty();
        seen.keys[k].copyToUTF8(row.labels[k].data(), row.labels[k].size() - 1);
    }
    row.cells_drawn = seen.cells_drawn;
    for (size_t n = 0; n < 16; ++n) {
        const auto r = seen.cells[n].toNearestInt();
        row.cells[n] = {int16_t(r.getX()), int16_t(r.getY()), int16_t(r.getWidth()), int16_t(r.getHeight())};
    }
    return row;
}

// A hint's keys at x, y in a row `h` high: the key's name, then the D-pad with its acting arms lit.
void hint_keys(Paint& p, const Hint& hint, float x, float y, float h, juce::Colour ink) {
    float w = 0;
    if (hint.keys.isNotEmpty()) {
        const auto style = caps_text(ink, type::small);
        w = p.width(hint.keys, style) + 3;
        p.text(hint.keys, x, y, w + 1, h, style);
    }
    if (hint.arms) dpad_icon(p, x + w, y + 2, h - 4, hint.arms, ink, colour::raised);
}

// L3: the page's whole map over it, at 320 x 240: what each key does on what has focus, and with Select held, then
// the keys that act on every page.
void help_sheet(Paint& p, const Snapshot& s, const View& v, const ControlsSeen& seen) {
    const auto accent = track_colour(s.ui.track);
    constexpr float x = 6, y = 24, w = zone::width - 12, head = 20, row = 17;
    p.fill(0, zone::header_y, zone::width, zone::height - zone::header_y, colour::bg);
    p.fill(x, y, w, zone::height - y - 6, colour::surf, 4);
    p.text("CONTROLS", x + 8, y, 120, head, caps_text(colour::sec));
    const SoftRow soft = row_of(seen);
    View plain_view = v, shift_view = v;
    plain_view.help = shift_view.help = false;
    plain_view.select = false;
    shift_view.select = true;
    std::array<Hint, hint_max> list {};
    const auto key_style = caps_text(accent, type::small);
    const auto verb_style = plain(colour::text, type::small);
    auto column = [&](float cx, const char* title, const View& view) {
        p.text(title, cx, y + head, 140, row, caps_text(colour::mid, type::small));
        const unsigned n = hints(s, view, soft, seen.keys, seen.knobs, list);
        for (unsigned k = 0; k < n; ++k) {
            const float ry = y + head + row * float(k + 1);
            hint_keys(p, list[k], cx, ry, row, accent);
            p.text(list[k].verb, cx + 56, ry, 86, row, p.fit(list[k].verb, verb_style, 86, type::floor));
        }
    };
    column(x + 8, "NOW", plain_view);
    column(x + w / 2 + 4, "SELECT +", shift_view);
    // Everywhere, in both layers.
    static const char* const always[][2] {
        {"F1", "Play, stop"}, {"F2", "Record"}, {"START", "Live"}, {"MENU", "Places"}, {"X", "Actions"}, {"L3", "This map"},
    };
    const float fy = zone::height - 6 - 2 * row - 4;
    p.fill(x + 6, fy - 3, w - 12, 1, colour::dim);
    for (size_t k = 0; k < std::size(always); ++k) {
        const float cx = x + 8 + float(k % 3) * (w - 16) / 3, ry = fy + float(k / 3) * row;
        p.text(always[k][0], cx, ry, 40, row, key_style);
        p.text(always[k][1], cx + 42, ry, (w - 16) / 3 - 44, row, verb_style);
    }
}

// The Name sheet's keyboard over its pads (pages/name_sheet.cpp draws them from y 86 to 187): ten keys a row, the
// one in focus lit in the track's colour, the letters in the case in force.
void name_keyboard(Paint& p, const Snapshot& s, const View& v) {
    const auto accent = track_colour(s.ui.track);
    constexpr float top = 84, bottom = 188, x0 = 6, w = zone::width - 12;
    p.fill(0, top, zone::width, bottom - top, colour::bg);
    const float kw = w / float(name_cols), kh = (bottom - top - 4) / float(name_rows);
    const auto& e = s.ui.name;
    for (unsigned k = 0; k < name_cols * name_rows; ++k) {
        const float x = x0 + float(k % name_cols) * kw, y = top + 2 + float(k / name_cols) * kh;
        const bool lit = k == v.key_at % (name_cols * name_rows);
        p.fill(x + 1, y + 1, kw - 2, kh - 2, lit ? accent : colour::surf, 3);
        char ch = name_keys[k];
        ch = e.cased(ch, e.cursor);
        const juce::String label = ch == ' ' ? juce::String("SPC") : juce::String::charToString(juce::juce_wchar(ch));
        p.text(label, x, y, kw, kh, plain(lit ? colour::bg : colour::text, ch == ' ' ? type::small : type::list, Weight::Medium), juce::Justification::centred);
    }
}

// L1 / R1 held on Stage: its pages, the one in focus lit; let go, it opens.
void tabs_sheet(Paint& p, const Snapshot& s, const View& v) {
    const auto accent = track_colour(s.ui.track);
    constexpr float x = 70, y = 24, w = zone::width - 140, head = 20, row = 18;
    constexpr int rows = 9;
    const int top = std::clamp(int(v.tab_at) - rows / 2, 0, std::max(0, int(v.tab_count) - rows));
    p.fill(x, y, w, head + rows * row + 4, colour::surf, 4);
    p.text("STAGE", x + 8, y, 120, head, caps_text(colour::sec));
    for (int r = 0; r < rows && top + r < int(v.tab_count); ++r) {
        const int at = top + r;
        const float ry = y + head + float(r) * row;
        const bool lit = at == int(v.tab_at);
        if (lit) p.fill(x + 3, ry + 1, w - 6, row - 2, accent, 3);
        p.text(juce::String::fromUTF8(v.tab_names[size_t(at)].data()), x + 10, ry, w - 20, row, caps_text(lit ? colour::bg : colour::text, type::list));
    }
}

// The cell of a grid of pads in hand before the cursor has moved: the pattern the track plays, the sequence in hand.
int cell_in_hand(const Snapshot& s) {
    if (s.ui.page == PageId::Scenes) return int(s.project.scene % 16);
    if (s.ui.page == PageId::Patterns)
        for (unsigned n = 0; n < 16; ++n) if (s.ui.pad_pattern(n) == s.track().pattern) return int(n);
    return -1;
}

void focus(Paint& p, const Snapshot& s, const View& v, const ControlsSeen& seen) {
    const auto& cards = seen.knobs;
    const auto accent = track_colour(s.ui.track);
    if (s.ui.menu || s.ui.ask != UiState::Ask::None || s.ui.name.open() || s.ui.exit_open || s.ui.history) return; // a sheet has its own
    const int cell = v.cell >= 0 ? v.cell : cell_in_hand(s); // the cursor over a grid of pads
    if (cell >= 0 && ((seen.cells_drawn >> cell) & 1)) {
        const auto r = seen.cells[size_t(cell)].expanded(1.5f);
        p.ring(r.getX(), r.getY(), r.getWidth(), r.getHeight(), v.grid ? colour::text : accent, 5, 1.5f);
    }
    if (v.zone == Zone::Soft) {
        const float column = zone::width / 3.0f;
        p.ring(v.soft * column + 4, 1, column - 8, float(zone::soft_h) - 2, accent, 4, 1.2f);
    }
    // The card in hand (the right stick's): ringed in the track's colour, more strongly while the focus is on the cards.
    if (v.card > 2) return; // the fader: named in the hint bar
    const float x = card_x(v.card % 3);
    if (v.zone == Zone::Cards) p.ring(x - 1, card_top - 1, card_w + 2, card_h + 2, accent, 4, 1.4f);
    else if (cards[v.card % 3].isNotEmpty()) p.ring(x - 0.5f, card_top - 0.5f, card_w + 1, card_h + 1, accent.withAlpha(0.7f), 3.5f, 0.8f);
}

// LIVE over the cards (the sticks hold no card there): the eight pads the keys play, each key's glyph on its pad,
// lit while it is held, its pad's number, and the punch the right stick holds.
void live_pads(Paint& p, const Snapshot& s, const View& v) {
    const auto accent = track_colour(s.ui.track);
    constexpr float top = zone::knobs_y, h = zone::height - zone::knobs_y;
    p.fill(0, top, zone::width, h, colour::bg);
    static const char* const glyphs[] {"", "", "", "", "Y", "B", "X", "A"};
    static constexpr uint8_t arms[] {arm_left, arm_down, arm_up, arm_right};
    const float w = (zone::width - 12) / 8.0f;
    for (unsigned k = 0; k < 8; ++k) {
        const unsigned pad = k + (v.half ? 8 : 0);
        const bool down = (v.live_down >> pad) & 1;
        const float x = 6 + float(k) * w, y = top + 4;
        p.fill(x + 2, y, w - 4, h - 10, down ? accent : colour::surf, 4);
        const auto ink = down ? colour::bg : colour::text;
        if (k < 4) dpad_icon(p, x + w / 2 - 10, y + 4, 20, arms[k], ink, down ? accent.darker(0.3f) : colour::raised);
        else p.text(glyphs[k], x, y + 2, w, 24, plain(ink, 18, Weight::SemiBold), juce::Justification::centred);
        p.text(juce::String(pad + 1), x, y + 24, w, 16, plain(down ? colour::bg : colour::mid, type::small), juce::Justification::centred);
    }
    if (v.punch >= 0) p.text("PAD FX " + juce::String(v.punch + 1), 6, top - 16, zone::width - 12, 14, caps_text(accent, type::small), juce::Justification::centredRight);
}

// The console's own marks over the page, at 320 x 240: Actions, or the focus.
void overlays(juce::Graphics& g, const Snapshot& s, const View& v, const ControlsSeen& seen) {
    if (!v.used) return;
    Paint p(g);
    if (v.layer == Layer::Live) { live_pads(p, s, v); return; }
    if (v.grid) draw_track_overlay(p, s); // L2 / R2 held: the sixteen tracks (their cells reported as drawn)
    if (s.ui.name.open() && s.ui.ask == UiState::Ask::None && !s.ui.menu && !v.help) name_keyboard(p, s, v);
    if (v.tabs) tabs_sheet(p, s, v);
    else if (v.help) help_sheet(p, s, v, seen);
    else if (v.actions) actions_sheet(p, s, v);
    else focus(p, s, v, seen);
}

bool same_hints(const std::array<Hint, hint_max>& a, const std::array<Hint, hint_max>& b, unsigned n) {
    for (unsigned k = 0; k < n; ++k)
        if (a[k].keys != b[k].keys || a[k].arms != b[k].arms || a[k].verb != b[k].verb) return false;
    return true;
}

} // namespace

SoftRow Frame::draw(juce::Graphics& g, const DisplayCanvas& canvas, const Snapshot& s, const View& v, Levels levels,
                    const std::function<void(juce::Graphics&)>& page, bool paged, bool whole) {
    Paint p(g);
    const float right = float(canvas.x + zone::width * canvas.scale), bottom = float(canvas.y + zone::height * canvas.scale);
    if (whole) { // the margins round the page (the page fills its own place)
        p.fill(0, 0, float(canvas.x), bottom, colour::bg);
        p.fill(right, 0, float(canvas.width) - right, bottom, colour::bg);
        if (canvas.y > 0) p.fill(0, 0, float(canvas.width), float(canvas.y), colour::bg);
        p.fill(0, bottom, float(canvas.width), float(canvas.height) - bottom, colour::bg);
        valid = false;
        hints_count = ~0u;
    }
    // The screen at 320 x 240, with what the page drew on its soft row and cards.
    ControlsSeen seen;
    ControlsSeen* was = controls_sink();
    {
        juce::Graphics small_g(small);
        audit_controls(&seen);
        page(small_g);
        if (paged) overlays(small_g, s, v, seen); // the tracks' cells, while they show, as the page's
        if (was) *was = seen; // the preview's own audit still sees what the page drew
        audit_controls(was);
    }
    // What changed since the last frame, at 320 x 240, a pixel round it for the edges' smoothing at the panel's scale.
    juce::Rectangle<int> dirty;
    if (!paged || !valid) {
        dirty = {0, 0, zone::width, zone::height};
    } else {
        const juce::Image::BitmapData now_px(small, juce::Image::BitmapData::readOnly), before(shown, juce::Image::BitmapData::readOnly);
        int x0 = zone::width, x1 = -1, y0 = zone::height, y1 = -1;
        for (int y = 0; y < zone::height; ++y) {
            const auto* a = reinterpret_cast<const uint32_t*>(now_px.getLinePointer(y));
            const auto* b = reinterpret_cast<const uint32_t*>(before.getLinePointer(y));
            if (std::memcmp(a, b, size_t(zone::width) * 4) == 0) continue;
            int l = 0, r = zone::width - 1;
            while (l < r && a[l] == b[l]) ++l;
            while (r > l && a[r] == b[r]) --r;
            x0 = std::min(x0, l); x1 = std::max(x1, r); y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
        if (x1 >= 0) dirty = juce::Rectangle<int>(x0 - 1, y0 - 1, x1 - x0 + 3, y1 - y0 + 3).getIntersection({0, 0, zone::width, zone::height});
    }
    redrawn_area = dirty.getWidth() * dirty.getHeight();
    if (!dirty.isEmpty()) {
        juce::Graphics::ScopedSaveState keep(g);
        const auto place = screen_transform(canvas);
        g.reduceClipRegion(dirty.toFloat().transformedBy(place).getSmallestIntegerContainer());
        if (paged) {
            g.addTransform(place);
            page(g);
            overlays(g, s, v, seen);
        } else { // the boot animation, the screensaver: as drawn at 320 x 240, scaled
            g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
            g.drawImageTransformed(small, place);
        }
    }
    if (paged) { // what the panel shows now, for the next frame
        juce::Image::BitmapData to(shown, juce::Image::BitmapData::writeOnly);
        const juce::Image::BitmapData from(small, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < zone::height; ++y) std::memcpy(to.getLinePointer(y), from.getLinePointer(y), size_t(zone::width) * 4);
    }
    valid = paged;
    const SoftRow row = row_of(seen);
    margins(p, canvas, bottom, s, levels);
    if (float(canvas.height) - bottom >= 32) { // the hint bar, when its hints change (Settings' Hint bar: off, empty)
        std::array<Hint, hint_max> list {};
        const unsigned count = v.used && s.ui.settings.hint_bar ? hints(s, v, row, seen.keys, seen.knobs, list) : 0;
        const bool live = v.layer == Layer::Live;
        const uint32_t accent = track_colour(s.ui.track).getARGB();
        if (count != hints_count || live != live_shown || (live && accent != accent_shown) || !same_hints(list, hints_shown, count)) {
            hint_bar(p, canvas, bottom, s, v, list, count);
            hints_shown = list; hints_count = count; live_shown = live; accent_shown = accent;
        }
    }
    return row;
}

SoftRow draw_frame(juce::Graphics& g, const DisplayCanvas& canvas, const Snapshot& s, const View& v, Levels levels,
                   const std::function<void(juce::Graphics&)>& page) {
    Frame frame;
    return frame.draw(g, canvas, s, v, levels, page, true, true);
}

} // namespace melodee::console
