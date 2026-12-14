// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The plug-in rack (plugin/plugin_rack.h) with a plug-in in a MIDI FX slot, as the engine host runs it: the fixtures'
// Test Notes (tests/clap_fixture.cpp, tests/vst2_fixture.cpp), and one of a format whose notes are not taken. A MIDI
// track plays, and what goes out as MIDI is what came out of the slot. Built and run by tests/test_plugin_hosts.py on
// aarch64 Linux, with Melodee's objects: plugin_rack Test.clap MPC_FOLDER OTHER, the folder one with the VST2 fixture.
#include "melodee/engine/dsp.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/plugin_rack.h"

#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

using namespace melodee;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

namespace {
// A plug-in of a device's own kind, for any file named .other: it is never run in a slot.
struct Other final : juce::AudioPluginInstance {
    static inline std::atomic<unsigned> blocks {0};
    static bool describe(const std::string& path, PluginFile& out) {
        if (path.size() < 6 || path.compare(path.size() - 6, 6, ".other") != 0) return false;
        out.path = out.library = path;
        out.name = "Other";
        out.instrument = 0;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<Other>(); }
    const juce::String getName() const override { return "Other"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.name = getName(); }
    void prepareToPlay(double, int) override { setLatencySamples(64); }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override { ++blocks; buffer.clear(); midi.clear(); }
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}
};

using Note = std::tuple<bool, int>; // start or end, key
using Notes = std::vector<Note>;

// A MIDI track with the plug-in at `path` in its first MIDI FX slot, and the rack that opens it.
struct Slot {
    std::unique_ptr<Project> project = std::make_unique<Project>();
    std::unique_ptr<PatternBank> bank = std::make_unique<PatternBank>();
    std::unique_ptr<EngineHost> host = std::make_unique<EngineHost>();
    std::unique_ptr<PluginRack> rack = std::make_unique<PluginRack>(*host, "test-");
    std::vector<int32_t> out = std::vector<int32_t>(EngineHost::block * 2);

