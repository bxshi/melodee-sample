// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Schwung's modules as a plug-in kind of the rack (plugin/plugin_kinds.h), tagged as the device says (device.h: the
// Move's "MOVE"), registered by register_modules() before the app starts: the sound generators, audio effects and MIDI
// effects of the device's modules folder (Device::modules_root: on the Move /data/UserData/schwung/modules, on the MPC
// the card's Melodee/Schwung/modules), listed at the top of the PLUG-INS picker as one folder, Schwung, holding a
// folder for each kind there is a module of, each opened through the module host (module_host.*: Schwung's v2 API, as
// its Signal Chain loads one) and played as any plug-in, at 44.1 kHz as Schwung calls it (converted where the device
// runs at another rate): a PLUGIN track's instrument or an effect in a chain. A MIDI effect (midi_fx.h) goes in a
// track's MIDI FX slot alone, at the device's rate, and is listed only where the device has those slots
// (Device::midi_fx: the MPC's).
//
// What a module is given, through the app's device-neutral seams:
//   - its own pages, as Schwung's own screen code draws them (schwung_pages.*: its parameter pages, levels, knobs and
//     visible_if, its menu, presets, selectors, drawn canvas pages, My Presets, run in QuickJS from the device's
//     Schwung, Device::code_root): the plug-in's own screen (plugin/screen_source.h) at Schwung's 128 x 64, Stage's
//     PANEL or an effect's full page; the jog, click, Back (up a layer, then out) and the knobs handed over as
//     Schwung's shim hands them to its shadow UI;
//   - its presets as the plug-in's programs (PRESETS), its values on the cards (chain knobs first, as its box in the
//     Device View shows them);
//   - what the project keeps of it: each value, its preset, its whole state where it serves one, its drawn pages'
//     state and the user preset it is on (the plug-in's state, saved with the project);
//   - Melodee's tempo and transport (get_bpm(), get_clock_status(), the move_info), from the rack's play head; a MIDI
//     effect its clock, Start, Continue and Stop too, as Move's MIDI brings them to Signal Chain (midi_fx.h), and a
//     sound generator where the device plays them by it (Device::sounds_clocked: Breakbeat's breaks);
//   - its MIDI out (midi_send_external) where the device sends it (Device::send_midi: the Move's MIDI port).
//
//   - the Move's knob touches (Schwung's knob overlay) and pads on its pages, the pads its keyboard's keys while it
//     has them (they play nothing then), lit in its colours, the knob rings it lights; its screen reader's words,
//     said by Melodee's; its Module page's Swap Module, Remove Module and Auto Sample, done by Melodee's shell
//     (melodee-sample plugin/screen_source.h: ScreenLights, screenSaid(), ScreenAction);
//   - the names of its presets as each was loaded, kept with the project (a module names only the one it is on).
//
// Threads: the rack opens it on its own thread; one thread alone calls the module from then on, as Schwung's contract
// wants: the audio thread, or for a source (Webstream, Radio Garden: "midi_in": false) a thread of its own that
// renders about twelve blocks (35 ms) ahead, so a stall of its (a stream starting) is never the audio thread's, which
// takes the next finished block. Everything else reaches it through module_calls.h (queued values, reads answered by
// the next block); the rack's screen thread runs its pages; the rack destroys it off the audio thread. The audio input
// a module reads (its mapped page) is put there by the device's audio (the Move's SPI cycle: module_input()) or by
// the app (the MPC's: module_input_heard(), from MelodeeApp::render()).
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/midi_fx.h"
#include "melodee/schwung/module_calls.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/schwung_pages.h"
#include "melodee/plugin/idle_gate.h"
#include "melodee/plugin/note_output.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/plugin/timed_state.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <juce_graphics/juce_graphics.h>
#include <sample_screen.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <pthread.h>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

// A preset's number as a module gives it ("3", "3.0"); -1: not one.
int preset_number(const std::string& text) {
    char* end = nullptr;
    const double number = std::strtod(text.c_str(), &end);
    return !text.empty() && end && *end == 0 && number >= 0 && number < 1e6 && number == std::floor(number) ? int(number) : -1;
}

std::string modules_root() { return schwung::device().modules_root(); }

// The Move's controls as Schwung's shim hands them to its shadow UI, by the numbers its code reads: the jog (a
// relative CC), its click and Back (pressed and let go), and the eight knobs (relative CCs, the first here).
constexpr uint8_t main_knob_cc = 14, main_push_cc = 3, back_cc = 51, knob_first_cc = 71;

// The modules a Swap from a module's own Module page may pick, for Schwung's picker (JSON: [{id, name, abbrev,
// component_type, subcategory}]): the sound generators, the audio effects or the MIDI effects of the install (its
// `folder`), read again as Schwung scans at each opening, those Melodee can load (API 2; a MIDI effect's table says
// its own), each with what its module.json declares of what the picker reads.
std::string swappable_modules(const std::string& folder) {
    auto declared = [](const juce::var& value) { return value.isVoid() || value.isUndefined() ? juce::String() : value.toString(); };
    juce::Array<juce::var> list;
    const std::string root = modules_root();
    for (const auto& info : root.empty() ? std::vector<schwung::ModuleInfo> {} : schwung::scan_modules(root, folder)) {
        if (info.api != 2 && folder != "midi_fx") continue;
        const auto manifest = juce::JSON::parse(juce::String::fromUTF8(info.manifest.c_str()));
        auto type = manifest["component_type"];
        if (type.isVoid() || type.isUndefined()) type = manifest["capabilities"]["component_type"];
        auto* one = new juce::DynamicObject();
        one->setProperty("id", juce::String::fromUTF8(info.id.c_str()));
        one->setProperty("name", juce::String::fromUTF8(info.name.c_str()));
        one->setProperty("abbrev", declared(manifest["abbrev"]));
        one->setProperty("component_type", declared(type));
        one->setProperty("subcategory", declared(manifest["subcategory"]));
        list.add(juce::var(one));
    }
    return juce::JSON::toString(juce::var(list), true).toStdString();
}

