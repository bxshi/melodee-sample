// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_host.h"
#include <quickjs.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace melodee::controllers {
namespace {

uint64_t monotonic_ms() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

template <size_t N>
void copy_cstr(char (&dst)[N], std::string_view src) {
    const size_t len = std::min(src.size(), N - 1);
    if (len > 0) std::memcpy(dst, src.data(), len);
    dst[len] = '\0';
}

static constexpr const char* kSupportedPressControls[] = {
    "wheel_push", "minus", "plus", "play", "stop", "play_continue",
    "record", "sample_record", "overdub", "loop", "undo", "redo",
    "quantize", "rec_quantize", "capture", "tap_tempo", "metronome",
    "panic", "bank_next", "back",
};

int press_control_index(std::string_view ctl) {
    for (size_t i = 0; i < std::size(kSupportedPressControls); ++i) {
        if (ctl == kSupportedPressControls[i]) return int(i);
    }
    return -1;
}

std::string ports_signature(const std::unordered_map<std::string, MatchedPort>& matched) {
    std::vector<std::string> parts;
    parts.reserve(matched.size());
    for (const auto& [role, mp] : matched) {
        parts.push_back(role + "=" + mp.input_address + "|" + mp.output_address);
    }
    std::sort(parts.begin(), parts.end());
    std::string sig;
    for (const auto& p : parts) {
        sig += p;
        sig += ';';
    }
    return sig;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool read_file_text(const std::filesystem::path& path, std::string& out, size_t max_bytes) {
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz > max_bytes) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return out.size() <= max_bytes;
}

bool safe_relative_entry(const std::string& entry) {
    if (entry.empty() || entry[0] == '/') return false;
    std::filesystem::path p(entry);
    if (p.is_absolute()) return false;
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

bool path_within_dir(const std::filesystem::path& file, const std::filesystem::path& dir) {
    auto d_it = dir.begin();
    auto f_it = file.begin();
    for (; d_it != dir.end(); ++d_it, ++f_it) {
        if (f_it == file.end() || *d_it != *f_it) return false;
    }
    return f_it != file.end();
}

std::string js_to_string(JSContext* ctx, JSValueConst val) {
    const char* cstr = JS_ToCString(ctx, val);
    if (!cstr) return {};
    std::string out(cstr);
    JS_FreeCString(ctx, cstr);
    return out;
}

std::string js_exception_string(JSContext* ctx) {
    JSValue ex = JS_GetException(ctx);
    std::string msg = js_to_string(ctx, ex);
    JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
    if (JS_IsException(stack)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
    } else if (!JS_IsUndefined(stack) && !JS_IsNull(stack)) {
        std::string st = js_to_string(ctx, stack);
        if (!st.empty()) msg += "\n" + st;
    }
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, ex);
    return msg;
}

bool get_prop_string(JSContext* ctx, JSValueConst obj, const char* key, std::string& out) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    bool ok = JS_IsString(v);
    if (ok) out = js_to_string(ctx, v);
    JS_FreeValue(ctx, v);
    return ok;
}

bool get_prop_int(JSContext* ctx, JSValueConst obj, const char* key, int& out) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    bool ok = false;
    if (JS_IsNumber(v)) {
        int32_t n = 0;
        if (JS_ToInt32(ctx, &n, v) == 0) {
            out = int(n);
            ok = true;
        }
    }
    JS_FreeValue(ctx, v);
    return ok;
}

bool get_prop_bool(JSContext* ctx, JSValueConst obj, const char* key, bool& out) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    bool ok = !JS_IsUndefined(v) && !JS_IsNull(v);
    if (ok) {
        int b = JS_ToBool(ctx, v);
        if (b >= 0) out = (b != 0);
        else ok = false;
    }
    JS_FreeValue(ctx, v);
    return ok;
}

bool parse_manifest_json(const std::filesystem::path& dir, const std::string& json_text, ControllerManifest& out) {
    JSRuntime* rt = JS_NewRuntime();
    if (!rt) return false;
    JS_SetMemoryLimit(rt, 2 * 1024 * 1024);
    JSContext* ctx = JS_NewContext(rt);
    if (!ctx) {
        JS_FreeRuntime(rt);
        return false;
    }

    bool ok = false;
    const std::string filename = (dir / "controller.json").string();
    JSValue root = JS_ParseJSON(ctx, json_text.c_str(), json_text.size(), filename.c_str());
    if (!JS_IsException(root) && JS_IsObject(root)) {
        ControllerManifest m;
        m.dir = dir.string();
        int api = 0;
        if (get_prop_int(ctx, root, "api_version", api) && api == 1 &&
            get_prop_string(ctx, root, "id", m.id) && !m.id.empty()) {
            m.api_version = api;
            if (!get_prop_string(ctx, root, "name", m.name) || m.name.empty()) m.name = m.id;
            std::string entry;
            if (get_prop_string(ctx, root, "entry", entry) && !entry.empty()) m.entry = entry;
            else m.entry = "driver.js";

            if (safe_relative_entry(m.entry)) {
                m.entry_path = (dir / m.entry).string();

                // ports: { "<role>": { "match": [...], "fallback_index": N }, ... }
                JSValue ports = JS_GetPropertyStr(ctx, root, "ports");
                if (JS_IsObject(ports) && !JS_IsNull(ports)) {
                    JSPropertyEnum* props = nullptr;
                    uint32_t prop_count = 0;
                    if (JS_GetOwnPropertyNames(ctx, &props, &prop_count, ports, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
                        for (uint32_t i = 0; i < prop_count; ++i) {
                            const char* role_cstr = JS_AtomToCString(ctx, props[i].atom);
                            if (!role_cstr) continue;
                            std::string role(role_cstr);
                            JS_FreeCString(ctx, role_cstr);

                            JSValue spec = JS_GetProperty(ctx, ports, props[i].atom);
                            if (JS_IsObject(spec) && !JS_IsNull(spec)) {
                                PortRule rule;
                                JSValue match = JS_GetPropertyStr(ctx, spec, "match");
                                if (JS_IsArray(ctx, match)) {
                                    JSValue len_v = JS_GetPropertyStr(ctx, match, "length");
                                    uint32_t len = 0;
                                    JS_ToUint32(ctx, &len, len_v);
                                    JS_FreeValue(ctx, len_v);
                                    for (uint32_t k = 0; k < len; ++k) {
                                        JSValue item = JS_GetPropertyUint32(ctx, match, k);
                                        if (JS_IsString(item)) {
                                            std::string sub = js_to_string(ctx, item);
                                            if (!sub.empty()) rule.match.push_back(std::move(sub));
                                        }
                                        JS_FreeValue(ctx, item);
                                    }
                                }
                                JS_FreeValue(ctx, match);
                                int fb = -1;
                                if (get_prop_int(ctx, spec, "fallback_index", fb)) rule.fallback_index = fb;
                                m.ports.emplace(std::move(role), std::move(rule));
                            }
                            JS_FreeValue(ctx, spec);
                        }
                        for (uint32_t i = 0; i < prop_count; ++i) JS_FreeAtom(ctx, props[i].atom);
                        js_free(ctx, props);
                    }
                }
                JS_FreeValue(ctx, ports);

                // consume_ports: [ "daw", "plugin", ... ]
                JSValue consume = JS_GetPropertyStr(ctx, root, "consume_ports");
                if (JS_IsArray(ctx, consume)) {
                    JSValue len_v = JS_GetPropertyStr(ctx, consume, "length");
                    uint32_t len = 0;
                    JS_ToUint32(ctx, &len, len_v);
                    JS_FreeValue(ctx, len_v);
                    for (uint32_t k = 0; k < len; ++k) {
                        JSValue item = JS_GetPropertyUint32(ctx, consume, k);
                        if (JS_IsString(item)) m.consume_ports.push_back(js_to_string(ctx, item));
                        JS_FreeValue(ctx, item);
                    }
                }
                JS_FreeValue(ctx, consume);

                // config: arbitrary JSON object -> serialized back for instance's JSContext
                JSValue cfg = JS_GetPropertyStr(ctx, root, "config");
                if (JS_IsObject(cfg) && !JS_IsNull(cfg)) {
                    JSValue str = JS_JSONStringify(ctx, cfg, JS_UNDEFINED, JS_UNDEFINED);
                    if (!JS_IsException(str) && JS_IsString(str)) {
                        m.config_json = js_to_string(ctx, str);
                    } else if (JS_IsException(str)) {
                        JS_FreeValue(ctx, JS_GetException(ctx));
                    }
                    JS_FreeValue(ctx, str);
                }
                JS_FreeValue(ctx, cfg);

                out = std::move(m);
                ok = true;
            }
        }
    } else if (JS_IsException(root)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
    }

    JS_FreeValue(ctx, root);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return ok;
}

bool port_matches_all(const PortInfo& p, const std::vector<std::string>& needles) {
    if (needles.empty()) return false;
    bool in_name = true;
    for (const auto& sub : needles) {
        if (!contains_icase(p.name, sub)) { in_name = false; break; }
    }
    if (in_name) return true;
    if (p.card.empty()) return false;
    const std::string combined = p.card + " " + p.name;
    for (const auto& sub : needles) {
        if (!contains_icase(combined, sub)) return false;
    }
    return true;
}

bool port_matches_device(const PortInfo& p, const std::string& first_needle) {
    if (first_needle.empty()) return false;
    if (contains_icase(p.name, first_needle)) return true;
    if (!p.card.empty() && contains_icase(p.card, first_needle)) return true;
    return false;
}

constexpr size_t kMaxManifestBytes = 64 * 1024;
constexpr size_t kMaxScriptBytes = 512 * 1024;

std::string match_explicit(const PortRule& rule, const std::vector<PortInfo>& open_ports, bool want_input) {
    auto dir_ok = [want_input](const PortInfo& p) {
        return !p.surface && (want_input ? p.input : p.output);
    };
    for (const auto& p : open_ports) {
        if (dir_ok(p) && port_matches_all(p, rule.match)) return p.address;
    }
    return {};
}

std::string match_fallback(const PortRule& rule, const std::vector<PortInfo>& open_ports,
                           bool want_input, const std::vector<std::string>& used) {
    if (rule.fallback_index < 0 || rule.match.empty()) return {};
    auto dir_ok = [want_input](const PortInfo& p) {
        return !p.surface && (want_input ? p.input : p.output);
    };
    std::vector<std::string> candidates;
    for (const auto& p : open_ports) {
        if (dir_ok(p) && port_matches_device(p, rule.match[0])) candidates.push_back(p.address);
    }
    if (size_t(rule.fallback_index) >= candidates.size()) return {};
    const auto& picked = candidates[size_t(rule.fallback_index)];
    if (std::find(used.begin(), used.end(), picked) != used.end()) return {};
    return picked;
}

bool extract_midi_bytes(JSContext* ctx, JSValueConst val, MidiPacket& out) {
    out.size = 0;
    size_t byte_offset = 0, byte_len = 0, bytes_per_element = 0;
    JSValue abuf = JS_GetTypedArrayBuffer(ctx, val, &byte_offset, &byte_len, &bytes_per_element);
    if (!JS_IsException(abuf)) {
        size_t total = 0;
        const uint8_t* ptr = JS_GetArrayBuffer(ctx, &total, abuf);
        bool ok = ptr != nullptr && byte_len > 0 && byte_len <= out.bytes.size() &&
                  byte_offset <= total && byte_len <= total - byte_offset;
        if (ok) {
            std::memcpy(out.bytes.data(), ptr + byte_offset, byte_len);
            out.size = unsigned(byte_len);
        }
        JS_FreeValue(ctx, abuf);
        return ok;
    }
    JS_FreeValue(ctx, JS_GetException(ctx));

    if (!JS_IsArray(ctx, val)) return false;
    JSValue len_v = JS_GetPropertyStr(ctx, val, "length");
    uint32_t len = 0;
    if (JS_ToUint32(ctx, &len, len_v) != 0) {
        JS_FreeValue(ctx, len_v);
        return false;
    }
    JS_FreeValue(ctx, len_v);
    if (len == 0 || len > out.bytes.size()) return false;
    for (uint32_t i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, val, i);
        int32_t b = 0;
        if (JS_ToInt32(ctx, &b, item) != 0) {
            JS_FreeValue(ctx, item);
            return false;
        }
        JS_FreeValue(ctx, item);
        out.bytes[i] = uint8_t(b & 0xff);
    }
    out.size = unsigned(len);
    return true;
}

