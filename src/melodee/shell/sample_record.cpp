// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Input Config, Sample Record and Audio Recall (parity phase 6), on the
// MIDI thread, after Akai's sample_record_mode and input_configuration
// pages:
//
// - Input Config (Shift + Sample) and Record share K1 source (Mic, Rear,
//   Rear L / R, Resample, USB, USB L / R), K2 rec length (Free, Seq,
//   1-16 bars, then 24 to 128), K3 threshold (-96 dB: at once) and B1 monitor
//   (Off, Auto: while Record is in view, On); Shift + K3 is Melodee's gain.
//   Input Config adds B2 Rec Input FX (Record's Shift + B2 KNOB FX). They are kept with Melodee's
//   settings, a second after the last change.
// - Record: a pad records onto itself (after the threshold, or with Seq
//   while playing where the pattern comes round); during the take the other
//   pads tapped cut it there, each getting the part from its cut on; the
//   pad again, Stop or Push ends it and stays; Sample Record ends it and
//   goes back to the pad's Sample page.
// - A Track source (or Resample) on Record: the tapped pad is the take's;
//   from then until it ends the pads play the instrument (record_key), and
//   a Free take ends on its own after the Settings page's quiet stretch.
// - Audio Recall (Shift + Sample Record): the ring's last stretch (Settings'
//   Recall length, 25 s to 4 min) onto the next empty pad, cut as the
//   Settings page says (recall_bounds), written by the service thread. With
//   Resample chosen the ring keeps the mix, also while an audio track's input
//   takes the engine's source (its Monitor puts that input in the mix).
#include "melodee/shell/loop_sheet.h"
#include "melodee/shell/features.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/app_profile.h"
#include "melodee/model/scales.h"
#include "melodee/shell/audio_monitor.h"
#include "melodee/shell/midi_track_jobs.h"
#include "melodee/shell/context.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/input_route.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_library.h"
#include <algorithm>
#include <cstdio>