// The module whose folder is `path` (a sound generator, an audio effect or a MIDI effect), from Schwung's own scan of
// its folder; `kind` that folder's name.
bool find_module(const std::string& path, schwung::ModuleInfo& out, std::string& kind) {
    std::error_code e;
    if (!fs::is_regular_file(fs::path(path) / "module.json", e)) return false;
    const fs::path folder = fs::path(path).parent_path();
    kind = folder.filename().string();
    if (kind != "sound_generators" && kind != "audio_fx" && kind != "midi_fx") return false;
    for (auto& info : schwung::scan_modules(folder.parent_path().string(), kind)) {
        if (!fs::equivalent(info.dir.empty() ? fs::path(info.dsp).parent_path() : fs::path(info.dir), path, e)) continue;
        out = std::move(info);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the module as a plug-in

// One module as a juce::AudioPluginInstance, so the rack's PluginHandle plays it as any plug-in, and as a
// ScreenSource, so its pages are its own screen; a MIDI effect a NoteSender, so a MIDI FX slot takes its notes; its
// state read by a time (TimedState), so a save never waits on its pages.
class SchwungModule final : public juce::AudioPluginInstance, public melodee::ScreenSource, public melodee::NoteSender,
                            public melodee::TimedState {
public:
    // `rate`: a MIDI effect's, the device's (its tick() is told it).
    SchwungModule(std::unique_ptr<schwung::LoadedModule> loaded, bool is_instrument, double rate = 44100.0)
        : AudioPluginInstance(buses(is_instrument, loaded->midi_api != nullptr)),
          module(std::move(loaded)), instrument(is_instrument), source(is_instrument && module->source), midi_fx(module->midi_api != nullptr),
          hears_input(is_instrument && module->declared("audio_in") == "true"), pages_possible(!schwung::SchwungPages::shared_folder().empty()), device_rate(rate) {
        if (midi_fx) notes_fx.reset(new MidiFx {schwung::MidiFxPlayer(*module->midi_api, module->instance), {}});
        // Its values as hosted parameters: the knobs on its box in the Device View first (Schwung's chain editor),
        // then the rest in the module's order; a selector (set first, from its list) and an action are not values.
        std::vector<size_t> order;
        for (const auto& key : module->chain_knobs())
            for (size_t n = 0; n < module->params.size(); ++n)
                if (module->params[n].key == key && std::find(order.begin(), order.end(), n) == order.end()) order.push_back(n);
        for (size_t n = 0; n < module->params.size(); ++n)
            if (std::find(order.begin(), order.end(), n) == order.end()) order.push_back(n);
        for (size_t n : order) {
            const auto& p = module->params[n];
            if (p.selector || p.trigger()) continue;
            addHostedParameter(std::make_unique<Parameter>(*this, n));
        }
        for (size_t n = 0; n < module->params.size(); ++n)
            if (!module->preset_param.empty() && module->params[n].key == module->preset_param) preset_index = int(n);
        if (!module->preset_name_param.empty() && module->preset_name.empty()) module->preset_name = module->get_now(module->preset_name_param);
        if (!module->preset_name.empty()) preset_names[module->preset] = module->preset_name;
        values_preset.store(module->preset, std::memory_order_relaxed); // its values as it opened: that preset's
        if (source) ahead = std::thread([this] { render_ahead(); });
    }
    ~SchwungModule() override {
        stopping.store(true, std::memory_order_relaxed);
        if (ahead.joinable()) ahead.join(); // a source's thread, before anything it calls goes
        std::lock_guard<std::timed_mutex> held(busy);
        pages.reset(); // its QuickJS before the module it reads
    }

    const juce::String getName() const override { return juce::String::fromUTF8(module->info().name.c_str()); }
    void fillInPluginDescription(juce::PluginDescription& d) const override {
        d.name = d.descriptiveName = getName();
        d.pluginFormatName = "Schwung";
        d.category = instrument ? "Instrument" : midi_fx ? "MIDI Effect" : "Effect";
        d.manufacturerName = "Schwung";
        d.version = midi_fx ? "1" : "2";
        d.fileOrIdentifier = juce::String::fromUTF8(module->info().dir.c_str());
        d.isInstrument = instrument;
        d.numInputChannels = instrument || midi_fx ? 0 : 2;
        d.numOutputChannels = midi_fx ? 0 : 2;
    }
    void prepareToPlay(double rate, int) override { // the rack's thread, before it plays
        if (midi_fx && rate > 0) device_rate = rate;
        if (rate > 0) sound_rate = rate;
    }
    void releaseResources() override {}
    // An effect's: Schwung has no way to ask a module for its tail, so the rack's IdleGate holds it awake as long as
    // any effect that cannot say (plugin/idle_gate.h), and a delay's echo or a reverb's tail longer than half a second
    // is not cut off in the gap. Only the IdleGate reads it: a bounce or a print ends on silence, not on a tail.
    double getTailLengthSeconds() const override { return instrument ? 2.0 : midi_fx ? 0.0 : melodee::IdleGate::unknown_tail_seconds; }
    bool acceptsMidi() const override { return instrument || midi_fx || (module->fx_api && module->fx_api->on_midi); }
    bool producesMidi() const override { return midi_fx; }
    bool isMidiEffect() const override { return midi_fx; }
    bool sendsNotes() const override { return midi_fx; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }

    // ------------------------------------------------ its presets, as programs
    // Numbered as the module numbers them; each named as the module named it when it was on it (its preset_name: a
    // module names only the preset it is on), remembered and kept with the project, the others by their number.
    // Picked: set on its next block, then its name and every value read back.
    int getNumPrograms() override {
        std::lock_guard<std::timed_mutex> held(busy);
        return module->preset_param.empty() ? 1 : std::max(1, preset_count());
    }
    int getCurrentProgram() override {
        std::lock_guard<std::timed_mutex> held(busy);
        return module->preset_param.empty() ? 0 : std::max(0, module->preset);
    }
    void setCurrentProgram(int program) override {
        if (module->preset_param.empty() || program < 0) return;
        std::lock_guard<std::timed_mutex> held(busy);
        // Kept as it before it is set, answered or not: a save meanwhile (stateBy()) lists it among the values as they
        // are, beside the preset they were read for, so the project opens on it as the card names it.
        if (Parameter* own = hosted(module->preset_param)) own->mirror(std::to_string(program));
        calls.set(*module, module->preset_param, std::to_string(program));
        module->preset = program;
        if (!read_back()) preset_sent.store(true, std::memory_order_release); // its values read back at the next save
    }
    const juce::String getProgramName(int program) override {
        std::lock_guard<std::timed_mutex> held(busy);
        if (module->preset_param.empty()) return {};
        if (program == module->preset && !module->preset_name.empty()) return juce::String::fromUTF8(module->preset_name.c_str());
        if (auto known = preset_names.find(program); known != preset_names.end()) return juce::String::fromUTF8(known->second.c_str());
        return "Preset " + juce::String(program + 1);
    }
    void changeProgramName(int, const juce::String&) override {}

    // ------------------------------------------------ what the project keeps
    // JSON: every value as set_param() takes it, the preset those values were read for, its whole state where it serves
    // one (a user preset's kind), its drawn pages' state and the user preset record (Schwung's My Presets). Read for a
    // save, an autosave, a freeze or a copy: 200 ms at most (stateBy()).
    void getStateInformation(juce::MemoryBlock& out) override { stateBy(out, Clock::now() + std::chrono::milliseconds(200), true); }
    // The rack's, all of a project's by one time (plugin/timed_state.h). Whole: all of it read now. Late, where it could
    // not all be read by `until`, and given all the same (never none where one was known):
    //  - another thread holds the module (its pages waiting on the network, a preset being set): the last whole state it
    //    gave or was given (the one it was opened with counts), with its values as they are now (its parameters' own,
    //    a card turned meanwhile included);
    //  - its own state (its "state") not answered by then: the last it gave or was given;
    //  - a preset picked since not read back: its values as they are now.
    // A preset picked since the values were read back is the newer one among them, the one they were read for kept as
    // the preset beside them: opened again, the values go first and the newer preset over them (setStateInformation()),
    // so the two agree, as the module had them. Its own state answered empty in time is none; over Schwung's 64 KB it
    // is the last kept, and the read counts as whole (it never will be read: asked again, the same). Each said once in
    // the log, by the module and the reason, whoever reads it (never the audio thread).
    melodee::StateRead stateBy(juce::MemoryBlock& out, Clock::time_point until, bool wait) override {
        std::unique_lock<std::timed_mutex> held(busy, std::defer_lock);
        if (!(wait ? held.try_lock_until(until) : held.try_lock())) {
            if (!wait) return melodee::StateRead::Held;
            bool kept = false;
            const auto text = kept_with_values_now(kept);
            say(said_late, "was not read in time", kept ? "the last kept is saved" : "its values alone are saved");
            out.replaceAll(text.data(), text.size());
            return melodee::StateRead::Late;
        }
        bool whole = true;
        // A preset picked since (on its card, set in its block; or on its pages, a state loaded, not yet drawn): every
        // value read back first, so the values kept are those it plays with that preset, and the preset kept is that one.
        if ((preset_sent.exchange(false, std::memory_order_acq_rel) || stale) && !read_back(until)) {
            preset_sent.store(true, std::memory_order_release);
            whole = false;
        }
        auto* kept = new juce::DynamicObject();
        kept->setProperty("values", values_now());
        if (!module->preset_param.empty()) kept->setProperty("preset", values_preset.load(std::memory_order_relaxed));
        if (instrument) {
            bool too_long = false;
            const auto state = calls.get(*module, "state", std::chrono::milliseconds(200), &too_long, until);
            const char* then = known_state.empty() ? "saved without it" : "the last kept is saved";
            if (state && !too_long) known_state = *state; // an empty answer: it has none now
            else if (too_long) say(said_large, "is over 64 KB", then);
            else {
                say(said_late, "was not read in time", then);
                whole = false;
            }
            if (!known_state.empty()) kept->setProperty("state", juce::String::fromUTF8(known_state.c_str()));
        }
        if (pages) { kept_pages = pages->page_states(); kept_record = pages->preset_record(); }
        if (!kept_pages.empty()) kept->setProperty("pages", juce::String::fromUTF8(kept_pages.c_str()));
        if (!kept_record.empty()) kept->setProperty("record", juce::String::fromUTF8(kept_record.c_str()));
        if (!preset_names.empty()) {
            auto* names = new juce::DynamicObject();
            for (const auto& [n, name] : preset_names) names->setProperty(juce::Identifier(juce::String(n)), juce::String::fromUTF8(name.c_str()));
            kept->setProperty("names", juce::var(names));
        }
        const auto text = juce::JSON::toString(juce::var(kept), true).toStdString();
        {
            std::lock_guard<std::mutex> held_kept(kept_lock);
            last_kept = text;
        }
        out.replaceAll(text.data(), text.size());
        return whole ? melodee::StateRead::Whole : melodee::StateRead::Late;
    }
    // Back as kept: its preset first (it sets every value), its state, its selectors, then each value, the preset
    // among them not set again (it would undo those after it). The preset among the values is the one it played: a
    // project saved before a preset picked on its card was read back (melodee-move's, and Melodee's before) keeps the
    // one before as its preset and the values as read before the newer one was picked, so there the values go first
    // and the newer preset over them, then its state, as the module played them, and what it then has is read back.
    // Its pages start again with their kept state on the next draw. Lines of key=value (the first cut's) are taken too.
    void setStateInformation(const void* data, int size) override {
        std::lock_guard<std::timed_mutex> held(busy);
        const std::string text(static_cast<const char*>(data), size_t(std::max(size, 0)));
        if (!text.empty()) {
            std::lock_guard<std::mutex> held_kept(kept_lock);
            last_kept = text;
        }
        std::vector<std::pair<std::string, std::string>> values;
        juce::var kept;
        int preset = -1;                  // the preset kept
        std::optional<std::string> state; // its whole state, where it kept one
        if (!text.empty() && text[0] == '{' && juce::JSON::parse(juce::String::fromUTF8(text.c_str()), kept).wasOk() && kept.isObject()) {
            if (kept.hasProperty("preset")) preset = int(kept["preset"]);
            if (kept.hasProperty("state")) state = kept["state"].toString().toStdString();
            if (auto* object = kept["values"].getDynamicObject())
                for (const auto& v : object->getProperties()) values.emplace_back(v.name.toString().toStdString(), v.value.toString().toStdString());
            kept_pages = kept["pages"].toString().toStdString();
            kept_record = kept["record"].toString().toStdString();
            if (auto* names = kept["names"].getDynamicObject())
                for (const auto& n : names->getProperties())
                    if (const int at = n.name.toString().getIntValue(); at >= 0) preset_names[at] = n.value.toString().toStdString();
        } else {
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line))
                if (auto at = line.find('='); at != std::string::npos) values.emplace_back(line.substr(0, at), line.substr(at + 1));
        }
        known_state = state.value_or(std::string()); // what it was given, none where none was, until it gives another
        const bool presets = !module->preset_param.empty();
        int listed = -1; // the preset among the values
        for (const auto& [key, value] : values)
            if (presets && key == module->preset_param) listed = preset_number(value);
        const int played = listed >= 0 ? listed : preset;
        const bool older = presets && preset >= 0 && listed >= 0 && listed != preset;
        auto set_preset = [&] {
            if (presets && played >= 0) {
                module->preset = played;
                calls.set(*module, module->preset_param, std::to_string(played));
                if (Parameter* own = hosted(module->preset_param)) own->mirror(std::to_string(played));
            }
            if (state) calls.set(*module, "state", *state);
        };
        if (presets && played >= 0) // the values set are those of the preset kept, until read back under the newer one
            values_preset.store(older ? preset : played, std::memory_order_relaxed);
        if (!older) set_preset();
        for (int selectors = 1; selectors >= 0; --selectors)
            for (const auto& [key, value] : values) {
                const schwung::ModuleParam* p = module->param(key);
                if (!p || p->selector != bool(selectors) || (presets && key == module->preset_param)) continue;
                Parameter* own = hosted(key);
                if (own && !older) {
                    own->set_text(value); // set in its next block, after the preset
                } else {
                    calls.set(*module, key, value); // now (before the preset, where it goes after)
                    if (own) own->mirror(value);
                }
            }
        if (older) {
            set_preset();
            if (!read_back()) preset_sent.store(true, std::memory_order_release); // read back at the next save
        }
        if (!module->preset_name_param.empty())
            if (auto name = calls.get(*module, module->preset_name_param, std::chrono::milliseconds(100)); name && !name->empty()) {
                module->preset_name = *name;
                preset_names[module->preset] = *name;
            }
        pages.reset(); // started again, with what was kept
        pages_failed = false;
    }

    // ------------------------------------------------ the audio thread
    // Melodee's tempo and transport told first (the modules read them through the host table); then, unless a caller
    // holds the module now (silence then, an effect's input passed on, its notes kept for the next block: KeptNotes),
    // the values set since, the notes kept, the notes, and whole 128-frame blocks of the module (an instrument's handed
    // out as the engine asks for them), or the effect over the frames given.
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        schwung::module_audio_thread();
        if (auto* head = getPlayHead())
            if (auto at = head->getPosition()) {
                if (auto bpm = at->getBpm()) schwung::set_module_tempo(float(*bpm));
                const auto signature = at->getTimeSignature().orFallback(juce::AudioPlayHead::TimeSignature {});
                schwung::set_module_transport(at->getIsPlaying(), at->getPpqPosition().orFallback(0.0), unsigned(std::max(1, signature.numerator)),
                                          unsigned(std::max(1, signature.denominator)));
            }
        if (source) { play_ahead(buffer, midi); return; }
        if (midi_fx) { play_notes(buffer, midi); return; }
        if (!calls.begin(*module)) {
            if (instrument) buffer.clear();
            for (const auto meta : midi) kept_notes.keep(meta.data, meta.numBytes);
            notes_kept.store(kept_notes.any(), std::memory_order_relaxed);
            return;
        }
        void* instance = module->instance;
        set_values();
        auto note = [&](const uint8_t* data, int size) {
            if (module->api && module->api->on_midi) module->api->on_midi(instance, data, size, 0);
            else if (module->fx_api && module->fx_api->on_midi) module->fx_api->on_midi(instance, data, size, 0);
        };
        // Move's clock and transport, where the device plays sound generators by them: the change first, each pulse
        // before the block of the module's it falls in is made (the rest of the buffer's at its end).
        const bool clocked = instrument && module->api && module->api->on_midi && schwung::device().sounds_clocked;
        if (clocked) {
            schwung::MidiFxTransport now;
            if (auto* head = getPlayHead())
                if (auto at = head->getPosition()) {
                    now.playing = at->getIsPlaying();
                    now.quarters = at->getPpqPosition().orFallback(0.0);
                    now.bpm = at->getBpm().orFallback(120.0);
                }
            if (const uint8_t change = sound_clock.begin(unsigned(std::max(buffer.getNumSamples(), 0)), sound_rate, now))
                module->api->on_midi(instance, &change, 1, 0);
        }
        auto pulses_to = [&](long last) {
            unsigned at;
            while (clocked && sound_clock.next(last, at)) module->api->on_midi(instance, &schwung::TransportClock::pulse, 1, 0);
        };
        if (kept_notes.any()) { // what came while a caller held it, first
            kept_notes.play(note);
            notes_kept.store(false, std::memory_order_relaxed);
        }
        for (const auto meta : midi) {
            const auto m = meta.getMessage();
            const int size = std::min(m.getRawDataSize(), 3);
            if (size <= 0 || m.getRawData()[0] >= 0xf0) continue;
            note(m.getRawData(), size);
        }
        const int frames = buffer.getNumSamples();
        float* left = buffer.getWritePointer(0);
        float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : left;
        constexpr float scale = 1.0f / 32768.0f;
        if (instrument && module->api) {
            for (int f = 0; f < frames; ++f) {
                if (used >= app_frames) {
                    pulses_to(f + long(app_frames) - 1);
                    module->api->render_block(instance, made.data(), int(app_frames));
                    used = 0;
                }
                left[f] = made[2 * used] * scale;
                right[f] = made[2 * used + 1] * scale;
                ++used;
            }
            pulses_to(frames - 1);
        } else if (module->fx_api) {
            for (int at = 0; at < frames; at += int(app_frames)) {
                const int n = std::min(frames - at, int(app_frames));
                for (int f = 0; f < n; ++f) {
                    made[2 * f] = int16_t(std::clamp(left[at + f] * 32767.0f, -32768.0f, 32767.0f));
                    made[2 * f + 1] = int16_t(std::clamp(right[at + f] * 32767.0f, -32768.0f, 32767.0f));
                }
                module->fx_api->process_block(instance, made.data(), n);
                for (int f = 0; f < n; ++f) { left[at + f] = made[2 * f] * scale; right[at + f] = made[2 * f + 1] * scale; }
            }
        }
        calls.end();
    }

    // ------------------------------------------------ its own screen: Schwung's pages
    bool hasScreen() const override { return pages_possible; }
    void screenSize(uint32_t, uint32_t& width, uint32_t& height) const override {
        width = schwung::SchwungDisplay::width;
        height = schwung::SchwungDisplay::height;
    }
    // A frame: Schwung's ticks since the last, then its screen, all of it. Shown anew (another page was in view
    // since), Schwung's pages start over, as its host makes a new controller on every entry.
    bool screenDraw(const sample_screen_frame& frame, bool& changed) override {
        std::unique_lock<std::timed_mutex> held(busy, std::try_to_lock);
        if (!held.owns_lock()) return false;
        shift.store(frame.shift != 0, std::memory_order_relaxed);
        if (frame.redraw_all) entered = false;
        changed = frame.redraw_all != 0;
        drawn_at = Clock::now();
        if (!ready()) {
            for (uint32_t y = 0; y < frame.height; ++y) std::fill(frame.pixels + y * frame.stride, frame.pixels + y * frame.stride + frame.width, 0u);
            return true;
        }
        if (!entered) enter_pages();
        if (stale || preset_sent.exchange(false, std::memory_order_acq_rel)) read_back();
        if (outside_set.exchange(false, std::memory_order_acq_rel)) pages->revalue(); // a card turned it: shown so
        let_go_knobs(false);
        juce::Graphics g(image);
        pages->frame(g);
        note_left();
        follow_knobs();
        publish();
        const auto& lit = pages->screen().pixels;
        for (uint32_t y = 0; y < frame.height && y < uint32_t(schwung::SchwungDisplay::height); ++y)
            for (uint32_t x = 0; x < frame.width && x < uint32_t(schwung::SchwungDisplay::width); ++x) {
                const uint32_t colour = lit[size_t(y) * schwung::SchwungDisplay::width + x] ? 0xffffffu : 0u;
                uint32_t& to = frame.pixels[size_t(y) * frame.stride + x];
                if (to != colour) { to = colour; changed = true; }
            }
        ++frames_drawn;
        return true;
    }
    bool screenInput(const sample_screen_input& input, bool& used) override {
        melodee::ScreenInput in;
        in.key = melodee::ScreenKey(std::min<uint32_t>(input.kind, uint32_t(melodee::ScreenKey::Erase)));
        in.value = input.value;
        in.shift = input.shift != 0;
        return screenEvent(in, used);
    }
    // The Move's controls as Schwung's shim hands them to its shadow UI: the jog a relative CC a detent, the click
    // and Back pressed and let go, a knob a relative CC a detent (all eight).
    // Back used: it went up a layer; unused: Schwung's pages were at their top, and the shell leaves them.
    // A device's own (Device::knob_sets, the MPC's): Up is Back while the pages are below their top, else nothing;
    // Step (Minus / Plus) the next or the last set of three knobs of what is shown, past its last (before its first)
    // or with none a detent of the jog: at the top the next page (the one before, on its last set), below it a row or
    // the drawn page's own; Pot a pot over the set in hand,
    // its knob touched while it moves (let go a second after: let_go_knobs()) and turned by its detents.
    bool screenEvent(const melodee::ScreenInput& in, bool& used) override {
        std::unique_lock<std::timed_mutex> held(busy, std::try_to_lock);
        if (!held.owns_lock()) return false;
        shift.store(in.shift, std::memory_order_relaxed);
        used = false;
        if (!ready()) { used = in.key != melodee::ScreenKey::Back; return true; }
        if (!entered) enter_pages();
        auto cc = [&](uint8_t number, uint8_t value) { pages->midi(0xb0, number, value); };
        auto detents = [&](uint8_t number, int delta) {
            for (int n = 0; n < std::min(std::abs(delta), 16); ++n) cc(number, delta > 0 ? 1 : 127);
        };
        const bool own = schwung::device().knob_sets;
        // The encoder or Minus / Plus at the pages' top: the pots' touches end. Below it (a list a pot opened) they go
        // on, to end a second after the pot rests (a file list loads then); B1 leaves such a list as it was, and a
        // touch whose knob is not there after it ends with the view's change (follow_knobs()).
        if (own && (in.key == melodee::ScreenKey::Wheel || in.key == melodee::ScreenKey::Step) && !pages->status().deep) let_go_knobs(true);
        switch (in.key) {
        case melodee::ScreenKey::Wheel: detents(main_knob_cc, in.value); used = true; break;
        case melodee::ScreenKey::Up: // the device's key up a level: Back below the top, nothing at it
            if (!own || !pages->status().deep) break;
            cc(back_cc, 127);
            cc(back_cc, 0);
            used = true;
            break;
        case melodee::ScreenKey::Step: {
            if (!own || !in.value) break;
            used = true;
            const int way = in.value > 0 ? 1 : -1;
            // The sets of what is shown first (a knob page, a drawn page, entered or not); past its last (before its
            // first), or with no knobs, the jog's: the next page at the top, a row or the page's own below it.
            int next = int(knob_set) + way;
            while (next >= 0 && next < 3 && !set_used(unsigned(next))) next += way;
            if (next >= 0 && next < 3) { knob_set = unsigned(next); break; }
            const bool deep_now = pages->status().deep;
            const std::string was = pages->status().at;
            last_set_wanted = !deep_now && way < 0; // the page before lands on its last set
            detents(main_knob_cc, way);
            if (pages->status().at == was) last_set_wanted = false; // no page before: nothing to land on
            break;
        }
        case melodee::ScreenKey::Pot: {
            const unsigned knob = knob_set * 3 + in.index;
            const auto& knobs = pages->status().knobs;
            if (!own || in.index >= 3 || knob >= 8 || knob >= knobs.size() || !knobs[knob].on) break;
            if (!touching[knob]) { pages->midi(0x90, uint8_t(knob), 127); touching[knob] = true; }
            touched_at[knob] = touch_now();
            if (in.value) detents(uint8_t(knob_first_cc + knob), in.value);
            used = true;
            break;
        }
        case melodee::ScreenKey::Push:
            cc(main_push_cc, 127);
            cc(main_push_cc, 0);
            used = true;
            break;
        case melodee::ScreenKey::Back: // up a layer; at the top, a later frame says it is out (screenLeft())
            cc(back_cc, 127);
            cc(back_cc, 0);
            used = true;
            break;
        case melodee::ScreenKey::Knob:
            if (in.index < 8 && in.value) { detents(uint8_t(knob_first_cc + in.index), in.value); used = true; }
            break;
        case melodee::ScreenKey::Touch: // its knob overlay: the touch as the Move sends it, a note 0-7
            if (in.index < 8) { pages->midi(in.value ? 0x90 : 0x80, in.index, in.value ? 127 : 0); used = true; }
            break;
        case melodee::ScreenKey::Pad: // a pad as a note (68-99), as the shim forwards it: its keyboard's key, a page's pad
            if (in.index < 32) {
                pages->midi(in.value ? 0x90 : 0x80, uint8_t(68 + in.index), uint8_t(std::clamp<int32_t>(in.value, 0, 127)));
                used = true;
            }
            break;
        case melodee::ScreenKey::Pressure:
            if (in.index < 32) { pages->midi(0xa0, uint8_t(68 + in.index), uint8_t(std::clamp<int32_t>(in.value, 0, 127))); used = true; }
            break;
        default: break;
        }
        follow_knobs();
        publish();
        redraw.store(true, std::memory_order_release);
        ++inputs_taken;
        return true;
    }
    // The name its pages asked for (ScreenAction::Kind::Name), typed on the device's naming screen or cancelled.
    bool screenText(const std::string& text, bool cancelled) override {
        std::unique_lock<std::timed_mutex> held(busy, std::try_to_lock);
        if (!held.owns_lock()) return false;
        if (!pages) return true; // started over since: nothing waits for it
        pages->text_entered(text, cancelled);
        follow_knobs();
        publish();
        redraw.store(true, std::memory_order_release);
        return true;
    }
    // Back at the top of Schwung's pages, seen on a frame since the last call: out to the Device View. Shown
    // again, they start over.
    bool screenLeft() override { return left.exchange(false, std::memory_order_acq_rel); }
    // K1-K3 on a device that turns them as values (not handed to the page): the first three of its box's knobs; a
    // device that takes a page's knobs a set at a time (Device::knob_sets), the values of the set in hand.
    bool screenControls(std::array<int, 3>& indices) override {
        if (schwung::device().knob_sets) {
            std::lock_guard<std::mutex> held(shown_lock);
            indices = set_params;
            return true;
        }
        indices = {-1, -1, -1};
        const auto keys = module->chain_knobs();
        for (size_t k = 0; k < 3 && k < keys.size(); ++k)
            if (Parameter* own = hosted(keys[k])) indices[k] = own->getParameterIndex();
        return true;
    }
    // Schwung's pages tick: drawn again while in view, about 25 times a second (a picture unchanged goes nowhere).
    bool takeRedraw() override {
        return redraw.exchange(false, std::memory_order_acq_rel) || Clock::now() - drawn_at > std::chrono::milliseconds(40);
    }
    uint32_t screenKeys() const override {
        return melodee::screen_key_back | melodee::screen_key_knobs | (pads_taken.load(std::memory_order_acquire) ? melodee::screen_key_pads : 0u)
             | (deep.load(std::memory_order_acquire) ? melodee::screen_key_up : 0u)
             | (schwung::device().knob_sets ? melodee::screen_key_sets : 0u);
    }
    bool screenKnobs(melodee::ScreenKnobs& out) const override {
        if (!schwung::device().knob_sets) return false;
        std::lock_guard<std::mutex> held(shown_lock);
        out = shown_knobs;
        return true;
    }
    bool screenLights(melodee::ScreenLights& out) const override {
        std::lock_guard<std::mutex> held(shown_lock);
        out = shown_lights;
        return lights_any;
    }
    uint32_t screenSaid(std::string& out) const override {
        std::lock_guard<std::mutex> held(shown_lock);
        out = said;
        return said_serial;
    }
    bool screenAction(melodee::ScreenAction& out) override {
        std::lock_guard<std::mutex> held(shown_lock);
        if (actions.empty()) return false;
        out = std::move(actions.front());
        actions.erase(actions.begin());
        return true;
    }
    // Run for a call or a value waiting for it; and a sound generator that reads the device's input (module.json's
    // "audio_in": Belt In, Smack In) while that input is louder than IdleGate's quiet level, so the rack wakes it in the
    // block the input arrives in and lets it sleep again once both are quiet. An effect hears its input in its block.
    // A source (Webstream, Radio Garden) always, while it is open: it reads its stream only as it renders, so one
    // silent for a while (connecting, buffering) would never sound again if it slept.
    bool wantsProcess() const override {
        return source || notes_kept.load(std::memory_order_relaxed) || calls.pending() || dirty_any.load(std::memory_order_acquire)
            || (hears_input && schwung::module_input_loud());
    }

    // For --melodee-plugin-open: frames drawn and inputs taken; and what it says of the play head it was given (its
    // "bpm" and "clock", where it answers them: the stand-in synth does) and how much modules sent out (the device's
    // count: on the Move, onto its MIDI port).
    unsigned frames_drawn = 0, inputs_taken = 0;
    std::string report() {
        std::lock_guard<std::timed_mutex> held(busy);
        const auto answers = calls.get(*module, std::vector<std::string> {"bpm", "clock"}, std::chrono::milliseconds(100));
        auto shown = [](const std::optional<std::string>& a) { return a && !a->empty() ? *a : std::string("-"); };
        return "bpm=" + shown(answers[0]) + ",clock=" + shown(answers[1]) + ",midi_out=" + std::to_string(schwung::device().midi_sent()) +
               ",late=" + std::to_string(late.load(std::memory_order_relaxed));
    }

