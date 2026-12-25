// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/controllers/controller_host.h"
#include "melodee/move_screens/parts.h"
#include "surface/leds.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

struct Hardware;
class MidiOutput;
struct MidiPortInfo;

namespace melodee {

class Shell;
struct Snapshot;

namespace controllers {

// Knob cells for external controllers: matches move_screens::knob_cells() except
// on Plugin Edit, where K1-K6 follow the active 2x3 visible parameter window.
std::array<move_screens::Cell, 8> controller_knob_cells(const Snapshot& s);

// Glue connecting the standalone QuickJS ControllerHost to Melodee's Shell,
// MidiIo, MidiOutput, Hardware, and Snapshot.
class ControllerBridge {
public:
    ControllerBridge() = default;
    ~ControllerBridge();
    ControllerBridge(const ControllerBridge&) = delete;
    ControllerBridge& operator=(const ControllerBridge&) = delete;

    void set_wake_midi(std::function<void()> wake);

    // MIDI thread: filter hook registered on MidiIo. Enqueues inbound packets
    // for matched controller ports and returns true if the port is in `consume_ports`.
    bool on_midi(const MidiPortInfo& port, const MidiPacket& packet);

    // MIDI thread (MelodeeApp::midi_output): drains outbound MIDI packets,
    // shell actions, and notices produced by controller scripts.
    void pump_midi(Shell& shell, MidiOutput& out, uint32_t now_ms);

    // MIDI thread (MelodeeApp::lights): captures latest 16 pad RGB LEDs.
    void publish_pads(const std::array<Rgb, 16>& pads_lit);

    // Screen thread (MelodeeApp::prepare_screen): projects Melodee Snapshot
    // into HostState for controller scripts.
    void publish_snapshot(const Snapshot& s, uint32_t now_ms);

    // Service thread (MelodeeApp::service): scans `<card>/Melodee/Controllers/`,
    // reconciles open MIDI ports, runs JS tick + timers + state diffs.
    void service(const Hardware& hardware, const std::string& card_root, uint32_t now_ms);

    // Shutdown cleanly before Shell/App teardown.
    void shutdown();
    bool has_pending_outbound() const { return host_.has_pending_outbound(); }

    // Diagnostics for MelodeeApp::status().
    std::string status() const;

private:
    void apply_action(Shell& shell, const Action& action, uint32_t now_ms);

    mutable std::mutex host_lock_;
    bool stopped_ = false;
    ControllerHost host_;
    std::string last_controllers_dir_;
    uint32_t last_port_scan_ms_ = 0;

    mutable std::mutex state_lock_;
    HostState latest_state_;
    std::array<Rgb, 16> latest_pads_ {};
    bool have_state_ = false;
    bool have_pads_ = false;

    std::atomic<unsigned> active_count_ {0};
};

} // namespace controllers
} // namespace melodee
