// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/midi_io.h"
#include "melodee/shell/app_profile.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/print.h"
#include "melodee/model/sampler.h"
#include "melodee/shell/context.h"
#include "melodee/shell/input_route.h"
#include "melodee/shell/midi_config_rows.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/scale_keys.h"
#include "melodee/shell/step_edit.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace melodee {
using Type = Command::Type;

namespace {
// Issue 66: whether a kit or keygroup track records controller `cc` as a Motion lane: the foot controller's (CC 4,
// a hi-hat's pedal, which SFZ drum kits' CC regions follow too), or one its pads' CC layers follow.
bool cc_layers_follow(const Track& track, unsigned cc) {
    if (cc == layer_cc_first) return true;
    for (const auto& pad : track.pads) if (pad.used() && pad.layer_play == LayerPlay::Cc && pad.layer_cc == cc) return true;
    return false;
}
int64_t ns_of(MidiIo::Clock::time_point t) {
    return int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count());
}
std::string last_text(unsigned bytes) {
    char text[16];
    std::snprintf(text, sizeof(text), "%06x", bytes);
    return text;
}
MidiPacket packet_bytes(const uint8_t* bytes, unsigned size) {
    MidiPacket p;
    p.size = std::min<unsigned>(size, unsigned(p.bytes.size()));
    std::copy(bytes, bytes + p.size, p.bytes.begin());
    return p;
}
MidiPacket packet_of(const juce::MidiMessage& m) {
    MidiPacket p;
    p.size = unsigned(std::min<int>(m.getRawDataSize(), int(p.bytes.size())));
    std::copy(m.getRawData(), m.getRawData() + p.size, p.bytes.begin());
    return p;
}
} // namespace

// --- Context: what MIDI in plays ---

bool Context::midi_key(unsigned t, int k, int velocity, bool down) {
    t %= track_count;
    if (k < 0 || k > 127) return false;
    auto& tr = project.tracks[t];
    // A kit pad under 16 Levels has the keyboard: the note is that pad, at the key played. With Scale on white keys,
    // a white key is a note of the scale and a black key nothing (shell/scale_keys.h). Kept from the press, so its
    // end finds it whatever has changed meanwhile.
    const auto& pad = tr.pads[tr.levels_pad % sampler_pads];
    const bool instrument = project.samples[pad.sample % sample_slots].instrument();
    const int root = levels_root_shift(project, tr); // a single sample: its note, key 60 + root its own pitch
    const int levels = levels_key(tr, k, instrument, root);
    if (down) {
        const bool scale = levels < 0 && ui.settings.scale_keys && scale_keys_on(project, tr);
        const int note = levels >= 0 ? levels : scale ? scale_key_note(project, k) : k;
        if (note < 0) return false; // a black key: not held, so its release does nothing
        midi_held[t].set(size_t(k));
        midi_played[t][size_t(k)] = note;
    } else if (midi_held[t].test(size_t(k))) {
        midi_held[t].reset(size_t(k));
    } else {
        return false; // never started here (or already let go)
    }
    const int played = midi_played[t][size_t(k)];
    from_midi = true;
    if (t == ui.track) { // as the pads: the arp, Seq Record, Capture's history; Step Edit and Roll write it
        if (down && played == k && tr.engine == EngineKind::Sampler) tr.last_pad = uint8_t((unsigned(k) - sampler_first_note) % sampler_pads);
        key(played, velocity, down);
        if (levels >= 0) midi_entry(*this, int(sampler_first_note + tr.levels_pad % sampler_pads), levels_key_semitones(tr, k, instrument, root), uint8_t(velocity), down);
        else midi_entry(*this, played, 0, uint8_t(velocity), down);
    } else { // a track on its own channel: played as the selected one is, and Seq Record takes it too (every track at once)
        const uint8_t selected = ui.track;
        ui.track = uint8_t(t);
        key(played, velocity, down);
        ui.track = selected;
    }
    from_midi = false;
    return true;
}

bool Context::midi_every_key(const Track& tr) const { return levels_key(tr, 60, false) >= 0; }

void Context::midi_release_all() {
    for (unsigned t = 0; t < track_count; ++t)
        for (int k = 0; k < 128; ++k)
            if (midi_held[t].test(size_t(k))) midi_key(t, k, 0, false);
}

void Context::change_midi(unsigned row, int way) {
    if (row >= PanicRow) return;
    midi_row_step(ui.settings, track(), row, way);
    if (row == TrackChannelRow || row == TrackInRow) dirty = true; // the project keeps them
    if (store) store->save_settings(ui.settings.text());
}

void Context::set_midi(unsigned row, unsigned value) {
    if (row >= PanicRow || midi_row_choice(ui.settings, track(), row) == value) return;
    midi_row_set(ui.settings, track(), row, value);
    if (row == TrackChannelRow || row == TrackInRow) dirty = true; // the project keeps them
    settings_save_at = std::max<uint32_t>(now, 1) + 1000; // pots move in many steps: the card gets the last
}

void Context::midi_learn(unsigned row) {
    if (!midi_row_learns(row)) return;
    if (midi_learning() && ui.midi_learn_row == row) { ui.midi_learn_until = 0; notice(ui::Icon::Din, "Learn off"); return; }
    ui.midi_learn_row = uint8_t(row);
    ui.midi_learn_until = std::max<uint32_t>(now + learn_ms, 1);
    notice(ui::Icon::Din, row == PresetCcRow ? "Turn knob right" : row == PlayCcRow || row == RecordCcRow || midi_row_loops(row) ? "Press button" : "Move control");
}

bool Context::midi_learning() const { return ui.midi_learn_until && now < ui.midi_learn_until && ui.page == PageId::MidiConfig; }

void Context::learned_midi(unsigned row) {
    const unsigned cc = midi_row_choice(ui.settings, track(), row);
    notice(ui::Icon::Din, "CC " + std::to_string(cc) + " learned"); // the row, its channel and the knob's mode: on the page
    if (store) store->save_settings(ui.settings.text());
}

void Context::midi_panic() {
    midi_release_all();
    send({Type::AllNotesOff, 255}); // the engines, and the notes the engine host still owes an off
    ++midi_panics;
    notice(ui::Icon::Din, "MIDI panic");
}