private:
    static constexpr unsigned app_frames = 128; // as Schwung calls a module
    // A module parameter as a 0..1 one: its value worked out as ModuleParam does, its text what set_param() takes.
    class Parameter final : public AudioPluginInstance::HostedParameter {
    public:
        Parameter(SchwungModule& owner, size_t n) : index(n), owner(owner) { value.store(float(param().fraction()), std::memory_order_relaxed); }
        float getValue() const override { return value.load(std::memory_order_relaxed); }
        void setValue(float v) override {
            value.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
            dirty.store(true, std::memory_order_release);
            owner.dirty_any.store(true, std::memory_order_release);
        }
        float getDefaultValue() const override { return float(param().fraction()); }
        juce::String getName(int length) const override {
            const auto& p = param();
            return juce::String::fromUTF8((p.label.empty() ? p.name : p.label).c_str()).substring(0, length);
        }
        juce::String getLabel() const override { return juce::String::fromUTF8(param().unit.c_str()); }
        juce::String getParameterID() const override { return juce::String::fromUTF8(param().key.c_str()); }
        bool isDiscrete() const override { return param().kind != schwung::ModuleParam::Kind::Float; }
        int getNumSteps() const override {
            const auto& p = param();
            if (p.kind == schwung::ModuleParam::Kind::Enum) return std::max(2, int(p.options.size()));
            if (p.kind == schwung::ModuleParam::Kind::Int) return std::max(2, int(p.max - p.min) + 1);
            return AudioProcessorParameter::getDefaultNumParameterSteps();
        }
        juce::String getText(float v, int length) const override { return juce::String::fromUTF8(at(v).shown().c_str()).substring(0, length); }
        float getValueForText(const juce::String&) const override { return getValue(); }
        std::string text_now() const { return at(getValue()).text(); }
        // The same as text_now(), written into `out`: the audio thread's, nothing made on the heap.
        void text_into(char* out, size_t size) const {
            const auto& p = param();
            const double v = getValue();
            if (p.kind == schwung::ModuleParam::Kind::Enum) {
                const size_t count = std::max<size_t>(p.options.size(), 1);
                const size_t n = size_t(std::clamp<long>(std::lround(v * double(count - 1)), 0, long(count) - 1));
                if (p.options_as_string && n < p.options.size()) std::snprintf(out, size, "%s", p.options[n].c_str());
                else std::snprintf(out, size, "%zu", n);
            } else if (p.kind == schwung::ModuleParam::Kind::Int) {
                std::snprintf(out, size, "%ld", std::lround(p.min + v * (p.max - p.min)));
            } else {
                std::snprintf(out, size, "%.6g", p.min + v * (p.max - p.min));
            }
        }
        void set_text(const std::string& text) { setValue(fraction_of(text)); }
        // What the module now holds (its pages set it, a preset or a state changed it): shown and kept, not sent. A
        // value turned and not yet set on the module (dirty) is newer than any answer: kept.
        void mirror(const std::string& text) {
            if (!dirty.load(std::memory_order_acquire)) value.store(fraction_of(text), std::memory_order_relaxed);
        }
        std::atomic<bool> dirty {false};
        const size_t index;

    private:
        const schwung::ModuleParam& param() const { return owner.module->params[index]; }
        float fraction_of(const std::string& text) const {
            auto p = param();
            p.take(text);
            return float(p.fraction());
        }
        schwung::ModuleParam at(float v) const { // the parameter at `v` (0..1) of its range
            auto p = param();
            if (p.kind == schwung::ModuleParam::Kind::Enum) p.value = std::round(v * std::max<double>(0, double(p.options.size()) - 1));
            else {
                p.value = p.min + double(v) * (p.max - p.min);
                if (p.kind == schwung::ModuleParam::Kind::Int) p.value = std::round(p.value);
            }
            return p;
        }
        SchwungModule& owner;
        std::atomic<float> value {0};
    };

    // The values turned since (the rack's, the cards'), set on the module: the thread that plays it, in its block.
    // Its pages are told on their next frame (outside_set: they read their page again).
    void set_values() {
        if (!dirty_any.exchange(false, std::memory_order_acq_rel)) return;
        void* instance = module->instance;
        for (auto* p : getParameters())
            if (auto* own = dynamic_cast<Parameter*>(p); own && own->dirty.exchange(false, std::memory_order_acq_rel)) {
                char text[96];
                own->text_into(text, sizeof text);
                if (module->set_param) module->set_param(instance, module->params[own->index].key.c_str(), text);
                if (int(own->index) == preset_index) preset_sent.store(true, std::memory_order_release); // read back after
                outside_set.store(true, std::memory_order_release);
            }
    }

    // A MIDI effect's block (midi_fx.h): no audio; the notes in, in frame order, with the play head's transport, then
    // what it sent in their place. A block it cannot be called in (a caller holds it) keeps them for the next.
    void play_notes(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
        buffer.clear();
        auto& fx = *notes_fx;
        if (!calls.begin(*module)) {
            for (const auto meta : midi) fx.player.keep(meta.data, meta.numBytes);
            midi.clear();
            return;
        }
        set_values();
        schwung::MidiFxTransport now;
        if (auto* head = getPlayHead())
            if (auto at = head->getPosition()) {
                now.playing = at->getIsPlaying();
                now.quarters = at->getPpqPosition().orFallback(0.0);
                now.bpm = at->getBpm().orFallback(120.0);
            }
        fx.notes.clear();
        const unsigned frames = unsigned(std::max(buffer.getNumSamples(), 0));
        fx.player.begin(frames, device_rate, now, fx.notes);
        for (const auto meta : midi) fx.player.message(unsigned(std::max(meta.samplePosition, 0)), meta.data, meta.numBytes);
        fx.player.end();
        calls.end();
        fx.notes.replace(midi);
    }

    // A source's own thread (as SynthPlayer plays one): its blocks made up to `ahead_blocks` ahead of the audio
    // thread, each with the values and reads waiting, and the notes the audio thread passed on.
    void render_ahead() {
        schwung::device().prefault_stack();
        schwung::module_audio_thread();
        pthread_setname_np(pthread_self(), "melodee-source");
        while (!stopping.load(std::memory_order_relaxed)) {
            if (blocks_made.load(std::memory_order_relaxed) - blocks_taken.load(std::memory_order_acquire) >= ahead_blocks || !calls.begin(*module)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            set_values();
            std::array<uint8_t, 3> m;
            while (source_midi.pop(m)) if (module->api->on_midi) module->api->on_midi(module->instance, m.data(), 3, 0);
            Block next {};
            module->api->render_block(module->instance, next.data(), int(app_frames));
            calls.end();
            if (blocks.push(next)) {
                blocks_made.fetch_add(1, std::memory_order_release);
                primed.store(true, std::memory_order_relaxed);
            }
        }
    }
    // The audio thread's side of a source: its notes to its thread, its blocks handed out as the engine asks; one
    // not made in time is silence (counted, once it has started).
    void play_ahead(juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi) {
        for (const auto meta : midi) {
            const auto msg = meta.getMessage();
            if (msg.getRawDataSize() < 1 || msg.getRawData()[0] >= 0xf0) continue;
            std::array<uint8_t, 3> m {};
            for (int k = 0; k < std::min(msg.getRawDataSize(), 3); ++k) m[size_t(k)] = msg.getRawData()[k];
            source_midi.push(m);
        }
        constexpr float scale = 1.0f / 32768.0f;
        const int frames = buffer.getNumSamples();
        float* left = buffer.getWritePointer(0);
        float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : left;
        for (int f = 0; f < frames; ++f) {
            if (used >= app_frames) {
                if (blocks.pop(ahead_block)) blocks_taken.fetch_add(1, std::memory_order_release);
                else {
                    ahead_block.fill(0);
                    if (primed.load(std::memory_order_relaxed)) late.fetch_add(1, std::memory_order_relaxed);
                }
                used = 0;
            }
            left[f] = ahead_block[2 * used] * scale;
            right[f] = ahead_block[2 * used + 1] * scale;
            ++used;
        }
    }

    // What Schwung's pages show besides the screen, for any thread (screenLights(), screenSaid(), screenKeys()):
    // taken after each frame and input. Under `busy`.
    void publish() {
        melodee::ScreenLights lights;
        bool any = false;
        const auto& rings = pages->knob_rings();
        for (size_t n = 0; n < rings.size() && n < lights.knobs.size(); ++n)
            if (rings[n] >= 0) { lights.knobs[n] = light(schwung::device().knob_light, rings[n]); any = any || lights.knobs[n] != melodee::ScreenLights::none; }
        const bool keys = pages->pad_blocked();
        if (keys) {
            const auto& pads = pages->pad_colours();
            for (size_t n = 0; n < pads.size() && n < lights.pads.size(); ++n)
                if (pads[n] >= 0) { lights.pads[n] = light(schwung::device().light, pads[n]); any = any || lights.pads[n] != melodee::ScreenLights::none; }
        }
        pads_taken.store(keys, std::memory_order_release);
        std::lock_guard<std::mutex> held(shown_lock);
        shown_lights = lights;
        lights_any = any;
    }
    // Schwung's colour (a Move LED palette index) as the device shows it; none: left to Melodee.
    static uint32_t light(uint32_t (*of)(int), int palette_index) {
        const uint32_t c = of(std::clamp(palette_index, 0, 127)); // every index: Schwung's ramps use the rungs too
        return c == schwung::light_none ? melodee::ScreenLights::none : c & 0xffffffu;
    }
    // Schwung's pages entered anew: its keyboard's pads given back, then its pages start over.
    void enter_pages() {
        pages->release_pads();
        pages->enter();
        entered = true;
        left_seen = false;
        touching.fill(false);
        knob_set = 0;
        set_at.clear();
        set_deep = false;
        return_at.clear();
        return_set = 0;
        last_set_wanted = false;
        publish();
    }

    // A device's pots over the page's knobs a set at a time (Device::knob_sets). Under `busy`.
    // Whether the set holds a knob of what is shown.
    bool set_used(unsigned set) const {
        const auto& knobs = pages->status().knobs;
        for (unsigned n = set * 3; n < set * 3 + 3 && n < knobs.size(); ++n)
            if (knobs[n].on) return true;
        return false;
    }
    // What is shown now, after a frame or an input: another view or page starts on its first set that holds a knob
    // (the last one, coming back from the next page with Minus); the set in hand, its values (screenControls()) and
    // what each cell shows (screenKnobs()), and whether the pages are below their top (screenKeys()).
    void follow_knobs() {
        const auto& st = pages->status();
        deep.store(st.deep, std::memory_order_release);
        if (!schwung::device().knob_sets) return;
        if (st.at != set_at) {
            const std::string left = set_at;
            const bool from_top = !set_deep;
            set_at = st.at;
            set_deep = st.deep;
            // A knob a pot still moves whose cell is there in what is shown now (a file cell's list, a page its value
            // renamed) stays touched, and the set in hand with it; the others are let go.
            bool kept = false;
            for (unsigned n = 0; n < touching.size(); ++n) {
                if (!touching[n]) continue;
                if (n < st.knobs.size() && st.knobs[n].on && n / 3 == knob_set) { kept = true; continue; }
                touching[n] = false;
                pages->midi(0x80, uint8_t(n), 0);
            }
            // A view opened from a page (a list, a picker, a drawn page entered) goes back to the set it left.
            const bool back = !st.deep && st.at == return_at && set_used(return_set);
            if (st.deep && from_top && !left.empty()) { return_at = left; return_set = knob_set; }
            else if (!st.deep) { if (back && !kept) knob_set = return_set; return_at.clear(); }
            if (!kept && !back) {
                knob_set = 0;
                for (unsigned n = 0; n < 3; ++n)
                    if (set_used(last_set_wanted ? 2 - n : n)) { knob_set = last_set_wanted ? 2 - n : n; break; }
            }
            last_set_wanted = false;
        } else if (!set_used(knob_set)) {
            for (unsigned n = 0; n < 3; ++n) if (set_used(n)) { knob_set = n; break; }
        }
        melodee::ScreenKnobs shown;
        std::snprintf(shown.page, sizeof shown.page, "%s", (st.page.empty() ? st.view : st.page).c_str());
        std::array<int, 3> params {-1, -1, -1};
        unsigned count = 0, on = 0;
        for (unsigned n = 0; n < st.knobs.size() && n < 8; ++n)
            if (st.knobs[n].on) { count = n + 1; ++on; }
        shown.count = uint8_t(count);
        shown.on = uint8_t(on);
        shown.sets = uint8_t((count + 2) / 3);
        shown.set = uint8_t(knob_set);
        for (unsigned k = 0; k < 3; ++k) {
            const unsigned n = knob_set * 3 + k;
            if (n >= st.knobs.size() || !st.knobs[n].on) continue;
            auto& cell = shown.cells[k];
            Parameter* own = st.knobs[n].key.empty() ? nullptr : hosted(st.knobs[n].key);
            cell.kind = own ? melodee::ScreenKnobs::param : melodee::ScreenKnobs::turn;
            if (own) params[k] = own->getParameterIndex();
            std::snprintf(cell.name, sizeof cell.name, "%s", st.knobs[n].name.c_str());
            std::snprintf(cell.value, sizeof cell.value, "%s", st.knobs[n].value.c_str());
        }
        std::lock_guard<std::mutex> held(shown_lock);
        shown_knobs = shown;
        set_params = params;
    }
    // The knobs the pots touched, let go: each a second after it last moved, or all at once (`all`). Under `busy`.
    static Clock::time_point touch_now() { // Device::touch_clock's time, else the steady clock's
        if (const auto clock = schwung::device().touch_clock) return Clock::time_point(std::chrono::milliseconds(clock()));
        return Clock::now();
    }
    void let_go_knobs(bool all) {
        const auto now = touch_now();
        for (unsigned n = 0; n < touching.size(); ++n)
            if (touching[n] && (all || now - touched_at[n] >= std::chrono::seconds(1))) {
                touching[n] = false;
                pages->midi(0x80, uint8_t(n), 0);
            }
    }

    // Schwung's pages out (its chain editor, Melodee's Device View), once each time they are entered: told through
    // screenLeft(), and started over when next drawn. Under `busy`.
    void note_left() {
        if (!pages->left() || left_seen) return;
        left_seen = true;
        entered = false;
        left.store(true, std::memory_order_release);
    }
    // Its kind's folder in the modules folder.
    std::string kind_folder() const { return instrument ? "sound_generators" : midi_fx ? "midi_fx" : "audio_fx"; }
    static BusesProperties buses(bool instrument, bool midi_fx) {
        if (midi_fx) return BusesProperties(); // notes alone
        if (instrument) return BusesProperties().withOutput("Out", juce::AudioChannelSet::stereo());
        return BusesProperties().withInput("In", juce::AudioChannelSet::stereo()).withOutput("Out", juce::AudioChannelSet::stereo());
    }
    // Its values as the project keeps them, from what its parameters hold now (no call into it, `busy` not needed).
    juce::var values_now() {
        auto* values = new juce::DynamicObject();
        for (auto* p : getParameters())
            if (auto* own = dynamic_cast<Parameter*>(p)) values->setProperty(juce::Identifier(module->params[own->index].key), juce::String(own->text_now()));
        return juce::var(values);
    }
    // Its state while another thread holds it: the last whole one kept (its own state, pages, record and preset names
    // as they were then), its values as they are now and the preset they were read for (stateBy()). None kept (none
    // given, or lines of key=value): its values alone.
    std::string kept_with_values_now(bool& any) {
        std::string text;
        {
            std::lock_guard<std::mutex> held_kept(kept_lock);
            text = last_kept;
        }
        juce::var kept;
        any = !text.empty() && text[0] == '{' && juce::JSON::parse(juce::String::fromUTF8(text.c_str()), kept).wasOk() && kept.isObject();
        if (!any) kept = juce::var(new juce::DynamicObject());
        auto* object = kept.getDynamicObject();
        object->setProperty("values", values_now());
        if (!module->preset_param.empty()) object->setProperty("preset", values_preset.load(std::memory_order_relaxed));
        return juce::JSON::toString(kept, true).toStdString();
    }
    // A state not read whole, said once for the module and the reason (`said`), whatever reads it.
    void say(std::atomic<bool>& said, const char* what, const char* then) {
        if (!said.exchange(true, std::memory_order_relaxed))
            std::fprintf(stderr, "melodee: %s's state %s: %s\n", module->info().id.c_str(), what, then);
    }
    Parameter* hosted(const std::string& key) {
        for (auto* p : getParameters())
            if (auto* own = dynamic_cast<Parameter*>(p); own && module->params[own->index].key == key) return own;
        return nullptr;
    }
    int preset_count() {
        if (module->preset_count <= 0 && !module->preset_count_param.empty())
            if (auto count = calls.get(*module, module->preset_count_param, std::chrono::milliseconds(100)); count && !count->empty())
                module->preset_count = std::atoi(count->c_str());
        return module->preset_count;
    }
    // Every value, its preset and the preset's name, as the module now has them (after a preset, a state): asked of
    // it, shown and kept. Under `busy`. False: not every one answered in time (100 ms for each block's worth, none
    // past `last`).
    bool read_back(Clock::time_point last = Clock::time_point::max()) {
        stale = false;
        std::vector<std::string> keys;
        for (const auto& p : module->params) keys.push_back(p.key);
        if (!module->preset_name_param.empty()) keys.push_back(module->preset_name_param);
        const auto answers = calls.get(*module, keys, std::chrono::milliseconds(100), nullptr, last);
        bool all = answers.size() == keys.size();
        for (size_t n = 0; n < keys.size() && n < answers.size(); ++n) {
            all = all && answers[n];
            if (!answers[n] || answers[n]->empty()) continue;
            if (n == module->params.size()) {
                module->preset_name = *answers[n];
                preset_names[module->preset] = *answers[n];
                continue;
            }
            if (const int at = preset_number(*answers[n]); keys[n] == module->preset_param && at >= 0) module->preset = at;
            if (Parameter* own = hosted(keys[n])) own->mirror(*answers[n]);
        }
        if (all) values_preset.store(module->preset, std::memory_order_relaxed); // the values now those of its preset
        return all;
    }

    // Schwung's pages, started on the first draw (its imports take their time): the module's host for them, its
    // module.json's declarations where it serves none, what Melodee kept of them. Under `busy`.
    bool ready() {
        if (pages) return true;
        if (!pages_possible || pages_failed) return false;
        schwung::CanvasPage::Host host;
        host.read = [this](const std::string& key) -> std::optional<std::string> {
            auto answer = calls.get(*module, key, std::chrono::milliseconds(20));
            if (answer && answer->empty() && (key == "ui_hierarchy" || key == "chain_params")) {
                const auto declared = module->declared(key); // what Schwung's chain host answers for it
                if (!declared.empty()) return declared;
            }
            if (answer && !answer->empty())
                if (Parameter* own = hosted(key)) own->mirror(*answer);
            return answer;
        };
        host.get = [read = host.read](const std::string& key) { return read(key).value_or(std::string()); };
        host.set = [this](const std::string& key, const std::string& value) {
            calls.set(*module, key, value);
            if (Parameter* own = hosted(key)) own->mirror(value);
            if (key == module->preset_param) { module->preset = std::atoi(value.c_str()); stale = true; }
            if (key == "state") stale = true; // a user preset loaded: every value read again
        };
        schwung::SchwungPages::Hooks hooks;
        hooks.slot = 1;
        hooks.component = instrument ? "synth" : midi_fx ? "midiFx" : "fx1";
        hooks.module_id = module->info().id;
        hooks.module_name = module->info().name;
        hooks.module_abbrev = module->info().abbrev;
        hooks.module_dir = module->info().dir;
        hooks.shift = [this] { return shift.load(std::memory_order_relaxed); };
        hooks.reader = [] { return schwung::device().reader_on(); }; // Schwung's list layout while Melodee's screen reader is on
        hooks.say = [this](const std::string& text) {   // said by Melodee's screen reader (melodee-sample's speak())
            std::lock_guard<std::mutex> held(shown_lock);
            said = text;
            ++said_serial;
        };
        hooks.presets = instrument;                  // My Presets: a synth's state can be read
        hooks.instrument = instrument && !source;    // Auto Sample on its Module page: Melodee's AUTO SAMPLE sheet
        hooks.modules = [this] { return swappable_modules(kind_folder()); };
        hooks.action = [this](const std::string& what) { // its Module page's rows, the shell's to do
            melodee::ScreenAction action;
            if (what == "remove") action.kind = melodee::ScreenAction::Kind::Remove;
            else if (what == "auto_sample") action.kind = melodee::ScreenAction::Kind::Sample;
            else if (what.rfind("swap ", 0) == 0 && what.size() > 5 && !modules_root().empty()) {
                action.kind = melodee::ScreenAction::Kind::Swap;
                action.path = modules_root() + "/" + kind_folder() + "/" + what.substr(5);
            } else return;
            std::lock_guard<std::mutex> held(shown_lock);
            actions.push_back(std::move(action));
        };
        hooks.pad_block = [this](bool on) { pads_taken.store(on, std::memory_order_release); };
        if (schwung::device().own_naming) // a name its pages ask for: the shell's naming screen
            host.text_entry = [this](const std::string& title, const std::string& initial) {
                melodee::ScreenAction action;
                action.kind = melodee::ScreenAction::Kind::Name;
                action.title = title;
                action.text = initial;
                std::lock_guard<std::mutex> held(shown_lock);
                actions.push_back(std::move(action));
            };
        hooks.page_states = kept_pages;
        hooks.preset_record = kept_record;
        std::string why;
        pages = schwung::SchwungPages::load(std::move(host), std::move(hooks), why);
        if (!pages) {
            pages_failed = true;
            std::fprintf(stderr, "melodee: %s's pages by Schwung's code would not start: %s\n", module->info().id.c_str(), why.c_str());
            return false;
        }
        entered = false;
        return true;
    }

    std::unique_ptr<schwung::LoadedModule> module;
    schwung::ModuleCalls calls;
    const bool instrument;
    const bool source;         // a sound source rendered ahead on its own thread (render_ahead())
    const bool midi_fx;        // a MIDI effect (play_notes())
    const bool hears_input;    // a sound generator that reads the device's input page (module.json's "audio_in")
    const bool pages_possible; // Schwung's shared code is there (Device::code_root)
    double device_rate;        // a MIDI effect's: the device's, as the rack prepared it
    double sound_rate = 44100.0; // a sound generator's, as the rack prepared it (Schwung's 44.1 kHz)
    schwung::TransportClock sound_clock; // the audio thread's
    struct MidiFx {
        schwung::MidiFxPlayer player;
        melodee::NoteOutput notes; // what it sent in a block
    };
    std::unique_ptr<MidiFx> notes_fx;
    std::array<int16_t, 2 * app_frames> made {};
    unsigned used = app_frames; // frames of `made` handed out
    std::atomic<bool> dirty_any {false};
    std::atomic<bool> outside_set {false}; // set_values() set one since its pages' last frame
    int preset_index = -1;                 // its preset's parameter (module->params), -1 none
    std::atomic<bool> preset_sent {false}; // its preset set from its card in a block: its values to read back
    // The screen thread's (and the rack's, for presets and state): one at a time. A state read waits for it a while at
    // most (stateBy()).
    std::timed_mutex busy;
    std::string known_state;              // its own state (its "state"), as last read or given (under `busy`)
    std::atomic<int> values_preset {-1};  // the preset its values were last read for (or set with, opening it)
    std::mutex kept_lock;                 // last_kept, read while another thread holds `busy`
    std::string last_kept;                // the whole state last given (stateBy()) or given to it (setStateInformation())
    std::atomic<bool> said_late {false}, said_large {false}; // a state not read in time, or over 64 KB: said once
    std::unique_ptr<schwung::SchwungPages> pages;
    bool pages_failed = false, entered = false, stale = false, left_seen = false;
    std::atomic<bool> left {false};
    std::string kept_pages, kept_record; // its drawn pages' state and user preset record, as the project keeps them
    std::atomic<bool> shift {false}, redraw {true};
    Clock::time_point drawn_at {};
    juce::Image image {juce::Image::ARGB, schwung::SchwungDisplay::width, schwung::SchwungDisplay::height, true};
    std::map<int, std::string> preset_names; // as the module named each preset while on it (under `busy`)
    // What its pages show besides the screen (publish(), hooks.say, hooks.action), for any thread.
    mutable std::mutex shown_lock;
    melodee::ScreenLights shown_lights;
    bool lights_any = false;
    std::string said;
    uint32_t said_serial = 0;
    std::vector<melodee::ScreenAction> actions;
    std::atomic<bool> pads_taken {false}; // its keyboard has the pads
    std::atomic<bool> deep {false};       // its pages below their top (screen_key_up)
    // A device's pots over the page's knobs (Device::knob_sets): the screen thread's, under `busy`; what they show,
    // under `shown_lock`.
    unsigned knob_set = 0;                // the set in hand: knobs 3n + 1 to 3n + 3
    std::string set_at;                   // the view and page it is for
    bool set_deep = false;                // and whether that is below the pages' top
    std::string return_at;                // the page a view below the top was opened from, and its set then
    unsigned return_set = 0;
    bool last_set_wanted = false;         // Minus past the first set: the page before, on its last
    std::array<bool, 8> touching {};      // a knob touched by a pot's moving
    std::array<Clock::time_point, 8> touched_at {};
    melodee::ScreenKnobs shown_knobs;
    std::array<int, 3> set_params {-1, -1, -1};
    // Notes for blocks a caller held the module through (a page's read, a state being read, a preset set while it
    // slept): kept for its next block, in order, `most` at most, in place (the audio thread's alone, nothing
    // allocated). Past that, a message that ends something is still kept as a flag, sent after the rest in that next
    // block: a note-off (or an on of velocity 0) as an off for its key, the sustain pedal let go, All Sound Off, Reset
    // All Controllers, All Notes Off. Anything else past it (a note-on, a value) is dropped, so a note-on dropped
    // never sounds and no note kept is left on.
    struct KeptNotes {
        static constexpr unsigned most = 256;
        std::array<std::array<uint8_t, 3>, most> messages {};
        std::array<uint8_t, most> sizes {};
        unsigned count = 0;
        std::array<uint64_t, 16 * 128 / 64> offs {}; // a bit a channel's key: its off came past `most`
        uint16_t pedals = 0, sound_off = 0, reset = 0, notes_off = 0; // a bit a channel: CC 64 let go, 120, 121, 123
        bool over = false;
        bool any() const { return count > 0 || over; }
        void keep(const uint8_t* data, int size) {
            if (size <= 0 || data[0] >= 0xf0) return;
            size = std::min(size, 3);
            if (count < most) {
                for (int k = 0; k < size; ++k) messages[count][size_t(k)] = data[k];
                sizes[count++] = uint8_t(size);
                return;
            }
            if (size < 3) return;
            const uint8_t kind = data[0] & 0xf0, channel = data[0] & 0x0f;
            const uint16_t bit = uint16_t(1u << channel);
            if (kind == 0x80 || (kind == 0x90 && data[2] == 0)) {
                const unsigned at = unsigned(channel) * 128 + (data[1] & 0x7f);
                offs[at / 64] |= uint64_t(1) << (at % 64);
            } else if (kind == 0xb0 && data[1] == 64 && data[2] < 64) pedals |= bit;
            else if (kind == 0xb0 && data[1] == 120) sound_off |= bit;
            else if (kind == 0xb0 && data[1] == 121) reset |= bit;
            else if (kind == 0xb0 && data[1] == 123) notes_off |= bit;
            else return;
            over = true;
        }
        template <typename Send> void play(Send& send) {
            for (unsigned n = 0; n < count; ++n) send(messages[n].data(), int(sizes[n]));
            count = 0;
            if (!over) return;
            for (unsigned w = 0; w < offs.size(); ++w)
                for (uint64_t bits = offs[w]; bits; bits &= bits - 1) {
                    const unsigned at = w * 64 + unsigned(__builtin_ctzll(bits));
                    const uint8_t off[3] {uint8_t(0x80 | at / 128), uint8_t(at % 128), 0};
                    send(off, 3);
                }
            for (unsigned channel = 0; channel < 16; ++channel) {
                const uint8_t status = uint8_t(0xb0 | channel);
                const uint16_t bit = uint16_t(1u << channel);
                for (const auto& [flags, number] : {std::pair<uint16_t, uint8_t> {pedals, 64}, {sound_off, 120}, {reset, 121}, {notes_off, 123}})
                    if (flags & bit) {
                        const uint8_t cc[3] {status, number, 0};
                        send(cc, 3);
                    }
            }
            offs.fill(0);
            pedals = sound_off = reset = notes_off = 0;
            over = false;
        }
    };
    KeptNotes kept_notes;
    std::atomic<bool> notes_kept {false}; // kept_notes holds any: run it (wantsProcess())
    // A source's thread and the blocks it made ahead (render_ahead(), play_ahead()).
    static constexpr uint64_t ahead_blocks = 12; // 35 ms: Webstream was seen to stall 22 ms
    using Block = std::array<int16_t, 2 * app_frames>;
    std::thread ahead;
    std::atomic<bool> stopping {false}, primed {false};
    schwung::SpscRing<Block, 16> blocks;
    schwung::SpscRing<std::array<uint8_t, 3>, 64> source_midi;
    std::atomic<uint64_t> blocks_made {0}, blocks_taken {0};
    std::atomic<unsigned> late {0};
    Block ahead_block {};
};

