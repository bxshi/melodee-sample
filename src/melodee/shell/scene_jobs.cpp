// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Roadmap P5: scenes and follow actions. A scene (a sequence on screen) keeps a pattern, or off, for each track,
// with a name and a tempo of its own (model/scene_links.h, shell/sequences.h). A pattern picked by hand is kept in
// the sequence in hand (pick()); launching a sequence queues each track's kept pattern for its bar (Launch, shell/
// launch_at.cpp: as the longest pattern playing ends, or the next bar), stops a track kept off, and leaves a track it
// keeps nothing for playing. An empty kept pattern takes the sequence's length. Its tempo takes over on that bar,
// and the mutes it keeps. A mute set by hand is kept in the sequence in
// hand too (keep_mute()). A pattern's follow action (model/follow.h) is the audio thread's
// (EngineHost::follow); here the shell tells it which tracks play a chain (their follow actions wait) and follows
// what it brought, so a track's pattern is the one playing. Follow actions, chains and the song keep nothing.
#include "melodee/shell/context.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/sequences.h"
#include "melodee/model/scene_links.h"
#include "melodee/engine/engine_host.h"
#include <algorithm>
#include <string>

namespace melodee {
using Type = Command::Type;

uint32_t Context::stopped_now() const { return host.playing() && !host.song_playing() ? host.stopped_tracks() : 0; }

bool Context::keep(unsigned t, int target) {
    if (host.song_playing() || !sequences_on(ui)) return false; // the song plays the tracks, or Sequences is Off: nothing is kept
    const unsigned n = project.scene % pattern_count;
    std::array<uint8_t, track_count> before {};
    for (unsigned k = 0; k < track_count; ++k) before[k] = project.tracks[k].in_scene[n];
    bool first = keep_pick(project, n, t % track_count, target, stopped_now());
    for (unsigned k = 0; k < track_count; ++k) dirty |= project.tracks[k].in_scene[n] != before[k];
    return first;
}

void Context::keep_mute(unsigned t, bool on) {
    t %= track_count;
    if (host.song_playing() || !project.tracks[t].used() || !sequences_on(ui)) return; // the song plays the tracks, or Sequences is Off: nothing is kept
    const unsigned n = project.scene % pattern_count;
    std::array<uint8_t, track_count> before {};
    std::array<bool, track_count> muted {};
    for (unsigned k = 0; k < track_count; ++k) { before[k] = project.tracks[k].in_scene[n]; muted[k] = scene_muted(project.tracks[k], n); }
    melodee::keep_mute(project, n, t, on, stopped_now());
    for (unsigned k = 0; k < track_count; ++k)
        dirty |= project.tracks[k].in_scene[n] != before[k] || scene_muted(project.tracks[k], n) != muted[k];
}

bool Context::pick(unsigned t, unsigned p) { return pick(t, p, hand_launch(false)); }

bool Context::pick(unsigned t, unsigned p, LaunchAt at) {
    launch(t, p, at);
    return keep(t, int(p % pattern_count));
}

void Context::track_off(unsigned t, LaunchAt at) {
    t %= track_count;
    auto& tr = project.tracks[t];
    if (!chaining) { // off by hand: the chain ends, as a launch ends it
        tr.chain_count = 0; chain_queued[t] = false;
        if (chain_lead == int(t)) chain_lead = -1;
    }
    tr.off = true;
    send({Type::Pattern, uint8_t(t), uint8_t(at), 0, int16_t(-1)});
    if (recording_tracks >> t & 1) finish_launches(uint16_t(1u << t)); // Seq Record into the song: its clip ends
}

bool Context::pick_off(unsigned t) {
    track_off(t, hand_launch(false));
    return keep(t, scene_stops);
}

void Context::launch_scene(unsigned scene, bool quiet) {
    if (!sequences_on(ui)) { // Settings > SEQ > Sequences Off: patterns only (a pad, Program Change, a menu or Remote job)
        if (!quiet) notice(ui::Icon::Ban, "Scenes off");
        return;
    }
    scene %= pattern_count;
    const unsigned selected = ui.track % track_count;
    const LaunchAt at = chaining ? LaunchAt::NextBar : hand_launch(true); // a chain's: for the bar line, in its last bar
    jam_scene = int(scene); // jam capture: a marker on the bar it takes over on
    jam_scene_bar = host.playing() ? launch_tick(at, selected) / std::max(1u, project.bar_ticks()) : 0;
    unsigned playing = host.playing() ? unsigned(host.pattern_of(selected)) % pattern_count : track().pattern % pattern_count;
    const auto& fallback = patterns.at[selected][playing];
    uint32_t length = sequence_length(project, patterns, selected, scene, fallback.length);
    bool free_now = !sequence_length(project, patterns, selected, scene, 0) && fallback.is_free(); // no notes there, none playing: Free stays
    const bool kept = scene_kept(project, scene);
    for (unsigned t = 0; t < track_count; ++t) {
        if (!sequence_takes(project.tracks[t])) continue;
        const int target = scene_target(project.tracks[t], scene);
        if (target == scene_plays_on) continue; // it keeps nothing for the track: it plays on
        if (target == scene_stops) { track_off(t, at); continue; }
        auto& pattern = patterns.at[t][unsigned(target)];
        if (pattern.empty() && !pattern.grows_alone() && length && (pattern.length != length || pattern.free != free_now)) { // silent, as long as the sequence
            pattern.length = length; pattern.free = free_now; pattern.free_alone = false;
            sync_pattern(t, unsigned(target));
        }
        launch(t, unsigned(target), at);
    }
    const auto& s = project.scenes[scene];
    if (s.tempo) { // on the bar the patterns take over on (stopped, at once)
        project.tempo = s.tempo;
        send({Type::SceneTempo, 0, uint8_t(at), 0, int16_t(s.tempo)});
        dirty = true;
    }
    if (const SceneMutes mutes = scene_mutes_of(project, scene); mutes.set) { // its mutes, on that bar too
        for (unsigned t = 0; t < track_count; ++t) {
            if (!(mutes.set >> t & 1)) continue;
            const bool on = mutes.muted >> t & 1;
            dirty |= project.tracks[t].mix.mute != on;
            project.tracks[t].mix.mute = on;
        }
        send({Type::SceneMutes, 0, uint8_t(at), mutes.set, int16_t(mutes.muted)});
    }
    project.scene = uint8_t(scene);
    if (quiet) return;
    // "Scene 3", "Scene 3 · VERSE" (its name), "Scene 3 new" (it kept nothing: the tracks play on); the clock while it waits
    // for its bar (N9-A). Its tracks and its tempo show on Sequences and in the header.
    const ui::Icon glyph = host.playing() ? ui::Icon::Clock : ui::Icon::Pattern;
    const std::string text = "Scene " + std::to_string(scene + 1);
    notice(glyph, s.name[0] ? text + " \xc2\xb7 " + notice_name(s.name) : kept ? text : text + " new");
}

void Context::set_scene_tempo(unsigned scene, int tenths) {
    auto& s = project.scenes[scene % pattern_count];
    uint16_t value = uint16_t(tenths < 300 ? 0 : std::min(tenths, 3000)); // below 30 BPM: none of its own
    if (s.tempo == value) return;
    s.tempo = value;
    dirty = true;
}

void Context::set_scene_colour(unsigned scene, int colour) {
    auto& s = project.scenes[scene % pattern_count];
    uint8_t value = uint8_t(std::clamp(colour, 0, 16));
    if (s.colour == value) return;
    s.colour = value;
    dirty = true;
}

void Context::name_scene(unsigned scene) {
    name_scene_at = uint8_t(scene % pattern_count);
    const auto& s = project.scenes[name_scene_at];
    open_name(NameTarget::Scene, s.name[0] ? std::string(s.name) : "SCENE " + std::to_string(name_scene_at + 1), sizeof(Scene::name) - 1, true);
}

void Context::name_track(unsigned t) {
    name_track_at = uint8_t(t % track_count);
    const auto& track = project.tracks[name_track_at];
    if (!track.used()) return;
    open_name(NameTarget::Track, track.name[0] ? std::string(track.name) : "TRACK " + std::to_string(name_track_at + 1), name_length - 1, true);
}

// A sequence as it is now, for an undo.
static SceneState scene_state(const Project& project, unsigned scene) {
    SceneState state;
    state.index = uint8_t(scene % pattern_count);
    state.scene = project.scenes[state.index];
    for (unsigned t = 0; t < track_count; ++t) {
        state.kept[t] = project.tracks[t].in_scene[state.index];
        if (scene_muted(project.tracks[t], state.index)) state.muted = uint16_t(state.muted | 1u << t);
    }
    return state;
}

// The colour sheet's DONE for a sequence (shell/track_colours.h): one undo step when its colour moved from `before`.
void Context::scene_colour_kept(unsigned scene, uint8_t before) {
    scene %= pattern_count;
    const uint8_t now = project.scenes[scene].colour;
    if (now == before) return;
    Edit edit;
    edit.what = "Colour scene " + std::to_string(scene + 1);
    edit.track = ui.track;
    project.scenes[scene].colour = before; // the edit takes it as it was, then as it is
    edit.scene_before = std::make_unique<SceneState>(scene_state(project, scene));
    project.scenes[scene].colour = now;
    edit.scene_after = std::make_unique<SceneState>(scene_state(project, scene));
    edits.push(std::move(edit));
    dirty = true;
}

// ERASE + pad on Sequences: the sequence keeps nothing, and loses its name, tempo and colour; one undo.
void Context::clear_scene(unsigned scene) {
    scene %= pattern_count;
    const std::string name = "Scene " + std::to_string(scene + 1);
    if (project.scenes[scene].plain() && !scene_kept(project, scene)) { notice(ui::Icon::Ban, name + " empty"); return; }
    Edit edit;
    edit.what = "Clear " + name;
    edit.track = ui.track;
    edit.scene_before = std::make_unique<SceneState>(scene_state(project, scene));
    project.scenes[scene] = Scene {};
    forget_scene(project, scene);
    edit.scene_after = std::make_unique<SceneState>(scene_state(project, scene));
    edits.push(std::move(edit));
    dirty = true;
    notice(ui::Icon::Trash, name + " cleared");
}

// Shift + Erase on Sequences, then two pads: sequence `to` becomes a copy of `from` (its name, tempo, colour and
// mutes), each pattern it keeps copied into the track's next free pattern so the two are edited apart
// (copy_scene_links); one undo. A track with no free pattern keeps the same pattern in both.
void Context::copy_scene(unsigned from, unsigned to) {
    from %= pattern_count; to %= pattern_count;
    if (from == to) return;
    const std::string a = "Scene " + std::to_string(from + 1), b = "Scene " + std::to_string(to + 1);
    if (ui.recording) { notice(ui::Icon::Ban, "Not in take"); return; }
    Edit edit;
    edit.what = "To " + b; // the History's row and Undo's notice: three words at most
    edit.track = ui.track;
    edit.scene_before = std::make_unique<SceneState>(scene_state(project, to));
    std::vector<PatternCopy> copies;
    const unsigned shared = copy_scene_links(project, patterns, from, to, copies);
    for (const auto& c : copies) {
        Pattern made = patterns.at[c.track][c.from];
        edit.patterns_before.push_back({c.track, c.into, patterns.at[c.track][c.into]});
        edit.patterns_after.push_back({c.track, c.into, std::move(made)});
    }
    for (const auto& p : edit.patterns_after) restore_pattern(p.track, p.pattern, p.value);
    edit.scene_after = std::make_unique<SceneState>(scene_state(project, to));
    if (!edits.push(std::move(edit))) return;
    dirty = true;
    // "To SEQ 3"; tracks with no free pattern share theirs between the two: "2 patterns shared" (N9-A).
    if (shared) notice(ui::Icon::Warn, std::to_string(shared) + (shared == 1 ? " clip shared" : " clips shared"));
    else notice(ui::Icon::Copy, "To " + b);
}

// The selected track's pattern's follow action, from its cards on SCENES (one undo a turn: the pattern's).
void Context::set_follow(Binding::Kind kind, int value) {
    using Kind = Binding::Kind;
    auto& f = pattern().follow;
    PatternFollow was = f;
    switch (kind) {
    case Kind::FollowAction: f.action = uint8_t(std::clamp(value, 0, int(FollowAction::Count) - 1)); break;
    case Kind::FollowOther: f.other = uint8_t(std::clamp(value, 0, int(FollowAction::Count) - 1)); break;
    case Kind::FollowAfter: follow_after_of_card(f, std::clamp(value, 0, 127)); break;
    case Kind::FollowChance: f.chance = uint8_t(std::clamp(value, 0, 100)); break;
    default: return;
    }
    if (f != was) sync_pattern(ui.track, track().pattern);
}

// B3 ALL on SCENES: the pattern in hand's follow action onto the pattern every other used track is on (follow_lands());
// one undo.
void Context::follow_to_column() {
    PatternFollow f = pattern().follow;
    Edit edit;
    edit.what = "Follow scene " + std::to_string(project.scene % pattern_count + 1);
    edit.track = ui.track;
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& tr = project.tracks[t];
        const unsigned at = tr.pattern % pattern_count;
        const auto& p = patterns.at[t][at];
        if (t == ui.track % track_count || !follow_lands(project, patterns, t, sequences_on(ui)) || p.follow == f) continue;
        Pattern after = p;
        after.follow = f;
        edit.patterns_before.push_back({uint8_t(t), uint8_t(at), p});
        edit.patterns_after.push_back({uint8_t(t), uint8_t(at), std::move(after)});
    }
    if (edit.patterns_after.empty()) { notice(ui::Icon::Ban, "Nothing to follow"); return; }
    for (const auto& p : edit.patterns_after) restore_pattern(p.track, p.pattern, p.value);
    unsigned count = unsigned(edit.patterns_after.size());
    edits.push(std::move(edit));
    dirty = true;
    notice(ui::Icon::Copy, "Follow \xc2\xb7 " + std::to_string(count) + (count == 1 ? " track" : " tracks"));
}

