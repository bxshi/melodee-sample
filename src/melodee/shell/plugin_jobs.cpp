// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Plug-ins on the MIDI thread (docs/MELODEE.md, Plug-ins): the PLUG-INS picker
// opened for a PLUGIN track's instrument, for a chain's slot or for a MIDI
// FX slot (plugin/note_fx_files.h), Push on a plug-in there, PRESETS (its programs) and a pick there, the cards of the
// plug-in in view, and the rack kept in step with the project
// (plugin/plugin_rack.h does the loading on its own thread).
//
// A plug-in is an entry of Project::plugins: its path on the card. A PLUGIN
// track names its entry; a Plugin effect, and a Plugin MIDI FX, names it in its first parameter. A
// track or slot that already has one keeps its entry for the new plug-in; a
// new one takes an entry nothing uses. The rack loads what is used and lets go
// of the rest, so undo, a project switch or a removed effect need nothing more.
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/context.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/shell/device_view.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/scales.h"
#include "melodee/plugin/note_fx_files.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_sleep.h"
#include "melodee/plugin/plugin_users.h"
#include "melodee/plugin/preset_rows.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/program_in.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/track_copy.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/ui/tokens.h"
#include <algorithm>
#include <utility>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace melodee {
using Type = Command::Type;

// One instance plays one place: a track copy (or a copied chain) leaves two users on an entry, and the second and
// after each get an entry of their own with the same plug-in and its state as it is now.
void Context::split_shared_plugins() {
    split_plugin_users(project, [&](const PluginUse& use, unsigned from, unsigned to) {
        if (plugins) plugins->clone(from, to);
        switch (use.kind) {
        case PluginUse::Kind::Instrument: send({Type::TrackPlugin, uint8_t(use.at), 0, 0, int16_t(to)}); break;
        case PluginUse::Kind::Effect: send_fx(Type::FxParam, use.at, use.slot, 0, int16_t(to)); break;
        case PluginUse::Kind::NoteFx: send({Type::NoteFx, uint8_t(use.at), 0, uint16_t(use.slot), int16_t(to)}); break;
        }
    });
}

void Context::sync_plugins() { if (plugins) plugins->sync(project, plugins_asleep(), midi_senders(project, ui.settings.midi)); }

void Context::aim_plugin(UiState::PluginTarget target, unsigned chain, unsigned slot) {
    ui.plugin_target = target;
    ui.plugin_chain = uint8_t(chain);
    ui.plugin_slot = uint8_t(slot);
    ui.plugin_track = ui.track;
    ui.plugin_adds = target == UiState::PluginTarget::NoteFx ? slot < note_fx_slots && !track().note_fx.slots[slot].used()
                   : target == UiState::PluginTarget::Effect && chain < mix_chain_count && slot < project.chain(chain).size && !project.chain(chain).slots[slot].used();
}

void Context::close_plugin_picker() {
    const bool instrument = ui.plugin_target == UiState::PluginTarget::Instrument;
    open(instrument ? ui.plugin_from : ui.plugin_back); // an instrument leaves the track as it was
    if (!instrument) picker_done();                      // from the mixer's plus: back there
}

void Context::see_plugin_rows(const std::vector<PluginFile>& files, bool note_fx) {
    plugin_rows_seen.clear();
    if (note_fx) for (const auto& f : files) plugin_rows_seen.emplace_back(f.path, f.id);
}

void Context::plugin_list_asked() {
    const auto view = plugins->view(); // none yet, or those asked for
    ui.plugins_cursor = 0;
    ui.plugins_count = uint16_t(view.files.size());
    see_plugin_rows(view.files, view.note_fx);
}

int Context::plugin_row_seen(const std::vector<PluginFile>& files, bool note_fx) const {
    return seen_row(files, plugin_rows_seen, ui.plugins_cursor, note_fx || !plugin_rows_seen.empty());
}

void Context::open_plugin_picker(UiState::PluginTarget target, unsigned chain, unsigned slot) {
    if (!plugins) { notice(ui::Icon::PlugBroken, "No plug-ins"); return; }
    using Target = UiState::PluginTarget;
    const auto left = plugins->view();
    if (!left.note_fx && ui.plugin_target != Target::NoteFx) plugin_folders[ui.plugin_target == Target::Effect] = left.folder;
    aim_plugin(target, chain, slot);
    ui.plugin_back = target == Target::Instrument ? PageId::Stage : ui.page; // an instrument: Stage's B1 EDIT once loaded
    plugins->offer_store(plugin_store && target != Target::NoteFx); // its list has no MIDI FX
    bool other = target == Target::NoteFx || left.note_fx;
    if (target == Target::NoteFx) plugins->browse_note_fx();
    else { // where this kind's list was left, listed afresh, on the row it was on
        const std::string& folder = plugin_folders[target == Target::Effect];
        plugins->browse(folder);
        other = other || folder != left.folder;
    }
    if (other) { plugin_list_asked(); plugin_came_back = true; } // another list than the one left
    if (ui.page != PageId::Plugins) ui.plugin_from = ui.page;
    open(PageId::Plugins);
}

