// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/limits.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace melodee {

// Fixed-capacity per-port held-note and Thru-note ledger (zero heap allocation on the MIDI thread).
// Tracks 1-based MIDI channel (and MIDI-track echo bit) per (port, track, key) plus outstanding
// Thru notes per (port, channel, key) so a controller port claim transitioning between NoteOn and
// NoteOff / AllNotesOff completes only the owning port & channel's release obligations.
class ClaimedPortLedger {
public:
    static constexpr size_t max_tracked_ports = 32;

    void record_thru_note_on(std::string_view address, unsigned dest_idx, unsigned ch_1based, int key) {
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        const unsigned d = dest_idx & 1u;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        if (auto* ph = find(address, true)) ph->thru_notes[d][ch_idx].set(size_t(key));
    }

    // Clear an active Thru note on `queued_dest_idx` (when its Note-Off was queued directly to that output);
    // if another destination still held a Thru note for this key, promote it to `pending_thru_offs_`.
    void clear_thru_note(std::string_view address, unsigned queued_dest_idx, unsigned ch_1based, int key) {
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        const unsigned qd = queued_dest_idx & 1u;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        if (auto* ph = find(address, false)) {
            for (unsigned d = 0; d < 2u; ++d) {
                if (ph->thru_notes[d][ch_idx].test(size_t(key))) {
                    ph->thru_notes[d][ch_idx].reset(size_t(key));
                    if (d != qd) pending_thru_offs_[d][ch_idx].set(size_t(key));
                }
            }
            reclaim_if_empty(*ph);
        }
    }

    void clear_thru_channel(std::string_view address, unsigned queued_dest_idx, unsigned ch_1based) {
        if (ch_1based < 1 || ch_1based > 16) return;
        const unsigned qd = queued_dest_idx & 1u;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        if (auto* ph = find(address, false)) {
            for (unsigned d = 0; d < 2u; ++d) {
                if (ph->thru_notes[d][ch_idx].any()) {
                    if (d != qd) pending_thru_offs_[d][ch_idx] |= ph->thru_notes[d][ch_idx];
                    ph->thru_notes[d][ch_idx].reset();
                }
            }
            reclaim_if_empty(*ph);
        }
    }

    void queue_pending_thru_off(unsigned dest_idx, unsigned ch_1based, int key) {
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        pending_thru_offs_[dest_idx & 1u][(ch_1based - 1u) & 15u].set(size_t(key));
    }

    void clear_pending_thru_off(unsigned dest_idx, unsigned ch_1based, int key) {
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        pending_thru_offs_[dest_idx & 1u][(ch_1based - 1u) & 15u].reset(size_t(key));
    }

    void move_all_thru_to_pending() {
        for (auto& slot : slots_) {
            if (!slot.used) continue;
            for (unsigned d = 0; d < 2u; ++d) {
                for (unsigned ch_idx = 0; ch_idx < 16u; ++ch_idx) {
                    if (slot.thru_notes[d][ch_idx].any()) {
                        pending_thru_offs_[d][ch_idx] |= slot.thru_notes[d][ch_idx];
                        slot.thru_notes[d][ch_idx].reset();
                    }
                }
            }
            reclaim_if_empty(slot);
        }
    }

    void move_thru_note_to_pending(std::string_view address, unsigned ch_1based, int key) {
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        if (auto* ph = find(address, false)) {
            for (unsigned d = 0; d < 2u; ++d) {
                if (ph->thru_notes[d][ch_idx].test(size_t(key))) {
                    ph->thru_notes[d][ch_idx].reset(size_t(key));
                    pending_thru_offs_[d][ch_idx].set(size_t(key));
                }
            }
            reclaim_if_empty(*ph);
        }
    }

    void move_thru_channel_to_pending(std::string_view address, unsigned ch_1based) {
        if (ch_1based < 1 || ch_1based > 16) return;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        if (auto* ph = find(address, false)) {
            for (unsigned d = 0; d < 2u; ++d) {
                if (ph->thru_notes[d][ch_idx].any()) {
                    pending_thru_offs_[d][ch_idx] |= ph->thru_notes[d][ch_idx];
                    ph->thru_notes[d][ch_idx].reset();
                }
            }
            reclaim_if_empty(*ph);
        }
    }

