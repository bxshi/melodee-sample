// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The cards on an effect's sheet, a chain's (pages/chain_page.cpp) and a MIDI FX's (pages/note_fx_page.cpp): Presets
// only on a plug-in that has some (its programs, PRESETS); Transport on a plug-in, after Bypass (whether it hears Play
// and Stop).
#pragma once
#include "melodee/plugin/plugin_panel.h"
#include <array>
#include <cstdint>

namespace melodee {

enum class DeviceJob : uint8_t { Change, Presets, Bypass, Transport, Left, Right, Remove };
using DeviceJobs = std::array<DeviceJob, 7>;

// `entry`: the plug-in's in Project::plugins, -1 a built-in effect. How many cards.
inline unsigned device_jobs(const PluginPanel& panel, int entry, DeviceJobs& out) {
    unsigned n = 0;
    out[n++] = DeviceJob::Change;
    if (entry >= 0 && panel.entry == unsigned(entry) && panel.programs > 0) out[n++] = DeviceJob::Presets;
    out[n++] = DeviceJob::Bypass;
    if (entry >= 0) out[n++] = DeviceJob::Transport;
    for (DeviceJob job : {DeviceJob::Left, DeviceJob::Right, DeviceJob::Remove}) out[n++] = job;
    return n;
}
// The card a sheet opens on: Bypass, the likely job.
inline uint8_t device_bypass_row(const PluginPanel& panel, int entry) {
    DeviceJobs jobs {};
    const unsigned count = device_jobs(panel, entry, jobs);
    for (unsigned n = 0; n < count; ++n) if (jobs[n] == DeviceJob::Bypass) return uint8_t(n);
    return 0;
}

} // namespace melodee
