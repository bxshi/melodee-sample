// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The plug-in rack (plugin/plugin_rack.h) with a plug-in in a MIDI FX slot, as the engine host runs it: the fixtures'
// Test Notes (tests/clap_fixture.cpp, tests/vst2_fixture.cpp), and one of a format whose notes are not taken. A MIDI
// track plays, and what goes out as MIDI is what came out of the slot. Then Schwung's modules on the MPC
// (schwung/mpc_device.h): the stand-in synth from a card, picked and played, and the stand-in MIDI effect in a slot.
// Built and run by tests/test_plugin_hosts.py on aarch64 Linux, with Melodee's objects: plugin_rack Test.clap
// MPC_FOLDER OTHER SCHWUNG, the folder one with the VST2 fixture, SCHWUNG a folder with the stand-in synth (dsp.so,
// module.json), a new build of it (dsp-50.so) and the stand-in MIDI effect (midi_fx.so, midi_fx.json).
#include "melodee/engine/dsp.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/input_config.h"
#include "melodee/model/project_file.h"
#include "melodee/plugin/note_fx_files.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_screen.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/mpc_device.h"

#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

using namespace melodee;

// In place of the system's: which folder `flush_folder` was last on the card itself, with the file `flush_without` in it
// (0) or gone (1).
static std::string flush_folder, flush_without;
static std::atomic<int> flushed {-1};
extern "C" int fsync(int fd) {
    struct stat a, b;
    if (!flush_folder.empty() && ::fstat(fd, &a) == 0 && ::stat(flush_folder.c_str(), &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev)
        flushed = ::access(flush_without.c_str(), F_OK) != 0;
    return 0;
}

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
        out.instrument = path.find("Synth") != std::string::npos;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<Other>(); }
    const juce::String getName() const override { return "Other"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.name = getName(); }
    void prepareToPlay(double, int) override { setLatencySamples(64); }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        ++blocks;
        if (const auto at = getPlayHead() ? getPlayHead()->getPosition() : juce::nullopt; at && at->getIsPlaying()) heard.push_back({*at, buffer.getNumSamples()});
        buffer.clear(); midi.clear();
    }
    struct Heard { juce::AudioPlayHead::PositionInfo at; int frames; };
    static inline std::vector<Heard> heard; // while the song plays: on the thread that renders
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

