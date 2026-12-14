// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include <array>

// One plug-in instance plays one place: which entry of Project::plugins each place gets. Plain data, so the host tests
// run it; Context::split_shared_plugins() tells the rack and the audio thread.
namespace melodee {

// An entry for a new plug-in: one never set first, else one nothing uses now; -1 none.
inline int free_plugin_entry(const Project& project) {
    for (unsigned e = 0; e < max_plugins; ++e) if (!project.plugins[e].used()) return int(e);
    for (unsigned e = 0; e < max_plugins; ++e) if (!plugin_used_by(project, e)) return int(e);
    return -1;
}

// Where a plug-in is used: a PLUGIN track's instrument (`at` the track), an effect (`at` the chain's number, `slot`),
// or a MIDI FX (`at` the track, `slot`).
struct PluginUse {
    enum class Kind : uint8_t { Instrument, Effect, NoteFx } kind = Kind::Instrument;
    unsigned at = 0, slot = 0;
};

// The second user of an entry and each after it onto an entry of its own with the same plug-in, in the project;
// moved(use, from, to) for each. With no entry free it stays shared (and is heard twice).
template <class Moved> void split_plugin_users(Project& project, Moved&& moved) {
    std::array<bool, max_plugins> seen {};
    auto claim = [&](unsigned entry) -> int { // -1: keep it; else the entry to move to
        if (entry >= max_plugins) return -1;
        if (!seen[entry]) { seen[entry] = true; return -1; }
        int copy = free_plugin_entry(project);
        if (copy < 0 || seen[size_t(copy)]) return -1;
        project.plugins[size_t(copy)] = project.plugins[entry];
        seen[size_t(copy)] = true;
        return copy;
    };
    for (unsigned t = 0; t < track_count; ++t) {
        auto& tr = project.tracks[t];
        if (tr.engine != EngineKind::Plugin) continue;
        const unsigned from = tr.plugin;
        if (int copy = claim(from); copy >= 0) { tr.plugin = uint8_t(copy); moved(PluginUse {PluginUse::Kind::Instrument, t, 0}, from, unsigned(copy)); }
    }
    for (unsigned n = 0; n < mix_chain_count; ++n) // every chain but the kit pads' (no plug-ins there)
        for (unsigned k = 0; k < project.chain(n).size; ++k) {
            auto& s = project.chain(n).slots[k];
            if (s.kind != plugin_effect_kind) continue;
            const unsigned from = unsigned(s.params[0]);
            if (int copy = claim(from); copy >= 0) { s.params[0] = int16_t(copy); moved(PluginUse {PluginUse::Kind::Effect, n, k}, from, unsigned(copy)); }
        }
    for (unsigned t = 0; t < track_count; ++t)
        for (unsigned k = 0; k < note_fx_slots; ++k) {
            auto& s = project.tracks[t].note_fx.slots[k];
            if (s.kind != NoteFxKind::Plugin) continue;
            const unsigned from = unsigned(s.params[0]);
            if (int copy = claim(from); copy >= 0) { s.params[0] = int16_t(copy); moved(PluginUse {PluginUse::Kind::NoteFx, t, k}, from, unsigned(copy)); }
        }
}

} // namespace melodee
