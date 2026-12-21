// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Melodee's CLAP host (plugin/clap_instance.h) against tests/clap_fixture.cpp:
// listing a library, notes as CLAP notes and CCs as MIDI, parameters both ways,
// state, latency, the main-thread callback, presets found (with their folders,
// kept in a cache) and loaded, a plug-in's own screen, the notes a plug-in sends,
// and every call on the right thread.
// Built and run by tests/test_plugin_hosts.py on aarch64 Linux, with Melodee's objects.
#include "melodee/plugin/clap_instance.h"
#include "melodee/plugin/idle_gate.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/screen_ids.h"

#include <clap/clap.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <tuple>
#include <vector>

using namespace melodee;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

namespace {
constexpr int block = 128;
constexpr double rate = 48000;

// One block through the plug-in: `in` on both channels (an effect's input), `midi` at frame 0.
juce::AudioBuffer<float> run(juce::AudioPluginInstance& p, std::initializer_list<juce::MidiMessage> midi = {}, float in = 0) {
    juce::AudioBuffer<float> buffer(2, block);
    for (int c = 0; c < 2; ++c) for (int f = 0; f < block; ++f) buffer.setSample(c, f, in);
    juce::MidiBuffer events;
    for (auto& m : midi) events.addEvent(m, 0);
    p.processBlock(buffer, events);
    return buffer;
}
// One block of a plug-in with no audio: what is in the MidiBuffer after it, as (frame, status, data, data).
using Sent = std::tuple<int, int, int, int>;
std::vector<Sent> notes(juce::AudioPluginInstance& p, std::initializer_list<std::pair<int, juce::MidiMessage>> midi = {}) {
    juce::AudioBuffer<float> buffer(2, block);
    buffer.clear();
    juce::MidiBuffer events;
    for (auto& [at, m] : midi) events.addEvent(m, at);
    p.processBlock(buffer, events);
    CHECK(buffer.getMagnitude(0, 0, block) == 0.0f);
    std::vector<Sent> out;
    for (const auto m : events) out.emplace_back(m.samplePosition, m.data[0], m.numBytes > 1 ? m.data[1] : 0, m.numBytes > 2 ? m.data[2] : 0);
    return out;
}
float peak(const juce::AudioBuffer<float>& b) { return b.getMagnitude(0, 0, b.getNumSamples()); }
juce::AudioProcessorParameter* param(juce::AudioPluginInstance& p, const char* name) {
    for (auto* x : p.getParameters()) if (x->getName(64) == name) return x;
    return nullptr;
}
void write(const juce::File& f, const char* text) {
    f.getParentDirectory().createDirectory();
    f.replaceWithText(text, false, false, "\n"); // JUCE writes \r\n by default
}
// The song plays at 100 BPM from quarter note 9, in a loop of 8 to 12 or in none.
struct Head final : juce::AudioPlayHead {
    bool looping = false;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo at;
        at.setIsPlaying(true);
        at.setBpm(100.0);
        at.setPpqPosition(9.0);
        at.setIsLooping(looping);
        if (looping) at.setLoopPoints(LoopPoints {8.0, 12.0});
        return at;
    }
};
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: clap_host Test.clap\n"); return 2; }
    juce::File file {juce::String(argv[1])};
    // Held open here too, so its counts can be read once the host has let it go.
    void* fixture = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    auto counts = reinterpret_cast<void (*)(int*, int*, int*)>(dlsym(fixture, "fixture_counts"));
    CHECK(fixture && counts);
    int wrong = 0, callbacks = 0, inits = 0;

    // The picker's view of it.
    auto f = describe_plugin(argv[1]);
    CHECK(f.format == PluginFormat::Clap && f.loadable() && f.library == argv[1] && std::string(format_tag(f.format)) == "CLAP");

    juce::String error;
    auto list = ClapInstance::list(file, error);
    CHECK(list.size() == 3 && list[2].name == "Test Notes" && !list[2].instrument);
    CHECK(list.size() == 3 && list[0].name == "Test Sine" && list[0].instrument && list[1].name == "Test Gain" && !list[1].instrument);
    counts(&wrong, &callbacks, &inits);
    CHECK(inits == 0); // listed, then let go

    {
        auto sine = ClapInstance::load(file, 0, rate, block, error); // 0: the first
        CHECK(sine != nullptr);
        if (!sine) return 1;
        juce::PluginDescription d;
        sine->fillInPluginDescription(d);
        CHECK(d.isInstrument && d.name == "Test Sine" && d.pluginFormatName == "CLAP" && d.uniqueId == clap_id_hash("org.melodee.test.sine"));
        CHECK(sine->acceptsMidi() && sine->getTotalNumInputChannels() == 0 && sine->getTotalNumOutputChannels() == 2);
        CHECK(sine->getParameters().size() == 2);
        sine->prepareToPlay(rate, block);
        auto* level = param(*sine, "Level");
        auto* wave = param(*sine, "Wave");
        CHECK(level && wave && std::abs(level->getValue() - 0.5f) < 1e-6f && level->getText(0.5f, 32) == "50 %");
        CHECK(wave && wave->isDiscrete() && wave->getNumSteps() == 3);
        // Pages (plugin/plugin_pages.h): its module paths, and its remote-controls page as parameter indices.
        CHECK(sine->module(0) == "Voice/Amp" && sine->module(1).empty() && sine->module(2).empty());
        auto remote = sine->remotePages();
        CHECK(remote.size() == 1 && remote[0].section == "Sound" && remote[0].name == "Main");
        CHECK(remote.size() == 1 && (remote[0].params == std::vector<int> {1, 0})); // Wave, Level; unused slots left out
        CHECK(!sine->remotePagesChanged());

        CHECK(peak(run(*sine)) == 0.0f);
        run(*sine, {juce::MidiMessage::noteOn(1, 69, 1.0f)});
        CHECK(std::abs(peak(run(*sine)) - 0.5f) < 0.01f); // A at Level 0.5

        { // the song's loop, in quarter notes and seconds, with its flag; none: clear
            auto transport = reinterpret_cast<void (*)(clap_event_transport*)>(dlsym(fixture, "fixture_transport"));
            CHECK(transport != nullptr);
            Head head;
            sine->setPlayHead(&head);
            for (const bool looping : {true, false}) {
                head.looping = looping;
                run(*sine);
                clap_event_transport t {};
                if (transport) transport(&t);
                CHECK(t.song_pos_beats == 9 * CLAP_BEATTIME_FACTOR && ((t.flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) != 0) == looping);
                CHECK(t.loop_start_beats == (looping ? 8 * CLAP_BEATTIME_FACTOR : 0) && t.loop_end_beats == (looping ? 12 * CLAP_BEATTIME_FACTOR : 0));
                // 100 BPM: 0.6 seconds a quarter note.
                CHECK(std::abs(double(t.loop_start_seconds) / CLAP_SECTIME_FACTOR - (looping ? 4.8 : 0)) < 1e-6);
                CHECK(std::abs(double(t.loop_end_seconds) / CLAP_SECTIME_FACTOR - (looping ? 7.2 : 0)) < 1e-6);
            }
            sine->setPlayHead(nullptr);
        }
        level->setValue(1.0f); // the next block hears it
        CHECK(level->getValue() == 1.0f);
        CHECK(sine->wantsProcess()); // a value waits for it: the rack runs it even asleep
        CHECK(std::abs(peak(run(*sine)) - 1.0f) < 0.01f);
        CHECK(!sine->wantsProcess());

        run(*sine, {juce::MidiMessage::controllerEvent(1, 1, 64)}); // MIDI: the plug-in sets Level and says so
        CHECK(std::abs(level->getValue() - 64.0f / 127.0f) < 1e-4f);

        juce::MemoryBlock saved;
        sine->getStateInformation(saved);
        level->setValue(0.1f);
        run(*sine);
        sine->setStateInformation(saved.getData(), int(saved.getSize()));
        CHECK(std::abs(level->getValue() - 64.0f / 127.0f) < 1e-4f); // read back from the plug-in

        run(*sine, {juce::MidiMessage::noteOff(1, 69)});
        CHECK(peak(run(*sine)) == 0.0f);
        run(*sine, {juce::MidiMessage::noteOn(1, 60, 1.0f), juce::MidiMessage::noteOn(1, 64, 1.0f)});
        run(*sine, {juce::MidiMessage::allNotesOff(1)}); // as a choke of every note
        CHECK(peak(run(*sine)) == 0.0f);

        sine->idle(); // its request_callback from init()
        counts(&wrong, &callbacks, &inits);
        CHECK(callbacks == 1 && inits == 1);
        CHECK(sine->remotePagesChanged()); // its on_main_thread said its pages changed
        CHECK(sine->remotePages().size() == 1 && !sine->remotePagesChanged());
        CHECK(sine->wantsProcess()); // the fixture's on_main_thread asked to be run
        run(*sine);
        CHECK(!sine->wantsProcess());

        // Its own screen (sdk/melodee-screen/melodee_screen.h, answered through the SDK host): the fixture's bar is as wide as Level.
        CHECK(sine->hasScreen());
        std::vector<uint32_t> pixels(320 * 218, 0x123456u);
        sample_screen_frame_t frame {};
        frame.pixels = pixels.data();
        frame.width = 320; frame.height = 218; frame.stride = 320;
        frame.redraw_all = 1;
        frame.colour = 0xff8000u;
        bool changed = false, used = false;
        CHECK(sine->screenDraw(frame, changed) && changed);
        CHECK(pixels[0] == 0xff8000u && pixels[150] == 0xff8000u && pixels[200] == 0x101010u && pixels[320 * 217] == 0x101010u);
        frame.redraw_all = 0;
        CHECK(sine->screenDraw(frame, changed) && !changed); // nothing new to draw
        CHECK(!sine->takeRedraw());
        sample_screen_input_t wheel {SAMPLE_SCREEN_WHEEL, 10, 0};
        CHECK(sine->screenInput(wheel, used) && used);
        CHECK(sine->takeRedraw() && !sine->takeRedraw()); // it asked once
        CHECK(sine->wantsProcess());                      // and to be run: its audio side takes the new Level
        sine->idle();                                     // its values moved: read again
        CHECK(std::abs(level->getValue() - (64.0f / 127.0f + 0.1f)) < 1e-3f);
        CHECK(sine->screenDraw(frame, changed) && changed && pixels[190] == 0xff8000u);
        sample_screen_input_t step {SAMPLE_SCREEN_STEP, 1, 0};
        CHECK(sine->screenInput(step, used) && !used); // Minus / Plus are not its
        // The printed buttons its page takes: none until it says (melodee.screen-host/2), then Erase, then none again.
        CHECK(sine->screenKeys() == 0);
        sample_screen_input_t push {SAMPLE_SCREEN_PUSH, 1, 0}, erase {SAMPLE_SCREEN_ERASE, 1, 0};
        CHECK(sine->screenInput(push, used) && used && sine->screenKeys() == SAMPLE_SCREEN_KEY_ERASE);
        CHECK(sine->screenInput(erase, used) && used && sine->screenKeys() == 0);
        std::array<int, 3> controls {};
        CHECK(sine->screenControls(controls) && controls[0] == 0 && controls[1] == 1 && controls[2] == -1); // Level, Wave
        run(*sine);
        sine->releaseResources();
    }

    {
        auto gain = ClapInstance::load(file, clap_id_hash("org.melodee.test.gain"), rate, block, error);
        CHECK(gain != nullptr);
        if (!gain) return 1;
        CHECK(gain->getName() == "Test Gain" && !gain->acceptsMidi() && gain->getTotalNumInputChannels() == 2);
        CHECK(gain->module(0) == "Out" && gain->remotePages().empty()); // no remote-controls
        CHECK(gain->hasScreen()); // its strip: a frame of the strip's height, its bar half Gain's width
        std::vector<uint32_t> strip(320 * 144, 0u);
        sample_screen_frame_t frame {};
        frame.pixels = strip.data();
        frame.width = 320; frame.height = 144; frame.stride = 320;
        frame.area = SAMPLE_SCREEN_STRIP;
        frame.redraw_all = 1;
        frame.colour = 0x00ff00u;
        bool drew = false;
        CHECK(gain->screenDraw(frame, drew) && drew && strip[150] == 0x00ff00u && strip[170] == 0x101010u && strip[320 * 143] == 0x101010u);
        std::array<int, 3> knobs {};
        CHECK(gain->screenControls(knobs) && knobs[0] == 0 && knobs[1] == -1 && knobs[2] == -1);
        gain->prepareToPlay(rate, block);
        CHECK(gain->getLatencySamples() == 32);
        CHECK(std::abs(peak(run(*gain, {}, 0.25f)) - 0.25f) < 1e-6f); // Gain 1
        param(*gain, "Gain")->setValue(0.25f);                          // 0.5 of 0..2
        CHECK(std::abs(peak(run(*gain, {}, 0.25f)) - 0.125f) < 1e-6f);
    }
    { // Presets: files in folders beside the library, as Surge XT keeps them.
        auto reads = reinterpret_cast<int (*)()>(dlsym(fixture, "fixture_preset_reads"));
        CHECK(reads != nullptr);
        if (!reads) return 1;
        auto dir = file.getParentDirectory(), presets = dir.getChildFile("TestPresets");
        write(presets.getChildFile("Bank.tsp"), "Bank Low\t0.25\nBank High\t0.75\n"); // a file of two, by load key
        write(presets.getChildFile("Leads/Bright.tsp"), "Bright\t0.9\n");
        write(presets.getChildFile("Leads/Soft.tsp"), "Soft\t0.3\t-\n");       // for no plug-in named: anyone's
        write(presets.getChildFile("Leads/Loud.tsp"), "Loud\t1.5\tgain\n");    // Test Gain's
        write(presets.getChildFile("Broken.tsp"), "nothing here\n");             // the provider says no
        write(presets.getChildFile("._Bright.tsp"), "Junk\t1\n");               // a Mac's beside-file: never read
        write(presets.getChildFile("Notes.txt"), "Not\t1\n");                   // not its file type
        auto cache = dir.getChildFile("cache/sine.txt");

        auto sine = ClapInstance::load(file, 0, rate, block, error);
        CHECK(sine != nullptr);
        if (!sine) return 1;
        sine->prepareToPlay(rate, block);
        CHECK(sine->getNumPrograms() == 1 && sine->getProgramName(0).isEmpty()); // none until found
        int before = reads();
        auto found = sine->findPresets(cache);
        CHECK(found.size() == 4);
        if (found.size() != 4) {
            for (const auto& p : found) std::fprintf(stderr, "found \"%s\" in \"%s\" key \"%s\"\n", p.name.c_str(), p.folder.c_str(), p.key.c_str());
            return 1;
        }
        CHECK(found[0].name == "Bank High" && found[0].folder.empty() && found[0].key == "1");
        CHECK(found[1].name == "Bank Low" && found[1].key == "0");
        CHECK(found[2].name == "Bright" && found[2].folder == "Leads" && found[2].key.empty());
        CHECK(found[3].name == "Soft" && found[3].folder == "Leads");
        CHECK(reads() - before == 5 && cache.existsAsFile()); // Bank, Bright, Soft, Loud, Broken
        CHECK(sine->findPresets(cache).size() == 4 && reads() - before == 5); // the second time from the cache

        sine->setPresets(found);
        CHECK(sine->getNumPrograms() == 4 && sine->getProgramName(2) == "Bright");
        auto* level = param(*sine, "Level");
        sine->setCurrentProgram(2);
        CHECK(sine->getCurrentProgram() == 2 && level && std::abs(level->getValue() - 0.9f) < 1e-4f);
        sine->idle(); // the preset named Wave and asked a rescan of INFO (issue 138): the new name, the pages again
        CHECK(param(*sine, "Wave Bright") != nullptr && param(*sine, "Wave") == nullptr && sine->remotePagesChanged());
        sine->remotePages();
        sine->setCurrentProgram(0); // one of a file of several, by its key
        CHECK(sine->getCurrentProgram() == 0 && level && std::abs(level->getValue() - 0.75f) < 1e-4f);

        // A second location: each its own folder, named without the plug-in's name. Only the new and the changed
        // files are read.
        write(dir.getChildFile("TestUser/Mine.tsp"), "Mine\t0.5\n");
        write(presets.getChildFile("Leads/Bright.tsp"), "Brighter\t0.8\n");
        before = reads();
        auto two = sine->findPresets(cache);
        CHECK(two.size() == 5);
        if (two.size() != 5) return 1;
        CHECK(two[0].folder == "Factory" && two[1].folder == "Factory" && two[2].name == "Brighter" && two[2].folder == "Factory/Leads");
        CHECK(two[3].folder == "Factory/Leads" && two[4].name == "Mine" && two[4].folder == "User");
        CHECK(reads() - before == 2);
        // reset(): what it plays is cleared from its next block, a held key with it.
        CHECK(run(*sine, {juce::MidiMessage::noteOn(1, 69, 1.0f)}).getMagnitude(0, 0, block) > 0.0f);
        sine->reset();
        CHECK(run(*sine).getMagnitude(0, 0, block) == 0.0f);
        CHECK(sine->getTailLengthSeconds() == IdleGate::unknown_tail_seconds); // it has no tail extension to ask
        sine->releaseResources();

        auto gain = ClapInstance::load(file, clap_id_hash("org.melodee.test.gain"), rate, block, error);
        CHECK(gain != nullptr);
        if (!gain) return 1;
        auto its = gain->findPresets({}); // no cache: every file read
        CHECK(its.size() == 2 && its[0].name == "Loud" && its[1].name == "Soft");
        gain->prepareToPlay(rate, block);
        gain->setPresets(its);
        double seconds = -1;
        CHECK(gain->getTailLengthSeconds() == 0 && !gain->takeTailChange(seconds));
        gain->setCurrentProgram(0);
        CHECK(gain->wantsProcess());
        run(*gain);
        CHECK(gain->takeTailChange(seconds) && seconds == 2);
        CHECK(!gain->takeTailChange(seconds));
        gain->setCurrentProgram(1);
        run(*gain);
        CHECK(gain->takeTailChange(seconds) && seconds == 0);
        setenv("FIXTURE_ENDLESS_TAIL", "1", 1); // INT32_MAX samples or more: one without end
        CHECK(gain->getTailLengthSeconds() == IdleGate::endless_tail);
        unsetenv("FIXTURE_ENDLESS_TAIL");
    }
    { // Notes it sends (design: MIDI FX, The plug-in slot): no audio ports, and the MidiBuffer holds what it sent.
        using M = juce::MidiMessage;
        auto p = ClapInstance::load(file, clap_id_hash("org.melodee.test.notes"), rate, block, error);
        CHECK(p != nullptr);
        if (!p) return 1;
        CHECK(p->acceptsMidi() && p->producesMidi() && p->getTotalNumInputChannels() == 0 && p->getTotalNumOutputChannels() == 0);
        p->prepareToPlay(rate, block);
        using V = std::vector<Sent>;
        CHECK((notes(*p, {{0, M::noteOn(1, 60, juce::uint8(100))}, {17, M::noteOn(1, 64, juce::uint8(1))}, {127, M::noteOff(1, 60)}}) // block 1
               == V {{0, 0x90, 67, 100}, {17, 0x90, 71, 1}, {127, 0x80, 67, 0}}));
        CHECK((notes(*p, {{5, M::noteOn(2, 60, juce::uint8(90))}, {9, M::noteOff(2, 60)}}) == V {{5, 0x90, 67, 90}, {9, 0x80, 67, 0}})); // as MIDI, any channel
        CHECK((notes(*p, {{5, M::noteOn(3, 60, juce::uint8(90))}, {9, M::noteOff(3, 60)}}) == V {{5, 0x90, 67, 90}, {9, 0x80, 67, 0}})); // a choke
        // An end with no key: the key its id started, and no other.
        CHECK((notes(*p, {{1, M::noteOn(4, 61, juce::uint8(90))}, {2, M::noteOn(4, 62, juce::uint8(90))}, {9, M::noteOff(4, 61)}})
               == V {{1, 0x90, 68, 90}, {2, 0x90, 69, 90}, {9, 0x80, 68, 0}}));
        CHECK(notes(*p, {{5, M::noteOn(5, 60, juce::uint8(90))}}).empty());                         // not its processBlock()'s thread
        CHECK((notes(*p, {{6, M::aftertouchChange(1, 67, 33)}, {7, M::controllerEvent(1, 1, 5)}}) == V {{6, 0xa0, 67, 33}})); // no controllers
        CHECK((notes(*p, {{0, M::controllerEvent(1, 21, 0)}}) == V {{127, 0x90, 50, 127}}));       // past the block: its last frame
        auto many = notes(*p, {{0, M::controllerEvent(1, 20, 0)}});                                // full: the end is kept
        CHECK(many.size() == 512 && many.back() == Sent(3, 0x80, 0, 0) && many[510] == Sent(0, 0x90, 10, 127));
        // An end that names its key and another note's id or channel is not that note's; its own still ends it.
        auto overlap = ClapInstance::load(file, clap_id_hash("org.melodee.test.notes"), rate, block, error);
        CHECK(overlap != nullptr);
        if (!overlap) return 1;
        overlap->prepareToPlay(rate, block);
        CHECK((notes(*overlap, {{0, M::controllerEvent(1, 22, 0)}})
               == V {{0, 0x90, 40, 127}, {10, 0x90, 40, 127}, {30, 0x80, 40, 0}, {40, 0x90, 41, 127}, {41, 0x80, 41, 0},
                     {42, 0x90, 42, 127}, {43, 0x80, 42, 0}, {50, 0x90, 43, 127}, {51, 0x90, 43, 127}, {53, 0x80, 43, 0}}));
        // Started as MIDI, ended by a CLAP end with no key: one channel's, then (none left on channel 1) any channel's.
        CHECK((notes(*overlap, {{0, M::controllerEvent(1, 23, 0)}})
               == V {{0, 0x90, 44, 127}, {1, 0x90, 45, 127}, {10, 0x80, 44, 0}, {12, 0x80, 45, 0}}));
        overlap->releaseResources();
        setenv("FIXTURE_NO_START", "/", 1); // one that will not start: it says so, and nothing is left in the MidiBuffer
        overlap->prepareToPlay(rate, block);
        CHECK(notes(*overlap, {{5, M::noteOn(1, 60, juce::uint8(90))}}).empty() && !overlap->ran());
        unsetenv("FIXTURE_NO_START");
        CHECK(notes(*overlap, {{5, M::noteOn(1, 60, juce::uint8(90))}}).size() == 1 && overlap->ran());
        auto* played = param(*p, "Played");
        CHECK(notes(*p).empty() && played && played->getValue() == 0.0f);
        CHECK((notes(*p, {{101, M::noteOn(1, 60, juce::uint8(100))}, {100, M::noteOn(1, 61, juce::uint8(100))}}) // block 10: one of its own too
               == V {{100, 0x90, 68, 100}, {100, 0x90, 100, 64}, {101, 0x90, 67, 100}}));
        CHECK(played && std::abs(played->getValue() - 0.01f) < 1e-6f);                             // its values still read
        CHECK((notes(*p) == V {{0, 0x80, 100, 0}}));
        for (int n = 0; n < 8; ++n) CHECK(notes(*p).empty());
        CHECK((notes(*p) == V {{100, 0x90, 100, 64}}));
        p->releaseResources();
    }
    { // Test Sine says it sends none: nothing of what went in is left, and its sound is as before.
        auto sine = ClapInstance::load(file, 0, rate, block, error);
        CHECK(sine && !sine->producesMidi());
    }
    CHECK(ClapInstance::load(file, 12345, rate, block, error) == nullptr && error == "No longer in its library");

    counts(&wrong, &callbacks, &inits);
    CHECK(wrong == 0);  // every call on the thread CLAP gives it
    CHECK(inits == 0);  // every init() matched by a deinit()
    dlclose(fixture);
    if (failures) return 1;
    std::puts("clap ok");
    return 0;
}
