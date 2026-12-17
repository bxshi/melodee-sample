// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <chrono>
#include <cstdint>
namespace juce { class MemoryBlock; }
// A hosted plug-in whose state can be asked for by a time: a Schwung module's (schwung/module_plugin.cpp), whose
// pages may hold it while they wait on the network. The rack reads every plug-in's state under its lock (a save, an
// autosave, a freeze, a copy: plugin/plugin_rack.h), so the shell waits as long as that read: with one time for the
// whole read, it waits that long at most, however many are held. Any other plug-in is read as JUCE reads one.
namespace melodee {
// How a state read went. Held: another thread holds the plug-in and the read was not to wait (nothing written).
// Whole: its state as it is now. Late: not all of it could be read by the time: the last state it gave or was given,
// with its values as they are now (written all the same); read again later for the rest.
enum class StateRead : uint8_t { Held, Whole, Late };
class TimedState {
public:
    virtual ~TimedState() = default;
    // Its state into `out`, any call into it given up at `until`. `wait` false: Held, nothing written, while another
    // thread holds it. `wait` true: that thread waited for until `until`.
    virtual StateRead stateBy(juce::MemoryBlock& out, std::chrono::steady_clock::time_point until, bool wait) = 0;
};
} // namespace melodee
