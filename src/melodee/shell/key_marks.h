// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <array>
#include <cstdint>
#include <string>

// The marks on B1-B3 (docs/superpowers/specs/2026-12-12-key-and-card-marks-design.md), decided from labels alone:
// which keys have a Shift job. ui::soft_keys draws them, pages/common.h key_rows() sets them.
namespace melodee {

constexpr uint8_t no_dot = 0xff; // ui::SoftKeys::dot_at of a key none of whose pages is in view

// The keys with a Shift job, a bit each (B1 1, B2 2, B3 4): the Shift row's label is not empty, and is another than the
// page's own or has its `same_name` bit set (a job under the page's own word).
inline uint8_t shift_jobs(const std::array<std::string, 3>& now, const std::array<std::string, 3>& shift, uint8_t same_name = 0) {
    uint8_t out = 0;
    for (unsigned k = 0; k < 3; ++k)
        if (!shift[k].empty() && (shift[k] != now[k] || ((same_name >> k) & 1))) out = uint8_t(out | 1u << k);
    return out;
}

} // namespace melodee
