// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/device.h"
#include "melodee/schwung/queues.h"
#include "melodee/schwung/schwung_api.h"
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

// Schwung's sound generators, hosted in Melodee: the synths a Schwung
// install has (its modules/sound_generators, device().modules_root()), each
// loaded from its own dsp.so through Schwung's v2 API (schwung_api.h), as
// Schwung's Signal Chain loads a synth.
//
// A module is opened, created and asked for its parameters on the service
// thread before it plays (as Schwung's loader does), then handed to the
// audio thread, which alone calls it from then on: notes, parameter sets
// and reads, render. A module let go is handed back to be destroyed off the
// audio thread; its library is never closed (a module may own threads).
namespace schwung {

// A block as Schwung calls a module (frames_per_block) and as the Move's SPI
// cycle hands audio over: 128 stereo frames of interleaved S32.
constexpr unsigned audio_frames = 128, audio_channels = 2;
using AudioBlock = std::array<int32_t, audio_frames * audio_channels>;

struct ModuleInfo {
    std::string id, name, abbrev, dir, dsp; // dsp: the library's path
    int api = 0;                            // only 2 is loaded
    std::string manifest;                   // module.json, as text
};
// The sound generators under `modules_root` (its sound_generators folder),
// by name; or, with `folder` "audio_fx" or "midi_fx", its audio or MIDI
// effects, each library where Schwung's Signal Chain looks for it:
// <id>/<id>.so, <id>/dsp.so.
std::vector<ModuleInfo> scan_modules(const std::string& modules_root, const std::string& folder = "sound_generators");
// A module's MIDI out (host_api's midi_send_external: USB-MIDI packets) goes
// to device().send_midi(), a message at a time. This thread calls modules
// (module_audio_thread()): a device's send_midi() may queue it apart,
// never waiting.
bool plays_modules();

struct ModuleParam {
    std::string key, name, short_name;
    std::string label;                // what the module's menu calls it, where it names it
    enum class Kind : uint8_t { Float, Int, Enum } kind = Kind::Float;
    double min = 0, max = 1, step = 0, value = 0;
    std::vector<std::string> options; // Enum
    bool options_as_string = false;   // the module wants an enum's name, not its index
    std::string unit;
    bool selector = false;            // an items list's choice (a bank, a soundfont): no knob, set first
    bool live = false;                // the module moves it itself (pad pressure, a playhead): read it fresh to show it
    // An action, not a value (webstream's play/pause, stop): an enum of
    // "idle" and "trigger", sent "trigger" when pushed or turned.
    bool trigger() const;
    std::string text() const;         // the value as set_param() takes it
    std::string shown() const;        // the value for the screen
    double fraction() const;
    void turn(int detents, bool fine);
    void take(const std::string& answer); // a get_param() answer
};
// A page of knobs: up to eight keys, "" an empty knob; `level` the menu
// level it belongs to; `canvas` a page the module draws itself (an index
// into LoadedModule::canvases), with the knobs of the level that lists it.
struct ModulePage { std::string name; std::vector<std::string> knobs; size_t level = 0; int canvas = -1; };

// A page the module draws itself: a `type: "canvas"` parameter, its script
// run by CanvasPage. `as_page`: one of the module's pages; otherwise opened
// from its menu. `extra_keys`: values the page is given each time it draws.
struct ModuleCanvas {
    std::string key, name, script;
    bool as_page = false, enterable = false, page_first = false;
    std::vector<std::string> extra_keys;
};

// The module's menu, as its ui_hierarchy lays it out (Schwung's
// docs/MODULES.md, "ui_hierarchy"): levels of parameters and links to other
// levels; a level may be a preset list (list_param) or a list of items to
// choose from (items_param / select_param, e.g. a bank or a soundfont).
// `visible_if` (Schwung's docs/MODULES.md): shown only while a parameter's
// value passes. `value` is a number or an option's name.
struct ShownIf {
    enum class Test : uint8_t { Always, Equals, NotEquals, Greater, Less, Truthy, Falsy } test = Test::Always;
    std::string param, value;
};
struct MenuItem {
    enum class Kind : uint8_t { Param, Level } kind = Kind::Param;
    std::string key;   // a parameter's key, or a level's id
    std::string label; // empty: the parameter's own name
    ShownIf shown_if {};
};
struct ModuleLevel {
    std::string id, name;
    std::vector<MenuItem> items;
    ShownIf shown_if {};
    std::string list_param, count_param, name_param;    // a preset list
    std::string items_param, select_param, navigate_to; // a list to choose from
};

class LoadedModule {
public:
    // Opens, creates and reads the module: the service thread, never the
    // audio thread. Null with `error` set when it cannot.
    static std::unique_ptr<LoadedModule> load(const ModuleInfo& info, std::string& error);
    // An audio effect (Schwung's audio_fx v2 API), or a MIDI effect (its
    // midi_fx v1 API), opened as Signal Chain opens one: the service thread
    // too.
    static std::unique_ptr<LoadedModule> load_audio_fx(const ModuleInfo& info, std::string& error);
    static std::unique_ptr<LoadedModule> load_midi_fx(const ModuleInfo& info, std::string& error);
    ~LoadedModule(); // destroys the instance and hands its library back (Device::unstage): never on the audio thread