// CAPTURE on Sequences (Shift + B2, then a pad): sequence n keeps what every used track is on now (off where it is
// stopped) and becomes the sequence in hand; one undo. No notes are copied.
void Context::capture_scene(unsigned scene) {
    scene %= pattern_count;
    ui.scene_capture = false;
    if (host.song_playing()) { notice(ui::Icon::Ban, "Song playing"); return; }
    Edit edit;
    edit.what = "Capture scene " + std::to_string(scene + 1);
    edit.track = ui.track;
    edit.scene_before = std::make_unique<SceneState>(scene_state(project, scene));
    unsigned count = keep_all(project, scene, stopped_now());
    if (!count) { notice(ui::Icon::Ban, "No tracks"); return; }
    edit.scene_after = std::make_unique<SceneState>(scene_state(project, scene));
    edits.push(std::move(edit));
    project.scene = uint8_t(scene);
    dirty = true;
    notice(ui::Icon::Check, "Scene " + std::to_string(scene + 1) + " captured");
}

unsigned Context::tempo_now() const {
    if (!project.song.tempo.empty() && host.song_playing() && host.playing()) return host.tempo_now(); // the lane's, as it plays
    return project.tempo_of(ui.lead_pattern);
}

// Roadmap P5: the song's tempo lane, from Song's Shift + K1 (the tempo at the cursor's bar; under 30 BPM none there)
// and Shift + K2 (stepped to on its bar, or ramped to from the point before); one undo a turn, the song's.
void Context::set_song_tempo(unsigned bar, int tenths) {
    auto& lane = project.song.tempo;
    if (tenths <= 0) { if (!lane.erase(bar)) return; }
    else {
        int at = lane.at_bar(bar);
        bool ramp = at >= 0 && lane.points[size_t(at)].ramp;
        if (at >= 0 && lane.points[size_t(at)].tempo == unsigned(tenths)) return;
        if (!lane.set(bar, unsigned(tenths), ramp)) { notice(ui::Icon::Metro, "Tempo lane full"); return; }
    }
    sync_song();
    dirty = true;
}