JSValue build_state_object(JSContext* ctx, const HostState& s) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "trackIndex", JS_NewInt32(ctx, s.track_index));
    JS_SetPropertyStr(ctx, obj, "trackName", JS_NewString(ctx, s.track_name.c_str()));
    JS_SetPropertyStr(ctx, obj, "trackColor", JS_NewUint32(ctx, s.track_color));
    JS_SetPropertyStr(ctx, obj, "pageName", JS_NewString(ctx, s.page_name.c_str()));
    JS_SetPropertyStr(ctx, obj, "stageName", JS_NewString(ctx, s.stage_name.c_str()));
    JS_SetPropertyStr(ctx, obj, "bpm", JS_NewFloat64(ctx, s.bpm));
    JS_SetPropertyStr(ctx, obj, "playing", JS_NewBool(ctx, s.playing ? 1 : 0));
    JS_SetPropertyStr(ctx, obj, "recording", JS_NewBool(ctx, s.recording ? 1 : 0));
    JS_SetPropertyStr(ctx, obj, "shift", JS_NewBool(ctx, s.shift ? 1 : 0));
    JS_SetPropertyStr(ctx, obj, "padBank", JS_NewInt32(ctx, s.pad_bank));
    JS_SetPropertyStr(ctx, obj, "knobMode", JS_NewString(ctx, s.knob_mode.c_str()));
    JS_SetPropertyStr(ctx, obj, "touchedKnob", JS_NewInt32(ctx, s.touched_knob));
    JS_SetPropertyStr(ctx, obj, "touchedAgeMs", JS_NewUint32(ctx, s.touched_age_ms));

    JSValue knobs = JS_NewArray(ctx);
    for (uint32_t i = 0; i < s.knobs.size(); ++i) {
        const auto& k = s.knobs[i];
        JSValue ko = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, ko, "index", JS_NewInt32(ctx, k.index));
        JS_SetPropertyStr(ctx, ko, "label", JS_NewString(ctx, k.label.c_str()));
        JS_SetPropertyStr(ctx, ko, "shortLabel", JS_NewString(ctx, k.short_label.c_str()));
        JS_SetPropertyStr(ctx, ko, "value", JS_NewString(ctx, k.value.c_str()));
        JS_SetPropertyStr(ctx, ko, "fill", JS_NewFloat64(ctx, double(k.fill)));
        JS_SetPropertyStr(ctx, ko, "bipolar", JS_NewBool(ctx, k.bipolar ? 1 : 0));
        JS_SetPropertyStr(ctx, ko, "active", JS_NewBool(ctx, k.active ? 1 : 0));
        JS_SetPropertyUint32(ctx, knobs, i, ko);
    }
    JS_SetPropertyStr(ctx, obj, "knobs", knobs);

    JSValue mixer = JS_NewArray(ctx);
    for (uint32_t i = 0; i < s.mixer_levels.size(); ++i) {
        JS_SetPropertyUint32(ctx, mixer, i, JS_NewInt32(ctx, int32_t(s.mixer_levels[i])));
    }
    JS_SetPropertyStr(ctx, obj, "mixerLevels", mixer);

    JSValue pads = JS_NewArray(ctx);
    for (uint32_t i = 0; i < s.pads.size(); ++i) {
        const auto& p = s.pads[i];
        JSValue po = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, po, "index", JS_NewInt32(ctx, p.index));
        JS_SetPropertyStr(ctx, po, "active", JS_NewBool(ctx, p.active ? 1 : 0));
        JS_SetPropertyStr(ctx, po, "populated", JS_NewBool(ctx, p.populated ? 1 : 0));
        JS_SetPropertyStr(ctx, po, "muted", JS_NewBool(ctx, p.muted ? 1 : 0));
        JS_SetPropertyStr(ctx, po, "color", JS_NewUint32(ctx, p.color));
        JS_SetPropertyUint32(ctx, pads, i, po);
    }
    JS_SetPropertyStr(ctx, obj, "pads", pads);

    return obj;
}

} // namespace

// ---------------------------------------------------------------- helpers

bool contains_icase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    const std::string h = to_lower_ascii(haystack);
    const std::string n = to_lower_ascii(needle);
    return h.find(n) != std::string::npos;
}

