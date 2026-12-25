// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace melodee::controllers {

enum class EncoderMode : uint8_t {
    Abs = 0,          // 0..127 absolute value
    RelTwos = 1,      // 1..63 => +v, 65..127 => v - 128
    RelSignBit = 2,   // bit 6 = direction (0: +, 1: -), bits 0..5 = magnitude
    RelBinOffset = 3, // 64 = center, v - 64 = delta
};

enum class MappingTrigger : uint8_t {
    Cc = 0,
    Note = 1,
};

enum class MappingAction : uint8_t {
    None = 0,
    KnobTurn = 1,
    KnobSet = 2,
    Wheel = 3,
    Shift = 4,
    Press = 5,
};

struct PortSpec {
    std::string role;
    std::vector<std::string> match;
    int fallback_index = -1;
    bool consume = false;
};

struct ControlMapping {
    MappingTrigger trigger = MappingTrigger::Cc;
    std::string role;
    int channel = 0;    // 0 = any (1..16 specific)
    uint8_t number = 0; // CC or note number (0..127)
    MappingAction action = MappingAction::None;
    int index = 0;      // 0-based encoder index (K1..KN)
    EncoderMode mode = EncoderMode::Abs;
    bool fine = false;
    bool shift = false;
    std::string layer;   // "default" / "" or "mixer"
    std::string control; // allowlisted control name for Press
};

struct ControllerConfig {
    int api_version = 0;
    std::string id;
    std::string name;
    std::string dir;    // directory containing controller.yaml
    std::string driver; // optional native .so filename (no path separators)
    std::vector<PortSpec> ports;
    std::vector<ControlMapping> mappings;
};

// Returns true if `control` is in the non-privileged external controller allowlist.
bool is_allowed_control(std::string_view control);

// Returns true if `id` is a safe single-segment identifier ([A-Za-z0-9_-], 1..64 chars).
bool is_safe_controller_id(std::string_view id);

// Returns true if `filename` is a safe single-segment shared library name (e.g. "driver.so").
bool is_safe_driver_filename(std::string_view filename);

// Decode a 7-bit relative encoder value according to `mode`.
int decode_relative_encoder(EncoderMode mode, uint8_t value);

// Parse a `controller.yaml` file text into `out`. On failure returns false and writes `error`.
bool parse_controller_yaml(std::string_view text, std::string_view dir, std::string_view default_id,
                           ControllerConfig& out, std::string& error);

} // namespace melodee::controllers
