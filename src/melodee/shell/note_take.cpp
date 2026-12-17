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
#include "melodee/shell/sample_library.h"
#include "melodee/shell/sample_memory.h"
#include <chrono>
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
    if (ui.note_state == 2 && now - note_finding_at > 1500) { // the notes are long in coming: called off, but not by a Push too many
        note_take_drop();
        notice(ui::Icon::Ban, "Stopped");
        return;
    }
    if (state != State::Idle || ui.rec_slot >= 0 || note_busy()) { notice(ui::Icon::Ban, "Busy"); return; }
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
    aim_notes(t, unsigned(clip));
    note_target.length = uint32_t(length);
    ui.note_state = 1;
    rec_armed_at = now;
    send_take_source();
    Command arm {Type::RecordArm, uint8_t(in.source), uint8_t(follows >= 0 ? 255 : seq ? 1 : in.length == rec_free ? 0 : rec_bars(in.length)),
                 uint16_t(TakeRecorder::note_slot), int16_t(in.threshold)};
    arm.position = follows >= 0 ? unsigned(follows) : t;
    send(arm);
    const std::string name = pattern_name(unsigned(clip));
    notice(ui::Icon::Rec, (cued ? "Next loop \xc2\xb7 " : in.at_once() ? "To " : "Waiting \xc2\xb7 ") + name);
}

void Context::aim_notes(unsigned t, unsigned clip) {
    live_off();
    note_take_drop(); // the last take's knobs and sound
    note_target.on = true;
    note_target.track = ui.note_track = uint8_t(t);
    note_target.pattern = ui.note_clip = uint8_t(clip);
    note_target.engine = project.tracks[t].engine;
    note_target.plugin = project.tracks[t].plugin;
    note_target.tempo = tempo_now();
    note_job.set_card(library ? library->card() : std::string());
}

void Context::note_recall() {
    const unsigned t = ui.track % track_count;
    if (note_busy()) { notice(ui::Icon::Ban, "Busy"); return; }
    if (host.recall().filled() < host.recall().rate() / 100) { notice(ui::Icon::Ban, "Nothing to recall"); return; }
    if (frozen_edit(t)) return;
    const int clip = note_clip(t);
    if (clip < 0) { notice(ui::Icon::Ban, "No empty clip"); return; }
    // Both sides of the ring, then the part kept as one.
    const uint64_t frames = host.recall().filled(), kept = std::min<uint64_t>(frames, uint64_t(longest_seconds) * host.recall().rate());
    if (!memory_for((frames * 2 + kept) * sizeof(float))) { notice(ui::Icon::Ban, "Memory full"); return; }
    aim_notes(t, unsigned(clip));
    ui.note_recalled = true;
    ui.note_state = 2;
    note_finding_at = now;
    note_job.start(host.recall(), recall_options(), ui.settings.input.notes);
    if (ui.page != PageId::Record) open(PageId::Record); // its knobs change the notes there
}

// LIVE. The input plays the track in hand, one note at a time, while Record is in view.
void Context::live_toggle() {
    if (ui.live) { live_off(); return; }
    if (!note_take_track(track())) return;
    if (ui.settings.input.source == InputSource::Track || ui.settings.input.source == InputSource::Resample) { notice(ui::Icon::Ban, "Pick an input"); return; }
    if (!LivePlay::plays(ui.settings.input.notes.sound)) { notice(ui::Icon::Ban, "Guitar or Bass"); return; } // SOUND
    if (note_busy() || host.recorder().state() != State::Idle) { notice(ui::Icon::Ban, "Busy"); return; }
    if (ui.note_state == 3) note_take_drop(); // the take's clip stays as it is
    ui.live = true;
    live_track = ui.track;
    live_as = ui.settings.input.notes; live_threshold = ui.settings.input.threshold;
    ui.live_key = -1; ui.live_off = 0; ui.live_last.fill(-1);
    live_play.start(host, live_as, live_threshold, live_wake);
}
void Context::live_off() {
    if (!ui.live) return;
    live_play.stop();
    ui.live = false;
    if (ui.live_key >= 0) { const unsigned shown = ui.track; ui.track = live_track; key(ui.live_key, 0, false); ui.track = uint8_t(shown); }
    ui.live_key = -1;
    if (ui.note_knobs == 2 && ui.note_state != 3) ui.note_knobs = 0;
}
void Context::live_tick() {
    if (!ui.live) return;
    const auto& in = ui.settings.input;
    if (ui.page != PageId::Record || ui.track != live_track || !note_take_track(track()) || in.source == InputSource::Track || in.source == InputSource::Resample) { live_off(); return; }
    if (!LivePlay::plays(in.notes.sound)) { live_off(); notice(ui::Icon::Ban, "Guitar or Bass"); return; }
    if (in.threshold != live_threshold || in.notes.sound != live_as.sound || in.notes.sensitivity != live_as.sensitivity) { // heard another way
        if (ui.live_key >= 0) key(ui.live_key, 0, false);
        ui.live_key = -1;
        live_as = in.notes; live_threshold = in.threshold;
        live_play.start(host, live_as, live_threshold, live_wake);
    }
    LivePlay::Note n;
    while (live_play.take(n)) {
        if (ui.live_key >= 0) key(ui.live_key, 0, false);
        ui.live_key = -1;
        if (!n.out.velocity) continue;
        ui.live_key = int8_t(std::clamp(n.out.key, 0, 127));
        key(ui.live_key, n.out.velocity, true);
        for (size_t k = ui.live_last.size() - 1; k > 0; --k) ui.live_last[k] = ui.live_last[k - 1];
        ui.live_last[0] = ui.live_key;
        const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        const uint32_t us = uint32_t((ns - n.found_ns) / 1000);
        live_play.sent_us = us;
        live_play.sent_most_us = std::max<uint32_t>(live_play.sent_most_us, us);
    }
    ui.live_off = int8_t(std::clamp(live_play.cents(), -99.0f, 99.0f));
}