std::unordered_map<std::string, MatchedPort> match_ports(
    const ControllerManifest& manifest, const std::vector<PortInfo>& open_ports) {
    std::unordered_map<std::string, MatchedPort> out;
    std::vector<std::string> roles;
    roles.reserve(manifest.ports.size());
    for (const auto& [role, rule] : manifest.ports) {
        (void)rule;
        roles.push_back(role);
    }
    std::sort(roles.begin(), roles.end());

    std::vector<std::string> used_inputs;
    std::vector<std::string> used_outputs;

    // Pass 1: explicit match rules (all substrings).
    for (const auto& role : roles) {
        const auto& rule = manifest.ports.at(role);
        MatchedPort mp;
        mp.input_address = match_explicit(rule, open_ports, true);
        mp.output_address = match_explicit(rule, open_ports, false);
        if (!mp.input_address.empty()) used_inputs.push_back(mp.input_address);
        if (!mp.output_address.empty()) used_outputs.push_back(mp.output_address);
        out.emplace(role, std::move(mp));
    }

    // Pass 2: fallback_index only for still-unmatched directions, never stealing a port already matched by another role.
    for (const auto& role : roles) {
        const auto& rule = manifest.ports.at(role);
        auto& mp = out.at(role);
        if (mp.input_address.empty()) {
            mp.input_address = match_fallback(rule, open_ports, true, used_inputs);
            if (!mp.input_address.empty()) used_inputs.push_back(mp.input_address);
        }
        if (mp.output_address.empty()) {
            mp.output_address = match_fallback(rule, open_ports, false, used_outputs);
            if (!mp.output_address.empty()) used_outputs.push_back(mp.output_address);
        }
    }
    return out;
}

std::vector<ControllerManifest> discover_controllers(const std::string& controllers_dir) {
    std::vector<ControllerManifest> out;
    if (controllers_dir.empty()) return out;
    std::error_code ec;
    if (!std::filesystem::is_directory(controllers_dir, ec)) return out;

    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(controllers_dir, ec)) {
        if (entry.is_directory(ec)) dirs.push_back(entry.path());
    }
    std::sort(dirs.begin(), dirs.end());

    std::vector<std::string> seen_ids;
    for (const auto& dir : dirs) {
        const auto manifest_path = dir / "controller.json";
        if (!std::filesystem::is_regular_file(manifest_path, ec)) continue;
        std::string text;
        if (!read_file_text(manifest_path, text, kMaxManifestBytes)) continue;
        ControllerManifest m;
        if (!parse_manifest_json(dir, text, m)) continue;
        if (std::find(seen_ids.begin(), seen_ids.end(), m.id) != seen_ids.end()) continue;
        ec.clear();
        const auto canon_dir = std::filesystem::canonical(dir, ec);
        if (ec) continue;
        const auto canon_entry = std::filesystem::canonical(m.entry_path, ec);
        if (ec || !path_within_dir(canon_entry, canon_dir)) continue;
        if (!std::filesystem::is_regular_file(canon_entry, ec)) continue;
        m.entry_path = canon_entry.string();
        seen_ids.push_back(m.id);
        out.push_back(std::move(m));
    }
    return out;
}

