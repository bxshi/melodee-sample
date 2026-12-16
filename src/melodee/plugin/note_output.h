// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/plugin/plugin_runner.h"
#include <algorithm>
#include <array>
#include <cstdint>

// The notes and key pressure a plug-in sent in one block (CLAP: ClapInstance::pushOut(); VST2: Vst2Instance's
// hostCallback()), in the order it sent them. Audio thread; no allocation.
namespace melodee {

class NoteOutput {
public:
    static constexpr unsigned room = 512; // what the engine host takes of one block (engine/note_fx.h)

    void clear() { count = ons = others = 0; }
    // False: left out. Full, an off still gets in, so that no note is left on: it takes the last on's place (that note
    // then never starts, and its own off does nothing), or with no on left the last pressure's.
    bool push(const RunnerNote& note) {
        const bool on = note.status == 0x90, off = note.status == 0x80;
        if (count < room) {
            notes[count++] = note;
            ons += on; others += !on && !off;
            return true;
        }
        if (!off || !(ons || others)) return false;
        unsigned n = room - 1;
        while (ons ? notes[n].status != 0x90 : notes[n].status == 0x80) --n;
        --(ons ? ons : others);
        notes[n] = note;
        return true;
    }
    // A MIDI message as the plug-in sent it, in a block of `frames`: a note on any channel, kept as on the first (the
    // slot decides the track), or a key's pressure; anything else is left out. A frame outside the block moves to its
    // nearest end.
    bool midi(int64_t at, unsigned frames, uint8_t status, uint8_t data1, uint8_t data2) {
        uint8_t kind = status & 0xf0;
        if ((kind != 0x80 && kind != 0x90 && kind != 0xa0) || data1 > 127 || !frames) return false;
        if (kind == 0x90 && !data2) kind = 0x80;
        return push({uint16_t(std::clamp<int64_t>(at, 0, frames - 1)), kind, data1, std::min<uint8_t>(data2, 127)});
    }
    // In place of what is in `midi` (a juce::MidiBuffer, which keeps time order, those of one frame as they were sent).
    template <class MidiBuffer> void replace(MidiBuffer& midi) const {
        midi.clear();
        for (const auto& note : *this) {
            const uint8_t bytes[3] {note.status, note.data1, note.data2};
            midi.addEvent(bytes, 3, note.at);
        }
    }
    const RunnerNote* begin() const { return notes.data(); }
    const RunnerNote* end() const { return notes.data() + count; }
    unsigned size() const { return count; }

private:
    std::array<RunnerNote, room> notes {};
    unsigned count = 0, ons = 0, others = 0; // of them: starts, and pressures
};

// A plug-in whose notes the rack takes in a MIDI FX slot (PluginHandle::render_notes()): those this host reads what it
// sends of (ClapInstance, Vst2Instance), and a device's own kind that says so of an instance (a Schwung MIDI effect).
struct NoteSender {
    virtual ~NoteSender() = default;
    virtual bool sendsNotes() const = 0;
};

} // namespace melodee
