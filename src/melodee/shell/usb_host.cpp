// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/shell/context.h"
#include "melodee/shell/usb_host.h"
#include "drivers/kernel_module.h"
#include "drivers/usb_gadget.h"
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace melodee {

namespace fs = std::filesystem;

namespace {
    const std::string usb_gadget = "fcc00000.usb";
    const std::string usb_role_file = "/sys/kernel/debug/usb/" + usb_gadget + "/mode";
    const std::string usb_udc = "/sys/class/udc/" + usb_gadget;
    const std::string autosuspend_file = "/sys/module/usbcore/parameters/autosuspend";
    const std::string usb_devices = "/sys/bus/usb/devices";
    constexpr unsigned usb_class_hub = 0x09;

    // One line of a sysfs file, whole ("Arturia KeyStep 37", not "Arturia").
    std::string read_line(const fs::path& path) {
        std::ifstream in(path);
        std::string line;
        std::getline(in, line);
        return line;
    }

    bool write_line(const fs::path& path, const std::string& text) {
        std::ofstream out(path);
        out << text << "\n";
        out.flush();
        return bool(out);
    }

    // The configfs gadget on the port: the one bound to it, else the first one (a port left a host has none bound).
    // Found by scanning, as base does (drivers/usb_gadget.cpp), so a renamed gadget in a firmware update still binds.
    std::string find_gadget() {
        std::error_code ec;
        std::string first;
        for (const auto& entry : fs::directory_iterator(gadget_root, ec)) {
            if (!fs::exists(entry.path() / "UDC", ec)) continue;
            if (read_line(entry.path() / "UDC") == usb_gadget) return entry.path().string();
            if (first.empty()) first = entry.path().string();
        }
        return first;
    }

    // Devices on a port ("1-1", "1-1.2"): not a bus ("usb1"), not an interface ("1-1:1.0"), not a hub.
    // One without a product string still counts, by its IDs.
    std::vector<std::string> get_connected_devices() {
        std::error_code error_code;
        std::vector<std::string> devices;
        for (auto const& dir_entry : fs::directory_iterator(usb_devices, error_code)) {
            const std::string name = dir_entry.path().filename().string();
            if (name.empty() || name[0] < '0' || name[0] > '9' || name.find('-') == std::string::npos
                || name.find(':') != std::string::npos)
                continue;

            std::string class_text = read_line(dir_entry.path() / "bDeviceClass");
            unsigned class_number = 0;
            std::from_chars(class_text.data(), class_text.data() + class_text.size(), class_number, 16);
            if (class_number == usb_class_hub)
                continue;

            std::string product = read_line(dir_entry.path() / "product");
            if (product.empty())
                product = read_line(dir_entry.path() / "idVendor") + ":" + read_line(dir_entry.path() / "idProduct");
            devices.push_back(product);
        }
        return devices;
    }

    // Keep the bus and the connected devices awake: no USB autosuspend in host mode,
    // otherwise the connected devices will periodically lose power.
    void disable_autosuspend() {
        // Disable autosuspend on the bus & devices connected later
        write_line(autosuspend_file, "-1");

        // Disable autosuspend for already connected devices
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(usb_devices, ec))
            write_line(entry.path() / "power" / "control", "on");
    }

    // The plan's clock (shell/usb_host_plan.h).
    uint64_t plan_ms() {
        return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
}

// A port left a host (Melodee stopped or crashed with USB host On, or a switch that went wrong) goes back to a device
// at start, so the row's Off is true, and again at exit, so SSH and the stock app find the gadget bound.
UsbHost::UsbHost() {
    std::string mode = read_usb_mode();
    if (mode == "on" || mode == "otg" || gadget_network_out()) // out: it stopped between the two
        usb_host_set("off");
}

UsbHost::~UsbHost() {
    std::string mode = read_usb_mode();
    if (mode == "on" || mode == "otg")
        usb_host_set("off");
}

void UsbHost::want(bool host) { plan.ask(host, plan_ms()); }

UsbHost::Answer UsbHost::service() {
    const uint64_t wish = plan.due(plan_ms());
    if (!wish) return None;
    const bool on = UsbHostPlan::host(wish);
    const std::string mode = on ? "on" : "off";
    bool took = has_role(mode); // On and Off again before it was due: nothing to switch
    if (!took) {
        took = usb_host_set(mode).rfind("OK ", 0) == 0;
        plan.switched(plan_ms());
    }
    bool now_host = read_usb_mode() == "on";
    is_host.store(now_host, std::memory_order_relaxed);
    if (!plan.done(wish)) return None;
    if (took) return on ? HostOn : HostOff;
    return now_host ? FailedOn : FailedOff;
}

std::string UsbHost::read_usb_mode() {
    std::string role_read = read_line(usb_role_file);
    if (role_read.empty())
        return "";
    return role_read == "host" ? "on" : (role_read == "otg" ? "otg" : "off");
}

bool UsbHost::has_role(const std::string& mode) {
    if (read_usb_mode() != mode) return false;
    return mode == "on" || read_line(fs::path(find_gadget()) / "UDC") == usb_gadget;
}

bool UsbHost::write_usb_mode(const std::string& mode) {
    return write_line(usb_role_file, mode == "on" ? "host" : "device");
}

std::string UsbHost::usb_host_status() {
    std::string mode = read_usb_mode();
    if (mode.empty())
        return "ERR role couldn't be read";
    return "OK " + mode;
}

std::string UsbHost::usb_host_set(const std::string& mode) {
    if (mode != "on" && mode != "off")
        return "ERR usb-host mode on|off";

    std::lock_guard<std::mutex> lock(transition);

    // Probe the device-class modules first. The host controller itself is built into MPC Sample kernel
    // (config: XHCI/DWC3 dual-role/role-switch/OTG/PHYs all are 'y'); the device classes are the modular part.
    if (mode == "on") {
        std::string error;
        kernel_module::probe({"snd-usb-audio", "usb-storage", "uas", "usbnet", "cdc_ether", "cdc_ncm"}, &error);
    }

    // Unbind the gadget (the dwc3 refuses a role change while bound). Bound again below.
    std::string found = find_gadget();
    if (!found.empty()) gadget = found;
    std::string error;
    auto bind = [&] { return !gadget.empty() && write_line(fs::path(gadget) / "UDC", usb_gadget); };
    if (!gadget.empty() && read_line(fs::path(gadget) / "UDC") == usb_gadget)
        write_line(fs::path(gadget) / "UDC", "");

    // Allow 200 ms for the unbind to take effect
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Its network interface must not outlive the device it hangs on: listing the interfaces would then stop firmware
    // 1.3's kernel (drivers/usb_gadget.h). No switch when it will not go.
    if (mode == "on" && !gadget_take_network_out(error)) {
        bind();
        return "ERR " + error;
    }

    if (!write_usb_mode(mode)) {
        gadget_put_network_back(error);
        bind();
        return "ERR role couldn't be changed";
    }

    // Allow 500 ms for the mode to take effect
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // Confirm that the kernel applied the requested role
    if (read_usb_mode() != mode) {
        if (read_usb_mode() != "on") gadget_put_network_back(error);
        bind();
        return "ERR role couldn't be changed";
    }

    if (mode == "on") {
        disable_autosuspend();
        // Host: the gadget goes back on its UDC if dwc3 still has one.
        bind();
        return "OK on";
    }

    // The computer's link again, as it was; audio and MIDI are bound below whether or not it came back.
    gadget_put_network_back(error);

    // Back to a device: dwc3 adds its UDC again only once its gadget side is up, which can be after
    // `mode` already reads `device`. Bind until it takes, and say so when it never does.
    std::error_code ec;
    for (unsigned tries = 0; tries < 30; ++tries) {
        if (read_line(fs::path(gadget) / "UDC") == usb_gadget) return "OK off";
        if (fs::exists(usb_udc, ec) && bind() && read_line(fs::path(gadget) / "UDC") == usb_gadget)
            return "OK off";
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return "ERR gadget not bound";
}

std::vector<std::string> UsbHost::connected_devices() {
    return get_connected_devices();
}

std::string Context::usb_host_status() {
    return usb_host.usb_host_status();
}

} // namespace melodee
