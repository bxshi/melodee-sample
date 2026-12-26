// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_host.h"
#include "melodee/controllers/controller_abi.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace melodee::controllers {
namespace {

std::atomic<uint64_t> g_stage_seq {1};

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

bool prepare_private_dir(const std::filesystem::path& dir) {
    std::error_code ec;
    const auto st = std::filesystem::symlink_status(dir, ec);
    if (!ec && std::filesystem::is_symlink(st)) return false;
    std::filesystem::create_directories(dir, ec);
    if (ec) return false;
    std::filesystem::permissions(dir, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, ec);
    return !ec;
}

std::filesystem::path choose_staging_dir(const std::string& configured) {
    if (!configured.empty()) {
        const std::filesystem::path p(configured);
        if (prepare_private_dir(p)) return p;
    }
    const std::string suffix = "melodee-controllers-" + std::to_string(unsigned(getuid()));
    const std::filesystem::path run_dir = std::filesystem::path("/run") / suffix;
    if (prepare_private_dir(run_dir)) return run_dir;
    const std::filesystem::path tmp_dir = std::filesystem::path("/tmp") / suffix;
    if (prepare_private_dir(tmp_dir)) return tmp_dir;
    return {};
}

void sweep_stale_staged_drivers(const std::filesystem::path& dir) {
    static std::atomic<bool> swept {false};
    if (dir.empty() || swept.exchange(true, std::memory_order_acq_rel)) return;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec) && entry.path().extension() == ".so") {
            std::filesystem::remove(entry.path(), ec);
        }
    }
}

} // namespace

struct ControllerHost::ActiveController {
    ControllerHost* host = nullptr;
    ControllerConfig config;
    std::vector<MatchedPort> ports;
    std::string key;
    uint32_t source_id = 0;
    bool held_shift = false;
    std::vector<std::string> held_controls;

    // Optional Phase 4 native C ABI driver (.so staged off noexec SD card).
    bool initialized = false;
    bool retiring = false;
    std::vector<OutboundMidi> deferred_outbound;
    std::vector<Action> deferred_actions;
    void* dl_handle = nullptr;
    std::string staged_path;
    const MelodeeControllerDriverV1* driver = nullptr;
    void* instance = nullptr;
    MelodeeControllerHostV1 host_api {};

    const MatchedPort* find_role(std::string_view role) const {
        for (const auto& mp : ports) {
            if (mp.role == role) return &mp;
        }
        return nullptr;
    }

    void track_held_shift(bool down) { held_shift = down; }
    void track_held_control(std::string_view ctl, bool down) {
        if (down) {
            if (std::find(held_controls.begin(), held_controls.end(), ctl) == held_controls.end())
                held_controls.emplace_back(ctl);
        } else {
            held_controls.erase(std::remove(held_controls.begin(), held_controls.end(), ctl), held_controls.end());
        }
    }
};

namespace {

int c_send_midi(void* ctx, const char* role, const uint8_t* bytes, uint32_t size) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || ac->retiring || !role || !bytes || size == 0 || size > 256) return 0;
    const auto* mp = ac->find_role(role);
    if (!mp || !mp->output || mp->address.empty()) return 0;
    MidiPacket pkt;
    pkt.size = size;
    std::memcpy(pkt.bytes.data(), bytes, size);
    if (!ac->initialized) {
        OutboundMidi item {};
        copy_cstr(item.address, sizeof(item.address), mp->address);
        item.packet = pkt;
        item.source_id = ac->source_id;
        ac->deferred_outbound.push_back(item);
        return 1;
    }
    return ac->host->enqueue_outbound(mp->address, pkt, ac->source_id) ? 1 : 0;
}

int emit_driver_action(ControllerHost::ActiveController* ac, const Action& a) {
    if (!ac || !ac->host || ac->retiring) return 0;
    if (!ac->initialized) {
        ac->deferred_actions.push_back(a);
        return 1;
    }
    return ac->host->enqueue_action(a) ? 1 : 0;
}