void Context::choose_plugin(const PluginFile& file) {
    if (!plugins) return;
    if (!plugin_place_there(project, ui)) { // the track or the slot changed under the list since the last look
        ui.plugin_replace = false;
        if (ui.page == PageId::Plugins || ui.page == PageId::Modules) close_plugin_picker();
        return;
    }
    if (file.more) { // Get more: the device's catalog for this slot's kind (shell/module_jobs.cpp), with a card
        if (!file.why.empty()) notice(ui::Icon::Card, file.why);
        else open_modules(file.store ? UiState::modules_store : UiState::modules_schwung);
        return;
    }
    const bool note_fx = ui.plugin_target == UiState::PluginTarget::NoteFx;
    if (note_fx && !note_fx_why(file).empty()) { notice(ui::Icon::PlugBroken, "Cannot load"); return; } // why: on its row
    if (file.folder || file.several()) { plugins->browse(file.path); plugin_list_asked(); return; } // a folder, or a bundle's plug-ins
    if (!file.loadable()) { notice(ui::Icon::PlugBroken, "Cannot load"); return; } // why: on its row (file.why)
    if (!note_fx && !insert_why(file).empty()) { notice(ui::Icon::Ban, "MIDI FX only"); return; } // a device's MIDI FX
    bool instrument = ui.plugin_target == UiState::PluginTarget::Instrument;
    if (instrument && file.instrument == 0) { notice(ui::Icon::Ban, "Instruments only"); return; } // an effect
    if (!instrument && !note_fx && file.instrument == 1) { notice(ui::Icon::Ban, "Effects only"); return; }    // an instrument
    if (file.path.size() + 1 > plugin_path_length) { notice(ui::Icon::Ban, "Path too long"); return; }

    int entry = -1;
    unsigned n = ui.plugin_chain, k = ui.plugin_slot;
    if (instrument) {
        const auto& t = track();
        if (t.engine == EngineKind::Plugin && t.plugin < max_plugins) entry = t.plugin;
    } else if (note_fx) {
        const auto& chain = track().note_fx;
        k = std::min(k, chain.count()); // a slot in use: in its place; else added there
        if (frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(ui.track % track_count), 0})) return; // its print was made through them
        if (chain.slots[k].kind == NoteFxKind::Plugin && unsigned(chain.slots[k].params[0]) < max_plugins) entry = chain.slots[k].params[0];
    } else {
        if (n >= mix_chain_count || k >= project.chain(n).size) return;
        const auto& s = project.chain(n).slots[k];
        if (s.kind == plugin_effect_kind && unsigned(s.params[0]) < max_plugins) entry = s.params[0];
    }
    bool replace_asked = ui.plugin_replace;
    ui.plugin_replace = false;
    const bool replacing = entry >= 0 && project.plugins[size_t(entry)].used()
        && !(file.path == project.plugins[size_t(entry)].path && file.id == project.plugins[size_t(entry)].id);
    if (replacing && !replace_asked && !acts_at_once(UiState::Ask::ReplacePlugin, asks_before_undoable())) {
        // Another plug-in over one in use: its sound and settings go (undo brings them back); the stock profile asks first
        std::snprintf(ui.ask_name.data(), ui.ask_name.size(), "%s", project.plugins[size_t(entry)].name);
        plugin_asked = file.path;
        plugin_asked_id = file.id;
        ask(*this, UiState::Ask::ReplacePlugin, 0);
        return;
    }
    const bool held = entry >= 0; // the slot's own entry, or the track's; else one nothing uses
    if (entry < 0) entry = free_plugin_entry(project);
    if (entry < 0) { notice(ui::Icon::Plug, "Plug-ins full"); return; } // every plug-in entry in use

    close_gesture();
    // An empty track turned PLUGIN: one undo step, as the carousel's KIT and MIDI ("New track"; shell/new_track.h).
    std::unique_ptr<Edit> made;
    if (instrument && !track().used()) {
        made = std::make_unique<Edit>(begin_edit("New track", ui.track, -1, false));
        made->motion_before.reset();
        made->track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    }
    auto& ref = project.plugins[size_t(entry)];
    bool same = file.path == ref.path && file.id == ref.id;
    // Another plug-in over one in use: one undo step, the old plug-in back with its state (swap_plugin); on a
    // track, its name and pads too. An entry nothing uses may still name a plug-in an earlier step let go of: what it
    // named goes back in the same step as the chain or the track.
    const bool renamed = !same && ref.used(), new_track = made != nullptr;
    if (!made && renamed && (held || instrument)) {
        made = std::make_unique<Edit>(begin_edit((held ? "Replace " + notice_name(ref.name) : "Add " + notice_name(file.name)).c_str(), ui.track, -1, false));
        made->motion_before.reset();
        if (instrument) made->track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    } else if (!made && !instrument && !held && !ui.recording) { // a take keeps its own moves
        const bool added = k >= (note_fx ? track().note_fx.count() : project.chain(n).count());
        const auto kind = note_fx ? UndoScope::Kind::NoteFx : UndoScope::Kind::Chain;
        made = scope_edit(UndoScope {kind, uint8_t(ui.track % track_count), uint16_t(note_fx ? 0 : n)}, (added ? "Add " : "Change to ") + notice_name(file.name));
    }
    if (made && renamed) {
        made->plugin = std::make_unique<PluginSwap>();
        made->plugin->entry = uint8_t(entry);
        made->plugin->before = ref;
        made->plugin->state_before = plugins->state(unsigned(entry));
    }
    std::snprintf(ref.path, plugin_path_length, "%s", file.path.c_str());
    std::snprintf(ref.name, sizeof(ref.name), "%s", file.name.c_str());
    ref.id = file.id;
    if (!same) ref.preset[0] = 0; // another plug-in: none of its presets picked yet
    if (same) plugins->reload(unsigned(entry)); // picked again: opened afresh (after it failed or stopped working)
    if (instrument) {
        unsigned t = ui.track % track_count;
        auto& tr = project.tracks[t];
        tr.plugin = uint8_t(entry);
        send({Type::TrackPlugin, uint8_t(t), 0, 0, int16_t(entry)});
        if (tr.engine != EngineKind::Plugin) load_sound(t, EngineKind::Plugin, 0);
        if (!file.drums.empty()) use_drum_pads(tr); // a drum machine (8W8, 9W9...): its pads as a kit's, 36 up
        else if (tr.layout == PadLayout::Drums) tr.layout = PadLayout::Scale; // a drum machine's pads, gone with it
        std::string name = file.name;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
        tr.name_from(name.c_str());
        if (made) {
            if (new_track) stage_go(ui, 0, 0); // a new track: B1's first page (PANEL, else PRESETS or its face), as a new kit's TRIM
            made->track_after = std::make_unique<TrackState>(track_state(*this, t));
        }
    } else if (note_fx) {
        NoteFxChain next = track().note_fx;
        NoteFxSlot slot = new_note_fx(NoteFxKind::Plugin);
        slot.params[0] = int16_t(entry);
        if (k >= next.count()) insert_note_fx(next, k, slot);
        else if (!held) next.slots[k] = slot; // else another plug-in on the slot's own entry
        if (!same_note_fx(track().note_fx, next)) restore_note_fx(ui.track % track_count, next);
        release_pots(ui); // other values under them
        if (file.note_fx != 1) plugins->mark_note_fx(file, true); // listed as a MIDI FX from now on
    } else {
        unsigned count = project.chain(n).count();
        if (k > count) k = count;
        if (project.chain(n).slots[k].kind != plugin_effect_kind) set_effect(n, k, EffectKind::Plugin);
        set_effect_param(n, k, 0, entry);
        ui.fx_cursor[UiState::cursor_of(n)] = uint8_t(k);
        ui.fx_row[UiState::cursor_of(n)] = 0;
    }
    if (made) {
        const bool changed = finish_scope(*made);
        if (made->plugin) made->plugin->after = ref;
        if (changed || made->plugin || made->track_before) edits.push(std::move(*made));
    }
    ui.plugin_row[size_t(entry)] = 0;
    dirty = true;
    sync_plugins();
    if (replacing) undo_notice(ui::Icon::Plug, notice_name(file.name), UiState::NoticeUndo::Changed); // undo: the one before, as it was heard
    else notice(ui::Icon::Plug, notice_name(file.name));
    if (instrument && ui.plugin_back == PageId::Stage) { // its parameters, and its own screen once it says it draws one
        stage_go(ui, EngineKind::Plugin, StageKind::PluginEdit);
        ui.plugin_screen_due = uint8_t(entry);
    }
    open(ui.plugin_back);
    if (!instrument && !note_fx) picker_done(); // from the mixer's plus: back there
}