void Context::reset_settings() {
    const bool had_port = ui.settings.usb_port != 0;
    const bool had_boot = ui.settings.usb_host_boot;
    ui.settings.reset_factory();
    uint64_t cur_mount = 0;
    bool card_boot = false;
    bool mount_checked = !store;
    if (store) {
        ProjectStore::View v;
        store->view(v);
        cur_mount = v.mount_id;
        card_boot = v.usb_host_boot;
        mount_checked = v.mount_checked;
    }
    if (had_port) {
        ui.usb_port_user_set = true;
        ++ui.usb_role_rev;
        apply_usb_port();
    }
    if (cur_mount != 0 && (card_boot || had_boot)) {
        ui.usb_host_boot_user_cleared = true;
        ui.usb_boot_clear_mount_id = cur_mount;
        store->clear_usb_host_boot(cur_mount);
    } else if (store && !mount_checked) {
        ui.usb_host_boot_user_cleared = true;
        ui.usb_boot_clear_mount_id = 0;
    } else {
        ui.usb_host_boot_user_cleared = false;
        ui.usb_boot_clear_mount_id = 0;
    }
    if (store) store->save_settings(ui.settings.text(), cur_mount);
    input_changed(); // Input Config's source and monitor as they come
    send_click();
    send_repeat_velocity();
    send_mute_kind();
    notice(ui::Icon::Gear, "Factory settings");
}

// --- In ---

