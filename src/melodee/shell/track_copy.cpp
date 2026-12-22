// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/track_copy.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/context.h"
#include "melodee/shell/mod_jobs.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/track_swap.h"
#include <cstring>

namespace melodee {

namespace {
// Track t as it is now, whole, to the audio thread (its patterns' motion in them).
void send_track(Context& c, unsigned t) {
    ++c.heavy_serial; // the track's kit and patterns, whole
    auto* pack = new TrackPack(t, c.project.tracks[t], c.patterns.at[t]);
    Command load {Command::Type::TrackLoad, uint8_t(t)};
    load.track_pack = pack;
    if (!c.host.send(load)) delete pack;
    c.note_key_sent.reset(); // the pack brings the track's pad layout as it is now: told again (note_key_tick())
    c.refreeze(t); // freeze plan F2b: the audio thread's new track plays live until its prints are checked again
    c.audio_stale |= 1u << (t % track_count); // freeze plan F3: and an audio track's takes are sent again
}
} // namespace

TrackState track_state(const Context& c, unsigned t) {
    t %= track_count;
    return {c.project.tracks[t], c.patterns.at[t]};
}

void restore_track(Context& c, unsigned t, const TrackState& state) {
    t %= track_count;
    c.project.tracks[t] = state.track;
    c.patterns.at[t] = state.patterns;
    if (t == c.ui.track % track_count) { close_note_fx(c.ui); release_pots(c.ui); } // what was open on its MIDI FX; its values are picked up again
    keep_note_fx_cursors(c.ui, c.project); // its MIDI FX came with it
    c.added_prints[t] = {}; // the clips that failed to print were the last content's
    c.free_retired();
    freeze_takes(c.prints.freeze[t], c.project, c.patterns, t);
    send_track(c, t);
    if (c.frozen(t) && !can_freeze(c.project.tracks[t])) c.go_live(t);
    c.dirty = true;
}

void copy_track(Context& c, unsigned from, unsigned to) {
    from %= track_count; to %= track_count;
    if (from == to) return;
    if (c.ui.recording) { c.notice(ui::Icon::Ban, "Not in take"); return; }
    std::string what = "Copy to T" + std::to_string(to + 1); // the History's row and Undo's notice: three words at most
    Edit edit = c.begin_edit(what.c_str(), to, -1, false);
    edit.track_before = std::make_unique<TrackState>(track_state(c, to));
    auto next = std::make_unique<TrackState>(track_state(c, from));
    next->track.mix = c.project.tracks[to].mix; // the target keeps its strip
    restore_track(c, to, *next); // the source's motion comes in its patterns
    edit.track_after = std::move(next);
    c.notice(ui::Icon::Copy, "T" + std::to_string(from + 1) + " to T" + std::to_string(to + 1));
    c.edits.push(std::move(edit));
}

// For a notice (N9-A): "Not in take", "L1 recording", "Recording".
std::string swap_waits(const Context& c, unsigned a, unsigned b) {
    a %= track_count; b %= track_count;
    if (c.ui.recording) return "Not in take";
    if (c.audio_take_track == int(a) || c.audio_take_track == int(b)) return "Still writing"; // its file goes to the track it was recorded on
    for (unsigned l = 0; l < loop_tracks; ++l) {
        uint8_t source = c.project.looper.loops[l].source;
        if (!looper::source_is_track(source) || (source - 1u != a && source - 1u != b)) continue;
        auto state = c.host.looper().view(l).state; // the Looper keeps its source through a take
        if (state == Looper::State::Recording || state == Looper::State::Overdub) return "L" + std::to_string(l + 1) + " recording";
    }
    const auto& in = c.ui.settings.input;
    if (in.source == InputSource::Track && (in.track == a || in.track == b) && c.host_recording()) return "Recording";
    return {};
}

void trade_tracks(Context& c, unsigned a, unsigned b) {
    a %= track_count; b %= track_count;
    if (a == b) return;
    if (c.ui.copying == UiState::Copying::Bars) c.ui.stop_copying(); // a section in hand on Song names its tracks by number
    c.stage_tick(UINT32_MAX); // a sound still waiting to load lands on the track it was turned on first
    auto changed = swap_tracks(c.project, c.patterns, a, b);
    swap_track_views(c.ui, a, b);
    { // freeze plan F2b: a frozen track stays frozen where it goes; its prints are made again under its new number
        std::swap(c.prints.freeze[a], c.prints.freeze[b]);
        std::swap(c.added_prints[a], c.added_prints[b]);
        auto& records = c.prints.records;
        records.erase(std::remove_if(records.begin(), records.end(), [&](const PrintRecord& r) { return r.track == a || r.track == b; }),
                      records.end());
    }
    for (auto* t : {&c.note_target.track, &c.ui.note_track}) *t = uint8_t(swapped(*t, a, b)); // a take's notes go with its track
    std::swap(c.chain_queued[a], c.chain_queued[b]);
    std::swap(c.chain_queued_start[a], c.chain_queued_start[b]);
    c.free_retired();
    send_track(c, a);
    send_track(c, b);
    if (changed.song) c.sync_song();
    if (changed.punches) c.sync_punches();
    for (auto [t, n] : changed.kept) c.sync_pattern(t, n); // pad-fx C: other tracks' kept punches on one of the two
    for (unsigned m = 0; m < modulator_count; ++m) // roadmap P4: the modulators whose lanes or source moved
        if ((changed.mods >> m) & 1) send_modulator(c, m);
    for (unsigned l = 0; l < loop_tracks; ++l)
        if ((changed.loops >> l) & 1)
            c.send({Command::Type::Looper, uint8_t(l), 0, uint16_t(looper::Do::Source), int16_t(c.project.looper.loops[l].source)});
    if (changed.knob) { // the tracks it is heard on, and both tracks' pads (send_knob_targets() sends the track in hand's)
        const auto& k = c.project.knob_fx;
        Command tracks {Command::Type::KnobFx, 0, 0, 3};
        tracks.position = k.tracks;
        c.send(tracks);
        for (unsigned t : {a, b})
            for (unsigned quarter = 0; quarter < 4; ++quarter) {
                Command pads {Command::Type::KnobFx, uint8_t(t), uint8_t(quarter), 4};
                pads.position = uint32_t(k.pads[t][quarter / 2] >> (quarter % 2 * 32));
                c.send(pads);
            }
    }
    if (changed.key) c.set_compressor(7, c.project.compressor.key);
    if (changed.fx_keys) // roadmap P4: every chain's keys again (the two tracks' own came with them)
    {
        for (unsigned n = 0; n < mix_chain_count; ++n)
            for (unsigned k = 0; k < max_slots; ++k)
                if (fx_key_takes(c.project.chain(n).slots[k].kind))
                    c.send({Command::Type::FxKey, uint8_t(n), 0, uint16_t(k), int16_t(c.project.chain(n).slots[k].key)});
        for (unsigned n = 0; n < strip_channels; ++n) // the mixer strips' compressor keys
            c.send({Command::Type::StripValue, uint8_t(n), 0, uint16_t(StripPart::Key), int16_t(c.project.strip(n).comp_key)});
    }
    const auto& in = c.ui.settings.input; // Input Config's track follows the sound it names
    if (in.source == InputSource::Track && (in.track == a || in.track == b) && !c.host_recording())
        c.set_input_source(InputSource::Track, swapped(in.track, a, b));
    c.dirty = true;
}

void move_track(Context& c, unsigned from, unsigned to) {
    from %= track_count; to %= track_count;
    if (from == to) return;
    if (auto why = swap_waits(c, from, to); !why.empty()) { c.notice(ui::Icon::Ban, why); return; }
    bool trade = track_clearable(c.project.tracks[to], c.patterns.at[to]); // something there: the two trade places
    std::string a = std::to_string(from + 1), b = std::to_string(to + 1);
    std::string what = (trade ? "Swap with T" : "Move to T") + b; // the History's row and Undo's notice
    Edit edit = c.begin_edit(what.c_str(), to, -1, false);
    edit.swap_a = int8_t(from); edit.swap_b = int8_t(to);
    trade_tracks(c, from, to);
    c.notice(ui::Icon::Swap, "T" + a + (trade ? " and T" : " to T") + b);
    c.edits.push(std::move(edit));
}

void clear_track(Context& c, unsigned t) {
    t %= track_count;
    std::string name = "Track " + std::to_string(t + 1);
    if (c.ui.recording) { c.notice(ui::Icon::Ban, "Not in take"); return; }
    if (!track_clearable(c.project.tracks[t], c.patterns.at[t])) { c.notice(ui::Icon::Ban, name + " empty"); return; }
    std::string what = "Clear track " + std::to_string(t + 1);
    Edit edit = c.begin_edit(what.c_str(), t, -1, false);
    edit.track_before = std::make_unique<TrackState>(track_state(c, t));
    auto next = std::make_unique<TrackState>();
    next->track.mix = c.project.tracks[t].mix; // the strip stays, and its colour (issue 69)
    next->track.mix.mute = next->track.mix.solo = false; // not its mute or solo: an empty track has no MUTE to undo them (issue 161)
    next->track.colour = c.project.tracks[t].colour;
    for (unsigned n = 0; n < pattern_count; ++n) next->patterns[n].length = c.project.bar_ticks(n);
    restore_track(c, t, *next);
    edit.track_after = std::move(next);
    c.notice(ui::Icon::Trash, name + " cleared");
    c.edits.push(std::move(edit));
}

void remove_sound(Context& c, unsigned t) {
    t %= track_count;
    if (c.project.tracks[t].engine == EngineKind::None) return;
    c.close_gesture();
    std::string what = "Remove T" + std::to_string(t + 1) + " sound";
    Edit edit = c.begin_edit(what.c_str(), t, -1, false);
    edit.track_before = std::make_unique<TrackState>(track_state(c, t));
    c.load_sound(t, EngineKind::None, 0);
    edit.track_after = std::make_unique<TrackState>(track_state(c, t));
    c.edits.push(std::move(edit));
    c.dirty = true;
}

} // namespace melodee
