// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/print.h"
#include "melodee/model/project.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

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
// Whether a track can be frozen: it has a sound, and no pads sent to submixes (a print holds the whole kit).
inline bool can_freeze(const Track& track) {
    if (!track.used() || track.engine == EngineKind::Midi) return false;
    if (track.engine == EngineKind::Sampler) for (const auto& pad : track.pads) if (pad.used() && pad.out) return false;
    return true;
}
// Track `t` holds another content now (a copy, an undo): a deep freeze plays nothing live, so it takes that content's
// clips. Another freeze keeps the clips picked for it; the rest play live.
inline void freeze_takes(TrackFreeze& f, const Project& project, const PatternBank& bank, unsigned t) {
    if (f.state == FreezeState::Deep) f.patterns = clips_to_print(project, bank, t);
}
// The clips a deep freeze prints by itself, beside those it holds (not saved): `adding` until their print lands, `failed`
// those that did not print, not tried again until the project is opened, the track frozen again or another's content put on it.
struct AddedPrints {
    ClipSet adding {}, failed {};
};

// The clips without notes a deep freeze `f` of track `t` holds no print of and the track plays now: one launched, put in
// the song or kept in a scene since. Nothing plays them live. Not one asked for already (`added`).
inline ClipSet clips_to_add(const Project& project, const PatternBank& bank, unsigned t, const TrackFreeze& f, const AddedPrints& added) {
    ClipSet out {};
    if (f.state != FreezeState::Deep || !plays_own_notes(project.tracks[t % track_count])) return out;
    for (unsigned p = 0; p < pattern_count; ++p)
        if (!f.plays(p) && !has_clip(added.adding, p) && !has_clip(added.failed, p) && bank.at[t % track_count][p].empty() && clip_used(project, t, p))
            out[p / 64] |= uint64_t(1) << (p % 64);
    return out;
}

// Which of the tracks waiting for prints (`waiting`, a bit each) is next, -1 none: the first one whose freeze has its own
// to check, as it may be silent until then; with none, the first one with new clips, whose prints play meanwhile.
inline int next_to_print(uint32_t waiting, const std::array<AddedPrints, track_count>& added) {
    int first = -1;
    for (unsigned t = 0; t < track_count; ++t) {
        if (!((waiting >> t) & 1)) continue;
        if (added[t].adding == ClipSet {}) return int(t);
        if (first < 0) first = int(t);
    }
    return first;
}

// What a job for the freeze `f` of track `t` prints, the freeze's own clips first: those with notes, and where a plug-in
// plays by itself all it holds, also one nothing plays now.
inline std::vector<uint8_t> clips_in_job(const Project& project, const PatternBank& bank, unsigned t, const TrackFreeze& f, const ClipSet& adding) {
    std::vector<uint8_t> out;
    const bool own_notes = plays_own_notes(project.tracks[t % track_count]);
    auto prints = [&](unsigned p) { return own_notes || !bank.at[t % track_count][p].empty(); };
    for (unsigned p = 0; p < pattern_count; ++p) if (f.plays(p) && prints(p)) out.push_back(uint8_t(p));
    for (unsigned p = 0; p < pattern_count; ++p) if (!f.plays(p) && has_clip(adding, p) && prints(p)) out.push_back(uint8_t(p));
    return out;
}

// Of a job's `clips`, those its pack holds: the ones `printed`. An `added` one that failed is left out; false: one of the
// freeze's own failed, and there is no pack.
inline bool clips_in_pack(std::vector<uint8_t>& clips, const ClipSet& added, const ClipSet& printed) {
    for (uint8_t p : clips) if (!has_clip(printed, p) && !has_clip(added, p)) return false;
    clips.erase(std::remove_if(clips.begin(), clips.end(), [&](uint8_t p) { return !has_clip(printed, p); }), clips.end());
    return true;
}

// A job that had `added` has ended, its pack holding `in_pack` (no pack: none). The clips in it join the freeze `f`, the
// rest have failed. True when `f` has changed.
inline bool prints_landed(TrackFreeze& f, AddedPrints& more, const ClipSet& added, const ClipSet& in_pack) {
    bool changed = false;
    for (size_t n = 0; n < added.size(); ++n) {
        const uint64_t made = added[n] & in_pack[n];
        changed |= made != 0;
        f.patterns[n] |= made;
        more.failed[n] |= added[n] & ~in_pack[n];
        more.adding[n] &= ~added[n];
    }
    return changed;
}

// How a freeze's job ended. Replaced: a later ask has queued its own (a freeze, an unfreeze, a copy, another project
// opened: each gives the track a new serial). Renamed: the project is saved under another name since, its serials as they were.
// NotSent: the audio thread's queue was full.
enum class PrintEnd : uint8_t { Ready, Replaced, Renamed, Failed, NotSent };
inline PrintEnd print_end(bool same_serial, bool same_path, bool pack) {
    return !same_serial ? PrintEnd::Replaced : !same_path ? PrintEnd::Renamed : pack ? PrintEnd::Ready : PrintEnd::Failed;
}

// What a job of track `t` that had `added` and plays nothing (`end`) does to the track's sets and the tracks `waiting`.
// Renamed and NotSent are asked for again: the freeze's own job by its bit, new clips by clips_to_add().
inline void print_lost(PrintEnd end, AddedPrints& more, uint32_t& waiting, unsigned t, const ClipSet& added) {
    if (end == PrintEnd::Ready || end == PrintEnd::Replaced) return;
    if (end != PrintEnd::Failed && added == ClipSet {}) waiting |= 1u << t;
    for (size_t n = 0; n < added.size(); ++n) {
        more.adding[n] &= ~added[n];
        if (end == PrintEnd::Failed) more.failed[n] |= added[n];
    }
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