void Context::note_take_drop() {
    note_job.clear();
    note_target = NoteTarget {};
    note_heard.reset();
    note_picture.reset();
    ui.note_state = ui.note_knobs = 0;
    ui.note_recalled = false;
}

void Context::note_take_tick() {
    auto& recorder = host.recorder();
    if (recorder.slot() == TakeRecorder::note_slot && recorder.state() == State::Done && !note_job.reading()) {
        if (ui.note_state == 1 && note_target.on) {
            note_target.from_first = !recorder.from_loop();
            note_job.start(recorder, ui.settings.input.notes);
            ui.note_state = 2;
            note_finding_at = now;
        } else recorder.release(); // another project was opened meanwhile: nobody waits for it
    }
    // Let go before it recorded.
    if (ui.note_state == 1 && recorder.state() == State::Idle && recorder.frames() == 0 && now - rec_armed_at > 100) note_take_drop();
    const bool in_view = ui.page == PageId::Record && ui.track == note_target.track;
    if (ui.page != PageId::Record) ui.note_knobs = 0;
    if (ui.note_state == 3 && (!in_view || !note_clip_ours())) note_take_drop(); // left, or the clip is another now
    std::shared_ptr<const HeardNotes> heard;
    if (ui.note_state < 2 || !note_job.take(heard)) return;
    if (ui.note_state == 3) { rewrite_notes(std::move(heard)); return; }
    if (note_job.lost()) { notice(ui::Icon::Warn, "Recall failed"); note_take_drop(); return; }
    if ((!write_notes(*heard) && !note_target.faint) || !in_view) { note_take_drop(); return; }
    note_heard = std::move(heard);
    ui.note_state = 3;
    ui.note_knobs = 2;
}

void Context::note_knobs_step() {
    if (!note_take_track(track())) return;
    ui.note_knobs = uint8_t(ui.note_state == 3 || ui.live ? (ui.note_knobs + 2) % 3 : !ui.note_knobs);
}

void Context::note_set(Binding::Kind kind, int value) {
    using Kind = Binding::Kind;
    auto& take = ui.settings.input.notes;
    const bool chords = take.chords();
    const NoteSound sound = take.sound;
    switch (kind) {
    case Kind::NoteSound: take.sound = NoteSound(value); break;
    case Kind::NotePlay: if (take.sound != NoteSound::Voice) take.poly = value != 0; break;
    case Kind::NoteBends: if (take.sound != NoteSound::Piano) take.bends = NoteBends(value); break;
    case Kind::NoteRange: take.range = uint8_t(value); break;
    case Kind::NoteSensitivity: take.sensitivity = uint8_t(value); break;
    default: return;
    }
    take.clamp();
    settings_save_at = std::max<uint32_t>(now, 1) + 1000; // pots move in many steps: the card gets the last
    if (ui.note_state < 2) return;
    if (take.sound != sound || take.chords() != chords) note_job.again(take); // heard another way: the clip once it is done
    else if (ui.note_state == 3 && note_heard) rewrite_notes(note_heard);
}

bool Context::note_clip_ours() const {
    if (note_target.faint) { // nothing written yet
        const unsigned t = note_target.track % track_count;
        const auto& tr = project.tracks[t];
        return note_target.on && tr.engine == note_target.engine && (tr.engine != EngineKind::Plugin || tr.plugin == note_target.plugin)
            && holds_nothing(patterns.at[t][note_target.pattern % pattern_count]);
    }
    const Edit* e = edits.last();
    return note_target.on && e && e->what == "Record notes" && e->track == note_target.track && e->pattern == note_target.pattern && e->pattern_before
        && e->pattern_after && *e->pattern_after == patterns.at[note_target.track % track_count][note_target.pattern % pattern_count];
}

