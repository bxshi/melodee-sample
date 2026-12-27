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
#include <mutex>
#include <string>

struct Hardware;
class MidiOutput;
struct MidiPortInfo;

namespace melodee {

class Shell;
struct Snapshot;
int controller_jobs();

namespace controllers {

// Knob cells for external controllers: matches move_screens::knob_cells() except
// on Plugin Edit, where K1-K6 follow the active 2x3 visible parameter window.
std::array<move_screens::Cell, 8> controller_knob_cells(const Snapshot& s);

// Glue connecting ControllerHost (declarative INI + native C ABI drivers) to
// Melodee's Shell, MidiIo, MidiOutput, Hardware, and Snapshot.
class ControllerBridge {
public:
    ControllerBridge() = default;
    ~ControllerBridge();
    ControllerBridge(const ControllerBridge&) = delete;
    ControllerBridge& operator=(const ControllerBridge&) = delete;

    void set_wake_midi(std::function<void()> wake);

    // MIDI thread: filter hook registered on MidiIo. Enqueues inbound packets
    // for matched controller ports and returns true ONLY if the port has `consume=1`.
    bool on_midi(const MidiPortInfo& port, const MidiPacket& packet);

    // MIDI thread (MelodeeApp::midi_output): drains outbound MIDI packets,
    // bounded non-privileged shell actions, and notices.
    void pump_midi(Shell& shell, MidiOutput& out, uint32_t now_ms);

    // MIDI thread (MelodeeApp::lights): captures latest 16 pad RGB LEDs.
    void publish_pads(const std::array<Rgb, 16>& pads_lit);

    // Screen thread (MelodeeApp::prepare_screen): projects Melodee Snapshot into HostState.
    void publish_snapshot(const Snapshot& s, uint32_t now_ms);

    // Service thread (MelodeeApp::service): scans `<card>/Melodee/Controllers/`,
    // reconciles open MIDI ports, runs controller tick + state diffs.
    void service(const Hardware& hardware, const std::string& card_root, uint32_t now_ms);

    // Shutdown cleanly before Shell/App teardown.
    void shutdown();
    bool has_pending_outbound() const { return host_.has_pending_outbound(); }

    // Diagnostics for MelodeeApp::status().
    std::string status() const;

private:
    friend int melodee::controller_jobs();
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
    uint64_t state_seq_ = 0;
    uint64_t last_pushed_seq_ = 0;

    std::atomic<unsigned> active_count_ {0};
    struct SourceHolds {
        uint32_t source_id = 0;
        bool used = false;
        bool shift = false;
        uint16_t press_mask = 0;
    };
    std::array<SourceHolds, 16> ext_holds_ {};
};

} // namespace controllers
} // namespace melodee
