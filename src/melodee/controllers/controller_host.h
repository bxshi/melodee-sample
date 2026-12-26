// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/controllers/controller_yaml.h"
#include "surface/midi.h"
#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

struct InboundMidi {
    char address[64] {};
    MidiPacket packet {};
    uint32_t generation = 0;
    bool release = false;
    bool dedup_release = false;
};

struct OutboundMidi {
    char address[64] {};
    MidiPacket packet {};
    uint32_t source_id = 0;
};

struct Action {
    enum class Kind : uint8_t { None, KnobTurn, KnobSet, Wheel, Shift, Press, ReleaseAll };
    Kind kind = Kind::None;
    int index = 0;   // 0-based encoder index (K1..KN)
    int delta = 0;   // signed turn/wheel delta
    int value = 0;   // 0..127 for KnobSet
    bool fine = false;
    bool shift = false;
    bool down = false;
    bool cleanup_only = false;
    uint32_t generation = 0;
    uint32_t source_id = 0;
    char layer[16] {};
    char control[24] {};
};

struct Notice {
    char text[64] {};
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
    bool populated = false;
    bool muted = false;
    bool active = false;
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
    std::string knob_mode; // "cards" or "play8"
    std::array<KnobState, 8> knobs {};
    int touched_knob = -1;
    uint32_t touched_age_ms = 0;
    std::array<uint8_t, 8> mixer_levels {};
    std::array<PadState, 16> pads {};
};

// Fixed-capacity POD ring buffer (zero heap allocations on MIDI thread).
template <typename T, size_t N>
class PodRing {
public:
    bool push(const T& item) {
        if (count_ >= N) return false;
        buf_[tail_] = item;
        tail_ = (tail_ + 1) % N;
        ++count_;
        return true;
    }

    bool pop(T& out) {
        if (count_ == 0) return false;
        out = buf_[head_];
        head_ = (head_ + 1) % N;
        --count_;
        return true;
    }

    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    void clear() { head_ = tail_ = count_ = 0; }

    T& at_offset(size_t i) { return buf_[(head_ + i) % N]; }
    const T& at_offset(size_t i) const { return buf_[(head_ + i) % N]; }

    void erase_at(size_t offset) {
        if (offset >= count_) return;
        for (size_t i = offset; i + 1 < count_; ++i) {
            at_offset(i) = at_offset(i + 1);
        }
        tail_ = (tail_ + N - 1) % N;
        --count_;
    }

private:
    std::array<T, N> buf_ {};
    size_t head_ = 0;
    size_t tail_ = 0;
    size_t count_ = 0;
};

// Standalone external MIDI controller host (runs strictly on the non-RT service thread;
// MIDI thread interacts only via fixed-capacity POD queues and port-address tables).
class ControllerHost {
public:
    ControllerHost();
    ~ControllerHost();
    ControllerHost(const ControllerHost&) = delete;
    ControllerHost& operator=(const ControllerHost&) = delete;

    void set_wake_callback(std::function<void()> wake);
    void set_controllers_dir(const std::string& dir);
    void set_staging_dir(const std::string& dir);

    // Service thread: reconcile available ALSA MIDI ports against discovered controller.yaml configs.
    void update_ports(const std::vector<PortInfo>& ports, uint64_t now_ms);

    // Service thread: drain inbound MIDI, run declarative mappings (and native drivers), push state.
    void tick(uint64_t now_ms, const HostState* state);

    // Service thread: cleanly disconnect and release all active controllers.
    void shutdown();

    // MIDI thread (zero heap allocation, bounded short lock hold):
    // Enqueues inbound packets for matched ports; returns true ONLY if the port is in `consume_ports`.
    bool on_midi(std::string_view address, const MidiPacket& packet);
    bool pop_outbound(OutboundMidi& out);
    bool pop_action(Action& out);
    bool pop_notice(Notice& out);
    bool has_pending_outbound() const;

    size_t active_count() const;
    size_t config_count() const;
    uint64_t last_now_ms() const { return last_now_ms_; }

    // Helpers exposed for native drivers / tests.
    bool enqueue_outbound(std::string_view address, const MidiPacket& packet, uint32_t source_id = 0);
    bool enqueue_action(const Action& action);
    bool enqueue_notice(std::string_view text);

    struct MatchedPort {
        std::string role;
        std::string address;
        bool consume = false;
        bool input = false;
        bool output = false;
        uint32_t port_gen = 0;
    };

    struct ActiveController;

private:
    void purge_outbound(uint32_t source_id);
    void purge_source_queues(uint32_t source_id);

    void rescan_configs();
    uint32_t bump_port_epoch(std::string_view address);
    uint32_t current_port_epoch(std::string_view address) const;
    void rebuild_midi_port_tables();
    void invalidate_pending_actions(uint32_t retired_source_id = 0);
    void release_held_controls(ActiveController& ac);
    void dispatch_declarative_midi(ActiveController& ac, std::string_view role, const MidiPacket& packet);
    bool match_ports(const ControllerConfig& cfg, const std::vector<PortInfo>& ports,
                     std::vector<MatchedPort>& matched) const;
    static std::string binding_key(const std::string& id, const std::vector<MatchedPort>& matched);

    std::function<void()> wake_midi_;
    std::string controllers_dir_;
    std::string staging_dir_;
    std::vector<ControllerConfig> configs_;
    std::vector<std::unique_ptr<ActiveController>> active_;
    std::vector<std::string> failed_keys_;
    std::vector<std::pair<std::string, uint32_t>> port_epochs_;
    uint64_t last_now_ms_ = 0;

    // Fixed-capacity port address tables read on the MIDI thread (zero heap allocations).
    struct PortEntry {
        char address[64] {};
        bool used = false;
        bool consume = false;
        bool native_driver = false;
        uint32_t generation = 0;
        std::bitset<128> button_ccs {};
    };
    mutable std::mutex port_table_lock_;
    std::array<PortEntry, 32> port_table_ {};
    uint32_t next_port_gen_ = 1;
    uint32_t next_source_id_ = 1;
    std::atomic<uint32_t> action_gen_ {1};

    mutable std::mutex inbound_lock_;
    PodRing<InboundMidi, 256> inbound_ {};
    std::atomic<bool> inbound_release_overflow_ {false};

    mutable std::mutex outbound_lock_;
    PodRing<OutboundMidi, 128> outbound_ {};
    std::atomic<bool> outbound_pending_ {false};

    mutable std::mutex action_lock_;
    PodRing<Action, 128> actions_ {};
    std::atomic<bool> action_release_overflow_ {false};

    mutable std::mutex notice_lock_;
    PodRing<Notice, 16> notices_ {};

    std::atomic<size_t> active_count_ {0};
};

} // namespace melodee::controllers
