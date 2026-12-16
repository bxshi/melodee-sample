// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <cstdint>
#include <string>

// A module's .tar.gz, unpacked by Melodee itself (no tar is run) into a folder of the card: exFAT, so no links, no
// modes, names compared without case. Every byte comes from the internet: memory, entries, names, depth and size are
// bounded, and an archive that does not fit the card is refused, never fixed up. The manager's thread, never the
// audio thread.
namespace schwung {

struct UnpackLimits {
    uint64_t free_bytes = 0;                   // free on the card; 0: measured where `into` is
    const std::atomic<bool>* stop = nullptr;   // set: unpacking ends ("stopped") and `into` is left for the caller
};
// The space an archive leaves free on the card at the least.
constexpr uint64_t unpack_reserve = 64ull << 20;

// `archive` (gzip, holding ustar, pax or GNU tar, with pax and GNU long names) into the new or empty folder `into`.
// Files and folders are written as they are; a link that stays in the archive becomes a copy of what it leads to.
// Refused, `why` naming the entry: an absolute path, "..", a link leading outside or to nothing, a device or a fifo,
// two names that are one on exFAT, a name exFAT cannot hold, more than the free space less unpack_reserve, too many
// entries, a name too long or too deep; and an archive that is damaged or ends early. False: `into` is removed
// (left as it is when stopped).
bool unpack(const std::string& archive, const std::string& into, const UnpackLimits& limits, std::string& why);

} // namespace schwung
