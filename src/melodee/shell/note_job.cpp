// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/note_job.h"
#include "melodee/engine/note_sections.h"
#include "melodee/engine/take_recorder.h"
#include "melodee/shell/note_program.h"
#include <algorithm>
#include <cmath>
#if defined(__linux__)
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace melodee {

namespace {
constexpr float program_share = 0.95f; // of the bar: the rest is the notes' ends

std::vector<uint8_t> levels_of(const std::vector<float>& sound, float rate) {
    const size_t step = std::max<size_t>(size_t(rate / 100), 1);
    std::vector<float> peaks((sound.size() + step - 1) / step);
    for (size_t n = 0; n < sound.size(); ++n) peaks[n / step] = std::max(peaks[n / step], std::fabs(sound[n]));
    const float most = peaks.empty() ? 0 : *std::max_element(peaks.begin(), peaks.end());
    std::vector<uint8_t> out(peaks.size());
    if (most > 0) std::transform(peaks.begin(), peaks.end(), out.begin(), [&](float v) { return uint8_t(v / most * 255); });
    return out;
}
} // namespace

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
    ring_from = nullptr;
    ring_lost = false;
    waiting = false;
    result.reset();
}

void NoteJob::wake(const NoteTake& take) { // under the lock
    wanted = take;
    waiting = true;
    before.store(0);
    in_program.store(false);
    status.done.store(0);
    if (!worker.joinable()) worker = std::thread([this] { run(); });
    woken.notify_all();
}

void NoteJob::start(std::vector<float> mono, float rate, const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound = std::make_shared<const std::vector<float>>(std::move(mono));
    sound_levels.reset();
    sound_rate = rate;
    wake(take);
}

void NoteJob::start(TakeRecorder& recorder, const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound.reset();
    sound_levels.reset();
    from = &recorder;
    wake(take);
}

void NoteJob::start(const RecallRing& ring, const RecallOptions& options, const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound.reset();
    sound_levels.reset();
    ring_from = &ring;
    ring_options = options;
    wake(take);
}

// Both sides' mean of the part Audio Recall keeps; null when the ring was written over meanwhile or memory ran out.
std::shared_ptr<const std::vector<float>> NoteJob::read_ring(const RecallRing& ring, const RecallOptions& options) try {
    const uint32_t rate = ring.rate(), frames = ring.filled(), most = 60 * rate;
    std::vector<float> left(frames), right(frames);
    bool read = false;
    for (int tries = 0; tries < 3 && !read; ++tries) read = ring.copy_last(frames, left.data(), right.data()); // this thread may be held up
    if (!read) return nullptr;
    uint32_t first = 0, end = 0;
    if (!recall_bounds(left.data(), right.data(), frames, rate, options, first, end)) first = end = 0; // only quiet: no notes
    if (end - first > most) first = end - most;
    auto mono = std::make_shared<std::vector<float>>(end - first);
    for (uint32_t n = first; n < end; ++n) (*mono)[n - first] = (left[n] + right[n]) * 0.5f;
    return mono;
} catch (const std::bad_alloc&) { return nullptr; }

void NoteJob::again(const NoteTake& take) {
    std::lock_guard<std::mutex> guard(lock);
    if (from || ring_from || copying) { wanted = take; return; } // not begun: it takes the new settings
    if (!sound) return;
    if (asking == serial && take.sound == asking_for) { wanted = take; return; } // its starts serve any PLAY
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

bool NoteJob::lost() const {
    std::lock_guard<std::mutex> guard(lock);
    return ring_lost;
}

float NoteJob::progress() const {
    const float done = status.done.load(std::memory_order_relaxed), from = before.load(std::memory_order_relaxed);
    return in_program.load(std::memory_order_relaxed) ? done * program_share : from + (1 - from) * done;
}

bool NoteJob::basic() const {
    std::lock_guard<std::mutex> guard(lock);
    return was_basic;
}

void NoteJob::set_card(std::string top) {
    std::lock_guard<std::mutex> guard(lock);
    card_top = std::move(top);
}

bool NoteJob::held() const {
    std::lock_guard<std::mutex> guard(lock);
    return bool(sound);
}

std::shared_ptr<const std::vector<uint8_t>> NoteJob::levels() const {
    std::lock_guard<std::mutex> guard(lock);
    return sound_levels;
}

void NoteJob::clear() {
    std::lock_guard<std::mutex> guard(lock);
    drop();
    sound.reset();
    sound_levels.reset();
    found = {};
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
        if (const RecallRing* ring = ring_from) {
            ring_from = nullptr;
            const RecallOptions options = ring_options;
            copying = true;
            guard.unlock();
            auto mono = read_ring(*ring, options);
            const float rate = float(ring->rate());
            guard.lock();
            copying = false;
            if (mine == serial) {
                if (mono) { sound = std::move(mono); sound_rate = rate; }
                else { ring_lost = true; result = std::make_shared<const HeardNotes>(); }
            }
        }
        if (mine == serial && sound) {
            const auto kept = sound;
            const float rate = sound_rate;
            NoteTake take = wanted;
            auto drawn = sound_levels;
            const size_t which = size_t(take.sound);
            const bool known = found[which].of == kept;
            auto begun = known ? found[which].starts : nullptr;
            NoteProgram where;
            where.card_top = card_top;
            where.network = note_network(take.sound);
            if (where.network && !known) { asking = mine; asking_for = take.sound; }
            guard.unlock();
            if (!drawn) drawn = std::make_shared<const std::vector<uint8_t>>(levels_of(*kept, rate));
            bool tried = false;
            if (where.network && !known) {
                try {
                    if (!only_hum(kept->data(), uint32_t(kept->size()), rate)) {
                        std::vector<NoteStart> heard_starts;
                        in_program.store(true);
                        const auto end = run_note_program(where, sound_16k(kept->data(), uint32_t(kept->size()), rate), heard_starts, &status);
                        tried = end != NoteProgramEnd::Stopped;
                        if (end == NoteProgramEnd::Done) { begun = std::make_shared<const std::vector<NoteStart>>(std::move(heard_starts)); before.store(program_share); }
                    }
                } catch (const std::exception&) { tried = true; } // the card or the memory: the notes are found here
                status.done.store(0);
                in_program.store(false);
                guard.lock();
                asking = 0;
                if (mine == serial) take = wanted; // PLAY turned meanwhile
                guard.unlock();
            }
            const uint32_t frames = uint32_t(kept->size());
            auto heard = std::make_shared<const HeardNotes>(begun ? hear_notes(kept->data(), frames, rate, take.sound, take.chords(), *begun, &status)
                                                                  : hear_notes(kept->data(), frames, rate, take.sound, take.chords(), &status));
            guard.lock();
            if (sound == kept) {
                sound_levels = std::move(drawn);
                if (tried) found[which] = {kept, begun};
            }
            if (mine == serial) { was_basic = where.network && !begun; result = std::move(heard); }
        }
        running = false;
    }
}

} // namespace melodee
