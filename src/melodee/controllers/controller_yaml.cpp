// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_yaml.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdlib>

namespace melodee::controllers {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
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

bool can_start_quote(std::string_view line, size_t i) {
    if (i == 0) return true;
    const char prev = line[i - 1];
    return prev == ' ' || prev == '\t' || prev == ':' || prev == '-' || prev == '[' || prev == ',';
}

// Strip YAML `#` comments outside quotes (only when `#` is at index 0 or preceded by whitespace).
std::string_view strip_yaml_comment(std::string_view line) {
    bool in_single = false;
    bool in_double = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_single) {
            if (ch == '\'') {
                if (i + 1 < line.size() && line[i + 1] == '\'') { ++i; continue; }
                in_single = false;
            }
        } else if (in_double) {
            if (ch == '\\' && i + 1 < line.size()) { ++i; continue; }
            if (ch == '"') in_double = false;
        } else {
            if (ch == '\'' && can_start_quote(line, i)) in_single = true;
            else if (ch == '"' && can_start_quote(line, i)) in_double = true;
            else if (ch == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t')) {
                return line.substr(0, i);
            }
        }
    }
    return line;
}

bool unquote_scalar(std::string_view raw, std::string& out, std::string& error, unsigned line_no) {
    raw = trim(raw);
    if (raw.empty()) {
        out.clear();
        return true;
    }
    if (raw.front() == '\'') {
        if (raw.size() < 2 || raw.back() != '\'') {
            error = "unterminated single-quoted string on line " + std::to_string(line_no);
            return false;
        }
        out.clear();
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\'' && i + 2 < raw.size() && raw[i + 1] == '\'') {
                out.push_back('\'');
                ++i;
            } else if (raw[i] == '\'') {
                error = "unexpected single quote inside scalar on line " + std::to_string(line_no);
                return false;
            } else {
                out.push_back(raw[i]);
            }
        }
        return true;
    }
    if (raw.front() == '"') {
        if (raw.size() < 2 || raw.back() != '"') {
            error = "unterminated double-quoted string on line " + std::to_string(line_no);
            return false;
        }
        out.clear();
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 2 < raw.size()) {
                ++i;
                switch (raw[i]) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(raw[i]); break;
                }
            } else if (raw[i] == '"') {
                error = "unexpected double quote inside scalar on line " + std::to_string(line_no);
                return false;
            } else {
                out.push_back(raw[i]);
            }
        }
        return true;
    }
    out.assign(raw);
    return true;
}

bool parse_flow_list(std::string_view raw, std::vector<std::string>& out, std::string& error, unsigned line_no) {
    raw = trim(raw);
    if (raw.size() < 2 || raw.front() != '[' || raw.back() != ']') {
        error = "invalid inline list syntax on line " + std::to_string(line_no);
        return false;
    }
    out.clear();
    const std::string_view inner = trim(raw.substr(1, raw.size() - 2));
    if (inner.empty()) return true;

    bool in_single = false;
    bool in_double = false;
    bool at_token_start = true;
    size_t start = 0;
    for (size_t i = 0; i <= inner.size(); ++i) {
        const bool at_end = (i == inner.size());
        const char ch = at_end ? '\0' : inner[i];
        if (!at_end) {
            if (in_single) {
                if (ch == '\'') {
                    if (i + 1 < inner.size() && inner[i + 1] == '\'') { ++i; continue; }
                    in_single = false;
                }
                continue;
            }
            if (in_double) {
                if (ch == '\\' && i + 1 < inner.size()) { ++i; continue; }
                if (ch == '"') in_double = false;
                continue;
            }
            if (at_token_start && ch == '\'') { in_single = true; at_token_start = false; continue; }
            if (at_token_start && ch == '"') { in_double = true; at_token_start = false; continue; }
            if (ch != ' ' && ch != '\t' && ch != ',') at_token_start = false;
        }
        if (at_end || ch == ',') {
            if (in_single || in_double) {
                error = "unterminated quote in inline list on line " + std::to_string(line_no);
                return false;
            }
            std::string item;
            if (!unquote_scalar(inner.substr(start, i - start), item, error, line_no)) return false;
            if (!item.empty()) out.push_back(std::move(item));
            start = i + 1;
            at_token_start = true;
        }
    }
    return true;
}