void Context::swap_plugin(Edit& e, bool after) {
    if (!e.plugin) return;
    auto& swap = *e.plugin;
    const unsigned entry = swap.entry % max_plugins;
    if (plugins) (after ? swap.state_before : swap.state_after) = plugins->state(entry); // the side left, as heard now
    project.plugins[entry] = after ? swap.after : swap.before;
    ui.plugin_row[entry] = 0;
    if (plugin_plays_notes(project, entry)) release_pots(ui); // a MIDI FX's: other values under them
    dirty = true;
    if (!plugins) return;
    plugins->restore(entry, after ? swap.state_after : swap.state_before);
    sync_plugins();
}

// Before each sync(): a plug-in the rack holds that nothing in the project uses any more is let go at that sync, and
// its state with it. When an edit was kept since the last look, that edit is what let it go (an effect erased, a track
// or kit pad cleared): the state goes into it, so undo opens the plug-in again as it was heard. A project opened, an
// undo or a redo keeps nothing here.
void Context::keep_let_go() {
    if (edits.pushes == let_go_pushes) return;
    let_go_pushes = edits.pushes;
    Edit* e = edits.latest();
    if (!e || !plugins) return;
    for (unsigned n = 0; n < max_plugins; ++n) {
        if (!plugins->holds(n) || plugin_used_by(project, n)) continue;
        if (std::any_of(e->kept_plugins.begin(), e->kept_plugins.end(), [n](const KeptPlugin& k) { return k.entry == n; })) continue;
        KeptPlugin kept;
        kept.entry = uint8_t(n);
        kept.ref = project.plugins[n];
        kept.state = plugins->state(n);
        const size_t bytes = sizeof(KeptPlugin) + kept.state.size();
        e->kept_plugins.push_back(std::move(kept));
        edits.grew(bytes);
    }
}

// Undo (`after` false, once the edit's users are back): each plug-in it let go of opens again with its state, while its
// entry still names the same plug-in. Redo (`after` true, before the edit is made again): each one's state as heard
// now, for the next undo.
void Context::restore_let_go(Edit& e, bool after) {
    if (!plugins || e.kept_plugins.empty()) return;
    bool restored = false;
    for (auto& k : e.kept_plugins) {
        const auto& ref = project.plugins[k.entry % max_plugins];
        if (std::strcmp(ref.path, k.ref.path) != 0 || ref.id != k.ref.id) continue; // the entry holds another plug-in now
        if (after) {
            if (!plugins->holds(k.entry)) continue;
            const size_t was = k.state.size();
            k.state = plugins->state(k.entry);
            if (k.state.size() > was) edits.grew(k.state.size() - was); // edits.redo() made it the newest again
            continue;
        }
        plugins->restore(k.entry, k.state);
        restored = true;
    }
    if (restored) sync_plugins();
}