int c_knob_turn(void* ctx, int32_t index, int32_t delta, int32_t fine, const char* layer) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || index < 0 || index > 127 || delta == 0) return 0;
    Action a;
    a.kind = Action::Kind::KnobTurn;
    a.index = index;
    a.delta = std::clamp(int(delta), -127, 127);
    a.fine = (fine != 0);
    a.source_id = ac->source_id;
    if (layer) copy_cstr(a.layer, sizeof(a.layer), layer);
    return emit_driver_action(ac, a);
}

int c_knob_set(void* ctx, int32_t index, int32_t value, const char* layer) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || index < 0 || index > 127) return 0;
    Action a;
    a.kind = Action::Kind::KnobSet;
    a.index = index;
    a.value = std::clamp(int(value), 0, 127);
    a.source_id = ac->source_id;
    if (layer) copy_cstr(a.layer, sizeof(a.layer), layer);
    return emit_driver_action(ac, a);
}

int c_wheel(void* ctx, int32_t delta, int32_t shift) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || delta == 0) return 0;
    Action a;
    a.kind = Action::Kind::Wheel;
    a.delta = std::clamp(int(delta), -127, 127);
    a.shift = (shift != 0);
    a.source_id = ac->source_id;
    return emit_driver_action(ac, a);
}

int c_shift(void* ctx, int32_t down) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || ac->retiring) return 0;
    const bool is_down = (down != 0);
    ac->track_held_shift(is_down);
    Action a;
    a.kind = Action::Kind::Shift;
    a.down = is_down;
    a.source_id = ac->source_id;
    return emit_driver_action(ac, a);
}

int c_press(void* ctx, const char* control, int32_t down) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || ac->retiring || !control || !is_allowed_control(control)) return 0;
    const bool is_down = (down != 0);
    ac->track_held_control(control, is_down);
    Action a;
    a.kind = Action::Kind::Press;
    a.down = is_down;
    a.source_id = ac->source_id;
    copy_cstr(a.control, sizeof(a.control), control);
    return emit_driver_action(ac, a);
}

void c_notice(void* ctx, const char* text) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host || !text || !*text) return;
    ac->host->enqueue_notice(text);
}

uint64_t c_now_ms(void* ctx) {
    auto* ac = static_cast<ControllerHost::ActiveController*>(ctx);
    if (!ac || !ac->host) return 0;
    return ac->host->last_now_ms();
}

void teardown_native_driver(ControllerHost::ActiveController& ac) {
    if (ac.driver && ac.instance) {
        if (ac.driver->on_disconnect) ac.driver->on_disconnect(ac.instance);
        if (ac.driver->destroy) ac.driver->destroy(ac.instance);
    }
    ac.instance = nullptr;
    ac.driver = nullptr;
    if (ac.dl_handle) {
        dlclose(ac.dl_handle);
        ac.dl_handle = nullptr;
    }
    if (!ac.staged_path.empty()) {
        std::error_code ec;
        std::filesystem::remove(ac.staged_path, ec);
        ac.staged_path.clear();
    }
}

