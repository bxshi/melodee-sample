// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Stage's MIDI FX page on B2, after CHORD (a kit's after CLOUD): shell/note_fx_view.h says which key does what.
// Melodee draws the soft keys, the header and the slots; the effect in hand draws all under them, or on its full page
// all under the keys, through the interface a plug-in has (note_fx_screens/screens.h). The slots, the sheet and the
// picker are the audio effects' own (pages/fx_drawing.cpp, pages/chain_page.cpp), and so are a plug-in's
// strip and its full page (Stage's PANEL, pages/plugin_view.cpp); the picker's Plug-ins open the card's list
// (pages/plugins_page.cpp).
#include "melodee/pages/note_fx_page.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/scales.h"
#include "melodee/note_fx_screens/screens.h"
#include "melodee/pages/pages.h"
#include "melodee/plugin/plugin_screen.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/context.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/ui/widgets.h"
#include <algorithm>

namespace melodee {
namespace {
using namespace ui;

const NoteFxSlot& slot_at(const Snapshot& s) { return s.track().note_fx.slots[note_fx_at(s.project, s.ui)]; }

bool on_kit(const Track& t) { return note_fx_kit(t.engine); }

// An effect's sign in its slot, round x, y: strings struck, taps that fade, steps up, notes strewn.
void sign(Paint& p, NoteFxKind kind, float x, float y, juce::Colour ink) {
    switch (kind) {
    case NoteFxKind::Strum: for (int n = 0; n < 4; ++n) p.fill(x - 8 + 3 * n, y + 4.5f - 4 * n, 8, 2, ink, 1); break;
    case NoteFxKind::Echo:
        for (int n = 0; n < 4; ++n) { const float h = 14 - 3.6f * n; p.fill(x - 8 + 4.8f * n, y + 7 - h, 2, h, ink, 1); }
        break;
    case NoteFxKind::Scale: for (int n = 0; n < 4; ++n) p.fill(x - 8 + 4.2f * n, y + 6 - 4.2f * n, 4.2f, 2, ink, 1); break;
    case NoteFxKind::Random:
        for (const auto [dx, dy] : {juce::Point<float> {-7, 2}, juce::Point<float> {-2.5f, -6}, juce::Point<float> {2, 5}, juce::Point<float> {6, -2}})
            p.circle(x + dx, y + dy, 2.1f, ink);
        break;
    default: icon(p, Icon::Plug, x - 9, y - 9, 18, ink, 1.5f); break;
    }
}

juce::String built_in_name(NoteFxKind kind) { return name_case(note_fx_info(kind).name); } // as its own screen writes it: "Strum"
juce::String effect_name(const Snapshot& s, const NoteFxSlot& slot) {
    return slot.kind == NoteFxKind::Plugin ? plugin_name(s, unsigned(slot.params[0])) : built_in_name(slot.kind);
}

// 16 Levels held, or another key: the cards the pots turn, over an effect's own screen.
void other_cards(Paint& p, const Snapshot& s) {
    p.fill(0, zone::knobs_y, zone::width, zone::knobs_h, colour::bg);
    knob_strip(p, cards_of(s));
}

// The effect in hand as it draws itself, down to the screen's bottom; the pixels are kept, as it draws what changed.
void effect_screen(Paint& p, const Snapshot& s, const sample_screen_t& screen, uint8_t area) {
    static ScreenPicture picture; // the screen thread's
    struct Place { unsigned track, slot; NoteFxKind kind; uint8_t area; unsigned rows; };
    static Place last {~0u, 0, NoteFxKind::None, 0, 0};
    const auto& slot = slot_at(s);
    const unsigned rows = area ? app_profile().plugin_strip_rows : app_profile().plugin_page_rows;
    const Place place {s.ui.track % track_count, note_fx_at(s.project, s.ui), slot.kind, area, rows};
    const bool moved = place.track != last.track || place.slot != last.slot || place.kind != last.kind || place.area != last.area || place.rows != last.rows;
    last = place;
    picture.area = area;
    picture.height = uint16_t(rows);
    picture.pixels.resize(size_t(picture.width) * rows);
    const NoteFxScreenState state {slot, s.project.root, s.project.scale, drum_pads(s.track()), on_kit(s.track())};
    sample_screen_frame_t frame {};
    frame.pixels = picture.pixels.data();
    frame.width = frame.stride = picture.width;
    frame.height = rows;
    frame.area = area;
    frame.redraw_all = moved;
    frame.colour = colour_of(s).getARGB() & 0xffffffu;
    frame.time_ms = s.now;
    frame.playing = s.playing;
    frame.shift = s.ui.shift;
    const bool own = note_fx_pots(s.project, s.ui, s.pattern); // else the pots are another's, and the effect marks none
    for (unsigned k = 0; k < 3; ++k) { frame.pots[k] = own ? s.ui.pots[k].position : int16_t(-1); frame.pots_live[k] = own && s.ui.pots[k].engaged; }
    if (screen.draw(&state, &frame) || moved) ++picture.serial;
    draw_screen_picture(p, picture, 0, float(zone::height) - float(rows));
    if (!own) other_cards(p, s);
}

void sheet(Paint& p, const Snapshot& s) {
    const unsigned at = note_fx_at(s.project, s.ui);
    const auto& chain = s.track().note_fx;
    DeviceJobs jobs {};
    CardSheet m;
    m.chip = "SLOT " + juce::String(at + 1); m.chip_colour = m.accent = colour_of(s);
    m.title = effect_name(s, chain.slots[at]);
    m.count = note_fx_jobs(s.project, s.ui, jobs); m.current = s.ui.sheet_row % m.count;
    for (unsigned r = 0; r < m.count; ++r) m.items[r] = device_card(s, jobs[r], note_fx_entry(s.project, s.ui), chain.slots[at].bypass, at, chain.count());
    card_sheet(p, m);
}

// The built-in effects, then Plug-ins: one cursor over both, so one Push adds an effect or opens the card's list.
void picker(Paint& p, const Snapshot& s) {
    const auto c = colour_of(s);
    const bool kit = on_kit(s.track());
    const unsigned item = s.ui.picker_item % note_fx_picks(kit);
    const bool plugins = item >= note_fx_built_in(kit);
    picker_panel(p);
    picker_family(p, 0, Icon::Chip, "Built-in", juce::String(note_fx_built_in(kit)), !plugins, false, c);
    picker_family(p, 1, family_icon(Family::Plugins), family_name(Family::Plugins), "", plugins, false, c);
    if (plugins) { picker_plugins(p, true, c); return; }
    for (unsigned n = 0; n < note_fx_built_in(kit); ++n) picker_effect(p, n, built_in_name(note_fx_pick(n, kit)), true, n == item, c);
}

// A plug-in's full page: its own, as PANEL has it (its screen, its skin or its rows as arcs), while it is open and on;
// else what its strip says of it.
void plugin_full_page(Paint& p, const Snapshot& s, unsigned entry, const SoftKeys& stage, const Header& header) {
    const bool own = note_fx_pots(s.project, s.ui, s.pattern), bypass = slot_at(s).bypass;
    if (!bypass && plugin_page_shown(s, entry) && (own || plugin_screen_shown(s))) {
        draw_plugin_page(p, s, entry, stage);
        if (!own) other_cards(p, s);
        return;
    }
    frame(p, s, stage, header);
    plugin_in_hand(p, s, entry, bypass, false, colour_of(s), zone::picture_y + 8, zone::picture_y + zone::picture_h - 4);
}

void open_picker(UiState& ui, bool kit, bool replaces, NoteFxKind on) {
    ui.sheet_open = ui.note_fx_panel = false;
    ui.picker_open = ui.picker_items = true;
    ui.picker_replaces = replaces;
    ui.picker_item = 0;
    for (unsigned n = 0; n < note_fx_built_in(kit); ++n) if (note_fx_pick(n, kit) == on) ui.picker_item = uint8_t(n);
    if (on == NoteFxKind::Plugin) ui.picker_item = uint8_t(note_fx_built_in(kit));
}

// Push or B3 in the picker: added at the cursor, or in the place of the one there. It stays up where the job asked first.
// Plug-ins: the card's, picked there (Context::choose_plugin).
void pick(Context& c) {
    auto& ui = c.ui;
    const bool kit = on_kit(c.track());
    if (ui.picker_item % note_fx_picks(kit) >= note_fx_built_in(kit)) {
        c.open_plugin_picker(UiState::PluginTarget::NoteFx, ui.track, note_fx_at(c.project, ui));
        return;
    }
    const auto kind = note_fx_pick(ui.picker_item, kit);
    if (ui.picker_replaces ? c.replace_note_fx(note_fx_at(c.project, ui), kind) : c.add_note_fx(kind)) ui.picker_open = false;
}

void sheet_job(Context& c) {
    auto& ui = c.ui;
    const unsigned at = note_fx_at(c.project, ui);
    const int entry = note_fx_entry(c.project, ui);
    DeviceJobs jobs {};
    const unsigned count = note_fx_jobs(c.project, ui, jobs);
    const UndoScope scope {UndoScope::Kind::NoteFx, uint8_t(ui.track % track_count), 0}; // a frozen track asks first
    switch (jobs[ui.sheet_row % count]) {
    case DeviceJob::Change: open_picker(ui, on_kit(c.track()), true, c.track().note_fx.slots[at].kind); return;
    case DeviceJob::Presets: if (c.frozen_edit(scope)) return; ui.sheet_open = false; c.open_plugin_presets(unsigned(entry)); return;
    case DeviceJob::Bypass: c.toggle_note_fx(at); return; // stays open to see it change
    case DeviceJob::Transport: if (!c.frozen_edit(scope)) c.toggle_plugin_transport(unsigned(entry)); return; // and this
    case DeviceJob::Left: c.move_note_fx(at, -1); break;
    case DeviceJob::Right: c.move_note_fx(at, 1); break;
    case DeviceJob::Remove: c.remove_note_fx(at); break;
    }
    ui.sheet_open = false;
}

// The wheel, Push and Minus / Plus on an effect's full page: whether the effect used it.
bool screen_input(Context& c, uint32_t kind, int value, const sample_screen_t* other = nullptr) {
    const auto& t = c.track();
    const auto& slot = t.note_fx.slots[note_fx_at(c.project, c.ui)];
    const auto* screen = other ? other : note_fx_screen(slot.kind);
    if (!screen || !screen->input) return false;
    const NoteFxScreenState state {slot, c.project.root, c.project.scale, drum_pads(t), on_kit(t)};
    const sample_screen_input_t input {kind, value, c.ui.shift ? 1u : 0u};
    return screen->input(&state, &input);
}
} // namespace

bool draw_note_fx_over(Paint& p, const Snapshot& s, const SoftKeys& stage, const Header& header) {
    if (!note_fx_page_shown(s.project, s.ui)) return false;
    if (s.ui.picker_open) {
        SoftKeys keys {{"BACK", "", s.ui.picker_replaces ? "CHANGE" : "ADD"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
        keys.bright = 4; // a Push does it too
        Header h = header;
        h.left.clear();
        h.left.push_back(pill("SLOT " + juce::String(note_fx_at(s.project, s.ui) + 1), colour_of(s)));
        frame(p, s, keys, h);
        picker(p, s);
        return true;
    }
    if (note_fx_hand(s.project, s.ui) < 0) return false;
    if (s.ui.sheet_open) {
        frame(p, s, SoftKeys {{"BACK", "", ""}, -1, colour_of(s), {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}, header);
        sheet(p, s);
        return true;
    }
    if (!note_fx_full(s.project, s.ui)) return false;
    if (const int entry = note_fx_entry(s.project, s.ui); entry >= 0) { plugin_full_page(p, s, unsigned(entry), stage, header); return true; }
    frame_keys(p, s, stage);
    if (const auto* screen = note_fx_screen(slot_at(s).kind)) effect_screen(p, s, *screen, SAMPLE_SCREEN_PAGE);
    return true;
}

void draw_note_fx(Paint& p, const Snapshot& s) {
    const auto& chain = s.track().note_fx;
    const unsigned at = note_fx_at(s.project, s.ui);
    std::vector<SlotCell> used;
    for (unsigned n = 0; n < chain.count(); ++n) {
        const auto kind = chain.slots[n].kind;
        auto name = effect_name(s, chain.slots[n]); // a plug-in's where it is whole on the cell: its own screen may not say it
        if (kind == NoteFxKind::Plugin && p.width(name, plain(colour::text, type::floor, Weight::Medium)) > (zone::width - 2 * zone::pad) / note_fx_slots - 8) name = "Plug-in";
        used.push_back({name, chain.slots[n].bypass,
                        [&p, kind](float x, float y, juce::Colour ink) { sign(p, kind, x, y, ink); }});
    }
    slot_row(p, used, note_fx_slots, at, colour_of(s), zone::picture_y + 6);
    const float y = zone::picture_y + 54, bottom = zone::picture_y + zone::picture_h - 4;
    if (!chain.slots[at].used()) slot_hint(p, y - 4, bottom);
    else if (const auto* screen = note_fx_screen(chain.slots[at].kind)) effect_screen(p, s, *screen, SAMPLE_SCREEN_STRIP);
    else if (const int entry = note_fx_entry(s.project, s.ui); entry >= 0) {
        plugin_in_hand(p, s, unsigned(entry), chain.slots[at].bypass, false, colour_of(s), y, bottom);
        if (!note_fx_pots(s.project, s.ui, s.pattern)) other_cards(p, s); // its strip is over them
    }
}

bool note_fx_screen_shown(const Snapshot& s) {
    if (!note_fx_pots(s.project, s.ui, s.pattern) || !note_fx_screen(slot_at(s).kind)) return false;
    return note_fx_full(s.project, s.ui) || !s.freeze[s.ui.track % track_count].frozen(); // frozen: its print where the strip is
}

// B1 BACK from the sheet and the picker, B3 the picker's job; on a full page B2 goes back to the slots, B1 and B3 where
// they go.
bool note_fx_soft(Context& c, int key) {
    auto& ui = c.ui;
    if (!note_fx_page_shown(c.project, ui)) return false;
    if (ui.picker_open || ui.sheet_open) {
        ui.key_list_at = 0; // these keys have no pages to name
        if (key == 0) ui.picker_open = ui.sheet_open = false;
        else if (key == 2 && ui.picker_open) pick(c);
        return true;
    }
    const bool full = note_fx_full(c.project, ui);
    if (full && key == 0 && !ui.shift && c.plugin_screen_up()) return true; // a module's page below its top: B1 BACK, up a level
    ui.note_fx_panel = false;
    if (!full || key != 1) return false;
    ui.key_list_at = 0;
    return true;
}

// The sheet's cards and the picker's effects; on a full page the effect's own. A plug-in's rows; else nothing. On the
// +, and while a held key has the pots, Stage's own (the card in hand).
bool note_fx_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (!note_fx_page_shown(c.project, ui)) return false;
    if (ui.picker_open) { ui.picker_item = uint8_t(std::clamp<int>(ui.picker_item + delta, 0, int(note_fx_picks(on_kit(c.track()))) - 1)); return true; }
    if (ui.sheet_open) {
        DeviceJobs jobs {};
        ui.sheet_row = uint8_t(std::clamp<int>(ui.sheet_row + delta, 0, int(note_fx_jobs(c.project, ui, jobs)) - 1));
        return true;
    }
    if (!note_fx_pots(c.project, ui, c.pattern())) return false;
    const bool full = note_fx_full(c.project, ui);
    if (const int entry = note_fx_entry(c.project, ui); entry >= 0) {
        if (!full || !c.plugin_screen_input(ScreenKey::Wheel, delta)) step_plugin_rows(c, unsigned(entry), delta);
    } else if (full) screen_input(c, SAMPLE_SCREEN_WHEEL, delta);
    return true;
}

void note_fx_push(Context& c) {
    auto& ui = c.ui;
    if (ui.picker_open) { pick(c); return; }
    if (ui.sheet_open) { sheet_job(c); return; }
    if (note_fx_hand(c.project, ui) < 0) { open_picker(ui, on_kit(c.track()), false, NoteFxKind::None); return; }
    if (ui.shift && !plugin_screen_sets(c.project, ui)) { // its cards, BYPASS lit (the likely job); a module's full page: its push
        ui.note_fx_panel = false;
        ui.sheet_open = true;
        ui.sheet_row = device_bypass_row(ui.plugin_panel, note_fx_entry(c.project, ui));
        return;
    }
    if (!note_fx_full(c.project, ui)) { ui.note_fx_panel = true; return; }
    if (note_fx_entry(c.project, ui) >= 0 ? !c.plugin_screen_input(ScreenKey::Push, 1) : !screen_input(c, SAMPLE_SCREEN_PUSH, 1)) ui.note_fx_panel = false;
}

void note_fx_nudge(Context& c, int way, const sample_screen_t* screen) {
    auto& ui = c.ui;
    if (ui.picker_open || ui.sheet_open) { note_fx_wheel(c, way); return; }
    const int entry = note_fx_entry(c.project, ui);
    const auto& panel = ui.plugin_panel;
    if (note_fx_full(c.project, ui) && entry >= 0 && panel.entry == unsigned(entry) && panel.status == PluginStatus::Ready
        && !c.track().note_fx.slots[note_fx_at(c.project, ui)].bypass) { // an open plug-in's own, as on PANEL
        if (!c.plugin_screen_input(ScreenKey::Step, way)) step_plugin_page(c, unsigned(entry), way);
        return;
    }
    if (note_fx_full(c.project, ui) && screen_input(c, SAMPLE_SCREEN_STEP, way, screen)) return;
    note_fx_step(c.project, ui, way);
    if (note_fx_hand(c.project, ui) < 0) ui.note_fx_panel = false; // the plus has no page
}

// Erase tapped (shell/erase_copy.h): the effect in hand out, as REMOVE. False on the plus and in the picker.
bool note_fx_erase(Context& c) {
    const int slot = note_fx_hand(c.project, c.ui);
    if (slot < 0) return false;
    const auto& chain = c.track().note_fx;
    const std::string name = note_fx_name(c.project, chain.slots[size_t(slot)]);
    const unsigned count = chain.count();
    c.remove_note_fx(unsigned(slot));
    if (chain.count() < count) c.undo_notice(Icon::Trash, name); // a frozen track asks instead
    return true;
}

// Shift + Erase: the effect in hand again in the slot after it. False off the page.
bool note_fx_copy(Context& c) {
    const int slot = note_fx_hand(c.project, c.ui);
    if (slot < 0) return false;
    const auto& chain = c.track().note_fx;
    const unsigned count = chain.count();
    c.copy_note_fx(unsigned(slot));
    if (chain.count() > count) c.notice(Icon::Copy, note_fx_name(c.project, chain.slots[size_t(slot)])); // full: it says so; frozen: it asks
    return true;
}

} // namespace melodee
