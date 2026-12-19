// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Freeze plan F3, audio tracks on the MIDI thread: each audio track's
// patterns' takes sent to the audio thread as a pack (made on the audio
// tracks' thread, shell/audio_tracks.h) whenever they change; Seq Record on
// an audio track arming a take of one pass of its pattern; the take put in
// the pattern it recorded, as one edit Undo takes back; and Stage's cards on
// the take of the pattern in hand.
#include "melodee/engine/engine_host.h"
#include "melodee/shell/audio_tracks.h"
#include "melodee/shell/context.h"
#include "melodee/shell/song_take.h"
#include "melodee/shell/free_length.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/shell/sample_library.h"
#include <algorithm>
#include <string>

namespace melodee {
using Type = Command::Type;

namespace {
std::vector<std::pair<uint8_t, AudioRegion>> takes_of(const Project& project, const PatternBank& bank, unsigned t) {
    std::vector<std::pair<uint8_t, AudioRegion>> out;
    if (!project.tracks[t].is_audio()) return out;
    for (unsigned p = 0; p < pattern_count; ++p)
        if (bank.at[t][p].audio.used()) out.emplace_back(uint8_t(p), bank.at[t][p].audio);
    return out;
}
// The highest take number any pattern plays (0: none).
unsigned last_take(const PatternBank& bank) {
    unsigned most = 0;
    for (const auto& track : bank.at) for (const auto& p : track) most = std::max<unsigned>(most, p.audio.take);
    return most;
}
// A take not written (AudioTakeDone::error, shell/audio_tracks.cpp), as a notice says it: the card too slow while it
// recorded, else the file not written or not named.
const char* take_failed(const std::string& error) { return error.find("keep up") != std::string::npos ? "Card too slow" : "Write failed"; }
} // namespace

void Context::sync_audio() {
    if (!printer) return; // the host tests and the monkey: no card, no takes
    if (card_hold != CardHold::None) return; // the card is going or away
    if (!audio_tracks) {
        audio_tracks = std::make_shared<AudioTracks>(host);
        audio_tracks->set_pager(&host.streams());
    }
    const std::string folder = takes_folder();
    const bool all = project_path != audio_sent_path;
    audio_sent_path = project_path;
    for (unsigned t = 0; t < track_count; ++t) {
        auto takes = takes_of(project, patterns, t);
        const bool stale = all || ((audio_stale >> t) & 1);
        if (!stale && takes == audio_sent[t]) continue;
        const bool had = stale || !audio_sent[t].empty();
        audio_sent[t] = takes;
        ++audio_serial[t];
        if (takes.empty() || folder.empty()) {
            if (had) { Command c {Type::AudioRegions, uint8_t(t)}; c.audio = nullptr; host.send(c); }
            continue;
        }
        audio_tracks->build({t, audio_serial[t], folder, std::move(takes)});
    }
    audio_stale = 0;
}

void Context::audio_tick() {
    // What Stage shows: the take armed, and whether it runs. One that ended by itself (its pass done) ends Seq Record.
    const int engine_track = host.audio_take_track();
    if (audio_take_track >= 0 && engine_track == audio_take_track) audio_began = true;
    ui.audio_rec_track = int8_t(audio_take_track);
    ui.audio_rec_running = audio_take_track >= 0 && host.audio_take().running();
    song_take_tick();
    ui.song_rec_pattern = int8_t(song_take.track >= 0 && !song_take.ended ? song_take.pattern : -1);
    if (audio_began && engine_track < 0) {
        audio_began = false;
        if (song_take.track >= 0 && !song_take.ended) set_recording(false); // its pattern came round: the clip ends
        else if (ui.recording && track().is_audio()) {
            ui.recording = false;
            if (ui.settings.click == 2) send_click();
        }
    }
    if (!printer) return;
    sync_audio(); // a few patterns' takes compared: what changed (a take, an undo, a copy) is made again
    if (audio_prune && !project_path.empty() && audio_take_track < 0) {
        audio_prune = false;
        std::vector<unsigned> kept;
        for (const auto& track : patterns.at) for (const auto& p : track) if (p.audio.used()) kept.push_back(p.audio.take);
        audio_tracks->prune_later(takes_folder(), std::move(kept));
    }
    AudioPack* done = nullptr;
    while (host.take_done_audio(done)) audio_tracks->discard(done);
    AudioPackMade made;
    while (audio_tracks->take_made(made)) {
        const unsigned t = made.track % track_count;
        if (made.serial != audio_serial[t] || !project.tracks[t].is_audio()) { audio_tracks->discard(made.pack); continue; }
        if (!made.peaks.empty()) add_peaks(std::move(made.peaks));
        Command c {Type::AudioRegions, uint8_t(t)};
        c.audio = made.pack;
        if (!host.send(c)) { audio_tracks->discard(made.pack); audio_stale |= 1u << t; continue; } // again next pass
        if (made.missing) notice(ui::Icon::Warn, std::to_string(made.missing) + (made.missing == 1 ? " take missing" : " takes missing"));
    }
    loop_take_tick();
    AudioTakeDone take;
    while (audio_tracks->take_recorded(take)) {
        if (take.loop >= 0) { land_loop_take(take); continue; }
        audio_take_track = -1;
        audio_began = false;
        const unsigned t = take.job.track % track_count;
        if (song_take.track == int(t)) { land_song_take(take); continue; }
        // D13-B: a Free pattern's take: the pattern as it was before it, unless the take goes in.
        auto free_edit = std::move(audio_free_edit);
        if (free_take.audio) free_take = {};
        auto back = [&] {
            if (free_edit && free_edit->pattern_before) restore_pattern(free_edit->track, unsigned(free_edit->pattern), *free_edit->pattern_before);
            free_edit.reset();
        };
        // Another project since (its file stays in the old one's folder), or the track is no longer an audio track.
        if (take.job.folder != takes_folder() || !project.tracks[t].is_audio()) continue;
        if (!take.error.empty() || take.pattern < 0) {
            back();
            if (!take.error.empty() && take.error != "nothing recorded") notice(ui::Icon::Warn, take_failed(take.error));
            continue;
        }
        if (!take.peaks.empty()) { TakePeaks one; one[take.job.take] = std::move(take.peaks); add_peaks(std::move(one)); }
        AudioRegion r;
        r.take = uint16_t(take.job.take);
        r.frames = r.take_frames = uint32_t((uint64_t(take.frames) * uint32_t(dsp::model_rate) + take.rate / 2) / std::max(1u, take.rate));
        r.tempo = take.job.tempo;
        const unsigned p = unsigned(take.pattern) % pattern_count;
        if (free_edit && (free_edit->track != t || free_edit->pattern != int(p))) back(); // it began on another pattern
        if (!r.frames) { back(); continue; }
        if (free_edit) close_gesture(); // a length turned while its file was written: a step before the take's
        Edit edit = free_edit ? std::move(*free_edit) : begin_edit("Record audio", t, int(p), false);
        auto& pat = patterns.at[t][p];
        if (free_edit) // closed at a bar line it had just passed: it plays to that line (the rest stays in its file)
            r.frames = uint32_t(std::max<uint64_t>(1, std::min<uint64_t>(r.frames, ticks_to_frames(pat.length, r.tempo))));
        pat.audio = r;
        sync_pattern(t, p);
        commit_edit(std::move(edit));
        dirty = true;
        notice(ui::Icon::Check, "T" + std::to_string(t + 1) + " \xc2\xb7 " + pattern_name(p) + " recorded");
    }
}

// D13-B: Seq Record off while an audio track's take grows its empty Free pattern: the pattern ends at the end of the bar
// playing, or, pressed in a bar's first eighth after the first bar, at that bar line (free_end(), as a MIDI take). The
// audio thread ends the take where the pattern now comes round (EngineHost::audio_tick). Not begun yet: false, and
// the take is let go as any other (its pattern goes back to Free when it comes back with nothing).
bool Context::close_audio_free() {
    if (free_take.track < 0 || !free_take.audio) return false;
    const FreeTake take = free_take;
    free_take = {};
    const unsigned t = unsigned(take.track) % track_count, p = unsigned(take.pattern) % pattern_count;
    if (host.audio_take_track() != int(t) || host.audio_take_pattern() != int(p) || !host.audio_take().running()) return false;
    uint32_t position = take.seen;
    if (host.playing() && !host.count_in() && host.pattern_of(t) % pattern_count == p) {
        const int at = host.position_of(t);
        if (at >= 0) position = uint32_t(at);
    }
    const unsigned bar = std::max(project.bar_ticks(p), 1u);
    auto& pat = patterns.at[t][p];
    const FreeEnd end = free_end(position, bar, ticks_per_quarter / 2, project.max_length(p));
    pat.free = false;
    pat.length = end.length;
    pat.fit_lanes();
    sync_pattern(t, p);
    const unsigned bars = pattern_bars(project, pat, p);
    notice(ui::Icon::Pattern, pattern_name(p) + " \xc2\xb7 " + std::to_string(bars) + (bars == 1 ? " bar" : " bars"));
    return true;
}

std::string Context::takes_folder() const {
    if (!project_path.empty()) return audio_folder(project_path);
    return audio_staging_from.empty() ? std::string() : audio_folder(audio_staging_from);
}

void Context::add_peaks(TakePeaks&& more) {
    auto next = std::make_shared<TakePeaks>(audio_peaks ? *audio_peaks : TakePeaks {});
    for (auto& [take, peaks] : more) (*next)[take] = std::move(peaks);
    audio_peaks = std::move(next);
}

bool Context::record_audio(unsigned track) {
    const unsigned t = track % track_count;
    if (!project.tracks[t].is_audio()) return false;
    if (!printer) { notice(ui::Icon::Card, "No card"); return false; }
    if (takes_folder().empty()) { notice(ui::Icon::Ban, "Save first"); return false; }
    if (!input_free(project.tracks[t].audio.source)) return false;
    sync_audio();
    if (audio_take_track >= 0 || audio_tracks->writing()) { notice(ui::Icon::Ban, "Still writing"); return false; } // the last take
    AudioTakeJob job;
    job.folder = takes_folder();
    job.take = last_take(patterns) + 1; // at least; the thread takes the next free number in the folder
    job.track = t;
    job.tempo = uint16_t(tempo_now());
    if (!audio_tracks->record(job)) { notice(ui::Icon::Ban, "Still writing"); return false; }
    if (!host.send({Type::AudioRecord, uint8_t(t), 0, 0, 0})) { notice(ui::Icon::Ban, "Busy"); return false; }
    audio_take_track = int(t);
    audio_began = false;
    ui.audio_rec_track = int8_t(t);
    return true;
}

void Context::end_audio(bool keep) {
    if (audio_take_track < 0) return;
    host.send({Type::AudioRecord, uint8_t(audio_take_track), 0, 0, int16_t(keep ? -2 : -1)});
}

// Seq Record on an audio track's lane with the song playing, or Play about to play it from `bar`: the clip first (the
// track plays only where a clip is, and a take starts at its pattern's top), as long as the pattern can be while it
// grows, then the take armed as record_audio() arms one. The song plays on past its end while it records.
bool Context::record_song_audio(unsigned track, unsigned bar) {
    const unsigned t = track % track_count;
    if (song_take.track >= 0) { notice(ui::Icon::Ban, "Still writing"); return false; }
    if (bar + 1 >= song_bars) { notice(ui::Icon::Ban, "Past song end"); return false; }
    const int found = song_take_pattern(project.song, patterns, t);
    if (found < 0) { notice(ui::Icon::Ban, "No empty clip"); return false; }
    const unsigned p = unsigned(found);
    auto edit = std::make_unique<Edit>(begin_edit("Record audio", t, int(p), true));
    auto back = [&] { // the song and the pattern as they were
        restore_song(*edit->song_before);
        restore_pattern(t, p, *edit->pattern_before);
    };
    if (!project.song.place({uint8_t(t), uint8_t(p), uint16_t(bar), 1, false})) { back(); notice(ui::Icon::Ban, "Song full"); return false; } // place() cuts first
    auto& pat = patterns.at[t][p];
    pat.free = false;
    pat.length = project.max_length();
    pat.fit_lanes();
    sync_pattern(t, p);
    sync_song();
    if (!record_audio(t)) { back(); return false; }
    send({Type::SongRecord, 0, 0, 0, 1});
    song_take = {};
    song_take.track = int(t);
    song_take.pattern = uint8_t(p);
    song_take.bar = uint16_t(bar);
    song_take.edit = std::move(edit);
    return true;
}

bool Context::song_records() const { return song_take.track >= 0 || (ui.recording && (host.playing() ? host.song_playing() : played_song)); }

// While the take runs (the song's bar is the audio thread's own then): the clip reaches the bar after the one playing.
// The song back before the bar last heard (the loop came round, or a jump): Seq Record ends, one pass as a pattern's.
void Context::song_take_tick() {
    auto& st = song_take;
    if (st.track < 0 || st.ended || !host.audio_take().running()) return;
    const unsigned bar = host.song_bar();
    if (st.last != ~0u && bar < st.last) { set_recording(false); return; }
    if (bar >= unsigned(st.bar) + max_bars || bar >= song_bars) { set_recording(false); return; } // the longest a pattern is
    st.last = bar;
    if (song_take_grow(project.song, unsigned(st.track), st.pattern, st.bar, bar)) sync_song();
}

void Context::end_song_take() {
    auto& st = song_take;
    if (st.track < 0 || st.ended) return;
    st.ended = true;
    send({Type::SongRecord, 0, 0, 0, 0});
    if (host.audio_take().running()) { // a bar it heard that song_take_tick() has not seen yet
        const unsigned bar = host.song_bar();
        if (st.last == ~0u || bar > st.last) st.last = bar;
    }
    const unsigned t = unsigned(st.track), p = st.pattern;
    if (st.last == ~0u) { // it never ran (stopped in the count-in): the song and the pattern as they were
        restore_song(*st.edit->song_before);
        restore_pattern(t, p, *st.edit->pattern_before);
        st.edit.reset();
        return;
    }
    const unsigned bars = song_take_close(project.song, t, p, st.bar, st.last);
    auto& pat = patterns.at[t][p];
    pat.length = std::max(bars, 1u) * std::max(project.bar_ticks(), 1u);
    pat.fit_lanes();
    pat.audio = song_take_mark();
    st.length = pat.length;
    sync_pattern(t, p);
    sync_song();
    if (take_edit) { // the tracks muted meanwhile (issue 179): before it, so that this take is the newest step
        auto& muted = take_edit->patterns_before;
        muted.erase(std::remove_if(muted.begin(), muted.end(), [&](const Edit::PatternAt& k) { return k.track == t && k.pattern == p; }), muted.end()); // its own clip's are in its step
        commit_edit(std::move(*take_edit));
        take_edit.reset();
    }
    st.keep = commit_edit(std::move(*st.edit));
    st.pushes = edits.pushes;
    st.edit.reset();
    dirty = true;
}

unsigned Context::fill_song_take(const AudioRegion& region, bool& kept) {
    unsigned clips = 0, found = 0;
    for (unsigned t = 0; t < track_count; ++t)
        for (unsigned p = 0; p < pattern_count; ++p) {
            auto& pattern = patterns.at[t][p];
            if (!awaits_take(pattern)) continue;
            pattern.audio = project.tracks[t].is_audio() ? region : AudioRegion {};
            clips += pattern.audio.used();
            sync_pattern(t, p);
        }
    edits.change([&](Edit& e) { found += fill_take(e, region); });
    for (auto* open : {&gesture.edit, &hold.edit, &take_edit, &live_erase.edit}) if (*open) found += fill_take(**open, region); // not in the history yet
    kept = clips || found;
    return clips;
}

// The take's file is whole (or failed): in place of the mark its clip was given, wherever that is by now. Where it is
// nowhere any more (undone, and something else done since), or the take cannot be used, that is said.
void Context::land_song_take(const AudioTakeDone& take) {
    if (!song_take.ended) { // it failed while it ran
        end_song_take();
        if (ui.recording) set_recording(false);
    }
    const SongTake st = std::move(song_take);
    song_take = {};
    AudioRegion r;
    if (take.error.empty() && take.job.folder == takes_folder()) {
        r.take = uint16_t(take.job.take);
        r.take_frames = uint32_t((uint64_t(take.frames) * uint32_t(dsp::model_rate) + take.rate / 2) / std::max(1u, take.rate));
        r.tempo = take.job.tempo;
        r.frames = uint32_t(std::min<uint64_t>(r.take_frames, ticks_to_frames(st.length, r.tempo))); // no longer than the clip
    }
    if (!r.used()) r = {};
    if (r.used() && !take.peaks.empty()) { TakePeaks one; one[take.job.take] = take.peaks; add_peaks(std::move(one)); }
    bool kept = false;
    const unsigned clips = fill_song_take(r, kept);
    dirty = dirty || st.keep;
    if (!take.error.empty()) {
        if (take.error != "nothing recorded") notice(ui::Icon::Warn, take_failed(take.error));
        else if (st.keep) notice(ui::Icon::Warn, "Nothing recorded");
        return;
    }
    if (!r.used() || !kept) notice(ui::Icon::Warn, "Take not kept");
    else if (clips) notice(ui::Icon::Check, "T" + std::to_string(unsigned(st.track) % track_count + 1) + " \xc2\xb7 " + pattern_name(st.pattern % pattern_count) + " recorded");
}

// Stage's cards on the take of the pattern in hand: level, where it starts and ends in the take (it always plays from
// the pattern's top), its fades and its direction.
void Context::set_region_value(const Binding& b, int value) {
    using K = Binding::Kind;
    const unsigned t = ui.track % track_count, p = track().pattern % pattern_count;
    auto& r = patterns.at[t][p].audio;
    if (!r.used()) return;
    auto frames = [](int ms) { return uint32_t(uint64_t(std::max(ms, 0)) * 441 / 10); };
    switch (b.kind) {
    case K::RegionGain: r.gain = int16_t(std::clamp(value, region_gain_min, region_gain_max)); break;
    case K::RegionStart: {
        const uint32_t end = r.offset + r.frames, start = std::min(frames(value), end - 1);
        r.offset = start; r.frames = end - start;
        break;
    }
    case K::RegionEnd: r.frames = std::clamp<uint32_t>(frames(value), r.offset + 1, r.take_frames) - r.offset; break;
    case K::RegionFadeIn: r.fade_in = std::min(frames(value), r.frames); break;
    case K::RegionFadeOut: r.fade_out = std::min(frames(value), r.frames); break;
    case K::RegionReverse: r.reverse = value != 0; break;
    case K::RegionWarp: r.warp = value != 0; r.mode = value == 2 ? WarpMode::Repitch : WarpMode::Stretch; break;
    case K::RegionBpm: r.tempo = uint16_t(std::clamp(value, 300, 3000)); break;
    case K::RegionSemi: r.semi = int8_t(std::clamp(value, -24, 24)); break;
    case K::RegionFine: r.fine = int8_t(std::clamp(value, -50, 50)); break;
    default: return;
    }
    r.fade_in = std::min(r.fade_in, r.frames); r.fade_out = std::min(r.fade_out, r.frames);
    sync_pattern(t, p);
    dirty = true;
}

// D13-A: COMMIT on the Looper's sheet with an audio track in hand: the loop becomes the take of the pattern in hand,
// as long as the loop's bars (it plays as the loop did: at the speed it was recorded, WARP off). The library's thread
// copies the loop (it alone holds loops), this thread hands the copy to the audio tracks' thread, which writes it as
// the next take; it goes into the pattern as one step Undo takes back (land_loop_take()).
bool Context::commit_loop_take(unsigned loop) {
    loop %= loop_tracks;
    const unsigned t = ui.track % track_count, p = track().pattern % pattern_count;
    const auto v = host.looper().view(loop);
    const std::string name = "L" + std::to_string(loop + 1);
    if (!v.length || (v.state != Looper::State::Playing && v.state != Looper::State::Stopped)) { notice(ui::Icon::Ban, "Nothing to commit"); return false; }
    if (!printer || !library) { notice(ui::Icon::Card, "No card"); return false; }
    if (takes_folder().empty()) { notice(ui::Icon::Ban, "Save first"); return false; }
    sync_audio();
    if (loop_take.track >= 0 || audio_take_track >= 0 || song_take.track >= 0 || (audio_tracks && audio_tracks->writing())) {
        notice(ui::Icon::Ban, "Still writing");
        return false;
    }
    if (!library->commit_loop({SampleLibrary::copy_slot, uint8_t(loop)})) { notice(ui::Icon::Ban, "Busy"); return false; }
    // Its length in ticks at the tempo now: a loop taken at another tempo lasts as long as it did then.
    const unsigned at = tempo_now(), was = v.tempo ? v.tempo : at;
    const double ticks = v.ticks > 0 ? v.ticks * at / was : double(frames_to_ticks(uint64_t(v.length) * uint32_t(dsp::model_rate) / std::max(1u, v.rate), at));
    loop_take = {};
    loop_take.track = int(t);
    loop_take.pattern = uint8_t(p);
    loop_take.loop = uint8_t(loop);
    loop_take.tempo = uint16_t(was);
    loop_take.ticks = uint32_t(std::max(1.0, std::round(ticks)));
    notice(ui::Icon::Check, name + " to " + pattern_name(p)); // "L1 to A1": the track in hand's pattern; the header's job pill shows the take while it is written
    return true;
}

void Context::loop_take_tick() {
    if (loop_take.track < 0 || !library) return;
    SampleLibrary::LoopCopy copy;
    while (library->loop_copied(copy)) {
        if (copy.loop != loop_take.loop) continue; // not ours (none other asks)
        const unsigned t = unsigned(loop_take.track) % track_count;
        if (!copy.error.empty() || !project.tracks[t].is_audio() || takes_folder().empty()) {
            if (!copy.error.empty()) notice(ui::Icon::Ban, copy.error); // "Loop empty", "Loop busy" (shell/looper_files.cpp)
            loop_take = {};
            return;
        }
        AudioTakeJob job;
        job.folder = takes_folder();
        job.take = last_take(patterns) + 1; // at least; the thread takes the next free number in the folder
        job.track = t;
        job.tempo = loop_take.tempo;
        if (!audio_tracks || !audio_tracks->write(job, loop_take.pattern, loop_take.loop, std::move(copy.left), std::move(copy.right), copy.rate)) {
            notice(ui::Icon::Ban, "Still writing");
            loop_take = {};
        }
        return;
    }
}

void Context::land_loop_take(const AudioTakeDone& take) {
    const LoopTake lt = loop_take;
    loop_take = {};
    const unsigned t = take.job.track % track_count, p = unsigned(std::max(take.pattern, 0)) % pattern_count;
    if (lt.track != int(t) || lt.pattern != p || take.job.folder != takes_folder() || !project.tracks[t].is_audio()) return; // another project since
    if (!take.error.empty()) { notice(ui::Icon::Warn, take_failed(take.error)); return; }
    if (!take.peaks.empty()) { TakePeaks one; one[take.job.take] = take.peaks; add_peaks(std::move(one)); }
    AudioRegion r;
    r.take = uint16_t(take.job.take);
    r.frames = r.take_frames = uint32_t((uint64_t(take.frames) * uint32_t(dsp::model_rate) + take.rate / 2) / std::max(1u, take.rate));
    r.tempo = take.job.tempo;
    if (!r.frames) return;
    const unsigned bar = std::max(project.bar_ticks(p), 1u);
    Edit edit = begin_edit("Commit loop", t, int(p), false);
    auto& pat = patterns.at[t][p];
    pat.audio = r;
    pat.free = false;
    pat.length = std::clamp<uint32_t>((lt.ticks + bar - 1) / bar * bar, bar, project.max_length(p)); // the loop's bars
    pat.fit_lanes();
    sync_pattern(t, p);
    commit_edit(std::move(edit));
    dirty = true;
}

} // namespace melodee