bool split_yaml_kv(std::string_view line, std::string_view& key, std::string_view& val) {
    bool in_single = false;
    bool in_double = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_single) {
            if (ch == '\'') {
                if (i + 1 < line.size() && line[i + 1] == '\'') { ++i; continue; }
                in_single = false;
            }
            continue;
        }
        if (in_double) {
            if (ch == '\\' && i + 1 < line.size()) { ++i; continue; }
            if (ch == '"') in_double = false;
            continue;
        }
        if (ch == '\'' && can_start_quote(line, i)) { in_single = true; continue; }
        if (ch == '"' && can_start_quote(line, i)) { in_double = true; continue; }
        if (ch == ':' && (i + 1 == line.size() || line[i + 1] == ' ' || line[i + 1] == '\t')) {
            key = trim(line.substr(0, i));
            val = (i + 1 < line.size()) ? trim(line.substr(i + 1)) : std::string_view {};
            return !key.empty();
        }
    }
    return false;
}

PortSpec& find_or_add_port(ControllerConfig& cfg, const std::string& role) {
    for (auto& p : cfg.ports) {
        if (p.role == role) return p;
    }
    cfg.ports.push_back({role, {}, -1, false});
    return cfg.ports.back();
}

struct MappingMeta {
    bool has_trigger = false;
    bool has_role = false;
    bool has_number = false;
    unsigned line_no = 0;
};

