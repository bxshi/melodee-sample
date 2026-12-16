// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/plugin/note_output.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/schwung_api.h"
#include <array>
#include <bitset>
#include <cstdint>
#include <memory>
#include <string>

namespace juce { class AudioPluginInstance; }

// Schwung's MIDI effects (its modules/midi_fx: arpeggiators, chord makers, ...), in a track's MIDI FX slots: a module
// loaded through its midi_fx v1 API (LoadedModule::load_midi_fx()), played as Schwung's Signal Chain plays one
// (src/modules/chain/dsp/chain_midi.c, chain_host.c). Each message through process_midi(), Move's clock and transport
// among them: Start, Continue and Stop as the play head starts and stops, the clock's 24 pulses a quarter at their
// frames while it plays; then tick() once a block, at the device's rate (Schwung's own is 44.1 kHz; here a block is
// the device's). get_bpm() and get_clock_status() answer from the same play head (module_plugin.cpp sets them).
//
// Unlike Signal Chain, All Notes Off and All Sound Off (a slot bypassed, taken out, the song stopped: the rack's
// silence()) let go, first, of each key the effect holds on that channel, so an effect that knows only note offs ends
// what it plays from them; the notes it sent are ended by the MIDI FX engine (core's NoteChain) besides. What it sends
// goes into a NoteOutput (notes and key pressure; its frame, the message's in: a tick()'s at the block's last). Clips
// are never touched: only the notes played pass through.
//
// Audio thread; nothing allocated, locked or waited on.
namespace schwung {

// The play head at a block's first frame: quarter notes from the song's top, the tempo.
struct MidiFxTransport {
    bool playing = false;
    double quarters = 0, bpm = 120;
};

// Move's clock and transport from the play head, a block at a time, as Signal Chain hands them on: the transport's
// change at the block's first frame (Continue where it stopped, else Start; Stop), then the clock's 24 pulses a quarter
// at their frames while it plays, counted from the song's top. For MidiFxPlayer, and a sound generator where the
// device plays them by it (Device::sounds_clocked). Nothing allocated.
class TransportClock {
public:
    static constexpr uint8_t pulse = 0xf8;
    // A block of `frames` at `rate`: the change to send at its first frame (Start, Continue or Stop), 0 when none.
    uint8_t begin(unsigned frames, double rate, const MidiFxTransport& now);
    // The next pulse due by frame `last` of the block (its last frame at most): true, its frame in `at`.
    bool next(long last, unsigned& at);

private:
    unsigned frames = 0;
    bool playing = false;
    bool stopped_somewhere = false; // and where: the place its last block played to (quarter notes)
    double stopped_at = 0;
    double pulses_at_start = 0; // the block's first frame, in the clock's pulses from the song's top
    double per_pulse = 0;       // frames between pulses; 0: none (stopped, no tempo)
    long long next_pulse = 0;   // the next pulse to send, counted from the song's top
    double expected = 0;        // where the next block starts if the song plays on (quarter notes)
};

class MidiFxPlayer {
public:
    MidiFxPlayer(const midi_fx_api_v1_t& api, void* instance) : api(api), instance(instance) {}

    // A block of `frames` at `rate`: the transport's change first (Continue where it stopped, else Start; Stop), what
    // it sends added to `out`. Then message() for each message in frame order, then end().
    void begin(unsigned frames, double rate, const MidiFxTransport& now, melodee::NoteOutput& out);
    // A channel message (1-3 bytes) at frame `at`, after the clock's pulses up to it. An effect with no process_midi
    // lets it past (a note or a key's pressure).
    void message(unsigned at, const uint8_t* bytes, int size);
    // The clock's pulses left in the block, then tick().
    void end();
    // A block the effect could not be called in (ModuleCalls::begin() said no): its messages kept, sent at the start
    // of the next one that runs, each as long as it came, so that no key it holds is left held. An off is kept before
    // anything else, full.
    void keep(const uint8_t* bytes, int size);

private:
    struct Message {
        std::array<uint8_t, 3> bytes {};
        uint8_t size = 0;
    };
    void pulses_to(long last);
    void send(unsigned at, const uint8_t* bytes, int size);
    void take(unsigned at, int count);

    const midi_fx_api_v1_t& api;
    void* instance;
    melodee::NoteOutput* out = nullptr;
    unsigned frames = 0;
    double rate = 0;
    TransportClock clock;
    std::array<std::bitset<128>, 16> held {}; // the keys the effect was sent and holds, by channel
    std::array<Message, melodee::NoteOutput::room> kept {};
    unsigned kept_count = 0;
    uint8_t sent[midi_fx_max_out][3] {};
    int lengths[midi_fx_max_out] {};
};

// A MIDI effect module (in its modules/midi_fx folder) as a plug-in for a MIDI FX slot, at the device's `rate`.
// Defined with the plug-in kind (module_plugin.cpp). Null: `why` says why.
std::unique_ptr<juce::AudioPluginInstance> open_midi_fx(const ModuleInfo& info, double rate, std::string& why);

} // namespace schwung