void MidiIo::receive(Context& c, const MidiPortInfo& port, const MidiPacket& packet) {
    const auto& config = c.ui.settings.midi;
    if (!packet.size || port.surface) return;
    if (controller_filter && controller_filter(port, packet)) {
        if (packet.size <= 3 && packet.bytes[0] >= 0x80 && packet.bytes[0] < 0xf0) {
            juce::MidiMessage m(packet.bytes.data(), int(packet.size));
            const unsigned ch = unsigned(m.getChannel());
            if (m.isNoteOff(true)) {
                const int key = m.getNoteNumber();
                bool had_thru = false;
                std::array<uint8_t, track_count> released {};
                claim_ledger_.take_claimed_note_off(port.address, ch, key, had_thru, released);
                (void)had_thru; // Thru release moved to pending_thru_offs_ and drained in pump()
                for (unsigned t = 0; t < track_count; ++t) {
                    if (released[t] && c.midi_held[t].test(size_t(key))) {
                        c.midi_echo = (released[t] == 2u) ? uint16_t(1u << t) : 0;
                        c.midi_key(t, key, 0, false);
                        c.midi_echo = 0;
                    }
                }
            } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
                bool had_thru = false;
                claim_ledger_.take_claimed_all_notes_off(
                    port.address, ch, had_thru, [&](unsigned t, int k, bool echoed) {
                        if (c.midi_held[t].test(size_t(k))) {
                            c.midi_echo = echoed ? uint16_t(1u << t) : 0;
                            c.midi_key(t, k, 0, false);
                            c.midi_echo = 0;
                        }
                    });
                (void)had_thru; // Only this claimed port's Thru keys are queued in pending_thru_offs_
            }
        }
        return;
    }
    // MIDI Config's port leads the selected track, the clocks, Thru and program changes; a track with a channel of its
    // own listens on its own input (Track::midi_in); Remote listens everywhere.
    const bool config_port = port_is(config.port, port.driver, port.surface);
    const bool channel_message = packet.size <= 3 && packet.bytes[0] >= 0x80 && packet.bytes[0] < 0xf0;
    uint16_t heard = 0;
    std::array<uint8_t, track_count> own {};
    for (unsigned t = 0; t < track_count; ++t) {
        own[t] = stock_controls() ? 0 : c.project.tracks[t].midi_channel; // the stock app: no track channels
        if (own[t] && track_hears(c.project.tracks[t].midi_in, port.driver, port.surface)) heard = uint16_t(heard | 1u << t);
    }
    juce::MidiMessage m(packet.bytes.data(), int(packet.size));
    // The preset knob and Learn (shell/program_in.h): heard from any port, as Remote is, and not passed on.
    const bool knob = channel_message && m.isController() &&
        (c.midi_learning() ? learnable_cc(unsigned(m.getControllerNumber()))
                           : config.remote_channel && config.preset_cc && unsigned(m.getChannel()) == config.remote_channel &&
                                 unsigned(m.getControllerNumber()) == config.preset_cc);
    const RemoteJob remote = channel_message && m.isController()
        ? remote_cc(config, unsigned(m.getChannel()), unsigned(m.getControllerNumber()), unsigned(m.getControllerValue())) : RemoteJob {};
    if (!config_port && remote.kind == RemoteJob::Kind::None && !knob &&
        !(channel_message && note_tracks(config, own, heard, c.ui.track, unsigned(m.getChannel()), false)))
        return; // not for anything here
    ins.fetch_add(1, std::memory_order_relaxed);
    c.ui.midi_in_at = c.now;
    if (channel_message && m.isController() && learn.quiet(c.now, unsigned(m.getChannel()), unsigned(m.getControllerNumber())))
        return; // the control just learned, still moving: nothing until it rests
    if (knob) { remote_knob(c, unsigned(m.getChannel()), unsigned(m.getControllerNumber()), unsigned(m.getControllerValue())); return; }
    if (remote.kind != RemoteJob::Kind::None) { do_remote(c, remote); return; }
    // Roadmap P4 (docs/MIDI_TRACKS.md M3): a channel message for a MIDI track goes out again on its own port and channel
    // (notes, pressure, bend; CCs and program changes as they came), unless it would come straight back in (the input
    // is one of its outputs and the channel is its own: the instrument wants Local Off); Thru then skips it, so nothing
    // doubles.
    uint16_t echo = 0;
    if (channel_message && !(m.isProgramChange() && program_launches(config, unsigned(m.getChannel()), config_port))) {
        uint16_t tracks = note_tracks(config, own, heard, c.ui.track, unsigned(m.getChannel()), config_port);
        for (unsigned t = 0; t < track_count; ++t) {
            const auto& tr = c.project.tracks[t];
            if (!((tracks >> t) & 1) || tr.engine != EngineKind::Midi) continue;
            bool back = dest_is(midi_track::dest_of(tr.params[midi_track::Port]), config.port, port.driver, port.surface) &&
                        m.getChannel() == tr.params[midi_track::Channel];
            if (!back) echo = uint16_t(echo | 1u << t); else echo_guarded.fetch_add(1, std::memory_order_relaxed);
        }
    }
    c.midi_echo = echo;
    if (config.thru && config_port && !echo) {
        const unsigned dest_idx = (config.port == MidiPort::Usb) ? 1u : 0u;
        const MidiDest dest = dest_idx ? MidiDest::AllUsb : MidiDest::External;
        if (thru_count < thru.size()) {
            auto& entry = thru[thru_count++];
            entry = {packet, dest, {}};
            const std::string_view addr(port.address);
            const size_t n = std::min(addr.size(), sizeof(entry.address) - 1);
            if (n > 0) std::memcpy(entry.address, addr.data(), n);
            if (channel_message) {
                const unsigned ch = unsigned(m.getChannel());
                if (m.isNoteOn()) claim_ledger_.record_thru_note_on(addr, dest_idx, ch, m.getNoteNumber());
                else if (m.isNoteOff(true)) claim_ledger_.clear_thru_note(addr, dest_idx, ch, m.getNoteNumber());
            }
        } else if (channel_message) {
            const unsigned ch = unsigned(m.getChannel());
            if (m.isNoteOff(true)) claim_ledger_.move_thru_note_to_pending(port.address, ch, m.getNoteNumber());
            else if (m.isAllNotesOff() || m.isAllSoundOff()) claim_ledger_.move_thru_channel_to_pending(port.address, ch);
        }
    }
    last_in.store((unsigned(packet.bytes[0]) << 16) | (packet.size > 1 ? unsigned(packet.bytes[1]) << 8 : 0) |
                  (packet.size > 2 ? packet.bytes[2] : 0), std::memory_order_relaxed);

    if (!channel_message && !config_port) return; // the clocks and the rest: MIDI Config's port only
    // Sync In: MIDI clock leads the transport and the tempo.
    bool clock_in = config.sync_in == MidiSync::Clock;
    if (m.isMidiClock()) {
        if (!clock_in) return;
        pulses_in.fetch_add(1, std::memory_order_relaxed);
        if (last_pulse_ns && packet.timestamp_ns - last_pulse_ns < 2000000) bunched.fetch_add(1, std::memory_order_relaxed);
        last_pulse_ns = packet.timestamp_ns;
        follower.pulse(packet.timestamp_ns);
        unsigned tempo = steady.take(follower.tempo_tenths());
        if (tempo && tempo != tempo_sent) { c.send({Type::ExtSync, 0, 0, 2, int16_t(tempo)}); tempo_sent = tempo; tempo_seen.store(tempo); }
        jitter_in.store(follower.jitter_us(), std::memory_order_relaxed);
        if (ext_running.load(std::memory_order_relaxed)) {
            // Let the sequencer through a block after the pulse arrived, at that very frame: steady, not block by block.
            const auto& clock = c.host.audio_clock();
            Command pulse {Type::ExtSync, 0, 0, 1};
            pulse.position = clock.known() ? uint32_t(clock.frame_at(int64_t(packet.timestamp_ns)) + 128) : 0;
            c.send(pulse);
        }
        return;
    }
    if (m.isSongPositionPointer()) {
        if (!clock_in) return;
        song_position = uint32_t(m.getSongPositionPointerMidiBeat()) * sixteenth_ticks; // a MIDI beat is a sixteenth
        if (!c.host.playing()) c.ui.locate = uint32_t(written_ticks(song_position, c.track().speed)); // the transport's: as the track in view reads it
        return;
    }
    if (m.isMidiStart() || m.isMidiContinue()) {
        if (!clock_in) return;
        bool from_start = m.isMidiStart();
        if (c.host.playing()) c.stop();
        ext_running.store(true, std::memory_order_relaxed);
        if (from_start) { c.ui.locate = 0; c.play(true); }
        else { c.ui.locate = uint32_t(written_ticks(song_position, c.track().speed)); c.play_continue(true); }
        return;
    }
    if (m.isMidiStop()) {
        if (!clock_in) return;
        ext_running.store(false, std::memory_order_relaxed);
        c.send({Type::ExtSync, 0, 0, 4});
        if (c.host.playing()) c.stop();
        return;
    }
    if (m.isQuarterFrame() || m.isFullFrame()) { // MTC in (phase 9b)
        mtc_in.fetch_add(1, std::memory_order_relaxed);
        if (config.sync_in != MidiSync::Mtc) return;
        if (m.isQuarterFrame()) {
            if (packet.size >= 2) follow_mtc(c, mtc.quarter(packet.bytes[1], packet.timestamp_ns));
        } else {
            int h = 0, mi = 0, s = 0, f = 0;
            juce::MidiMessage::SmpteTimecodeType type {};
            m.getFullFrameParameters(h, mi, s, f, type);
            follow_mtc(c, mtc.full(unsigned(h), unsigned(mi), unsigned(s), unsigned(f), MtcRate(int(type) & 3), packet.timestamp_ns));
        }
        return;
    }
    if (packet.size > 3 || packet.bytes[0] >= 0xf0) return;

    // Channel messages.
    int channel = m.getChannel();
    if (m.isController()) banks.control(unsigned(channel), unsigned(m.getControllerNumber()), unsigned(m.getControllerValue()));
    if (m.isProgramChange()) {
        if (echo) echo_raw(c, packet.bytes.data(), packet.size, echo, packet.timestamp_ns);
        if (config.program_change == program_plugin) { // the plug-ins of the tracks a note on its channel would play
            c.midi_program(note_tracks(config, own, heard, c.ui.track, unsigned(channel), config_port),
                           banks.place(unsigned(channel), unsigned(m.getProgramChangeNumber())));
            return;
        }
        if (!program_launches(config, unsigned(channel), config_port)) return;
        int pattern = m.getProgramChangeNumber();
        if (pattern >= int(pattern_count)) return;
        c.launch_scene(unsigned(pattern), true); // sequence n, as a pad on Sequences
        c.notice(ui::Icon::Din, "Scene " + std::to_string(pattern + 1)); // by program change
        return;
    }
    uint16_t tracks = note_tracks(config, own, heard, c.ui.track, unsigned(channel), config_port);
    if (m.isNoteOff(true)) { // a note off (or on at velocity 0) ends the note wherever it is held, even after a track change
        const int key = m.getNoteNumber();
        if (key >= 0 && key < 128) {
            claim_ledger_.clear_local_note_all_ports(key);
            for (unsigned t = 0; t < track_count; ++t) {
                if (c.midi_held[t].test(size_t(key))) c.midi_key(t, key, 0, false);
            }
        }
        return;
    }
    if (m.isNoteOn()) {
        if (!config.pad_in) return;
        for (unsigned t = 0; t < track_count; ++t) {
            if (!((tracks >> t) & 1)) continue;
            int key = note_key(c.project.tracks[t], m.getNoteNumber(), c.midi_every_key(c.project.tracks[t]));
            if (key >= 0 && c.midi_key(t, key, m.getVelocity(), true) && key < 128) {
                claim_ledger_.record_local_note_on(port.address, t, key, unsigned(channel), ((echo >> t) & 1u) != 0);
            }
        }
        return;
    }
    if (echo && (m.isPitchWheel() || (m.isController() && m.getControllerNumber() != 1) || ((m.isAftertouch() || m.isChannelPressure()) && !c.ui.settings.pressure)))
        echo_raw(c, packet.bytes.data(), packet.size, echo, packet.timestamp_ns); // what the engine does not play: on each MIDI track's port and channel
    if (m.isPitchWheel()) { // a keyboard's pitch wheel, whole, on the PLUGIN tracks, kits and keygroups it plays (a MIDI track's went out above as its BEND)
        int value = m.getPitchWheelValue() - 8192; // -8192..8191
        for (unsigned t = 0; t < track_count; ++t) {
            auto& tr = c.project.tracks[t];
            if (!((tracks >> t) & 1) || (tr.engine != EngineKind::Plugin && !tr.sampled())) continue;
            tr.bend = int8_t(std::clamp(value / 128, -64, 63)); // as the fader's card and the PITCH BEND lane show it
            c.fader_bent = uint16_t(c.fader_bent & ~(1u << t)); // the wheel springs back by itself: the fader's return gives way
            c.send({Type::Bend, uint8_t(t), 0, 0, int16_t(value)});
            if (t == c.ui.track % track_count) c.record_motion(int(motion_bend), tr.bend);
        }
        return;
    }
    if (m.isAftertouch() || m.isChannelPressure()) {
        if (!config.pad_in || !c.ui.settings.pressure) return;
        int value = m.isAftertouch() ? m.getAfterTouchValue() : m.getChannelPressureValue();
        for (unsigned t = 0; t < track_count; ++t) {
            if (!((tracks >> t) & 1)) continue;
            // On a synth, the note a held key plays (Scale on white keys moves it); a kit's pads as they were.
            const bool kit = c.project.tracks[t].engine == EngineKind::Sampler;
            auto sounding = [&](int k) { return !kit && c.midi_held[t].test(size_t(k)) ? int(c.midi_played[t][size_t(k)]) : k; };
            auto press = [&](int k) { // with Seq Record on, kept as the key's PRESSURE lane (as a pad's is)
                c.send({Type::Pressure, uint8_t(t), 0, uint16_t(sounding(k)), int16_t(value)});
                if (!kit && c.midi_held[t].test(size_t(k))) c.record_pressure(t, sounding(k), value);
            };
            if (m.isAftertouch()) {
                int key = note_key(c.project.tracks[t], m.getNoteNumber());
                if (key >= 0) press(key);
            } else {
                for (int k = 0; k < 128; ++k)
                    if (c.midi_held[t].test(size_t(k))) press(k);
            }
        }
        return;
    }
    if (m.isController()) {
        const int number = m.getControllerNumber(), value = m.getControllerValue();
        for (unsigned t = 0; t < track_count; ++t) {
            if (!((tracks >> t) & 1)) continue;
            auto& tr = c.project.tracks[t];
            if (number == 1) { // the mod wheel, as the fader's, recorded as its lane
                tr.wheel = uint8_t(value);
                c.send({Type::Wheel, uint8_t(t), 0, 0, int16_t(value * 1000 / 127)});
                if (t == c.ui.track % track_count) c.record_motion(int(motion_wheel), value);
            } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
                claim_ledger_.clear_local_track_all_ports(t);
                for (int k = 0; k < 128; ++k) if (c.midi_held[t].test(size_t(k))) c.midi_key(t, k, 0, false);
            } else if (tr.engine == EngineKind::Plugin || tr.sampled()) { // the sustain pedal and the rest, as they came
                c.send({Type::Control, uint8_t(t), 0, uint16_t(number), int16_t(value)}); // (a MIDI track's went out above)
                // Issue 66: a controller a pad's CC layers follow, kept as its lane with Seq Record on, so the take
                // plays the hi-hat's openness back.
                if (t == c.ui.track % track_count && tr.sampled() && cc_layers_follow(tr, unsigned(number)))
                    c.record_motion(motion_lane(motion_cc, unsigned(number)), value);
            }
        }
    }
}

