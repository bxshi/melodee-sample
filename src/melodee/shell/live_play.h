// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
// LIVE on Record, for Guitar and Bass. A thread reads the input as the engine taps it (EngineHost::live_tap) and finds its notes.
#include "melodee/model/note_take.h"
#include "melodee/engine/live_notes.h"
#include <atomic>
#include <functional>
#include <string>
#include <thread>
namespace melodee {
class EngineHost;
class LivePlay {
public:
    ~LivePlay() { stop(); }
    // All from the MIDI thread. `wake`: called from the finder's thread as a note is found.
    void start(EngineHost& host, const NoteTake& take, int threshold, std::function<void()> wake);
    void stop();
    bool running() const { return worker.joinable(); }
    struct Note { live::Out out; uint64_t found_ns; };
    bool take(Note& n);
    float cents() const { return cents_.load(std::memory_order_relaxed); } // how far off the sounding key
    static bool plays(NoteSound s) { return s == NoteSound::Guitar || s == NoteSound::Bass; }
    static live::Tune tune(const NoteTake& take, int threshold);
    std::string summary() const;
    std::atomic<uint32_t> starts {0}, lost {0}, skipped {0}, sent_us {0}, sent_most_us {0}; // from found to given to the engine
private:
    void run(EngineHost& host, live::Tune tune);
    std::thread worker;
    std::atomic<bool> quit {false};
    std::function<void()> wake;
    static constexpr unsigned room = 64;
    Note notes[room];
    std::atomic<uint32_t> in {0}, out {0};
    std::atomic<float> cents_ {0};
    std::atomic<uint32_t> busy_ {0}; // a thousandth of a core
};
} // namespace melodee