void Context::set_plugin_param(int32_t id, int value) {
    if (!plugins) return;
    unsigned entry = plugin_binding_entry(id), shown = plugin_binding_shown(id);
    auto& panel = ui.plugin_panel;
    if (plugin_binding_indexed(id)) { // a companion screen's own edit (plugin/companion_screen.h), by its index
        plugins->set_param_index(entry, plugins->live_generation(entry), int(shown - plugin_index_slot), value);
        dirty = true; // K1-K3's cards read it back at the panel's next tick
        return;
    }
    if (shown >= plugin_screen_slot) { // one of the three its own screen names
        unsigned k = shown - plugin_screen_slot;
        plugins->set_screen_param(entry, k, value);
        if (panel.entry == entry && panel.screen && k < 3) panel.params[k].value = int16_t(std::clamp(value, 0, plugin_param_max));
        dirty = true;
        return;
    }
    std::string text;
    int stored = std::clamp(value, 0, plugin_param_max);
    const bool updated = plugins->set_param(entry, shown, value, &text, &stored);
    if (panel.entry == entry && !panel.screen) {
        const int16_t clamped = int16_t(std::clamp(stored, 0, plugin_param_max));
        auto update_card = [&](PluginPanelParam& card) {
            if (!updated) return; // the plug-in did not take the write: keep the value and text it shows
            const bool value_changed = (card.value != clamped);
            card.value = clamped;
            if (!text.empty()) std::snprintf(card.text, sizeof(card.text), "%s", text.c_str());
            else if (value_changed) card.text[0] = '\0';
        };
        for (unsigned k = 0; k < 3; ++k)
            if (panel.row * 3u + k == shown) update_card(panel.params[k]);
        const unsigned win_count = std::min<unsigned>(6u, unsigned(panel.window_rows) * 3u);
        if (shown >= panel.window_first && shown < panel.window_first + win_count)
            update_card(panel.window[shown - panel.window_first]);
        for (size_t i = 0; i < panel.picture_slots.size(); ++i)
            if (panel.picture_slots[i] == int16_t(shown)) update_card(panel.picture_params[i]);
        for (size_t i = 0; i < panel.skin_slots.size(); ++i)
            if (panel.skin_slots[i] == int16_t(shown)) update_card(panel.skin_params[i]);
    }
    dirty = true;
}

namespace {
std::string presets_folder(const UiState& ui) { return std::string(ui.presets_folder.data()); }
void set_presets_folder(UiState& ui, const std::string& folder) {
    ui.presets_folder.fill(0);
    folder.copy(ui.presets_folder.data(), ui.presets_folder.size() - 1);
}
// A preset into a plug-in, however it was picked: its name kept with the project (shown again when it is opened), the
// project changed (the plug-in's state, saved with it, now holds it) and, with Send program change, out on MIDI as
// `place` in the list, unless it came in by MIDI (`send` false: never sent back). Picked here (`keep`): one undo
// step holding the plug-in's state before it (history.h preset_edit); a program in by MIDI keeps none.
void take_program(Context& c, unsigned entry, const PluginProgram& p, unsigned place, bool send, bool keep) {
    keep = keep && entry < max_plugins && c.project.plugins[entry].used() && c.plugins->status(entry) == PluginStatus::Ready;
    PluginRef before;
    std::vector<uint8_t> state;
    if (keep) {
        c.close_gesture(); // a pot's turns just made: their own step, before this one
        before = c.project.plugins[entry];
        state = c.plugins->state(entry);
    }
    c.plugins->select_program(entry, p.index);
    if (plugin_plays_notes(c.project, entry)) release_pots(c.ui); // a MIDI FX's: other values under them
    if (entry < max_plugins)
        std::snprintf(c.project.plugins[entry].preset, sizeof(c.project.plugins[0].preset), "%s", program_key(p).c_str());
    c.dirty = true;
    if (keep) c.edits.push(preset_edit(p.name, c.ui.track, entry, before, c.project.plugins[entry], std::move(state)));
    if (send) c.send_program(entry, place);
}
} // namespace

// PRESETS opens where the preset picked last is: its folder, its row (plugin/preset_rows.h).
void Context::toggle_plugin_transport(unsigned entry) {
    if (entry >= max_plugins || !project.plugins[entry].used()) return;
    auto& ref = project.plugins[entry];
    ref.transport = !ref.transport;
    dirty = true;
    sync_plugins(); // heard from the next block
}

void Context::open_plugin_presets(unsigned entry) {
    if (!plugins || entry >= max_plugins) return;
    if (ui.preset_due && ui.presets_entry == entry) { // Stage's turn still to load: now, as the cursor means a row here
        ui.preset_due = 0;
        choose_plugin_program(ui.presets_cursor);
    }
    auto programs = plugins->programs(entry);
    if (programs.list.empty()) { notice(ui::Icon::Ban, programs.finding ? "Still loading" : "No presets"); return; } // still looking for them, or none
    auto place = preset_place(programs.list, programs.current);
    ui.presets_entry = uint8_t(entry);
    ui.presets_back = ui.page;
    set_presets_folder(ui, place.folder);
    ui.presets_cursor = uint16_t(place.row);
    open(PageId::PluginPresets);
}

