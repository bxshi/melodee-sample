// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_host.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace melodee::controllers {
namespace {

std::string to_lower_copy(std::string_view s) {
    std::string out(s.size(), '\0');
    for (size_t i = 0; i < s.size(); ++i) out[i] = char(std::tolower(static_cast<unsigned char>(s[i])));
    return out;
}

bool contains_ci(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return false;
    const std::string h = to_lower_copy(haystack);
    const std::string n = to_lower_copy(needle);
    return h.find(n) != std::string::npos;
}

void copy_cstr(char* dst, size_t dst_size, std::string_view src) {
    if (!dst || dst_size == 0) return;
    const size_t n = std::min(src.size(), dst_size - 1);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

bool is_release_action(const Action& a) {
    return ((a.kind == Action::Kind::Shift || a.kind == Action::Kind::Press) && !a.down) ||
           a.kind == Action::Kind::ReleaseAll;
}

struct MidiReleaseFlags {
    bool overflow_protect = false;
    bool dedup_release = false;
};

MidiReleaseFlags classify_release_midi(const MidiPacket& p, const std::bitset<128>& button_ccs, bool native_driver) {
    MidiReleaseFlags out;
    if (p.size < 2) return out;
    const uint8_t st = p.bytes[0] & 0xf0u;
    if (st == 0x80u || (st == 0x90u && p.size >= 3 && (p.bytes[2] & 0x7fu) == 0)) {
        out.overflow_protect = true;
        out.dedup_release = true;
        return out;
    }
    if (st == 0xb0u && p.size >= 3) {
        const uint8_t cc = p.bytes[1] & 0x7fu;
        const uint8_t val = p.bytes[2] & 0x7fu;
        if (button_ccs.test(cc) && val < 64u) {
            out.overflow_protect = true;
            out.dedup_release = true;
        } else if (native_driver && val == 0) {
            out.overflow_protect = true;
            out.dedup_release = false;
        }
    }
    return out;
}

bool same_control_press_action(const Action& existing, const Action& release_action) {
    if (existing.source_id != release_action.source_id || existing.kind != release_action.kind || !existing.down) {
        return false;
    }
    return existing.kind == Action::Kind::Shift || std::strcmp(existing.control, release_action.control) == 0;
}

bool same_release_action(const Action& a, const Action& b) {
    if (a.source_id != b.source_id || a.kind != b.kind || a.down != b.down || a.cleanup_only != b.cleanup_only) {
        return false;
    }
    return a.kind == Action::Kind::Shift || std::strcmp(a.control, b.control) == 0;
}

bool same_control_midi_key(const MidiPacket& a, const MidiPacket& b) {
    if (a.size < 2 || b.size < 2) return false;
    const uint8_t ta = a.bytes[0] & 0xf0u;
    const uint8_t tb = b.bytes[0] & 0xf0u;
    const bool a_note = (ta == 0x80u || ta == 0x90u);
    const bool b_note = (tb == 0x80u || tb == 0x90u);
    if (a_note && b_note) {
        return (a.bytes[0] & 0x0fu) == (b.bytes[0] & 0x0fu) &&
               (a.bytes[1] & 0x7fu) == (b.bytes[1] & 0x7fu);
    }
    if (ta == 0xb0u && tb == 0xb0u) {
        return a.bytes[0] == b.bytes[0] &&
               (a.bytes[1] & 0x7fu) == (b.bytes[1] & 0x7fu);
    }
    return false;
}

} // namespace

struct ControllerHost::ActiveController {
    ControllerConfig config;
    std::vector<MatchedPort> ports;
    std::string key;
    uint32_t source_id = 0;
    bool held_shift = false;
    std::vector<std::string> held_controls;
};

ControllerHost::ControllerHost() = default;

ControllerHost::~ControllerHost() {
    shutdown();
}

void ControllerHost::set_wake_callback(std::function<void()> wake) {
    wake_midi_ = std::move(wake);
}

void ControllerHost::set_controllers_dir(const std::string& dir) {
    if (dir == controllers_dir_) return;
    shutdown();
    controllers_dir_ = dir;
    failed_keys_.clear();
    rescan_configs();
}

void ControllerHost::set_staging_dir(const std::string& dir) {
    staging_dir_ = dir;
}

void ControllerHost::rescan_configs() {
    configs_.clear();
    if (controllers_dir_.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(controllers_dir_, ec) || !std::filesystem::is_directory(controllers_dir_, ec)) return;

    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(controllers_dir_, ec)) {
        if (ec) break;
        if (entry.is_directory(ec)) dirs.push_back(entry.path());
    }
    std::sort(dirs.begin(), dirs.end());

