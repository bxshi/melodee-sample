// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "surface/midi.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// QuickJS external controller plugin host (Melodee/Controllers/*/controller.json).
//
// Pure C++17 + QuickJS engine with zero JUCE/ALSA/DRM dependencies so it builds
// and runs in standalone host unit tests on macOS and Linux as well as inside
// Melodee OS on ARM64 Linux.
//
// Thread boundary:
// - MIDI thread: calls `claims_input()` / `on_midi()`, `pop_outbound()`,
//   `pop_action()`, `pop_notice()`. Never executes JavaScript.
// - Service / host tick thread: calls `set_controllers_dir()`, `rescan()`,
//   `update_ports()`, `tick()`, `shutdown()`. Owns all QuickJS runtimes.
namespace melodee::controllers {

struct PortInfo {
    std::string address;
    std::string card;
    std::string name;
    std::string driver;
    bool input = false;
    bool output = false;
    bool surface = false;
};

struct PortRule {
    std::vector<std::string> match;
    int fallback_index = -1;
};

struct ControllerManifest {
    int api_version = 0;
    std::string id;
    std::string name;
    std::string entry = "driver.js";
    std::string dir;
    std::string entry_path;
    std::unordered_map<std::string, PortRule> ports;
    std::vector<std::string> consume_ports;
    std::string config_json = "{}";
};

struct MatchedPort {
    std::string input_address;
    std::string output_address;
    bool matched() const { return !input_address.empty() || !output_address.empty(); }
};

struct KnobState {
    int index = 0;
    std::string label;
    std::string short_label;
    std::string value;
    float fill = 0.0f;
    bool bipolar = false;
    bool active = false;
};

struct PadState {
    int index = 0;
    bool active = false;
    bool populated = false;
    bool muted = false;
    uint32_t color = 0;
};

struct HostState {
    int track_index = 0;
    std::string track_name;
    uint32_t track_color = 0;
    std::string page_name;
    std::string stage_name;
    double bpm = 120.0;
    bool playing = false;
    bool recording = false;
    bool shift = false;
    int pad_bank = 0;
    std::string knob_mode = "cards";
    std::array<KnobState, 8> knobs {};
    std::array<uint8_t, 8> mixer_levels {};
    int touched_knob = -1;
    uint32_t touched_age_ms = 0;
    std::array<PadState, 16> pads {};
};

struct Action {
    enum class Kind : uint8_t { None, KnobTurn, KnobSet, Wheel, Press, Shift };
    Kind kind = Kind::None;
    int index = 0;
    int delta = 0;
    int value = 0;
    bool fine = false;
    bool shift = false;
    bool down = false;
    char layer[16] {};
    char control[24] {};

    bool is_release() const {
        return (kind == Kind::Shift || kind == Kind::Press) && !down;
    }
};

struct OutboundMidi {
    char address[64] {};
    MidiPacket packet;
};

struct Notice {
    char text[96] {};
};

// Case-insensitive substring check and port matcher (exposed for unit tests).
bool contains_icase(const std::string& haystack, const std::string& needle);
std::unordered_map<std::string, MatchedPort> match_ports(
    const ControllerManifest& manifest, const std::vector<PortInfo>& open_ports);
std::vector<ControllerManifest> discover_controllers(const std::string& controllers_dir);
bool state_differs(const HostState& a, const HostState& b);

class ControllerHost {
public:
    using LogSink = std::function<void(const std::string& id, const std::string& message)>;
    using WakeCallback = std::function<void()>;

    ControllerHost();
    ~ControllerHost();
    ControllerHost(const ControllerHost&) = delete;
    ControllerHost& operator=(const ControllerHost&) = delete;

    // Optional log and MIDI-thread wake callbacks.
    void set_log_sink(LogSink sink);
    void set_wake_callback(WakeCallback wake);

    // Service thread: set or change the `<card>/Melodee/Controllers` directory.
    void set_controllers_dir(const std::string& dir);
    void rescan();
    const std::vector<ControllerManifest>& manifests() const { return manifests_; }

    // Service thread: reconcile currently open MIDI ports against discovered manifests.
    // Attaches newly matched controllers (runs script + onConnect) and detaches gone ones.
    void update_ports(const std::vector<PortInfo>& open_ports, uint64_t now_ms);

    // Service thread: drain inbound MIDI, fire due JS timers, push changed HostState.
    void tick(uint64_t now_ms, const HostState* state = nullptr);

    // Service thread: cleanly call onDisconnect and release all QuickJS runtimes.
    void shutdown();

    // Active controller count (service thread / diagnostics).
    size_t active_count() const;
    std::vector<std::string> active_ids() const;

    // --- RT-safe MIDI thread methods (never execute JS, zero heap allocations) ---

    // True if `address` is in any active (or faulted) controller's `consume_ports`.
    bool claims_input(std::string_view address) const;

    // Enqueues inbound MIDI for any active controller listening on `address`.
    // Returns true if `address` is claimed (`consume_ports`) and must be dropped from MidiIo.
    bool on_midi(std::string_view address, const MidiPacket& packet);

    // Drain outbound MIDI packets, shell actions, and header notices.
    bool pop_outbound(OutboundMidi& out);
    bool pop_action(Action& out);
    bool pop_notice(Notice& out);
    bool pop_notice(std::string& out);
    bool has_pending_outbound() const;

private:
    struct Instance;
    struct InboundMidi {
        char address[64] {};
        MidiPacket packet;
        uint64_t pkt_seq = 0;
    };

    static constexpr size_t max_inbound = 512;
    static constexpr size_t max_outbound = 512;
    static constexpr size_t max_actions = 256;
    static constexpr size_t max_notices = 32;

    void rebuild_routing_tables();
    void enqueue_outbound(const OutboundMidi& msg);
    void enqueue_action(const Action& action);
    void enqueue_notice(std::string_view text);
    void emit_log(const std::string& id, const std::string& message);

    std::string controllers_dir_;
    std::vector<ControllerManifest> manifests_;
    std::vector<std::unique_ptr<Instance>> instances_;
    std::unordered_map<std::string, std::string> failed_signatures_;
    std::vector<PortInfo> last_ports_;
    bool ports_known_ = false;
    bool routing_dirty_ = false;
    std::atomic<uint64_t> inbound_overflow_seq_ {0};
    std::atomic<uint64_t> in_pkt_seq_ {0};
    uint64_t next_instance_seq_ = 0;
    bool has_in_flight_ = false;
    InboundMidi in_flight_ {};
    uint64_t in_flight_inst_seq_ = 0;
    unsigned phase_cursor_ = 0;
    size_t timer_inst_cursor_ = 0;
    size_t state_inst_cursor_ = 0;
    size_t job_inst_cursor_ = 0;
    uint64_t current_now_ms_ = 0;

    mutable std::mutex route_lock_;
    std::vector<std::string> consumed_inputs_;
    std::vector<std::string> watched_inputs_;

    mutable std::mutex in_lock_;
    std::array<InboundMidi, max_inbound> inbound_ {};
    size_t in_head_ = 0;
    size_t in_count_ = 0;

    mutable std::mutex out_lock_;
    std::array<OutboundMidi, max_outbound> outbound_ {};
    size_t out_head_ = 0;
    size_t out_count_ = 0;
    std::array<Action, max_actions> actions_ {};
    size_t act_head_ = 0;
    size_t act_count_ = 0;
    std::array<Notice, max_notices> notices_ {};
    size_t notice_head_ = 0;
    size_t notice_count_ = 0;

    mutable std::mutex cb_lock_;
    LogSink log_sink_;
    WakeCallback wake_cb_;
};

} // namespace melodee::controllers
