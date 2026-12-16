// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/midi_fx.h"
#include <algorithm>
#include <cmath>

namespace schwung {

namespace {
constexpr uint8_t start = 0xfa, resume = 0xfb, stop = 0xfc; // Move's, as Signal Chain passes them
constexpr double pulses_a_quarter = 24;
} // namespace

uint8_t TransportClock::begin(unsigned block_frames, double rate, const MidiFxTransport& now) {
    frames = block_frames;
    uint8_t change = 0;
    const double per_quarter = now.bpm > 0 && rate > 0 ? rate * 60.0 / now.bpm : 0;
    per_pulse = now.playing ? per_quarter / pulses_a_quarter : 0;
    pulses_at_start = now.quarters * pulses_a_quarter;
    // The first pulse at or after the block's first frame (to the frame): from Start, and where the song moved to
    // (a loop's top, a place picked) rather than played on to.
    auto first_pulse = [&] { return (long long) std::ceil(pulses_at_start - (per_pulse > 0 ? 0.5 / per_pulse : 0) - 1e-9); };
    if (now.playing != playing) {
        // Continue only where it stopped (to the frame): its count of pulses goes on from there. Anywhere else (the
        // play head moved meanwhile, the effect loaded while the song plays) Start, so that its count starts there.
        // Where it stopped is where its last block played to, wherever the play head says it is now.
        const double off_by = std::abs(now.quarters - stopped_at);
        const bool there = stopped_somewhere && (per_quarter > 0 ? off_by * per_quarter < 0.5 : off_by < 1e-9);
        change = now.playing ? (there ? resume : start) : stop;
        playing = now.playing;
        if (!playing) { stopped_at = expected; stopped_somewhere = true; }
        next_pulse = first_pulse();
    } else if (playing && std::abs(now.quarters - expected) * pulses_a_quarter > 0.5) {
        next_pulse = first_pulse();
    }
    expected = per_quarter > 0 ? now.quarters + frames / per_quarter : now.quarters;
    return change;
}

bool TransportClock::next(long last, unsigned& at) {
    if (per_pulse <= 0) return false;
    const long due = std::max(0L, std::lround((double(next_pulse) - pulses_at_start) * per_pulse));
    if (due > last || due >= long(frames)) return false;
    at = unsigned(due);
    ++next_pulse;
    return true;
}

void MidiFxPlayer::begin(unsigned block_frames, double block_rate, const MidiFxTransport& now, melodee::NoteOutput& into) {
    out = &into;
    frames = block_frames;
    rate = block_rate;
    if (const uint8_t change = clock.begin(frames, rate, now)) send(0, &change, 1);
    // What came for a block it was not called in.
    for (unsigned n = 0; n < kept_count; ++n) message(0, kept[n].bytes.data(), kept[n].size);
    kept_count = 0;
}

void MidiFxPlayer::message(unsigned at, const uint8_t* bytes, int size) {
    if (!out || size < 1 || bytes[0] < 0x80 || bytes[0] >= 0xf0) return;
    at = std::min(at, frames ? frames - 1 : 0);
    pulses_to(long(at));
    const uint8_t kind = bytes[0] & 0xf0, channel = bytes[0] & 0x0f;
    const uint8_t key = size > 1 ? bytes[1] & 0x7f : 0, value = size > 2 ? bytes[2] : 0;
    if (kind == 0xb0 && (key == 120 || key == 123)) {
        // All Sound Off, All Notes Off: each key held on the channel let go of first.
        for (unsigned k = 0; k < 128; ++k)
            if (held[channel][k]) {
                const uint8_t off[3] {uint8_t(0x80 | channel), uint8_t(k), 0};
                send(at, off, 3);
            }
        held[channel].reset();
    } else if (kind == 0x90 && size > 2 && value) {
        held[channel].set(key);
    } else if (kind == 0x80 || kind == 0x90) {
        held[channel].reset(key);
    }
    send(at, bytes, std::min(size, 3));
}

void MidiFxPlayer::end() {
    if (!out || !frames) return;
    pulses_to(long(frames) - 1);
    if (api.tick) take(frames - 1, api.tick(instance, int(frames), int(std::lround(rate)), sent, lengths, midi_fx_max_out));
    out = nullptr;
}

void MidiFxPlayer::keep(const uint8_t* bytes, int size) {
    if (size < 1 || bytes[0] < 0x80 || bytes[0] >= 0xf0) return;
    Message m;
    m.size = uint8_t(std::min(size, 3));
    for (int n = 0; n < m.size; ++n) m.bytes[size_t(n)] = bytes[n];
    const auto& b = m.bytes;
    const bool off = (b[0] & 0xf0) == 0x80 || ((b[0] & 0xf0) == 0x90 && !b[2]) || ((b[0] & 0xf0) == 0xb0 && (b[1] == 120 || b[1] == 123));
    if (kept_count < kept.size()) { kept[kept_count++] = m; return; }
    if (!off) return;
    for (unsigned n = kept_count; n-- > 0;) // full: in place of the last that ends nothing
        if ((kept[n].bytes[0] & 0xf0) == 0x90 && kept[n].size > 2 && kept[n].bytes[2]) { kept[n] = m; return; }
}

// The clock's pulses due by frame `last` of the block, each at its frame.
void MidiFxPlayer::pulses_to(long last) {
    unsigned at;
    while (clock.next(last, at)) send(at, &TransportClock::pulse, 1);
}

// Through process_midi; an effect without one lets a channel message past, as Schwung's chain skips it.
void MidiFxPlayer::send(unsigned at, const uint8_t* bytes, int size) {
    if (api.process_midi) take(at, api.process_midi(instance, bytes, size, sent, lengths, midi_fx_max_out));
    else if (bytes[0] < 0xf0) out->midi(at, frames, bytes[0], size > 1 ? bytes[1] : 0, size > 2 ? bytes[2] : 0);
}

// What a call said it sent: sixteen at most, whatever it says; at `at`.
void MidiFxPlayer::take(unsigned at, int count) {
    count = std::clamp(count, 0, midi_fx_max_out);
    for (int n = 0; n < count; ++n) {
        if (lengths[n] < 1 || lengths[n] > 3) continue;
        out->midi(at, frames, sent[n][0], lengths[n] > 1 ? sent[n][1] : 0, lengths[n] > 2 ? sent[n][2] : 0);
    }
}

} // namespace schwung