bool state_differs(const HostState& a, const HostState& b) {
    if (a.track_index != b.track_index || a.track_name != b.track_name || a.track_color != b.track_color ||
        a.page_name != b.page_name || a.stage_name != b.stage_name ||
        std::lround(a.bpm * 10.0) != std::lround(b.bpm * 10.0) ||
        a.playing != b.playing || a.recording != b.recording || a.shift != b.shift ||
        a.pad_bank != b.pad_bank || a.knob_mode != b.knob_mode || a.touched_knob != b.touched_knob) {
        return true;
    }
    for (size_t i = 0; i < a.knobs.size(); ++i) {
        const auto& ka = a.knobs[i];
        const auto& kb = b.knobs[i];
        if (ka.index != kb.index || ka.label != kb.label || ka.short_label != kb.short_label ||
            ka.value != kb.value || ka.bipolar != kb.bipolar || ka.active != kb.active ||
            std::lround(ka.fill * 1000.0f) != std::lround(kb.fill * 1000.0f)) {
            return true;
        }
    }
    if (a.mixer_levels != b.mixer_levels) return true;
    for (size_t i = 0; i < a.pads.size(); ++i) {
        const auto& pa = a.pads[i];
        const auto& pb = b.pads[i];
        if (pa.index != pb.index || pa.active != pb.active || pa.populated != pb.populated ||
            pa.muted != pb.muted || pa.color != pb.color) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- Instance

struct ControllerHost::Instance {
    struct MidiListener {
        std::string role;
        JSValue fn = JS_UNDEFINED;
    };
    struct Timer {
        int id = 0;
        uint64_t period_ms = 100;
        uint64_t next_ms = 0;
        JSValue fn = JS_UNDEFINED;
    };

    ControllerHost* host = nullptr;
    uint64_t seq = 0;
    uint64_t min_pkt_seq = 0;
    ControllerManifest manifest;
    std::unordered_map<std::string, MatchedPort> matched;
    std::unordered_map<std::string, std::vector<std::string>> input_to_roles;
    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;

    std::vector<JSValue> on_connect;
    std::vector<JSValue> on_disconnect;
    std::vector<JSValue> on_state;
    std::vector<MidiListener> on_midi;
    std::vector<Timer> timers;
    int next_timer_id = 1;
    int last_timer_id = 0;

    static constexpr size_t max_listeners_per_event = 64;
    static constexpr size_t max_timers = 32;
    static constexpr uint64_t js_call_budget_ms = 50;
    static constexpr uint64_t js_startup_budget_ms = 100;
    static constexpr uint64_t js_tick_budget_ms = 60;

    static bool can_start_callback(uint64_t tick_deadline, bool ran_any_in_tick) {
        if (tick_deadline == 0 || !ran_any_in_tick) return true;
        return monotonic_ms() + js_call_budget_ms <= tick_deadline;
    }

    bool state_sent = false;
    bool state_pending = false;
    size_t state_resume_idx = 0;
    size_t midi_resume_idx = 0;
    HostState last_state;
    HostState pending_state;
    bool starting = false;
    std::vector<OutboundMidi> staged_out;
    std::vector<Action> staged_actions;
    std::vector<Notice> staged_notices;
    bool connected = false;
    bool faulted = false;
    uint64_t call_deadline_ms = 0;
    bool held_shift = false;
    uint32_t held_press_mask = 0;

    void fault_startup_limit() {
        if (!faulted) {
            faulted = true;
            release_held_controls();
            host->emit_log(manifest.id, "startup emission limit exceeded; rejecting controller");
        }
        call_deadline_ms = 1;
    }

    void release_staging_buffers() {
        std::vector<OutboundMidi>().swap(staged_out);
        std::vector<Action>().swap(staged_actions);
        std::vector<Notice>().swap(staged_notices);
    }

    void emit_outbound(const OutboundMidi& msg) {
        if (starting) {
            if (staged_out.size() >= max_outbound) {
                fault_startup_limit();
                return;
            }
            staged_out.push_back(msg);
        } else {
            host->enqueue_outbound(msg);
        }
    }

    void emit_action(const Action& a) {
        if (starting) {
            if (a.is_release()) {
                for (size_t i = staged_actions.size(); i-- > 0;) {
                    const auto& e = staged_actions[i];
                    if (e.kind == a.kind &&
                        (a.kind == Action::Kind::Shift || std::strcmp(e.control, a.control) == 0)) {
                        if (!e.down) return;
                        break;
                    }
                }
            }
            if (a.kind == Action::Kind::KnobTurn && !staged_actions.empty()) {
                auto& prev = staged_actions.back();
                const bool same_dir = (prev.delta > 0 && a.delta > 0) || (prev.delta < 0 && a.delta < 0);
                if (same_dir && prev.kind == Action::Kind::KnobTurn && prev.index == a.index &&
                    prev.fine == a.fine && std::strcmp(prev.layer, a.layer) == 0) {
                    prev.delta += a.delta;
                    return;
                }
            }
            if (staged_actions.size() >= max_actions) {
                fault_startup_limit();
                return;
            }
            staged_actions.push_back(a);
        } else {
            host->enqueue_action(a);
        }
    }

    void emit_notice(std::string_view text) {
        if (text.empty()) return;
        if (starting) {
            if (staged_notices.size() >= max_notices) {
                fault_startup_limit();
                return;
            }
            Notice n;
            copy_cstr(n.text, text);
            staged_notices.push_back(n);
        } else {
            host->enqueue_notice(text);
        }
    }

    bool listens_to_role(const std::string& role) const {
        if (faulted) return false;
        for (const auto& l : on_midi) {
            if (l.role == role || l.role == "*") return true;
        }
        return false;
    }

    void release_held_controls() {
        if (starting) {
            held_shift = false;
            held_press_mask = 0;
            return;
        }
        if (!host) return;
        if (held_shift) {
            held_shift = false;
            Action a;
            a.kind = Action::Kind::Shift;
            a.down = false;
            host->enqueue_action(a);
        }
        if (held_press_mask) {
            for (size_t i = 0; i < std::size(kSupportedPressControls); ++i) {
                if ((held_press_mask >> i) & 1u) {
                    Action a;
                    a.kind = Action::Kind::Press;
                    copy_cstr(a.control, kSupportedPressControls[i]);
                    a.down = false;
                    host->enqueue_action(a);
                }
            }
            held_press_mask = 0;
        }
    }

    void free_callbacks() {
        if (!ctx) return;
        for (auto& v : on_connect) JS_FreeValue(ctx, v);
        for (auto& v : on_disconnect) JS_FreeValue(ctx, v);
        for (auto& v : on_state) JS_FreeValue(ctx, v);
        for (auto& l : on_midi) JS_FreeValue(ctx, l.fn);
        for (auto& t : timers) JS_FreeValue(ctx, t.fn);
        on_connect.clear();
        on_disconnect.clear();
        on_state.clear();
        on_midi.clear();
        timers.clear();
    }

    static int interrupt_handler(JSRuntime*, void* opaque) {
        auto* self = static_cast<Instance*>(opaque);
        if (!self || self->call_deadline_ms == 0) return 0;
        if (monotonic_ms() >= self->call_deadline_ms) {
            if (!self->faulted) {
                self->faulted = true;
                self->release_held_controls();
                self->host->routing_dirty_ = true;
                self->host->emit_log(self->manifest.id, "script execution timed out; disabling controller");
                if (!self->starting) {
                    self->host->enqueue_notice(self->manifest.id + ": disabled after script timeout");
                }
            }
            return 1;
        }
        return 0;
    }

    struct CallBudget {
        Instance* self = nullptr;
        uint64_t prev_deadline = 0;
        explicit CallBudget(Instance* inst, uint64_t budget_ms = js_call_budget_ms) : self(inst) {
            if (self) {
                prev_deadline = self->call_deadline_ms;
                const uint64_t deadline = monotonic_ms() + budget_ms;
                self->call_deadline_ms = (prev_deadline == 0) ? deadline : std::min(prev_deadline, deadline);
            }
        }
        ~CallBudget() {
            if (self) self->call_deadline_ms = prev_deadline;
        }
    };

    ~Instance() { teardown(); }

    void teardown() {
        if (!ctx) return;
        if (rt) JS_UpdateStackTop(rt);
        if (connected && !faulted) {
            connected = false;
            CallBudget teardown_budget(this, js_call_budget_ms);
            const size_t count = on_disconnect.size();
            for (size_t i = 0; i < count && i < on_disconnect.size() && !faulted; ++i) {
                JSValue fn = JS_DupValue(ctx, on_disconnect[i]);
                call_fn(fn, 0, nullptr, "onDisconnect");
                JS_FreeValue(ctx, fn);
            }
            pump_jobs();
        } else {
            connected = false;
        }
        release_held_controls();
        release_staging_buffers();
        starting = false;
        free_callbacks();
        JS_FreeContext(ctx);
        ctx = nullptr;
        if (rt) {
            JS_FreeRuntime(rt);
            rt = nullptr;
        }
    }

    bool pump_jobs(uint64_t tick_deadline = 0, bool* ran_any = nullptr) {
        if (!rt || faulted) return true;
        CallBudget budget(this);
        JSContext* job_ctx = nullptr;
        for (int n = 0; n < 64 && !faulted; ++n) {
            if (!JS_IsJobPending(rt)) break;
            if (!can_start_callback(tick_deadline, ran_any ? *ran_any : false)) return false;
            if (ran_any) *ran_any = true;
            int res = JS_ExecutePendingJob(rt, &job_ctx);
            if (res == 0) break;
            if (res < 0 && job_ctx) {
                if (faulted) JS_FreeValue(job_ctx, JS_GetException(job_ctx));
                else host->emit_log(manifest.id, "job exception: " + js_exception_string(job_ctx));
                break;
            }
        }
        return true;
    }

    void call_fn(JSValueConst fn, int argc, JSValueConst* argv, const char* where) {
        if (!ctx || faulted || !JS_IsFunction(ctx, fn)) return;
        CallBudget budget(this);
        JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, argc, argv);
        if (JS_IsException(r)) {
            if (faulted) JS_FreeValue(ctx, JS_GetException(ctx));
            else host->emit_log(manifest.id, std::string(where) + " exception: " + js_exception_string(ctx));
        }
        JS_FreeValue(ctx, r);
    }

    static Instance* self_of(JSContext* ctx) {
        return static_cast<Instance*>(JS_GetContextOpaque(ctx));
    }

    static JSValue js_on_connect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc >= 1 && JS_IsFunction(ctx, argv[0])) {
            if (self->on_connect.size() >= max_listeners_per_event) {
                return JS_ThrowRangeError(ctx, "onConnect listener limit exceeded");
            }
            self->on_connect.push_back(JS_DupValue(ctx, argv[0]));
        }
        return JS_UNDEFINED;
    }

    static JSValue js_on_disconnect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc >= 1 && JS_IsFunction(ctx, argv[0])) {
            if (self->on_disconnect.size() >= max_listeners_per_event) {
                return JS_ThrowRangeError(ctx, "onDisconnect listener limit exceeded");
            }
            self->on_disconnect.push_back(JS_DupValue(ctx, argv[0]));
        }
        return JS_UNDEFINED;
    }

    static JSValue js_on_state(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc >= 1 && JS_IsFunction(ctx, argv[0])) {
            if (self->on_state.size() >= max_listeners_per_event) {
                return JS_ThrowRangeError(ctx, "onState listener limit exceeded");
            }
            self->on_state.push_back(JS_DupValue(ctx, argv[0]));
        }
        return JS_UNDEFINED;
    }

    static JSValue js_on_midi(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc >= 2 && JS_IsString(argv[0]) && JS_IsFunction(ctx, argv[1])) {
            if (self->on_midi.size() >= max_listeners_per_event) {
                return JS_ThrowRangeError(ctx, "onMidi listener limit exceeded");
            }
            self->on_midi.push_back({js_to_string(ctx, argv[0]), JS_DupValue(ctx, argv[1])});
            self->host->routing_dirty_ = true;
        }
        return JS_UNDEFINED;
    }

    static JSValue js_send_midi(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc < 2 || !JS_IsString(argv[0])) return JS_FALSE;
        const std::string role = js_to_string(ctx, argv[0]);
        auto it = self->matched.find(role);
        if (it == self->matched.end() || it->second.output_address.empty()) return JS_FALSE;

        OutboundMidi out;
        copy_cstr(out.address, it->second.output_address);
        if (!extract_midi_bytes(ctx, argv[1], out.packet)) {
            if (!self->faulted) self->host->emit_log(self->manifest.id, "sendMidi(" + role + "): invalid or >256-byte payload");
            return JS_FALSE;
        }
        if (self->faulted) return JS_FALSE;
        self->emit_outbound(out);
        return JS_TRUE;
    }

    static JSValue js_action(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc < 1 || !JS_IsString(argv[0])) return JS_UNDEFINED;
        const std::string name = js_to_string(ctx, argv[0]);
        JSValueConst arg = argc >= 2 ? argv[1] : JS_UNDEFINED;
        Action a;
        int press_idx = -1;
        if (name == "knob_turn") {
            a.kind = Action::Kind::KnobTurn;
            copy_cstr(a.layer, "page");
            if (JS_IsObject(arg)) {
                get_prop_int(ctx, arg, "index", a.index);
                get_prop_int(ctx, arg, "delta", a.delta);
                get_prop_bool(ctx, arg, "fine", a.fine);
                std::string layer;
                if (get_prop_string(ctx, arg, "layer", layer)) copy_cstr(a.layer, layer);
            }
        } else if (name == "knob_set") {
            a.kind = Action::Kind::KnobSet;
            copy_cstr(a.layer, "page");
            if (JS_IsObject(arg)) {
                get_prop_int(ctx, arg, "index", a.index);
                get_prop_int(ctx, arg, "value", a.value);
                get_prop_bool(ctx, arg, "fine", a.fine);
                std::string layer;
                if (get_prop_string(ctx, arg, "layer", layer)) copy_cstr(a.layer, layer);
            }
        } else if (name == "wheel") {
            a.kind = Action::Kind::Wheel;
            if (JS_IsObject(arg)) {
                get_prop_int(ctx, arg, "delta", a.delta);
                get_prop_bool(ctx, arg, "shift", a.shift);
            }
        } else if (name == "press") {
            a.kind = Action::Kind::Press;
            a.down = true;
            std::string ctl;
            if (JS_IsObject(arg)) {
                get_prop_string(ctx, arg, "control", ctl);
                get_prop_bool(ctx, arg, "down", a.down);
            }
            if (self->faulted) return JS_UNDEFINED;
            press_idx = press_control_index(ctl);
            if (press_idx < 0) {
                self->host->emit_log(self->manifest.id, "unknown press control: " + ctl);
                return JS_UNDEFINED;
            }
            copy_cstr(a.control, kSupportedPressControls[size_t(press_idx)]);
        } else if (name == "shift") {
            a.kind = Action::Kind::Shift;
            if (JS_IsObject(arg)) {
                get_prop_bool(ctx, arg, "held", a.down);
            }
        } else {
            if (!self->faulted) self->host->emit_log(self->manifest.id, "unknown action: " + name);
            return JS_UNDEFINED;
        }
        // Re-check faulted after JS property reads so a getter timeout cannot record held state after cleanup.
        if (self->faulted) return JS_UNDEFINED;
        if (a.kind == Action::Kind::Press && press_idx >= 0) {
            const uint32_t bit = 1u << unsigned(press_idx);
            if (a.down) self->held_press_mask |= bit;
            else self->held_press_mask &= ~bit;
        } else if (a.kind == Action::Kind::Shift) {
            self->held_shift = a.down;
        }
        self->emit_action(a);
        return JS_UNDEFINED;
    }

    static JSValue js_set_interval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_NewInt32(ctx, 0);
        if (self->timers.size() >= max_timers) {
            return JS_ThrowRangeError(ctx, "setInterval timer limit exceeded");
        }
        int64_t ms = 100;
        if (JS_ToInt64(ctx, &ms, argv[0]) != 0) ms = 100;
        uint64_t period = uint64_t(std::max<int64_t>(1, ms));
        const int id = self->next_timer_id++;
        const uint64_t now = self->host->current_now_ms_;
        self->timers.push_back({id, period, now + period, JS_DupValue(ctx, argv[1])});
        return JS_NewInt32(ctx, id);
    }

    static JSValue js_clear_interval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc < 1) return JS_UNDEFINED;
        int32_t id = 0;
        if (JS_ToInt32(ctx, &id, argv[0]) != 0) return JS_UNDEFINED;
        for (auto it = self->timers.begin(); it != self->timers.end(); ++it) {
            if (it->id == int(id)) {
                JS_FreeValue(ctx, it->fn);
                self->timers.erase(it);
                break;
            }
        }
        return JS_UNDEFINED;
    }

    static JSValue js_notice(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        if (argc < 1) return JS_UNDEFINED;
        std::string text = js_to_string(ctx, argv[0]);
        if (self->faulted) return JS_UNDEFINED;
        self->emit_notice(text);
        return JS_UNDEFINED;
    }

    static JSValue js_now_ms(JSContext* ctx, JSValueConst, int, JSValueConst*) {
        auto* self = self_of(ctx);
        uint64_t now = self->host->current_now_ms_;
        if (now == 0) now = monotonic_ms();
        return JS_NewFloat64(ctx, double(now));
    }

    static JSValue js_log(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* self = self_of(ctx);
        std::string msg;
        for (int i = 0; i < argc; ++i) {
            if (i > 0) msg += ' ';
            msg += js_to_string(ctx, argv[i]);
        }
        self->host->emit_log(self->manifest.id, msg);
        return JS_UNDEFINED;
    }

    bool start(ControllerHost* owner, const ControllerManifest& m,
               std::unordered_map<std::string, MatchedPort> ports) {
        host = owner;
        manifest = m;
        matched = std::move(ports);
        for (const auto& [role, mp] : matched) {
            if (!mp.input_address.empty()) {
                input_to_roles[mp.input_address].push_back(role);
            }
        }
        for (auto& [addr, roles] : input_to_roles) {
            std::sort(roles.begin(), roles.end());
            roles.erase(std::unique(roles.begin(), roles.end()), roles.end());
            bool any_consumed = false;
            bool any_unconsumed = false;
            for (const auto& r : roles) {
                const bool is_consumed = std::find(manifest.consume_ports.begin(),
                                                   manifest.consume_ports.end(), r) != manifest.consume_ports.end();
                if (is_consumed) any_consumed = true;
                else any_unconsumed = true;
            }
            if (any_consumed && any_unconsumed) {
                host->emit_log(manifest.id, "shared input " + addr +
                               " maps to both consumed and unconsumed roles; leaving unconsumed");
            }
        }

        std::string source;
        if (!read_file_text(manifest.entry_path, source, kMaxScriptBytes)) {
            host->emit_log(manifest.id, "failed to read entry script: " + manifest.entry_path);
            return false;
        }

        rt = JS_NewRuntime();
        if (!rt) return false;
        JS_SetMemoryLimit(rt, 8 * 1024 * 1024);
        JS_SetMaxStackSize(rt, 256 * 1024);
        JS_SetInterruptHandler(rt, interrupt_handler, this);
        ctx = JS_NewContext(rt);
        if (!ctx) {
            JS_FreeRuntime(rt);
            rt = nullptr;
            return false;
        }
        JS_SetContextOpaque(ctx, this);

        JSValue global = JS_GetGlobalObject(ctx);
        JSValue host_obj = JS_NewObject(ctx);

        JSValue cfg = JS_ParseJSON(ctx, manifest.config_json.c_str(), manifest.config_json.size(), "controller.json#config");
        if (JS_IsException(cfg)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            cfg = JS_NewObject(ctx);
        }
        JS_SetPropertyStr(ctx, host_obj, "config", cfg);
        JS_SetPropertyStr(ctx, host_obj, "onConnect", JS_NewCFunction(ctx, js_on_connect, "onConnect", 1));
        JS_SetPropertyStr(ctx, host_obj, "onDisconnect", JS_NewCFunction(ctx, js_on_disconnect, "onDisconnect", 1));
        JS_SetPropertyStr(ctx, host_obj, "onMidi", JS_NewCFunction(ctx, js_on_midi, "onMidi", 2));
        JS_SetPropertyStr(ctx, host_obj, "onState", JS_NewCFunction(ctx, js_on_state, "onState", 1));
        JS_SetPropertyStr(ctx, host_obj, "sendMidi", JS_NewCFunction(ctx, js_send_midi, "sendMidi", 2));
        JS_SetPropertyStr(ctx, host_obj, "action", JS_NewCFunction(ctx, js_action, "action", 2));
        JS_SetPropertyStr(ctx, host_obj, "setInterval", JS_NewCFunction(ctx, js_set_interval, "setInterval", 2));
        JS_SetPropertyStr(ctx, host_obj, "clearInterval", JS_NewCFunction(ctx, js_clear_interval, "clearInterval", 1));
        JS_SetPropertyStr(ctx, host_obj, "notice", JS_NewCFunction(ctx, js_notice, "notice", 1));
        JS_SetPropertyStr(ctx, host_obj, "nowMs", JS_NewCFunction(ctx, js_now_ms, "nowMs", 0));
        JS_SetPropertyStr(ctx, host_obj, "log", JS_NewCFunction(ctx, js_log, "log", 1));
        JS_SetPropertyStr(ctx, global, "host", host_obj);

        // Minimal console.{log,warn,error} convenience forwarding to host.log.
        JSValue console_obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, console_obj, "log", JS_NewCFunction(ctx, js_log, "log", 1));
        JS_SetPropertyStr(ctx, console_obj, "warn", JS_NewCFunction(ctx, js_log, "warn", 1));
        JS_SetPropertyStr(ctx, console_obj, "error", JS_NewCFunction(ctx, js_log, "error", 1));
        JS_SetPropertyStr(ctx, global, "console", console_obj);
        JS_FreeValue(ctx, global);

        starting = true;
        {
            CallBudget startup_budget(this, js_startup_budget_ms);
            JSValue eval_res = JS_Eval(ctx, source.c_str(), source.size(), manifest.entry_path.c_str(), JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(eval_res)) {
                if (faulted) JS_FreeValue(ctx, JS_GetException(ctx));
                else host->emit_log(manifest.id, "eval exception: " + js_exception_string(ctx));
                JS_FreeValue(ctx, eval_res);
                teardown();
                return false;
            }
            JS_FreeValue(ctx, eval_res);
            pump_jobs();
            if (faulted) {
                teardown();
                return false;
            }

            // Fire onConnect({ ports: { <role>: true/false, ... } })
            connected = true;
            JSValue info = JS_NewObject(ctx);
            JSValue ports_obj = JS_NewObject(ctx);
            for (const auto& [role, mp] : matched) {
                JS_SetPropertyStr(ctx, ports_obj, role.c_str(), JS_NewBool(ctx, mp.matched() ? 1 : 0));
            }
            JS_SetPropertyStr(ctx, info, "ports", ports_obj);
            const size_t connect_count = on_connect.size();
            for (size_t i = 0; i < connect_count && i < on_connect.size() && !faulted; ++i) {
                JSValue fn = JS_DupValue(ctx, on_connect[i]);
                JSValueConst args[1] = {info};
                call_fn(fn, 1, args, "onConnect");
                JS_FreeValue(ctx, fn);
            }
            JS_FreeValue(ctx, info);
            pump_jobs();
            if (faulted) {
                teardown();
                return false;
            }
        }

        starting = false;
        for (const auto& msg : staged_out) host->enqueue_outbound(msg);
        for (const auto& act : staged_actions) host->enqueue_action(act);
        for (const auto& note : staged_notices) host->enqueue_notice(note.text);
        release_staging_buffers();
        return true;
    }

    bool dispatch_midi(const std::string& address, const MidiPacket& packet, uint64_t tick_deadline, bool& ran_any) {
        if (!ctx || faulted || on_midi.empty() || packet.size == 0) {
            midi_resume_idx = 0;
            return true;
        }
        auto it = input_to_roles.find(address);
        if (it == input_to_roles.end() || it->second.empty()) {
            midi_resume_idx = 0;
            return true;
        }
        const auto& roles = it->second;

        auto matched_role_for = [&](const MidiListener& l) -> const std::string* {
            if (l.role == "*") return &roles.front();
            if (std::binary_search(roles.begin(), roles.end(), l.role)) return &l.role;
            return nullptr;
        };

        bool interested = false;
        for (const auto& l : on_midi) {
            if (matched_role_for(l) != nullptr) { interested = true; break; }
        }
        if (!interested) {
            midi_resume_idx = 0;
            return true;
        }

        JSValue abuf = JS_NewArrayBufferCopy(ctx, packet.bytes.data(), packet.size);
        JSValueConst ta_argv[3] = {abuf, JS_NewInt32(ctx, 0), JS_NewInt32(ctx, int32_t(packet.size))};
        JSValue u8 = JS_NewTypedArray(ctx, 3, ta_argv, JS_TYPED_ARRAY_UINT8);
        JS_FreeValue(ctx, abuf);

        // Snapshot listeners by index in case a callback registers another.
        const size_t count = on_midi.size();
        bool completed = true;
        for (size_t i = midi_resume_idx; i < count && i < on_midi.size() && !faulted; ++i) {
            const std::string* role = matched_role_for(on_midi[i]);
            if (role != nullptr) {
                if (!can_start_callback(tick_deadline, ran_any)) {
                    midi_resume_idx = i;
                    completed = false;
                    break;
                }
                ran_any = true;
                JSValue role_v = JS_NewString(ctx, role->c_str());
                JSValue fn = JS_DupValue(ctx, on_midi[i].fn);
                JSValueConst args[2] = {u8, role_v};
                call_fn(fn, 2, args, "onMidi");
                JS_FreeValue(ctx, fn);
                JS_FreeValue(ctx, role_v);
            }
        }
        JS_FreeValue(ctx, u8);
        if (completed) midi_resume_idx = 0;
        return completed;
    }

    bool fire_timers(uint64_t now_ms, uint64_t tick_deadline, bool& ran_any) {
        if (!ctx || faulted || timers.empty()) return true;
        std::vector<int> after_ids;
        std::vector<int> wrap_ids;
        for (const auto& t : timers) {
            if (now_ms >= t.next_ms) {
                if (t.id > last_timer_id) after_ids.push_back(t.id);
                else wrap_ids.push_back(t.id);
            }
        }
        std::sort(after_ids.begin(), after_ids.end());
        std::sort(wrap_ids.begin(), wrap_ids.end());
        after_ids.insert(after_ids.end(), wrap_ids.begin(), wrap_ids.end());

        for (int id : after_ids) {
            if (faulted) break;
            if (!can_start_callback(tick_deadline, ran_any)) return false;
            JSValue fn = JS_UNDEFINED;
            for (auto& t : timers) {
                if (t.id == id && now_ms >= t.next_ms) {
                    // Advance without burst catch-up after long pauses.
                    t.next_ms = now_ms + t.period_ms;
                    last_timer_id = id;
                    fn = JS_DupValue(ctx, t.fn);
                    break;
                }
            }
            if (!JS_IsUndefined(fn)) {
                ran_any = true;
                call_fn(fn, 0, nullptr, "setInterval");
                JS_FreeValue(ctx, fn);
            }
        }
        return true;
    }

    bool push_state(const HostState& state, uint64_t tick_deadline, bool& ran_any) {
        if (!ctx || faulted || on_state.empty()) {
            state_pending = false;
            state_resume_idx = 0;
            return true;
        }
        if (!state_pending) {
            if (state_sent && !state_differs(last_state, state)) return true;
            pending_state = state;
            state_pending = true;
            state_resume_idx = 0;
        }

        JSValue obj = build_state_object(ctx, pending_state);
        const size_t count = on_state.size();
        bool completed = true;
        for (size_t i = state_resume_idx; i < count && i < on_state.size() && !faulted; ++i) {
            if (!can_start_callback(tick_deadline, ran_any)) {
                state_resume_idx = i;
                completed = false;
                break;
            }
            ran_any = true;
            JSValue fn = JS_DupValue(ctx, on_state[i]);
            JSValueConst args[1] = {obj};
            call_fn(fn, 1, args, "onState");
            JS_FreeValue(ctx, fn);
        }
        JS_FreeValue(ctx, obj);
        if (completed) {
            last_state = pending_state;
            state_sent = true;
            state_pending = false;
            state_resume_idx = 0;
        }
        return completed;
    }
};

