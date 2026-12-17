// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/phone_state.h"
#include <cstdint>
#include <string>
#include <vector>

// What puts the MPC on a network while its USB-C port is a USB host (shell/usb_host.h): a USB Ethernet adapter, or an
// iPhone that shares its internet (net/iphone_tether.h). The firmware's own connman asks for the address, sets the route
// and answers names; Melodee only reads how it is doing. All of Melodee goes by what is found here, the same for both.
// Reads sysfs and the interfaces' list: not for the audio or MIDI threads.
namespace melodee::net {

enum class AdapterState : uint8_t { None, NoCable, Connecting, Online }; // the further, the greater

struct InterfaceAddress { std::string interface; uint32_t address; }; // IPv4, network order

struct Adapter {
    AdapterState state = AdapterState::None;
    std::string interface; // empty: none
    std::string address;   // "192.168.1.42", only when Online
    bool phone = false;    // it is the iPhone's
};

// The adapter among the entries of /sys/class/net: an Ethernet interface with a USB device behind it, so never the
// gadget's own (the computer link), or the iPhone's, a TAP interface by its name. Of several the furthest, then an
// adapter before the iPhone, whose internet is paid by the megabyte, then the first by name. Online: it has a cable and an
// address that it did not give itself (169.254.x.x).
Adapter find_adapter(const std::string& sys_class_net, const std::vector<InterfaceAddress>& addresses);
Adapter find_adapter(); // this machine's

// "No adapter", "No cable", "Connecting", or the address.
std::string adapter_words(const Adapter& adapter);
// The same with an iPhone on the port: the address once there is one, else what the phone waits for ("Tap Trust on the
// iPhone", "Turn on Personal Hotspot", "Connecting").
std::string network_words(const Adapter& adapter, PhoneState phone);

} // namespace melodee::net
