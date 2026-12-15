// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/engine/audio_notes.h"
#include "melodee/engine/recall_ring.h"
#include <array>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Record to notes (shell/note_take.cpp): the thread that finds the notes in a take (engine/audio_notes.h), at the lowest
// priority, started by the first one. It keeps the take's sound, so the same take can be heard again as another SOUND or
// PLAY; nothing of it is written to the card. With SOUND on Guitar or Piano a program with a trained network finds where the
// notes begin (shell/note_program.h), once for a take and network; without it they are found here too. All calls from one thread (the
// shell's).
namespace melodee {

class TakeRecorder;

class NoteJob {
public:
    NoteJob() = default;
    ~NoteJob();
    NoteJob(const NoteJob&) = delete;
    NoteJob& operator=(const NoteJob&) = delete;

    // Each drops what runs or waits, and its result.
    void start(std::vector<float> mono, float rate, const NoteTake& take);
    void start(TakeRecorder& recorder, const NoteTake& take); // a take Done there: read on the thread, then released
    void start(const RecallRing& ring, const RecallOptions& options, const NoteTake& take); // what Audio Recall takes of it, up to the last 60 s
    void again(const NoteTake& take);                         // the sound kept; nothing without one
    bool take(std::shared_ptr<const HeardNotes>& out);        // once, when it is done
    bool busy() const;                                        // waiting, running, or done and not taken
    bool reading() const;                                     // it has the recorder still
    std::shared_ptr<const std::vector<uint8_t>> levels() const; // of the sound kept, 100 a second, 255 its loudest
    float progress() const;                                   // 0..1
    bool basic() const;                                       // the last result is of a SOUND with a network, found without it
    void set_card(std::string top);                           // where the program is looked for
    bool lost() const;                                        // the ring could not be read
    bool held() const;                                        // a sound is kept
    void clear();                                             // the work called off, the sound let go

private:
    void drop();  // under the lock
    void wake(const NoteTake& take);
    void run();
    mutable std::mutex lock;
    std::condition_variable woken;
    std::thread worker;
    HearStatus status;
    std::shared_ptr<const std::vector<float>> sound;
    std::shared_ptr<const std::vector<uint8_t>> sound_levels;
    float sound_rate = 0;
    NoteTake wanted;
    std::shared_ptr<const std::vector<float>> read_ring(const RecallRing& ring, const RecallOptions& options);
    TakeRecorder* from = nullptr; // to read before anything else
    const RecallRing* ring_from = nullptr; // or this
    RecallOptions ring_options;
    bool ring_lost = false;
    bool copying = false, waiting = false, running = false, quit = false;
    std::string card_top;
    struct Found { // what the program found in a sound, or that it could not
        std::shared_ptr<const std::vector<float>> of;
        std::shared_ptr<const std::vector<NoteStart>> starts;
    };
    std::array<Found, size_t(NoteSound::Count)> found; // by SOUND, each with a network of its own
    std::atomic<bool> in_program {false};
    std::atomic<float> before {0};  // the share of the bar done when the rest of it began
    bool was_basic = false;
    uint32_t serial = 0;          // of the job wanted: one that ends under another is dropped
    uint32_t asking = 0;          // the job whose program is at work; 0 none
    NoteSound asking_for = NoteSound::Guitar; // and the SOUND it is for
    std::shared_ptr<const HeardNotes> result;
};

} // namespace melodee