// ---------------------------------------------------------------- ControllerHost

ControllerHost::ControllerHost() = default;

ControllerHost::~ControllerHost() {
    shutdown();
}

void ControllerHost::set_log_sink(LogSink sink) {
    std::lock_guard<std::mutex> lock(cb_lock_);
    log_sink_ = std::move(sink);
}

void ControllerHost::set_wake_callback(WakeCallback wake) {
    std::lock_guard<std::mutex> lock(cb_lock_);
    wake_cb_ = std::move(wake);
}

void ControllerHost::set_controllers_dir(const std::string& dir) {
    if (dir == controllers_dir_) return;
    controllers_dir_ = dir;
    rescan();
}

void ControllerHost::rescan() {
    shutdown();
    failed_signatures_.clear();
    manifests_ = discover_controllers(controllers_dir_);
    if (ports_known_) {
        update_ports(last_ports_, current_now_ms_);
    }
}

void ControllerHost::update_ports(const std::vector<PortInfo>& open_ports, uint64_t now_ms) {
    current_now_ms_ = now_ms;
    last_ports_ = open_ports;
    ports_known_ = true;

    auto map_same = [](const std::unordered_map<std::string, MatchedPort>& a,
                       const std::unordered_map<std::string, MatchedPort>& b) {
        if (a.size() != b.size()) return false;
        for (const auto& [role, mp] : a) {
            auto it = b.find(role);
            if (it == b.end()) return false;
            if (it->second.input_address != mp.input_address || it->second.output_address != mp.output_address) return false;
        }
        return true;
    };

    bool changed = false;
    // Remove instances whose manifest disappeared or whose matched ports changed/vanished.
    for (auto it = instances_.begin(); it != instances_.end();) {
        const auto m_it = std::find_if(manifests_.begin(), manifests_.end(),
                                       [&](const ControllerManifest& m) { return m.id == (*it)->manifest.id; });
        if (m_it == manifests_.end()) {
            failed_signatures_.erase((*it)->manifest.id);
            it = instances_.erase(it);
            changed = true;
            continue;
        }
        auto now_matched = match_ports(*m_it, open_ports);
        bool any = false;
        for (const auto& [role, mp] : now_matched) {
            (void)role;
            if (mp.matched()) { any = true; break; }
        }
        if (!any || !map_same((*it)->matched, now_matched)) {
            failed_signatures_.erase((*it)->manifest.id);
            it = instances_.erase(it);
            changed = true;
            continue;
        }
        ++it;
    }

    // Clear stale failure entries whose ports vanished or changed.
    for (auto it = failed_signatures_.begin(); it != failed_signatures_.end();) {
        const auto m_it = std::find_if(manifests_.begin(), manifests_.end(),
                                       [&](const ControllerManifest& m) { return m.id == it->first; });
        if (m_it == manifests_.end()) {
            it = failed_signatures_.erase(it);
            continue;
        }
        auto now_matched = match_ports(*m_it, open_ports);
        bool any = false;
        for (const auto& [role, mp] : now_matched) {
            (void)role;
            if (mp.matched()) { any = true; break; }
        }
        if (!any || ports_signature(now_matched) != it->second) {
            it = failed_signatures_.erase(it);
            continue;
        }
        ++it;
    }

    // Attach manifests that now have at least one matched port and no running instance.
    for (const auto& m : manifests_) {
        bool already = std::any_of(instances_.begin(), instances_.end(),
                                   [&](const std::unique_ptr<Instance>& inst) { return inst->manifest.id == m.id; });
        if (already) continue;
        auto matched = match_ports(m, open_ports);
        bool any = false;
        for (const auto& [role, mp] : matched) {
            (void)role;
            if (mp.matched()) { any = true; break; }
        }
        if (!any) continue;

        const std::string sig = ports_signature(matched);
        auto fit = failed_signatures_.find(m.id);
        if (fit != failed_signatures_.end() && fit->second == sig) continue;

        auto inst = std::make_unique<Instance>();
        inst->seq = ++next_instance_seq_;
        inst->min_pkt_seq = in_pkt_seq_.load(std::memory_order_acquire) + 1;
        if (inst->start(this, m, std::move(matched))) {
            instances_.push_back(std::move(inst));
            changed = true;
        } else {
            failed_signatures_[m.id] = sig;
        }
    }

    if (changed || routing_dirty_) {
        routing_dirty_ = false;
        rebuild_routing_tables();
    }
}

