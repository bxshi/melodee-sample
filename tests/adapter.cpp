// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Which USB Ethernet adapter is there and how it is doing (src/melodee/net/adapter.h), over made-up /sys trees.
#include "melodee/net/adapter.h"
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace fs = std::filesystem;
using namespace melodee::net;

static fs::path top;

// An interface as sysfs has it: class/net/<name> with its type and carrier, its `device` link into the devices' tree.
static void add(const std::string& name, const std::string& device, const char* carrier, const char* type = "1") {
    const fs::path entry = top / "class/net" / name;
    fs::create_directories(entry);
    std::ofstream(entry / "type") << type << "\n";
    if (carrier) std::ofstream(entry / "carrier") << carrier << "\n";
    if (device.empty()) return;
    fs::create_directories(top / "devices" / device);
    fs::create_directory_symlink(top / "devices" / device, entry / "device");
}
static void fresh() { fs::remove_all(top); fs::create_directories(top / "class/net"); }
static InterfaceAddress at(const char* name, const char* address) { return {name, inet_addr(address)}; }
static Adapter find(const std::vector<InterfaceAddress>& addresses = {}) { return find_adapter((top / "class/net").string(), addresses); }

int main(int argc, char** argv) {
    CHECK(argc == 2);
    top = fs::path(argv[1]) / "sys";
    const std::string port = "fcc00000.usb/xhci-hcd.8.auto/usb1/1-1/1-1.2/1-1.2:1.0", next = "fcc00000.usb/xhci-hcd.8.auto/usb1/1-1/1-1.3/1-1.3:1.0";

    fresh(); // nothing at all, then only what the MPC has by itself
    CHECK(find().state == AdapterState::None);
    add("lo", "", "1", "772");
    add("usb0", "fcc00000.usb/gadget.0", "1");
    CHECK(find({at("lo", "127.0.0.1"), at("usb0", "192.168.155.1")}).state == AdapterState::None);
    CHECK(adapter_words(find()) == "No adapter" && find().interface.empty() && find().address.empty());

    add("eth0", port, "0");
    CHECK(find().state == AdapterState::NoCable && adapter_words(find()) == "No cable" && find().interface == "eth0");
    CHECK(find({at("eth0", "192.168.1.42")}).state == AdapterState::NoCable); // an address left from before

    fresh(); add("eth0", port, "1");
    CHECK(find().state == AdapterState::Connecting && adapter_words(find()) == "Connecting");
    CHECK(find({at("eth0", "169.254.3.4")}).state == AdapterState::Connecting); // one it gave itself
    const Adapter online = find({at("eth0", "169.254.3.4"), at("eth0", "192.168.1.42")});
    CHECK(online.state == AdapterState::Online && online.address == "192.168.1.42" && adapter_words(online) == "192.168.1.42");
    CHECK(find({at("usb0", "192.168.1.42")}).state == AdapterState::Connecting); // another interface's

    fresh(); add("eth0", port, nullptr); // down: the kernel refuses to read the carrier
    CHECK(find().state == AdapterState::Connecting);

    fresh(); // an adapter whose name is the gadget's kind
    add("usb0", "fcc00000.usb/gadget.0", "1");
    add("usb1", port, "1");
    const Adapter usb1 = find({at("usb0", "192.168.155.1"), at("usb1", "10.0.0.5")});
    CHECK(usb1.state == AdapterState::Online && usb1.interface == "usb1" && usb1.address == "10.0.0.5");

    fresh(); // two: the one that is furthest, then by name
    add("eth0", port, "0"); add("eth1", next, "1");
    CHECK(find({at("eth1", "10.0.0.6")}).interface == "eth1" && find().interface == "eth1");
    fresh(); add("eth1", next, "1"); add("eth0", port, "1");
    CHECK(find({at("eth1", "10.0.0.6"), at("eth0", "10.0.0.5")}).interface == "eth0");

    fresh(); add("usb9", "", "1"); // its device went with the gadget: the link points at nothing
    fs::create_directory_symlink(top / "devices/gone/usb1/1-1", top / "class/net/usb9/device");
    CHECK(find().state == AdapterState::None);
    fresh(); add("eth0", "platform/fe010000.ethernet", "1"); // not on USB
    CHECK(find().state == AdapterState::None);

    // An iPhone's internet (net/iphone_tether.h): a TAP interface, known by its name, with no device behind it.
    const auto add_phone = [](const char* carrier) {
        add("iphone0", "", carrier);
        std::ofstream(top / "class/net/iphone0/tun_flags") << "0x5002\n";
    };
    fresh(); add("iphone0", "", "1"); // the name alone is not enough, nor is being a TAP interface
    add("tap0", "", "1"); std::ofstream(top / "class/net/tap0/tun_flags") << "0x5002\n";
    CHECK(find({at("iphone0", "172.20.10.10"), at("tap0", "10.0.0.9")}).state == AdapterState::None);
    fresh(); add_phone("0");
    CHECK(find().state == AdapterState::NoCable && find().phone && find().interface == "iphone0");
    fresh(); add_phone("1");
    CHECK(find({at("iphone0", "169.254.9.9")}).state == AdapterState::Connecting);
    const Adapter phone = find({at("iphone0", "172.20.10.10")});
    CHECK(phone.state == AdapterState::Online && phone.phone && phone.address == "172.20.10.10");

    // An adapter and the iPhone: the furthest, and the adapter where both are as far, whichever name comes first.
    for (const char* name : {"enu1u2", "lan0"}) {
        fresh(); add_phone("1"); add(name, port, "1");
        CHECK(find({at("iphone0", "172.20.10.10"), at(name, "192.168.1.42")}).interface == name);
        CHECK(!find({at("iphone0", "172.20.10.10"), at(name, "192.168.1.42")}).phone);
        CHECK(find({at("iphone0", "172.20.10.10")}).phone && find().interface == name);
    }

    // The words, with a phone on the port.
    fresh();
    const Adapter nothing = find();
    CHECK(network_words(nothing, PhoneState::None) == "No adapter");
    CHECK(network_words(nothing, PhoneState::Starting) == "Connecting");
    CHECK(network_words(nothing, PhoneState::Trust) == "Tap Trust on the iPhone");
    add_phone("0");
    CHECK(network_words(find(), PhoneState::HotspotOff) == "Turn on Personal Hotspot");
    CHECK(network_words(find(), PhoneState::Online) == "Connecting"); // its address not read yet
    CHECK(network_words(phone, PhoneState::Online) == "172.20.10.10");
    fresh(); add("eth0", port, "1"); // the adapter online, the phone not yet
    CHECK(network_words(find({at("eth0", "192.168.1.42")}), PhoneState::Trust) == "192.168.1.42");

    find_adapter(); // this machine's own: whatever it has, it ends
}