void Context::choose_plugin_program(int index) {
    if (!plugins) return;
    auto programs = plugins->programs(ui.presets_entry);
    if (index < 0 || size_t(index) >= programs.list.size()) return;
    take_program(*this, ui.presets_entry, programs.list[size_t(index)], unsigned(index), true, true);
}

void Context::push_plugin_preset() {
    if (!plugins) return;
    auto programs = plugins->programs(ui.presets_entry);
    auto inside = presets_folder(ui);
    auto rows = preset_rows(programs.list, inside, programs.current);
    if (rows.empty()) return;
    const auto& row = rows[std::min<size_t>(ui.presets_cursor, rows.size() - 1)];
    if (!row.folder) { choose_plugin_program(int(row.at)); return; }
    std::string into = inside.empty() ? row.name : inside + "/" + row.name;
    if (into.size() >= ui.presets_folder.size()) { notice(ui::Icon::Ban, "Name too long"); return; }
    set_presets_folder(ui, into);
    ui.presets_cursor = 0;
    if (!row.current) return;
    auto in = preset_rows(programs.list, into, programs.current); // the preset picked last is in here: open on it
    for (size_t n = 0; n < in.size(); ++n)
        if (in[n].current) { ui.presets_cursor = uint16_t(n); break; }
}

void Context::back_plugin_presets() {
    auto inside = presets_folder(ui);
    if (inside.empty() || !plugins) { open(ui.presets_back); return; }
    auto programs = plugins->programs(ui.presets_entry);
    ui.presets_cursor = uint16_t(preset_row_of_folder(programs.list, inside, programs.current));
    set_presets_folder(ui, preset_folder_up(inside));
}

void Context::pick_plugin_program(unsigned entry, int program) {
    if (!plugins || entry >= max_plugins) return;
    const auto programs = plugins->programs(entry);
    for (size_t n = 0; n < programs.list.size(); ++n) {
        if (programs.list[n].index != program) continue;
        take_program(*this, entry, programs.list[n], unsigned(n), true, true);
        return;
    }
}

void Context::send_program(unsigned entry, unsigned place) {
    if (!ui.settings.midi.send_program || entry >= max_plugins || programs_out.size() >= 64) return;
    const uint16_t channels = program_channels(project, ui.settings.midi, entry);
    for (unsigned ch = 1; ch <= 16; ++ch)
        if ((channels >> (ch - 1)) & 1) programs_out.push_back({uint8_t(ch), place});
}

void Context::midi_program(uint16_t tracks, unsigned place) {
    if (!plugins) return;
    uint32_t still = 0; // frozen tracks
    for (unsigned t = 0; t < track_count; ++t) if (frozen(t)) still |= 1u << t;
    const uint32_t entries = program_entries(project, tracks, still);
    std::string said;
    ui::Icon glyph = ui::Icon::Plug;
    for (unsigned e = 0; e < max_plugins; ++e) {
        if (!((entries >> e) & 1)) continue;
        const auto programs = plugins->programs(e);
        if (place < programs.list.size()) {
            take_program(*this, e, programs.list[place], place, false, false); // in by MIDI: not sent back, no undo step
            said = "Program " + std::to_string(place + 1) + " \xc2\xb7 " + notice_name(programs.list[place].name);
            glyph = ui::Icon::Plug;
        } else if (said.empty()) { // still looking for its presets, none, or none at that place
            said = programs.list.empty() ? (programs.finding ? "Still loading" : "No presets") : "No preset " + std::to_string(place + 1);
            glyph = ui::Icon::Ban;
        }
    }
    if (!said.empty()) notice(glyph, said);
}

// Companion screens (plugin/companion_screen.h) ask; the shell makes the change as a pot turn on the plug-in's card
// makes it (apply(): a frozen track's question, one undo step per control) or as PRESETS picks a program. One asked of
// a plug-in replaced since is dropped. And whose screen stopped, said once (why: in the log).
void Context::companion_requests() {
    static std::vector<ScreenRequest> asked; // the MIDI thread's, its room kept
    asked.clear();
    plugins->take_screen_requests(asked);
    for (const auto& r : asked) {
        if (r.entry >= max_plugins || r.generation != plugins->live_generation(r.entry)) continue;
        if (r.program) { pick_plugin_program(r.entry, r.index); continue; }
        if (r.index < 0 || unsigned(r.index) >= plugin_screen_slot - plugin_index_slot) continue;
        Binding b {Binding::Kind::PluginParam, plugin_binding(r.entry, plugin_index_slot + unsigned(r.index)), 0, plugin_param_max, 0};
        apply(b, int(std::lround(std::clamp(r.value, 0.0f, 1.0f) * plugin_param_max)));
    }
    if (const auto name = plugins->screen_notice(); !name.empty()) notice(ui::Icon::Warn, notice_name(name) + " screen stopped");
    if (const auto name = plugins->reload_notice(); !name.empty()) notice(ui::Icon::Plug, notice_name(name) + " reloaded"); // its file changed on the card
}