void ControllerHost::tick(uint64_t now_ms, const HostState* state) {
    current_now_ms_ = now_ms;
    const uint64_t tick_deadline = monotonic_ms() + Instance::js_tick_budget_ms;
    bool ran_any = false;
    bool budget_ok = true;

    if (const uint64_t ov_seq = inbound_overflow_seq_.exchange(0, std::memory_order_acq_rel)) {
        if (has_in_flight_ && in_flight_.pkt_seq < ov_seq) {
            has_in_flight_ = false;
            in_flight_inst_seq_ = 0;
        }
        for (auto& inst : instances_) {
            inst->midi_resume_idx = 0;
            if (!inst->faulted) inst->release_held_controls();
        }
    }

    // Run all 4 phases in circular order from phase_cursor_ so no phase (including
    // self-replenishing microtask chains) can starve another across ticks.
    for (unsigned p = 0; p < 4 && budget_ok; ++p) {
        const unsigned phase = (phase_cursor_ + p) % 4;
        if (phase == 0) {
            // 1. Drain inbound MIDI queue: dequeue into in_flight_ BEFORE JS dispatch,
            //    tracking stable instance seq across hotplug.
            while (budget_ok) {
                if (!has_in_flight_) {
                    if (!Instance::can_start_callback(tick_deadline, ran_any)) {
                        budget_ok = false;
                        break;
                    }
                    std::lock_guard<std::mutex> lock(in_lock_);
                    if (in_count_ == 0) break;
                    in_flight_ = inbound_[in_head_];
                    in_head_ = (in_head_ + 1) % max_inbound;
                    --in_count_;
                    has_in_flight_ = true;
                    in_flight_inst_seq_ = 0;
                }
                const std::string addr(in_flight_.address);
                bool packet_done = true;
                for (auto& inst : instances_) {
                    if (inst->seq < in_flight_inst_seq_) continue;
                    if (in_flight_.pkt_seq < inst->min_pkt_seq) {
                        in_flight_inst_seq_ = inst->seq + 1;
                        continue;
                    }
                    if (!inst->dispatch_midi(addr, in_flight_.packet, tick_deadline, ran_any)) {
                        in_flight_inst_seq_ = inst->seq;
                        packet_done = false;
                        budget_ok = false;
                        break;
                    }
                    in_flight_inst_seq_ = inst->seq + 1;
                }
                if (packet_done) {
                    has_in_flight_ = false;
                    in_flight_inst_seq_ = 0;
                }
            }
        } else if (phase == 1) {
            // 2. Fire due JS interval timers with fair instance and per-instance timer rotation.
            const size_t n = instances_.size();
            if (n > 0) {
                const size_t start = timer_inst_cursor_ % n;
                for (size_t k = 0; k < n; ++k) {
                    const size_t idx = (start + k) % n;
                    if (!Instance::can_start_callback(tick_deadline, ran_any)) {
                        timer_inst_cursor_ = idx;
                        budget_ok = false;
                        break;
                    }
                    if (!instances_[idx]->fire_timers(now_ms, tick_deadline, ran_any)) {
                        timer_inst_cursor_ = (idx + 1) % n;
                        budget_ok = false;
                        break;
                    }
                }
                if (budget_ok) timer_inst_cursor_ = (start + 1) % n;
            }
        } else if (phase == 2 && state) {
            // 3. Push state diffs to onState listeners with fair instance rotation.
            const size_t n = instances_.size();
            if (n > 0) {
                const size_t start = state_inst_cursor_ % n;
                for (size_t k = 0; k < n; ++k) {
                    const size_t idx = (start + k) % n;
                    if (!Instance::can_start_callback(tick_deadline, ran_any)) {
                        state_inst_cursor_ = idx;
                        budget_ok = false;
                        break;
                    }
                    if (!instances_[idx]->push_state(*state, tick_deadline, ran_any)) {
                        state_inst_cursor_ = idx;
                        budget_ok = false;
                        break;
                    }
                }
                if (budget_ok) state_inst_cursor_ = (start + 1) % n;
            }
        } else if (phase == 3) {
            // 4. Drain pending QuickJS microtasks / jobs with fair instance rotation.
            const size_t n = instances_.size();
            if (n > 0) {
                const size_t start = job_inst_cursor_ % n;
                for (size_t k = 0; k < n; ++k) {
                    const size_t idx = (start + k) % n;
                    auto& inst = instances_[idx];
                    if (!inst->rt || inst->faulted || !JS_IsJobPending(inst->rt)) continue;
                    if (!Instance::can_start_callback(tick_deadline, ran_any)) {
                        job_inst_cursor_ = idx;
                        budget_ok = false;
                        break;
                    }
                    if (!inst->pump_jobs(tick_deadline, &ran_any)) {
                        job_inst_cursor_ = (idx + 1) % n;
                        budget_ok = false;
                        break;
                    }
                }
                if (budget_ok) job_inst_cursor_ = (start + 1) % n;
            }
        }
        if (!budget_ok) {
            phase_cursor_ = (phase + 1) % 4;
        }
    }

    // 5. Clean up newly faulted instances (free callbacks & timers, keep consume_ports claimed).
    for (auto& inst : instances_) {
        if (inst->faulted && (!inst->on_midi.empty() || !inst->timers.empty() || !inst->on_state.empty())) {
            inst->free_callbacks();
            failed_signatures_[inst->manifest.id] = ports_signature(inst->matched);
            routing_dirty_ = true;
        }
    }
    if (routing_dirty_) {
        routing_dirty_ = false;
        rebuild_routing_tables();
    }
}