bool apply_mapping_kv(ControlMapping& m, MappingMeta& meta, std::string_view raw_key, std::string_view raw_val,
                      unsigned line_no, std::string& error) {
    std::string key_str;
    std::string val_str;
    if (!unquote_scalar(raw_key, key_str, error, line_no)) return false;
    if (!unquote_scalar(raw_val, val_str, error, line_no)) return false;
    const std::string key = to_lower(key_str);

    if (key == "trigger") {
        const std::string low = to_lower(val_str);
        if (low == "cc") m.trigger = MappingTrigger::Cc;
        else if (low == "note") m.trigger = MappingTrigger::Note;
        else {
            error = "unknown trigger '" + val_str + "' on line " + std::to_string(line_no);
            return false;
        }
        meta.has_trigger = true;
        return true;
    }
    if (key == "role") {
        const std::string low = to_lower(val_str);
        if (low.empty()) {
            error = "empty role on line " + std::to_string(line_no);
            return false;
        }
        m.role = low;
        meta.has_role = true;
        return true;
    }
    if (key == "channel") {
        const std::string low = to_lower(val_str);
        if (low == "any" || low == "*" || low == "0") {
            m.channel = 0;
            return true;
        }
        int ch = 0;
        if (!parse_int(low, ch) || ch < 1 || ch > 16) {
            error = "invalid channel on line " + std::to_string(line_no);
            return false;
        }
        m.channel = ch;
        return true;
    }
    if (key == "number") {
        int num = 0;
        if (!parse_int(val_str, num) || num < 0 || num > 127) {
            error = "invalid CC/note number on line " + std::to_string(line_no);
            return false;
        }
        m.number = uint8_t(num);
        meta.has_number = true;
        return true;
    }
    if (key == "action") {
        const std::string low = to_lower(val_str);
        if (low == "knob_turn") m.action = MappingAction::KnobTurn;
        else if (low == "knob_set") m.action = MappingAction::KnobSet;
        else if (low == "wheel") m.action = MappingAction::Wheel;
        else if (low == "shift") m.action = MappingAction::Shift;
        else if (low == "press") m.action = MappingAction::Press;
        else {
            error = "unknown action '" + val_str + "' on line " + std::to_string(line_no);
            return false;
        }
        return true;
    }
    if (key == "index") {
        int idx = 0;
        if (!parse_int(val_str, idx) || idx < 0 || idx > 127) {
            error = "invalid index on line " + std::to_string(line_no);
            return false;
        }
        m.index = idx;
        return true;
    }
    if (key == "mode") {
        const std::string low = to_lower(val_str);
        if (low == "abs") m.mode = EncoderMode::Abs;
        else if (low == "rel_twos") m.mode = EncoderMode::RelTwos;
        else if (low == "rel_signbit") m.mode = EncoderMode::RelSignBit;
        else if (low == "rel_bin_offset") m.mode = EncoderMode::RelBinOffset;
        else {
            error = "unknown encoder mode '" + val_str + "' on line " + std::to_string(line_no);
            return false;
        }
        return true;
    }
    if (key == "fine") {
        if (!parse_bool(val_str, m.fine)) {
            error = "invalid fine bool on line " + std::to_string(line_no);
            return false;
        }
        return true;
    }
    if (key == "shift") {
        if (!parse_bool(val_str, m.shift)) {
            error = "invalid shift bool on line " + std::to_string(line_no);
            return false;
        }
        return true;
    }
    if (key == "layer") {
        const std::string low = to_lower(val_str);
        if (!low.empty() && low != "default" && low != "mixer") {
            error = "unknown layer '" + val_str + "' on line " + std::to_string(line_no);
            return false;
        }
        m.layer = low;
        return true;
    }
    if (key == "control") {
        const std::string low = to_lower(val_str);
        if (!is_allowed_control(low)) {
            error = "disallowed control '" + val_str + "' on line " + std::to_string(line_no);
            return false;
        }
        m.control = low;
        return true;
    }
    error = "unknown key '" + key + "' in mapping on line " + std::to_string(line_no);
    return false;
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

bool parse_controller_yaml(std::string_view text, std::string_view dir, std::string_view default_id,
                           ControllerConfig& out, std::string& error) {
    out = {};
    out.dir = std::string(dir);
    out.id = std::string(default_id);
    out.name = std::string(default_id);

    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xef &&
        static_cast<unsigned char>(text[1]) == 0xbb &&
        static_cast<unsigned char>(text[2]) == 0xbf) {
        text.remove_prefix(3);
    }

    enum class Section { Root, Ports, Mappings };
    Section section = Section::Root;

    // Ports section state.
    int port_indent = -1;
    int port_prop_indent = -1;
    std::string current_port_role;
    bool in_match_list = false;

    // Mappings section state.
    int mapping_item_indent = -1;
    int mapping_prop_indent = -1;
    std::vector<MappingMeta> mapping_meta;

    size_t pos = 0;
    unsigned line_no = 0;
    while (pos <= text.size()) {
        ++line_no;
        const size_t nl = text.find('\n', pos);
        std::string_view raw_line = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.remove_suffix(1);
        if (nl == std::string_view::npos) pos = text.size() + 1;
        else pos = nl + 1;

        const std::string_view uncommented = strip_yaml_comment(raw_line);
        if (trim(uncommented).empty()) continue;

        int indent = 0;
        while (size_t(indent) < uncommented.size()) {
            if (uncommented[size_t(indent)] == ' ') {
                ++indent;
            } else if (uncommented[size_t(indent)] == '\t') {
                error = "tab indentation is not allowed in YAML on line " + std::to_string(line_no);
                return false;
            } else {
                break;
            }
        }
        const std::string_view content = trim(uncommented.substr(size_t(indent)));
        if (content == "---" || content == "...") continue;

        const bool is_seq_item = (content == "-" || (content.size() >= 2 && content[0] == '-' && content[1] == ' '));

        // Return to root when indent drops to 0 (except YAML 0-indented sequence items under `mappings:`).
        if (indent == 0 && !(section == Section::Mappings && is_seq_item)) {
            section = Section::Root;
            port_indent = -1;
            port_prop_indent = -1;
            current_port_role.clear();
            in_match_list = false;
            mapping_item_indent = -1;
            mapping_prop_indent = -1;
        }

        if (section == Section::Root) {
            if (indent != 0) {
                error = "unexpected indentation at root level on line " + std::to_string(line_no);
                return false;
            }
            std::string_view raw_key;
            std::string_view raw_val;
            if (!split_yaml_kv(content, raw_key, raw_val)) {
                error = "expected 'key: value' on line " + std::to_string(line_no);
                return false;
            }
            std::string key_str;
            if (!unquote_scalar(raw_key, key_str, error, line_no)) return false;
            const std::string key = to_lower(key_str);

            if (key == "api_version") {
                std::string val_str;
                if (!unquote_scalar(raw_val, val_str, error, line_no) || !parse_int(val_str, out.api_version)) {
                    error = "invalid api_version on line " + std::to_string(line_no);
                    return false;
                }
            } else if (key == "id") {
                std::string val_str;
                if (!unquote_scalar(raw_val, val_str, error, line_no) || !is_safe_controller_id(val_str)) {
                    error = "unsafe controller id on line " + std::to_string(line_no);
                    return false;
                }
                out.id = std::move(val_str);
            } else if (key == "name") {
                std::string val_str;
                if (!unquote_scalar(raw_val, val_str, error, line_no)) return false;
                if (!val_str.empty()) out.name = std::move(val_str);
            } else if (key == "driver") {
                std::string val_str;
                if (!unquote_scalar(raw_val, val_str, error, line_no)) return false;
                if (!val_str.empty()) {
                    if (!is_safe_driver_filename(val_str)) {
                        error = "unsafe driver filename on line " + std::to_string(line_no);
                        return false;
                    }
                    out.driver = std::move(val_str);
                }
            } else if (key == "ports") {
                if (!raw_val.empty()) {
                    error = "ports must be a mapping block on line " + std::to_string(line_no);
                    return false;
                }
                section = Section::Ports;
                port_indent = -1;
                port_prop_indent = -1;
                current_port_role.clear();
                in_match_list = false;
            } else if (key == "mappings") {
                if (!raw_val.empty() && raw_val != "[]") {
                    error = "mappings must be a list block or [] on line " + std::to_string(line_no);
                    return false;
                }
                section = Section::Mappings;
                mapping_item_indent = -1;
                mapping_prop_indent = -1;
            } else {
                error = "unknown key '" + key + "' on line " + std::to_string(line_no);
                return false;
            }
            continue;
        }

        if (section == Section::Ports) {
            if (port_indent < 0) port_indent = indent;
            if (indent < port_indent) {
                error = "invalid indentation in ports on line " + std::to_string(line_no);
                return false;
            }
            if (indent == port_indent) {
                std::string_view raw_key;
                std::string_view raw_val;
                if (!split_yaml_kv(content, raw_key, raw_val) || !raw_val.empty()) {
                    error = "expected '<role>:' under ports on line " + std::to_string(line_no);
                    return false;
                }
                std::string role_str;
                if (!unquote_scalar(raw_key, role_str, error, line_no) || role_str.empty()) {
                    error = "invalid port role on line " + std::to_string(line_no);
                    return false;
                }
                current_port_role = to_lower(role_str);
                find_or_add_port(out, current_port_role);
                port_prop_indent = -1;
                in_match_list = false;
                continue;
            }

            if (current_port_role.empty()) {
                error = "port property before role header on line " + std::to_string(line_no);
                return false;
            }

            auto& p = find_or_add_port(out, current_port_role);

            if (in_match_list && is_seq_item && indent >= port_prop_indent) {
                const std::string_view item_raw = (content.size() > 1) ? trim(content.substr(1)) : std::string_view {};
                std::string item;
                if (!unquote_scalar(item_raw, item, error, line_no)) return false;
                if (!item.empty()) p.match.push_back(std::move(item));
                continue;
            }

            in_match_list = false;
            if (port_prop_indent < 0) port_prop_indent = indent;
            if (indent != port_prop_indent) {
                error = "unexpected indentation in ports." + current_port_role + " on line " + std::to_string(line_no);
                return false;
            }

            std::string_view raw_key;
            std::string_view raw_val;
            if (!split_yaml_kv(content, raw_key, raw_val)) {
                error = "expected 'key: value' in ports." + current_port_role + " on line " + std::to_string(line_no);
                return false;
            }
            std::string key_str;
            if (!unquote_scalar(raw_key, key_str, error, line_no)) return false;
            const std::string key = to_lower(key_str);

            if (key == "match") {
                p.match.clear();
                if (raw_val.empty()) {
                    in_match_list = true;
                } else if (raw_val.front() == '[') {
                    if (!parse_flow_list(raw_val, p.match, error, line_no)) return false;
                } else {
                    std::string single;
                    if (!unquote_scalar(raw_val, single, error, line_no)) return false;
                    if (!single.empty()) p.match.push_back(std::move(single));
                }
            } else if (key == "fallback_index") {
                std::string val_str;
                int idx = -1;
                if (!unquote_scalar(raw_val, val_str, error, line_no) || !parse_int(val_str, idx)) {
                    error = "invalid fallback_index on line " + std::to_string(line_no);
                    return false;
                }
                p.fallback_index = idx;
            } else if (key == "consume") {
                std::string val_str;
                if (!unquote_scalar(raw_val, val_str, error, line_no) || !parse_bool(val_str, p.consume)) {
                    error = "invalid consume bool on line " + std::to_string(line_no);
                    return false;
                }
            } else {
                error = "unknown key '" + key + "' in ports." + current_port_role + " on line " + std::to_string(line_no);
                return false;
            }
            continue;
        }

        if (section == Section::Mappings) {
            if (mapping_item_indent < 0) {
                if (!is_seq_item) {
                    error = "expected '- ' list item under mappings on line " + std::to_string(line_no);
                    return false;
                }
                mapping_item_indent = indent;
            }

            if (is_seq_item && indent == mapping_item_indent) {
                out.mappings.emplace_back();
                mapping_meta.push_back({false, false, false, line_no});
                mapping_prop_indent = -1;

                const std::string_view rest = (content.size() > 1) ? trim(content.substr(1)) : std::string_view {};
                if (!rest.empty()) {
                    std::string_view raw_key;
                    std::string_view raw_val;
                    if (!split_yaml_kv(rest, raw_key, raw_val)) {
                        error = "expected 'key: value' after '-' on line " + std::to_string(line_no);
                        return false;
                    }
                    if (!apply_mapping_kv(out.mappings.back(), mapping_meta.back(), raw_key, raw_val, line_no, error)) {
                        return false;
                    }
                }
                continue;
            }

            if (out.mappings.empty() || indent <= mapping_item_indent) {
                error = "unexpected indentation in mappings on line " + std::to_string(line_no);
                return false;
            }
            if (mapping_prop_indent < 0) mapping_prop_indent = indent;
            if (indent != mapping_prop_indent) {
                error = "inconsistent indentation in mapping on line " + std::to_string(line_no);
                return false;
            }

            std::string_view raw_key;
            std::string_view raw_val;
            if (!split_yaml_kv(content, raw_key, raw_val)) {
                error = "expected 'key: value' in mapping on line " + std::to_string(line_no);
                return false;
            }
            if (!apply_mapping_kv(out.mappings.back(), mapping_meta.back(), raw_key, raw_val, line_no, error)) {
                return false;
            }
            continue;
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
        error = "controller.yaml must define at least one port under ports:";
        return false;
    }
    for (size_t i = 0; i < out.mappings.size(); ++i) {
        const auto& m = out.mappings[i];
        const auto& meta = mapping_meta[i];
        if (!meta.has_trigger) {
            error = "mapping missing trigger on line " + std::to_string(meta.line_no);
            return false;
        }
        if (!meta.has_role) {
            error = "mapping missing role on line " + std::to_string(meta.line_no);
            return false;
        }
        if (!meta.has_number) {
            error = "mapping missing number on line " + std::to_string(meta.line_no);
            return false;
        }
        bool role_found = false;
        for (const auto& p : out.ports) {
            if (p.role == m.role) { role_found = true; break; }
        }
        if (!role_found) {
            error = "mapping references unknown port role '" + m.role + "'";
            return false;
        }
        if (m.action == MappingAction::None) {
            error = "mapping missing action on line " + std::to_string(meta.line_no);
            return false;
        }
        if (m.action == MappingAction::KnobTurn && m.mode == EncoderMode::Abs) {
            error = "knob_turn mapping requires a relative mode (rel_twos, rel_signbit, or rel_bin_offset)";
            return false;
        }
        if (m.action == MappingAction::Press && m.control.empty()) {
            error = "press mapping missing control on line " + std::to_string(meta.line_no);
            return false;
        }
    }
    return true;
}

} // namespace melodee::controllers