// The preset knob's turn, or a CC while Push learns a Remote CC row: the first CC takes a track, pattern or sequence
// row; the preset row waits for learn_values of one control, to guess how it sends.
void MidiIo::remote_knob(Context& c, unsigned channel, unsigned cc, unsigned value) {
    auto& m = c.ui.settings.midi;
    if (c.midi_learning()) {
        const unsigned row = c.ui.midi_learn_row;
        if (!learn.take(c.ui.midi_learn_until, channel, cc, value, row == PresetCcRow ? learn_values : 1, c.now)) return;
        midi_row_learned(c.ui.settings, c.track(), row, cc);
        if (row == PresetCcRow) {
            m.preset_knob = guess_knob(learn.values);
            preset_last = -1;
        }
        m.remote_channel = uint8_t(channel);
        c.ui.midi_learn_until = 0;
        c.learned_midi(row);
        return;
    }
    const int steps = knob_steps(m.preset_knob, value, preset_last);
    preset_last = int(value);
    if (steps) c.remote_preset(steps);
}

// Remote: a CC on MIDI Config's Remote channel selects a track, launches a pattern on the selected track or a scene, or
// presses Play (Stop while playing) or Seq Record (issue 7: a foot pedal, the hands on the keys), or works the Looper
// (issue 151: the hands on a guitar).
void MidiIo::do_remote(Context& c, const RemoteJob& job) {
    using K = RemoteJob::Kind;
    switch (job.kind) {
    case K::Track:
        if (job.index != c.ui.track % track_count) c.select_track(job.index);
        c.notice(ui::Icon::Din, "Track " + std::to_string(job.index + 1));
        break;
    case K::Pattern:
        c.pick(c.ui.track % track_count, job.index);
        c.notice(ui::Icon::Din, "Clip " + print_pattern_name(job.index));
        break;
    case K::Scene:
        c.launch_scene(job.index);
        c.notice(ui::Icon::Din, "Scene " + print_pattern_name(job.index));
        break;
    case K::Play:
        if (c.host.playing()) c.stop();
        else c.play();
        break;
    case K::Record: c.seq_record(); break; // as the button: arm, record now, or stop recording
    case K::LoopRecord: case K::LoopPlay: case K::LoopUndo: case K::LoopNext:
        loop_pedal(c, job.kind == K::LoopRecord ? looper::Do::Primary : job.kind == K::LoopPlay ? looper::Do::Toggle : looper::Do::Undo, job.kind == K::LoopNext);
        break;
    default: break;
    }
}