bool Context::rewrite_notes(std::shared_ptr<const HeardNotes> heard) {
    const unsigned t = note_target.track % track_count, p = note_target.pattern % pattern_count;
    if (ui.note_state != 3 || !heard || !note_clip_ours() || frozen(t)) return false; // edited since: no edit is lost
    note_heard = heard; // what the knobs work on from now, if none of it is strong enough too
    if (note_target.faint) return write_notes(*heard);
    Edit& edit = *edits.latest();
    Pattern next = *edit.pattern_before;
    if (!lay_take(*heard, next)) { notice(ui::Icon::Ban, "No notes found"); return false; }
    patterns.at[t][p] = next;
    *edit.pattern_after = std::move(next);
    if (const size_t bytes = edit_bytes(edit); bytes > edit.bytes) edits.grew(bytes - edit.bytes);
    sync_pattern(t, p);
    return true;
}

bool Context::lay_take(const HeardNotes& heard, Pattern& clip) {
    const unsigned p = note_target.pattern % pattern_count;
    const auto& tr = project.tracks[note_target.track % track_count];
    // What was heard is at the track's speed 1: a track at another plays its clip's ticks that much faster.
    const Speed speed = speed_of(tr.speed);
    NoteLay lay;
    lay.ticks_per_frame = 1 / (tick_seconds(note_target.tempo) * heard.rate) * speed.num / speed.den;
    lay.bar_ticks = project.bar_ticks(p);
    lay.most = project.max_length(p);
    lay.length = std::min(uint32_t(written_ticks(note_target.length, tr.speed)), lay.most);
    lay.from_first = note_target.from_first;
    lay.semitones = note_bend_range(tr, ui.settings.input.notes);
    if (tr.engine == EngineKind::Midi) { // its own bend, 0..127
        lay.bend_lane = midi_track::Bend;
        lay.bend_low = 0; lay.bend_high = 127; lay.bend_centre = 64;
    } else lay.bend_lane = int(motion_bend);
    NoteRest rest;
    if (!lay_notes(heard, ui.settings.input.notes, lay, clip, &rest)) return false;
    auto drawn = std::make_shared<NotePicture>();
    drawn->clip = clip;
    drawn->left_out = std::move(rest.left_out);
    drawn->bar_ticks = lay.bar_ticks;
    drawn->bend_lane = lay.bend_lane; drawn->bend_centre = lay.bend_centre; drawn->semitones = lay.semitones;
    if (const auto levels = note_job.levels()) { // 100 a second
        const double per_tick = 100 / (lay.ticks_per_frame * heard.rate), first = 100.0 * rest.origin / heard.rate;
        const double wide = clip.length * per_tick / double(drawn->wave.size());
        for (size_t c = 0; c < drawn->wave.size(); ++c) {
            const size_t end = size_t(first + double(c + 1) * wide);
            for (size_t n = size_t(first + double(c) * wide); n <= end && n < levels->size(); ++n) drawn->wave[c] = std::max(drawn->wave[c], (*levels)[n]);
        }
    }
    note_picture = std::move(drawn);
    return true;
}

// Notes, but none strong enough at this SENSITIVITY: drawn as left out, the knob still there to bring them in.
bool Context::draw_faint(const HeardNotes& heard) {
    auto& take = ui.settings.input.notes;
    const uint8_t was = take.sensitivity;
    Pattern all = patterns.at[note_target.track % track_count][note_target.pattern % pattern_count];
    take.sensitivity = 100;
    const bool some = lay_take(heard, all);
    take.sensitivity = was;
    if (!some) return false;
    auto drawn = std::make_shared<NotePicture>(*note_picture);
    drawn->left_out = std::move(drawn->clip.events);
    drawn->clip.events.clear();
    drawn->clip.motion.clear();
    note_picture = std::move(drawn);
    return true;
}

bool Context::write_notes(const HeardNotes& heard) {
    const unsigned t = note_target.track % track_count, p = note_target.pattern % pattern_count;
    const auto& tr = project.tracks[t];
    if (!note_target.on || tr.engine != note_target.engine || (tr.engine == EngineKind::Plugin && tr.plugin != note_target.plugin)) return false; // its track is another now
    auto& clip = patterns.at[t][p];
    if (!holds_nothing(clip) || frozen(t)) { notice(ui::Icon::Ban, "Clip in use"); return false; }
    Edit edit;
    edit.what = "Record notes";
    edit.track = uint8_t(t);
    edit.pattern = int16_t(p);
    edit.pattern_before = std::make_unique<Pattern>(clip);
    const bool told = note_target.faint;
    note_target.faint = false;
    if (!lay_take(heard, clip)) {
        note_target.faint = draw_faint(heard);
        if (!told || !note_target.faint) notice(ui::Icon::Ban, note_target.faint ? "Only faint notes" : "No notes found");
        return false;
    }
    edit.pattern_after = std::make_unique<Pattern>(clip);
    sync_pattern(t, p);
    const unsigned was = tr.pattern % pattern_count;
    if (p != was) { edit.pattern_was = int16_t(was); pick(t, p, LaunchAt::NextBar); }
    const size_t count = clip.events.size();
    edits.push(std::move(edit));
    undo_notice(ui::Icon::Pattern, pattern_name(p) + " \xc2\xb7 " + std::to_string(count) + (note_job.basic() ? " basic" : count == 1 ? " note" : " notes"), UiState::NoticeUndo::Changed);
    return true;
}

} // namespace melodee
