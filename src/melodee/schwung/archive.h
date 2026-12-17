// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

// A module's .tar.gz, unpacked by Melodee itself (no tar is run) into a folder of the card: exFAT, so no links, no
// modes, names compared without case. Every byte comes from the internet: memory, entries, names, depth and size are
// bounded, and an archive that does not fit the card is refused, never fixed up. The manager's thread, never the
// audio thread.
namespace schwung {

struct UnpackLimits {
    uint64_t free_bytes = 0;                   // free on the card; 0: measured where `into` is
    const std::atomic<bool>* stop = nullptr;   // set: unpacking ends ("stopped") and `into` is left for the caller
    // Set: only the entries it keeps, by their name in the archive, are unpacked; the others are passed over unread
    // (a module's Python, python.h: the parts of its release it uses).
    std::function<bool(const std::string& name)> keep;
};
// The space an archive leaves free on the card at the least.
constexpr uint64_t unpack_reserve = 64ull << 20;

// `archive` (gzip, holding ustar, pax or GNU tar, with pax and GNU long names) into the new or empty folder `into`,
// which is made alone: its parent must be there (a card that has gone leaves its mount point, the MPC's own storage).
// Files and folders are written as they are; a link that stays in the archive becomes a copy of what it leads to.
// Refused, `why` naming the entry: an absolute path, "..", a link leading outside, to nothing or to itself, one too
// long or too deep, a device or a fifo, two names that are one on exFAT, a name exFAT cannot hold, a size no file has
// or larger than a module's files can be, more than the free space less unpack_reserve, too many entries, a name too
// long or too deep; and an archive that is damaged or ends early. False: `into` is removed (left as it is when
// stopped). MELODEE_SCHWUNG_FOLD=off (the tests): names are not folded first, so the card's own refusal is seen.
bool unpack(const std::string& archive, const std::string& into, const UnpackLimits& limits, std::string& why);

} // namespace schwung
