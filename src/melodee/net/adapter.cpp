// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/adapter.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>

namespace melodee::net {
namespace fs = std::filesystem;

namespace {
std::string read_line(const fs::path& path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    return line;
}

// A path with a "usb<N>" part: a device on a USB bus this machine is the host of.
bool on_usb_bus(const fs::path& device) {
    bool bus = false;
    for (const auto& part : device) {
        const std::string name = part.string();
        if (name.rfind("gadget", 0) == 0) return false;
        bus = bus || (name.size() > 3 && name.rfind("usb", 0) == 0 &&
                      std::all_of(name.begin() + 3, name.end(), [](unsigned char c) { return std::isdigit(c); }));
    }
    return bus;
}

bool self_given(uint32_t address) { return (ntohl(address) >> 16) == 0xa9fe; } // 169.254.0.0/16
} // namespace

Adapter find_adapter(const std::string& sys_class_net, const std::vector<InterfaceAddress>& addresses) {
    std::error_code ec;
    std::vector<std::string> names;
    for (fs::directory_iterator entry(sys_class_net, ec), end; !ec && entry != end; entry.increment(ec))
        names.push_back(entry->path().filename().string());
    std::sort(names.begin(), names.end());

    Adapter best;
    for (const auto& name : names) {
        const fs::path entry = fs::path(sys_class_net) / name;
        if (read_line(entry / "type") != "1") continue;
        Adapter found;
        found.interface = name;
        found.phone = name == phone_interface && fs::exists(entry / "tun_flags", ec);
        if (!found.phone) {
            const fs::path device = fs::canonical(entry / "device", ec); // fails where the link points at nothing
            if (ec || !on_usb_bus(device)) continue;
        }
        found.state = AdapterState::Connecting;
        if (read_line(entry / "carrier") == "0") found.state = AdapterState::NoCable;
        else
            for (const auto& has : addresses) {
                if (has.interface != name || has.address == 0 || self_given(has.address)) continue;
                char text[INET_ADDRSTRLEN] {};
                in_addr address {};
                address.s_addr = has.address;
                if (!inet_ntop(AF_INET, &address, text, sizeof text)) continue;
                found.state = AdapterState::Online;
                found.address = text;
                break;
            }
        if (found.state > best.state || (found.state == best.state && best.phone)) best = found;
    }
    return best;
}

Adapter find_adapter() {
    std::vector<InterfaceAddress> addresses;
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) == 0) {
        for (const ifaddrs* at = all; at; at = at->ifa_next)
            if (at->ifa_addr && at->ifa_addr->sa_family == AF_INET)
                addresses.push_back({at->ifa_name, reinterpret_cast<const sockaddr_in*>(at->ifa_addr)->sin_addr.s_addr});
        freeifaddrs(all);
    }
    return find_adapter("/sys/class/net", addresses);
}

std::string adapter_words(const Adapter& adapter) {
    switch (adapter.state) {
        case AdapterState::None: return "No adapter";
        case AdapterState::NoCable: return "No cable";
        case AdapterState::Connecting: return "Connecting";
        case AdapterState::Online: break;
    }
    return adapter.address;
}

std::string network_words(const Adapter& adapter, PhoneState phone) {
    if (adapter.state != AdapterState::Online) switch (phone) {
        case PhoneState::None: break;
        case PhoneState::Trust: return "Tap Trust on the iPhone";
        case PhoneState::HotspotOff: return "Turn on Personal Hotspot";
        case PhoneState::Starting:
        case PhoneState::Connecting:
        case PhoneState::Online: return "Connecting";
    }
    return adapter_words(adapter);
}

} // namespace melodee::net