    void record_local_note_on(std::string_view address, unsigned track, int key, unsigned ch_1based, bool echoed) {
        if (track >= track_count || key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return;
        const std::string_view norm = normalize_address(address);
        // A newer NoteOn on another port supersedes previous ownership of (track, key).
        for (auto& slot : slots_) {
            if (slot.used && norm != slot.address && slot.held[track][size_t(key)] != 0) {
                slot.held[track][size_t(key)] = 0;
                reclaim_if_empty(slot);
            }
        }
        if (auto* ph = find(address, true)) {
            ph->held[track][size_t(key)] = uint8_t((ch_1based & 0x1fu) | (echoed ? 0x80u : 0u));
        }
    }

    void clear_local_note_all_ports(int key) {
        if (key < 0 || key >= 128) return;
        for (auto& slot : slots_) {
            if (!slot.used) continue;
            bool touched = false;
            for (unsigned t = 0; t < track_count; ++t) {
                if (slot.held[t][size_t(key)] != 0) {
                    slot.held[t][size_t(key)] = 0;
                    touched = true;
                }
            }
            if (touched) reclaim_if_empty(slot);
        }
    }

    void clear_local_track_all_ports(unsigned track) {
        if (track >= track_count) return;
        for (auto& slot : slots_) {
            if (!slot.used) continue;
            slot.held[track].fill(0);
            reclaim_if_empty(slot);
        }
    }

    // For a claimed NoteOff: moves any owned Thru notes into `pending_thru_offs_` (preserving original dest),
    // and fills out_released[t] with 0 (not owned), 1 (owned, no echo), or 2 (owned, echoed).
    bool take_claimed_note_off(std::string_view address, unsigned ch_1based, int key,
                               bool& out_had_thru, std::array<uint8_t, track_count>& out_released) {
        out_had_thru = false;
        out_released.fill(0);
        if (key < 0 || key >= 128 || ch_1based < 1 || ch_1based > 16) return false;
        auto* ph = find(address, false);
        if (!ph) return false;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        for (unsigned d = 0; d < 2u; ++d) {
            if (ph->thru_notes[d][ch_idx].test(size_t(key))) {
                ph->thru_notes[d][ch_idx].reset(size_t(key));
                pending_thru_offs_[d][ch_idx].set(size_t(key));
                out_had_thru = true;
            }
        }
        bool any_local = false;
        for (unsigned t = 0; t < track_count; ++t) {
            const uint8_t entry = ph->held[t][size_t(key)];
            if ((entry & 0x1fu) == ch_1based) {
                out_released[t] = (entry & 0x80u) ? 2u : 1u;
                ph->held[t][size_t(key)] = 0;
                any_local = true;
            }
        }
        reclaim_if_empty(*ph);
        return out_had_thru || any_local;
    }

    template <typename Fn>
    void take_claimed_all_notes_off(std::string_view address, unsigned ch_1based,
                                    bool& out_had_thru, Fn&& on_release) {
        out_had_thru = false;
        if (ch_1based < 1 || ch_1based > 16) return;
        auto* ph = find(address, false);
        if (!ph) return;
        const unsigned ch_idx = (ch_1based - 1u) & 15u;
        for (unsigned d = 0; d < 2u; ++d) {
            if (ph->thru_notes[d][ch_idx].any()) {
                pending_thru_offs_[d][ch_idx] |= ph->thru_notes[d][ch_idx];
                ph->thru_notes[d][ch_idx].reset();
                out_had_thru = true;
            }
        }
        for (unsigned t = 0; t < track_count; ++t) {
            for (int k = 0; k < 128; ++k) {
                const uint8_t entry = ph->held[t][size_t(k)];
                if ((entry & 0x1fu) == ch_1based) {
                    const bool echoed = (entry & 0x80u) != 0;
                    ph->held[t][size_t(k)] = 0;
                    on_release(t, k, echoed);
                }
            }
        }
        reclaim_if_empty(*ph);
    }

    template <typename SendFn>
    void drain_pending_thru_offs(SendFn&& send_off) {
        for (unsigned d = 0; d < 2u; ++d) {
            for (unsigned ch_idx = 0; ch_idx < 16u; ++ch_idx) {
                auto& bs = pending_thru_offs_[d][ch_idx];
                if (!bs.any()) continue;
                for (int k = 0; k < 128; ++k) {
                    if (bs.test(size_t(k)) && send_off(d, ch_idx + 1u, k)) {
                        bs.reset(size_t(k));
                    }
                }
            }
        }
    }

    void clear_active() {
        for (auto& slot : slots_) {
            slot.used = false;
            slot.address[0] = '\0';
            for (auto& row : slot.held) row.fill(0);
            for (auto& dest : slot.thru_notes)
                for (auto& bs : dest) bs.reset();
        }
    }

    void clear() {
        clear_active();
        for (auto& dest : pending_thru_offs_)
            for (auto& bs : dest) bs.reset();
    }

    size_t used_slot_count() const {
        size_t n = 0;
        for (const auto& slot : slots_) {
            if (slot.used) ++n;
        }
        return n;
    }

private:
    struct PortHeld {
        char address[64] {};
        bool used = false;
        // Low 5 bits: 1-based MIDI channel (1..16; 0 = not held); bit 7 (0x80): echoed to MIDI track.
        std::array<std::array<uint8_t, 128>, track_count> held {};
        // Indexed by MidiPort (0 External, 1 Usb) -> 16 MIDI channels -> 128 keys.
        std::array<std::array<std::bitset<128>, 16>, 2> thru_notes {};
    };

    static std::string_view normalize_address(std::string_view address) {
        return address.substr(0, sizeof(PortHeld::address) - 1);
    }

    PortHeld* find(std::string_view address, bool create) {
        const std::string_view norm = normalize_address(address);
        PortHeld* free_slot = nullptr;
        for (auto& slot : slots_) {
            if (slot.used && norm == slot.address) return &slot;
            if (!slot.used && !free_slot) free_slot = &slot;
        }
        if (!create || !free_slot) return nullptr;
        if (!norm.empty()) std::memcpy(free_slot->address, norm.data(), norm.size());
        free_slot->address[norm.size()] = '\0';
        free_slot->used = true;
        for (auto& row : free_slot->held) row.fill(0);
        for (auto& dest : free_slot->thru_notes)
            for (auto& bs : dest) bs.reset();
        return free_slot;
    }

    static void reclaim_if_empty(PortHeld& ph) {
        if (!ph.used) return;
        for (const auto& dest : ph.thru_notes) {
            for (const auto& bs : dest) {
                if (bs.any()) return;
            }
        }
        for (const auto& row : ph.held) {
            for (uint8_t entry : row) {
                if (entry != 0) return;
            }
        }
        ph.used = false;
        ph.address[0] = '\0';
    }

    std::array<PortHeld, max_tracked_ports> slots_ {};
    // Pending individual Thru Note-Offs per destination (0 External, 1 AllUsb) x 16 channels x 128 keys.
    std::array<std::array<std::bitset<128>, 16>, 2> pending_thru_offs_ {};
};

} // namespace melodee
