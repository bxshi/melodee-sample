// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A CLAP plug-in (a .clap shared library exporting clap_entry) wrapped as a
// JUCE AudioPluginInstance, so the rack treats it like a JUCE-loaded VST3:
// same prepareToPlay/processBlock/parameters/state calls. JUCE 9 hosts no
// CLAP, so this is Melodee's own host on the CLAP headers (MIT,
// build/deps/clap).
//
// Threads: CLAP splits its calls between a main thread and an audio thread.
// Here the audio thread is whichever thread is in processBlock() (the engine's,
// or the rack's while it warms a plug-in up); every other call is a main-thread
// call, made under one lock so two of the rack's threads never run them at
// once. Parameter changes are not sent to the plug-in at once: they wait for
// its next block, as CLAP parameter events. getValue() reads what the plug-in
// last said, so the MIDI thread never calls into it for a value.
//
// processBlock() leaves in its MidiBuffer the notes and key pressure the plug-in
// sent in that block, at their frames, in place of what went in
// (plugin/note_output.h). It allocates nothing where the caller made room for
// NoteOutput::room messages.
#pragma once

#include "melodee/plugin/note_output.h"
#include "melodee/plugin/screen_source.h"

#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

#include <array>
#include <atomic>
#include <bitset>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct clap_plugin;
struct clap_plugin_params;
struct clap_plugin_state;
struct clap_plugin_latency;
struct clap_plugin_tail;
struct clap_plugin_audio_ports;
struct clap_plugin_note_ports;
struct clap_plugin_preset_load;
struct clap_event_header;
struct clap_output_events;
struct sample_screen;

namespace melodee {

class ClapInstance final : public juce::AudioPluginInstance, public ScreenSource, public NoteSender
{
public:
    bool sendsNotes() const override { return true; }
    struct Info
    {
        std::string id, name, vendor;
        bool instrument = false;
        bool noteEffect = false; // a MIDI FX: the note-effect feature
    };
    // The plug-ins a library holds, without making any; empty and a reason on failure.
    static std::vector<Info> list (const juce::File& library, juce::String& error);
    // Makes the plug-in whose clap_id_hash() is `id` (0: the first in the library); nullptr and a reason on failure.
    static std::unique_ptr<ClapInstance> load (const juce::File& library, int32_t id, double rate, int block,
                                               juce::String& error);
    ~ClapInstance() override;

    // The rack's thread, a few times a second: what the plug-in asked of the main thread (request_callback, a
    // parameter rescan, a new latency) done now.
    void idle();
    // Any thread: whether it called request_restart() since the last ask (cleared by asking).
    bool takeRestart();
    // Any thread: whether its next block should run although the rack let it sleep (plugin/idle_gate.h). It asked to
    // be run (request_process, or its parameters' request_flush), or a value set here waits for it (a pot turned).
    // The next processBlock() takes both.
    bool wantsProcess() const override;

    const juce::String getName() const override { return name; }
    void fillInPluginDescription (juce::PluginDescription&) const override;
    void prepareToPlay (double rate, int block) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    // After processBlock(), on its thread: whether the plug-in was run. One that will not activate or start is not.
    bool ran() const { return blockRan; }
    double getTailLengthSeconds() const override;
    void reset() override { resetAsked.store (true, std::memory_order_release); } // any thread: its next block clears it first
    bool takeTailChange (double& seconds); // audio thread, before the rack decides whether to sleep
    bool acceptsMidi() const override { return notePort >= 0; }
    bool producesMidi() const override { return notesOut; } // it has a note port out; what one without sends counts too
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    // Presets. CLAP has no program list: a plug-in's presets are files (or kept inside it) that its library's preset
    // discovery names, and the plug-in loads one by its place (preset-load). findPresets() looks for them;
    // setPresets() makes them its programs, for PRESETS.
    struct Preset
    {
        std::string name;
        std::string folder;   // where it is under its location ("/" between levels; "" at the top)
        std::string location; // its file ("" one kept inside the plug-in)
        std::string key;      // which one in a file of several ("" the file's only one)
    };
    // Every preset its library's providers find for this plug-in, in the order they name their locations, then by
    // folder, then by name; with more than one location holding presets, each location is a folder of its own.
    // `cache`: a file keeping what was read, so the next time reads only files new or changed since (none: read
    // them all). Slow the first time (Surge XT: thousands of files on the card); any thread but the audio thread.
    std::vector<Preset> findPresets (const juce::File& cache) const;
    void setPresets (std::vector<Preset>);
    const std::string& clapId() const { return info.id; }
    // Pages (plugin/plugin_pages.h). module(): the group of the parameter at `index` (its place in getParameters())
    // as clap_param_info.module gives it, "/" between levels ("" none). remotePages(): the plug-in's own pages of
    // up to eight controls (CLAP remote-controls), asked now, as parameter indices; empty with none.
    // remotePagesChanged(): it said they changed since remotePages() was last called.
    struct RemotePage
    {
        std::string section, name;
        std::vector<int> params;
    };
    std::string module (int index) const;
    std::vector<RemotePage> remotePages();
    bool remotePagesChanged() const;
    // Its own screen (plugin/screen_source.h), when it offers one: the calls wait for no other main-thread call.
    bool hasScreen() const override { return screen != nullptr; }
    bool screenDraw (const sample_screen_frame& frame, bool& changed) override;
    bool screenInput (const sample_screen_input& input, bool& used) override;
    bool screenControls (std::array<int, 3>& indices) override;
    bool takeRedraw() override;
    uint32_t screenKeys() const override;
    bool screenPads (std::array<uint32_t, 16>& out) const override;
    int getNumPrograms() override;                      // its presets (1 with none, as JUCE has it)
    int getCurrentProgram() override;                   // the one loaded here last (0 none yet)
    void setCurrentProgram (int) override;              // loads that preset, again if it is the one loaded
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    struct Host; // the clap_host it gives the plug-in, and what the plug-in asked of it

private:
    class Parameter;
    friend class Parameter;
    struct Port { uint32_t channels = 0; };
    struct Library;