bool load_native_driver(ControllerHost::ActiveController& ac, const std::string& staging_dir, std::string& error) {
    if (ac.config.driver.empty()) return true;
    if (!is_safe_controller_id(ac.config.id)) {
        error = "unsafe controller id";
        return false;
    }
    if (!is_safe_driver_filename(ac.config.driver)) {
        error = "unsafe driver filename";
        return false;
    }
    std::error_code ec;
    const auto src_path = std::filesystem::path(ac.config.dir) / ac.config.driver;
    const auto src_st = std::filesystem::symlink_status(src_path, ec);
    if (ec || std::filesystem::is_symlink(src_st) || !std::filesystem::is_regular_file(src_st)) {
        error = "driver file not found";
        return false;
    }
    // Copy off the (potentially noexec exFAT) SD card into a private 0700 staging dir before dlopen().
    const auto stage_root = choose_staging_dir(staging_dir);
    if (stage_root.empty()) {
        error = "failed to prepare staging dir";
        return false;
    }
    sweep_stale_staged_drivers(stage_root);
    const uint64_t seq = g_stage_seq.fetch_add(1, std::memory_order_relaxed);
    const auto staged = stage_root / (ac.config.id + "-" + std::to_string(long(getpid())) + "-" + std::to_string(seq) + ".so");
    std::filesystem::remove(staged, ec);
    ec.clear();
    ac.staged_path = staged.string();
    std::filesystem::copy_file(src_path, staged, std::filesystem::copy_options::none, ec);
    if (ec) {
        error = "failed to stage driver";
        teardown_native_driver(ac);
        return false;
    }
    std::filesystem::permissions(staged,
                                 std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                                     std::filesystem::perms::owner_exec,
                                 std::filesystem::perm_options::replace, ec);
    if (ec) {
        error = "failed to stage driver";
        teardown_native_driver(ac);
        return false;
    }

    ac.dl_handle = dlopen(ac.staged_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!ac.dl_handle) {
        error = "dlopen failed";
        teardown_native_driver(ac);
        return false;
    }
    auto entry = reinterpret_cast<MelodeeControllerEntryFn>(dlsym(ac.dl_handle, "melodee_controller_driver_v1"));
    if (!entry) {
        error = "missing melodee_controller_driver_v1";
        teardown_native_driver(ac);
        return false;
    }
    const MelodeeControllerDriverV1* drv = entry();
    if (!drv || drv->abi_version != MELODEE_CONTROLLER_ABI_VERSION || !drv->create || !drv->destroy) {
        error = "unsupported driver ABI";
        teardown_native_driver(ac);
        return false;
    }
    ac.driver = drv;
    ac.host_api = {};
    ac.host_api.abi_version = MELODEE_CONTROLLER_ABI_VERSION;
    ac.host_api.ctx = &ac;
    ac.host_api.send_midi = &c_send_midi;
    ac.host_api.knob_turn = &c_knob_turn;
    ac.host_api.knob_set = &c_knob_set;
    ac.host_api.wheel = &c_wheel;
    ac.host_api.shift = &c_shift;
    ac.host_api.press = &c_press;
    ac.host_api.notice = &c_notice;
    ac.host_api.now_ms = &c_now_ms;

    ac.instance = drv->create(&ac.host_api);
    if (!ac.instance) {
        ac.deferred_outbound.clear();
        ac.deferred_actions.clear();
        ac.held_shift = false;
        ac.held_controls.clear();
        error = "driver create() returned null";
        teardown_native_driver(ac);
        return false;
    }
    ac.initialized = true;
    for (const auto& m : ac.deferred_outbound) {
        ac.host->enqueue_outbound(m.address, m.packet, m.source_id);
    }
    ac.deferred_outbound.clear();
    for (const auto& a : ac.deferred_actions) {
        ac.host->enqueue_action(a);
    }
    ac.deferred_actions.clear();
    if (drv->on_connect) drv->on_connect(ac.instance);
    return true;
}