// Roadmap P4 (docs/MIDI_TRACKS.md M3).
void MidiIo::echo_raw(Context& c, const uint8_t* bytes, unsigned size, uint16_t tracks, uint64_t ns) {
    if (size < 2) return;
    unsigned type = bytes[0] & 0xf0, a = bytes[1], b = size > 2 ? bytes[2] : 0;
    for (unsigned t = 0; t < track_count; ++t) {
        if (!((tracks >> t) & 1)) continue;
        auto& tr = c.project.tracks[t];
        if (type == 0xb0) { // a CC: the slot that sends it turns, else it goes on as it came
            int slot = -1;
            for (int k = 0; k < midi_track::slots && slot < 0; ++k) {
                int address = tr.params[size_t(midi_track::slot_address(k))];
                if (midi_track::slot_kind(address) == midi_track::SlotKind::Cc && midi_track::slot_number(address) == int(a)) slot = k;
            }
            if (slot >= 0) {
                int id = midi_track::slot_value(slot);
                c.set_param(t, id, int(b));
                if (t == c.ui.track) c.record_motion(id, int(b));
                echoed.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
        }
        if (type == 0xe0) { // the bend: BEND, -64..63 from its 14 bits
            int value = int((a | b << 7) >> 7) - 64;
            c.set_param(t, midi_track::Bend, value);
            if (t == c.ui.track) c.record_motion(midi_track::Bend, value);
            echoed.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        Command e {Type::MidiEcho, uint8_t(t), 0, uint16_t(type), int16_t(b)};
        e.position = a;
        c.host.send_at(e, ns);
        echoed.fetch_add(1, std::memory_order_relaxed);
    }
}

// --- MTC in ---

void MidiIo::send_mtc(Context& c, uint16_t what, const MtcReader::Event& e) {
    Command cmd {Type::MtcIn, 0, 0, what};
    cmd.position = uint32_t(c.host.audio_clock().heard_frame(int64_t(e.ns))); // the master was at e.seconds when this was heard
    cmd.micros = uint32_t(std::clamp(e.seconds, 0.0, 4000.0) * 1e6);
    c.send(cmd);
}

void MidiIo::follow_mtc(Context& c, const MtcReader::Event& e) {
    using K = MtcReader::Event::Kind;
    mtc_state.store(mtc.running() ? 2 : mtc.settling() ? 1 : 0, std::memory_order_relaxed);
    switch (e.kind) {
    case K::None: break;
    case K::Cue: { // the master located while stopped: the playhead there, as Play would start it
        if (c.host.playing()) break;
        double ticks = e.seconds * c.project.tempo_of(c.ui.lead_pattern) / 10.0 / 60.0 * ticks_per_quarter;
        if (c.ui.page == PageId::Song) {
            const auto& song = c.project.song;
            auto bar = unsigned(ticks / c.project.bar_ticks());
            if (song.looping() && bar >= song.loop_end) bar = song.loop_start + (bar - song.loop_start) % (song.loop_end - song.loop_start);
            c.ui.song_cursor = uint16_t(std::min(bar, 65535u));
        } else {
            c.ui.locate = uint32_t(written_ticks(uint64_t(ticks), c.track().speed) % std::max<uint32_t>(c.pattern().length, 1));
        }
        break;
    }
    case K::Start:
    case K::Jump:
        if (mtc_held) break; // stopped here: not until the master stops and starts again
        if (!c.host.playing() && !mtc_playing) c.play(true); // no count-in; the song on Song, else the patterns
        if (!mtc_playing) mtc_taken = false;
        mtc_playing = true;
        send_mtc(c, 1, e);
        break;
    case K::Time:
        if (mtc_playing) send_mtc(c, 2, e);
        break;
    case K::Stop:
        if (mtc_playing && c.host.playing()) c.stop();
        mtc_playing = mtc_taken = mtc_held = false;
        break;
    }
    mtc_leads.store(mtc_playing && !mtc_held, std::memory_order_relaxed);
    mtc_rate.store(mtc.rate() == MtcRate::Fps24 ? 24 : mtc.rate() == MtcRate::Fps25 ? 25 : mtc.rate() == MtcRate::Fps30 ? 30 : 2997,
                   std::memory_order_relaxed);
    mtc_code.store(mtc.frame(), std::memory_order_relaxed);
    mtc_jumps.store(mtc.jumps(), std::memory_order_relaxed);
}

void MidiIo::lost(Context& c) {
    claim_ledger_.move_all_thru_to_pending();
    claim_ledger_.clear_active();
    c.midi_release_all();
    if (ext_running.exchange(false)) c.send({Type::ExtSync, 0, 0, 4});
    follower.reset(); steady.reset();
}

// --- Out ---

void MidiIo::configure(Context& c, bool force) {
    const auto& config = c.ui.settings.midi;
    bool changed = force || !configured || config != config_sent;
    if (changed) {
        if (config.cv_out && !config_sent.cv_out) cv_blocked = false; // turned on again: try the line again
        bool cv = config.cv_out && !cv_blocked;
        c.send({Type::MidiSync, 0, 0, 0, int16_t(config.sync_out == MidiSync::Clock)});
        c.send({Type::MidiSync, 0, 0, 1, int16_t(config.sync_out == MidiSync::Mtc)});
        c.send({Type::MidiSync, 0, 0, 3, int16_t(config.cv_ppqn())});
        c.send({Type::MidiSync, 0, 0, 2, int16_t(cv)});
        bool follow = config.sync_in == MidiSync::Clock;
        if (!configured || follow != (config_sent.sync_in == MidiSync::Clock)) {
            c.send({Type::ExtSync, 0, 0, 0, int16_t(follow)});
            if (!follow) { ext_running.store(false); tempo_sent = 0; tempo_seen.store(0); follower.reset(); steady.reset(); }
        }
        if (config.sync_in != MidiSync::Mtc && configured && config_sent.sync_in == MidiSync::Mtc) { // MTC no longer leads
            mtc.reset();
            if (mtc_playing) c.send({Type::MtcIn, 0, 0, 0}); // what plays carries on by itself
            mtc_playing = mtc_taken = mtc_held = false;
            mtc_leads.store(false); mtc_state.store(0);
        }
        config_sent = config;
    }
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& track = c.project.tracks[t];
        auto channel = uint8_t(out_channel_of(config, track));
        auto mode = uint8_t(config.pad_out);
        if (configured && !force && channel == channel_sent[t] && mode == mode_sent[t]) continue;
        c.send({Type::MidiTrack, uint8_t(t), 0, channel, int16_t(mode)});
        channel_sent[t] = channel; mode_sent[t] = mode;
    }
    configured = true;
}

bool MidiIo::send_all(Context& c, MidiOutput& out, const MidiPacket& packet, MidiDest dest, int track) {
    const auto& config = c.ui.settings.midi;
    bool sent = false;
    if (dest == MidiDest::UsbDevice && track >= 0 && track < int(track_count)) { // roadmap P4 (M4): the device by its name
        const char* name = c.project.tracks[size_t(track)].midi.device;
        for (const auto& port : out.ports())
            if (port.output && !port.surface && name[0] && port.name == name) sent |= out.send(port.address, packet);
        uint32_t bit = 1u << track, was = offline_tracks.load(std::memory_order_relaxed);
        offline_tracks.store(sent ? was & ~bit : was | bit, std::memory_order_relaxed);
        if (!sent) dest = MidiDest::AllUsb; // not there: every USB output until it comes back (Kerem)
    }
    if (!sent)
        for (const auto& port : out.ports())
            if (port.output && dest_is(dest, config.port, port.driver, port.surface)) sent |= out.send(port.address, packet);
    if (!sent) return false;
    outs.fetch_add(1, std::memory_order_relaxed); c.ui.midi_out_at = c.now;
    if (dest == MidiDest::Config) return true;
    track_outs.fetch_add(1, std::memory_order_relaxed);
    last_out.store((unsigned(packet.bytes[0]) << 16) | (packet.size > 1 ? unsigned(packet.bytes[1]) << 8 : 0) |
                   (packet.size > 2 ? packet.bytes[2] : 0), std::memory_order_relaxed);
    last_dest.store(unsigned(dest), std::memory_order_relaxed);
    return true;
}

void MidiIo::panic(Context& c, MidiOutput& out) {
    claim_ledger_.clear();
    // Notes waiting for their frame would start again after it: they go; their offs, the clocks and the rest stay.
    pending.keep_if([](const MidiOutEvent& e) { return e.kind != MidiOutEvent::Kind::NoteOn; });
    for (const auto& port : out.ports()) {
        if (!port.output || port.surface) continue;
        for (int ch = 1; ch <= 16; ++ch) {
            out.send(port.address, packet_of(juce::MidiMessage::allSoundOff(ch)));
            out.send(port.address, packet_of(juce::MidiMessage::allNotesOff(ch)));
            out.send(port.address, packet_of(juce::MidiMessage::pitchWheel(ch, 8192)));
        }
    }
    c.ui.midi_out_at = c.now;
    panics.fetch_add(1, std::memory_order_relaxed);
}

void MidiIo::deliver(Context& c, MidiOutput& out, const MidiOutEvent& e) {
    using K = MidiOutEvent::Kind;
    auto track_send = [&](const juce::MidiMessage& m) { // a MIDI track's message on its own port
        bool sent = send_all(c, out, packet_of(m), e.dest, e.track < track_count ? int(e.track) : -1);
        if (sent && e.track < track_count) c.ui.track_out_at[e.track] = c.now;
        return sent;
    };
    switch (e.kind) {
    // Roadmap P4 (docs/MIDI_TRACKS.md M2): a slot's 14-bit CC, NRPN, bend and pressure.
    case K::Cc14:
        track_send(juce::MidiMessage::controllerEvent(e.channel, e.a, int(e.value >> 7) & 127));
        track_send(juce::MidiMessage::controllerEvent(e.channel, e.a + 32, int(e.value) & 127));
        break;
    case K::Nrpn: {
        unsigned number = e.value >> 14, data = e.value & 0x3fff;
        track_send(juce::MidiMessage::controllerEvent(e.channel, 99, int(number >> 7) & 127));
        track_send(juce::MidiMessage::controllerEvent(e.channel, 98, int(number) & 127));
        track_send(juce::MidiMessage::controllerEvent(e.channel, 6, int(data >> 7) & 127));
        track_send(juce::MidiMessage::controllerEvent(e.channel, 38, int(data) & 127));
        break;
    }
    case K::PitchBend: track_send(juce::MidiMessage::pitchWheel(e.channel, int(e.value & 0x3fff))); break;
    case K::ChannelPressure: track_send(juce::MidiMessage::channelPressureChange(e.channel, e.b)); break;
    case K::PolyPressure: track_send(juce::MidiMessage::aftertouchChange(e.channel, e.a, e.b)); break;
    case K::NoteOn:
        if (send_all(c, out, packet_of(juce::MidiMessage::noteOn(e.channel, e.a, juce::uint8(e.b))), e.dest, e.track < track_count ? int(e.track) : -1) && e.track < track_count) {
            c.ui.track_out_at[e.track] = c.now;
            auto& sent = c.ui.sent_notes[c.ui.sent_next++ % c.ui.sent_notes.size()]; // midi-track A: kept for the picture
            sent = {e.track, e.a, e.b, c.now ? c.now : 1, 0};
            c.ui.sent_next %= uint8_t(c.ui.sent_notes.size());
        }
        break;
    case K::NoteOff:
        send_all(c, out, packet_of(juce::MidiMessage::noteOff(e.channel, e.a)), e.dest, e.track < track_count ? int(e.track) : -1);
        if (e.track < track_count) // the newest of its notes still held lets go
            for (unsigned n = 1; n <= c.ui.sent_notes.size(); ++n) {
                auto& sent = c.ui.sent_notes[(c.ui.sent_next + c.ui.sent_notes.size() - n) % c.ui.sent_notes.size()];
                if (sent.track == e.track && sent.key == e.a && !sent.until) { sent.until = c.now ? c.now : 1; break; }
            }
        break;
    case K::Control: // a MIDI track's CC or bank select (Stage)
        track_send(juce::MidiMessage::controllerEvent(e.channel, e.a, e.b));
        break;
    case K::Program:
        track_send(juce::MidiMessage::programChange(e.channel, e.a));
        break;
    case K::Clock: send_all(c, out, packet_of(juce::MidiMessage::midiClock())); break;
    case K::Start: send_all(c, out, packet_of(juce::MidiMessage::midiStart())); break;
    case K::Stop: send_all(c, out, packet_of(juce::MidiMessage::midiStop())); break;
    case K::Continue:
        send_all(c, out, packet_of(juce::MidiMessage::songPositionPointer(int(e.value))));
        send_all(c, out, packet_of(juce::MidiMessage::midiContinue()));
        break;
    case K::MtcQuarter: send_all(c, out, packet_of(juce::MidiMessage::quarterFrame(e.a, e.b))); break;
    case K::MtcFull: {
        unsigned f = e.value % 25, s = e.value / 25 % 60, m = e.value / 1500 % 60, h = e.value / 90000 % 24;
        send_all(c, out, packet_of(juce::MidiMessage::fullFrame(int(h), int(m), int(s), int(f), juce::MidiMessage::fps25)));
        break;
    }
    case K::CvHigh:
    case K::CvLow:
        if (cv_blocked || (e.kind == K::CvLow && !cv_taken)) break; // the line is only ever taken by a pulse (opt-in)
        if (!out.sync(e.kind == K::CvHigh)) { // the kernel or another program holds SYNC OUT
            cv_blocked = true; cv_ok.store(false);
            c.notice(ui::Icon::Jack, "Sync out busy");
            c.send({Type::MidiSync, 0, 0, 2, 0});
            break;
        }
        cv_ok.store(true); cv_taken = true;
        if (e.kind == K::CvHigh) cv_pulses.fetch_add(1, std::memory_order_relaxed);
        break;
    }
}

void MidiIo::pump(Context& c, MidiOutput& out, Clock::time_point now) {
    configure(c);
    if (c.ui.settings.midi.sync_in == MidiSync::Mtc) {
        follow_mtc(c, mtc.idle(uint64_t(ns_of(now)))); // the quarter frames stopped: Stop
        // Stopped here (Stop, the song's end, Play elsewhere) while the master runs on: wait for it to stop.
        if (mtc_playing && c.host.mtc_following()) mtc_taken = true;
        else if (mtc_playing && mtc_taken && !c.host.mtc_following()) {
            mtc_playing = mtc_taken = false; mtc_held = mtc.running() || mtc.settling();
            mtc_leads.store(false, std::memory_order_relaxed);
        }
    }
    for (unsigned n = 0; n < thru_count; ++n) {
        const bool sent = send_all(c, out, thru[n].packet, thru[n].dest);
        if (thru[n].packet.size <= 3 && thru[n].packet.bytes[0] >= 0x80 && thru[n].packet.bytes[0] < 0xf0) {
            juce::MidiMessage m(thru[n].packet.bytes.data(), int(thru[n].packet.size));
            const unsigned dest_idx = (thru[n].dest == MidiDest::AllUsb) ? 1u : 0u;
            const unsigned ch = unsigned(m.getChannel());
            if (sent && m.isNoteOn()) {
                claim_ledger_.clear_pending_thru_off(dest_idx, ch, m.getNoteNumber());
                claim_ledger_.record_thru_note_on(thru[n].address, dest_idx, ch, m.getNoteNumber());
            } else if (!sent && m.isNoteOff(true)) {
                claim_ledger_.queue_pending_thru_off(dest_idx, ch, m.getNoteNumber());
            } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
                if (sent) claim_ledger_.clear_thru_channel(thru[n].address, dest_idx, ch);
                else claim_ledger_.move_thru_channel_to_pending(thru[n].address, ch);
            }
        }
    }
    thru_count = 0;
    claim_ledger_.drain_pending_thru_offs([&](unsigned d, unsigned ch_1based, int k) {
        const uint8_t msg[3] {uint8_t(0x80u | ((ch_1based - 1u) & 0x0fu)), uint8_t(k & 0x7f), 0};
        const MidiDest dest = (d & 1u) ? MidiDest::AllUsb : MidiDest::External;
        return send_all(c, out, packet_bytes(msg, 3), dest);
    });
    for (const auto& p : c.programs_out) { // Send program change (shell/program_in.h): Bank Select MSB, LSB, the program
        const auto b = program_bytes(p.channel, p.place);
        send_all(c, out, packet_bytes(b.data(), 3));
        send_all(c, out, packet_bytes(b.data() + 3, 3));
        send_all(c, out, packet_bytes(b.data() + 6, 2));
    }
    c.programs_out.clear();
    if (panics_done != c.midi_panics) { panics_done = c.midi_panics; panic(c, out); }
    { // the outputs there now, for Edit's DEVICE picture (a handful of ports: cheap every pass); USB devices by name (M4)
        uint32_t bits = 0, devices = 0;
        for (const auto& port : out.ports()) {
            if (!port.output || port.surface) continue;
            if (port.driver == "SerialMIDI") bits |= 1;
            else if (port.driver == "MIDI Gadget") bits |= 2;
            else {
                if (devices < c.ui.usb_devices.size()) std::snprintf(c.ui.usb_devices[devices].data(), 32, "%s", port.name.c_str());
                ++devices;
            }
        }
        c.ui.usb_device_count = uint8_t(std::min<size_t>(devices, c.ui.usb_devices.size()));
        c.ui.midi_outputs = bits | std::min(devices, 255u) << 8;
    }
    // Roadmap P4 (docs/MIDI_TRACKS.md M4): SysEx in pieces on the track's port, paced on the jacks (31,250 baud: 320 us a
    // byte); while it goes out every other message waits behind it, so none lands inside it.
    if (!sysex.active && !c.sysex_queue.empty()) {
        sysex.track = c.sysex_queue.front().track;
        sysex.bytes = std::move(c.sysex_queue.front().bytes);
        c.sysex_queue.erase(c.sysex_queue.begin());
        sysex.at = 0; sysex.next_ns = 0; sysex.active = true;
        if (c.host.playing()) c.notice(ui::Icon::Din, "SysEx \xc2\xb7 notes wait"); // the notes wait behind it
    }
    if (sysex.active) {
        int64_t at_ns = ns_of(now);
        const auto& tr = c.project.tracks[sysex.track % track_count];
        MidiDest dest = midi_track::dest_of(tr.params[midi_track::Port]);
        bool din = dest == MidiDest::External;
        if (at_ns >= sysex.next_ns) {
            MidiPacket piece;
            piece.size = unsigned(std::min<size_t>(piece.bytes.size(), sysex.bytes.size() - sysex.at));
            std::copy(sysex.bytes.begin() + long(sysex.at), sysex.bytes.begin() + long(sysex.at + piece.size), piece.bytes.begin());
            send_all(c, out, piece, dest, int(sysex.track));
            sysex.at += piece.size;
            sysex.next_ns = at_ns + int64_t(piece.size) * (din ? 320000 : 20000);
            sysex_bytes.fetch_add(piece.size, std::memory_order_relaxed);
        }
        c.ui.sysex_percent[sysex.track % track_count] = uint8_t(std::max<size_t>(1, sysex.at * 100 / std::max<size_t>(sysex.bytes.size(), 1)));
        if (sysex.at >= sysex.bytes.size()) {
            sysex.active = false; sysex.bytes.clear();
            c.ui.sysex_percent[sysex.track % track_count] = 0;
            sysex_sent.fetch_add(1, std::memory_order_relaxed);
        } else {
            out.wake_at(Clock::time_point(std::chrono::nanoseconds(sysex.next_ns)));
        }
    }
    const auto& clock = c.host.audio_clock();
    int64_t now_ns = ns_of(now);
    MidiOutEvent e;
    while (c.host.take_midi(e)) {
        // Played by hand: at once (from when it was played, plus a positive DELAY); the rest when its frame is heard.
        int64_t due = !clock.known() ? now_ns : e.live ? clock.rendered_at(e.frame) : clock.heard_at(e.frame);
        if (e.live && (e.kind == MidiOutEvent::Kind::NoteOn || e.kind == MidiOutEvent::Kind::NoteOff))
            superseded.fetch_add(pending.supersede(e, due), std::memory_order_relaxed);
        if (pending.full()) { deliver(c, out, e); continue; } // no room to wait: now
        pending.add(e, due);
    }
    // Due within a fifth of a millisecond: now (the next wake-up would be later than that); none while SysEx goes out.
    unsigned sent = 0;
    while (!sysex.active && sent < pending.size() && pending[sent].due <= now_ns + 200000) {
        // How late this thread sends against when the frame is heard, or played by hand against when it was played
        // (USB or the UART add their own after).
        int64_t late = std::max<int64_t>(0, now_ns - pending[sent].due);
        if (pending[sent].event.live) {
            hand_sum += late; ++hand_count; hand_max = std::max(hand_max, late);
            if (pending[sent].event.made_ns) { // played to emitted (the audio thread taking it), emitted to sent (this thread)
                hand_made_sum += std::max<int64_t>(0, pending[sent].event.made_ns - pending[sent].due);
                hand_woke_sum += std::max<int64_t>(0, now_ns - pending[sent].event.made_ns);
            }
            if (pending[sent].event.kind == MidiOutEvent::Kind::NoteOn && c.input) c.input->note_sent(ns_of(Clock::now())); // the loop probe
        }
        else { late_sum += late; ++late_count; late_max = std::max(late_max, late); }
        deliver(c, out, pending[sent++].event);
    }
    if (late_count >= 200) { // kept per 200 messages for `status`
        late_avg_us.store(unsigned(late_sum / late_count / 1000)); late_max_us.store(unsigned(late_max / 1000));
        late_sum = late_max = 0; late_count = 0;
    }
    if (hand_count >= 20) { // per 20 played by hand
        hand_avg_us.store(unsigned(hand_sum / hand_count / 1000)); hand_max_us.store(unsigned(hand_max / 1000));
        hand_made_us.store(unsigned(hand_made_sum / hand_count / 1000)); hand_woke_us.store(unsigned(hand_woke_sum / hand_count / 1000));
        hand_sum = hand_max = hand_made_sum = hand_woke_sum = 0; hand_count = 0;
    }
    pending.drop_front(sent);
    // While SysEx goes out nothing waiting is sent, so a message already due would wake this thread again at once,
    // and again, for as long as the SysEx takes. The SysEx's own wake (its next piece) comes back here, and the
    // pass that sends its last piece sends what waits behind it.
    if (pending.size() && !sysex.active) out.wake_at(Clock::time_point(std::chrono::nanoseconds(pending[0].due)));
}

