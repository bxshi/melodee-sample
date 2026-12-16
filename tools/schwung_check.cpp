// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// tools/schwung_check.py's helper: one real Schwung module installed, opened, played and removed in the build image,
// as Melodee does it on the MPC. Built by schwung_check.py from make's objects (as tests/test_schwung_host.py builds
// its tests), run in a container that models the MPC (the card a noexec mount under /media, /data a mount of its own).
//
//   schwung_check install ID     the module installed through the manager (schwung/manager.h), from the catalog the
//                                environment names (MELODEE_SCHWUNG_*), onto the card at $SCHWUNG_CARD
//   schwung_check open ID KIND   the module (KIND: sound_generators, audio_fx, midi_fx) opened as Melodee opens one:
//                                the MPC's device (use_mpc()), its folders shown at /data/UserData in a mount namespace
//                                of its own (show_at(), before any thread), the card given (set_card()), the plug-in
//                                kind's describe() and open(); then played on a thread of its own in real time, a
//                                block of 128 frames at a time as the audio thread calls it (a synth a chord, an
//                                effect a tone and the chord's notes, a MIDI effect notes with the transport), its
//                                pages drawn and walked with the jog as the screen thread draws them, and closed
//   schwung_check remove ID      the module removed through the manager
//   schwung_check view           the view laid out for the card as Melodee lays it out as it starts, nothing opened
//                                (what the shell lists before a module opens, so Melodee's own links are not counted
//                                as the module's)
//
// Each says what it found as lines "SCHWUNG_<WHAT> <json>" on stdout, as soon as it knows (a module that crashes the
// process later leaves what was said before): STEP (what it is doing now), INSTALL, OPEN, PLAY, PAGES, CLOSE, REMOVE.
// After show_at() the process gives up the rights it needed for it (mounting, the network's settings), so a module
// cannot use them; the MPC's Melodee keeps them.
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/manager.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/private_view.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <juce_core/juce_core.h>
#include <sample_screen.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <linux/capability.h>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <ucontext.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr double rate = 44100.0;
constexpr int block = 128;
constexpr double budget_us = block * 1e6 / rate; // a block's time: 2902 us

std::string card_top() {
    const char* given = std::getenv("SCHWUNG_CARD");
    return given && *given ? given : "/media/card";
}

void say(const char* what, const juce::var& value) {
    std::printf("SCHWUNG_%s %s\n", what, juce::JSON::toString(value, true).toRawUTF8());
    std::fflush(stdout);
}
void step(const char* name) {
    auto* o = new juce::DynamicObject();
    o->setProperty("step", name);
    say("STEP", juce::var(o));
}
juce::var text(const std::string& s) { return juce::String::fromUTF8(s.c_str()); }

// ---------------------------------------------------------------- the manager

bool give_up_rights();

struct Waited { bool ok = false; juce::var state; };