    for (const auto& d : dirs) {
        const auto yaml_path = d / "controller.yaml";
        if (!std::filesystem::is_regular_file(yaml_path, ec)) continue;
        std::ifstream f(yaml_path);
        if (!f) continue;
        std::ostringstream ss;
        ss << f.rdbuf();
        ControllerConfig cfg;
        std::string err;
        if (parse_controller_yaml(ss.str(), d.string(), d.filename().string(), cfg, err)) {
            configs_.push_back(std::move(cfg));
        } else {
            enqueue_notice(d.filename().string() + ": " + err);
        }
    }
}

bool ControllerHost::match_ports(const ControllerConfig& cfg, const std::vector<PortInfo>& ports,
                                 std::vector<MatchedPort>& matched) const {
    matched.clear();
    std::vector<const PortInfo*> usable;
    usable.reserve(ports.size());
    for (const auto& p : ports) {
        if (!p.surface && !p.address.empty()) usable.push_back(&p);
    }
    if (usable.empty()) return false;

    std::vector<bool> taken(usable.size(), false);
    std::vector<bool> assigned(cfg.ports.size(), false);
    std::vector<MatchedPort> slots(cfg.ports.size());
    std::string matched_card;

    // Pass 1: resolve explicit match rules across all roles first so matched_card is known.
    for (size_t r = 0; r < cfg.ports.size(); ++r) {
        const auto& spec = cfg.ports[r];
        if (spec.match.empty()) continue;
        for (size_t i = 0; i < usable.size(); ++i) {
            if (taken[i]) continue;
            const auto& p = *usable[i];
            bool hit = false;
            for (const auto& sub : spec.match) {
                if (contains_ci(p.name, sub) || contains_ci(p.card, sub) || contains_ci(p.driver, sub)) {
                    hit = true;
                    break;
                }
            }
            if (!hit) continue;
            taken[i] = true;
            assigned[r] = true;
            if (matched_card.empty() && !p.card.empty()) matched_card = p.card;
            slots[r] = {spec.role, p.address, spec.consume, p.input, p.output, 0};
            break;
        }
    }

    // Pass 2: resolve remaining roles via fallback_index in cfg.ports order.
    for (size_t r = 0; r < cfg.ports.size(); ++r) {
        if (assigned[r]) continue;
        const auto& spec = cfg.ports[r];
        if (spec.fallback_index < 0 || size_t(spec.fallback_index) >= usable.size()) return false;
        const size_t cand_idx = size_t(spec.fallback_index);
        if (taken[cand_idx]) return false;
        const auto& cand = *usable[cand_idx];
        const bool allow_fallback = spec.match.empty() || (!matched_card.empty() && cand.card == matched_card);
        if (!allow_fallback) return false;
        taken[cand_idx] = true;
        assigned[r] = true;
        slots[r] = {spec.role, cand.address, spec.consume, cand.input, cand.output, 0};
    }

    matched = std::move(slots);
    return !matched.empty();
}

std::string ControllerHost::binding_key(const std::string& id, const std::vector<MatchedPort>& matched) {
    std::string k = id;
    for (const auto& m : matched) {
        k.push_back('|');
        k += m.role;
        k.push_back('=');
        k += m.address;
    }
    return k;
}

uint32_t ControllerHost::bump_port_epoch(std::string_view address) {
    const std::string_view norm = address.substr(0, sizeof(PortEntry::address) - 1);
    const uint32_t next_gen = next_port_gen_++;
    for (auto& kv : port_epochs_) {
        if (kv.first == norm) {
            kv.second = next_gen;
            return next_gen;
        }
    }
    port_epochs_.emplace_back(std::string(norm), next_gen);
    return next_gen;
}