ScreenView Context::plugin_screen_view() {
    ScreenView view;
    if (const auto at = plugin_screen_place(project, ui); at.entry >= 0) {
        view.entry = uint8_t(at.entry);
        view.area = at.area;
        view.rows = at.area ? app_profile().plugin_strip_rows : app_profile().plugin_page_rows;
        view.shift = ui.shift;
        view.playing = host.playing();
        view.colour = ui::track_colour(ui.track).getARGB() & 0xffffffu;
        if (const auto& t = track(); t.engine == EngineKind::Plugin && drum_pads(t)) view.bank = uint8_t(drum_bank(t) + 1); // issue 99
        if (note_fx_entry(project, ui) < 0 || note_fx_pots(project, ui, pattern())) // a MIDI FX's under 16 Levels' cards: the pots are not its own
            for (unsigned k = 0; k < 3; ++k) { view.pots[k] = ui.pots[k].position; view.live[k] = ui.pots[k].engaged ? 1 : 0; }
    }
    return view;
}

// The rack told the page in view first: one just come into view (this very tick, before plugins_tick() told it)
// takes the input, rather than it being dropped as another page's.
bool Context::send_screen_input(unsigned entry, const ScreenInput& input) {
    plugins->screen_view(plugin_screen_view());
    return plugins->screen_input(entry, input);
}

// An input on a plug-in's own screen: handed to it. False when the page in view is not one (the page's own job then).
// On a page that takes its knobs a set at a time, the encoder, its push and Minus / Plus can put other knobs under the
// pots: they pick up anew (the panel's next read releases them too, plugins_tick(); not soon enough for a pot turned
// at once).
bool Context::plugin_screen_input(ScreenKey key, int value) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || !plugins || !ui.plugin_panel.screen) return false;
    if (!send_screen_input(unsigned(at.entry), {key, int32_t(value), ui.shift})) return false;
    if (ui.plugin_panel.screen_set.sets && (key == ScreenKey::Wheel || key == ScreenKey::Push || key == ScreenKey::Step)) release_pots(ui);
    return true;
}

// MUTE or ERASE tapped on a plug-in's own page (not an effect's strip, where the chain's own jobs act): handed to it
// when its page takes that button (sample_screen.h keys()), asked now rather than from the panel's last refresh.
bool Context::plugin_screen_key(ScreenKey key) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0 || !plugins || !ui.plugin_panel.screen) return false;
    const uint8_t bit = key == ScreenKey::Mute ? screen_key_mute : key == ScreenKey::Erase ? screen_key_erase : 0;
    if (!bit || !(plugins->screen_keys(unsigned(at.entry)) & bit)) return false;
    return send_screen_input(unsigned(at.entry), {key, 1, ui.shift});
}

bool Context::plugin_screen_knob(unsigned index, int delta) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0 || !plugins || !ui.plugin_panel.screen || index >= 8) return false;
    if (!(plugins->screen_keys(unsigned(at.entry)) & screen_key_knobs)) return false;
    return send_screen_input(unsigned(at.entry), {ScreenKey::Knob, int32_t(delta), ui.shift, uint8_t(index)});
}

bool Context::plugin_screen_touch(unsigned index, bool down) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0 || !plugins || !ui.plugin_panel.screen || index >= 8) return false;
    if (!(plugins->screen_keys(unsigned(at.entry)) & screen_key_knobs)) return false;
    return send_screen_input(unsigned(at.entry), {ScreenKey::Touch, down ? 1 : 0, ui.shift, uint8_t(index)});
}

bool Context::plugin_screen_pad(bool pressure, unsigned index, int value) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0 || !plugins || !ui.plugin_panel.screen || index >= 32) return false;
    const uint8_t keys = plugins->screen_keys(unsigned(at.entry));
    if (!(keys & screen_key_knobs)) return false;
    const bool taken = keys & screen_key_pads;
    if (pressure && !taken) return false; // a pad pressed harder is the track's, unless the pads are the page's keys
    return send_screen_input(unsigned(at.entry), {pressure ? ScreenKey::Pressure : ScreenKey::Pad, int32_t(value), ui.shift, uint8_t(index)}) && taken;
}