    // Before the module is live only (the service thread that loaded it).
    void set_now(const std::string& key, const std::string& value);
    std::string get_now(const std::string& key);

    ModuleParam* param(const std::string& key);
    const ModuleParam* param(const std::string& key) const;
    // A contract key its module.json declares under capabilities
    // (ui_hierarchy, chain_params), as JSON: what Schwung's chain host
    // answers for a module that does not serve it itself. Empty: none.
    std::string declared(const std::string& key) const;
    // ui_hierarchy and chain_params as the module itself answered them when
    // it was read (before it played); empty where it did not.
    std::string served_hierarchy, served_chain_params;
    const ModuleInfo& info() const { return about; }

    std::vector<ModuleParam> params;
    std::vector<ModulePage> pages;
    std::vector<ModuleLevel> levels; // root first; never empty once loaded
    // A source, not an instrument: it takes no MIDI ("midi_in": false, as
    // Webstream and Radio Garden declare). SynthPlayer renders it ahead, on
    // a thread of its own, so a stall of its (a stream starting) is never
    // the audio thread's.
    bool source = false;
    std::vector<ModuleCanvas> canvases;
    const ModuleLevel* level(const std::string& id) const;
    size_t level_index(const std::string& id) const; // 0 (root) when unknown
    // visible_if, against the values Melodee holds: a level hidden, an entry
    // of it hidden (a key a level lists under a condition is hidden while
    // it fails), a page hidden with its level or its drawn page's entry.
    bool shown(const ShownIf& rule) const;
    bool level_shown(size_t index) const;
    bool key_shown(size_t level, const std::string& key) const;
    bool page_shown(size_t page) const;
    std::vector<std::string> page_knobs(size_t page) const; // its knobs, hidden ones closed up
    // The knobs on its item in the Device View, as on its box in Schwung's
    // chain editor (shadow_ui.js buildChainKnobContext): root's declared
    // knobs, else the first child level's, else chain_params in order.
    std::vector<std::string> chain_knobs() const;
    std::string preset_param, preset_count_param, preset_name_param; // a preset list, where it has one
    int preset = 0, preset_count = 0;
    std::string preset_name;

    // The audio thread's. An audio effect has `fx_api` instead of `api`, a
    // MIDI effect `midi_api`; set_param and get_param are whichever it has.
    plugin_api_v2_t* api = nullptr;
    audio_fx_api_v2_t* fx_api = nullptr;
    midi_fx_api_v1_t* midi_api = nullptr;
    void* instance = nullptr;
    void (*set_param)(void* instance, const char* key, const char* value) = nullptr;
    int (*get_param)(void* instance, const char* key, char* buffer, int length) = nullptr;

private:
    LoadedModule() = default;
    void read_parameters();
    ModuleInfo about;
    std::string staged; // the library as Device::stage gave it, handed back when this goes
    audio_fx_api_v2_t fx_table {}; // an audio effect's table, as far as it has one: what fx_api leads to
};

// The audio side of one synth track.
//
// An instrument is called on the audio thread, its notes in the cycle the
// pad was read. A source (LoadedModule::source) is called on the player's
// own thread instead, every call, as Schwung's contract wants one thread
// for a module: it renders about twelve blocks (35 ms) ahead, and the audio
// thread only takes the next finished block. Whichever thread plays the
// current module takes the commands; the hand-over between them happens in
// the queue, at the module command.
class SynthPlayer {
public:
    SynthPlayer();
    ~SynthPlayer();
    void stop(); // ends the source thread: before the modules it may play are destroyed
    unsigned stream_late() const { return late.load(std::memory_order_relaxed); } // blocks a source had not made in time
    static constexpr size_t key_size = 64, value_size = 192;
    // `serial`: the ask's, to tell an answer from before a later set.
    struct Answer { char key[key_size] {}; char value[value_size] {}; uint64_t serial = 0; };

