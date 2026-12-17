// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// PAD EFFECTS (B1 from Track on a sampler track), TRACK EFFECTS (Knob FX),
// BUS and MASTER (the MIX hub's FX, shell/mix_hub.h): one page shape for every
// stop along the signal, Stage's FX strip: up to six effects in a row (a
// pad's chain is the last pad hit's, four slots), each its family's glyph
// and name, and under it the one in hand drawn as what it does to sound.
// B1-B3 are the MIX hub's MIXER, none, FX (FX again steps along the chains,
// shell/mix_hub.h); the header names the chain. The mixer's FX block's map,
// as on every door to a chain ((b) step 6, shell/bindings.h fx_door_chain):
// Minus / Plus the effect before or after (the plus after the last), a MUTE
// tap switches it off or on, ERASE takes it out. The three pots hold three of
// its parameters, Shift its other row; the wheel steps its rows (two dots by
// its name; a KEY row last, a plug-in's rows). Push on a device opens its
// sheet: change, presets, bypass, move, remove as cards, Bypass lit; the
// wheel moves, Push does it, B1 back. A plug-in that draws its own screen
// (shell/screen_view.h) draws everything under the slots instead, K1-K3 its
// three; Push opens its full page (the wheel, Push and Minus / Plus its own,
// a B key or Shift + Push back), and Shift + B3 opens its sheet (on any
// device). Push on the plus opens the picker: 41 effects in six families,
// each with its glyph; Push enters a family, B3 adds, B1 backs out; opened
// from the mixer's or Stage's plus, it goes back there. A bus or the master
// has no track, so it is drawn in neutral. On PAD EFFECTS Shift + B1 FLATTEN
// renders the pad into a sample of its own (shell/flatten_jobs.cpp); while it
// renders, CANCEL.
#include "melodee/engine/effect_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/device_jobs.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/screen_view.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/widgets.h"
#include <algorithm>
#include <optional>