namespace melodee {
using Type = Command::Type;
using State = TakeRecorder::State;

namespace {
// RecordArm's rec length: 0 Free, 1..128 bars, 255 Seq.
uint8_t length_code(const InputConfig& in) {
    return in.length == rec_free ? 0 : in.length == rec_seq ? 255 : uint8_t(rec_bars(in.length));
}

// Monitor as set, as a notice: "Monitor Auto".
void monitor_notice(Context& c, Monitor monitor) {
    const ui::Icon glyph = monitor == Monitor::Off ? ui::Icon::SpeakerOff : ui::Icon::Speaker;
    c.notice(glyph, std::string("Monitor ") + monitor_name(monitor));
}

// RecordSource for the input as set: with a track, which one and its tap.
Command source_command(const InputConfig& in) {
    return {Type::RecordSource, uint8_t(in.source), 0, uint16_t(in.track % track_count), int16_t(in.post)};
}

bool arm_take(Context& c, unsigned kit) {
    auto& t = c.track();
    if (t.engine != EngineKind::Sampler) { c.notice(ui::Icon::Ban, "Kit tracks only"); return false; }
    if (!c.take_source_free(c.ui.track)) return false;
    const auto& in = c.ui.settings.input;
    kit %= sampler_pads;
    int slot = c.hold_file("TAKE", c.ui.track, int(kit), 2);
    if (slot < 0) { c.notice(ui::Icon::Wav, "Samples full"); return false; }
    c.ui.rec_slot = int16_t(slot); c.ui.rec_pad = int16_t(kit); c.ui.rec_track = c.ui.track; c.ui.rec_chops = 0;
    c.rec_armed_at = c.now;
    t.last_pad = uint8_t(kit);
    c.send_take_source();
    Command arm {Type::RecordArm, uint8_t(in.source), length_code(in), uint16_t(slot), int16_t(in.threshold)};
    arm.position = in.source == InputSource::Track ? in.track % track_count : c.ui.track; // Seq: the source track's pattern
    c.send(arm);
    bool cued = in.length == rec_seq && c.host.playing();
    c.ui.rec_cued = cued;
    if (stock_record()) return true; // the page shows it waiting
    char label[4];
    pad_label(kit, label);
    c.notice(ui::Icon::Rec, cued ? "Next loop \xc2\xb7 " + std::string(label) : in.at_once() ? "To " + std::string(label) : "Waiting \xc2\xb7 " + std::string(label));
    return true;
}
} // namespace

bool Context::take_source_free(unsigned t) {
    if (autosample_track >= 0 && autosample_outside) { notice(ui::Icon::Ban, "Auto sample busy"); return false; } // it has the input
    const auto& in = ui.settings.input;
    const unsigned source = in.track % track_count;
    if (in.source == InputSource::Track) { // another track, with a sound
        if (source == t % track_count) { notice(ui::Icon::Ban, "Same track"); return false; }
        if (!sounding_track(project.tracks[source])) { notice(ui::Icon::Ban, "T" + std::to_string(source + 1) + " no sound"); return false; }
    }
    return input_free(in.source);
}

void Context::send_take_source() {
    const auto& in = ui.settings.input;
    // Free: the take ends on its own after a quiet stretch, where the Settings page says so for this source.
    const auto& sp = ui.settings.sampling;
    Command quiet {Type::RecordAutoEnd, 0, 0, 0, int16_t(sp.silence_db())};
    if (in.length == rec_free && sp.auto_ends(in.source) && !stock_record()) // the stock app's take runs until stopped
        quiet.position = uint32_t(SamplingPrefs::end_seconds[sp.end_after % SamplingPrefs::end_count] * float(dsp::model_rate));
    send(quiet);
    send(source_command(in));
}

void Context::set_input_source(InputSource source, unsigned track) {
    if (host_recording()) { notice(ui::Icon::Ban, "Recording"); return; } // the source stays while it records
    if (stock_record()) { // the stock app keeps Monitor as it is for the mic (the speaker goes quiet while it is heard)
        ui.settings.input.source = source;
        input_changed();
        return;
    }
    Monitor monitor_was = ui.settings.input.monitor;
    ui.settings.input.set_source(source, !(input && input->jack_out())); // the speaker in use: Monitor off for the mic
    ui.settings.input.track = uint8_t(track % track_count);
    input_changed();
    if (ui.settings.input.monitor != monitor_was) monitor_notice(*this, ui.settings.input.monitor);
}

void Context::set_input_tap(bool post) {
    if (host_recording()) { notice(ui::Icon::Ban, "Recording"); return; } // the tap stays while it records
    ui.settings.input.post = post;
    input_changed();
}

bool Context::record_keys() const {
    if (stock_record()) return false; // the stock app's pads cut the take and end it, whatever the source
    const auto& in = ui.settings.input;
    if (ui.page != PageId::Record || !internal_source(in.source)) return false;
    const bool notes = ui.note_state == 1 && ui.note_track == ui.track;
    if (!notes && (ui.rec_slot < 0 || ui.rec_track != ui.track)) return false;
    auto state = host.recorder().state();
    return state == State::Armed || state == State::Cued || state == State::Recording;
}

// A pad while a take of Melodee's own sound runs: the source track plays it as
// if it were selected (its layout, scale, chord, arp, levels; never into its
// pattern), or with Resample the kit in view.
void Context::record_key(unsigned pad, uint8_t velocity, bool down) {
    pad %= 16;
    const auto& in = ui.settings.input;
    uint8_t keep_track = ui.track;
    bool keep_recording = ui.recording;
    if (in.source == InputSource::Track) ui.track = uint8_t(in.track % track_count);
    ui.recording = false;
    play_pad(pad, velocity, down);
    ui.track = keep_track;
    ui.recording = keep_recording;
    if (down) record_key_pads = uint16_t(record_key_pads | 1u << pad);
    else record_key_pads = uint16_t(record_key_pads & ~(1u << pad));
}

void Context::record_octave(int way) {
    auto& t = project.tracks[ui.settings.input.track % track_count];
    t.octave = int8_t(std::clamp(t.octave + way, 0, 7));
    notice(ui::Icon::Keyboard, std::string("Pads ") + note_name(pad_note(project, t, 0).key) + "\xe2\x80\x93" + note_name(pad_note(project, t, 15).key));
}

void Context::cycle_monitor() {
    auto& in = ui.settings.input;
    in.monitor = Monitor((unsigned(in.monitor) + 1) % unsigned(Monitor::Count));
    input_changed();
    monitor_notice(*this, in.monitor);
}

void Context::toggle_rec_fx() {
    auto& in = ui.settings.input;
    auto& k = project.knob_fx;
    if (stock_record()) {
        in.fx = !in.fx;
        notice(ui::Icon::Knob, in.fx ? "Input FX on" : "Input FX off"); // Rec Input FX
    } else {
        in.fx = !rec_fx_heard(in, k);
        if (in.fx && !k.active()) { // it puts Knob FX on the input: Knob FX on too, with the effect it had
            if (!k.kind) knob_fx_load(k.choice);
            k.on = true; k.bypass = false;
            ui.knob_cursor = k.choice;
            dirty = true;
        }
        notice(ui::Icon::Knob, in.fx ? "On input" : "Not on input", in.fx ? "Knob FX: on the input" : "Knob FX: not on the input");
    }
    input_changed();
}

void Context::input_changed() {
    auto& in = ui.settings.input;
    in.clamp();
    if (autosample_source < 0) send(source_command(in)); // the auto sampler has the input: sent once it lets go (record_tick())
    send({Type::RecordGain, 0, 0, 0, int16_t(in.gain)});
    gain_sent = in.gain;
    send_knob_state(); // Rec Input FX: Knob FX on the input while monitored or during a take
    settings_save_at = std::max<uint32_t>(now, 1) + 1000; // pots move in many steps: the card gets the last
}

void Context::record_pad(unsigned kit) {
    kit %= sampler_pads;
    auto state = host.recorder().state();
    if (state == State::Idle && ui.rec_slot < 0) { arm_take(*this, kit); return; }
    if (ui.rec_pad < 0) return;
    if (state == State::Armed || state == State::Cued) { // the pad again: at once (the stock app: it stops waiting)
        if (kit == unsigned(ui.rec_pad) && stock_record()) send({Type::RecordStop});
        else if (kit == unsigned(ui.rec_pad)) send({Type::RecordNow});
        else {
            char label[4];
            pad_label(unsigned(ui.rec_pad), label);
            notice(ui::Icon::Rec, "To " + std::string(label));
        }
        return;
    }
    if (state != State::Recording) return; // saving
    if (stock_record()) { // the stock app: the pad in hand (cut to last) ends it; any other pad, one cut to before too, cuts
        const unsigned in_hand = ui.rec_chops ? ui.rec_chop_pad[ui.rec_chops - 1] : unsigned(ui.rec_pad);
        if (kit == in_hand) { send({Type::RecordStop}); return; }
        if (ui.track != ui.rec_track || ui.rec_chops >= UiState::rec_chop_capacity) return;
        ui.rec_chop_pad[ui.rec_chops] = uint8_t(kit);
        ui.rec_chop_at[ui.rec_chops] = host.recorder().frames();
        ++ui.rec_chops;
        return;
    }
    if (kit == unsigned(ui.rec_pad)) { send({Type::RecordStop}); return; } // the pad again: done, still here
    if (ui.track != ui.rec_track) { notice(ui::Icon::Ban, "Take's track only"); return; }
    for (unsigned n = 0; n < ui.rec_chops; ++n) if (ui.rec_chop_pad[n] == kit) return; // cut there already
    if (ui.rec_chops >= UiState::rec_chop_capacity) { notice(ui::Icon::Scissors, "16 max"); return; }
    ui.rec_chop_pad[ui.rec_chops] = uint8_t(kit);
    ui.rec_chop_at[ui.rec_chops] = host.recorder().frames();
    ++ui.rec_chops;
    notice(ui::Icon::Scissors, pad_text("Cut to", kit));
}

// Push on Record (Melodee's): onto the first empty pad; then at once; then done.
void Context::record_press() {
    auto state = host.recorder().state();
    if (state == State::Armed || state == State::Cued) { send({Type::RecordNow}); return; }
    if (state == State::Recording) { send({Type::RecordStop}); return; }
    if (state != State::Idle || ui.rec_slot >= 0) return;
    int kit = next_empty_pad(sampler_pads - 1);
    if (kit < 0) { notice(ui::Icon::Pads, "No empty pad"); return; }
    arm_take(*this, unsigned(kit));
}

// Sample Record on Record: the take ends (if one runs) and the page goes
// back to Sample Mode with its pad in hand, as Akai's guide has it.
void Context::record_button() {
    auto state = host.recorder().state();
    int kit = ui.rec_pad >= 0 && ui.rec_track == ui.track ? ui.rec_pad : track().last_pad;
    if (state == State::Armed || state == State::Cued || state == State::Recording) send({Type::RecordStop});
    if (note_take_track(track())) { if (state == State::Idle || state == State::Done) back(); return; } // no pad to go to: where Record was opened
    if (track().engine != EngineKind::Sampler) return;
    track().last_pad = uint8_t(kit % int(sampler_pads));
    open(PageId::Trim);
}

RecallOptions Context::recall_options() const {
    const auto& sp = ui.settings.sampling;
    RecallOptions options;
    options.grab = uint8_t(sp.grab);
    options.gap = SamplingPrefs::gap_seconds[sp.gap % SamplingPrefs::gap_count];
    options.trim_end = sp.trim_end;
    options.silence = sp.silence_level();
    if (stock_record()) { options.grab = uint8_t(RecallGrab::Whole); options.trim_end = false; } // the stock app's: 25 s, untouched
    return options;
}

void Context::audio_recall() {
    auto& t = track();
    if (note_take_track(t)) { note_recall(); return; }
    if (t.engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (!library) return;
    if (host.recall().filled() < host.recall().rate() / 100) { notice(ui::Icon::Ban, "Nothing to recall"); return; }
    int kit = next_empty_pad(stock_record() ? sampler_pads - 1 : t.last_pad); // the stock app: the first empty pad from A01
    if (kit < 0) { notice(ui::Icon::Pads, "No empty pad"); return; }
    int slot = hold_file("RECALL", ui.track, kit, 1);
    if (slot < 0) { notice(ui::Icon::Wav, "Samples full"); return; }
    if (!library->recall(unsigned(slot), recall_options())) { drop_file(slot); notice(ui::Icon::Ban, "Busy"); return; }
    if (stock_record()) notice(ui::Icon::Rec, pad_text("Recalled into", unsigned(kit))); // its pop-up's words
    // Melodee's: the header's job pill shows it while it runs (Context::job_tick)
}

bool Context::input_free(InputSource source) {
    LoopClaim claim = ui.loop_claim; // as it will be once the take runs: the loop in hand gives way to it
    claim.source = source; claim.held = uint8_t(adc_side(source)); claim.in_hand = -1;
    if (!InputRoute::adc_taken(source, loop_input_needs(project.looper, claim) | midi_input_needs(project))) return true;
    const int loop = loop_holding(project.looper, claim, source);
    if (loop >= 0) notice(ui::Icon::Loop, "L" + std::to_string(loop + 1) + (source == InputSource::Mic ? " has Rear" : " has Mic"));
    else if (source == InputSource::Mic) notice(ui::Icon::Jack, "Rear in use");
    else notice(ui::Icon::Mic, "Mic in use");
    return false;
}

void Context::record_tick(uint32_t at) {
    InputConfig in = ui.settings.input;
    bool page = input_in_view(ui);
    // Monitor: Auto hears the source only while Record or the input's effects are in view.
    bool monitoring = in.monitoring(page);
    // Freeze plan F3: an audio track selected (or one recording, or one whose Monitor is On) takes its own source, heard
    // as its Monitor says (shell/audio_monitor.h). While it records, its old take is not heard.
    const auto audio = audio_monitor_pick(project, audio_take_track, ui.track, ui.rec_armed || ui.recording, page);
    const int audio_t = audio.track;
    uint32_t quiet = 0;
    if (audio_t >= 0 && autosample_source < 0) {
        in.source = project.tracks[unsigned(audio_t)].audio.source;
        monitoring = audio.heard;
        if (ui.audio_rec_running) quiet = 1u << unsigned(audio_t);
    }
    for (unsigned t = 0; t < track_count; ++t)
        if (((quiet ^ audio_quiet_sent) >> t) & 1) host.send({Type::AudioQuiet, uint8_t(t), 0, 0, int16_t((quiet >> t) & 1)});
    audio_quiet_sent = quiet;
    // An audio track's input is heard through the track, with its effects, level, pan and sends, as its take will be.
    const int through = autosample_source < 0 ? audio_t : -1;
    if (!monitor_known || monitoring != monitor_sent || through != monitor_track_sent) {
        send({Type::Monitor, 0, 0, uint16_t(through + 1), int16_t(monitoring)});
        monitor_sent = monitoring; monitor_track_sent = through; monitor_known = true;
    }
    // Audio Recall's ring: the mix while Input Config says Resample, whatever source an audio track's input takes; the
    // source itself while the auto sampler has it (it reads the ring, so its length is not changed under it then).
    // The ring for a new length is made by the service thread.
    const bool recall_mix = ui.settings.input.source == InputSource::Resample && autosample_source < 0;
    if (recall_mix_sent != int(recall_mix)) { send({Type::RecallMix, 0, 0, 0, int16_t(recall_mix)}); recall_mix_sent = int(recall_mix); }
    if (library && autosample_source < 0) library->recall_length(stock_record() ? SamplingPrefs::recall_lengths[0] : ui.settings.sampling.recall_seconds());
    // Loops on a hardware input of their own: routed too, heard as Monitor says (the mic quiets the speaker then).
    // A loop holds its side of the ADC while it waits for or writes a take, and 250 ms on (Looper writes as late as the
    // input comes, with a fade); the one in hand on the Looper gets it before it records, unless a take runs on the
    // other side.
    const unsigned midi_needs = midi_input_needs(project); // roadmap P4 (M5): MIDI tracks' inputs too
    LoopClaim claim;
    claim.source = in.source; claim.midi = uint8_t(midi_needs & (InputRoute::need_line | InputRoute::need_mic));
    if (host.recorder().state() != State::Idle) claim.held = uint8_t(claim.held | adc_side(ui.settings.input.source));
    if (audio_take_track >= 0) claim.held = uint8_t(claim.held | adc_side(project.tracks[unsigned(audio_take_track) % track_count].audio.source));
    for (unsigned n = 0; n < loop_tracks; ++n) {
        const auto state = host.looper().view(n).state;
        if (state == Looper::State::Armed || state == Looper::State::Recording || state == Looper::State::Overdub) ui.loop_busy_at[n] = std::max<uint32_t>(at, 1);
        if (ui.loop_busy_at[n] && at - ui.loop_busy_at[n] < 250) claim.busy = uint8_t(claim.busy | 1u << n);
    }
    if (ui.page == PageId::Looper || loop_grid_held(ui)) claim.in_hand = int8_t(ui.loop % loop_tracks);
    ui.loop_claim = claim;
    const unsigned loops = loop_input_needs(project.looper, claim);
    // Monitor On: a loop whose input gave way is not heard, the ADC brings the other one under its name (Auto: the busy ones).
    const Monitor loop_heard = in.monitor == Monitor::On && loop_yields(project.looper, claim) ? Monitor::Auto : in.monitor;
    if (loop_monitor_sent != int(loop_heard)) { send({Type::LoopMonitor, 0, 0, 0, int16_t(loop_heard)}); loop_monitor_sent = int(loop_heard); }
    // The source on the ADC side a loop or MIDI track took: silent and IN USE, not the other input under its name.
    // Not while the auto sampler has the engine's source (it checks its own INPUT).
    const bool taken = autosample_source < 0 && InputRoute::adc_taken(in.source, loops | midi_needs);
    ui.adc_needs = uint8_t(loops | midi_needs);
    if (taken_sent != int(taken)) { send({Type::InputTaken, 0, 0, 0, int16_t(taken)}); taken_sent = int(taken); }
    bool loop_mic = (loops & InputRoute::need_mic) && in.monitor != Monitor::Off;
    const bool quiet_speaker = !taken && (audio_t >= 0 ? in.source == InputSource::Mic && monitoring : in.mutes_speaker(page)); // no howl
    if (input) input->want(in.source, quiet_speaker || loop_mic, loops | midi_needs);
    midi_audio_tick(*this, loops | midi_needs, in.source == InputSource::Mic);
    // The engine hears the settings as loaded from the card (and after a take, a source changed meanwhile).
    // Not while the auto sampler hears a MIDI track's INPUT there (autosample_tick()).
    if (autosample_source < 0 && host.recorder().state() == State::Idle
        && (host.record_source() != unsigned(in.source)
            || (in.source == InputSource::Track && (host.record_track() != in.track % track_count || host.record_post() != in.post))))
        send(source_command(in));
    // The take ended (or Record was left): what the pads played on the source lets go.
    if (record_key_pads && !record_keys())
        for (unsigned pad = 0; pad < 16; ++pad)
            if (record_key_held(pad)) record_key(pad, 0, false);
    if (gain_sent != in.gain) { send({Type::RecordGain, 0, 0, 0, int16_t(in.gain)}); gain_sent = in.gain; }
    // K1 on a row that reopens the audio device or the camera: set once the knob has rested half a second.
    if (ui.settings_wait_row >= 0 && at - settings_wait_at >= 500) {
        unsigned row = unsigned(ui.settings_wait_row);
        ui.settings_wait_row = -1;
        if (ui.settings.choice(row) != ui.settings_wait_value) {
            ui.settings.set_choice(row, ui.settings_wait_value);
            if (store) store->save_settings(ui.settings.text());
        }
    }
    if (settings_save_at && at >= settings_save_at) {
        const uint64_t mount_id = settings_save_mount_id;
        settings_save_at = 0;
        settings_save_mount_id = 0;
        if (store) store->save_settings(ui.settings.text(), mount_id);
    }
    // A take armed and let go before it recorded: its slot is free again.
    if (ui.rec_slot >= 0 && host.recorder().state() == State::Idle && host.recorder().frames() == 0 && at - rec_armed_at > 100) {
        drop_file(ui.rec_slot);
        ui.rec_slot = ui.rec_pad = -1;
        ui.rec_chops = 0;
    }
    render_tick(at);
}

} // namespace melodee
