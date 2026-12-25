// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_ini.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdlib>

namespace melodee::controllers {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string to_lower(std::string_view s) {
    std::string out(s.size(), '\0');
    for (size_t i = 0; i < s.size(); ++i) out[i] = char(std::tolower(static_cast<unsigned char>(s[i])));
    return out;
}

bool parse_int(std::string_view s, int& out) {
    s = trim(s);
    if (s.empty()) return false;
    std::string tmp(s);
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(tmp.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end != '\0' || v < INT_MIN || v > INT_MAX) return false;
    out = int(v);
    return true;
}

bool parse_bool(std::string_view s, bool& out) {
    const std::string low = to_lower(trim(s));
    if (low == "1" || low == "true" || low == "yes" || low == "on") { out = true; return true; }
    if (low == "0" || low == "false" || low == "no" || low == "off") { out = false; return true; }
    return false;
}

std::vector<std::string> split_csv(std::string_view s) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t comma = s.find(',', pos);
        const std::string_view part = trim(comma == std::string_view::npos ? s.substr(pos) : s.substr(pos, comma - pos));
        if (!part.empty()) out.emplace_back(part);
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return out;
}

std::vector<std::string_view> split_dots(std::string_view s) {
    std::vector<std::string_view> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t dot = s.find('.', pos);
        out.push_back(dot == std::string_view::npos ? s.substr(pos) : s.substr(pos, dot - pos));
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    return out;
}

PortSpec& find_or_add_port(ControllerConfig& cfg, const std::string& role) {
    for (auto& p : cfg.ports) {
        if (p.role == role) return p;
    }
    cfg.ports.push_back({role, {}, -1, false});
    return cfg.ports.back();
}

} // namespace

bool is_allowed_control(std::string_view control) {
    static constexpr std::string_view kAllowed[] = {
        "play", "play_continue", "stop", "record", "sample_record", "overdub",
        "quantize", "rec_quantize", "capture", "metronome", "loop", "tap_tempo",
        "bank_next", "undo", "redo", "panic", "back", "wheel_push", "minus", "plus",
    };
    for (std::string_view a : kAllowed) {
        if (control == a) return true;
    }
    return false;
}

bool is_safe_controller_id(std::string_view id) {
    if (id.empty() || id.size() > 64) return false;
    for (char ch : id) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (!(std::isalnum(u) || ch == '_' || ch == '-')) return false;
    }
    return true;
}

bool is_safe_driver_filename(std::string_view filename) {
    if (filename.empty() || filename.size() > 128) return false;
    if (filename.find('/') != std::string_view::npos || filename.find('\\') != std::string_view::npos) return false;
    if (filename.find("..") != std::string_view::npos) return false;
    if (filename.front() == '.') return false;
    for (char ch : filename) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (!(std::isalnum(u) || ch == '_' || ch == '-' || ch == '.')) return false;
    }
    return filename.size() > 3 && filename.substr(filename.size() - 3) == ".so";
}

int decode_relative_encoder(EncoderMode mode, uint8_t value) {
    const int v = int(value & 0x7fu);
    switch (mode) {
    case EncoderMode::RelTwos:
        if (v == 0 || v == 64) return 0;
        return (v < 64) ? v : (v - 128);
    case EncoderMode::RelSignBit: {
        const int mag = v & 0x3f;
        if (mag == 0) return 0;
        return (v & 0x40) ? -mag : mag;
    }
    case EncoderMode::RelBinOffset:
        return v - 64;
    case EncoderMode::Abs:
        return 0;
    }
    return 0;
}