    ClapInstance (std::unique_ptr<Host>, Library*, const clap_plugin*, const Info&, const juce::File&,
                  BusesProperties, std::vector<Port> inputs, std::vector<Port> outputs, int notePort,
                  bool clapNotes, bool midiNotes, double rate, int block);
    void readParameters();          // main thread, under `mainLock`
    void refreshValues();           // main thread, under `mainLock`: every cached value from the plug-in
    bool refreshNames();            // main thread, under `mainLock`: every name from the plug-in; true if one changed
    std::atomic<bool> resetAsked { false };
    double readTailSeconds() const; // CLAP permits this query on the main or audio thread
    void readLatency();             // main thread, under `mainLock`
    void stopProcessing();          // main thread, the audio thread no longer running it
    static bool pushOut (const clap_output_events*, const clap_event_header*);
    void takeNote (const clap_event_header&); // one it sent in this block, into `sent`

    std::unique_ptr<Host> host;
    Library* library;
    const clap_plugin* plugin;
    const clap_plugin_params* params = nullptr;
    const clap_plugin_state* state = nullptr;
    const clap_plugin_latency* latency = nullptr;
    const clap_plugin_tail* tail = nullptr;
    const clap_plugin_preset_load* presetLoad = nullptr;
    const sample_screen* screen = nullptr;
    std::vector<Preset> presets;    // under `mainLock`
    int currentPreset = -1;         // under `mainLock`
    juce::File file;
    Info info;
    juce::String name;
    mutable std::recursive_mutex mainLock;
    bool active = false, processing = false;
    double rate;
    int block;
    int64_t steadyTime = 0;

    std::vector<Port> inputPorts, outputPorts;
    int notePort = -1;              // the note port notes go to, -1 none
    bool clapNotes = false;         // notes as CLAP note events (else MIDI)
    bool midiNotes = false;         // the port takes MIDI (CCs, bend, pressure)
    bool notesOut = false;
    std::vector<float> audio;       // every port's channels, `block` frames each
    std::vector<float*> inputPointers, outputPointers;

    std::vector<Parameter*> parameters;              // owned by the AudioProcessor
    std::vector<std::pair<uint32_t, int>> byId;      // clap_id to index in `parameters`, sorted
    std::atomic<bool> anyPending { false };
    Parameter* bypass = nullptr;

    struct Event;                   // room for any event this host sends
    std::vector<Event> events;
    uint32_t eventCount = 0;
    // The keys this host started on each MIDI channel (audio thread): held, and played since the last all sound off.
    // All notes off (CC 123) releases each held key and all sound off (CC 120) chokes each played one, key by key:
    // a note event with key and channel -1 crashed Surge XT (its releaseNote() indexes by them).
    std::array<std::bitset<128>, 16> heldKeys {}, playedKeys {};
    // What it sent in this block, and the keys it has started (audio thread): a note's end may name no key, only the id
    // it started with, or every note.
    struct Started { bool on = false; int16_t channel = 0; int32_t id = -1; };
    NoteOutput sent;
    std::array<Started, 128> started {};
    uint32_t sentFrames = 0;
    bool blockRan = false;
};

} // namespace melodee