uint32_t ControllerHost::current_port_epoch(std::string_view address) const {
    const std::string_view norm = address.substr(0, sizeof(PortEntry::address) - 1);
    for (const auto& kv : port_epochs_) {
        if (kv.first == norm) return kv.second;
    }
    return 0;
}

void ControllerHost::rebuild_midi_port_tables() {
    std::array<PortEntry, 32> next {};
    size_t n = 0;
    for (const auto& ac : active_) {
        for (const auto& mp : ac->ports) {
            if (!mp.input) continue;
            const std::string_view norm = std::string_view(mp.address).substr(0, sizeof(PortEntry::address) - 1);
            size_t slot = n;
            bool exists = false;
            for (size_t i = 0; i < n; ++i) {
                if (norm == next[i].address) {
                    next[i].consume = next[i].consume || mp.consume;
                    next[i].generation = current_port_epoch(norm);
                    slot = i;
                    exists = true;
                    break;
                }
            }
            if (!exists && n < next.size()) {
                copy_cstr(next[n].address, sizeof(next[n].address), norm);
                next[n].used = true;
                next[n].consume = mp.consume;
                next[n].generation = current_port_epoch(norm);
                slot = n;
                ++n;
            }
            if (slot < next.size()) {
                next[slot].native_driver = next[slot].native_driver || !ac->config.driver.empty();
                for (const auto& m : ac->config.mappings) {
                    if (m.trigger == MappingTrigger::Cc && m.role == mp.role &&
                        (m.action == MappingAction::Shift || m.action == MappingAction::Press)) {
                        next[slot].button_ccs.set(m.number & 0x7fu);
                    }
                }
            }
        }
    }
    std::lock_guard<std::mutex> lock(port_table_lock_);
    port_table_ = next;
}

void ControllerHost::invalidate_pending_actions(uint32_t retired_source_id) {
    if (retired_source_id == 0) {
        action_gen_.fetch_add(1u, std::memory_order_acq_rel);
        action_release_overflow_.store(false, std::memory_order_release);
    }
    std::lock_guard<std::mutex> lock(action_lock_);
    for (size_t i = actions_.size(); i > 0; --i) {
        const auto& a = actions_.at_offset(i - 1);
        if (is_release_action(a)) continue;
        if (retired_source_id == 0 || a.source_id == retired_source_id) {
            actions_.erase_at(i - 1);
        }
    }
}

void ControllerHost::release_held_controls(ActiveController& ac) {
    if (ac.held_shift) {
        Action a;
        a.kind = Action::Kind::Shift;
        a.down = false;
        a.cleanup_only = true;
        a.source_id = ac.source_id;
        enqueue_action(a);
        ac.held_shift = false;
    }
    for (const auto& ctl : ac.held_controls) {
        Action a;
        a.kind = Action::Kind::Press;
        a.down = false;
        a.cleanup_only = true;
        a.source_id = ac.source_id;
        copy_cstr(a.control, sizeof(a.control), ctl);
        enqueue_action(a);
    }
    ac.held_controls.clear();
}

