// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Record to notes: Sample Record on a PLUGIN, KEYGROUP or MIDI track (note_take_track), on the MIDI thread. Push arms
// a take as a kit's pad does (its source, length and threshold), read before the input's effects and kept in memory.
// Once it ends a thread finds its notes (shell/note_job.h) and they become a clip of the track the take was made on:
// the one in hand when it holds nothing, else the next that does. One step to undo.
#include "melodee/engine/engine_host.h"
#include "melodee/shell/context.h"
#include "melodee/shell/empty_pad.h"
#include "melodee/shell/free_length.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/note_pattern.h"
#include "melodee/shell/pattern_name.h"
#include <string>

namespace melodee {
using Type = Command::Type;
using State = TakeRecorder::State;

namespace {
bool holds_nothing(const Pattern& p) { return p.empty() && p.motion.empty() && p.punches.empty() && p.euclids.empty(); }
double tick_seconds(unsigned tempo) { return 600.0 / std::max(tempo, 1u) / ticks_per_quarter; } // tempo in tenths of a BPM
constexpr double longest_seconds = 60; // the recorder's memory
} // namespace

int Context::note_clip(unsigned t) const {
    const auto& slots = patterns.at[t % track_count];
    const unsigned now_at = project.tracks[t % track_count].pattern % pattern_count;
    if (holds_nothing(slots[now_at])) return int(now_at);
    return next_empty_pattern(now_at, [&](unsigned p) { return holds_nothing(slots[p]); });
}

void Context::note_take_press() {
    const auto state = host.recorder().state();
    if (state == State::Armed || state == State::Cued) { send({Type::RecordNow}); return; }
    if (state == State::Recording) { send({Type::RecordStop}); return; }
    const unsigned t = ui.track % track_count;
    if (!note_take_track(project.tracks[t])) return;
    if (state != State::Idle || ui.rec_slot >= 0 || ui.note_state == 1 || ui.note_state == 2) { notice(ui::Icon::Ban, "Busy"); return; } // the last take's notes still to come
    if (frozen_edit(t)) return;
    if (!take_source_free(t)) return;
    const auto& in = ui.settings.input;
    const int clip = note_clip(t);
    if (clip < 0) { notice(ui::Icon::Ban, "No empty clip"); return; }
    // As long as REC LENGTH says: bars, or on Seq the longest clip playing with this one (the source's, from a track).
    const uint32_t bar = project.bar_ticks(unsigned(clip));
    const bool seq = in.length == rec_seq;
    const unsigned source = in.track % track_count;
    int follows = -1;
    if (seq) follows = in.source == InputSource::Track ? int(source) : column_fit(project, patterns, t).track;
    uint64_t length = in.length == rec_free ? 0 : seq ? bar : uint64_t(rec_bars(in.length)) * bar;
    if (follows >= 0) {
        const auto& other = project.tracks[unsigned(follows)];
        length = played_ticks(patterns.at[unsigned(follows)][other.pattern % pattern_count].length, other.speed);
    }
    const unsigned tempo = tempo_now();
    if (double(length) * tick_seconds(tempo) > longest_seconds) { notice(ui::Icon::Ban, "60 s max"); return; }

    const bool cued = follows >= 0 && host.playing();
    note_target = NoteTarget {};
    note_target.on = true;
    note_target.track = uint8_t(t);
    note_target.pattern = uint8_t(clip);
    note_target.engine = project.tracks[t].engine;
    note_target.plugin = project.tracks[t].plugin;
    note_target.length = uint32_t(length);
    note_target.from_first = !cued;
    note_target.tempo = tempo;
    ui.note_state = 1;
    ui.note_track = uint8_t(t);
    rec_armed_at = now;
    send_take_source();
    Command arm {Type::RecordArm, uint8_t(in.source), uint8_t(follows >= 0 ? 255 : seq ? 1 : in.length == rec_free ? 0 : rec_bars(in.length)),
                 uint16_t(TakeRecorder::note_slot), int16_t(in.threshold)};
    arm.position = follows >= 0 ? unsigned(follows) : t;
    send(arm);
    const std::string name = pattern_name(unsigned(clip));
    notice(ui::Icon::Rec, (cued ? "Next loop \xc2\xb7 " : in.at_once() ? "To " : "Waiting \xc2\xb7 ") + name);
}

void Context::note_take_drop() {
    note_job.clear();
    note_target = NoteTarget {};
    ui.note_state = 0;
}

void Context::note_take_tick() {
    auto& recorder = host.recorder();
    if (recorder.slot() == TakeRecorder::note_slot && recorder.state() == State::Done && !note_job.reading()) {
        if (ui.note_state == 1 && note_target.on) {
            note_job.start(recorder, ui.settings.input.notes);
            ui.note_state = 2;
        } else recorder.release(); // another project was opened meanwhile: nobody waits for it
    }
    // Let go before it recorded.
    if (ui.note_state == 1 && recorder.state() == State::Idle && recorder.frames() == 0 && now - rec_armed_at > 100) note_take_drop();
    std::shared_ptr<const HeardNotes> heard;
    if (ui.note_state != 2 || !note_job.take(heard)) return;
    if (write_notes(*heard)) ui.note_state = 3;
    else note_take_drop();
}

bool Context::write_notes(const HeardNotes& heard) {
    const unsigned t = note_target.track % track_count, p = note_target.pattern % pattern_count;
    const auto& tr = project.tracks[t];
    if (!note_target.on || tr.engine != note_target.engine || (tr.engine == EngineKind::Plugin && tr.plugin != note_target.plugin)) return false; // its track is another now
    auto& clip = patterns.at[t][p];
    if (!holds_nothing(clip) || frozen(t)) { notice(ui::Icon::Ban, "Clip in use"); return false; }
    // What was heard is at the track's speed 1: a track at another plays its clip's ticks that much faster.
    const Speed speed = speed_of(tr.speed);
    NoteLay lay;
    lay.ticks_per_frame = 1 / (tick_seconds(note_target.tempo) * heard.rate) * speed.num / speed.den;
    lay.bar_ticks = project.bar_ticks(p);
    lay.most = project.max_length(p);
    lay.length = std::min(uint32_t(written_ticks(note_target.length, tr.speed)), lay.most);
    lay.from_first = note_target.from_first;
    Edit edit;
    edit.what = "Record notes";
    edit.track = uint8_t(t);
    edit.pattern = int16_t(p);
    edit.pattern_before = std::make_unique<Pattern>(clip);
    if (!lay_notes(heard, ui.settings.input.notes, lay, clip)) { notice(ui::Icon::Ban, "No notes found"); return false; }
    edit.pattern_after = std::make_unique<Pattern>(clip);
    sync_pattern(t, p);
    const unsigned was = tr.pattern % pattern_count;
    if (p != was) { edit.pattern_was = int16_t(was); pick(t, p, LaunchAt::NextBar); }
    const size_t count = clip.events.size();
    edits.push(std::move(edit));
    undo_notice(ui::Icon::Pattern, pattern_name(p) + " \xc2\xb7 " + std::to_string(count) + (count == 1 ? " note" : " notes"), UiState::NoticeUndo::Changed);
    return true;
}

} // namespace melodee