// What a plug-in's own page asked of Melodee (a Schwung module's Module page), done to that plug-in while its page is
// still the one in view: Swap loads the file in its place (no REPLACE asked: it was picked on its own page; one undo
// step brings the old one back), Remove takes it out (one undo step), Sample opens the selected track's AUTO SAMPLE.
// A MIDI FX's full page: Swap as the MIDI FX picker puts one in that slot, its page kept for the new one's; Remove out
// of its slot. Anything else asked there, or a swap not done (refused, or asked about first), leaves the page: it
// would wait for a module that does not come.
void Context::plugin_page_action(unsigned entry, const ScreenAction& action) {
    const auto at = plugin_screen_place(project, ui);
    if (action.kind == ScreenAction::Kind::Name) { // a name it asks for: the naming screen, over its page
        if (at.entry < 0 || unsigned(at.entry) != entry || ui.name.open()) {
            if (plugins) plugins->screen_text(entry, {}, true); // not its page now, or a name already open: cancelled
            return;
        }
        static_assert(screen_name_most <= NameEntry::capacity - 1, "a page's name fits the naming screen whole");
        open_name(NameTarget::Plugin, action.text, screen_name_most, false);
        std::snprintf(ui.name.title, sizeof ui.name.title, "%s", action.title.c_str());
        name_plugin_entry = uint8_t(entry);
        return;
    }
    if (at.entry < 0 || unsigned(at.entry) != entry || at.area != 0) return;
    if (note_fx_entry(project, ui) >= 0) {
        const unsigned slot = note_fx_at(project, ui);
        if (action.kind == ScreenAction::Kind::Remove) { remove_note_fx(slot); return; }
        if (action.kind == ScreenAction::Kind::Swap) {
            const PluginFile file = describe_plugin(action.path);
            aim_plugin(UiState::PluginTarget::NoteFx, ui.track, slot);
            ui.plugin_back = ui.page;
            ui.plugin_replace = true;
            choose_plugin(file);
            ui.plugin_replace = false; // a pick refused before it was read: not left for the picker's next
            const int now = note_fx_entry(project, ui);
            if (now >= 0 && file.path == project.plugins[size_t(now)].path && file.id == project.plugins[size_t(now)].id) {
                ui.note_fx_panel = true;
                return;
            }
        }
        plugin_screen_leave();
        return;
    }
    const bool instrument = ui.page == PageId::Stage; // PANEL on its PLUGIN track; else an effect's full page
    const unsigned chain = instrument ? 0u : page_chain(project, ui);
    const unsigned slot = instrument ? 0u : ui.fx_cursor[UiState::cursor_of(chain)];
    switch (action.kind) {
    case ScreenAction::Kind::Swap: {
        const PluginFile file = describe_plugin(action.path);
        aim_plugin(instrument ? UiState::PluginTarget::Instrument : UiState::PluginTarget::Effect, chain, slot);
        ui.plugin_back = instrument ? PageId::Stage : ui.page;
        ui.plugin_replace = true;
        const bool panel = ui.fx_panel, device = ui.fx_panel_device;
        choose_plugin(file);
        if (!instrument) { ui.fx_panel = panel; ui.fx_panel_device = device; } // the new one's full page, where its screen comes up
        break;
    }
    case ScreenAction::Kind::Remove:
        if (instrument) {
            plugin_screen_leave();
            remove_sound(*this, ui.track); // the plug-in out, the track stays: one undo step
            break;
        }
        { // the chain's undo step, made on its page; the rest close up, then out to where its page was entered from
            PageEdit step(*this, SurfaceButton::WheelPush, false);
            set_effect(chain, slot, EffectKind::None);
            step.finish();
        }
        plugin_screen_leave();
        ui.device_focus = uint8_t(std::min<size_t>(ui.device_focus, device_items(project, ui).size() - 1));
        break;
    case ScreenAction::Kind::Sample:
        if (!instrument) break;
        plugin_screen_leave();
        open_auto_sheet();
        break;
    case ScreenAction::Kind::Name: case ScreenAction::Kind::None: break; // a name: above
    }
}

bool Context::plugin_screen_up() {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0 || !plugins || !ui.plugin_panel.screen) return false;
    // Below its top on a page that takes its knobs a set at a time, as B1's label says (plugin_up_key()).
    const uint8_t keys = plugins->screen_keys(unsigned(at.entry));
    if (!(keys & screen_key_up) || !(keys & screen_key_sets)) return false;
    if (!send_screen_input(unsigned(at.entry), {ScreenKey::Up, 1, ui.shift})) return false;
    release_pots(ui);
    return true;
}

bool Context::plugin_screen_pot(unsigned k, int detents) {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || !plugins || !ui.plugin_panel.screen || !ui.plugin_panel.screen_set.sets || k >= 3) return false;
    return send_screen_input(unsigned(at.entry), {ScreenKey::Pot, int32_t(detents), ui.shift, uint8_t(k)});
}

bool Context::plugin_screen_back() {
    const auto at = plugin_screen_place(project, ui);
    if (at.entry < 0 || at.area != 0) return false;
    if (plugins && ui.plugin_panel.screen && (plugins->screen_keys(unsigned(at.entry)) & screen_key_back)
        && send_screen_input(unsigned(at.entry), {ScreenKey::Back, 1, ui.shift}))
        return true;
    plugin_screen_leave();
    return true;
}

// Out of a plug-in's own page: an effect's full page back to its chain (or to the Device View it was entered from),
// a PLUGIN track's PANEL to its EDIT, where the Device View's sound item shows it, a MIDI FX's to its slots.
void Context::plugin_screen_leave() {
    if (note_fx_full(project, ui)) { ui.note_fx_panel = false; return; }
    if (ui.fx_panel) {
        ui.fx_panel = false;
        if (std::exchange(ui.fx_panel_device, false) && fx_chain_page(ui.page)) open(PageId::Stage);
        return;
    }
    const auto& t = track();
    if (ui.page == PageId::Stage && t.engine == EngineKind::Plugin && stage_find(t.engine, StageKind::PluginEdit).found)
        stage_go(ui, t.engine, StageKind::PluginEdit);
}

int Context::plugin_in_focus() const {
    const auto& t = project.tracks[ui.track % track_count];
    if (ui.page == PageId::PluginPresets && ui.presets_entry < max_plugins) return ui.presets_entry;
    // A door to a chain (the mixer's FX block, a chain page, Stage's FX: shell/bindings.h fx_door_chain): its effect in
    // hand, when that is a plug-in.
    if (const int n = fx_door_chain(project, ui); n >= 0) {
        const unsigned k = ui.fx_cursor[UiState::cursor_of(unsigned(n))];
        const auto& chain = project.chain(unsigned(n));
        if (k < chain.count() && chain.slots[k].kind == plugin_effect_kind && unsigned(chain.slots[k].params[0]) < max_plugins)
            return chain.slots[k].params[0];
        if (ui.page != PageId::Stage) return -1;
    }
    if (const int entry = note_fx_entry(project, ui); entry >= 0) return entry; // Stage's MIDI FX: the one in hand
    if (ui.page == PageId::Stage && t.engine == EngineKind::Plugin && t.plugin < max_plugins) return t.plugin; // B1 PRESETS, EDIT (and FX on no plug-in)
    return -1;
}

