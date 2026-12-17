// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// PLUG-INS (docs/MELODEE.md, Plug-ins): the card's Plugins folder, opened for
// a PLUGIN track's instrument (Sample Select on it, or PLUGIN chosen on K1 of
// Sounds), for a chain's slot (the effect picker's Plug-ins family) or for a
// MIDI FX slot. The last opens on a list of its own (plugin/note_fx_files.h):
// the plug-ins that are MIDI FX, and ALL PLUG-INS, which opens the folder as
// the others have it. Folders
// first, then the plug-ins, each with its format and whether it is an
// instrument or an effect (found by opening it once, so it fills in a moment
// after the folder lists). A bundle holding several plug-ins (LSP's) lists as
// one row with how many, and Push opens it: a row for each. One that cannot
// run here says why: a Windows or Mac download, a PC build. The wheel and Minus / Plus move, Push opens a folder
// or loads the plug-in (on the track, or into the slot) and goes back; B1
// goes up a folder, past the Plugins folder as far as the card's top (a
// plug-in anywhere on the card can be picked), and there back where it came
// from. For a MIDI FX, B1 goes from the Plugins folder, and from the card's
// top, to the MIDI FX list, and from that back to Stage. The pads play the
// track.
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/module_list.h"
#include "melodee/ui/widgets.h"
#include <filesystem>

