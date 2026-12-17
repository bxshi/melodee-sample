// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// A USB Ethernet adapter on the MPC's USB-C port while the port is a USB host (shell/usb_host.h). The firmware's own
// connman asks for its address, sets the route and answers names; Melodee only reads how it is doing. Reads sysfs and
// the interfaces' list: not for the audio or MIDI threads.
namespace melodee::net {

enum class AdapterState : uint8_t { None, NoCable, Connecting, Online }; // the further, the greater

struct InterfaceAddress { std::string interface; uint32_t address; }; // IPv4, network order

struct Adapter {
    AdapterState state = AdapterState::None;
    std::string interface; // empty: none
    std::string address;   // "192.168.1.42", only when Online
};

// The adapter among the entries of /sys/class/net: an Ethernet interface with a USB device behind it, so never the
// gadget's own (the computer link). Of several the furthest, then the first by name. Online: it has a cable and an
// address that it did not give itself (169.254.x.x).
Adapter find_adapter(const std::string& sys_class_net, const std::vector<InterfaceAddress>& addresses);
Adapter find_adapter(); // this machine's

// "No adapter", "No cable", "Connecting", or the address.
std::string adapter_words(const Adapter& adapter);

} // namespace melodee::net
