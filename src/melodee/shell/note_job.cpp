// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/note_job.h"
#include "melodee/engine/take_recorder.h"
#if defined(__linux__)
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace melodee {

NoteJob::~NoteJob() {
    {
        std::lock_guard<std::mutex> guard(lock);
        drop();
        quit = true;
    }
    woken.notify_all();
    if (worker.joinable()) worker.join();
}

void NoteJob::drop() {
    ++serial;
    status.stop.store(true);
    if (from) { from->release(); from = nullptr; }
    waiting = false;
    result.reset();
}

void NoteJob::wake(const NoteTake& take) { // under the lock
    wanted = take;
    waiting = true;
    status.done.store(0);
    if (!worker.joinable()) worker = std::thread([this] { run(); });
    woken.notify_all();
}

void NoteJob::start(std::vector<float> mono, float rate, const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound = std::make_shared<const std::vector<float>>(std::move(mono));
    sound_rate = rate;
    wake(take);
}

void NoteJob::start(TakeRecorder& recorder, const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound.reset();
    from = &recorder;
    wake(take);
}

void NoteJob::again(const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    if (from || copying) { wanted = take; return; } // not begun: it takes the new settings
    if (!sound) return;
    drop();
    wake(take);
}

bool NoteJob::take(std::shared_ptr<const HeardNotes>& out) {
    std::lock_guard<std::mutex> guard(lock);
    if (!result) return false;
    out = std::move(result);
    result.reset();
    return true;
}

bool NoteJob::busy() const {
    std::lock_guard<std::mutex> guard(lock);
    return waiting || running || result;
}

bool NoteJob::reading() const {
    std::lock_guard<std::mutex> guard(lock);
    return from || copying;
}

bool NoteJob::held() const {
    std::lock_guard<std::mutex> guard(lock);
    return bool(sound);
}

void NoteJob::clear() {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound.reset();
}

void NoteJob::run() {
#if defined(__linux__)
    // Whatever the thread that asked runs at, this one takes only what nothing else wants.
    sched_param normal {};
    sched_setscheduler(0, SCHED_OTHER, &normal);
    setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 19);
#endif
    std::unique_lock<std::mutex> guard(lock);
    for (;;) {
        woken.wait(guard, [&] { return waiting || quit; });
        if (quit) return;
        waiting = false;
        running = true;
        status.stop.store(false);
        const uint32_t mine = serial;
        if (TakeRecorder* recorder = from) {
            from = nullptr;
            copying = true;
            guard.unlock();
            auto mono = std::make_shared<std::vector<float>>(recorder->taken());
            const float* left = recorder->left();
            const float* right = recorder->right();
            for (size_t n = 0; n < mono->size(); ++n) (*mono)[n] = (left[n] + right[n]) * 0.5f;
            const float rate = float(recorder->take_rate());
            recorder->release();
            guard.lock();
            copying = false;
            if (mine == serial) { sound = std::move(mono); sound_rate = rate; }
        }
        if (mine == serial && sound) {
            const auto kept = sound;
            const float rate = sound_rate;
            const NoteTake take = wanted;
            guard.unlock();
            auto heard = std::make_shared<const HeardNotes>(hear_notes(kept->data(), uint32_t(kept->size()), rate, take.sound, take.chords(), &status));
            guard.lock();
            if (mine == serial) result = std::move(heard);
        }
        running = false;
    }
}

} // namespace melodee