namespace melodee {
namespace {
using namespace ui;
constexpr unsigned visible = list_rows;

} // namespace

// What the picker loads into, for the header: the track, or the chain and its slot.
juce::String plugin_target_text(const Snapshot& s) {
    if (s.ui.plugin_target == UiState::PluginTarget::Instrument) return "INSTRUMENT";
    if (s.ui.plugin_target == UiState::PluginTarget::NoteFx) return "MIDI FX " + juce::String(s.ui.plugin_slot + 1);
    unsigned n = s.ui.plugin_chain;
    juce::String where = n < track_count ? "TRACK" : n < master_chain ? juce::String("BUS ") + char('A' + (n - track_count) % bus_count)
                       : n == master_chain ? juce::String("MASTER") : n == input_chain ? juce::String("INPUT")
                       : is_sub_chain(n) ? juce::String("SUBMIX") : juce::String("LOOP");
    return where + " FX " + juce::String(s.ui.plugin_slot + 1);
}

// The entry the target holds now, so its plug-in can say LOADED.
const PluginRef* plugin_target_ref(const Snapshot& s) {
    if (s.ui.plugin_target == UiState::PluginTarget::Instrument) {
        const auto& t = s.track();
        return t.engine == EngineKind::Plugin && t.plugin < max_plugins ? &s.project.plugins[t.plugin] : nullptr;
    }
    if (s.ui.plugin_target == UiState::PluginTarget::NoteFx) {
        const auto& slot = s.track().note_fx.slots[s.ui.plugin_slot % note_fx_slots];
        return slot.kind == NoteFxKind::Plugin && unsigned(slot.params[0]) < max_plugins ? &s.project.plugins[size_t(slot.params[0])] : nullptr;
    }
    const auto& chain = s.project.chain(s.ui.plugin_chain);
    if (s.ui.plugin_slot >= chain.size) return nullptr;
    const auto& slot = chain.slots[s.ui.plugin_slot];
    if (slot.kind != plugin_effect_kind || unsigned(slot.params[0]) >= max_plugins) return nullptr;
    return &s.project.plugins[size_t(slot.params[0])];
}

namespace {
using namespace ui;

void draw(Paint& p, const Snapshot& s) {
    const bool note_fx = s.ui.plugin_target == UiState::PluginTarget::NoteFx, track = note_fx || s.ui.plugin_target == UiState::PluginTarget::Instrument;
    auto c = track ? colour_of(s) : colour::text;
    const auto& v = s.plugins;
    Header h = header_of(s);
    juce::String folder = v.root.empty() ? juce::String("NO CARD") : v.home ? juce::String("PLUGINS")
                        : v.top ? juce::String("CARD") : !v.name.empty() ? juce::String::fromUTF8(v.name.c_str())
                        : juce::String(std::filesystem::path(v.folder).stem().string());
    h.left.push_back(chip(plugin_target_text(s), c));
    if (!v.note_fx || v.root.empty()) h.left.push_back(pill(v.looking ? folder : folder + juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(int(v.files.size())), c));
    if (track) h.right.push_back(tag_of(s, s.ui.track));
    frame(p, s, {{v.top && (!note_fx || v.note_fx) ? "CANCEL" : "BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}, h);
    if (v.files.empty()) { // a glyph and two words: no card, or an empty Plugins folder
        float mid = zone::width / 2.0f, y = zone::picture_y + 40;
        if (v.looking) { // its rows are not there yet, as on a plug-in's presets
            icon(p, Icon::Clock, mid - 14, y, 28, colour::dim, 1.4f);
            p.text("LOOKING", 0, y + 36, zone::width, 14, caps_text(colour::dim), juce::Justification::centred);
            return;
        }
        icon(p, v.root.empty() ? Icon::Card : Icon::Folder, mid - 14, y, 28, colour::dim, 1.4f);
        p.text(v.root.empty() ? "NO CARD" : "NO PLUG-INS", 0, y + 36, zone::width, 14, caps_text(colour::dim), juce::Justification::centred);
        if (!v.root.empty() && v.home) // where they go: unzipped plug-in folders in the card's Melodee/Plugins folder
            p.text(juce::String::fromUTF8("Card \xe2\x80\xba Melodee \xe2\x80\xba Plugins"), 0, y + 54, zone::width, 14, plain(colour::dim, type::small), juce::Justification::centred);
        return;
    }
    const auto* ref = plugin_target_ref(s);
    std::string loaded = ref ? ref->path : "";
    int32_t loaded_id = ref ? ref->id : 0;
    unsigned count = unsigned(v.files.size()), cursor = std::min<unsigned>(s.ui.plugins_cursor, count - 1);
    unsigned first = cursor < 2 ? 0 : std::min(cursor - 2, count > visible ? count - visible : 0);
    for (unsigned row = 0; row < visible && first + row < count; ++row) {
        const auto& file = v.files[first + row];
        ListRow r;
        r.name = juce::String(file.name);
        r.accent = c;
        r.current = first + row == cursor;
        const std::string why = note_fx ? note_fx_why(file) : insert_why(file);
        if (file.more) { // Get more: Schwung's catalog or Ellic Studio's list for this slot's kind (pages/modules_page.cpp); without a card, it says so
            r.icon = Icon::ArrowDown;
            const unsigned kind = module_kind_of(s.ui.plugin_target);
            r.fact = file.why.empty() ? juce::String(file.store ? plugin_kind_name(kind) : module_kind_name(kind)) : juce::String(file.why);
            r.dim = !file.why.empty();
            r.chevron = file.why.empty();
        }
        else if (file.folder) { r.icon = Icon::Folder; r.chevron = true; }
        // A bundle of several too; a device's MIDI FX outside a MIDI FX slot.
        else if (!why.empty() && (note_fx || file.loadable())) { r.icon = Icon::PlugBroken; r.fact = juce::String(why); r.dim = true; }
        else if (file.stopped) { r.icon = Icon::PlugBroken; r.fact = "Stopped Melodee"; } // a list does not open it; Push does
        else if (file.several()) { r.icon = Icon::Plug; r.fact = juce::String(int(file.plugins)); r.chevron = true; } // a bundle of several
        else if (!file.loadable()) { r.icon = Icon::PlugBroken; r.fact = juce::String(file.why); r.dim = true; }
        else {
            r.icon = Icon::Plug;
            r.fact = format_tag(file.format);
            if (!loaded.empty() && file.path == loaded && file.id == loaded_id) r.fact_icon = Icon::Check; // the one loaded
            else if (file.marked) r.fact_icon = Icon::Pin; // added by hand: ERASE takes it off the list
            else if (note_fx && file.note_fx == 1) r.fact_icon = Icon::Note;
            else if (file.instrument >= 0) r.fact_icon = file.instrument ? Icon::Keyboard : Icon::Sliders;
        }
        p.g.saveState();
        list_row(p, zone::pad, zone::picture_y + 0.5f + row * (list_row_h + list_row_gap), zone::width - 2 * zone::pad, r);
        p.g.restoreState();
    }
}

void wheel(Context& c, int delta) {
    c.ui.plugins_cursor = uint16_t(std::clamp<int>(c.ui.plugins_cursor + delta, 0, std::max(int(c.ui.plugins_count) - 1, 0)));
}

void push(Context& c) {
    if (!c.plugins) return;
    auto view = c.plugins->view();
    if (const int row = c.plugin_row_seen(view.files, view.note_fx); row >= 0) c.choose_plugin(view.files[size_t(row)]);
}

void soft(Context& c, int key) {
    if (key != 0 || !c.plugins) return;
    const auto view = c.plugins->view();
    const bool note_fx = c.ui.plugin_target == UiState::PluginTarget::NoteFx;
    if (note_fx && view.note_fx) { c.close_plugin_picker(); return; }
    if (note_fx && (view.home || view.top)) { c.plugin_came_back = false; c.plugins->browse_note_fx(true); c.plugin_list_asked(); return; } // up from ALL PLUG-INS: onto it
    if (view.top) { c.close_plugin_picker(); return; } // CANCEL
    c.plugin_came_back = false; // the cursor lands on the folder it came out of
    c.plugins->browse_up();
    c.plugin_list_asked();
}
} // namespace

const PageSpec plugins_page {draw, play_pad, wheel, push, soft, wheel}; // Minus / Plus move the list

} // namespace melodee
