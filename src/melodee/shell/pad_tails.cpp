// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/context.h"
#include "melodee/shell/features.h"
#include "melodee/shell/sample_library.h"

// The tail a Quantum pad holds (PadSound::tail): looked for once its START and END are still, on the library's
// threads, and sent to the engine on every pad that plays the same region. The last pad comes first; the others
// (a project or a kit from before its tails were found) one after another.
namespace melodee {

namespace {
constexpr uint32_t tail_still_ms = 120;  // START and END still this long
constexpr uint32_t tail_retry_ms = 2000; // a sample that could not be read yet: asked for again
constexpr uint32_t tail_look_ms = 250;   // between looks over every pad
} // namespace

void Context::pad_tails_tick(uint32_t now) {
    if (!library || stock_sample_mode()) return;
    auto wants = [&](const Track& tr, unsigned n) {
        const auto& pad = tr.pads[n % sampler_pads];
        if (!pad.quantum || !pad.loop || !pad.used() || pad.tail_known()) return false;
        const auto& ref = project.samples[pad.sample % sample_slots];
        return ref.used() && !ref.instrument() && ref.frames;
    };
    if (SampleLibrary::TailFound found; library->pad_tail(found)) {
        const auto& ref = project.samples[found.tail.sample % sample_slots];
        if (found.tail.is != QuantumLoop::Is::Unknown && ref.used() && found.path == ref.path) {
            for (unsigned t = 0; t < track_count; ++t) {
                auto& tr = project.tracks[t];
                if (!tr.sampled()) continue;
                for (unsigned n = 0; n < sampler_pads; ++n) {
                    auto& pad = tr.pads[n];
                    if (pad.sample != found.tail.sample || pad.start != found.tail.from || pad.end != found.tail.to || !wants(tr, n)) continue;
                    pad.tail = found.tail;
                    send_pad(t, n);
                    if (found.tail.is == QuantumLoop::Is::None && t == ui.track % track_count && n == tr.last_pad % sampler_pads)
                        notice(ui::Icon::Loop, "No loop");
                }
            }
        }
    }
    const PadSound* next = nullptr;
    const auto& shown = project.tracks[ui.track % track_count];
    if (shown.sampled() && wants(shown, shown.last_pad)) next = &shown.pads[shown.last_pad % sampler_pads];
    else if (now - tails_looked >= tail_look_ms) {
        tails_looked = now;
        for (const auto& tr : project.tracks) {
            if (next) break;
            if (!tr.sampled()) continue;
            for (unsigned n = 0; n < sampler_pads && !next; ++n) if (wants(tr, n)) next = &tr.pads[n];
        }
    } else return;
    if (!next) { tail_wanted = {}; return; }
    auto& w = tail_wanted;
    if (w.slot != next->sample || w.start != next->start || w.end != next->end) w = {next->sample, next->start, next->end, now, false};
    if (now - w.since < (w.asked ? tail_retry_ms : tail_still_ms)) return;
    if (library->find_pad_tail(w.slot, w.start, w.end)) { w.asked = true; w.since = now; }
}

} // namespace melodee