bool describe(const std::string& path, melodee::PluginFile& out) {
    schwung::ModuleInfo info;
    std::string kind;
    if (!find_module(path, info, kind)) return false;
    const bool midi_fx = kind == "midi_fx";
    out.name = info.name.empty() ? info.id : info.name;
    out.library = info.dsp;
    out.instrument = kind == "sound_generators" ? 1 : 0;
    out.note_fx = midi_fx ? 1 : 0; // a MIDI effect goes in a MIDI FX slot alone (note_fx_files.h)
    out.fixed_rate = midi_fx ? 0 : 44100; // as Schwung calls a module: the rack converts (plugin/rate_bridge.h); a MIDI
                                          // effect's notes are at the device's frames, its tick() told the device's rate
    std::error_code e;
    if (!midi_fx && info.api != 2) out.why = "Needs Schwung's v2 API"; // a MIDI effect's table says its version
    else if (!fs::exists(info.dsp, e)) out.why = "No dsp library";
    else if (const std::string why = schwung::device().held_back(); !why.empty()) out.why = why; // listed, not opened
    return true;
}

std::unique_ptr<juce::AudioPluginInstance> open(const melodee::PluginFile& file, double rate, int, std::string& why) {
    schwung::ModuleInfo info;
    std::string kind;
    if (!find_module(file.path, info, kind)) { why = "Not a Schwung module"; return nullptr; }
    if (kind == "midi_fx") return schwung::open_midi_fx(info, rate, why);
    if (std::lround(rate) != 44100) { why = "Schwung modules play at 44.1 kHz"; return nullptr; }
    const bool instrument = kind == "sound_generators";
    auto loaded = instrument ? schwung::LoadedModule::load(info, why) : schwung::LoadedModule::load_audio_fx(info, why);
    if (!loaded) return nullptr;
    return std::make_unique<SchwungModule>(std::move(loaded), instrument);
}

