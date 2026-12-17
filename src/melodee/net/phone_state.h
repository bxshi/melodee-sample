// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <array>
#include <cstdint>
#include <string>

// How an iPhone that shares its internet over USB is doing: what the link program (tools/iphone/iphone_link.cpp) finds
// out and says on its pipe, a word a line, and what Melodee (net/iphone_tether.h) reads there.
namespace melodee::net {

inline constexpr const char* phone_interface = "iphone0"; // the link program's network interface

enum class PhoneState : uint8_t {
    None,       // no phone
    Starting,   // usbmuxd has not talked to it yet
    Trust,      // it waits for Trust
    HotspotOff, // trusted, Personal Hotspot off
    Connecting, // no address yet
    Online,
};

struct PhoneSeen {
    bool attached = false; // usbmuxd lists it: its first talk with it is over
    bool record = false;   // usbmuxd holds a pairing record for it
    bool received = false; // the tethering interface sent something: it does so for a trusted computer alone
    bool carrier = false;  // the phone says Personal Hotspot is on
    bool address = false;  // the interface has an address
    unsigned silent = 0;   // seconds with a record and the carrier and nothing received
};

// A record alone is not Trust: a phone that has forgotten its computers leaves it there. One that stays silent this long
// is asked for Trust again.
inline constexpr unsigned phone_silence = 5;

inline PhoneState phone_state(const PhoneSeen& seen) {
    if (seen.received) return !seen.carrier ? PhoneState::HotspotOff : seen.address ? PhoneState::Online : PhoneState::Connecting;
    if (!seen.attached) return PhoneState::Starting;
    if (!seen.record) return PhoneState::Trust;
    if (!seen.carrier) return PhoneState::HotspotOff;
    return seen.silent < phone_silence ? PhoneState::Connecting : PhoneState::Trust;
}

// The network interface is told it has a cable: not before the phone takes frames, so the first ask for an address is
// answered (ipheth.c waits for the first bytes too). After a silence it is tried anyway.
inline bool phone_cable(const PhoneSeen& seen) {
    return seen.carrier && (seen.received || (seen.record && seen.silent >= phone_silence));
}

inline constexpr std::array<const char*, 6> phone_lines {"none", "starting", "trust", "hotspot-off", "connecting", "online"};
inline const char* phone_line(PhoneState state) { return phone_lines[size_t(state)]; }
// False where the line is no state: `state` is left as it was.
inline bool read_phone_line(const std::string& line, PhoneState& state) {
    for (size_t n = 0; n < phone_lines.size(); ++n)
        if (line == phone_lines[n]) { state = PhoneState(n); return true; }
    return false;
}

} // namespace melodee::net