void ControllerHost::shutdown() {
    instances_.clear();
    routing_dirty_ = false;
    inbound_overflow_seq_.store(0, std::memory_order_relaxed);
    has_in_flight_ = false;
    in_flight_inst_seq_ = 0;
    phase_cursor_ = 0;
    timer_inst_cursor_ = 0;
    state_inst_cursor_ = 0;
    job_inst_cursor_ = 0;
    rebuild_routing_tables();
    std::lock_guard<std::mutex> lock(in_lock_);
    in_head_ = 0;
    in_count_ = 0;
}

size_t ControllerHost::active_count() const {
    size_t n = 0;
    for (const auto& inst : instances_) {
        if (!inst->faulted) ++n;
    }
    return n;
}

std::vector<std::string> ControllerHost::active_ids() const {
    std::vector<std::string> ids;
    ids.reserve(instances_.size());
    for (const auto& inst : instances_) {
        if (!inst->faulted) ids.push_back(inst->manifest.id);
    }
    return ids;
}

void ControllerHost::rebuild_routing_tables() {
    std::vector<std::string> unconsumed;
    std::vector<std::string> consumed;
    std::vector<std::string> watched;
    for (const auto& inst : instances_) {
        for (const auto& [role, mp] : inst->matched) {
            if (mp.input_address.empty()) continue;
            const bool is_consumed = std::find(inst->manifest.consume_ports.begin(),
                                               inst->manifest.consume_ports.end(), role) != inst->manifest.consume_ports.end();
            if (!is_consumed && std::find(unconsumed.begin(), unconsumed.end(), mp.input_address) == unconsumed.end()) {
                unconsumed.push_back(mp.input_address);
            }
        }
    }
    for (const auto& inst : instances_) {
        for (const auto& [role, mp] : inst->matched) {
            if (mp.input_address.empty()) continue;
            const bool is_consumed = std::find(inst->manifest.consume_ports.begin(),
                                               inst->manifest.consume_ports.end(), role) != inst->manifest.consume_ports.end();
            const bool blocked_by_unconsumed = std::find(unconsumed.begin(), unconsumed.end(), mp.input_address) != unconsumed.end();
            if (is_consumed && !blocked_by_unconsumed &&
                std::find(consumed.begin(), consumed.end(), mp.input_address) == consumed.end()) {
                consumed.push_back(mp.input_address);
            }
            if (!inst->faulted && inst->listens_to_role(role) &&
                std::find(watched.begin(), watched.end(), mp.input_address) == watched.end()) {
                watched.push_back(mp.input_address);
            }
        }
    }
    std::lock_guard<std::mutex> lock(route_lock_);
    consumed_inputs_ = std::move(consumed);
    watched_inputs_ = std::move(watched);
}