    // `answers`: the plug-in plays in the slot (no: it will not start, or its notes are not taken).
    Slot(const std::string& path, int32_t id, bool answers = true) {
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", path.c_str());
        project->plugins[0].id = id;
        load_sound(project->tracks[0], EngineKind::Midi, 0);
        project->tracks[0].note_fx.slots[0] = new_note_fx(NoteFxKind::Plugin);
        host->load(*project, *bank);
        open(answers);
    }
    ~Slot() { rack.reset(); } // before the host it offers to
    void open(bool answers = true) {
        const unsigned before = rack->changes();
        rack->sync(*project);
        for (int n = 0; n < 3000 && rack->status(0) == PluginStatus::Loading; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(rack->status(0) == PluginStatus::Ready);
        // Ready comes just before the rack offers it to the engine host. The rack counts a change in sync() and one after
        // the offer; from the next block on it plays, which its own note (key 100) says.
        for (int n = 0; n < 3000 && rack->changes() - before < 2; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        bool heard = !answers;
        for (int n = 0; n < 100 && !heard; ++n)
            for (const auto& note : run(1)) heard = heard || std::get<1>(note) == 100;
        CHECK(heard);
    }
    Notes run(unsigned blocks) {
        Notes notes;
        for (; blocks > 0; --blocks) {
            host->render(out.data(), EngineHost::block, 1.0f);
            MidiOutEvent m;
            while (host->take_midi(m))
                if (m.kind == MidiOutEvent::Kind::NoteOn || m.kind == MidiOutEvent::Kind::NoteOff) notes.emplace_back(m.kind == MidiOutEvent::Kind::NoteOn, m.a);
        }
        return notes;
    }
    void on(int key) { host->send({Command::Type::NoteOn, 0, 0, uint16_t(key), 100}); }
    void off(int key) { host->send({Command::Type::NoteOff, 0, 0, uint16_t(key), 0}); }
    void control(int number) { host->send({Command::Type::Control, 0, 0, uint16_t(number), 1}); }
    void bypass(bool on) { host->send({Command::Type::NoteFx, 0, note_fx_bypass, 0, int16_t(on)}); }
};

// Without the note Test Notes plays of itself (key 100), and the one that answers All Notes Off (key 101).
Notes answers(Notes notes) {
    notes.erase(std::remove_if(notes.begin(), notes.end(), [](const Note& n) { return std::get<1>(n) >= 100; }), notes.end());
    return notes;
}
unsigned own(const Notes& notes) { return unsigned(std::count(notes.begin(), notes.end(), Note(true, 100))); }

void plays(const std::string& path, int32_t id) {
    Slot s(path, id);
    s.on(60);
    CHECK((answers(s.run(3)) == Notes {{true, 67}}));
    s.off(60);
    CHECK((answers(s.run(3)) == Notes {{false, 67}}));
    // Never asleep (plugin/idle_gate.h would stop it after half a second of silence): four seconds with nothing in.
    s.run(1500);
    CHECK(own(s.run(20)) == 2);
    // Bypassed with a note held: the note ends and the plug-in is silenced. That reaches it when it runs again, before
    // the notes of that block.
    s.on(62);
    CHECK((answers(s.run(2)) == Notes {{true, 69}}));
    s.bypass(true);
    CHECK((answers(s.run(2)) == Notes {{false, 69}}));
    s.off(62);
    CHECK(s.run(20).empty());
    s.bypass(false);
    s.on(64);
    auto notes = s.run(1);
    const auto silenced = std::find(notes.begin(), notes.end(), Note(true, 101)), note = std::find(notes.begin(), notes.end(), Note(true, 71));
    CHECK(silenced != notes.end() && note != notes.end() && silenced < note);
    s.off(64);
    s.run(2);
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: plugin_rack Test.clap MPC_FOLDER OTHER\n"); return 2; }
    const std::string clap = argv[1], folder = argv[2], other = argv[3];
    const int32_t id = clap_id_hash("org.melodee.test.notes");
    register_plugin_kind({"OTHER", &Other::describe, &Other::open, nullptr, nullptr});
    dsp::device_rate = 48000;
    // Set here, once: a rack's thread may read the environment as long as it lives. The CLAP one will not start while
    // the file `kept_out` is there.
    const std::string kept_out = clap + ".kept-out";
    std::filesystem::remove(kept_out);
    setenv("FIXTURE_NOTES", "1", 1);
    setenv("FIXTURE_NO_START", kept_out.c_str(), 1);

    plays(clap, id);
    plays(folder, 0);

    { // An MPC plug-in runs at 44.1 kHz with a rate converter, but at the device's rate in a MIDI FX slot. CC 22: its rate.
        CHECK(describe_plugin(folder).fixed_rate == 44100);
        Slot s(folder, 0);
        s.control(22);
        CHECK((answers(s.run(1)) == Notes {{true, 48}}));
        // Its place in the project now a bus's effects: opened again for that, so the slot the engine host still has lets
        // the notes through. Then back.
        auto& slot = s.project->tracks[0].note_fx.slots[0];
        s.project->buses[0].fx.slots[0] = {plugin_effect_kind, false, {0, 0, 0, 0, 0, 0}};
        slot = {};
        s.open(false);
        s.run(2);
        s.on(50);
        CHECK((s.run(2) == Notes {{true, 50}}));
        s.off(50);
        s.project->buses[0].fx.slots[0] = {};
        slot = new_note_fx(NoteFxKind::Plugin);
        s.open();
        s.run(2);
        s.control(22);
        CHECK((answers(s.run(1)) == Notes {{true, 48}}));
    }

    { // a format whose notes are not taken (-1): they go past it, and it is not run
        Slot s(other, 0, false);
        s.on(60);
        CHECK((s.run(3) == Notes {{true, 60}}));
        s.off(60);
        CHECK((s.run(3) == Notes {{false, 60}}) && Other::blocks == 0);
    }
    { // one that will not start: the same
        std::ofstream(kept_out).put('\n');
        Slot s(clap, id, false);
        s.on(60);
        s.control(1);
        CHECK((s.run(3) == Notes {{true, 60}}));
        s.off(60);
        CHECK((s.run(3) == Notes {{false, 60}}));
        // Let in later, with a note held that went past it: that one ends, as the plug-in plays from here on.
        s.on(62);
        CHECK((s.run(2) == Notes {{true, 62}}));
        std::filesystem::remove(kept_out);
        CHECK((answers(s.run(2)) == Notes {{false, 62}}));
        s.off(62);
        s.run(2);
        s.on(60);
        CHECK((answers(s.run(2)) == Notes {{true, 67}}));
    }
    if (failures) return 1;
    std::puts("rack ok");
    return 0;
}