void ControllerHost::update_ports(const std::vector<PortInfo>& ports, uint64_t now_ms) {
    last_now_ms_ = now_ms;
    std::vector<std::string> still_present_keys;

    // 1. Remove active controllers whose matched ports disappeared.
    for (auto it = active_.begin(); it != active_.end();) {
        std::vector<MatchedPort> rematched;
        if (!match_ports((*it)->config, ports, rematched) ||
            binding_key((*it)->config.id, rematched) != (*it)->key) {
            for (const auto& mp : (*it)->ports) {
                if (mp.input) bump_port_epoch(mp.address);
            }
            invalidate_pending_actions((*it)->source_id);
            release_held_controls(**it);
            it = active_.erase(it);
        } else {
            still_present_keys.push_back((*it)->key);
            ++it;
        }
    }

    // 2. Activate newly matched configs.
    for (const auto& cfg : configs_) {
        std::vector<MatchedPort> matched;
        if (!match_ports(cfg, ports, matched)) continue;
        const std::string key = binding_key(cfg.id, matched);
        still_present_keys.push_back(key);

        bool already_active = false;
        for (const auto& ac : active_) {
            if (ac->key == key) { already_active = true; break; }
        }
        if (already_active) continue;

        if (std::find(failed_keys_.begin(), failed_keys_.end(), key) != failed_keys_.end()) continue;

        if (!cfg.driver.empty()) {
            failed_keys_.push_back(key);
            enqueue_notice(cfg.id + ": native driver '" + cfg.driver + "' requires native driver support");
            continue;
        }

        for (auto& mp : matched) {
            if (mp.input) mp.port_gen = bump_port_epoch(mp.address);
        }
        auto ac = std::make_unique<ActiveController>();
        ac->config = cfg;
        ac->ports = std::move(matched);
        ac->key = key;
        ac->source_id = next_source_id_++;
        active_.push_back(std::move(ac));
    }

    // 3. Prune failed keys for unplugged controllers so replugging retries cleanly.
    failed_keys_.erase(
        std::remove_if(failed_keys_.begin(), failed_keys_.end(), [&](const std::string& fk) {
            return std::find(still_present_keys.begin(), still_present_keys.end(), fk) == still_present_keys.end();
        }),
        failed_keys_.end());

    active_count_.store(active_.size(), std::memory_order_relaxed);
    rebuild_midi_port_tables();
}

void ControllerHost::dispatch_declarative_midi(ActiveController& ac, std::string_view role, const MidiPacket& packet) {
    if (packet.size < 2) return;
    const uint8_t status = packet.bytes[0];
    const uint8_t msg_type = status & 0xf0u;
    const int channel = int((status & 0x0fu) + 1u);

    MappingTrigger trigger = MappingTrigger::Cc;
    uint8_t number = 0;
    uint8_t value = 0;
    bool note_down = false;

    if (msg_type == 0xb0u && packet.size >= 3) {
        trigger = MappingTrigger::Cc;
        number = packet.bytes[1] & 0x7fu;
        value = packet.bytes[2] & 0x7fu;
    } else if (msg_type == 0x90u && packet.size >= 3) {
        trigger = MappingTrigger::Note;
        number = packet.bytes[1] & 0x7fu;
        value = packet.bytes[2] & 0x7fu;
        note_down = (value > 0);
    } else if (msg_type == 0x80u && packet.size >= 3) {
        trigger = MappingTrigger::Note;
        number = packet.bytes[1] & 0x7fu;
        value = 0;
        note_down = false;
    } else {
        return;
    }

    for (const auto& m : ac.config.mappings) {
        if (m.trigger != trigger || m.role != role || m.number != number) continue;
        if (m.channel != 0 && m.channel != channel) continue;

        Action a;
        a.source_id = ac.source_id;
        copy_cstr(a.layer, sizeof(a.layer), m.layer);

        switch (m.action) {
        case MappingAction::KnobTurn: {
            const int delta = (m.mode == EncoderMode::Abs)
                                  ? 0
                                  : decode_relative_encoder(m.mode, value);
            if (delta == 0) continue;
            a.kind = Action::Kind::KnobTurn;
            a.index = m.index;
            a.delta = delta;
            a.fine = m.fine;
            enqueue_action(a);
            break;
        }
        case MappingAction::KnobSet: {
            a.kind = Action::Kind::KnobSet;
            a.index = m.index;
            a.value = int(value);
            enqueue_action(a);
            break;
        }
        case MappingAction::Wheel: {
            const int delta = (m.mode == EncoderMode::Abs)
                                  ? (int(value) - 64)
                                  : decode_relative_encoder(m.mode, value);
            if (delta == 0) continue;
            a.kind = Action::Kind::Wheel;
            a.delta = delta;
            a.shift = m.shift;
            enqueue_action(a);
            break;
        }
        case MappingAction::Shift: {
            const bool down = (trigger == MappingTrigger::Note) ? note_down : (value >= 64);
            if (down == ac.held_shift) continue;
            ac.held_shift = down;
            a.kind = Action::Kind::Shift;
            a.down = down;
            enqueue_action(a);
            break;
        }
        case MappingAction::Press: {
            const bool down = (trigger == MappingTrigger::Note) ? note_down : (value >= 64);
            const bool was_held = std::find(ac.held_controls.begin(), ac.held_controls.end(), m.control) != ac.held_controls.end();
            if (trigger == MappingTrigger::Cc && down == was_held) continue;
            a.kind = Action::Kind::Press;
            a.down = down;
            copy_cstr(a.control, sizeof(a.control), m.control);
            if (down) {
                if (!was_held) ac.held_controls.push_back(m.control);
            } else {
                ac.held_controls.erase(std::remove(ac.held_controls.begin(), ac.held_controls.end(), m.control),
                                       ac.held_controls.end());
            }
            enqueue_action(a);
            break;
        }
        case MappingAction::None:
            break;
        }
    }
}

