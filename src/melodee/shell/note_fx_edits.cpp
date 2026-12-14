// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// MIDI FX on the MIDI thread: Context's jobs on the chain of the track in hand, its undo, and the project's key told to
// the audio thread. What they do to a chain is in shell/note_fx_jobs.h, plain data that the host tests run.
#include "melodee/engine/engine_host.h"
#include "melodee/shell/context.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/undo_scope.h"
#include <algorithm>
#include <memory>
#include <string>

namespace melodee {
using Type = Command::Type;

// MIDI FX on the track in hand (shell/note_fx_jobs.h). Each is one undo step and changes no clip; a frozen track asks
// first, its prints being made through them. While a take records no step is kept, as with the other effects.
void Context::change_note_fx(const NoteFxChain& next, const std::string& what) {
    const unsigned t = ui.track % track_count;
    if (same_note_fx(track().note_fx, next)) return; // two alike that changed places: no step
    close_gesture(); // a pot's turns just made: their own step, before this one
    Edit e;
    e.what = what; e.track = uint8_t(t);
    e.note_fx_before = std::make_unique<NoteFxChain>(track().note_fx);
    e.note_fx_after = std::make_unique<NoteFxChain>(next);
    restore_note_fx(t, next);
    dirty = true;
    if (!ui.recording) edits.push(std::move(e));
}

bool Context::add_note_fx(NoteFxKind kind) {
    const unsigned t = ui.track % track_count;
    if (kind == NoteFxKind::None || kind == NoteFxKind::Plugin || unsigned(kind) >= unsigned(NoteFxKind::Count)) return false; // a plug-in comes with its entry, from its picker
    if (!note_fx_takes(track().engine)) return false; // an audio track has none
    if (kind == NoteFxKind::Scale && track().engine == EngineKind::Sampler) return false; // another key is another pad
    if (frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return false;
    NoteFxChain next = track().note_fx;
    if (!insert_note_fx(next, ui.note_fx_cursor[t], start_note_fx(kind, project, t))) { notice(ui::Icon::Ban, "MIDI FX full"); return false; }
    change_note_fx(next, "Add " + note_fx_name(project, new_note_fx(kind)));
    return true;
}

bool Context::replace_note_fx(unsigned slot, NoteFxKind kind) {
    const unsigned t = ui.track % track_count;
    if (kind == NoteFxKind::None || kind == NoteFxKind::Plugin || unsigned(kind) >= unsigned(NoteFxKind::Count)) return false; // as add_note_fx()
    if (kind == NoteFxKind::Scale && track().engine == EngineKind::Sampler) return false;
    NoteFxChain next = track().note_fx;
    if (slot >= next.count()) return false;
    if (next.slots[slot].kind == kind) return true; // it is that one already: its values stay
    if (frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return false;
    next.slots[slot] = start_note_fx(kind, project, t);
    change_note_fx(next, "Change to " + note_fx_name(project, next.slots[slot]));
    return true;
}

void Context::remove_note_fx(unsigned slot) {
    const unsigned t = ui.track % track_count;
    NoteFxChain next = track().note_fx;
    const std::string name = note_fx_name(project, next.slots[slot % note_fx_slots]);
    if (!take_note_fx(next, slot) || frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return;
    auto& cursor = ui.note_fx_cursor[t]; // stays on the effect it was on, or on the next; the last one gone: the one before
    if (cursor && (slot < cursor || cursor >= next.count())) --cursor;
    change_note_fx(next, "Remove " + name);
}

void Context::copy_note_fx(unsigned slot) {
    const unsigned t = ui.track % track_count;
    NoteFxChain next = track().note_fx;
    if (slot >= next.count() || frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return;
    const NoteFxSlot copied = next.slots[slot]; // a plug-in gets an entry of its own at the next look (split_shared_plugins())
    if (!insert_note_fx(next, slot + 1, copied)) { notice(ui::Icon::Ban, "MIDI FX full"); return; }
    change_note_fx(next, "Copy " + note_fx_name(project, copied));
    ui.note_fx_cursor[t] = uint8_t(slot + 1); // onto the copy
}

void Context::move_note_fx(unsigned slot, int way) {
    const unsigned t = ui.track % track_count;
    NoteFxChain next = track().note_fx;
    if (!swap_note_fx(next, slot, way) || frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return;
    change_note_fx(next, "Move " + note_fx_name(project, next.slots[size_t(int(slot) + way)]));
    if (ui.note_fx_cursor[t] == slot) ui.note_fx_cursor[t] = uint8_t(int(slot) + way); // goes with it
}

void Context::toggle_note_fx(unsigned slot) {
    const unsigned t = ui.track % track_count;
    NoteFxChain next = track().note_fx;
    if (slot >= next.count() || frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0})) return;
    auto& s = next.slots[slot];
    s.bypass = !s.bypass;
    change_note_fx(next, note_fx_name(project, s) + (s.bypass ? " off" : " on"));
}

void Context::set_note_fx(unsigned slot, unsigned param, int value) {
    const unsigned t = ui.track % track_count;
    auto& chain = track().note_fx;
    if (slot >= chain.count() || param >= chain.slots[slot].params.size()) return;
    if (!note_fx_has(chain.slots[slot].kind, param, track().engine == EngineKind::Sampler)) return; // none there (a plug-in's first is its entry)
    const auto& info = note_fx_info(chain.slots[slot].kind).params[param];
    value = std::clamp<int>(value, info.low, info.high);
    if (chain.slots[slot].params[param] == value) return;
    const UndoScope scope {UndoScope::Kind::NoteFx, uint8_t(t), 0};
    if (frozen_edit(scope)) return;
    touch_scope(scope, slot << 8 | param);
    chain.slots[slot].params[param] = int16_t(value);
    send({Type::NoteFx, uint8_t(t), uint8_t(param), uint16_t(slot), int16_t(value)});
}

// The project's key (`key`) or scale about to become `value`: a frozen track whose print holds it through SCALE asks
// "Unfreeze track N?" first where a note of it changes, the first such track named. Everything that sets them goes through apply().
bool Context::frozen_key_edit(bool key, int value) {
    if (value == int(key ? project.root : project.scale)) return false;
    const int t = frozen_in_key(project, prints.freeze, key ? unsigned(value) : project.root, key ? project.scale : unsigned(value));
    return t >= 0 && frozen_edit(UndoScope {UndoScope::Kind::NoteFx, uint8_t(t), 0});
}

// SCALE plays from the project's key and scale (scale_follows()), and leaves a track on the Drums layout as it is.
// Whatever changed them (Settings, Stage, an undo, another project), the audio thread is told here, at the next tick; a
// full queue, the one after. Straight to the host: it changes nothing in the project.
void Context::note_key_tick() {
    const Command now_key = note_key_command(project);
    if (note_key_sent && note_key_sent->index == now_key.index && note_key_sent->value == now_key.value && note_key_sent->position == now_key.position) return;
    if (host.send(now_key)) note_key_sent = now_key;
}

void Context::restore_note_fx(unsigned t, const NoteFxChain& value) {
    auto& chain = project.tracks[t % track_count].note_fx;
    if (t % track_count == ui.track % track_count && ui.page == PageId::Stage) { // another effect under the cursor: nothing open stays on it
        const auto &was = chain.slots[note_fx_at(project, ui)], &now_there = value.slots[note_fx_at(project, ui)];
        const bool other = was.kind != now_there.kind || (was.kind == NoteFxKind::Plugin && was.params[0] != now_there.params[0]);
        if (other || chain.count() != value.count()) close_note_fx(ui);
    }
    if (t % track_count == ui.track % track_count) { // other values under the pots, or another effect of the same kind; a bypass alone changes none
        const unsigned at = note_fx_at(project, ui);
        bool other = chain.count() != value.count() || chain.slots[at].params != value.slots[at].params;
        for (unsigned n = 0; n < note_fx_slots; ++n) other = other || chain.slots[n].kind != value.slots[n].kind;
        if (other) release_pots(ui);
    }
    const auto commands = note_fx_commands(t % track_count, chain, value);
    chain = value;
    for (const auto& c : commands) send(c);
    keep_note_fx_cursors(ui, project);
}

} // namespace melodee
