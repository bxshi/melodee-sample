// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include "melodee/model/scene_links.h"
#include "melodee/shell/ui_state.h"
#include "melodee/shell/app_profile.h"
#include <algorithm>

// Sequences first. A sequence (the model's Scene) keeps a pattern, or off, for each track, and a pattern picked by
// hand is kept in the sequence in hand (model/scene_links.h). Seq opens the Sequences page (shell/page_stack.h),
// whose pads launch a sequence at the next bar: each track on its kept pattern, a track kept off stops, a track it
// keeps nothing for plays on. An empty kept pattern takes the sequence's length, so a take recorded on it fits. Seq
// held makes the pads the selected track's patterns on any page, as the Patterns page's pads are (B1 again): a pad
// launches that track only, and is kept. The track list on Patterns marks a track off its kept pattern (a follow
// action, a chain, Song). Shift + pad, Seq held or on Patterns, launches the sequence; Shift + pads tapped in order
// while Seq and the first are held chain the sequences: the selected track's chain leads (shell/chain_jobs.cpp). Settings > SEQ >
// Seq + pad turns Seq held's two round (pad_launches_sequence). Pure, for the
// shell, the screen and the tests.
namespace melodee {

// Settings > SEQ > Sequences (Off by default): with it Off there are patterns only. No sequence is in hand, nothing is
// kept in one, nothing launches one, and the SEQ hub's B1 is Patterns alone. The stock app's sequencer
// (shell/app_profile.h) always has its sequences.
inline bool sequences_on(const UiState& ui) { return ui.settings.sequences || stock_sequencer(); }

// Whether a pad launches a sequence rather than the selected track's pattern: Shift + pad, or with Settings > SEQ >
// Seq + pad on Sequences (issue 50) Seq + pad, and Shift then gives the patterns. The setting only turns Seq held's
// pads round: on Patterns without Seq, Shift + pad stays the sequence.
inline bool pad_launches_sequence(const UiState& ui) { return sequences_on(ui) && ui.shift != (ui.seq_held && ui.settings.seq_pads_sequences); }
// Whether Seq held's pads launch sequences now (pad_launches_sequence). Not while patterns freeze (Seq + Sample
// Record) or a pattern copy waits for its pads.
inline bool sequences_on_pads(const UiState& ui) {
    return ui.seq_held && pad_launches_sequence(ui) && !ui.seq_print && ui.copying != UiState::Copying::Patterns;
}
// The same for the lights and the pads chip: with Erase held the pads clear the selected track's patterns.
inline bool sequences_lit(const UiState& ui) { return sequences_on_pads(ui) && !ui.erase; }

// The sequence in view: the sequence in hand.
inline unsigned sequence_in_view(const Project& project, const UiState&) { return project.scene % pattern_count; }
// A used track off what the sequence in hand keeps for it: on another pattern, or off where it keeps a pattern, or
// playing where it keeps off (moved by a follow action, a chain or Song). Launching the sequence puts it back.
inline bool own_pattern(const Project& project, const UiState& ui, unsigned t) {
    const auto& track = project.tracks[t % track_count];
    if (!track.used() || !sequences_on(ui)) return false;
    const int target = scene_target(track, sequence_in_view(project, ui));
    if (target == scene_plays_on) return false;
    if (target == scene_stops) return !track.off;
    return track.off || track.pattern % pattern_count != unsigned(target);
}
// How many tracks are off their kept pattern, and the first of them (-1: none).
inline unsigned own_patterns(const Project& project, const UiState& ui, int& first) {
    unsigned count = 0;
    first = -1;
    for (unsigned t = 0; t < track_count; ++t)
        if (own_pattern(project, ui, t)) { if (first < 0) first = int(t); ++count; }
    return count;
}

// A chain of sequences: whether the sequence ending on tick `end` is in its last bar, so the next is launched for the
// bar line. `ticks` is EngineHost::ticks(), the ticks played: the tick it names is still to come. At `end - bar` the
// bar line has not been played, and a launch for the next bar would take that one, a bar early.
inline bool sequence_chain_due(uint32_t ticks, uint32_t end, uint32_t bar) { return ticks + bar > end; }

// Sequence n launched: which tracks it can move (a used track it keeps a pattern or off for).
inline bool sequence_takes(const Track& track) { return track.used(); }
// The length an empty kept pattern of sequence n takes when the sequence is launched: the selected track's kept
// pattern when it has notes, else the longest kept pattern with notes, else `fallback` (the pattern the selected
// track plays now).
inline uint32_t sequence_length(const Project& project, const PatternBank& patterns, unsigned selected, unsigned n, uint32_t fallback) {
    n %= pattern_count;
    const int own = scene_target(project.tracks[selected % track_count], n);
    if (own >= 0 && !patterns.at[selected % track_count][unsigned(own)].empty() && patterns.at[selected % track_count][unsigned(own)].length)
        return patterns.at[selected % track_count][unsigned(own)].length;
    uint32_t longest = 0;
    for (unsigned t = 0; t < track_count; ++t) {
        const int target = scene_target(project.tracks[t], n);
        if (project.tracks[t].used() && target >= 0 && !patterns.at[t][unsigned(target)].empty())
            longest = std::max(longest, patterns.at[t][unsigned(target)].length);
    }
    return longest ? longest : fallback;
}

// FOLLOW TO ALL: whether used track t's pattern takes the follow action: one with notes, or (`sequences`: they are on) a
// silent one the sequence in hand keeps, so it lasts as long as the others and the track stays with them (issue 190).
inline bool follow_lands(const Project& project, const PatternBank& patterns, unsigned t, bool sequences) {
    const auto& track = project.tracks[t];
    if (!track.used() || track.off) return false;
    const unsigned at = track.pattern % pattern_count;
    return !patterns.at[t][at].empty() || (sequences && scene_target(track, project.scene % pattern_count) == int(at));
}

// Issue 212: the patterns of each track that a scene keeps beside another track's notes, where NEXT and PREV stop
// without notes of the track's own: it is silent in that scene, as the others play it. None with `sequences` off:
// each track's patterns are then its own row, and a follow action passes over the empty ones.
inline std::array<PatternSet, track_count> scene_clips(const Project& project, const PatternBank& patterns, bool sequences) {
    std::array<PatternSet, track_count> out;
    if (!sequences) return out;
    for (unsigned n = 0; n < pattern_count; ++n) {
        if (!scene_with(project, patterns, n)) continue;
        for (unsigned t = 0; t < track_count; ++t)
            if (const int target = scene_target(project.tracks[t], n); project.tracks[t].used() && target >= 0) out[t].set(unsigned(target));
    }
    return out;
}

// The sequence the tracks now play, after follow actions moved their patterns (issue 132): one keeping a pattern or
// off for at least one used track, where each used track it keeps one for is on it (`stopped`: a follow action's STOP,
// a bit a track). A track that is silent both here and there (no notes and no Motion, or stopped) is on it whatever
// its pattern: nothing follows on an empty track, and it held the sequence back (issue 186). The one in hand when it still fits, else the first after it that does, going round; -1 none.
inline int sequence_playing(const Project& project, const PatternBank& patterns, uint32_t stopped) {
    auto silent = [&](unsigned t, int target) {
        return target == scene_stops || (patterns.at[t][unsigned(target)].empty() && patterns.at[t][unsigned(target)].motion.empty());
    };
    auto fits = [&](unsigned n) {
        bool any = false;
        for (unsigned t = 0; t < track_count; ++t) {
            if (!project.tracks[t].used()) continue;
            const int target = scene_target(project.tracks[t], n);
            if (target == scene_plays_on) continue;
            const int now = scene_now(project, t, stopped);
            if (target == now) any = true;
            else if (!silent(t, target) || !silent(t, now)) return false;
        }
        return any;
    };
    const unsigned hand = project.scene % pattern_count;
    for (unsigned k = 0; k < pattern_count; ++k)
        if (fits((hand + k) % pattern_count)) return int((hand + k) % pattern_count);
    // None: the one the tracks that play are in, passing over those a silent pattern with no follow action holds where
    // they are (issue 212). They stay there until a launch, and the scene in hand moved on without them.
    auto waits = [&](unsigned t) {
        const int now = scene_now(project, t, stopped);
        return now >= 0 && silent(t, now) && !patterns.at[t][unsigned(now)].follow.on();
    };
    auto most = [&](unsigned n) {
        bool any = false;
        for (unsigned t = 0; t < track_count; ++t) {
            if (!project.tracks[t].used() || waits(t)) continue;
            const int target = scene_target(project.tracks[t], n), now = scene_now(project, t, stopped);
            if (target == scene_plays_on) continue;
            if (target == now) any |= !silent(t, now);
            else if (!silent(t, target) || !silent(t, now)) return false;
        }
        return any;
    };
    for (unsigned k = 0; k < pattern_count; ++k)
        if (most((hand + k) % pattern_count)) return int((hand + k) % pattern_count);
    return -1;
}

} // namespace melodee