// The picker's Schwung folder (the modules folder) at the top of Plugins while there is a module, and in it a folder
// for each kind there is one of: MIDI effects only where the device has MIDI FX slots for them. Where Melodee installs
// modules itself (Device::on_card, the MPC's), the folder is there with none yet too, for its Get more row (more()).
std::vector<std::pair<std::string, std::string>> folders(const std::string& in) {
    const std::string root = modules_root();
    if (root.empty()) return {}; // the device has no modules folder
    std::vector<std::pair<std::string, std::string>> kinds;
    for (const auto& [kind, name] : {std::pair<std::string, const char*> {"sound_generators", "Synths"}, {"audio_fx", "Audio FX"}, {"midi_fx", "MIDI FX"}})
        if ((kind != "midi_fx" || schwung::device().midi_fx) && !schwung::scan_modules(root, kind).empty()) kinds.push_back({root + "/" + kind, name});
    if (in.empty()) return kinds.empty() && !schwung::device().on_card ? kinds : std::vector<std::pair<std::string, std::string>> {{root, "Schwung"}};
    return in == root ? kinds : std::vector<std::pair<std::string, std::string>> {};
}
// Schwung's catalog, for the Get more row (pages/modules_page.cpp): where Melodee installs modules itself.
bool more() { return schwung::device().on_card; }

} // namespace

std::unique_ptr<juce::AudioPluginInstance> schwung::open_midi_fx(const ModuleInfo& info, double rate, std::string& why) {
    if (!(rate > 0)) { why = "No sample rate"; return nullptr; }
    auto loaded = LoadedModule::load_midi_fx(info, why);
    if (!loaded) return nullptr;
    return std::make_unique<SchwungModule>(std::move(loaded), false, rate);
}

void schwung::register_modules() {
    melodee::PluginKind kind;
    kind.tag = device().tag;
    kind.describe = describe;
    kind.open = open;
    kind.folders = folders;
    kind.more = more;
    kind.report = [](juce::AudioPluginInstance& instance) {
        auto* module = dynamic_cast<SchwungModule*>(&instance);
        return module ? module->report() : std::string();
    };
    melodee::register_plugin_kind(kind);
}