// A plug-in with a page of its own, for any file named .page: each one opened numbered, and the inputs handed to it
// kept, by which one. While `busy` it takes none (a page waiting on its module), so the rack holds them for it.
struct Paged final : juce::AudioPluginInstance, ScreenSource {
    static inline std::atomic<bool> busy {false};
    static inline std::atomic<int> opened {0};
    static inline std::mutex heard_lock;
    static inline std::vector<std::pair<int, int>> heard; // {which one, the input's value}
    const int which = ++opened;
    static bool describe(const std::string& path, PluginFile& out) {
        if (path.size() < 5 || path.compare(path.size() - 5, 5, ".page") != 0) return false;
        out.path = out.library = path;
        out.name = "Paged";
        out.instrument = true;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<Paged>(); }
    static std::vector<std::pair<int, int>> inputs() {
        std::lock_guard<std::mutex> held(heard_lock);
        return heard;
    }
    const juce::String getName() const override { return "Paged"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.name = getName(); d.isInstrument = true; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override { buffer.clear(); midi.clear(); }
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
    bool hasScreen() const override { return true; }
    bool screenDraw(const sample_screen_frame&, bool& changed) override { changed = false; return true; }
    bool screenInput(const sample_screen_input&, bool& used) override { used = false; return true; }
    bool screenControls(std::array<int, 3>&) override { return false; }
    bool takeRedraw() override { return true; } // a frame each tick: the page goes on
    bool screenEvent(const ScreenInput& input, bool& used) override {
        if (busy) return false;
        std::lock_guard<std::mutex> held(heard_lock);
        heard.emplace_back(which, input.value);
        used = true;
        return true;
    }
    bool wantsProcess() const override { return false; }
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

    // `answers`: the plug-in plays in the slot (no: it will not start, or its notes are not taken). `prepare`: more of
    // the project, before the engine host has it.
    Slot(const std::string& path, int32_t id, bool answers = true, void (*prepare)(Project&, PatternBank&) = nullptr) {
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", path.c_str());
        project->plugins[0].id = id;
        load_sound(project->tracks[0], EngineKind::Midi, 0);
        project->tracks[0].note_fx.slots[0] = new_note_fx(NoteFxKind::Plugin);
        if (prepare) prepare(*project, *bank);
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
    // The slot's effect taken out of the chain (none), or put back: the plug-in of entry 0.
    void keep(bool in) {
        Command c {Command::Type::NoteFx, 0, note_fx_kind, 0, int16_t(in ? NoteFxKind::Plugin : NoteFxKind::None)};
        c.position = 0;
        host->send(c);
    }
};

// Every note on has its off after it, by the end.
bool ended(const Notes& notes) {
    std::array<int, 128> sounding {};
    for (const auto& [on, key] : notes) {
        if (on) ++sounding[size_t(key & 127)];
        else if (sounding[size_t(key & 127)] > 0) --sounding[size_t(key & 127)];
    }
    return std::all_of(sounding.begin(), sounding.end(), [](int n) { return n == 0; });
}
bool any_on(const Notes& notes) { return std::any_of(notes.begin(), notes.end(), [](const Note& n) { return std::get<0>(n); }); }
bool has_note(const Notes& notes, bool on, int key) { return std::find(notes.begin(), notes.end(), Note(on, key)) != notes.end(); }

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

// The MIDI FX picker on a card (plugin/note_fx_files.h): the rows the rack finds, once `rows` of them are there.
std::vector<PluginFile> listed(PluginRack& rack, size_t rows, bool note_fx = true) {
    for (int n = 0; n < 2000; ++n) {
        const auto v = rack.view();
        if (v.note_fx == note_fx && v.files.size() >= rows
            && std::none_of(v.files.begin(), v.files.end(), [](const PluginFile& f) { return f.loadable() && f.note_fx < 0; })) return v.files;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return {};
}
std::string names(const std::vector<PluginFile>& files) {
    std::string out;
    for (const auto& f : files) out += (out.empty() ? "" : ", ") + f.name;
    return out;
}
void expect(const std::vector<PluginFile>& files, const std::string& wanted, int line) {
    if (names(files) == wanted) return;
    std::fprintf(stderr, "%s:%d: listed \"%s\", not \"%s\"\n", __FILE__, line, names(files).c_str(), wanted.c_str());
    ++failures;
}

void picker(const std::string& clap, const std::string& folder) {
    namespace fs = std::filesystem;
    const fs::path card = fs::path(clap).parent_path() / "card", plugins = card / "Melodee" / "Plugins";
    fs::remove_all(card);
    fs::create_directories(plugins / "Deeper");
    fs::copy_file(clap, plugins / "Deeper" / "Pack.clap");
    fs::copy(folder, plugins / "Notes", fs::copy_options::recursive);
    std::ofstream(plugins / "Notes" / "plugin-meta.xml") << "<PLUGIN name=\"Arp\" file=\"Notes.so\" isInstrument=\"0\"/>";
    fs::create_directories(plugins / "Other.vst3");
    auto host = std::make_unique<EngineHost>();
    PluginFile gain;
    {
        PluginRack rack(*host, "picker-");
        rack.set_card(card.string());
        rack.picker_shown(true);
        rack.browse_note_fx();
        // The bundle's note effect (tests/clap_fixture.cpp: an instrument, an effect, a note effect) and the VST2 that
        // sends MIDI, from the folders under Plugins too; ALL PLUG-INS last.
        auto files = listed(rack, 3);
        expect(files, "Arp, Test Notes, ALL PLUG-INS", __LINE__);
        CHECK(rack.view().top && !files.empty() && files[1].id == clap_id_hash("org.melodee.test.notes") && files[1].note_fx == 1 && !files[1].marked);
        // ALL PLUG-INS: the ordinary list. The bundle opened there has all three, each with its kind.
        rack.browse(files.empty() ? "" : files.back().path);
        files = listed(rack, 3, false);
        expect(files, "Deeper, Arp, Other", __LINE__);
        CHECK(files.size() == 3 && files[1].note_fx == 1 && files[1].instrument == 0 && !files[2].loadable());
        rack.browse((plugins / "Deeper" / "Pack.clap").string());
        for (int n = 0; n < 2000 && rack.view().folder.find("Pack.clap") == std::string::npos; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        files = listed(rack, 3, false);
        expect(files, "Test Gain, Test Notes, Test Sine", __LINE__);
        if (files.size() == 3) {
            CHECK(files[0].instrument == 0 && files[0].note_fx == 0 && files[1].note_fx == 1 && files[2].instrument == 1 && files[2].note_fx == 0);
            gain = files[0];
        }
        rack.mark_note_fx(gain, true);
        rack.relist();
        listed(rack, 3, false);
        CHECK(!rack.view().note_fx); // the list that was up
        rack.browse_note_fx();
        files = listed(rack, 4);
        expect(files, "Arp, Test Gain, Test Notes, ALL PLUG-INS", __LINE__);
        CHECK(!files.empty() && files[1].marked && files[1].id == gain.id);
    }
    { // started again: the mark was on the card
        CHECK(fs::exists(note_fx_marks_file(card.string())));
        PluginRack rack(*host, "picker-");
        rack.set_card(card.string());
        rack.picker_shown(true);
        rack.browse_note_fx();
        expect(listed(rack, 4), "Arp, Test Gain, Test Notes, ALL PLUG-INS", __LINE__);
        rack.mark_note_fx(gain, false);
        rack.relist();
        for (int n = 0; n < 2000 && rack.view().files.size() != 3; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        expect(listed(rack, 3), "Arp, Test Notes, ALL PLUG-INS", __LINE__);
    }
    fs::remove_all(card);
}

// A rack on `card` with the MIDI FX list open until every plug-in in it was looked at: --list CARD, in a process of its
// own, as one that stops the app stops this one.
int list_card(const std::string& card) {
    auto host = std::make_unique<EngineHost>();
    PluginRack rack(*host, "listing-");
    rack.keep_index();
    rack.set_card(card);
    rack.picker_shown(true);
    rack.browse_note_fx();
    listed(rack, 2);
    return 0;
}

// What opening found is on the card (plugin/plugin_index.h): nothing is opened twice, one that changed is, the look
// ends with the page, and one that stopped the app is not opened by the list again.
void index(const std::string& self, const std::string& clap, const std::string& folder) {
    namespace fs = std::filesystem;
    const fs::path card = fs::path(clap).parent_path() / "index card", plugins = card / "Melodee" / "Plugins", pack = plugins / "Pack.clap";
    const std::string opened = clap + ".opened", stops = clap + ".stops";
    auto openings = [&] { std::error_code e; const auto n = fs::file_size(opened, e); return e ? 0u : unsigned(n); };
    auto settle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    fs::remove_all(card); fs::remove(opened); fs::remove(stops);
    fs::create_directories(plugins);
    fs::copy_file(clap, pack);
    auto host = std::make_unique<EngineHost>();
    auto rack = [&] { auto r = std::make_unique<PluginRack>(*host, "index-"); r->keep_index(); r->set_card(card.string()); return r; };
    { // no page open: nothing is opened; the page open: once, and again after it was left only what is left to do
        auto r = rack();
        r->browse_note_fx(); settle();
        CHECK(openings() == 0);
        r->picker_shown(true);
        expect(listed(*r, 2), "Test Notes, ALL PLUG-INS", __LINE__);
        CHECK(openings() == 1);
        r->picker_shown(false);
        fs::copy(folder, plugins / "Notes", fs::copy_options::recursive);
        fs::copy_file(clap, plugins / "Second.clap");
        r->browse_note_fx(); settle();
        CHECK(openings() == 1);
        r->picker_shown(true);
        for (int n = 0; n < 2000 && r->view().files.size() < 4; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(r->view().files.size() == 4 && openings() == 2);
    }
    CHECK(fs::exists(plugin_index_file(card.string())) && !fs::exists(plugin_opening_file(card.string())));
    { // started again: from the card
        auto r = rack();
        r->picker_shown(true); r->browse_note_fx();
        const auto files = listed(*r, 4);
        CHECK(files.size() == 4 && openings() == 2);
        r->browse(plugins.string());
        const auto all = listed(*r, 3, false);
        const auto bundle = std::find_if(all.begin(), all.end(), [](const PluginFile& f) { return f.path.find("Pack.clap") != std::string::npos; });
        CHECK(bundle != all.end() && bundle->plugins == 3 && openings() == 2);
    }
    fs::last_write_time(pack, fs::last_write_time(pack) + std::chrono::hours(1));
    { auto r = rack(); r->picker_shown(true); r->browse_note_fx(); for (int n = 0; n < 400 && openings() < 3; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5)); settle(); CHECK(openings() == 3); } // changed: once more
    fs::remove(plugin_index_file(card.string())); // deleted: a new look, no more
    { auto r = rack(); r->picker_shown(true); r->browse_note_fx(); CHECK(listed(*r, 4).size() == 4 && openings() == 5); }

    // One that stops the app: the next start does not open it; its row is there and says so; a pick opens it.
    fs::remove(plugins / "Second.clap"); fs::remove_all(plugins / "Notes");
    fs::last_write_time(pack, fs::last_write_time(pack) + std::chrono::hours(1));
    std::ofstream(stops).put('\n');
    const std::string command = "'" + self + "' --list '" + card.string() + "'";
    CHECK(std::system(command.c_str()) != 0 && openings() == 6);
    CHECK(fs::exists(plugin_opening_file(card.string())));
    CHECK(std::system(command.c_str()) == 0 && openings() == 6);
    CHECK(std::system(command.c_str()) == 0 && openings() == 6); // and the start after that
    CHECK(!fs::exists(plugin_opening_file(card.string())));
    fs::remove(stops);
    {
        auto r = rack();
        r->picker_shown(true); r->browse_note_fx(); settle();
        CHECK(r->view().files.size() == 1);
        r->browse(plugins.string()); settle();
        auto all = r->view().files;
        CHECK(all.size() == 1 && all[0].stopped && all[0].loadable() && !all[0].several() && all[0].instrument < 0 && openings() == 6);
        auto project = std::make_unique<Project>();
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", pack.string().c_str());
        load_sound(project->tracks[0], EngineKind::Midi, 0);
        project->tracks[0].note_fx.slots[0] = new_note_fx(NoteFxKind::Plugin);
        r->picker_shown(false);
        r->sync(*project);
        for (int n = 0; n < 3000 && r->status(0) == PluginStatus::Loading; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(r->status(0) == PluginStatus::Ready);
        settle();
        r->picker_shown(true); r->browse(plugins.string()); settle();
        all = r->view().files;
        CHECK(all.size() == 1 && !all[0].stopped && all[0].plugins == 3); // it opened well: looked at as any other
    }
    const fs::path data = fs::path(plugin_index_file(card.string())).parent_path();
    const std::string opening = plugin_opening_file(card.string());
    const std::string pack_line = "Melodee/Plugins/Pack.clap";
    auto bytes = [](const fs::path& file) { std::ifstream in(file, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); };
    auto load_pack = [&](PluginRack& r) {
        auto project = std::make_unique<Project>();
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", pack.string().c_str());
        load_sound(project->tracks[0], EngineKind::Midi, 0);
        project->tracks[0].note_fx.slots[0] = new_note_fx(NoteFxKind::Plugin);
        r.sync(*project);
        for (int n = 0; n < 3000 && r.status(0) != PluginStatus::Ready; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(r.status(0) == PluginStatus::Ready);
        settle();
    };
    { // a print's rack beside the app's (shell/print_engine.cpp): the app's is at a plug-in, and these files stay as they are
        PluginKnown was;
        was.path = card.string() + "/" + pack_line; was.stopped = true; was.instrument = was.note_fx = -1; was.stamp = stamp_of(pack.string());
        std::ofstream(plugin_index_file(card.string()), std::ios::binary) << plugin_index_text({was}, card.string());
        std::ofstream(note_fx_marks_file(card.string()), std::ios::binary) << pack_line << "\n";
        std::ofstream(opening, std::ios::binary) << pack_line;
        auto all = [&] {
            std::vector<std::tuple<std::string, std::string, fs::file_time_type>> out;
            for (const auto& e : fs::directory_iterator(data)) out.emplace_back(e.path().filename().string(), bytes(e.path()), fs::last_write_time(e.path()));
            std::sort(out.begin(), out.end());
            return out;
        };
        const auto before = all();
        CHECK(before.size() == 3);
        PluginRack print(*host, "print-");
        print.set_card(card.string());
        print.browse(plugins.string()); settle();
        CHECK(all() == before);
        load_pack(print);
        print.picker_shown(true); print.browse(plugins.string()); settle();
        CHECK(all() == before);
    }
    { // a card that takes no index: the name of the one that stopped the app stays until it does
        fs::remove(plugin_index_file(card.string()));
        fs::copy_file(clap, plugins / "Second.clap", fs::copy_options::overwrite_existing);
        const fs::path in_the_way = plugin_index_file(card.string()) + ".new";
        fs::create_directories(in_the_way / "kept");
        const unsigned had = openings();
        {
            auto r = rack();
            r->picker_shown(true); r->browse_note_fx();
            for (int n = 0; n < 400 && openings() == had; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            settle();
            CHECK(openings() == had + 1 && bytes(opening) == pack_line); // the other one was looked at
        }
        fs::remove_all(in_the_way);
        {
            auto r = rack();
            r->picker_shown(true); r->browse_note_fx(); settle();
            CHECK(openings() == had + 2 && !fs::exists(opening));
            const auto read = plugin_index_in(bytes(plugin_index_file(card.string())), card.string());
            CHECK(read.size() == 2 && std::count_if(read.begin(), read.end(), [](const PluginKnown& k) { return k.stopped; }) == 1);
        }
        // The same, and that one opens well when picked: its name goes, index or not.
        fs::remove(plugin_index_file(card.string()));
        fs::create_directories(in_the_way / "kept");
        std::ofstream(opening, std::ios::binary) << pack_line;
        { auto r = rack(); settle(); CHECK(bytes(opening) == pack_line); load_pack(*r); CHECK(!fs::exists(opening)); }
        fs::remove_all(in_the_way);
        fs::remove(plugins / "Second.clap");
    }
    { // the look over: that no plug-in is being opened is on the card itself
        fs::remove(plugin_index_file(card.string()));
        flush_folder = data.string(); flush_without = opening;
        flushed = -1;
        auto r = rack();
        r->picker_shown(true); r->browse_note_fx(); settle();
        CHECK(fs::exists(plugin_index_file(card.string())) && flushed == 1);
        r.reset();
        flush_folder.clear();
    }
    { // marks that are there and cannot be read are not written over, and the person is told
        const fs::path marks = note_fx_marks_file(card.string());
        fs::remove_all(marks);
        fs::create_symlink(marks.filename(), marks); // a link to itself: no one can read it, root neither, and a write would replace it
        auto r = rack();
        PluginFile f; f.path = pack.string(); f.format = PluginFormat::Clap;
        r->mark_note_fx(f, true); settle();
        CHECK(r->take_mark_failed() && !r->take_mark_failed());
        CHECK(fs::is_symlink(marks));
        fs::remove(marks);
        std::ofstream(marks) << "Melodee/Plugins/Kept.so\n";
        std::string text;
        r->mark_note_fx(f, true); settle();
        CHECK(!r->take_mark_failed() && read_card_text(marks.string(), text) && text == "Melodee/Plugins/Kept.so\nMelodee/Plugins/Pack.clap\n");
    }
    fs::remove_all(card); fs::remove(opened);
}
} // namespace

// An instrument in a Song loop of bar 2, its clip with a note on each 1/16: it is played in parts of a block, and each
// part has the loop's range and a place inside it, also after the loop's end in the same block.
void song_loop(const std::string& path) {
    auto project = std::make_unique<Project>();
    auto bank = std::make_unique<PatternBank>();
    auto host = std::make_unique<EngineHost>();
    auto rack = std::make_unique<PluginRack>(*host, "loop-");
    std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", path.c_str());
    load_sound(project->tracks[0], EngineKind::Plugin, 0);
    project->tracks[0].plugin = 0;
    auto& pattern = bank->at[0][0];
    pattern.length = 16 * sixteenth_ticks;
    for (unsigned n = 0; n < 16; ++n) {
        Event e;
        e.tick = n * sixteenth_ticks; e.length = sixteenth_ticks / 2; e.key = 60; e.velocity = 100;
        pattern.events.push_back(e);
    }
    Clip clip;
    clip.bars = 4;
    project->song.place(clip);
    project->song.loop_start = 1; project->song.loop_end = 2;
    project->tempo = 1330;
    host->load(*project, *bank);
    const unsigned before = rack->changes();
    rack->sync(*project);
    for (int n = 0; n < 3000 && rack->changes() - before < 2; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(rack->status(0) == PluginStatus::Ready);
    std::vector<int32_t> out(EngineHost::block * 2);
    auto play = [&](unsigned blocks) { for (; blocks > 0; --blocks) host->render(out.data(), EngineHost::block, 1.0f); };
    play(4);
    Other::heard.clear();
    host->send({Command::Type::Play, 0, 0, 0, 1});
    play(5000);
    unsigned parts = 0, turns = 0;
    double last = 0, frames = 0;
    const double a_frame = 133.0 / 60 / 48000;
    for (const auto& h : Other::heard) {
        const auto loop = h.at.getLoopPoints();
        const double place = h.at.getPpqPosition().orFallback(-1);
        CHECK(h.at.getIsLooping() && loop && loop->ppqStart == 4 && loop->ppqEnd == 8);
        CHECK(place >= 0 && place < 8);
        const double off = std::remainder(place - frames * a_frame, 4); // from where it should be, any number of turns on
        CHECK(std::abs(off) < 2 * a_frame);
        if (place < last) { ++turns; parts += h.frames < int(EngineHost::block); }
        last = place; frames += h.frames;
    }
    CHECK(turns >= 5 && parts > 0);
    rack.reset();
}

// The pitch the rack's output (left) holds, in Hz at the device's 48 kHz, from its rising edges after the first tenth
// of a second; 0: none.
double pitch_of(const std::vector<int32_t>& left) {
    std::vector<size_t> rising;
    for (size_t f = 4800; f < left.size(); ++f) if (left[f - 1] <= 0 && left[f] > 0) rising.push_back(f);
    if (rising.size() < 10) return 0;
    return double(rising.size() - 1) * 48000.0 / double(rising.back() - rising.front());
}

// Schwung's modules on the MPC (schwung/mpc_device.h, the MPC's device in use): the stand-in synth on a card of the
// test's. The picker's Plugins folder has Schwung at its top, and in it Synths, with the synth. A PLUGIN track plays it
// at the device's 48 kHz, in tune: it runs at 44.1 kHz, converted, so its square's 441 Hz comes out within 1%. A new
// build copied onto the card while it plays opens again by itself as that build (its square an octave up); taken off
// the card while it plays, nothing breaks, opened again it says Not on the card, and the track keeps it, with its state.
void schwung_modules(const std::string& builds) {
    namespace fs = std::filesystem;
    const fs::path card = fs::path(builds) / "card", modules = card / "Melodee/Schwung/modules", module = modules / "sound_generators/fake";
    fs::remove_all(card);
    fs::create_directories(module);
    fs::create_directories(card / "Melodee/Plugins");
    fs::copy_file(fs::path(builds) / "dsp.so", module / "dsp.so");
    fs::copy_file(fs::path(builds) / "module.json", module / "module.json");
    fs::create_directories(schwung::view_folder());
    schwung::set_card(card.string());
    auto project = std::make_unique<Project>();
    auto bank = std::make_unique<PatternBank>();
    auto host = std::make_unique<EngineHost>();
    auto rack = std::make_unique<PluginRack>(*host); // the live rack: it watches the card
    rack->set_card(card.string());

    // The picker: Schwung at the top of Plugins, Synths in it, the synth in that; back up the same way. The MPC installs
    // modules itself (Device::on_card): the folder ends with Get more (pages/modules_page.cpp), which opens nothing here.
    auto shown = [&](const std::string& title, size_t rows) {
        for (int n = 0; n < 2000; ++n) {
            const auto v = rack->view();
            if (!v.looking && v.name == title && v.files.size() == rows) return v;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return rack->view();
    };
    rack->picker_shown(true);
    rack->browse("");
    auto v = shown("", 1);
    CHECK(v.home && v.files.size() == 1 && v.files[0].name == "Schwung" && v.files[0].folder);
    rack->browse(modules.string());
    v = shown("Schwung", 2);
    CHECK(v.name == "Schwung" && v.files.size() == 2 && v.files[0].name == "Synths" && v.files[0].path == (modules / "sound_generators").string());
    CHECK(v.files.size() == 2 && v.files[1].name == "Get more" && v.files[1].more && v.files[1].folder && v.files[1].why.empty());
    rack->browse((modules / "sound_generators").string());
    v = shown("Synths", 1);
    CHECK(v.files.size() == 1 && v.files[0].name == "Fake Synth" && v.files[0].format == PluginFormat::Device && v.files[0].loadable());
    rack->browse_up();
    v = shown("Schwung", 2);
    CHECK(v.came_from == 0);
    rack->browse_up();
    v = shown("", 1);
    CHECK(v.home && v.came_from == 0);
    rack->picker_shown(false);

    std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", module.c_str());
    load_sound(project->tracks[0], EngineKind::Plugin, 0);
    project->tracks[0].plugin = 0;
    host->load(*project, *bank);
    std::vector<int32_t> out(EngineHost::block * 2);
    auto render = [&](unsigned blocks, std::vector<int32_t>* left) {
        for (; blocks > 0; --blocks) {
            host->render(out.data(), EngineHost::block, 1.0f);
            if (left) for (size_t f = 0; f < EngineHost::block; ++f) left->push_back(out[2 * f]);
        }
    };
    auto opened = [&](unsigned before) {
        for (int n = 0; n < 3000 && (rack->status(0) == PluginStatus::Loading || rack->changes() - before < 2); ++n) {
            rack->sync(*project);
            render(1, nullptr);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return rack->status(0) == PluginStatus::Ready;
    };
    auto pitch = [&] {
        // Ready comes just before the rack hands it to the engine host, which plays it from its next block: a note
        // sent before that reaches the one it replaces.
        for (int n = 0; n < 25; ++n) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); render(1, nullptr); }
        std::vector<int32_t> left;
        host->send({Command::Type::NoteOn, 0, 0, 60, 100});
        render(400, &left);
        host->send({Command::Type::NoteOff, 0, 0, 60, 0});
        render(20, nullptr);
        return pitch_of(left);
    };
    unsigned before = rack->changes();
    rack->sync(*project);
    CHECK(opened(before));
    const double first = pitch();
    CHECK(std::abs(first - 441.0) < 4.41);
    if (std::abs(first - 441.0) >= 4.41) std::fprintf(stderr, "Schwung module at 48 kHz: %.2f Hz\n", first);

    // A new build onto the card, as the manager or a computer copies one: opened again once it holds still.
    fs::copy_file(fs::path(builds) / "dsp-50.so", module / "dsp.so", fs::copy_options::overwrite_existing);
    fs::last_write_time(module / "dsp.so", fs::last_write_time(module / "dsp.so") + std::chrono::seconds(10));
    std::string notice;
    for (int n = 0; n < 1000 && notice.empty(); ++n) {
        render(4, nullptr); // it plays on meanwhile
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        notice = rack->reload_notice();
    }
    CHECK(notice == "Fake Synth");
    before = rack->changes();
    rack->sync(*project);
    CHECK(opened(before));
    const double second = pitch();
    CHECK(std::abs(second - 882.0) < 8.82);
    if (std::abs(second - 882.0) >= 8.82) std::fprintf(stderr, "new build at 48 kHz: %.2f Hz\n", second);

    // Taken off the card while it plays: it plays on; opened again, it is not there, and the track keeps it.
    const auto kept = rack->state(0);
    fs::remove_all(module);
    host->send({Command::Type::NoteOn, 0, 0, 60, 100});
    render(300, nullptr);
    host->send({Command::Type::NoteOff, 0, 0, 60, 0});
    rack->reload(0);
    rack->sync(*project);
    for (int n = 0; n < 3000 && rack->status(0) != PluginStatus::Failed; ++n) { // its state read whole first (no block now:
        std::this_thread::sleep_for(std::chrono::milliseconds(2));          // asked of it once none ran for a while)
        rack->sync(*project);                                               // and synced as the shell does, each tick
    }
    PluginPanel panel;
    rack->panel(0, 0, panel);
    CHECK(rack->status(0) == PluginStatus::Failed && std::string(panel.error) == "Not on the card");
    CHECK(rack->holds(0) && project->tracks[0].plugin == 0 && std::string(project->plugins[0].path) == module.string());
    CHECK(!kept.empty() && rack->state(0) == kept);
    render(20, nullptr);
    rack.reset();
    schwung::set_card("");
    fs::remove_all(card);
}

// A Schwung synth that plays the input it reads (its module.json says "audio_in"), on a PLUGIN track, the transport
// stopped and no key held: asleep after half a second of silence (plugin/idle_gate.h), the input wakes it in the block
// it arrives in, as the app hands it over (schwung/module_host.h module_input_heard(), at Schwung's 44.1 kHz), and
// silence puts it to sleep again. One whose module.json says nothing of input sleeps through it.
void schwung_input(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "input card", modules = card / "Melodee/Schwung/modules/sound_generators";
    fs::remove_all(card);
    fs::create_directories(card / "Melodee/Plugins");
    for (const bool hears : {true, false}) {
        // Its folder's name ends in -thru: the stand-in plays the page's input (tests/schwung/fake_module/dsp.c).
        const std::string id = hears ? "hears-thru" : "deaf-thru";
        const fs::path module = modules / id;
        fs::create_directories(module);
        fs::copy_file(fs::path(builds) / "dsp.so", module / "dsp.so");
        std::ofstream(module / "module.json") << "{\"id\": \"" << id << "\", \"name\": \"" << id << "\", \"version\": \"1.0.0\", "
            << "\"api_version\": 2, \"component_type\": \"sound_generator\", \"dsp\": \"dsp.so\", \"capabilities\": {\"audio_out\": true, "
            << "\"midi_in\": true" << (hears ? ", \"audio_in\": true" : "") << "}}";
    }
    schwung::set_card(card.string());
    for (const bool hears : {true, false}) {
        const std::string what = hears ? "a module that reads the input" : "one that says nothing of input";
        const fs::path module = modules / (hears ? "hears-thru" : "deaf-thru");
        auto project = std::make_unique<Project>();
        auto bank = std::make_unique<PatternBank>();
        auto host = std::make_unique<EngineHost>();
        auto rack = std::make_unique<PluginRack>(*host, "input-");
        rack->set_card(card.string());
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", module.c_str());
        load_sound(project->tracks[0], EngineKind::Plugin, 0);
        project->tracks[0].plugin = 0;
        host->load(*project, *bank);
        // As MelodeeApp::render(): the input handed to the modules, then the block made; the microphone, at `level`.
        std::vector<int32_t> out(EngineHost::block * 2), input(EngineHost::block * 2);
        auto render = [&](unsigned blocks, float level) {
            std::fill(input.begin(), input.end(), int32_t(level * 2147483647.0f));
            bool all = true, none = true; // of the last block: every frame of it sounding, or none
            for (; blocks > 0; --blocks) {
                schwung::module_input_heard({input.data(), nullptr, unsigned(InputSource::Mic), false, 1.0f, 44100});
                host->render(out.data(), EngineHost::block, 1.0f);
                all = none = true;
                for (size_t f = 0; f < EngineHost::block; ++f) { all = all && out[2 * f] != 0; none = none && out[2 * f] == 0; }
            }
            return std::pair<bool, bool>(all, none);
        };
        const unsigned before = rack->changes();
        rack->sync(*project);
        for (int n = 0; n < 3000 && (rack->status(0) == PluginStatus::Loading || rack->changes() - before < 2); ++n) {
            render(1, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(rack->status(0) == PluginStatus::Ready);
        render(200, 0); // 0.58 s of silence
        CHECK(rack->idle(0));
        if (!rack->idle(0)) std::fprintf(stderr, "%s: awake after 0.58 s of silence\n", what.c_str());
        if (hears) { // noise of about -138 dB, either sign, far under IdleGate's quiet level (-100 dB): asleep through it
            for (const float level : {-1.26e-7f, 1.26e-7f}) {
                render(20, level);
                CHECK(rack->idle(0));
                if (!rack->idle(0)) std::fprintf(stderr, "%s: woken by noise at %g\n", what.c_str(), double(level));
            }
            render(1, 1.2e-5f); // just over it: woken
            CHECK(!rack->idle(0));
            render(200, 0);
            CHECK(rack->idle(0));
        }
        const auto first = render(1, 0.25f);
        if (hears) {
            CHECK(first.first && !rack->idle(0));
            if (!first.first) std::fprintf(stderr, "%s: the input's first block not heard (asleep: %d)\n", what.c_str(), int(rack->idle(0)));
            CHECK(render(20, 0.25f).first && !rack->idle(0)); // awake while it hears it
        } else {
            CHECK(first.second && rack->idle(0));
            CHECK(render(20, 0.25f).second && rack->idle(0)); // asleep through it
        }
        CHECK(render(200, 0).second && rack->idle(0)); // silence again: asleep again
        if (hears) CHECK(render(1, 0.25f).first); // and woken again by the next
        rack.reset();
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// A Schwung module on a card of the test's, on a PLUGIN track of its own rack, as the tests below play one: `module`
// in Melodee/Schwung/modules on `card`, opened on track 0 (with `effect`, a module of its own, in track 0's first
// effect slot when given), at Schwung's 44.1 kHz. Rendered as the device's audio thread does.
struct ModuleTrack {
    std::unique_ptr<Project> project = std::make_unique<Project>();
    std::unique_ptr<PatternBank> bank = std::make_unique<PatternBank>();
    std::unique_ptr<EngineHost> host = std::make_unique<EngineHost>();
    std::unique_ptr<PluginRack> rack;
    std::vector<int32_t> out = std::vector<int32_t>(EngineHost::block * 2);
    ModuleTrack(const std::string& card, const std::string& module, const std::string& effect = "") {
        rack = std::make_unique<PluginRack>(*host, "module-");
        rack->set_card(card);
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", module.c_str());
        load_sound(project->tracks[0], EngineKind::Plugin, 0);
        project->tracks[0].plugin = 0;
        if (!effect.empty()) {
            std::snprintf(project->plugins[1].path, sizeof(project->plugins[1].path), "%s", effect.c_str());
            project->tracks[0].fx.slots[0] = {plugin_effect_kind, false, {1, 0, 0, 0, 0, 0}};
        }
        host->load(*project, *bank);
    }
    ~ModuleTrack() { rack.reset(); }
    // Blocks of 128 frames; each one's left channel kept in `left` when given. `paced`: one each 2 ms, as the device
    // asks for them (a source renders ahead of them on its own thread).
    void render(unsigned blocks, std::vector<int32_t>* left = nullptr, bool paced = false) {
        for (; blocks > 0; --blocks) {
            host->render(out.data(), EngineHost::block, 1.0f);
            if (left) for (size_t f = 0; f < EngineHost::block; ++f) left->push_back(out[2 * f]);
            if (paced) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    bool open(unsigned entries = 1) {
        const unsigned before = rack->changes();
        rack->sync(*project);
        auto ready = [&] {
            for (unsigned e = 0; e < entries; ++e) if (rack->status(e) != PluginStatus::Ready) return false;
            return true;
        };
        for (int n = 0; n < 3000 && (!ready() || rack->changes() - before < 2); ++n) {
            render(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        render(25, nullptr, true); // Ready comes just before the engine host plays it, from its next block
        return ready();
    }
};

// A module's folder on `card` (sound_generators or audio_fx): `library` from the test's builds as its `file`, and a
// module.json of `json`.
std::string module_on(const std::string& builds, const std::filesystem::path& card, const std::string& kind, const std::string& id,
                      const std::string& library, const std::string& file, const std::string& json) {
    namespace fs = std::filesystem;
    const fs::path module = card / "Melodee/Schwung/modules" / kind / id;
    fs::create_directories(module);
    fs::create_directories(card / "Melodee/Plugins");
    fs::copy_file(fs::path(builds) / library, module / file, fs::copy_options::overwrite_existing);
    std::ofstream(module / "module.json") << json;
    return module.string();
}

// Issue 1 of the final review: a source (a module that takes no MIDI and renders ahead on its own thread, as Radio
// Garden) late to sound, as a stream connecting: silent for 400 of its blocks (1.16 s), the transport stopped and no
// key held. It is never put to sleep while open, so it is heard once it sounds.
void schwung_late_source(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "late card";
    fs::remove_all(card);
    const auto module = module_on(builds, card, "sound_generators", "late", "source-late.so", "dsp.so",
        "{\"id\": \"late\", \"name\": \"Late Source\", \"version\": \"1.0.0\", \"api_version\": 2, \"component_type\": "
        "\"sound_generator\", \"dsp\": \"dsp.so\", \"capabilities\": {\"audio_out\": true, \"midi_in\": false}}");
    schwung::set_card(card.string());
    {
        ModuleTrack t(card.string(), module);
        CHECK(t.open());
        std::vector<int32_t> left;
        size_t heard = 0;
        for (unsigned b = 0; b < 900 && !heard; ++b) {
            left.clear();
            t.render(1, &left, true);
            if (std::any_of(left.begin(), left.end(), [](int32_t v) { return v != 0; })) heard = b + 1;
            if (b == 300) {
                CHECK(!t.rack->idle(0)); // 0.87 s of silence in: awake
                if (t.rack->idle(0)) std::fprintf(stderr, "late source: asleep after %u blocks of silence\n", b);
            }
        }
        CHECK(heard > 0);
        if (!heard) std::fprintf(stderr, "late source: not heard in 2.6 s, the transport stopped (asleep: %d)\n", int(t.rack->idle(0)));
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// Issue 2: a Schwung effect with a long tail (the stand-in effect built with an echo 44100 frames late, one second at
// Schwung's rate) after the stand-in synth: a short note, then nothing in the effect's input for a second. Its echo is
// heard a second after the note, in time, the transport stopped and playing: the effect is not put to sleep in the gap.
void schwung_echo(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "echo card";
    fs::remove_all(card);
    const auto synth = module_on(builds, card, "sound_generators", "fake", "dsp.so", "dsp.so",
        "{\"id\": \"fake\", \"name\": \"Fake\", \"version\": \"1.0.0\", \"api_version\": 2, \"component_type\": "
        "\"sound_generator\", \"dsp\": \"dsp.so\", \"capabilities\": {\"audio_out\": true, \"midi_in\": true}}");
    const auto echo = module_on(builds, card, "audio_fx", "echo", "echo.so", "echo.so",
        "{\"id\": \"echo\", \"name\": \"Echo\", \"version\": \"1.0.0\", \"api_version\": 2, \"component_type\": "
        "\"audio_fx\", \"capabilities\": {\"chainable\": true}}");
    schwung::set_card(card.string());
    for (const bool playing : {false, true}) {
        const char* what = playing ? "playing" : "stopped";
        ModuleTrack t(card.string(), synth, echo);
        CHECK(t.open(2));
        if (playing) t.host->send({Command::Type::Play, 0, 0, 0, 0});
        t.render(300, nullptr, false); // a second of silence: both may sleep
        std::vector<int32_t> left;
        t.host->send({Command::Type::NoteOn, 0, 0, 60, 100});
        t.render(20, &left); // 58 ms
        t.host->send({Command::Type::NoteOff, 0, 0, 60, 0});
        t.render(600, &left); // 1.8 s on
        // The note: from its first frame that sounds. Its echo: the first frame that sounds after a gap of a third of a
        // second; heard 44100 frames after the note, within a block.
        size_t note = 0, gap = 0, again = 0;
        while (note < left.size() && left[note] == 0) ++note;
        for (size_t f = note; f < left.size() && !again; ++f) {
            if (left[f] == 0) ++gap;
            else if (gap > 14700) again = f;
            else gap = 0;
        }
        CHECK(note < left.size() && again > 0);
        const long late = long(again) - long(note) - 44100;
        CHECK(again > 0 && std::labs(late) <= long(EngineHost::block));
        if (!again || std::labs(late) > long(EngineHost::block))
            std::fprintf(stderr, "echo, transport %s: note at %zu, echo at %zu (asleep: %d)\n", what, note, again, int(t.rack->idle(1)));
        if (playing) t.host->send({Command::Type::Stop, 0, 0, 0, 0});
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// The stand-in synth's module.json from the test's builds, its id `id` (one folder each).
std::string fake_json(const std::string& builds, const std::string& id) {
    std::ifstream in(std::filesystem::path(builds) / "module.json");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::string was = "\"id\": \"fake\"";
    if (auto at = text.find(was); at != std::string::npos) text.replace(at, was.size(), "\"id\": \"" + id + "\"");
    return text;
}

// A looper (Test Loop, tests/vst2_fixture.cpp) in an effect slot after the stand-in synth: it goes on with nothing in its
// input, its tail unknown or endless, until stop_tails() (Stop with the transport stopped). Then it is silent within a
// block, cleared so nothing of it comes back, and asleep; what is played next starts it again.
void loop_until_stop(const std::string& builds, const std::string& looper) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "loop card", log = fs::path(builds) / "loop.log";
    fs::remove_all(card);
    const auto synth = module_on(builds, card, "sound_generators", "loop-synth", "dsp.so", "dsp.so", fake_json(builds, "loop-synth"));
    schwung::set_card(card.string());
    setenv("FIXTURE_LOOP", log.c_str(), 1);
    auto cleared = [&] { std::ifstream in(log); std::string line; int n = 0; while (std::getline(in, line)) ++n; return n; };
    for (const char* tail : {"0", "2147483647"}) {
        setenv("FIXTURE_TAIL", tail, 1);
        ModuleTrack t(card.string(), synth, looper);
        CHECK(t.open(2));
        auto sounds = [&](unsigned blocks, bool paced = false) {
            std::vector<int32_t> left;
            t.render(blocks, &left, paced);
            return std::any_of(left.begin(), left.end(), [](int32_t v) { return v != 0; });
        };
        auto play = [&] {
            t.host->send({Command::Type::NoteOn, 0, 0, 60, 100});
            t.render(5);
            t.host->send({Command::Type::NoteOff, 0, 0, 60, 0});
            t.render(5);
        };
        play();
        t.render(345 * 20);
        CHECK(sounds(400) && !t.rack->idle(1)); // 20 s on, nothing in
        const int before = cleared();
        t.rack->stop_tails();
        t.render(1); // faded out in this one
        CHECK(!sounds(100, true)); // 0.2 s for the rack's thread to clear it
        CHECK(!sounds(400) && t.rack->idle(1));
        CHECK(cleared() == before + 1);
        if (cleared() != before + 1 || !t.rack->idle(1)) std::fprintf(stderr, "looper, tail %s: cleared %d times, asleep: %d\n", tail, cleared() - before, int(t.rack->idle(1)));
        play();
        CHECK(sounds(400) && !t.rack->idle(1));
    }
    unsetenv("FIXTURE_TAIL");
    unsetenv("FIXTURE_LOOP");
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// Issue 6: notes for a Schwung synth whose block is refused, as another thread holds the module (a preset set on the
// rack's thread while it slept, which the stand-in takes a second over in a folder named -slow): kept for its next
// block, in order, note-offs included. On, off, on while it is held: the second sounds once it is let go, and its off
// ends it.
void schwung_kept_notes(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "kept card";
    fs::remove_all(card);
    const auto module = module_on(builds, card, "sound_generators", "keep-slow", "dsp.so", "dsp.so", fake_json(builds, "keep-slow"));
    schwung::set_card(card.string());
    {
        ModuleTrack t(card.string(), module);
        CHECK(t.open());
        t.render(300); // asleep, no block for a while: a call goes to the module itself
        CHECK(t.rack->idle(0));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        t.rack->select_program(0, 5);
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); // the rack's thread in it now, for a second
        auto sounding = [&](unsigned blocks) {
            std::vector<int32_t> left;
            t.render(blocks, &left);
            return std::any_of(left.end() - long(EngineHost::block * std::min(blocks, 10u)), left.end(), [](int32_t v) { return v != 0; });
        };
        t.host->send({Command::Type::NoteOn, 0, 0, 60, 100});
        t.render(5, nullptr, true);
        t.host->send({Command::Type::NoteOff, 0, 0, 60, 0});
        t.render(5, nullptr, true);
        t.host->send({Command::Type::NoteOn, 0, 0, 62, 100});
        const bool held = !sounding(5); // refused: silent
        CHECK(held);
        std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // let go
        const bool heard = sounding(40);
        CHECK(heard);
        if (!held || !heard) std::fprintf(stderr, "kept notes: silent while held %d, heard after %d\n", int(held), int(heard));
        t.host->send({Command::Type::NoteOff, 0, 0, 62, 0});
        CHECK(!sounding(40)); // no note left on
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// A module's saved state (schwung/module_plugin.cpp) as JSON.
juce::var parsed(const std::vector<uint8_t>& bytes) {
    return juce::JSON::parse(juce::String::fromUTF8(reinterpret_cast<const char*>(bytes.data()), int(bytes.size())));
}

// Issue 3: every plug-in's state read at once (a save, an autosave) while two Schwung synths are held, each by another
// thread (stand-ins in folders named -slow, tests/schwung/fake_module/dsp.c): the first by a preset set on the rack's
// thread while it slept, the second by the thread that plays them, held up a second by a note of velocity 1 in its
// block. The whole read takes 200 ms or so, not each one's wait in turn, and each gives the last state kept for it,
// with its values as they are now (the first's newer preset among them, the preset they were read for kept beside
// them), and both are said to be not read whole.
void schwung_states_held(const std::string& builds) {
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "held card";
    fs::remove_all(card);
    const auto first = module_on(builds, card, "sound_generators", "one-slow", "dsp.so", "dsp.so", fake_json(builds, "one-slow"));
    const auto second = module_on(builds, card, "sound_generators", "two-slow", "dsp.so", "dsp.so", fake_json(builds, "two-slow"));
    schwung::set_card(card.string());
    {
        ModuleTrack t(card.string(), first);
        std::snprintf(t.project->plugins[1].path, sizeof(t.project->plugins[1].path), "%s", second.c_str());
        load_sound(t.project->tracks[1], EngineKind::Plugin, 0);
        t.project->tracks[1].plugin = 1;
        t.host->load(*t.project, *t.bank);
        CHECK(t.open(2));
        t.render(300); // both asleep
        const auto before = t.rack->states();
        CHECK(!before[0].empty() && !before[1].empty());
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // no block lately: the preset set goes to it directly
        t.rack->select_program(0, 5);
        std::atomic<bool> done {false};
        t.host->send({Command::Type::NoteOn, 1, 0, 60, 1});
        std::thread audio([&] { while (!done) t.render(1, nullptr, true); });
        std::this_thread::sleep_for(std::chrono::milliseconds(200)); // both held now, for a second
        const auto from = Clock::now();
        uint32_t late = 0;
        const auto held = t.rack->states(&late);
        const double took = std::chrono::duration<double>(Clock::now() - from).count();
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        done = true;
        audio.join();
        CHECK(took < 0.45);
        const auto was = parsed(before[0]), first = parsed(held[0]);
        const bool now = first["values"]["preset"].toString() == "5" && int(first["preset"]) == int(was["preset"])
                      && first["values"]["level"] == was["values"]["level"] && first["state"] == was["state"];
        CHECK(now);
        CHECK(held[1] == before[1]);
        CHECK(late == 3u);
        if (took >= 0.45 || !now || held[1] != before[1] || late != 3u)
            std::fprintf(stderr, "states, two modules held: %.2f s, first: preset %s among its values, %s kept; second as kept %d; late 0x%x\n",
                         took, first["values"]["preset"].toString().toRawUTF8(), first["preset"].toString().toRawUTF8(), int(held[1] == before[1]),
                         unsigned(late));
        t.host->send({Command::Type::NoteOff, 1, 0, 60, 0});
        t.render(20);
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}


// Extra round: one Schwung synth late (the thread that plays them held up a second by a note of velocity 1 in its
// block, its state not answered) before a healthy one in the same read of every state: the late one has its share of
// the 200 ms, not all of it, and the healthy one is read as it is now (a value turned since its last read), whole.
void schwung_healthy_after_stuck(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "healthy card";
    fs::remove_all(card);
    const auto stuck = module_on(builds, card, "sound_generators", "stuck-slow", "dsp.so", "dsp.so", fake_json(builds, "stuck-slow"));
    const auto healthy = module_on(builds, card, "sound_generators", "healthy", "dsp.so", "dsp.so", fake_json(builds, "healthy"));
    schwung::set_card(card.string());
    {
        ModuleTrack t(card.string(), stuck);
        std::snprintf(t.project->plugins[1].path, sizeof(t.project->plugins[1].path), "%s", healthy.c_str());
        load_sound(t.project->tracks[1], EngineKind::Plugin, 0);
        t.project->tracks[1].plugin = 1;
        t.host->load(*t.project, *t.bank);
        CHECK(t.open(2));
        t.render(300);
        std::this_thread::sleep_for(std::chrono::milliseconds(60)); // no block lately: asked of the module itself
        const auto before = parsed(t.rack->state(1));
        PluginPanel panel;
        t.rack->panel(1, 0, panel);
        CHECK(std::string(panel.params[0].name) == "Level");
        t.rack->set_param(1, 0, plugin_param_max); // its level all the way up: in its state, once it plays
        t.render(30);
        t.host->send({Command::Type::NoteOn, 0, 0, 60, 1});
        std::atomic<bool> done {false};
        std::thread audio([&] { while (!done) t.render(1, nullptr, true); });
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the first's block a second long now
        uint32_t late = 0;
        const auto read = t.rack->states(&late);
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        done = true;
        audio.join();
        const auto own = juce::JSON::parse(parsed(read[1])["state"].toString());
        const bool newest = double(own["level"]) > 0.95 && double(juce::JSON::parse(before["state"].toString())["level"]) < 0.95;
        CHECK(newest);
        CHECK(late == 1u);
        if (!newest || late != 1u)
            std::fprintf(stderr, "a healthy synth after a late one: its state's level %s (before %s), late 0x%x\n",
                         own["level"].toString().toRawUTF8(), juce::JSON::parse(before["state"].toString())["level"].toString().toRawUTF8(), unsigned(late));
        t.host->send({Command::Type::NoteOff, 0, 0, 60, 0});
        t.render(20);
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// Extra round: a Schwung synth whose track sleeps (freeze plan F2d) while its state cannot be read (the thread that
// plays it held up two seconds): not put to sleep with an older state, but put off; it sleeps once read, with its
// newest. Last round: its sleep asked again meanwhile never holds the rack's lock long, as another thread (the shell's)
// finds it: a module held costs nothing, one that is not a few blocks at most.
void schwung_sleep_put_off(const std::string& builds) {
    namespace fs = std::filesystem;
    const float rate_was = dsp::device_rate;
    dsp::device_rate = 44100;
    const fs::path card = fs::path(builds) / "sleep card";
    fs::remove_all(card);
    const auto module = module_on(builds, card, "sound_generators", "sleep-slow", "dsp.so", "dsp.so", fake_json(builds, "sleep-slow"));
    schwung::set_card(card.string());
    {
        ModuleTrack t(card.string(), module);
        CHECK(t.open());
        t.render(300);
        std::this_thread::sleep_for(std::chrono::milliseconds(60)); // no block lately: asked of the module itself
        const auto before = parsed(t.rack->state(0));
        t.rack->set_param(0, 0, plugin_param_max); // its level all the way up
        t.render(30);
        t.host->send({Command::Type::NoteOn, 0, 0, 60, 1});
        std::atomic<bool> done {false};
        std::thread audio([&] { while (!done) t.render(1, nullptr, true); });
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // its block a second long now
        t.rack->sync(*t.project, 1u); // track 1 frozen deep: its synth to sleep
        const auto slept = std::chrono::steady_clock::now();
        double longest = 0; // the longest another thread waited for the rack, while its sleep is asked again
        std::thread shell([&] {
            std::this_thread::sleep_until(slept + std::chrono::milliseconds(450)); // the first ask is over
            while (std::chrono::steady_clock::now() < slept + std::chrono::milliseconds(3800)) {
                const auto from = std::chrono::steady_clock::now();
                (void)t.rack->holds(0);
                longest = std::max(longest, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
        std::this_thread::sleep_until(slept + std::chrono::milliseconds(800));
        t.host->send({Command::Type::NoteOn, 0, 0, 61, 1}); // a second more, past the sleep's first retry
        std::this_thread::sleep_until(slept + std::chrono::milliseconds(2200));
        t.host->send({Command::Type::NoteOff, 0, 0, 60, 0});
        t.host->send({Command::Type::NoteOff, 0, 0, 61, 0});
        shell.join();
        std::this_thread::sleep_until(slept + std::chrono::milliseconds(4300)); // read again, now that it answers
        done = true;
        audio.join();
        CHECK(longest < 0.02);
        if (longest >= 0.02) std::fprintf(stderr, "a sleep put off, asked again: the rack held %.0f ms\n", longest * 1000);
        t.host->send({Command::Type::NoteOn, 0, 0, 62, 100});
        std::vector<int32_t> left;
        t.render(100, &left);
        t.host->send({Command::Type::NoteOff, 0, 0, 62, 0});
        int32_t peak = 0;
        for (auto v : left) peak = std::max(peak, std::abs(v));
        const auto kept = parsed(t.rack->state(0));
        const auto own = juce::JSON::parse(kept["state"].toString());
        const bool newest = double(own["level"]) > 0.95 && double(juce::JSON::parse(before["state"].toString())["level"]) < 0.95;
        CHECK(newest);
        CHECK(peak == 0); // asleep in the end
        if (!newest || peak != 0)
            std::fprintf(stderr, "a synth put to sleep while late: its kept state's level %s (before %s), peak %d after\n",
                         own["level"].toString().toRawUTF8(), juce::JSON::parse(before["state"].toString())["level"].toString().toRawUTF8(), int(peak));
        t.render(20);
    }
    schwung::set_card("");
    fs::remove_all(card);
    dsp::device_rate = rate_was;
}

// Issue 5 of the final review: an input on a plug-in's page, held for it (its page busy), while the plug-in in that
// entry is replaced by another: dropped, never handed to the new one, which takes the next input made on its page.
void held_inputs(const std::string& builds) {
    namespace fs = std::filesystem;
    const fs::path first = fs::path(builds) / "first.page", second = fs::path(builds) / "second.page";
    std::ofstream(first).put('\n');
    std::ofstream(second).put('\n');
    auto project = std::make_unique<Project>();
    auto bank = std::make_unique<PatternBank>();
    auto host = std::make_unique<EngineHost>();
    auto rack = std::make_unique<PluginRack>(*host, "page-");
    std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", first.c_str());
    load_sound(project->tracks[0], EngineKind::Plugin, 0);
    project->tracks[0].plugin = 0;
    host->load(*project, *bank);
    std::vector<int32_t> out(EngineHost::block * 2);
    auto ready = [&](int which) {
        for (int n = 0; n < 3000 && !(rack->status(0) == PluginStatus::Ready && Paged::opened == which); ++n) {
            host->render(out.data(), EngineHost::block, 1.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return rack->status(0) == PluginStatus::Ready && Paged::opened == which;
    };
    auto frames = [&](unsigned n) { // the page goes on: n frames drawn
        const uint64_t from = rack->screen_frames();
        for (int k = 0; k < 500 && rack->screen_frames() < from + n; ++k) {
            ScreenView view;
            view.entry = 0;
            rack->screen_view(view);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return rack->screen_frames() >= from + n;
    };
    const int before = Paged::opened;
    rack->sync(*project);
    CHECK(ready(before + 1));
    ScreenView view;
    view.entry = 0;
    rack->screen_view(view);
    CHECK(frames(2));
    ScreenInput input;
    input.key = ScreenKey::Wheel;
    input.value = 7;
    Paged::busy = true;
    CHECK(rack->screen_input(0, input)); // taken by the rack, held: the page is busy
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", second.c_str());
    rack->sync(*project);
    CHECK(ready(before + 2));
    Paged::busy = false;
    CHECK(frames(3));
    input.value = 9;
    CHECK(rack->screen_input(0, input));
    CHECK(frames(3));
    const auto heard = Paged::inputs();
    CHECK((heard == std::vector<std::pair<int, int>> {{before + 2, 9}}));
    if (heard != std::vector<std::pair<int, int>> {{before + 2, 9}})
        for (const auto& [which, value] : heard) std::fprintf(stderr, "held inputs: plug-in %d got %d\n", which - before, value);
    view.entry = no_plugin;
    rack->screen_view(view);
    rack.reset();
}

// A clip of four bars on the first track, a note each 1/8 rising, played as the song.
void clip_of_notes(Project& project, PatternBank& bank) {
    auto& pattern = bank.at[0][0];
    pattern.length = 16 * sixteenth_ticks;
    for (unsigned n = 0; n < 8; ++n) {
        Event e;
        e.tick = n * 2 * sixteenth_ticks; e.length = sixteenth_ticks; e.key = uint8_t(48 + n); e.velocity = 100;
        pattern.events.push_back(e);
    }
    Clip clip;
    clip.bars = 4;
    project.song.place(clip);
}

// A Schwung MIDI effect on the MPC (schwung/midi_fx.h): the stand-in arpeggiator (tests/schwung/fake_midi_fx) on a card
// of the test's, in Melodee/Schwung/modules/midi_fx, beside the stand-in synth. The MIDI FX picker lists it; in the
// plug-in picker's Schwung folder it is under MIDI FX, and no insert there, and the synth is no MIDI FX. In a MIDI
// track's first MIDI FX slot, at the device's 48 kHz: held keys, the first at once, then a step each sixteenth (stopped:
// counted out at 120 BPM: 6000 frames, the 47th block). Made "stubborn" (it sends no off at Stop, nor once its keys are
// let go of, and leaves its note sounding), each note it plays ends all the same when it is bypassed, taken out of the
// chain, stopped or unloaded: the host ends it. A project naming the synth in a MIDI FX slot: not opened there, the
// reason said, the entry kept. And a clip played through it is the same after, byte for byte.
void schwung_midi_fx(const std::string& builds) {
    namespace fs = std::filesystem;
    const fs::path card = fs::path(builds) / "card", modules = card / "Melodee/Schwung/modules", arp = modules / "midi_fx/fake-arp",
                   synth = modules / "sound_generators/fake";
    fs::remove_all(card);
    fs::create_directories(arp);
    fs::create_directories(synth);
    fs::create_directories(card / "Melodee/Plugins");
    fs::copy_file(fs::path(builds) / "midi_fx.so", arp / "dsp.so");
    fs::copy_file(fs::path(builds) / "midi_fx.json", arp / "module.json");
    fs::copy_file(fs::path(builds) / "dsp.so", synth / "dsp.so");
    fs::copy_file(fs::path(builds) / "module.json", synth / "module.json");
    schwung::set_card(card.string());
    {
        auto host = std::make_unique<EngineHost>();
        PluginRack rack(*host, "midi-fx-");
        rack.set_card(card.string());
        auto shown = [&](const std::string& title, size_t rows) {
            for (int n = 0; n < 2000; ++n) {
                const auto v = rack.view();
                if (!v.looking && !v.note_fx && v.name == title && v.files.size() == rows) return v;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return rack.view();
        };
        rack.picker_shown(true);
        rack.browse_note_fx();
        auto files = listed(rack, 2);
        expect(files, "Fake Arp, ALL PLUG-INS", __LINE__);
        CHECK(!files.empty() && files[0].format == PluginFormat::Device && files[0].path == arp.string() && files[0].note_fx == 1);
        rack.browse(modules.string());
        auto v = shown("Schwung", 3);
        expect(v.files, "Synths, MIDI FX, Get more", __LINE__);
        rack.browse(arp.parent_path().string());
        v = shown("MIDI FX", 1);
        CHECK(v.files.size() == 1 && v.files[0].name == "Fake Arp" && v.files[0].loadable() && v.files[0].note_fx == 1 && v.files[0].instrument == 0);
        CHECK(!v.files.empty() && note_fx_why(v.files[0]).empty() && insert_why(v.files[0]) == "MIDI FX only");
        rack.browse(synth.parent_path().string());
        v = shown("Synths", 1);
        CHECK(v.files.size() == 1 && v.files[0].loadable() && !note_fx_why(v.files[0]).empty() && insert_why(v.files[0]).empty());
        rack.picker_shown(false);
    }
    Notes all;
    {
        Slot s(arp.string(), 0, false);
        auto run = [&](unsigned blocks) {
            const auto notes = s.run(blocks);
            all.insert(all.end(), notes.begin(), notes.end());
            return notes;
        };
        const std::string stubborn = R"({"values": {"stubborn": "1"}})";
        s.rack->restore(0, std::vector<uint8_t>(stubborn.begin(), stubborn.end())); // opened again so
        s.open(false);
        const auto state = s.rack->state(0);
        CHECK(std::string(state.begin(), state.end()).find("\"stubborn\": \"1\"") != std::string::npos);
        run(4);
        s.on(60);
        s.on(64);
        CHECK((run(40) == Notes {{true, 60}}));
        CHECK((run(20) == Notes {{false, 60}, {true, 64}}));
        // Bypassed: its note ends; the keys let go of meanwhile, it plays nothing after.
        s.bypass(true);
        CHECK(has_note(run(3), false, 64) && ended(all));
        s.off(60);
        s.off(64);
        CHECK(!any_on(run(10)));
        s.bypass(false);
        CHECK(!any_on(run(100)) && ended(all));
        // Its key let go of: its note left sounding. Taken out of the chain: ended. Put back.
        s.on(62);
        CHECK((run(3) == Notes {{true, 62}}));
        s.off(62);
        CHECK(run(3).empty());
        s.keep(false);
        CHECK(has_note(run(3), false, 62) && ended(all));
        run(3);
        s.keep(true);
        CHECK(!any_on(run(100)) && ended(all));
        // Stopped while it plays on the clock.
        s.host->send({Command::Type::Play, 0, 0, 0, 0});
        run(2);
        s.on(65);
        CHECK(has_note(run(3), true, 65));
        s.host->send({Command::Type::Stop});
        CHECK(has_note(run(3), false, 65) && ended(all));
        s.off(65);
        CHECK(!any_on(run(100)) && ended(all));
        // Unloaded: the entry let go of while a note sounds.
        s.on(67);
        CHECK((run(3) == Notes {{true, 67}}));
        const unsigned before = s.rack->changes();
        s.project->plugins[0].path[0] = 0;
        s.rack->sync(*s.project);
        // A change counted in sync(), one once it is offered to go (as Slot::open()); the next block takes that.
        for (int n = 0; n < 3000 && s.rack->changes() - before < 2; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        CHECK(s.rack->status(0) == PluginStatus::None);
        CHECK(has_note(run(3), false, 67) && ended(all));
        s.off(67);
        run(3);
    }
    CHECK(ended(all));
    { // The synth named in a MIDI FX slot (a project made elsewhere): not opened there, said why; the project keeps it.
        auto project = std::make_unique<Project>();
        auto bank = std::make_unique<PatternBank>();
        auto host = std::make_unique<EngineHost>();
        auto rack = std::make_unique<PluginRack>(*host, "midi-fx-synth-");
        std::snprintf(project->plugins[0].path, sizeof(project->plugins[0].path), "%s", synth.c_str());
        load_sound(project->tracks[0], EngineKind::Midi, 0);
        project->tracks[0].note_fx.slots[0] = new_note_fx(NoteFxKind::Plugin);
        host->load(*project, *bank);
        rack->sync(*project);
        for (int n = 0; n < 3000 && rack->status(0) != PluginStatus::Failed; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        PluginPanel panel;
        rack->panel(0, 0, panel);
        CHECK(rack->status(0) == PluginStatus::Failed && std::string(panel.error) == "Not a MIDI FX");
        if (std::string(panel.error) != "Not a MIDI FX") std::fprintf(stderr, "the synth in a MIDI FX slot: %s\n", panel.error);
        CHECK(rack->holds(0) && std::string(project->plugins[0].path) == synth.string() && project->tracks[0].note_fx.slots[0].kind == NoteFxKind::Plugin);
        rack.reset();
    }
    { // A clip through it, the song playing: the project as it was.
        Slot s(arp.string(), 0, false, clip_of_notes);
        const auto before = save_project(*s.project, *s.bank);
        s.run(4);
        s.host->send({Command::Type::Play, 0, 0, 0, 1});
        auto notes = s.run(800);
        s.host->send({Command::Type::Stop});
        const auto after = s.run(5);
        notes.insert(notes.end(), after.begin(), after.end());
        CHECK(any_on(notes) && ended(notes));
        CHECK(save_project(*s.project, *s.bank) == before);
    }
    schwung::set_card("");
    fs::remove_all(card);
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--list") return list_card(argv[2]);
    if (argc < 5) { std::fprintf(stderr, "usage: plugin_rack Test.clap MPC_FOLDER OTHER SCHWUNG\n"); return 2; }
    const std::string clap = argv[1], folder = argv[2], other = argv[3], builds = argv[4];
    const int32_t id = clap_id_hash("org.melodee.test.notes");
    register_plugin_kind({"OTHER", &Other::describe, &Other::open, nullptr, nullptr});
    register_plugin_kind({"PAGE", &Paged::describe, &Paged::open, nullptr, nullptr});
    dsp::device_rate = 48000;
    // Set here, once: a rack's thread may read the environment as long as it lives. The CLAP one will not start while
    // the file `kept_out` is there.
    const std::string kept_out = clap + ".kept-out";
    std::filesystem::remove(kept_out);
    setenv("FIXTURE_NOTES", "1", 1);
    setenv("FIXTURE_NO_START", kept_out.c_str(), 1);
    setenv("FIXTURE_OPENED", (clap + ".opened").c_str(), 1);
    setenv("FIXTURE_STOPS", (clap + ".stops").c_str(), 1);

    plays(clap, id);
    plays(folder, 0);
    picker(clap, folder);
    index(std::filesystem::absolute(argv[0]).string(), clap, folder);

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

    song_loop(std::filesystem::path(other).replace_filename("Synth.other").string());
    held_inputs(builds);
    Other::blocks = 0; // run there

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
    // Last: the MPC's device and Schwung's kind, from here on (no rack is open).
    schwung::use_device(schwung::mpc_device());
    schwung::register_modules();
    schwung_modules(builds);
    schwung_input(builds);
    schwung_late_source(builds);
    schwung_echo(builds);
    loop_until_stop(builds, folder);
    schwung_kept_notes(builds);
    schwung_states_held(builds);
    schwung_healthy_after_stuck(builds);
    schwung_sleep_put_off(builds);
    schwung_midi_fx(builds);
    if (failures) return 1;
    std::puts("rack ok");
    return 0;
}
