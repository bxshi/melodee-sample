// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Melodee's VST2 host (plugin/vst2_instance.h) against tests/vst2_fixture.cpp: opening it, its parameters and output,
// and its own screen (sdk/melodee-screen/melodee_screen.h, answered through the SDK host): the two-step handshake, drawing, inputs, redraws, the
// block it asks for, and K1-K3; and the notes a plug-in sends. Built and run by tests/test_plugin_hosts.py on aarch64
// Linux, with Melodee's objects.
// With a bridge folder (vst2_bridge32 and armhf/, as the support pack has them) and an armv7 build of the fixture,
// the same through the 32-bit bridge (plugin/vst2_bridge_instance.h); that needs a machine that runs armv7 (the MPC).
#include "melodee/plugin/idle_gate.h"
#include "melodee/plugin/vst2_bridge_instance.h"
#include "melodee/plugin/vst2_instance.h"
#include "melodee/plugin/screen_ids.h"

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

float run(juce::AudioPluginInstance& p) {
    juce::AudioBuffer<float> buffer(2, block);
    buffer.clear();
    juce::MidiBuffer midi;
    p.processBlock(buffer, midi);
    return buffer.getMagnitude(0, 0, block);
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
    if (argc < 2) { std::fprintf(stderr, "usage: vst2_host Test.so [BRIDGE_FOLDER]\n"); return 2; }
    juce::File file {juce::String(argv[1])};
    const bool bridged = argc >= 3;
    const juce::File folder {bridged ? juce::String(argv[2]) : juce::String()};
    auto load = [&](juce::String& error) -> std::unique_ptr<juce::AudioPluginInstance> {
        if (bridged) return Vst2BridgeInstance::load(file, folder, rate, block, error);
        return Vst2Instance::load(file, rate, block, error);
    };
    int (*hostScreen)() = nullptr;
    if (!bridged) { // held, so its answer can be read once the host lets go
        void* fixture = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        hostScreen = reinterpret_cast<int (*)()>(dlsym(fixture, "fixture_host_screen"));
        CHECK(fixture && hostScreen);
        if (!hostScreen) return 1;
    }
    juce::String error;
    {
        auto plugin = load(error);
        CHECK(plugin != nullptr);
        if (!plugin) { std::fprintf(stderr, "%s\n", error.toRawUTF8()); return 1; }
        auto* tone = plugin.get();
        auto* screen = dynamic_cast<ScreenSource*>(tone);
        CHECK(screen != nullptr);
        if (!screen) return 1;
        CHECK(tone->getName() == "Test Tone" && tone->getParameters().size() == 2);
        if (hostScreen) CHECK(hostScreen() == 1); // the host says it takes a screen
        tone->prepareToPlay(rate, block);
        CHECK(std::abs(run(*tone) - 0.5f) < 1e-6f); // its Level

        CHECK(screen->hasScreen());
        std::vector<uint32_t> pixels(320 * 218, 0x123456u);
        sample_screen_frame_t frame {};
        frame.pixels = pixels.data();
        frame.width = 320; frame.height = 218; frame.stride = 320;
        frame.redraw_all = 1;
        frame.colour = 0x40c0ffu;
        bool changed = false, used = false;
        CHECK(screen->screenDraw(frame, changed) && changed);
        CHECK(pixels[0] == 0x40c0ffu && pixels[150] == 0x40c0ffu && pixels[170] == 0x101010u && pixels[320 * 100] == 0x101010u);
        frame.redraw_all = 0;
        CHECK(screen->screenDraw(frame, changed) && !changed);
        CHECK(!screen->takeRedraw() && !screen->wantsProcess());
        sample_screen_input_t wheel {SAMPLE_SCREEN_WHEEL, 10, 0};
        CHECK(screen->screenInput(wheel, used) && used);
        CHECK(screen->takeRedraw() && !screen->takeRedraw()); // asked once
        CHECK(screen->wantsProcess());                      // and for a block, though silent
        CHECK(std::abs(run(*tone) - 0.6f) < 1e-5f);       // the new Level, heard
        CHECK(!screen->wantsProcess());
        CHECK(std::abs(tone->getParameters()[0]->getValue() - 0.6f) < 1e-5f);
        CHECK(screen->screenDraw(frame, changed) && changed && pixels[190] == 0x40c0ffu);
        sample_screen_input_t step {SAMPLE_SCREEN_STEP, -1, 0};
        CHECK(screen->screenInput(step, used) && !used);
        // The printed buttons its page takes (MELODEE_SCREEN_VST2_KEYS): Mute after Push, none after Mute. The 32-bit
        // bridge does not pass them on yet: none there.
        CHECK(screen->screenKeys() == 0);
        sample_screen_input_t push {SAMPLE_SCREEN_PUSH, 1, 0}, mute {SAMPLE_SCREEN_MUTE, 1, 0};
        CHECK(screen->screenInput(push, used) && used && screen->screenKeys() == (bridged ? 0u : uint32_t(SAMPLE_SCREEN_KEY_MUTE)));
        CHECK(screen->screenInput(mute, used) && used && screen->screenKeys() == 0);
        std::array<int, 3> controls {};
        CHECK(screen->screenControls(controls) && controls[0] == 0 && controls[1] == 1 && controls[2] == -1);
        if (!bridged) { // the song's loop, in quarter notes, with its two flags; none: both clear
            auto time = reinterpret_cast<void (*)(vst2::TimeInfo*)>(dlsym(dlopen(argv[1], RTLD_NOW | RTLD_NOLOAD), "fixture_time"));
            CHECK(time != nullptr);
            Head head;
            tone->setPlayHead(&head);
            for (const bool looping : {true, false}) {
                head.looping = looping;
                run(*tone);
                vst2::TimeInfo heard {};
                if (time) time(&heard);
                constexpr int32_t loop = 1 << 2 | 1 << 12; // VST 2.4: kVstTransportCycleActive, kVstCyclePosValid
                CHECK(heard.ppqPos == 9 && (heard.flags & loop) == (looping ? loop : 0));
                CHECK(heard.cycleStartPos == (looping ? 8 : 0) && heard.cycleEndPos == (looping ? 12 : 0));
            }
            tone->setPlayHead(nullptr);
        }
        tone->releaseResources();
    }
    { // A plug-in that says it has no screen, though it answers the vendor call: none taken.
        setenv("FIXTURE_NO_SCREEN", "1", 1);
        auto plugin = load(error);
        auto* screen = dynamic_cast<ScreenSource*>(plugin.get());
        CHECK(plugin != nullptr && screen && !screen->hasScreen());
        bool changed = true;
        sample_screen_frame_t frame {};
        CHECK(screen && !screen->screenDraw(frame, changed));
        unsetenv("FIXTURE_NO_SCREEN");
    }
    { // Its tail: 0 is one it does not know, 1 none (one sample), 2147483647 (as JUCE's plug-ins say it) one without end.
        const std::pair<const char*, double> tails[] {{"0", IdleGate::unknown_tail_seconds}, {"1", 1 / rate}, {"96000", 2.0},
                                                      {"2147483647", IdleGate::endless_tail}};
        for (const auto& [samples, seconds] : tails) {
            setenv("FIXTURE_TAIL", samples, 1);
            juce::String error;
            auto p = load(error);
            CHECK(p != nullptr);
            if (!p) return 1;
            p->prepareToPlay(rate, block);
            CHECK(p->getTailLengthSeconds() == seconds);
            if (p->getTailLengthSeconds() != seconds) std::fprintf(stderr, "a tail of %s samples: %g s\n", samples, p->getTailLengthSeconds());
            p->releaseResources();
        }
        unsetenv("FIXTURE_TAIL");
    }
    if (!bridged) { // Notes it sends (design: MIDI FX, The plug-in slot): no audio, and the MidiBuffer holds what it sent.
        using M = juce::MidiMessage;
        using V = std::vector<Sent>;
        setenv("FIXTURE_NOTES", "1", 1);
        auto p = load(error);
        unsetenv("FIXTURE_NOTES");
        CHECK(p != nullptr);
        if (!p) return 1;
        CHECK(p->getName() == "Test Notes" && p->acceptsMidi() && p->producesMidi());
        CHECK(p->getTotalNumInputChannels() == 0 && p->getTotalNumOutputChannels() == 0);
        p->prepareToPlay(rate, block);
        CHECK((notes(*p, {{0, M::noteOn(1, 60, juce::uint8(100))}, {17, M::noteOn(1, 64, juce::uint8(1))}, {127, M::noteOff(1, 60)}}) // block 1: processEvents
               == V {{0, 0x90, 67, 100}, {17, 0x90, 71, 1}, {127, 0x80, 67, 0}}));
        CHECK((notes(*p, {{5, M::noteOn(2, 60, juce::uint8(90))}, {9, M::noteOff(2, 60)}}) == V {{5, 0x90, 67, 90}, {9, 0x80, 67, 0}})); // processReplacing
        CHECK(notes(*p, {{5, M::noteOn(3, 60, juce::uint8(90))}}).empty());                                                 // another thread
        CHECK((notes(*p, {{6, M::aftertouchChange(1, 67, 33)}, {7, M::controllerEvent(1, 1, 5)}}) == V {{6, 0xa0, 67, 33}})); // no controllers
        CHECK((notes(*p, {{0, M::controllerEvent(1, 21, 0)}}) == V {{0, 0x90, 51, 127}, {127, 0x90, 50, 127}})); // out of the block: its nearest end
        auto many = notes(*p, {{0, M::controllerEvent(1, 20, 0)}});                                            // full: the end is kept
        CHECK(many.size() == 512 && many.back() == Sent(3, 0x80, 0, 0) && many[510] == Sent(0, 0x90, 10, 127));
        for (int n = 0; n < 3; ++n) CHECK(notes(*p).empty());
        // Block 10: one of its own, sent before the one of processReplacing at an earlier frame.
        CHECK((notes(*p, {{40, M::noteOn(2, 61, juce::uint8(100))}, {101, M::noteOn(1, 60, juce::uint8(100))}})
               == V {{40, 0x90, 68, 100}, {100, 0x90, 100, 64}, {101, 0x90, 67, 100}}));
        CHECK((notes(*p) == V {{0, 0x80, 100, 0}}));
        p->releaseResources();
        auto tone = load(error);
        CHECK(tone && !tone->producesMidi());
    }
    if (failures) return 1;
    std::puts(bridged ? "vst2 bridge ok" : "vst2 ok");
    return 0;
}