    // Any thread but the audio thread, one at a time (the app's lock).
    bool set_module(LoadedModule* module); // null: none
    // A value too long for a command (a module's whole state, a user preset
    // loaded) goes through a buffer of its own, one at a time, in its place
    // among the commands: a second waits for the first to be applied, 100 ms
    // at most (false then).
    bool set(const std::string& key, const std::string& value);
    // Answered on a later block, never dropped: what the queues have no room
    // for yet waits here (a preset change asks Surge for some 300 values),
    // sent by send_asks() as answers are taken. A key already waiting is
    // asked once; `first` puts it ahead of the rest (the preset's name).
    void ask(const std::string& key, bool first = false);
    void send_asks();   // the waiting asks, as many as can be answered
    void drop_asks();   // the waiting asks forgotten (another module)
    size_t waiting_asks() const { return backlog.size(); }
    uint64_t last_serial() const { return serial; } // the last set's or ask's
    // A read too long for an Answer (an items list): one at a time, answered
    // on a later block. False while one is pending.
    bool ask_long(const std::string& key);
    bool long_answer(std::string& out);
    // A read answered now, for a page script's getParam: waits for the
    // audio thread to make it, `wait` at most. Any thread but the audio
    // thread. False when it was not answered in time.
    bool get(const std::string& key, std::string& out, std::chrono::milliseconds wait);
    bool rendering() const; // the audio thread has rendered in the last 50 ms
    bool answer(Answer& out);
    LoadedModule* retired();          // a module the audio thread has let go: destroy it
    // A call into the module that took the audio thread `slow_us` or more:
    // what it was and how long, for the log.
    static constexpr uint32_t slow_us = 1000;
    // On a source's own thread, rendering ahead, only a stall that eats into
    // its 35 ms lead is worth telling.
    static constexpr uint32_t source_slow_us = 10000;
    struct Slow { char what[96] {}; uint32_t us = 0; };
    bool slow(Slow& out);

    // Audio thread.
    void note_on(int note, int velocity);
    void note_off(int note);
    void pressure(int note, int value);
    void midi(uint8_t status, uint8_t data1, uint8_t data2); // any message, as a pad's note goes
    void render(const AudioBlock& input, AudioBlock& output, float gain); // adds
    // Adds `frames` of the module's sound, as floats, for Melodee's engine
    // host (SchwungRunner): the module renders whole blocks of 128 frames,
    // as Schwung calls it, and a call for fewer takes them from the block
    // made last. The input goes to the device page apart (module_input()).
    void render_add(float* left, float* right, unsigned frames);
    bool live() const { return current != nullptr; }
    // Bypassed (Mute + push on its item, as Schwung's bypass): the module
    // still takes its notes and renders, so a tail rings on and nothing
    // jumps when it comes back, but none of it is heard.
    std::atomic<bool> bypassed {false};

private:
    struct Command {
        enum class Kind : uint8_t { Module, Set, SetLong, Ask } kind = Kind::Set;
        LoadedModule* module = nullptr;
        char key[key_size] {};
        char value[value_size] {};
        uint64_t serial = 0;
    };
    using Clock = std::chrono::steady_clock;
    bool apply(); // false: the module is now the other thread's to play
    void work();  // the source thread
    bool next_block(); // `block` filled with the module's next block (false: nothing, silence)
    void timed(Clock::time_point begun, const char* kind, const char* key, const char* value);

