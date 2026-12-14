// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/model/scales.h"
#include "melodee/shell/notice.h"
#include <algorithm>
#include <utility>

namespace melodee {
using Type = Command::Type;

namespace {
bool same_slot(const NoteFxSlot& a, const NoteFxSlot& b) { return a.kind == b.kind && a.bypass == b.bypass && a.params == b.params; }
} // namespace

NoteFxSlot start_note_fx(NoteFxKind kind, const Project& project, unsigned t) {
    NoteFxSlot slot = new_note_fx(kind);
    if (kind != NoteFxKind::Scale) return slot;
    slot.params[0] = int16_t(project.scale == chromatic_scale ? ScaleMode::Steps : ScaleMode::Convert);
    const auto& track = project.tracks[t % track_count];
    if (slot.params[0] == int(ScaleMode::Steps)) slot.params[3] = int16_t(-track.transpose);
    slot.params[4] = track.octave;
    clamp_note_fx(slot);
    return slot;
}

bool insert_note_fx(NoteFxChain& chain, unsigned at, const NoteFxSlot& slot) {
    const unsigned count = chain.count();
    if (count >= note_fx_slots || !slot.used()) return false;
    at = std::min(at, count);
    for (unsigned k = count; k > at; --k) chain.slots[k] = chain.slots[k - 1];
    chain.slots[at] = slot;
    return true;
}

bool take_note_fx(NoteFxChain& chain, unsigned slot) {
    const unsigned count = chain.count();
    if (slot >= count) return false;
    for (unsigned k = slot + 1; k < count; ++k) chain.slots[k - 1] = chain.slots[k];
    chain.slots[count - 1] = NoteFxSlot {};
    return true;
}

bool swap_note_fx(NoteFxChain& chain, unsigned slot, int way) {
    const int count = int(chain.count()), to = int(slot) + way;
    if (slot >= unsigned(count) || to < 0 || to >= count || !way) return false;
    std::swap(chain.slots[slot], chain.slots[size_t(to)]);
    return true;
}

unsigned note_fx_last(const NoteFxChain& chain) { return std::min(chain.count(), note_fx_slots - 1); }

void keep_note_fx_cursors(UiState& ui, const Project& project) {
    for (unsigned t = 0; t < track_count; ++t)
        ui.note_fx_cursor[t] = uint8_t(std::min<unsigned>(ui.note_fx_cursor[t], note_fx_last(project.tracks[t].note_fx)));
}

std::vector<Command> note_fx_commands(unsigned t, const NoteFxChain& was, const NoteFxChain& next) {
    std::vector<Command> out;
    auto put = [&](unsigned slot, unsigned what, int value) { out.push_back({Type::NoteFx, uint8_t(t % track_count), uint8_t(what), uint16_t(slot), int16_t(value)}); };
    unsigned differ = 0, at = 0;
    for (unsigned k = 0; k < note_fx_slots; ++k) if (!same_slot(was.slots[k], next.slots[k])) { ++differ; at = k; }
    if (!differ) return out;
    if (differ == 1 && was.slots[at].kind == next.slots[at].kind) {
        const auto &a = was.slots[at], &b = next.slots[at];
        for (unsigned q = 0; q < b.params.size(); ++q) if (a.params[q] != b.params[q]) put(at, q, b.params[q]);
        if (a.bypass != b.bypass) put(at, note_fx_bypass, b.bypass);
        return out;
    }
    // The slots that end up on go first: the chain comes on with the first of them, or stays on, and is never off in
    // between. With none, every slot comes in bypassed or empty, and it is never on.
    for (bool on : {true, false}) for (unsigned k = 0; k < note_fx_slots; ++k) {
        const auto& s = next.slots[k];
        if ((s.used() && !s.bypass) != on) continue;
        put(k, note_fx_kind, int(s.kind) | (s.bypass ? note_fx_off : 0)); // with its initial values
        NoteFxSlot fresh = new_note_fx(s.kind);
        if (s.kind == NoteFxKind::Plugin) out.back().position = uint32_t(fresh.params[0] = s.params[0]); // and its entry
        for (unsigned q = 0; q < s.params.size(); ++q) if (s.params[q] != fresh.params[q]) put(k, q, s.params[q]);
    }
    return out;
}

Command note_key_command(const Project& project) {
    Command c {Type::NoteKey, 0, 0, project.root, int16_t(project.scale)};
    for (unsigned t = 0; t < track_count; ++t) if (drum_pads(project.tracks[t])) c.position |= 1u << t;
    return c;
}

int frozen_in_key(const Project& project, const std::array<TrackFreeze, track_count>& freeze, unsigned root, unsigned scale) {
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& track = project.tracks[t];
        if (!freeze[t].frozen() || !note_fx_takes(track.engine)) continue;
        if (track.engine == EngineKind::Sampler || drum_pads(track)) continue; // SCALE leaves a kit and the Drums layout as they are
        for (const auto& s : track.note_fx.slots)
            if (!s.bypass && scale_changes(s, project.root, project.scale, root, scale)) return int(t);
    }
    return -1;
}

bool same_note_fx(const NoteFxChain& a, const NoteFxChain& b) {
    return std::equal(a.slots.begin(), a.slots.end(), b.slots.begin(), same_slot);
}

std::string note_fx_name(const Project& project, const NoteFxSlot& slot) {
    if (slot.kind != NoteFxKind::Plugin) return note_fx_info(slot.kind).name;
    return notice_name(project.plugins[unsigned(slot.params[0]) % max_plugins].name);
}

} // namespace melodee
