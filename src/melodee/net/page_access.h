// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

// Who may use the web page over a network (a USB Ethernet adapter, net/adapter.h): a browser that gave the PIN the MPC
// shows. The PIN is six random digits, another one at each start; a browser that gave it is known by a random token in a
// cookie. Both are kept in memory only: a restart ends every session. The page is plain HTTP, so someone who can read
// the network's traffic can read both. Any thread.
namespace melodee::net {

class PageAccess {
public:
    using Clock = std::function<uint64_t()>; // milliseconds, never back
    explicit PageAccess(Clock clock = {});   // a PIN at once; no clock: the machine's
    std::string pin() const;                 // six digits; empty when the kernel gave no random bytes (no one gets in)
    void renew();                            // another PIN; every session ended, the wait after wrong ones too

    // In: the right PIN, `token` the session's (32 hex digits). Wrong: it was not. Wait: five wrong ones in a row, from
    // anyone: no sign-in for a minute, with the right one neither. Sessions carry on meanwhile.
    enum class Entry { In, Wrong, Wait };
    Entry enter(const std::string& pin, std::string& token);
    // A Cookie header's value names a session ("melodee=<token>", among others or alone).
    bool known(const std::string& cookie_header) const;

private:
    mutable std::mutex lock;
    Clock clock;
    std::string digits;
    std::deque<std::string> sessions; // the oldest first
    unsigned wrong = 0;
    uint64_t closed_at = 0; // when the fifth wrong one came
};

} // namespace melodee::net