// The manager given the card as Melodee gives it (melodee_app.cpp modules_service()), and `job` queued once it has
// taken the card up; then waited for until it is done (`most_s` at the most). The state at the end.
Waited with_manager(const std::function<bool(schwung::Manager&)>& job, const std::string& id, const char* kind, int most_s) {
    schwung::Manager manager;
    manager.set_view([](const std::string& card) {
        schwung::set_card(card);
        return card.empty() ? std::string() : schwung::card_folder();
    });
    manager.start();
    manager.set_card(card_top());
    Waited out;
    const auto until = Clock::now() + std::chrono::seconds(most_s);
    auto state = [&] { return juce::JSON::parse(juce::String(manager.state_json())); };
    bool queued = false;
    while (Clock::now() < until) {
        if (!queued && state()["card"].toString().isNotEmpty()) queued = job(manager);
        if (queued) {
            const auto now = state();
            const auto& last = now["last"];
            if (now["job"].isVoid() && now["queue"].size() == 0 && last.isObject() && last["id"].toString() == juce::String(id)
                && last["do"].toString() == kind) {
                out.ok = bool(last["ok"]);
                out.state = now;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (out.state.isVoid()) out.state = state();
    manager.stop();
    return out;
}

juce::var module_entry(const juce::var& state, const std::string& id) {
    if (const auto* all = state["modules"].getArray())
        for (const auto& m : *all)
            if (m["id"].toString() == juce::String(id)) return m;
    return {};
}

// As Melodee's main() starts (one thread): the MPC's device, its folders shown at /data/UserData; then the rights that
// needed given up. Said in `o`.
void as_melodee(juce::DynamicObject& o) {
    const bool mpc = schwung::use_mpc();
    std::string why;
    const bool shown = mpc && schwung::show_at(schwung::view_folder(), schwung::view_at, why);
    o.setProperty("mpc_device", mpc);
    o.setProperty("shown", shown);
    o.setProperty("view_why", text(why));
    // The network's name servers (the container's, as the lease's on the MPC), shown to modules as Melodee shows
    // them: over /etc/resolv.conf in its namespace alone.
    if (const char* servers = std::getenv("SCHWUNG_NAME_SERVERS"); mpc && servers && *servers) {
        schwung::give_name_servers(servers);
        std::ifstream resolver("/etc/resolv.conf");
        std::string all((std::istreambuf_iterator<char>(resolver)), std::istreambuf_iterator<char>());
        o.setProperty("resolv_conf", text(all.substr(0, 200)));
    }
    o.setProperty("rights_given_up", give_up_rights());
}

int install_module(const std::string& id) {
    auto* o = new juce::DynamicObject();
    as_melodee(*o);
    step("install");
    const auto began = Clock::now();
    const auto done = with_manager([&](schwung::Manager& m) { return m.install(id); }, id, "install", 900);
    o->setProperty("ok", done.ok);
    o->setProperty("why", done.state["last"]["why"]);
    o->setProperty("ms", int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count()));
    const auto entry = module_entry(done.state, id);
    o->setProperty("version", entry["installed_version"]);
    o->setProperty("support", entry["support"]);
    o->setProperty("why_not", entry["why_not"]);
    // What it left on the card: its folder's links (exFAT has none: copies) and macOS' ._ files, and anything beside
    // the kinds' folders.
    const std::string folder = schwung::folder_of(entry["type"].toString().toStdString()) ? schwung::folder_of(entry["type"].toString().toStdString()) : "";
    const fs::path at = fs::path(card_top()) / "Melodee/Schwung/modules" / folder / id;
    int links = 0, dotted = 0, files = 0;
    uintmax_t bytes = 0;
    std::error_code e;
    if (!folder.empty() && fs::is_directory(at, e))
        for (auto it = fs::recursive_directory_iterator(at, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
            links += it->is_symlink(e);
            dotted += it->path().filename().string().rfind("._", 0) == 0;
            if (it->is_regular_file(e) && !it->is_symlink(e)) { ++files; bytes += it->file_size(e); }
        }
    o->setProperty("folder", text(at.string()));
    o->setProperty("there", fs::is_directory(at, e));
    o->setProperty("links", links);
    o->setProperty("dotted", dotted);
    o->setProperty("files", files);
    o->setProperty("bytes", juce::int64(bytes));
    juce::Array<juce::var> beside;
    for (auto it = fs::directory_iterator(fs::path(card_top()) / "Melodee/Schwung/modules", e); !e && it != fs::directory_iterator(); it.increment(e))
        beside.add(text(it->path().filename().string()));
    o->setProperty("modules_folder", beside);
    juce::Array<juce::var> others; // in its kind's folder, beside its own (a ._<id> would be here)
    if (!folder.empty())
        for (auto it = fs::directory_iterator(at.parent_path(), e); !e && it != fs::directory_iterator(); it.increment(e))
            if (it->path().filename() != id) others.add(text(it->path().filename().string()));
    o->setProperty("kind_folder", others);
    say("INSTALL", juce::var(o));
    return done.ok ? 0 : 1;
}

int remove_module(const std::string& id) {
    auto* o = new juce::DynamicObject();
    as_melodee(*o);
    step("remove");
    const auto done = with_manager([&](schwung::Manager& m) { return m.remove(id); }, id, "remove", 120);
    o->setProperty("ok", done.ok);
    o->setProperty("why", done.state["last"]["why"]);
    o->setProperty("installed", module_entry(done.state, id)["installed"]);
    say("REMOVE", juce::var(o));
    return done.ok ? 0 : 1;
}

// ---------------------------------------------------------------- what the module starts

struct Process {
    std::string exe, command, state, name, waits;
    int parent = 0;
    long born_ms = -1, ended_ms = -1; // since the watch began
};

std::map<int, Process> processes() {
    std::map<int, Process> out;
    DIR* proc = opendir("/proc");
    if (!proc) return out;
    while (dirent* entry = readdir(proc)) {
        const int pid = std::atoi(entry->d_name);
        if (pid <= 0) continue;
        Process p;
        const std::string at = "/proc/" + std::to_string(pid);
        std::error_code e;
        p.exe = fs::read_symlink(at + "/exe", e).string();
        std::ifstream cmd(at + "/cmdline", std::ios::binary);
        std::string raw((std::istreambuf_iterator<char>(cmd)), std::istreambuf_iterator<char>());
        for (auto& c : raw) if (c == 0) c = ' ';
        p.command = raw.substr(0, 300);
        std::ifstream stat(at + "/stat");
        std::string line;
        std::getline(stat, line);
        const auto close = line.rfind(')'), open = line.find('(');
        if (open != std::string::npos && close != std::string::npos && close > open) p.name = line.substr(open + 1, close - open - 1);
        if (close != std::string::npos && close + 4 < line.size()) {
            p.state = line.substr(close + 2, 1);
            p.parent = std::atoi(line.c_str() + close + 4);
        }
        std::ifstream wchan(at + "/wchan");
        std::getline(wchan, p.waits);
        out[pid] = p;
    }
    closedir(proc);
    return out;
}

// Every process seen since `before`, but this one: what the module started (and what those started).
struct Watch {
    std::set<int> before;
    std::map<int, Process> seen;
    std::mutex lock;
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    void look() {
        const int self = getpid();
        auto now = processes();
        const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
        std::lock_guard<std::mutex> held(lock);
        for (auto& [pid, p] : now)
            if (pid != self && !before.count(pid)) {
                const bool fresh = !seen.count(pid);
                auto& kept = seen[pid];
                const long born = fresh ? ms : kept.born_ms;
                if (kept.exe.empty() || p.exe != kept.exe || kept.name != p.name) kept = p; // the program it became after exec
                kept.born_ms = born;
                kept.state = p.state;
                if (!p.waits.empty()) kept.waits = p.waits;
                if (p.state == "Z" && kept.ended_ms < 0) kept.ended_ms = ms;
            }
        for (auto& [pid, p] : seen)
            if (!now.count(pid) && p.ended_ms < 0) p.ended_ms = ms;
    }
    juce::var list(const std::map<int, Process>& of) {
        juce::Array<juce::var> out;
        for (const auto& [pid, p] : of) {
            auto* o = new juce::DynamicObject();
            o->setProperty("pid", pid);
            o->setProperty("exe", text(p.exe));
            o->setProperty("command", text(p.command));
            o->setProperty("state", text(p.state));
            o->setProperty("name", text(p.name));
            o->setProperty("parent", p.parent);
            o->setProperty("born_ms", int(p.born_ms));
            o->setProperty("ended_ms", int(p.ended_ms));
            o->setProperty("waits", text(p.waits));
            out.add(juce::var(o));
        }
        return out;
    }
};

// The rights show_at() needed, given up before a module runs: mounting (and what else CAP_SYS_ADMIN gives), the
// network's settings. The MPC's Melodee keeps them; a module here does not get them.
bool give_up_rights() {
    const int caps[] = {CAP_SYS_ADMIN, CAP_NET_ADMIN, CAP_SYS_MODULE, CAP_SYS_RAWIO, CAP_SYS_PTRACE, CAP_SYS_BOOT, CAP_MKNOD};
    for (int cap : caps) prctl(PR_CAPBSET_DROP, cap, 0, 0, 0);
    __user_cap_header_struct header {_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct data[2] {};
    if (syscall(SYS_capget, &header, data) != 0) return false;
    for (int cap : caps)
        for (auto* set : {&data[cap / 32].effective, &data[cap / 32].permitted, &data[cap / 32].inheritable}) *set &= ~(1u << (cap % 32));
    if (syscall(SYS_capset, &header, data) != 0) return false;
    __user_cap_data_struct now[2] {};
    syscall(SYS_capget, &header, now);
    return !(now[0].effective & (1u << CAP_SYS_ADMIN)) && !(now[0].permitted & (1u << CAP_SYS_ADMIN));
}

// ---------------------------------------------------------------- playing it

// The rack's play head: 120 BPM, 4/4, a block's beats on each block while playing; stopped till told.
struct Head final : juce::AudioPlayHead {
    std::atomic<bool> playing {false};
    std::atomic<double> beats {0};
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo at;
        at.setBpm(120.0);
        at.setTimeSignature(TimeSignature {4, 4});
        at.setIsPlaying(playing.load());
        at.setPpqPosition(beats.load());
        return at;
    }
};

struct Measures {
    float peak = 0, peak_notes = 0, peak_tail = 0;
    double sum_squares = 0;
    long frames = 0;
    unsigned blocks = 0, late = 0;
    double slowest_us = 0, slowest_at_s = 0;
    unsigned ons = 0, offs = 0, others = 0;
    std::map<int, int> held; // a MIDI effect's notes still on, by key
    std::map<int, unsigned> on_at; // and the block each was last sent on in
    bool bad_value = false;  // NaN or infinity out
};

// The audio thread: blocks paced in real time from `began`, `script` saying what goes in each; until `stop`.
struct Player {
    juce::AudioPluginInstance& instance;
    Head head;
    int kind = 0; // 0 synth, 1 audio effect, 2 MIDI effect
    std::atomic<bool> stop {false};
    std::atomic<bool> notes_on {true}; // the play script's notes and tone; off once the pages are walked
    std::atomic<unsigned> done_blocks {0};
    std::mutex lock;
    Measures play, pages;
    bool in_pages = false;
    bool in_drive = false;
    Measures drove;
    std::thread thread;

    Player(juce::AudioPluginInstance& i, int k) : instance(i), kind(k) {}
    void start() { thread = std::thread([this] { run(); }); }
    void end() {
        stop = true;
        if (thread.joinable()) thread.join();
    }
    void run() {
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        double phase = 0;
        const auto began = Clock::now();
        for (unsigned n = 0; !stop.load(); ++n) {
            std::this_thread::sleep_until(began + std::chrono::microseconds(int64_t(double(n) * budget_us)));
            buffer.clear();
            midi.clear();
            const bool scripted = notes_on.load();
            // Play pressed at block 10; the chord (C, E, G) from block 20 for two seconds; then a synth C1 and D1, where
            // a drum module's pads begin (a kick and a snare from note 36: after the chord, as a synth may take them
            // for something else); a MIDI effect a single key later, then the transport stopped.
            const unsigned on = 20, off = 20 + 690;
            if (scripted && n == 10) head.playing = true;
            if (scripted) {
                if (n == on) for (int k : {60, 64, 67}) midi.addEvent(juce::MidiMessage::noteOn(1, k, juce::uint8(100)), 0);
                if (n == off) for (int k : {60, 64, 67}) midi.addEvent(juce::MidiMessage::noteOff(1, k), 0);
                if (kind == 0 && n == off + 10) for (int k : {36, 38}) midi.addEvent(juce::MidiMessage::noteOn(1, k, juce::uint8(100)), 0);
                if (kind == 0 && n == off + 50) for (int k : {36, 38}) midi.addEvent(juce::MidiMessage::noteOff(1, k), 0);
                if (kind == 2 && n == 800) midi.addEvent(juce::MidiMessage::noteOn(1, 72, juce::uint8(90)), 0);
                if (kind == 2 && n == 900) midi.addEvent(juce::MidiMessage::noteOff(1, 72), 0);
                if (kind == 2 && n == 1100) head.playing = false;
            }
            if (kind == 1 && scripted && n >= on && n < off)
                for (int f = 0; f < block; ++f, phase += 2 * juce::MathConstants<double>::pi * 220.0 / rate) {
                    const float v = float(0.3 * std::sin(phase));
                    buffer.setSample(0, f, v);
                    buffer.setSample(1, f, v);
                }
            const auto t0 = Clock::now();
            instance.processBlock(buffer, midi);
            const double us = double(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count());
            if (head.playing.load()) head.beats = head.beats.load() + block * 120.0 / 60.0 / rate;
            std::lock_guard<std::mutex> held(lock);
            Measures& m = in_drive ? drove : in_pages ? pages : play;
            ++m.blocks;
            if (us > budget_us) ++m.late;
            if (us > m.slowest_us) { m.slowest_us = us; m.slowest_at_s = double(n) * block / rate; }
            if (kind == 2) {
                for (const auto meta : midi) {
                    const auto msg = meta.getMessage();
                    if (msg.isNoteOn()) { ++m.ons; ++m.held[msg.getNoteNumber()]; m.on_at[msg.getNoteNumber()] = n; }
                    else if (msg.isNoteOff()) { ++m.offs; --m.held[msg.getNoteNumber()]; }
                    else ++m.others;
                }
            } else {
                for (int c = 0; c < 2; ++c) {
                    const float* p = buffer.getReadPointer(c);
                    for (int f = 0; f < block; ++f) {
                        if (!std::isfinite(p[f])) { m.bad_value = true; continue; }
                        const float a = std::abs(p[f]);
                        m.peak = std::max(m.peak, a);
                        if (n >= on && n < off + 100) m.peak_notes = std::max(m.peak_notes, a);
                        if (n >= off + 400) m.peak_tail = std::max(m.peak_tail, a);
                        m.sum_squares += double(p[f]) * p[f];
                    }
                }
                m.frames += block;
            }
            done_blocks = n + 1;
        }
    }
};

juce::var measured(const Measures& m, int kind) {
    auto* o = new juce::DynamicObject();
    o->setProperty("blocks", int(m.blocks));
    o->setProperty("late", int(m.late));
    o->setProperty("slowest_us", m.slowest_us);
    o->setProperty("slowest_at_s", m.slowest_at_s);
    if (kind == 2) {
        o->setProperty("ons", int(m.ons));
        o->setProperty("offs", int(m.offs));
        o->setProperty("others", int(m.others));
        int left = 0;
        juce::Array<juce::var> which;
        for (const auto& [key, count] : m.held)
            if (count > 0) {
                left += count;
                which.add(juce::String(key) + " on at block " + juce::String(int(m.on_at.at(key))));
            }
        o->setProperty("left_on", left);
        o->setProperty("left_keys", which);
    } else {
        o->setProperty("peak", m.peak);
        o->setProperty("peak_notes", m.peak_notes);
        o->setProperty("peak_tail", m.peak_tail);
        o->setProperty("rms", m.frames ? std::sqrt(m.sum_squares / double(2 * m.frames)) : 0.0);
        o->setProperty("bad_value", m.bad_value);
    }
    return juce::var(o);
}

// Its pages as the rack's screen thread draws them (about 25 times a second), walked with the jog a detent at a time
// until a picture comes round again or the jog moves nothing three times; then Back until it is out.
// A module driven as a person would through its pages (SCHWUNG_DRIVE: push, back, wheel:N, wait:MS, comma apart),
// its screen drawn every 40 ms throughout (a page that fetches polls in its draw): Radio Garden's [Random], a
// search. What it does then is heard by the player (its own measures) and seen by the watch.
juce::var drive(juce::AudioPluginInstance& instance, const std::string& script) {
    auto* o = new juce::DynamicObject();
    auto* source = dynamic_cast<melodee::ScreenSource*>(&instance);
    o->setProperty("script", text(script));
    if (!source || !source->hasScreen()) { o->setProperty("screen", false); return juce::var(o); }
    uint32_t w = 128, h = 64;
    source->screenSize(0, w, h);
    std::vector<uint32_t> pixels(size_t(w) * h, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = pixels.data();
    frame.width = w;
    frame.height = h;
    frame.stride = w;
    frame.redraw_all = 1; // shown anew: its pages from the start
    std::set<std::string> pictures;
    auto draw_for = [&](int ms) {
        const auto until = Clock::now() + std::chrono::milliseconds(ms);
        do {
            bool changed = false;
            for (int tries = 0; tries < 100 && !source->screenDraw(frame, changed); ++tries) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            frame.redraw_all = 0;
            pictures.insert(std::string(reinterpret_cast<const char*>(pixels.data()), pixels.size() * sizeof(uint32_t)));
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        } while (Clock::now() < until);
    };
    auto input = [&](melodee::ScreenKey key, int value) {
        bool used = false;
        melodee::ScreenInput in;
        in.key = key;
        in.value = value;
        for (int tries = 0; tries < 100 && !source->screenEvent(in, used); ++tries) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    };
    draw_for(400);
    std::string word;
    std::istringstream steps(script);
    while (std::getline(steps, word, ',')) {
        if (word == "push") input(melodee::ScreenKey::Push, 1);
        else if (word == "back") input(melodee::ScreenKey::Back, 1);
        else if (word.rfind("wheel:", 0) == 0) input(melodee::ScreenKey::Wheel, std::atoi(word.c_str() + 6));
        else if (word.rfind("wait:", 0) == 0) draw_for(std::atoi(word.c_str() + 5));
        if (word.rfind("wait:", 0) != 0) draw_for(200);
        // The screen after each step, as text, for the log.
        std::printf("SCHWUNG_SCREEN after %s\n", word.c_str());
        for (uint32_t y = 0; y < h; ++y) {
            std::string row;
            for (uint32_t x = 0; x < w; ++x) row += pixels[size_t(y) * w + x] ? '#' : '.';
            std::printf("SCHWUNG_SCREEN %s\n", row.c_str());
        }
        std::fflush(stdout);
    }
    o->setProperty("pictures", int(pictures.size()));
    return juce::var(o);
}

juce::var walk_pages(juce::AudioPluginInstance& instance) {
    auto* o = new juce::DynamicObject();
    auto* source = dynamic_cast<melodee::ScreenSource*>(&instance);
    if (!source || !source->hasScreen()) { o->setProperty("screen", false); return juce::var(o); }
    uint32_t w = 128, h = 64;
    source->screenSize(0, w, h);
    std::vector<uint32_t> pixels(size_t(w) * h, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = pixels.data();
    frame.width = w;
    frame.height = h;
    frame.stride = w;
    frame.redraw_all = 1;
    unsigned refused = 0, drawn = 0;
    bool left = false;
    auto draw = [&](int frames) {
        for (int n = 0; n < frames; ++n) {
            bool changed = false;
            int tries = 0;
            while (tries < 100 && !source->screenDraw(frame, changed)) { ++tries; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
            if (tries == 100) ++refused;
            else ++drawn;
            frame.redraw_all = 0;
            left = source->screenLeft() || left;
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    };
    auto input = [&](melodee::ScreenKey key, int value) {
        bool used = false;
        melodee::ScreenInput in;
        in.key = key;
        in.value = value;
        int tries = 0;
        while (tries < 100 && !source->screenEvent(in, used)) { ++tries; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        left = source->screenLeft() || left;
        return used;
    };
    auto lit = [&] { return size_t(std::count_if(pixels.begin(), pixels.end(), [](uint32_t c) { return c != 0; })); };
    auto picture = [&] { return std::string(reinterpret_cast<const char*>(pixels.data()), pixels.size() * sizeof(uint32_t)); };
    const auto began = Clock::now();
    draw(20);
    std::vector<std::string> seen {picture()};
    unsigned pictures = lit() ? 1 : 0, still = 0, steps = 0;
    const size_t first_lit = lit();
    for (; steps < 40 && still < 3; ++steps) {
        input(melodee::ScreenKey::Wheel, 1);
        draw(4);
        const auto now = picture();
        if (now == seen.back()) { ++still; continue; }
        still = 0;
        if (std::find(seen.begin(), seen.end(), now) != seen.end()) break; // round again
        seen.push_back(now);
        pictures += lit() ? 1 : 0;
    }
    unsigned backs = 0;
    while (backs < 10 && !left) {
        input(melodee::ScreenKey::Back, 1);
        draw(2);
        ++backs;
    }
    o->setProperty("screen", true);
    o->setProperty("first_lit", int(first_lit));
    o->setProperty("pictures", int(pictures));
    o->setProperty("steps", int(steps));
    o->setProperty("frames", int(drawn));
    o->setProperty("refused", int(refused));
    o->setProperty("left", left);
    o->setProperty("ms", int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count()));
    return juce::var(o);
}

int open_module(const std::string& id, const std::string& folder) {
    Watch watch;
    for (const auto& [pid, p] : processes()) watch.before.insert(pid);
    step("view");
    auto* o = new juce::DynamicObject();
    as_melodee(*o);
    schwung::set_card(card_top());
    const std::string path = schwung::card_folder() + "/modules/" + folder + "/" + id;
    std::string why;
    const auto* kind = melodee::plugin_kind("SCHWUNG");
    melodee::PluginFile file;
    file.path = path;
    const bool described = kind && kind->describe(path, file);
    o->setProperty("described", described);
    o->setProperty("name", text(file.name));
    o->setProperty("why", text(file.why));
    if (!described || !file.loadable()) { say("OPEN", juce::var(o)); return 1; }
    step("open");
    std::atomic<bool> watching {true};
    std::thread watcher([&] {
        while (watching.load()) { watch.look(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    });
    auto stop_watching = [&] {
        watching = false;
        if (watcher.joinable()) watcher.join();
    };
    const int kind_index = folder == "sound_generators" ? 0 : folder == "audio_fx" ? 1 : 2;
    const auto began = Clock::now();
    auto instance = kind->open(file, file.fixed_rate ? double(file.fixed_rate) : rate, block, why);
    o->setProperty("ms", int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count()));
    o->setProperty("opened", instance != nullptr);
    o->setProperty("open_why", text(why));
    if (instance) o->setProperty("params", instance->getParameters().size());
    if (instance) o->setProperty("presets", instance->getNumPrograms());
    say("OPEN", juce::var(o));
    if (!instance) {
        stop_watching();
        return 1;
    }
    instance->prepareToPlay(rate, block);
    Player player(*instance, kind_index);
    instance->setPlayHead(&player.head);
    step("play");
    player.start();
    // Four seconds of the script; for a MIDI effect five, its transport stopped at the end.
    const unsigned blocks = kind_index == 2 ? 1500 : 1380;
    while (player.done_blocks.load() < blocks && player.thread.joinable()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard<std::mutex> held(player.lock);
        say("PLAY", measured(player.play, kind_index));
        player.in_pages = true;
        player.notes_on = false;
    }
    step("pages");
    auto pages = walk_pages(*instance);
    {
        std::lock_guard<std::mutex> held(player.lock);
        pages.getDynamicObject()->setProperty("audio", measured(player.pages, kind_index));
    }
    say("PAGES", pages);
    if (const char* script = std::getenv("SCHWUNG_DRIVE"); script && *script) {
        step("drive");
        {
            std::lock_guard<std::mutex> held(player.lock);
            player.in_drive = true;
        }
        auto drove = drive(*instance, script);
        // Its programs as the drive ends: where each waits, and what it has open.
        juce::Array<juce::var> programs;
        {
            std::lock_guard<std::mutex> held(watch.lock);
            for (const auto& [pid, p] : watch.seen) {
                const std::string at = "/proc/" + std::to_string(pid);
                std::error_code e;
                if (!fs::exists(at, e)) continue;
                std::ifstream wchan(at + "/wchan");
                std::string waits;
                std::getline(wchan, waits);
                std::string open;
                for (auto it = fs::directory_iterator(at + "/fd", e); !e && it != fs::directory_iterator(); it.increment(e))
                    open += it->path().filename().string() + "=" + fs::read_symlink(it->path(), e).string() + " ";
                programs.add(text(std::to_string(pid) + " " + p.name + " " + p.state + " waits " + waits + " :: " + open.substr(0, 600)));
            }
        }
        std::lock_guard<std::mutex> held(player.lock);
        drove.getDynamicObject()->setProperty("programs", programs);
        drove.getDynamicObject()->setProperty("audio", measured(player.drove, kind_index));
        say("DRIVE", drove);
    }
    step("close");
    const auto closing = Clock::now();
    player.end();
    instance->releaseResources();
    instance.reset();
    const int close_ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - closing).count());
    std::this_thread::sleep_for(std::chrono::milliseconds(2000)); // what it started has time to end
    stop_watching();
    watch.look();
    std::map<int, Process> left;
    const auto now = processes();
    for (const auto& [pid, p] : watch.seen)
        if (now.count(pid)) left[pid] = now.at(pid);
    auto* c = new juce::DynamicObject();
    c->setProperty("ms", close_ms);
    c->setProperty("started", watch.list(watch.seen));
    c->setProperty("left", watch.list(left));
    say("CLOSE", juce::var(c));
    return 0;
}

// A crash said where: the signal, the address, the instruction's library and offset there, and the stack as far as
// backtrace() finds it; then the signal's own end (the shell sees the signal).
void where_it_crashed(int signal, siginfo_t* info, void* context) {
    char line[512];
    const void* pc = nullptr;
#if defined(__aarch64__)
    pc = reinterpret_cast<const void*>(static_cast<ucontext_t*>(context)->uc_mcontext.pc);
#elif defined(__x86_64__)
    pc = reinterpret_cast<const void*>(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP]);
#endif
    Dl_info in {};
    const bool known = pc && dladdr(pc, &in) && in.dli_fname;
    const int n = std::snprintf(line, sizeof line, "SCHWUNG_CRASH signal %d at %p, instruction %p in %s+0x%lx (%s)\n", signal,
                                info ? info->si_addr : nullptr, pc, known ? in.dli_fname : "?",
                                known ? static_cast<unsigned long>(static_cast<const char*>(pc) - static_cast<const char*>(in.dli_fbase)) : 0ul,
                                known && in.dli_sname ? in.dli_sname : "?");
    if (n > 0) (void)!write(1, line, size_t(std::min<int>(n, int(sizeof line) - 1)));
    void* frames[40];
    int count = 0;
#if defined(__aarch64__)
    // A jump to nowhere leaves no frame to walk: the caller is in the link register, its caller up the frame chain.
    const auto& regs = static_cast<ucontext_t*>(context)->uc_mcontext;
    frames[count++] = reinterpret_cast<void*>(regs.regs[30]);
    for (auto* fp = reinterpret_cast<void**>(regs.regs[29]); fp && count < 40; fp = static_cast<void**>(fp[0])) {
        Dl_info probe {};
        if (!dladdr(fp[1], &probe)) break;
        frames[count++] = fp[1];
    }
#endif
    if (count < 2) count = backtrace(frames, 40);
    for (int f = 0; f < count; ++f) {
        Dl_info at {};
        const bool here = dladdr(frames[f], &at) && at.dli_fname;
        const int m = std::snprintf(line, sizeof line, "SCHWUNG_FRAME %s+0x%lx %s\n", here ? at.dli_fname : "?",
                                    here ? static_cast<unsigned long>(static_cast<char*>(frames[f]) - static_cast<char*>(at.dli_fbase)) : 0ul,
                                    here && at.dli_sname ? at.dli_sname : "");
        if (m > 0) (void)!write(1, line, size_t(std::min<int>(m, int(sizeof line) - 1)));
    }
    std::signal(signal, SIG_DFL);
    raise(signal);
}

void say_crashes() {
    static char stack[64 * 1024];
    stack_t alternate {};
    alternate.ss_sp = stack;
    alternate.ss_size = sizeof stack;
    sigaltstack(&alternate, nullptr);
    struct sigaction on {};
    on.sa_sigaction = where_it_crashed;
    on.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    for (int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(signal, &on, nullptr);
}

} // namespace

int main(int argc, char** argv) {
    umask(0077); // as Melodee's main()
    say_crashes();
    if (argc == 3 && !std::strcmp(argv[1], "install")) return install_module(argv[2]);
    if (argc == 3 && !std::strcmp(argv[1], "remove")) return remove_module(argv[2]);
    if (argc == 2 && !std::strcmp(argv[1], "view")) {
        auto* o = new juce::DynamicObject();
        as_melodee(*o);
        schwung::set_card(card_top());
        say("VIEW", juce::var(o));
        return 0;
    }
    if (argc == 4 && !std::strcmp(argv[1], "open")) return open_module(argv[2], argv[3]);
    std::fprintf(stderr, "usage: schwung_check install ID | open ID KIND | remove ID | view\n");
    return 2;
}