namespace melodee {
namespace {
using namespace ui;
int plugin_entry(const EffectSlot& slot) { return slot.kind == plugin_effect_kind ? int(slot.params[0]) : -1; }
unsigned device_actions(const UiState& ui, const EffectSlot& slot, DeviceJobs& out) { return device_jobs(ui.plugin_panel, plugin_entry(slot), out); }

juce::String bus_name(unsigned bus) { return juce::String("BUS ") + char('A' + bus % bus_count); }
// The picker's families: every one, but a sampler pad's own chain takes no plug-ins.
unsigned families(PageId page) { return unsigned(Family::Count) - (page == PageId::PadFx ? 1 : 0); }
bool plugin_slot(const EffectSlot& slot) { return slot.kind == plugin_effect_kind; }
unsigned bus_of(const UiState& ui) { return ui.sends_bus % bus_count; } // the bus in view (Sends' K2)

// The picker: the families down the left, each with the glyph the strip uses for it and how many it holds; the
// family in hand's effects in two columns on the right, names in Title Case; Plug-ins the card's folder.
void picker(Paint& p, const Snapshot& s, juce::Colour c) {
    picker_panel(p);
    unsigned shown = families(s.ui.page);
    Family in_hand = Family(s.ui.picker_family % unsigned(Family::Count));
    for (unsigned f = 0; f < shown; ++f) {
        FamilyList list {};
        unsigned count = family_effects(Family(f), list);
        bool on = f == s.ui.picker_family, focus = on && !s.ui.picker_items;
        juce::String n = Family(f) == Family::Plugins ? (s.plugins.root.empty() || s.plugins.note_fx || s.plugins.looking ? juce::String() : juce::String(int(s.plugins.files.size()))) : juce::String(count);
        picker_family(p, f, family_icon(Family(f)), family_name(Family(f)), n, on, focus, c);
    }
    if (in_hand == Family::Plugins) { // the card's Plugins folder, one Push away
        picker_plugins(p, s.ui.picker_items, c);
        return;
    }
    FamilyList list {};
    unsigned count = family_effects(in_hand, list);
    for (unsigned n = 0; n < count; ++n) {
        const auto& info = effect_info(list[n]);
        picker_effect(p, n, name_case(juce::String(info.name).toUpperCase()), info.built, s.ui.picker_items && n == s.ui.picker_item, c); // Title Case: "Tape Echo"
    }
}

void draw(Paint& p, const Snapshot& s) {
    unsigned n = page_chain(s.project, s.ui), bus = bus_of(s.ui);
    const auto& chain = s.project.chain(n);
    bool pad = s.ui.page == PageId::PadFx, track = s.ui.page == PageId::Rack || pad, kit = s.track().engine == EngineKind::Sampler;
    auto c = track ? colour_of(s) : colour::text;
    unsigned count = chain.count(), cursor = std::min<unsigned>(s.ui.fx_cursor[UiState::cursor_of(n)], count);
    Header h = header_of(s);
    SoftKeys keys {{"", "TRACK", "SENDS"}, 1, c};
    // A loop's or a submix's chain: B1 goes to the page it belongs to, B2 is the chain in view.
    auto chain_of = [&](const char* page, const juce::String& here) {
        keys.labels = {page, here, ""};
        keys.glyphs[0] = Icon::ArrowRight;
    };
    if (pad && !kit) { // pad effects belong to a kit's pads
        keys = mix_keys(s);
        frame(p, s, keys, h);
        icon(p, Icon::Pads, zone::width / 2.0f - 14, zone::picture_y + 44, 28, colour::dim, 1.4f);
        icon(p, Icon::Cross, zone::width / 2.0f + 8, zone::picture_y + 64, 12, colour::dim, 1.8f);
        return;
    }
    if (pad) {
        unsigned last = s.track().last_pad % sampler_pads;
        char label[4]; pad_label(last, label);
        juce::String name = "PAD " + juce::String(label);
        if (s.track().pads[last].used()) name += juce::String::fromUTF8(" \xc2\xb7 ") + name_case(pad_name(s, last));
        h.left.push_back(pill(name, c));
        h.right.push_back(tag_of(s, s.ui.track));
    } else if (track && s.ui.fx_loop >= 0) { // a loop track's chain (docs/LOOPER.md): B1 back to the Looper
        unsigned l = unsigned(s.ui.fx_loop) % loop_tracks;
        c = loop_colour(l);
        keys.accent = c;
        chain_of("LOOPER", "L" + juce::String(l + 1));
        h.right.push_back(chip("L" + juce::String(l + 1), c));
    } else if (track && s.ui.fx_sub == UiState::fx_sub_input) { // the input's chain: B1 back to Record or the mixer, B2 MONITOR, B3 REC WET
        c = channel_shade(strip_input, 0);
        keys.accent = c;
        const auto monitor = s.ui.settings.input.monitor;
        keys = SoftKeys {{s.ui.fx_from_record ? "RECORD" : "MIXER", "MONITOR", "REC WET"}, -1, c};
        keys.glyphs[0] = Icon::ArrowRight;
        keys.toggles = 2 | 4;
        keys.lit = uint8_t((monitor != Monitor::Off ? 2 : 0) | (s.project.input_wet ? 4 : 0)); // REC WET: takes have the effects
        keys.leds[1] = monitor == Monitor::Auto ? colour::amber : colour::play; // as Record's
        if (s.ui.fx_panel) { keys.labels[0] = "BACK"; keys.glyphs[0] = Icon::None; keys.icons[0] = KeyIcon::Back; } // a plug-in's full page: to the chain
        h.left.push_back(pill("INPUT FX", c));
    } else if (track && s.ui.fx_sub >= 0) { // a mixer submix's chain (Shift + Knob FX on the mixer): B1 back to the mixer
        unsigned sub = unsigned(s.ui.fx_sub) % sub_count;
        c = sub_colour(sub);
        keys.accent = c;
        chain_of("MIXER", "S" + juce::String(sub + 1));
        h.left.push_back(pill("SUBMIX FX", c));
        const auto& name = s.project.subs[sub].name;
        h.right.push_back(label(name[0] ? name_case(name) : "S" + juce::String(sub + 1), colour::mid));
    } else if (track) { keys = mix_keys(s); h.left.push_back(pill("TRACK FX", c)); h.right.push_back(tag_of(s, s.ui.track)); }
    else if (s.ui.page == PageId::Bus) {
        keys = mix_keys(s); keys.accent = c; // a bus belongs to no track: neutral
        h.left.push_back(pill("RETURN " + juce::String(s.project.buses[bus].level) + " %"));
        h.right.push_back(label(bus_name(bus), colour::mid));
    } else {
        keys = mix_keys(s); keys.accent = c;
        h.right.push_back(label("MASTER", colour::mid));
    }
    if (pad) keys = mix_keys(s); // the pad's name is in the header
    std::optional<SoftKeys> shift;
    if (pad) { // Flatten (shell/flatten_jobs.cpp): Shift + B1 renders the pad into a sample of its own; while it does, calls it off
        const unsigned last = s.track().last_pad % sampler_pads;
        const auto& sound = s.track().pads[last];
        const bool flattening = s.ui.flatten_track == int8_t(s.ui.track % track_count) && s.ui.flatten_pad == last;
        if (s.ui.flatten_track >= 0) h.left.push_back(pill(Icon::Wav, s.ui.flatten_saves ? juce::String("SAVE") : flattening ? juce::String("FLATTEN") : "FLATTEN T" + juce::String(s.ui.flatten_track + 1), colour::amber));
        auto shift_b1 = [&](const char* job) { // B3 steps FX with Shift held too: it stays
            shift = own_marks() ? keys : SoftKeys {{"", "", ""}, -1, c};
            shift->labels[0] = job;
        };
        if (s.ui.flatten_track >= 0) shift_b1("CANCEL");
        else if (sound.used() && !s.project.samples[sound.sample % sample_slots].instrument()) {
            shift_b1("FLATTEN");
            shift->glyphs[0] = Icon::Wav;
        }
    } else if (own_marks() && cursor < count) { // Shift + B3 OPTIONS: the cards of the effect under the cursor; B1, B2 as they are
        shift = keys;
        shift->labels[2] = "OPTIONS";
        shift->glyphs[2] = shift->after[2] = Icon::None;
        shift->dots[2] = shift->dot_at[2] = 0;
        shift->toggles &= 3; shift->lit &= 3; // OPTIONS is no toggle
        if (shift->active == 2) shift->active = -1;
    }
    if (shift && !s.ui.picker_open && !(s.ui.sheet_open && cursor < count)) keys = key_rows(s, std::move(keys), std::move(*shift));
    if (s.ui.sheet_open && cursor < count) // the device's cards: B1 BACK, the wheel and Push the rest
        keys = SoftKeys {{"BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    if (s.ui.picker_open) {
        keys = SoftKeys {{"BACK", "", s.ui.picker_replaces ? "CHANGE" : "ADD"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
        keys.bright = 4; // a Push does it too
        h.left.clear();
        h.left.push_back(pill(juce::String(effect_count()) + " EFFECTS"));
        h.left.push_back(pill("SLOT " + juce::String(cursor + 1), c));
        keys.glyphs = {}; keys.after = {};
    }
    if (s.ui.fx_panel && plugin_screen_shown(s)) { // the plug-in's full page under the hub's keys (below its top: B1 BACK)
        plugin_up_key(keys, s);
        frame_keys(p, s, keys);
        draw_plugin_screen(p, s);
        return;
    }
    frame(p, s, keys, h);
    if (s.ui.picker_open) { picker(p, s, c); return; }
    fx_strip(p, chain, cursor, c, zone::picture_y + 6);
    float y = zone::picture_y + 54, bottom = zone::picture_y + zone::picture_h - 4;
    fx_in_hand(p, s, chain, cursor, c, y, bottom);
    if (cursor < count && !plugin_slot(chain.slots[cursor]) && effect_rows(chain.slots[cursor], n) > 1) { // its rows, a KEY last (roadmap P4)
        unsigned rows = effect_rows(chain.slots[cursor], n);
        page_dots(p, zone::width - zone::pad, y + 12, int(rows), int(std::min<unsigned>(s.ui.fx_row[UiState::cursor_of(n)], rows - 1)), c, true);
    }

    if (s.ui.sheet_open && cursor < count) {
        const auto& slot = chain.slots[cursor];
        DeviceJobs jobs {};
        unsigned rows = device_actions(s.ui, slot, jobs);
        CardSheet m;
        m.chip = "SLOT " + juce::String(cursor + 1); m.chip_colour = c; m.accent = c;
        m.title = effect_info(EffectKind(slot.kind)).name;
        if (plugin_slot(slot)) m.title = plugin_name(s, unsigned(slot.params[0])); // its own name, as the strip says it
        for (unsigned r = 0; r < rows; ++r) m.items[r] = device_card(s, jobs[r], plugin_entry(slot), slot.bypass, cursor, count);
        m.count = rows; m.current = s.ui.sheet_row % rows;
        card_sheet(p, m);
    }
}

unsigned chain_here(Context& c) { return page_chain(c.project, c.ui); }

void add_from_picker(Context& c) {
    if (Family(c.ui.picker_family % unsigned(Family::Count)) == Family::Plugins) { // the card's folder picks it
        unsigned n = chain_here(c), cursor = std::min<unsigned>(c.ui.fx_cursor[UiState::cursor_of(n)], c.project.chain(n).count());
        if (cursor >= c.project.chain(n).size) return;
        c.ui.picker_open = false;
        c.open_plugin_picker(UiState::PluginTarget::Effect, n, cursor);
        return;
    }
    FamilyList list {};
    unsigned count = family_effects(Family(c.ui.picker_family % unsigned(Family::Count)), list);
    if (c.ui.picker_item >= count || !effect_info(list[c.ui.picker_item]).built) return; // not built yet
    unsigned n = chain_here(c), at = UiState::cursor_of(n), cursor = std::min<unsigned>(c.ui.fx_cursor[at], c.project.chain(n).count());
    if (cursor >= c.project.chain(n).size) return;
    c.set_effect(n, cursor, list[c.ui.picker_item]);
    c.ui.fx_row[at] = 0;
    c.ui.picker_open = false;
    c.picker_done();
}

// The effect in hand's rows: its other row, a KEY last (roadmap P4); a plug-in's rows, one at a time.
void row_step(Context& c, int way) {
    unsigned n = chain_here(c), at = UiState::cursor_of(n);
    const auto& chain = c.project.chain(n);
    unsigned cursor = c.ui.fx_cursor[at];
    if (cursor < chain.count() && plugin_slot(chain.slots[cursor])) {
        step_plugin_rows(c, unsigned(chain.slots[cursor].params[0]), way);
        return;
    }
    if (cursor >= chain.count()) return; // the plus: none
    unsigned count = effect_rows(chain.slots[cursor], n);
    c.ui.fx_row[at] = uint8_t(std::clamp(int(std::min<unsigned>(c.ui.fx_row[at], count - 1)) + way, 0, int(count) - 1));
}

// The wheel: the effect in hand's rows (Minus / Plus pick the effect, as on the mixer's FX block); in the picker and
// the sheet, their lists; on a plug-in's full page, its own.
void wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (ui.fx_panel) { c.plugin_screen_input(ScreenKey::Wheel, delta); return; } // its full page's
    if (ui.picker_open) {
        if (!ui.picker_items) { ui.picker_family = uint8_t(std::clamp<int>(ui.picker_family + delta, 0, int(families(ui.page)) - 1)); return; }
        if (Family(ui.picker_family) == Family::Plugins) return; // one entry
        FamilyList list {};
        unsigned count = family_effects(Family(ui.picker_family), list);
        ui.picker_item = uint8_t(std::clamp<int>(ui.picker_item + delta, 0, int(count) - 1));
        return;
    }
    unsigned n = chain_here(c), at = UiState::cursor_of(n);
    if (ui.sheet_open) {
        const auto& chain = c.project.chain(n);
        unsigned k = std::min<unsigned>(ui.fx_cursor[at], chain.size - 1);
        DeviceJobs actions {};
        unsigned rows = device_actions(ui, chain.slots[k], actions);
        ui.sheet_row = uint8_t(std::clamp<int>(ui.sheet_row + delta, 0, int(rows) - 1));
        return;
    }
    row_step(c, delta);
}

void push(Context& c) {
    auto& ui = c.ui;
    unsigned n = chain_here(c), at = UiState::cursor_of(n);
    if (ui.page == PageId::PadFx && c.track().engine != EngineKind::Sampler) return;
    if (ui.fx_panel) { c.plugin_screen_input(ScreenKey::Push, 1); return; } // its full page's
    if (!ui.picker_open && !ui.sheet_open && plugin_screen_place(c.project, ui).area == 1) { ui.fx_panel = true; return; } // its full page
    const auto& chain = c.project.chain(n);
    unsigned cursor = std::min<unsigned>(ui.fx_cursor[at], chain.count());
    if (ui.picker_open) {
        if (!ui.picker_items) { ui.picker_items = true; ui.picker_item = 0; }
        else add_from_picker(c);
        return;
    }
    if (ui.sheet_open && cursor < chain.count()) {
        DeviceJobs actions {};
        unsigned rows = device_actions(ui, chain.slots[cursor], actions);
        switch (actions[ui.sheet_row % rows]) {
        case DeviceJob::Change: ui.picker_open = true; ui.picker_items = false; ui.picker_replaces = true; break;
        case DeviceJob::Presets: ui.sheet_open = false; c.open_plugin_presets(unsigned(chain.slots[cursor].params[0])); return;
        case DeviceJob::Bypass: c.toggle_bypass(n, cursor); return; // stays open to see it change
        case DeviceJob::Transport: c.toggle_plugin_transport(unsigned(chain.slots[cursor].params[0])); return; // and this
        case DeviceJob::Left: c.move_effect(n, cursor, -1); if (cursor) ui.fx_cursor[at] = uint8_t(cursor - 1); break;
        case DeviceJob::Right: c.move_effect(n, cursor, 1); if (cursor + 1 < chain.count()) ui.fx_cursor[at] = uint8_t(cursor + 1); break;
        case DeviceJob::Remove: c.set_effect(n, cursor, EffectKind::None); break;
        }
        ui.sheet_open = false;
        return;
    }
    if (cursor < chain.count()) { // the cards, Bypass lit (the likely job)
        ui.sheet_open = true; ui.sheet_row = device_bypass_row(ui.plugin_panel, plugin_entry(chain.slots[cursor]));
        return;
    }
    if (cursor < chain.size) { ui.picker_open = true; ui.picker_items = false; ui.picker_replaces = false; }
}

void soft(Context& c, int key) {
    auto& ui = c.ui;
    if (ui.picker_open) {
        if (key == 0) { if (ui.picker_items) ui.picker_items = false; else { ui.picker_open = false; c.picker_done(); } }
        if (key == 2) { if (ui.picker_items) add_from_picker(c); else { ui.picker_items = true; ui.picker_item = 0; } }
        return;
    }
    if (ui.sheet_open) { // the cards: B1 BACK; the wheel and Push do the rest
        if (key == 0) ui.sheet_open = false;
        return;
    }
    if (ui.fx_panel && key == 0 && !ui.shift && c.plugin_screen_up()) return; // a module's page below its top: B1 BACK, up a level
    if (key == 0 && ui.shift && ui.page == PageId::PadFx && c.track().engine == EngineKind::Sampler) { // Shift + B1 FLATTEN
        c.flatten_pad();
        return;
    }
    if (key == 2 && ui.shift && ui.page != PageId::PadFx) { // Shift + B3: the device's cards, Bypass lit (a plug-in's own page: Push opens that)
        unsigned n = chain_here(c), cursor = ui.fx_cursor[UiState::cursor_of(n)];
        const auto& chain = c.project.chain(n);
        if (cursor < chain.count()) {
            ui.fx_panel = false;
            ui.sheet_open = true; ui.sheet_row = device_bypass_row(ui.plugin_panel, plugin_entry(chain.slots[cursor]));
        }
        return;
    }
    if (ui.page == PageId::Rack && ui.fx_sub == UiState::fx_sub_input) { // the input's: B2 and B3 work over a plug-in's full page too
        if (key == 1) c.cycle_monitor();
        else if (key == 2) c.apply({Binding::Kind::InputWet, 0, 0, 1, c.project.input_wet}, !c.project.input_wet);
        else if (ui.fx_panel) ui.fx_panel = false;
        else if (ui.fx_from_record) c.open(PageId::Record);
        else { pick_other(ui, strip_input); c.open(PageId::Mixer); }
        return;
    }
    if (ui.fx_panel) { // its full page: the lit key back to the chain, the others where they go
        ui.fx_panel = false;
        if (key == 2) return;
    }
    if (ui.page == PageId::Rack && ui.fx_loop >= 0) { if (key == 0) c.open(PageId::Looper); return; } // a loop track's chain
    if (ui.page == PageId::Rack && ui.fx_sub >= 0) { // a submix's: B1 the mixer, on it
        if (key == 0) { pick_other(ui, fx_sub_strip(ui)); c.open(PageId::Mixer); }
        return;
    }
    mix_soft(c, key); // the MIX hub's row
}

// Minus / Plus: the effect before or after, the plus after the last (the mixer's FX block's map, (b) step 6); in the
// picker and the sheet, as the wheel; on a plug-in's full page, its own.
void nudge(Context& c, int way) {
    if (c.ui.fx_panel) { c.plugin_screen_input(ScreenKey::Step, way); return; } // its full page's
    if (c.ui.picker_open || c.ui.sheet_open) { wheel(c, way); return; }
    if (c.ui.page == PageId::PadFx && c.track().engine != EngineKind::Sampler) return; // pad effects belong to a kit's pads
    unsigned n = chain_here(c);
    fx_door_step(c.ui, c.project.chain(n), n, way);
}
} // namespace

void picker_panel(Paint& p) {
    constexpr float x = zone::pad, y = zone::picture_y + 4, w = zone::width - 2 * zone::pad, h = zone::picture_h - 8;
    p.fill(x, y, w, h, colour::panel, 4);
    p.fill(x + 106, y + 6, 1, h - 12, colour::line);
}

void picker_family(Paint& p, unsigned row, Icon glyph, const juce::String& name, const juce::String& count, bool on, bool focus, juce::Colour c) {
    constexpr float x = zone::pad;
    const float fy = zone::picture_y + 8 + row * 19.5f;
    if (on) p.fill(x + 4, fy, 98, 18, focus ? colour::raised : colour::surf, 3);
    icon(p, glyph, x + 9, fy + 3.5f, 11, on ? c : colour::mid, 1.4f);
    p.text(name, x + 26, fy, 60, 18, plain(on ? colour::text : colour::mid, type::small, on ? Weight::SemiBold : Weight::Medium));
    p.text(count, x + 4, fy, 94, 18, plain(on ? c : colour::dim, type::small, Weight::SemiBold), juce::Justification::centredRight);
}

void picker_effect(Paint& p, unsigned n, const juce::String& name, bool built, bool on, juce::Colour c) {
    constexpr float cx = zone::pad + 114, cw = (zone::width - 2 * zone::pad - 114 - 8 - 4) / 2;
    const float ix = cx + (n / 6) * (cw + 4), iy = zone::picture_y + 10 + (n % 6) * 22;
    if (on) p.fill(ix, iy, cw, 20, built ? c : colour::raised, 3);
    auto style = plain(on && built ? colour::bg : built ? colour::sec : colour::dim, type::body, on ? Weight::SemiBold : Weight::Regular);
    p.text(name, ix + 6, iy, cw - 8, 20, p.fit(name, style, cw - 8, type::floor));
}

void picker_plugins(Paint& p, bool on, juce::Colour c) {
    constexpr float cx = zone::pad + 114, cw = (zone::width - 2 * zone::pad - 114 - 8 - 4) / 2, y = zone::picture_y + 4;
    if (on) p.fill(cx, y + 6, cw * 2 + 4, 20, c, 3);
    icon(p, Icon::Folder, cx + 6, y + 10, 12, on ? colour::bg : colour::sec, 1.4f);
    p.text("Plugins", cx + 24, y + 6, cw * 2 - 30, 20, plain(on ? colour::bg : colour::sec, type::body, Weight::Medium));
    icon(p, Icon::ChevronRight, cx + cw * 2 - 12, y + 11, 10, on ? colour::bg : colour::dim, 1.6f);
}

CardItem device_card(const Snapshot& s, DeviceJob job, int entry, bool bypass, unsigned at, unsigned count) {
    switch (job) {
    case DeviceJob::Change: return card_item(Icon::Swap, "CHANGE", "");
    case DeviceJob::Presets: return card_item(Icon::Star, "PRESETS", juce::String(int(s.ui.plugin_panel.programs)));
    case DeviceJob::Bypass: return card_toggle(Icon::Power, "BYPASS", bypass);
    case DeviceJob::Transport: return card_toggle(Icon::Play, "TRANSPORT", unsigned(entry) < max_plugins && s.project.plugins[unsigned(entry)].transport);
    case DeviceJob::Left: return card_item(Icon::ArrowLeft, "MOVE LEFT", "", false, false, at == 0);
    case DeviceJob::Right: return card_item(Icon::ArrowRight, "MOVE RIGHT", "", false, false, at + 1 >= count);
    case DeviceJob::Remove: break;
    }
    return card_item(Icon::Trash, "REMOVE", "", false, true);
}

// Erase tapped on a door to a chain (shell/erase_copy.h; a chain page, the mixer's FX block, Stage's FX): the effect
// in focus out, as REMOVE. False on an empty slot or with the picker open.
bool chain_erase(Context& c) {
    auto& ui = c.ui;
    const int door = fx_door_chain(c.project, ui);
    if (door < 0) return false;
    unsigned n = unsigned(door), at = UiState::cursor_of(n), cursor = ui.fx_cursor[at];
    const auto& chain = c.project.chain(n);
    if (cursor >= chain.count()) return false;
    std::string name = effect_info(EffectKind(chain.slots[cursor].kind)).name;
    c.set_effect(n, cursor, EffectKind::None);
    if (cursor && cursor >= chain.count()) ui.fx_cursor[at] = uint8_t(cursor - 1); // the last one gone: onto the one before
    ui.sheet_open = false;
    ui.fx_panel = false;
    ui.fx_row[at] = 0;
    c.undo_notice(ui::Icon::Trash, notice_name(name)); // undo puts it back, a plug-in as it was heard (Context::keep_let_go)
    return true;
}

// Shift + Erase on a door to a chain: the effect in focus again in the slot after it, its values and bypass too (the
// rest move along one); the cursor goes onto the copy. Not a plug-in, and not into a full chain.
bool chain_copy(Context& c) {
    auto& ui = c.ui;
    const int door = fx_door_chain(c.project, ui);
    if (door < 0) return false;
    unsigned n = unsigned(door), at = UiState::cursor_of(n), cursor = ui.fx_cursor[at];
    const auto& chain = c.project.chain(n);
    unsigned count = chain.count();
    if (cursor >= count) return false;
    if (plugin_slot(chain.slots[cursor])) { c.notice(ui::Icon::Ban, "No plug-in copy"); return true; }
    if (count >= chain.size) { c.notice(ui::Icon::Ban, "Chain full"); return true; }
    c.copy_effect(n, cursor);
    ui.fx_cursor[at] = uint8_t(cursor + 1);
    ui.fx_row[at] = 0;
    ui.sheet_open = false;
    c.notice(ui::Icon::Copy, notice_name(effect_info(EffectKind(chain.slots[cursor].kind)).name));
    return true;
}

const PageSpec rack_page {draw, play_pad, wheel, push, soft, nudge};
const PageSpec bus_page {draw, play_pad, wheel, push, soft, nudge};
const PageSpec master_page {draw, play_pad, wheel, push, soft, nudge};
const PageSpec pad_fx_page {draw, play_pad, wheel, push, soft, nudge};

} // namespace melodee
