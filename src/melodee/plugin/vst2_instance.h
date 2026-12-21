// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A VST2 plug-in (.so exporting VSTPluginMain) wrapped as a JUCE
// AudioPluginInstance, so a host treats it like a JUCE-loaded VST3: same
// prepareToPlay/processBlock/parameters/state calls. JUCE's own VST2 host
// needs Steinberg's withdrawn SDK headers; this uses vst2_abi.h instead.
//
// Threads: processBlock() (its processEvents and processReplacing) runs on the
// audio thread; every other dispatcher call is made under one lock, so a
// plug-in's own screen (plugin/screen_source.h) is never drawn while the rack
// or the MIDI thread is in it.
//
// processBlock() leaves in its MidiBuffer the notes and key pressure the plug-in
// sent in that block, at their frames, in place of what went in
// (plugin/note_output.h). It allocates nothing where the caller made room for
// NoteOutput::room messages.
#pragma once

#include "melodee/plugin/note_output.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/plugin/vst2_abi.h"

#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

struct sample_screen;

namespace melodee {

class Vst2Instance final : public juce::AudioPluginInstance, public ScreenSource, public NoteSender
{
public:
    bool sendsNotes() const override { return true; }
    // dlopens the library and opens its effect; nullptr and a reason on failure.
    static std::unique_ptr<Vst2Instance> load (const juce::File& library, double rate, int block,
                                               juce::String& error);
    // Whether a .so exports a VST2 entry point, without opening an effect.
    static bool exportsEntryPoint (const juce::File& library, juce::String& error);
    ~Vst2Instance() override;

    const juce::String getName() const override { return name; }
    void fillInPluginDescription (juce::PluginDescription&) const override;
    void prepareToPlay (double rate, int block) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    double getTailLengthSeconds() const override;
    void reset() override; // switched off and on: what it held is cleared. Not while a block runs
    bool acceptsMidi() const override { return midiIn; }
    bool producesMidi() const override { return midiOut; } // it says so; what one that does not sends counts too
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return std::max (1, effect->numPrograms); }
    int getCurrentProgram() override;
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Its state as JUCE's VST2 host keeps one, an fxb ("CcnK"): a bank of its programs' parameters, or its bank chunk
    // (sample-purist's Purist, whose projects keep a VST2 effect's state as the stock MPC Sample app writes it). Off,
    // Melodee's own (vst2::state). setStateInformation() takes either.
    void useFxbState (bool on) { fxbState = on; }

    // Opcodes the plug-in sent that this host does not answer, for the probe.
    juce::String unansweredHostOpcodes() const;

    // Its own screen (plugin/screen_source.h): asked for once it is open, by effCanDo("melodeeScreen") and then the
    // vendor call (sdk/sample-plugin-sdk/include/sample_screen.h), so a plug-in that answers unknown vendor calls with
    // anything is never asked for one.
    bool hasScreen() const override { return screen != nullptr; }
    bool screenDraw (const sample_screen_frame& frame, bool& changed) override;
    bool screenInput (const sample_screen_input& input, bool& used) override;
    bool screenControls (std::array<int, 3>& indices) override;
    bool takeRedraw() override { return redraw.exchange (false, std::memory_order_acq_rel); }
    uint32_t screenKeys() const override { return sdk_screen_keys (keys.load (std::memory_order_acquire)); } // its SDK's keys alone
    bool screenPads (std::array<uint32_t, 16>& out) const override { return pads.get (out); }
    bool wantsProcess() const override { return runAsked.load (std::memory_order_acquire); }

private:
    class Parameter;
    friend class Parameter;

    Vst2Instance (void* library, vst2::Effect* effect, const juce::File& file, double rate, int block);
    static BusesProperties busesOf (const vst2::Effect&);
    static intptr_t hostCallback (vst2::Effect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
    intptr_t dispatch (int32_t opcode, int32_t index = 0, intptr_t value = 0, void* ptr = nullptr, float opt = 0.0f) const;
    juce::String dispatchString (int32_t opcode, int32_t index = 0) const;
    void writeFxb (juce::MemoryBlock&);
    void readFxb (const juce::uint8* data, size_t size);
    bool readFxbProgram (const juce::uint8* data, size_t size, size_t at);

    void* library;
    vst2::Effect* effect;
    juce::File file;
    juce::String name, vendor;
    bool midiIn = false, midiOut = false, active = false, fxbState = false;
    double rate;
    int block;
    vst2::TimeInfo timeInfo {};
    std::vector<float> inputs, outputs;
    std::vector<float*> inputPointers, outputPointers;
    std::vector<vst2::MidiEvent> midiEvents;
    vst2::Events<1536> events {}; // what the rack can send a MIDI FX slot's in one block
    NoteOutput sent;             // what it sent in this block (audio thread)
    int sentFrames = 0;
    std::array<std::atomic<bool>, 64> unanswered {};
    mutable std::recursive_mutex mainLock; // every dispatcher call but the audio thread's
    const sample_screen* screen = nullptr;
    std::atomic<bool> redraw { false }, runAsked { false };
    std::atomic<uint32_t> keys { 0 }; // the printed buttons its screen's page takes (SAMPLE_SCREEN_VST2_KEYS)
    ScreenPads pads;                  // issue 99: the pad colours it set (SAMPLE_SCREEN_VST2_PADS)
};

} // namespace melodee