void Context::plugins_tick(uint32_t at) {
    if (!plugins) return;
    if ((ui.page == PageId::Plugins || ui.page == PageId::Modules) && !plugin_place_there(project, ui)) close_plugin_picker(); // another track, an undo
    plugins->picker_shown(ui.page == PageId::Plugins);
    if (plugins->take_mark_failed()) notice(ui::Icon::Warn, "Not saved");
    if (library) plugins->set_card(library->card()); // the card's top folder, as the sample library found it
    split_shared_plugins();
    if (stock_knob_fx()) stock_vst_tick(); // Purist's Knob FX on a card VST2 effect (phase 9)
    keep_let_go(); // before sync() lets go of what an edit no longer uses
    sync_plugins();
    delete_tick(*this); // the picker listed again once a plug-in is deleted (shell/delete_jobs.h)
    // The web page installed or deleted a plug-in: an open picker lists again, its cursor on the plug-in it was on.
    if (plugins->card_changes() != plugin_card_seen) {
        plugin_card_seen = plugins->card_changes();
        if (ui.page == PageId::Plugins) {
            auto view = plugins->view();
            const PluginFile on = ui.plugins_cursor < view.files.size() ? view.files[ui.plugins_cursor] : PluginFile {};
            plugin_came_back = false;
            plugins->relist(on.path, on.id);
        }
    }
    if (ui.page == PageId::Plugins && plugins->changes() != plugin_view_seen) { // the picker's rows, and where going up lands
        plugin_view_seen = plugins->changes();
        auto view = plugins->view();
        ui.plugins_count = uint16_t(view.files.size());
        if (view.came_from >= 0 && !plugin_came_back) { ui.plugins_cursor = uint16_t(view.came_from); plugin_came_back = true; }
        else if (view.note_fx) // it fills in as plug-ins are opened: the cursor stays on its row
            if (const int row = plugin_row_seen(view.files, true); row >= 0) ui.plugins_cursor = uint16_t(row);
        see_plugin_rows(view.files, view.note_fx);
        if (ui.plugins_cursor >= ui.plugins_count) ui.plugins_cursor = uint16_t(ui.plugins_count ? ui.plugins_count - 1 : 0);
    }
    { // A plug-in's own screen in view: what it is told, each tick, so a pot reaches its picture at once.
        const ScreenView view = plugin_screen_view();
        plugins->screen_view(view);
        // Back at the top of the page in view (plugin_screen_back()): out of it, if it is still the one in view.
        if (const uint32_t left = plugins->take_screens_left(); view.entry < max_plugins && (left >> view.entry) & 1u && view.area == 0)
            plugin_screen_leave();
        static std::vector<std::pair<unsigned, ScreenAction>> actions; // the MIDI thread's, its room kept
        actions.clear();
        plugins->take_screen_actions(actions);
        for (const auto& [entry, action] : actions) plugin_page_action(entry, action);
    }
    companion_requests();
    { // issue 99: the selected plug-in track's own pad colours, for the pad lights; a MIDI FX's on its full page first
        const auto& t = track();
        const auto page = plugin_screen_place(project, ui);
        ui.plugin_pads_on = (note_fx_full(project, ui) && page.entry >= 0 && page.area == 0 && plugins->screen_pads(unsigned(page.entry), ui.plugin_pads))
            || (t.engine == EngineKind::Plugin && t.plugin < max_plugins && plugins->screen_pads(t.plugin, ui.plugin_pads));
    }
    // The cards' texts twenty times a second; at once for another plug-in in focus, so a track whose plug-in draws its
    // own screen opens on PANEL, not on PRESETS for a moment (shell/features.h, plugin_screen_staged()).
    const int entry = plugin_in_focus();
    if (at - plugin_panel_at < 50 && (entry < 0 || unsigned(entry) == ui.plugin_panel.entry)) return;
    plugin_panel_at = at;
    { // the selected track's drum voices, for Keys and the pad lights (loaded after the pick, so asked each time)
        const auto& t = track();
        if (t.engine == EngineKind::Plugin && drum_pads(t)) plugins->drum_voices(t.plugin, ui.drum_voices);
        else if (ui.drum_voices.entry != no_plugin) ui.drum_voices = DrumVoices {};
    }
    if (entry < 0) { ui.plugin_panel = PluginPanel {}; ui.plugin_screen_due = no_plugin; return; }
    const PluginPanel was = ui.plugin_panel;
    plugins->panel(unsigned(entry), ui.plugin_row[size_t(entry)], ui.plugin_panel);
    if (const auto& now_there = ui.plugin_panel; was.entry == entry && was.screen && now_there.screen)
        for (unsigned k = 0; k < 3; ++k) // its screen puts another value on the knob (a MIDI FX's, another set of a module's)
            if (was.screen_params[k] != now_there.screen_params[k] || was.screen_set.set != now_there.screen_set.set
                || was.screen_set.cells[k].kind != now_there.screen_set.cells[k].kind)
                release(ui.pots[k]);
    ui.plugin_row[size_t(entry)] = ui.plugin_panel.row; // clamped to its rows
    plugin_screen_first(project, ui); // a plug-in just picked: its own screen once it is open (shell/screen_view.h)
}

} // namespace melodee