    static constexpr size_t answer_slots = 64;
    SpscRing<Command, 256> commands;
    SpscRing<Answer, answer_slots> answers;
    // The asks sent and not yet answered stay under what `answers` holds
    // (one slot less), so the audio thread always has room for an answer.
    std::deque<std::string> backlog; // the producer's: asks not sent yet
    size_t asked = 0, answered = 0;  // the producer's
    SpscRing<LoadedModule*, 8> retiring;
    SpscRing<Slow, 16> slows;
    // The long read: 0 none, 1 asked, 2 answered.
    std::atomic<int> long_state {0};
    char long_key[key_size] {};
    int long_length = 0;
    std::vector<char> long_buffer = std::vector<char>(65536);
    // The long set: 0 free, 1 sent (the playing thread's until applied).
    std::atomic<int> long_set_state {0};
    std::vector<char> long_set_buffer = std::vector<char>(65536);
    // The read answered now: as the long read, one caller at a time.
    std::mutex sync_lock;
    std::atomic<int> sync_state {0};
    char sync_key[key_size] {};
    int sync_length = 0;
    std::vector<char> sync_buffer = std::vector<char>(65536);
    std::atomic<int64_t> rendered_at {0}; // steady_clock, nanoseconds
    LoadedModule* current = nullptr; // the playing thread's
    uint64_t serial = 0; // the producer's
    // A source's thread, and what passes between it and the audio thread.
    enum : int { audio_thread_plays = 0, source_thread_plays = 1 };
    std::atomic<int> player {audio_thread_plays};
    struct Midi { uint8_t bytes[3] {}; };
    SpscRing<Midi, 64> source_midi; // the audio thread's pads, to a source
    using Block = std::array<int16_t, audio_frames * audio_channels>;
    static constexpr uint64_t ahead = 12; // 35 ms: webstream was seen to stall 22 ms
    SpscRing<Block, 16> source_blocks;
    std::atomic<uint64_t> made {0}, taken {0};
    std::atomic<bool> primed {false}, stopping {false};
    std::atomic<unsigned> late {0};
    std::thread source_thread;
    std::array<int16_t, audio_frames * audio_channels> block {};
    unsigned block_used = audio_frames; // render_add(): frames of `block` already handed out
};

// Audio thread, once a block before any module renders: the input, where a
// module reading the device page looks for it.
void module_input(const AudioBlock& input);

// What the app hears of its input this block, for module_input_heard(): the capture block (S32, null: silence), what
// a computer plays over USB-C (interleaved floats, null: none), the input source as the engine has it
// (melodee::InputSource, EngineHost::record_source()), whether the ADC is routed away from it
// (EngineHost::input_taken()), Input Config's gain as a factor, and the device's rate.
struct HeardInput {
    const int32_t* input = nullptr;
    const float* usb = nullptr;
    unsigned source = 0;
    bool taken = false;
    float gain = 1;
    unsigned rate = 0;
};
// Audio thread, once a block before anything renders, where the device leaves the input to the app
// (Device::app_input; else nothing): the input source as Melodee's Sample Record takes it (core's
// EngineHost::select_input(): the microphone's two sides averaged, one side of the rear inputs or USB-C on both, the
// gain), on the page as module_input() puts it. Modules run at 44.1 kHz and read it 128 frames at a time, a block of
// Melodee's at 44.1 kHz: whole and in order. At another rate, and for a source inside Melodee (Resample, a track),
// silence. Allocates nothing, waits for nothing.
void module_input_heard(const HeardInput& heard);
// Whether the input module_input() or module_input_heard() put on the page last is louder than IdleGate's quiet level
// (plugin/idle_gate.h), judged before it was made the page's 16 bits: a sound generator that reads it (module.json's "audio_in") is run while it is, asleep or not,
// from the block the input arrives in (module_plugin.cpp, wantsProcess()). Any thread; locks nothing.
bool module_input_loud();

// The calling thread plays modules (an audio thread, outside SynthPlayer: the plug-in kind, module_plugin.cpp): a
// module's log() writes nothing from it, and plays_modules() says so.
void module_audio_thread();

// What a module reads of Melodee's clock (get_bpm(), schwung_move_info()).
void set_module_tempo(float bpm);
// And of its transport (get_clock_status(), get_beat_position(), the
// move_info's playing, song beats and time signature): the audio thread's,
// once a block, atomics only.
void set_module_transport(bool playing, double beats, unsigned upper, unsigned lower);

} // namespace schwung