bool ControllerHost::claims_input(std::string_view address) const {
    std::lock_guard<std::mutex> lock(route_lock_);
    for (const auto& s : consumed_inputs_) {
        if (s == address) return true;
    }
    return false;
}

bool ControllerHost::on_midi(std::string_view address, const MidiPacket& packet) {
    if (!packet.size) return false;
    bool consumed = false;
    bool watched = false;
    {
        std::lock_guard<std::mutex> lock(route_lock_);
        for (const auto& s : consumed_inputs_) {
            if (s == address) { consumed = true; break; }
        }
        for (const auto& s : watched_inputs_) {
            if (s == address) { watched = true; break; }
        }
    }
    if (watched) {
        std::lock_guard<std::mutex> lock(in_lock_);
        const uint64_t seq = in_pkt_seq_.fetch_add(1, std::memory_order_relaxed) + 1;
        if (in_count_ == max_inbound) {
            in_head_ = (in_head_ + 1) % max_inbound;
            --in_count_;
            inbound_overflow_seq_.store(seq, std::memory_order_release);
        }
        const size_t tail = (in_head_ + in_count_) % max_inbound;
        copy_cstr(inbound_[tail].address, address);
        inbound_[tail].packet = packet;
        inbound_[tail].pkt_seq = seq;
        ++in_count_;
    }
    return consumed;
}

bool ControllerHost::pop_outbound(OutboundMidi& out) {
    std::lock_guard<std::mutex> lock(out_lock_);
    if (out_count_ == 0) return false;
    out = outbound_[out_head_];
    out_head_ = (out_head_ + 1) % max_outbound;
    --out_count_;
    return true;
}

bool ControllerHost::pop_action(Action& out) {
    std::lock_guard<std::mutex> lock(out_lock_);
    if (act_count_ == 0) return false;
    out = actions_[act_head_];
    act_head_ = (act_head_ + 1) % max_actions;
    --act_count_;
    return true;
}

bool ControllerHost::pop_notice(Notice& out) {
    std::lock_guard<std::mutex> lock(out_lock_);
    if (notice_count_ == 0) return false;
    out = notices_[notice_head_];
    notice_head_ = (notice_head_ + 1) % max_notices;
    --notice_count_;
    return true;
}

bool ControllerHost::pop_notice(std::string& out) {
    Notice n;
    if (!pop_notice(n)) return false;
    out = n.text;
    return true;
}

bool ControllerHost::has_pending_outbound() const {
    std::lock_guard<std::mutex> lock(out_lock_);
    return out_count_ > 0 || act_count_ > 0;
}

void ControllerHost::enqueue_outbound(const OutboundMidi& msg) {
    {
        std::lock_guard<std::mutex> lock(out_lock_);
        if (out_count_ == max_outbound) {
            out_head_ = (out_head_ + 1) % max_outbound;
            --out_count_;
        }
        const size_t tail = (out_head_ + out_count_) % max_outbound;
        outbound_[tail] = msg;
        ++out_count_;
    }
    WakeCallback wake;
    {
        std::lock_guard<std::mutex> lock(cb_lock_);
        wake = wake_cb_;
    }
    if (wake) wake();
}

void ControllerHost::enqueue_action(const Action& action) {
    {
        std::lock_guard<std::mutex> lock(out_lock_);
        // Deduplicate redundant release edges unless an intervening press/hold exists after them.
        if (action.is_release()) {
            for (size_t i = act_count_; i-- > 0;) {
                const auto& e = actions_[(act_head_ + i) % max_actions];
                if (e.kind == action.kind &&
                    (action.kind == Action::Kind::Shift || std::strcmp(e.control, action.control) == 0)) {
                    if (!e.down) return;
                    break;
                }
            }
        }
        // Coalesce consecutive matching same-direction KnobTurn deltas into the tail entry.
        if (action.kind == Action::Kind::KnobTurn && act_count_ > 0) {
            const size_t last = (act_head_ + act_count_ - 1) % max_actions;
            auto& prev = actions_[last];
            const bool same_dir = (prev.delta > 0 && action.delta > 0) || (prev.delta < 0 && action.delta < 0);
            if (same_dir && prev.kind == Action::Kind::KnobTurn && prev.index == action.index &&
                prev.fine == action.fine && std::strcmp(prev.layer, action.layer) == 0) {
                prev.delta += action.delta;
                return;
            }
        }
        if (act_count_ == max_actions) {
            // Never evict a Shift/Press down=false release edge if any non-release entry exists.
            size_t victim = 0;
            bool found_non_release = false;
            for (size_t i = 0; i < act_count_; ++i) {
                if (!actions_[(act_head_ + i) % max_actions].is_release()) {
                    victim = i;
                    found_non_release = true;
                    break;
                }
            }
            if (!found_non_release) {
                act_head_ = (act_head_ + 1) % max_actions;
                --act_count_;
            } else {
                for (size_t i = victim; i + 1 < act_count_; ++i) {
                    actions_[(act_head_ + i) % max_actions] = actions_[(act_head_ + i + 1) % max_actions];
                }
                --act_count_;
            }
        }
        const size_t tail = (act_head_ + act_count_) % max_actions;
        actions_[tail] = action;
        ++act_count_;
    }
    WakeCallback wake;
    {
        std::lock_guard<std::mutex> lock(cb_lock_);
        wake = wake_cb_;
    }
    if (wake) wake();
}

void ControllerHost::enqueue_notice(std::string_view text) {
    {
        std::lock_guard<std::mutex> lock(out_lock_);
        if (notice_count_ == max_notices) {
            notice_head_ = (notice_head_ + 1) % max_notices;
            --notice_count_;
        }
        const size_t tail = (notice_head_ + notice_count_) % max_notices;
        copy_cstr(notices_[tail].text, text);
        ++notice_count_;
    }
    WakeCallback wake;
    {
        std::lock_guard<std::mutex> lock(cb_lock_);
        wake = wake_cb_;
    }
    if (wake) wake();
}

void ControllerHost::emit_log(const std::string& id, const std::string& message) {
    LogSink sink;
    {
        std::lock_guard<std::mutex> lock(cb_lock_);
        sink = log_sink_;
    }
    if (sink) sink(id, message);
    else std::fprintf(stderr, "melodee: [controller:%s] %s\n", id.c_str(), message.c_str());
}

} // namespace melodee::controllers