void Context::set_song_tempo_shape(unsigned bar, bool ramp) {
    auto& lane = project.song.tempo;
    int at = lane.at_bar(bar);
    if (at < 0 || lane.points[size_t(at)].ramp == ramp) return;
    lane.points[size_t(at)].ramp = ramp;
    sync_song();
    dirty = true;
}

// MIDI thread, often: a chained track's follow actions wait (the chain is its order, docs/ROADMAP.md P5), and a
// follow action that came moves the track's pattern to the one it brought.
void Context::follow_tick() {
    bool patterns_playing = host.playing() && !host.song_playing();
    bool moved = false;
    for (unsigned t = 0; t < track_count; ++t) {
        auto& tr = project.tracks[t];
        bool chained = tr.chained();
        if (chained != chained_sent[t]) {
            chained_sent[t] = chained;
            send({Type::Chained, uint8_t(t), 0, 0, int16_t(chained)});
        }
        uint32_t came = host.follows_of(t);
        if (came == follows_seen[t]) continue;
        follows_seen[t] = came;
        if (patterns_playing && !(host.stopped_tracks() >> t & 1)) {
            tr.pattern = uint8_t(host.pattern_of(t) % pattern_count);
            if (t == ui.track % track_count) ui.lead_pattern = tr.pattern;
            moved = true;
        }
    }
    if (now - scene_clips_at >= 50) { // what NEXT and PREV stop at without notes (issue 212): scenes' edits heard soon enough
        scene_clips_at = now;
        const auto clips = scene_clips(project, patterns, sequences_on(ui));
        for (unsigned t = 0; t < track_count; ++t) host.set_scene_clips(t, clips[t]);
    }
    // The tracks followed into another sequence: it is the one in hand, and its pad lights (issue 132).
    if (moved && sequences_on(ui))
        if (const int now = sequence_playing(project, patterns, host.stopped_tracks()); now >= 0) project.scene = uint8_t(now);
    // The bank in view follows the selected track's pattern (playing, else the one that will) when that changes.
    unsigned shown = host.playing() ? unsigned(host.pattern_of(ui.track % track_count)) % pattern_count : track().pattern % pattern_count;
    if (int(shown) != ui.bank_seen) { ui.bank_seen = int16_t(shown); ui.pattern_bank = uint8_t(shown / pattern_pads); }
}

} // namespace melodee