bool parse_controller_ini(std::string_view text, std::string_view dir, std::string_view default_id,
                          ControllerConfig& out, std::string& error) {
    out = {};
    out.dir = std::string(dir);
    out.id = std::string(default_id);
    out.name = std::string(default_id);

    enum class SectionKind { None, Controller, Port, Mapping };
    SectionKind sec_kind = SectionKind::None;
    std::string sec_port_role;
    int sec_mapping_idx = -1;

    size_t pos = 0;
    unsigned line_no = 0;
    while (pos <= text.size()) {
        ++line_no;
        const size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        line = trim(line);
        if (nl == std::string_view::npos) pos = text.size() + 1;
        else pos = nl + 1;

        if (line.empty() || line.front() == '#' || line.front() == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            const std::string_view header = trim(line.substr(1, line.size() - 2));
            if (to_lower(header) == "controller") {
                sec_kind = SectionKind::Controller;
                continue;
            }
            const auto parts = split_dots(header);
            if (parts.size() == 2 && to_lower(parts[0]) == "port" && !parts[1].empty()) {
                sec_kind = SectionKind::Port;
                sec_port_role = to_lower(parts[1]);
                find_or_add_port(out, sec_port_role);
                continue;
            }
            if (parts.size() == 4 && (to_lower(parts[0]) == "cc" || to_lower(parts[0]) == "note")) {
                ControlMapping m;
                m.trigger = (to_lower(parts[0]) == "cc") ? MappingTrigger::Cc : MappingTrigger::Note;
                m.role = to_lower(parts[1]);
                const std::string ch_s = to_lower(parts[2]);
                if (ch_s == "any" || ch_s == "*" || ch_s == "0") {
                    m.channel = 0;
                } else {
                    int ch = 0;
                    if (!parse_int(ch_s, ch) || ch < 1 || ch > 16) {
                        error = "invalid channel on line " + std::to_string(line_no);
                        return false;
                    }
                    m.channel = ch;
                }
                int num = 0;
                if (!parse_int(parts[3], num) || num < 0 || num > 127) {
                    error = "invalid CC/note number on line " + std::to_string(line_no);
                    return false;
                }
                m.number = uint8_t(num);
                out.mappings.push_back(std::move(m));
                sec_kind = SectionKind::Mapping;
                sec_mapping_idx = int(out.mappings.size()) - 1;
                continue;
            }
            error = "unknown section [" + std::string(header) + "] on line " + std::to_string(line_no);
            return false;
        }

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            error = "expected key=value on line " + std::to_string(line_no);
            return false;
        }
        const std::string key = to_lower(trim(line.substr(0, eq)));
        const std::string_view val = trim(line.substr(eq + 1));

        if (sec_kind == SectionKind::Controller) {
            if (key == "api_version") {
                if (!parse_int(val, out.api_version)) {
                    error = "invalid api_version on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "id") {
                if (!is_safe_controller_id(val)) {
                    error = "unsafe controller id on line " + std::to_string(line_no);
                    return false;
                }
                out.id = std::string(val);
            } else if (key == "name") {
                if (!val.empty()) out.name = std::string(val);
            } else if (key == "driver") {
                if (!val.empty()) {
                    if (!is_safe_driver_filename(val)) {
                        error = "unsafe driver filename on line " + std::to_string(line_no);
                        return false;
                    }
                    out.driver = std::string(val);
                }
            } else {
                error = "unknown key '" + key + "' in [controller] on line " + std::to_string(line_no);
                return false;
            }
        } else if (sec_kind == SectionKind::Port) {
            auto& p = find_or_add_port(out, sec_port_role);
            if (key == "match") {
                p.match = split_csv(val);
            } else if (key == "fallback_index") {
                int idx = -1;
                if (!parse_int(val, idx)) {
                    error = "invalid fallback_index on line " + std::to_string(line_no);
                    return false;
                }
                p.fallback_index = idx;
            } else if (key == "consume") {
                if (!parse_bool(val, p.consume)) {
                    error = "invalid consume bool on line " + std::to_string(line_no);
                    return false;
                }
            } else {
                error = "unknown key '" + key + "' in [port." + sec_port_role + "] on line " + std::to_string(line_no);
                return false;
            }
        } else if (sec_kind == SectionKind::Mapping && sec_mapping_idx >= 0) {
            auto& m = out.mappings[size_t(sec_mapping_idx)];
            if (key == "action") {
                const std::string low = to_lower(val);
                if (low == "knob_turn") m.action = MappingAction::KnobTurn;
                else if (low == "knob_set") m.action = MappingAction::KnobSet;
                else if (low == "wheel") m.action = MappingAction::Wheel;
                else if (low == "shift") m.action = MappingAction::Shift;
                else if (low == "press") m.action = MappingAction::Press;
                else {
                    error = "unknown action '" + std::string(val) + "' on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "index") {
                int idx = 0;
                if (!parse_int(val, idx) || idx < 0 || idx > 127) {
                    error = "invalid index on line " + std::to_string(line_no);
                    return false;
                }
                m.index = idx;
            } else if (key == "mode") {
                const std::string low = to_lower(val);
                if (low == "abs") m.mode = EncoderMode::Abs;
                else if (low == "rel_twos") m.mode = EncoderMode::RelTwos;
                else if (low == "rel_signbit") m.mode = EncoderMode::RelSignBit;
                else if (low == "rel_bin_offset") m.mode = EncoderMode::RelBinOffset;
                else {
                    error = "unknown encoder mode '" + std::string(val) + "' on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "fine") {
                if (!parse_bool(val, m.fine)) {
                    error = "invalid fine bool on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "shift") {
                if (!parse_bool(val, m.shift)) {
                    error = "invalid shift bool on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "layer") {
                m.layer = to_lower(val);
            } else if (key == "control") {
                const std::string low = to_lower(val);
                if (!is_allowed_control(low)) {
                    error = "disallowed control '" + std::string(val) + "' on line " + std::to_string(line_no);
                    return false;
                }
                m.control = low;
            } else {
                error = "unknown key '" + key + "' in mapping on line " + std::to_string(line_no);
                return false;
            }
        } else {
            error = "key '" + key + "' outside section on line " + std::to_string(line_no);
            return false;
        }
    }

    if (out.api_version != 1) {
        error = "unsupported or missing api_version (expected 1)";
        return false;
    }
    if (!is_safe_controller_id(out.id)) {
        error = "unsafe or missing controller id";
        return false;
    }
    if (out.ports.empty()) {
        error = "controller.ini must define at least one [port.<role>] section";
        return false;
    }
    for (const auto& m : out.mappings) {
        bool role_found = false;
        for (const auto& p : out.ports) {
            if (p.role == m.role) { role_found = true; break; }
        }
        if (!role_found) {
            error = "mapping references unknown port role '" + m.role + "'";
            return false;
        }
        if (m.action == MappingAction::None) {
            error = "mapping section missing action=";
            return false;
        }
        if (m.action == MappingAction::KnobTurn && m.mode == EncoderMode::Abs) {
            error = "knob_turn mapping requires a relative mode (rel_twos, rel_signbit, or rel_bin_offset)";
            return false;
        }
        if (m.action == MappingAction::Press && m.control.empty()) {
            error = "press mapping missing control=";
            return false;
        }
    }
    return true;
}

} // namespace melodee::controllers