MelodeeControllerStateV1 to_c_state(const HostState& s) {
    MelodeeControllerStateV1 out {};
    out.struct_size = uint32_t(sizeof(MelodeeControllerStateV1));
    out.track_index = s.track_index;
    out.track_name = s.track_name.c_str();
    out.track_color = s.track_color;
    out.page_name = s.page_name.c_str();
    out.stage_name = s.stage_name.c_str();
    out.bpm = s.bpm;
    out.playing = s.playing ? 1u : 0u;
    out.recording = s.recording ? 1u : 0u;
    out.shift = s.shift ? 1u : 0u;
    out.pad_bank = s.pad_bank;
    out.knob_mode = s.knob_mode.c_str();
    for (size_t i = 0; i < 8; ++i) {
        const auto& k = s.knobs[i];
        out.knobs[i] = {k.index, k.label.c_str(), k.short_label.c_str(), k.value.c_str(),
                        k.fill, uint8_t(k.bipolar ? 1u : 0u), uint8_t(k.active ? 1u : 0u)};
        out.mixer_levels[i] = s.mixer_levels[i];
    }
    out.touched_knob = s.touched_knob;
    out.touched_age_ms = s.touched_age_ms;
    for (size_t i = 0; i < 16; ++i) {
        const auto& p = s.pads[i];
        out.pads[i] = {p.index, uint8_t(p.populated ? 1u : 0u), uint8_t(p.muted ? 1u : 0u),
                       uint8_t(p.active ? 1u : 0u), p.color};
    }
    return out;
}

} // namespace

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
            (*it)->retiring = true;
            invalidate_pending_actions((*it)->source_id);
            purge_outbound((*it)->source_id);
            teardown_native_driver(**it);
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

        for (auto& mp : matched) {
            if (mp.input) mp.port_gen = bump_port_epoch(mp.address);
        }
        auto ac = std::make_unique<ActiveController>();
        ac->host = this;
        ac->config = cfg;
        ac->ports = std::move(matched);
        ac->key = key;
        ac->source_id = next_source_id_++;

        std::string err;
        if (!load_native_driver(*ac, staging_dir_, err)) {
            purge_source_queues(ac->source_id);
            failed_keys_.push_back(key);
            enqueue_notice(cfg.id + ": " + err);
            continue;
        }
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
            ac.track_held_shift(down);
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
            ac.track_held_control(m.control, down);
            enqueue_action(a);
            break;
        }
        case MappingAction::None:
            break;
        }
    }
}

void ControllerHost::tick(uint64_t now_ms, const HostState* state) {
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
                    if (ac->driver && ac->instance && ac->driver->on_midi) {
                        ac->driver->on_midi(ac->instance, mp.role.c_str(), msg.packet.bytes.data(), msg.packet.size);
                    }
                }
            }
        }
    }
    if (inbound_release_overflow_.exchange(false, std::memory_order_acq_rel)) {
        for (auto& ac : active_) {
            release_held_controls(*ac);
        }
    }

    if (state) {
        const MelodeeControllerStateV1 c_state = to_c_state(*state);
        for (auto& ac : active_) {
            if (ac->driver && ac->instance && ac->driver->on_state) {
                ac->driver->on_state(ac->instance, &c_state);
            }
        }
    }

    for (auto& ac : active_) {
        if (ac->driver && ac->instance && ac->driver->on_tick) {
            ac->driver->on_tick(ac->instance, now_ms);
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
        purge_outbound(ac->source_id);
        teardown_native_driver(*ac);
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

bool ControllerHost::enqueue_outbound(std::string_view address, const MidiPacket& packet, uint32_t source_id) {
    if (address.empty() || !packet.size) return false;
    OutboundMidi item;
    copy_cstr(item.address, sizeof(item.address), address);
    item.packet = packet;
    item.source_id = source_id;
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

void ControllerHost::purge_outbound(uint32_t source_id) {
    if (source_id == 0) return;
    std::lock_guard<std::mutex> lock(outbound_lock_);
    for (size_t i = outbound_.size(); i > 0; --i) {
        if (outbound_.at_offset(i - 1).source_id == source_id) {
            outbound_.erase_at(i - 1);
        }
    }
    outbound_pending_.store(!outbound_.empty(), std::memory_order_release);
}

void ControllerHost::purge_source_queues(uint32_t source_id) {
    if (source_id == 0) return;
    {
        std::lock_guard<std::mutex> lock(action_lock_);
        for (size_t i = actions_.size(); i > 0; --i) {
            if (actions_.at_offset(i - 1).source_id == source_id) {
                actions_.erase_at(i - 1);
            }
        }
    }
    purge_outbound(source_id);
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