void ControllerHost::tick(uint64_t now_ms, const HostState* /*state*/) {
    last_now_ms_ = now_ms;
    InboundMidi msg;
    while (true) {
        {
            std::lock_guard<std::mutex> lock(inbound_lock_);
            if (!inbound_.pop(msg)) break;
        }
        const std::string_view addr(msg.address);
        for (auto& ac : active_) {
            for (const auto& mp : ac->ports) {
                if (mp.input && msg.generation >= mp.port_gen &&
                    std::string_view(mp.address).substr(0, sizeof(InboundMidi::address) - 1) == addr) {
                    dispatch_declarative_midi(*ac, mp.role, msg.packet);
                }
            }
        }
    }
    if (inbound_release_overflow_.exchange(false, std::memory_order_acq_rel)) {
        for (auto& ac : active_) {
            release_held_controls(*ac);
        }
    }
}

void ControllerHost::shutdown() {
    invalidate_pending_actions(0);
    inbound_release_overflow_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(inbound_lock_);
        inbound_.clear();
    }
    for (auto& ac : active_) {
        for (const auto& mp : ac->ports) {
            if (mp.input) bump_port_epoch(mp.address);
        }
        release_held_controls(*ac);
    }
    active_.clear();
    active_count_.store(0, std::memory_order_relaxed);
    rebuild_midi_port_tables();
}

bool ControllerHost::on_midi(std::string_view address, const MidiPacket& packet) {
    if (address.empty() || !packet.size) return false;
    const std::string_view norm = address.substr(0, sizeof(PortEntry::address) - 1);
    bool watched = false;
    bool consume = false;
    uint32_t gen = 0;
    MidiReleaseFlags rel {};
    {
        std::lock_guard<std::mutex> lock(port_table_lock_);
        for (const auto& e : port_table_) {
            if (!e.used) break;
            if (norm == e.address) {
                watched = true;
                consume = e.consume;
                gen = e.generation;
                rel = classify_release_midi(packet, e.button_ccs, e.native_driver);
                break;
            }
        }
    }
    if (!watched) return false;

    InboundMidi item;
    copy_cstr(item.address, sizeof(item.address), address);
    item.packet = packet;
    item.generation = gen;
    item.release = rel.overflow_protect;
    item.dedup_release = rel.dedup_release;
    {
        std::lock_guard<std::mutex> lock(inbound_lock_);
        if (item.dedup_release) {
            for (size_t i = inbound_.size(); i > 0; --i) {
                auto& existing = inbound_.at_offset(i - 1);
                if (existing.generation == item.generation &&
                    std::strcmp(existing.address, item.address) == 0 &&
                    same_control_midi_key(existing.packet, item.packet)) {
                    if (!existing.release) break;
                    existing.packet = item.packet;
                    return consume;
                }
            }
        }
        if (!inbound_.push(item)) {
            // Release-edge protection: evict the oldest non-release packet before discarding a release.
            size_t evict = 0;
            bool found = false;
            for (size_t i = 0; i < inbound_.size(); ++i) {
                if (!inbound_.at_offset(i).release) {
                    evict = i;
                    found = true;
                    break;
                }
            }
            if (found) {
                inbound_.erase_at(evict);
                inbound_.push(item);
            } else if (item.release) {
                inbound_release_overflow_.store(true, std::memory_order_release);
            }
        }
    }
    return consume;
}

