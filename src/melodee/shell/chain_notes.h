// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/print.h"
#include "melodee/model/project.h"
#include <array>
#include <cstdint>

// A plug-in in a track's MIDI FX can play notes of its own, with none in the clip. So a clip without notes can sound,
// and so can a pad no clip hits: what a freeze prints (shell/print_jobs.cpp) and the pads a song's stems hold
// (shell/render.cpp).
namespace melodee {

using ClipSet = std::array<uint64_t, (pattern_count + 63) / 64>; // a bit a clip of a track, as TrackFreeze::patterns
inline bool has_clip(const ClipSet& set, unsigned clip) { clip %= pattern_count; return (set[clip / 64] >> (clip % 64)) & 1; }

// Whether a plug-in that is on in the track's MIDI FX can play by itself.
inline bool plays_own_notes(const Track& track) {
    if (!note_fx_takes(track.engine)) return false;
    for (const auto& slot : track.note_fx.slots) if (slot.kind == NoteFxKind::Plugin && !slot.bypass) return true;
    return false;
}

// Whether clip `p` of track `t` has a place to play: the track is on it or has it in its chain, or a scene or the song
// (a muted clip's place none) plays it there.
inline bool clip_used(const Project& project, unsigned t, unsigned p) {
    t %= track_count; p %= pattern_count;
    const auto& track = project.tracks[t];
    if (track.pattern % pattern_count == p) return true;
    for (unsigned n = 0; track.chained() && n < track.chain_count && n < max_chain; ++n) if (track.chain[n] % pattern_count == p) return true;
    for (const auto kept : track.in_scene) if (kept == p + 1) return true;
    for (unsigned n = 0; n < project.song.count; ++n) {
        const auto& clip = project.song.clips[n];
        if (clip.track == t && !clip.muted && clip.pattern % pattern_count == p) return true;
    }
    return false;
}

// What a freeze of track `t` prints: each clip with notes (`notes`: clip `p` has some), and where a plug-in plays by
// itself each one used.
inline bool clip_prints(const Project& project, unsigned t, unsigned p, bool notes) {
    return notes || (plays_own_notes(project.tracks[t % track_count]) && clip_used(project, t, p));
}
inline ClipSet clips_to_print(const Project& project, const PatternBank& bank, unsigned t) {
    ClipSet out {};
    for (unsigned p = 0; p < pattern_count; ++p)
        if (clip_prints(project, t, p, !bank.at[t % track_count][p].empty())) out[p / 64] |= uint64_t(1) << (p % 64);
    return out;
}
// The clips without notes a deep freeze `f` of track `t` holds no print of and the track plays now: one launched, put in
// the song or kept in a scene since. Nothing plays them live.
inline ClipSet clips_to_add(const Project& project, const PatternBank& bank, unsigned t, const TrackFreeze& f) {
    ClipSet out {};
    if (f.state != FreezeState::Deep || !plays_own_notes(project.tracks[t % track_count])) return out;
    for (unsigned p = 0; p < pattern_count; ++p)
        if (!f.plays(p) && bank.at[t % track_count][p].empty() && clip_used(project, t, p)) out[p / 64] |= uint64_t(1) << (p % 64);
    return out;
}

// The kit pads a song can play on track `t`: those its clips hit (a muted one's none), where a plug-in plays by itself
// those with a MIDI key (A01 to F12), and the pads either links to (Pad Link), each holding a sound.
inline std::array<bool, sampler_pads> song_pads(const Project& project, const PatternBank& bank, unsigned t) {
    t %= track_count;
    const auto& pads = project.tracks[t].pads;
    std::array<bool, sampler_pads> hit {};
    for (unsigned n = 0; n < project.song.count; ++n) {
        const auto& clip = project.song.clips[n];
        if (clip.track != t || clip.muted) continue;
        for (const auto& e : bank.at[t][clip.pattern % pattern_count].events) {
            const int pad = int(e.key) - int(sampler_first_note);
            if (pad >= 0 && pad < int(sampler_pads)) hit[size_t(pad)] = true;
        }
    }
    if (plays_own_notes(project.tracks[t])) for (unsigned key = sampler_first_note; key < 128; ++key) hit[key - sampler_first_note] = true;
    for (unsigned pad = 0; pad < sampler_pads; ++pad) { // a linked pad plays with it, and what that one links to
        if (!hit[pad]) continue;
        unsigned at = pad;
        for (unsigned k = 0; k < 16 && pads[at].link; ++k) {
            at = at / 16 * 16 + (pads[at].link - 1u) % 16;
            if (hit[at]) break;
            hit[at] = true;
        }
    }
    for (unsigned pad = 0; pad < sampler_pads; ++pad) hit[pad] &= pads[pad].used();
    return hit;
}

} // namespace melodee
