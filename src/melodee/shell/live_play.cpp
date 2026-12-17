// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/live_play.h"
#include "melodee/engine/engine_host.h"
#include <chrono>
#include <pthread.h>
namespace melodee {
namespace { uint64_t now_ns() { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); } }

live::Tune LivePlay::tune(const NoteTake& take, int threshold) {
    live::Tune t;
    t.first = 0.8f; t.clear = 0.8f; t.keep = 0.7f; t.least = 0.006f; t.stray = 0.3f; t.leave = 0.8f; t.apart = 24; t.rise = 8; t.lost = 5; t.fall = 30;
    t.nearby = 10; t.turn = 12; t.broken = 0.7f; t.edge = 10; t.low = 78; t.high = 1200;
    const int eager = take.sensitivity >= 67 ? 2 : take.sensitivity >= 34 ? 1 : 0; // SENSITIVITY: surer, between, quicker
    const float holds[] {8, 5, 3};
    t.hold = holds[eager];
    if (take.sound == NoteSound::Bass) {
        t.low = 38; t.high = 420; t.clear = 0.88f; t.least = 0.01f; t.stray = 0.15f; t.leave = 0.95f; t.apart = 28; t.rise = 12; t.fall = 26;
        t.nearby = 0; t.turn = 26; t.broken = 0.6f; t.hold = eager ? 3 : 5;
    }
    t.gate = threshold <= -96 ? -50 : std::max(-60.0f, float(threshold) - 6); // the knob's are peaks, the finder's the level
    return t;
}

void LivePlay::start(EngineHost& host, const NoteTake& take, int threshold, std::function<void()> w) {
    stop();
    wake = std::move(w);
    quit = false;
    out.store(in.load());
    starts = 0; lost = 0; skipped = 0; sent_us = 0; sent_most_us = 0;
    host.live_tap.on.store(true, std::memory_order_release);
    worker = std::thread([this, &host, t = tune(take, threshold)] { run(host, t); });
}
void LivePlay::stop() {
    if (!worker.joinable()) return;
    quit = true;
    worker.join();
    out.store(in.load()); // what was not taken is dropped: the caller lets go of the note
}
bool LivePlay::take(Note& n) {
    const uint32_t o = out.load(std::memory_order_relaxed);
    if (o == in.load(std::memory_order_acquire)) return false;
    n = notes[o % room];
    out.store(o + 1, std::memory_order_release);
    return true;
}
std::string LivePlay::summary() const {
    return " melodee_live_on=" + std::to_string(int(running())) + " melodee_live_notes=" + std::to_string(starts) + " melodee_live_lost=" + std::to_string(lost)
         + " melodee_live_skipped=" + std::to_string(skipped) + " melodee_live_sent_us=" + std::to_string(sent_us) + " melodee_live_sent_most_us=" + std::to_string(sent_most_us)
         + " melodee_live_load=" + std::to_string(busy_);
}
void LivePlay::run(EngineHost& host, live::Tune tune) {
    sched_param priority {};
    priority.sched_priority = 5; // under everything that plays, over what loads and saves
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &priority); // best effort
    auto& tap = host.live_tap;
    uint64_t at = tap.written.load(std::memory_order_acquire);
    float rate = tap.rate.load();
    live::LiveNotes finder(rate, tune);
    std::vector<live::Out> found;
    float part[256];
    uint64_t worked = 0, since = now_ns();
    auto give = [&] {
        for (const auto& o : found) {
            const uint32_t i = in.load(std::memory_order_relaxed);
            if (i - out.load(std::memory_order_acquire) >= room) { ++lost; continue; }
            notes[i % room] = {o, now_ns()};
            in.store(i + 1, std::memory_order_release);
            if (o.velocity) ++starts;
        }
        if (!found.empty() && wake) wake();
        found.clear();
    };
    while (!quit) {
        const uint64_t end = tap.written.load(std::memory_order_acquire);
        if (end == at) { std::this_thread::sleep_for(std::chrono::microseconds(700)); continue; }
        const uint64_t t0 = now_ns();
        if (const float r = tap.rate.load(); r != rate) { finder.stop(found); give(); rate = r; finder = live::LiveNotes(rate, tune); }
        if (end - at > tap.size / 2) { at = end - tap.size / 4; ++skipped; }
        while (at < end) {
            const unsigned n = unsigned(std::min<uint64_t>(256, end - at));
            for (unsigned f = 0; f < n; ++f) part[f] = tap.ring[(at + f) % tap.size];
            finder.feed(part, n, found);
            at += n;
            give();
        }
        cents_.store(finder.sounding() >= 0 && finder.pitch > 0 ? (finder.pitch - float(finder.sounding())) * 100 : 0, std::memory_order_relaxed);
        const uint64_t t1 = now_ns();
        worked += t1 - t0;
        if (t1 - since > 1000000000ull) { busy_ = uint32_t(worked * 1000 / (t1 - since)); worked = 0; since = t1; }
    }
    tap.on.store(false, std::memory_order_release);
}
} // namespace melodee
