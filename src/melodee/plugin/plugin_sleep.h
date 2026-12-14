// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include "melodee/plugin/plugin_panel.h"
#include "melodee/shell/midi_route.h"
#include <cstdint>
#include <string>
#include <vector>

// What the plug-in rack (plugin/plugin_rack.h) decides for one entry at each
// sync(), apart from the plug-in itself, so the host tests can follow it.
// Freeze plan F2d: an entry used only by deep-frozen tracks sleeps. It is not
// loaded (a project opened with it never opens it), or a loaded one is let
// go with its state taken first; its state is then kept as it is, saved with
// the project untouched, and the entry loads with it when its track thaws.
namespace melodee {

// The tracks whose clip goes out as MIDI, a bit a track: a MIDI track, and one with a channel under Pad MIDI Out
// Always (Empty sends only notes with no sound, which a track with a sound never has: EngineHost::out_wanted()). A
// deep-frozen one still sends it, through its MIDI FX, its prints playing beside.
inline uint32_t midi_senders(const Project& project, const MidiConfig& config) {
    uint32_t out = 0;
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& track = project.tracks[t];
        if (track.engine == EngineKind::Midi || (config.pad_out == PadMidiOut::Always && out_channel_of(config, track))) out |= 1u << t;
    }
    return out;
}

// `entry` used by a track not in `asleep` (a bit a track: its plug-in, or a plug-in on its chain or in its MIDI FX), by
// the MIDI FX of one in `asleep` that still sends MIDI (`senders`, midi_senders()), or by a bus's, the master's or a
// submix's chain.
inline bool plugin_used_awake(const Project& project, unsigned entry, uint32_t asleep, uint32_t senders = 0) {
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& track = project.tracks[t];
        const bool sleeps = (asleep >> t) & 1;
        if (!sleeps && track.engine == EngineKind::Plugin && track.plugin == entry) return true;
        if (sleeps && !((senders >> t) & 1)) continue;
        for (const auto& s : track.note_fx.slots)
            if (s.kind == NoteFxKind::Plugin && unsigned(s.params[0]) == entry) return true;
    }
    for (unsigned n = 0; n < mix_chain_count; ++n) { // the submixes' chains too
        if (n < track_count && ((asleep >> n) & 1)) continue;
        for (const auto& s : project.chain(n).slots)
            if (s.kind == plugin_effect_kind && unsigned(s.params[0]) == entry) return true;
    }
    return false;
}

// `entry` plays notes in a MIDI FX slot, and in no other place (one shared as no entry was free: plugin/plugin_users.h):
// the rack opens it for that, at the device's rate and never asleep while its slot is on.
inline bool plugin_plays_notes(const Project& project, unsigned entry) {
    bool out = false;
    for (const auto& track : project.tracks) {
        if (track.engine == EngineKind::Plugin && track.plugin == entry) return false;
        for (const auto& s : track.note_fx.slots) out |= s.kind == NoteFxKind::Plugin && unsigned(s.params[0]) == entry;
    }
    for (unsigned n = 0; out && n < mix_chain_count; ++n)
        for (const auto& s : project.chain(n).slots)
            if (s.kind == plugin_effect_kind && unsigned(s.params[0]) == entry) return false;
    return out;
}

// The entries track `t` uses, a bit an entry: its plug-in, its chain's and its MIDI FX's. Its thaw waits for them.
inline uint32_t track_plugins(const Project& project, unsigned t) {
    static_assert(max_plugins <= 32, "a bit an entry");
    const auto& track = project.tracks[t % track_count];
    uint32_t out = 0;
    auto add = [&](unsigned entry) { if (entry < max_plugins) out |= 1u << entry; };
    if (track.engine == EngineKind::Plugin) add(track.plugin);
    for (const auto& s : track.fx.slots) if (s.kind == plugin_effect_kind) add(unsigned(s.params[0]));
    for (const auto& s : track.note_fx.slots) if (s.kind == NoteFxKind::Plugin) add(unsigned(s.params[0]));
    return out;
}

// One entry's bookkeeping (the rack's Entry adds the plug-in, its error and its file).
struct PluginPlan {
    std::string path;                 // what is loaded or loading; empty: none
    int32_t id = 0;                   // which plug-in of its bundle (0: the first)
    uint32_t generation = 0;          // bumped at each change, so a slow load that lost the race is dropped
    double rate = 0;                  // what it was opened at
    bool note_fx = false;             // and whether for a MIDI FX slot (plugin_plays_notes())
    PluginStatus status = PluginStatus::None;
    std::vector<uint8_t> state;       // to load with
    bool reload = false;              // a new project: open it again (with `state`) even where the path is the same
    bool asleep = false;              // wanted, but only by deep-frozen tracks: not loaded, `state` kept
};

// Keep: nothing to do. Changed: its bookkeeping moved, nothing to load or let go. Load, Unload: as they say.
// Sleep: the plug-in loaded let go, its state taken first (the rack's job). Rerate: Load, after the caller took the
// loaded plug-in's state into `state` (a new device rate keeps it, and so does a place in or out of MIDI FX).
enum class PluginStep : uint8_t { Keep, Changed, Load, Unload, Sleep, Rerate };

// `want`, `id`: what the project names for the entry ("" nothing uses it); `only_asleep`: every use is a
// deep-frozen track's; `loaded`: a plug-in is in place now; `note_fx`: it is for a MIDI FX slot.
inline PluginStep plan_plugin(PluginPlan& e, const std::string& want, int32_t id, bool only_asleep, double rate, bool loaded,
                              bool note_fx = false) {
    const bool same = want == e.path && id == e.id;
    if (!want.empty() && only_asleep) {
        if (e.asleep && same) return PluginStep::Keep;
        const bool busy = loaded || e.status == PluginStatus::Loading;
        if (!same && !e.path.empty() && !e.reload) e.state.clear(); // another plug-in in this entry: its own defaults
        e.path = want;
        e.id = id;
        e.asleep = true;
        e.reload = false;
        ++e.generation; // a load under way is dropped
        e.status = PluginStatus::None;
        if (!busy) return PluginStep::Changed;
        return same ? PluginStep::Sleep : PluginStep::Unload;
    }
    const bool woke = e.asleep && !want.empty();
    e.asleep = false;
    const bool rerate = !want.empty() && same && e.rate != 0 && (e.rate != rate || e.note_fx != note_fx) && e.status == PluginStatus::Ready;
    const bool again = (e.reload || woke) && !want.empty();
    e.reload = false;
    if (same && !rerate && !again) return PluginStep::Keep;
    const bool keep_live = rerate && loaded;
    // Another plug-in in this entry: its own defaults; but a project just opened (`reload`) brought its own state.
    if (!keep_live && !same && !e.path.empty() && !want.empty() && !again) e.state.clear();
    e.path = want;
    e.id = id;
    e.rate = rate;
    e.note_fx = note_fx;
    ++e.generation;
    if (want.empty()) {
        e.status = PluginStatus::None;
        e.state.clear();
        return PluginStep::Unload;
    }
    e.status = PluginStatus::Loading;
    return keep_live ? PluginStep::Rerate : PluginStep::Load;
}

} // namespace melodee