bool ControllerHost::enqueue_outbound(std::string_view address, const MidiPacket& packet) {
    if (address.empty() || !packet.size) return false;
    OutboundMidi item;
    copy_cstr(item.address, sizeof(item.address), address);
    item.packet = packet;
    {
        std::lock_guard<std::mutex> lock(outbound_lock_);
        if (!outbound_.push(item)) {
            OutboundMidi dropped;
            outbound_.pop(dropped);
            outbound_.push(item);
        }
        outbound_pending_.store(true, std::memory_order_release);
    }
    if (wake_midi_) wake_midi_();
    return true;
}

bool ControllerHost::enqueue_action(const Action& action) {
    if (action.kind == Action::Kind::None) return false;
    Action stamped = action;
    stamped.generation = action_gen_.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lock(action_lock_);
        if (is_release_action(stamped) && stamped.kind != Action::Kind::ReleaseAll) {
            for (size_t i = actions_.size(); i > 0; --i) {
                const auto& existing = actions_.at_offset(i - 1);
                if (same_control_press_action(existing, stamped)) break;
                if (same_release_action(existing, stamped)) {
                    if (wake_midi_) wake_midi_();
                    return true;
                }
            }
        }
        // Coalesce consecutive same-sign KnobTurn deltas on the same (source_id, index, layer, fine).
        if (stamped.kind == Action::Kind::KnobTurn && !actions_.empty()) {
            auto& back = actions_.at_offset(actions_.size() - 1);
            const bool same_sign = (back.delta > 0 && stamped.delta > 0) || (back.delta < 0 && stamped.delta < 0);
            if (back.kind == Action::Kind::KnobTurn && back.source_id == stamped.source_id &&
                back.index == stamped.index && back.fine == stamped.fine &&
                back.generation == stamped.generation && same_sign && std::strcmp(back.layer, stamped.layer) == 0) {
                back.delta = std::clamp(back.delta + stamped.delta, -127, 127);
                if (wake_midi_) wake_midi_();
                return true;
            }
        }
        if (!actions_.push(stamped)) {
            // Release-edge protection: evict the oldest non-release action rather than dropping a release.
            size_t evict = 0;
            bool found = false;
            for (size_t i = 0; i < actions_.size(); ++i) {
                if (!is_release_action(actions_.at_offset(i))) {
                    evict = i;
                    found = true;
                    break;
                }
            }
            if (found) {
                actions_.erase_at(evict);
                actions_.push(stamped);
            } else if (!is_release_action(stamped)) {
                return false;
            } else {
                action_release_overflow_.store(true, std::memory_order_release);
            }
        }
    }
    if (wake_midi_) wake_midi_();
    return true;
}

bool ControllerHost::enqueue_notice(std::string_view text) {
    if (text.empty()) return false;
    Notice n;
    copy_cstr(n.text, sizeof(n.text), text);
    {
        std::lock_guard<std::mutex> lock(notice_lock_);
        if (!notices_.push(n)) {
            Notice dropped;
            notices_.pop(dropped);
            notices_.push(n);
        }
    }
    if (wake_midi_) wake_midi_();
    return true;
}

bool ControllerHost::pop_outbound(OutboundMidi& out) {
    std::lock_guard<std::mutex> lock(outbound_lock_);
    const bool ok = outbound_.pop(out);
    if (outbound_.empty()) outbound_pending_.store(false, std::memory_order_release);
    return ok;
}

bool ControllerHost::pop_action(Action& out) {
    std::lock_guard<std::mutex> lock(action_lock_);
    const uint32_t gen = action_gen_.load(std::memory_order_acquire);
    while (actions_.pop(out)) {
        if (out.generation == gen || is_release_action(out)) return true;
    }
    if (action_release_overflow_.exchange(false, std::memory_order_acq_rel)) {
        out = Action {};
        out.kind = Action::Kind::ReleaseAll;
        out.down = false;
        out.cleanup_only = true;
        return true;
    }
    return false;
}

bool ControllerHost::pop_notice(Notice& out) {
    std::lock_guard<std::mutex> lock(notice_lock_);
    return notices_.pop(out);
}

bool ControllerHost::has_pending_outbound() const {
    return outbound_pending_.load(std::memory_order_acquire);
}

size_t ControllerHost::active_count() const {
    return active_count_.load(std::memory_order_relaxed);
}

size_t ControllerHost::config_count() const {
    return configs_.size();
}

} // namespace melodee::controllers