std::string MidiIo::summary(const EngineHost& host) const {
    char last[16];
    std::snprintf(last, sizeof(last), "%06x", last_in.load());
    // MTC in: 0 idle, 1 settling, 2 running; the rate (2997 drop-frame); the last code read whole; jumps; leading;
    // how far the song is behind the master (filtered) and the pace trim; places (Start, jumps, catch-ups); where the
    // sequencer is (ticks since Play, the song's bar).
    unsigned minutes = 0, seconds = 0, frames = 0, rate = mtc_rate.load();
    mtc_code_of(mtc_code.load(), rate == 24 ? MtcRate::Fps24 : rate == 25 ? MtcRate::Fps25 : rate == 30 ? MtcRate::Fps30 : MtcRate::Fps2997Drop,
                minutes, seconds, frames);
    char code[16];
    std::snprintf(code, sizeof(code), "%02u:%02u:%02u", minutes, seconds, frames);
    std::string mtc_summary = " melodee_mtc=" + std::to_string(mtc_state.load()) + " melodee_mtc_rate=" + std::to_string(rate) +
                              " melodee_mtc_code=" + code + " melodee_mtc_jumps=" + std::to_string(mtc_jumps.load()) +
                              " melodee_mtc_leads=" + std::to_string(int(mtc_leads.load())) + " melodee_mtc_error_us=" +
                              std::to_string(host.mtc_error_us()) + " melodee_mtc_trim_ppm=" + std::to_string(host.mtc_trim_ppm()) +
                              " melodee_mtc_places=" + std::to_string(host.mtc_places()) + " melodee_ticks=" +
                              std::to_string(host.ticks()) + " melodee_song_bar=" + std::to_string(host.song_bar());
    // Roadmap P4 (docs/MIDI_TRACKS.md M2-M4): MIDI tracks' slot messages sent / thinned, MIDI in echoed / held back by the
    // loop guard, tracks whose USB device is missing (a bit each), SysEx files sent and their bytes.
    std::string tracks = " melodee_midi_slots=" + std::to_string(host.slots_sent()) + "/" + std::to_string(host.slots_thinned()) +
                         " melodee_midi_echo=" + std::to_string(echoed.load()) + "/" + std::to_string(echo_guarded.load()) +
                         " melodee_midi_offline=" + std::to_string(offline_tracks.load()) + " melodee_sysex=" +
                         std::to_string(sysex_sent.load()) + "/" + std::to_string(sysex_bytes.load());
    return tracks + " melodee_midi_in=" + std::to_string(ins.load()) + " melodee_midi_out=" + std::to_string(outs.load()) +
           " melodee_midi_last=" + last + " melodee_clock_in=" + std::to_string(pulses_in.load()) +
           " melodee_clock_jitter_us=" + std::to_string(jitter_in.load()) + " melodee_clock_bunched=" + std::to_string(bunched.load()) + " melodee_ext=" + std::to_string(int(ext_running.load())) + " melodee_ext_tempo=" + std::to_string(tempo_seen.load()) +
           " melodee_cv_pulses=" + std::to_string(cv_pulses.load()) + " melodee_cv_ok=" + std::to_string(int(cv_ok.load())) +
           " melodee_mtc_in=" + std::to_string(mtc_in.load()) + mtc_summary + " melodee_midi_track_out=" + std::to_string(track_outs.load()) +
           " melodee_midi_last_out=" + last_text(last_out.load()) + " melodee_midi_last_dest=" + std::to_string(last_dest.load()) +
           " melodee_midi_panics=" + std::to_string(panics.load()) + " melodee_midi_hand_us=" + std::to_string(hand_avg_us.load()) + "/" +
           std::to_string(hand_max_us.load()) + " melodee_midi_hand_split_us=" + std::to_string(hand_made_us.load()) + "/" +
           std::to_string(hand_woke_us.load()) + " melodee_midi_superseded=" + std::to_string(superseded.load()) +
           " melodee_midi_late_us=" + std::to_string(late_avg_us.load()) + "/" +
           std::to_string(late_max_us.load());
}

} // namespace melodee
