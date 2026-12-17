// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Joins an iPhone's tethering interface (USB class 255/253/1) to a network interface of the MPC's, as Linux's
// drivers/net/usb/ipheth.c does in a kernel that has it; the MPC's has not. The interface is a TAP one with the phone's
// MAC address, up, with a cable while the phone shares its internet. The firmware's connman asks for the address.
//
//   iphone-link <interface>
//
// usbmuxd, started beside it, pairs with the phone; USBMUXD_SOCKET_ADDRESS names its socket. On its output it says how
// the phone is doing, a word a line (melodee/net/phone_state.h), and nothing else. What goes to stderr names no phone.
// It serves one phone and ends with 0 when that one has gone, with 1 where something failed. Melodee starts it again
// (net/iphone_tether.h).
#include "melodee/net/phone_frames.h"
#include "melodee/net/phone_state.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <libusb.h>
#include <linux/if.h>
#include <linux/if_arp.h>
#include <linux/if_tun.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <usbmuxd.h>
#include <vector>

using namespace melodee::net;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

namespace {
volatile std::sig_atomic_t stopping = 0;

void note(const char* format, ...) __attribute__((format(printf, 1, 2)));
void note(const char* format, ...) {
    va_list words;
    va_start(words, format);
    std::fputs("iphone-link: ", stderr);
    std::vfprintf(stderr, format, words);
    std::fputc('\n', stderr);
    va_end(words);
}

void say(PhoneState state) {
    static PhoneState said = PhoneState::None;
    if (state == said) return;
    said = state;
    const std::string line = std::string(phone_line(state)) + "\n";
    if (::write(1, line.data(), line.size()) < 0) stopping = 1; // Melodee has gone
}

// ---------------------------------------------------------------- usbmuxd

// Asked through its own client library. Of several phones any that is paired counts. The record holds keys: it is wiped,
// never shown.
void ask_usbmuxd(PhoneSeen& seen) {
    usbmuxd_device_info_t* all = nullptr;
    const int count = usbmuxd_get_device_list(&all);
    seen.attached = seen.record = false;
    for (int n = 0; n < count && all && !seen.record; ++n) {
        if (all[n].conn_type != CONNECTION_TYPE_USB) continue;
        seen.attached = true;
        char* record = nullptr;
        uint32_t size = 0;
        seen.record = usbmuxd_read_pair_record(all[n].udid, &record, &size) == 0 && record && size;
        if (record) explicit_bzero(record, size);
        std::free(record);
    }
    if (all) usbmuxd_device_list_free(&all);
}

// ---------------------------------------------------------------- the phone

struct Phone {
    libusb_device_handle* handle = nullptr;
    int interface = 0, alternate = 0;
    uint8_t in = 0, out = 0;
};

// usbmuxd may first give the phone another configuration, which an interface held here would prevent. It has chosen once
// it holds its own interface (255/254/2).
bool usbmuxd_holds(libusb_device* device, const libusb_config_descriptor& config) {
    uint8_t ports[8];
    const int depth = libusb_get_port_numbers(device, ports, sizeof ports);
    if (depth <= 0) return false;
    std::string name = std::to_string(libusb_get_bus_number(device)) + "-";
    for (int n = 0; n < depth; ++n) name += (n ? "." : "") + std::to_string(ports[n]);
    for (int n = 0; n < config.bNumInterfaces; ++n) {
        if (config.interface[n].num_altsetting < 1) continue;
        const auto& one = config.interface[n].altsetting[0];
        if (one.bInterfaceClass != 255 || one.bInterfaceSubClass != 254 || one.bInterfaceProtocol != 2) continue;
        const std::string link = "/sys/bus/usb/devices/" + name + ":" + std::to_string(config.bConfigurationValue) + "." +
                                 std::to_string(one.bInterfaceNumber) + "/driver";
        char target[256];
        const ssize_t size = ::readlink(link.c_str(), target, sizeof target);
        const std::string driver(target, size > 0 ? size_t(size) : 0);
        if (driver.size() >= 6 && driver.compare(driver.size() - 6, 6, "/usbfs") == 0) return true;
    }
    return false;
}

bool tethering_interface(const libusb_config_descriptor& config, Phone& phone) {
    for (int n = 0; n < config.bNumInterfaces; ++n)
        for (int a = 0; a < config.interface[n].num_altsetting; ++a) {
            const auto& one = config.interface[n].altsetting[a];
            if (one.bInterfaceClass != 255 || one.bInterfaceSubClass != 253 || one.bInterfaceProtocol != 1) continue;
            phone.interface = one.bInterfaceNumber;
            phone.alternate = one.bAlternateSetting;
            phone.in = phone.out = 0;
            for (int e = 0; e < one.bNumEndpoints; ++e) {
                const auto& end = one.endpoint[e];
                if ((end.bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK) (end.bEndpointAddress & 0x80 ? phone.in : phone.out) = end.bEndpointAddress;
            }
            if (phone.in && phone.out) return true;
        }
    return false;
}

// `anyway`: not waiting for usbmuxd to hold it any longer.
bool find_phone(libusb_context* usb, bool anyway, Phone& phone) {
    libusb_device** all = nullptr;
    const ssize_t count = libusb_get_device_list(usb, &all);
    for (ssize_t n = 0; n < count && !phone.handle; ++n) {
        libusb_device_descriptor device {};
        if (libusb_get_device_descriptor(all[n], &device) || device.idVendor != 0x05ac || (device.idProduct & 0xff00) != 0x1200) continue;
        libusb_config_descriptor* config = nullptr;
        if (libusb_get_active_config_descriptor(all[n], &config)) continue;
        if (tethering_interface(*config, phone) && (anyway || usbmuxd_holds(all[n], *config)) && libusb_open(all[n], &phone.handle)) phone.handle = nullptr;
        libusb_free_config_descriptor(config);
    }
    if (all) libusb_free_device_list(all, 1);
    return phone.handle != nullptr;
}

// ---------------------------------------------------------------- the network interface

class Tap {
public:
    ~Tap() { if (file >= 0) ::close(file); if (control >= 0) ::close(control); }
    // `name`, with the phone's MAC address, up, with no cable yet.
    bool open(const std::string& name, const uint8_t* mac) {
        interface = name;
        control = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        file = ::open("/dev/net/tun", O_RDWR | O_CLOEXEC | O_NONBLOCK);
        ifreq ask = named();
        ask.ifr_flags = IFF_TAP | IFF_NO_PI;
        if (control < 0 || file < 0 || ::ioctl(file, TUNSETIFF, &ask)) return failed("no TAP interface");
        cable(false);
        ask = named();
        ask.ifr_hwaddr.sa_family = ARPHRD_ETHER;
        std::memcpy(ask.ifr_hwaddr.sa_data, mac, 6);
        if (::ioctl(control, SIOCSIFHWADDR, &ask)) return failed("the MAC address was refused");
        ask = named();
        if (::ioctl(control, SIOCGIFFLAGS, &ask)) return failed("no flags");
        ask.ifr_flags = short(ask.ifr_flags | IFF_UP);
        if (::ioctl(control, SIOCSIFFLAGS, &ask)) return failed("it would not come up");
        return true;
    }
    void cable(bool on) {
        int value = on;
        if (::ioctl(file, TUNSETCARRIER, &value)) note("carrier: %s", std::strerror(errno));
    }
    bool address() const { // one it did not give itself (169.254.x.x)
        ifreq ask = named();
        if (::ioctl(control, SIOCGIFADDR, &ask) || ask.ifr_addr.sa_family != AF_INET) return false;
        sockaddr_in got {};
        std::memcpy(&got, &ask.ifr_addr, sizeof got);
        const uint32_t host = ntohl(got.sin_addr.s_addr);
        return host && (host >> 16) != 0xa9fe;
    }
    int fd() const { return file; }

private:
    ifreq named() const {
        ifreq ask {};
        std::snprintf(ask.ifr_name, IFNAMSIZ, "%s", interface.c_str());
        return ask;
    }
    bool failed(const char* what) { note("%s: %s", what, std::strerror(errno)); return false; }
    std::string interface;
    int file = -1, control = -1;
};

// ---------------------------------------------------------------- between the two

// One thread: it waits for USB, for the interface and for the next second, and does nothing between.
class Link {
public:
    Link(libusb_context* context, const Phone& which, Tap& interface, bool blocks, PhoneSeen& state)
        : usb(context), phone(which), tap(interface), ncm(blocks), seen(state) {}
    ~Link() {
        for (auto& one : ins) libusb_free_transfer(one.transfer);
        for (auto& one : outs) libusb_free_transfer(one.transfer);
        libusb_free_transfer(carrier.transfer);
    }

    // Until the phone has gone (true), it is told to stop (true) or USB fails for good (false).
    bool run() {
        for (auto& one : ins) if (!prepare(one, ncm ? 65536 : 2048)) return false;
        for (auto& one : outs) if (!prepare(one, 1514)) return false;
        if (!prepare(carrier, LIBUSB_CONTROL_SETUP_SIZE + 64)) return false;
        std::vector<pollfd> wait;
        if (const libusb_pollfd** fds = libusb_get_pollfds(usb)) {
            for (auto at = fds; *at; ++at) wait.push_back({(*at)->fd, (*at)->events, 0});
            libusb_free_pollfds(fds);
        }
        const size_t interface = wait.size();
        wait.push_back({tap.fd(), POLLIN, 0});
        for (auto next = Clock::now(); !stopping && !gone && errors < errors_most;) {
            const auto now = Clock::now();
            if (now >= next) { second(); next = now + milliseconds(1000); }
            const bool room = cable && free_out();
            wait[interface].fd = room ? tap.fd() : -1; // full: the interface keeps its frames meanwhile
            const auto left = std::chrono::duration_cast<milliseconds>(next - Clock::now()).count();
            if (::poll(wait.data(), nfds_t(wait.size()), int(std::clamp<long long>(left + 1, 0, 1000))) <= 0) continue;
            bool usb_ready = false;
            for (size_t n = 0; n < interface; ++n) {
                usb_ready = usb_ready || wait[n].revents;
                if (wait[n].revents & (POLLERR | POLLHUP | POLLNVAL)) gone = true; // pulled out
            }
            if (usb_ready) events(0);
            if (wait[interface].revents & (POLLERR | POLLHUP | POLLNVAL)) { note("the interface has gone"); errors = errors_most; }
            else if (wait[interface].revents) send();
        }
        const bool well = stopping || gone;
        finish();
        return well;
    }

private:
    static constexpr unsigned errors_most = 20; // in a row
    struct Transfer {
        libusb_transfer* transfer = nullptr;
        std::vector<uint8_t> bytes;
        Link* link = nullptr;
        bool busy = false;
    };

    bool prepare(Transfer& one, size_t size) {
        one.transfer = libusb_alloc_transfer(0);
        one.bytes.resize(size);
        one.link = this;
        return one.transfer != nullptr;
    }
    Transfer* free_out() {
        for (auto& one : outs) if (!one.busy) return &one;
        return nullptr;
    }
    void submit(Transfer& one) {
        const int result = libusb_submit_transfer(one.transfer);
        one.busy = result == 0;
        if (result == LIBUSB_ERROR_NO_DEVICE) gone = true;
        else if (result) ++errors;
    }
    // A transfer is over. True where it went well.
    bool ended(Transfer& one, bool& halted) {
        one.busy = false;
        switch (one.transfer->status) {
            case LIBUSB_TRANSFER_COMPLETED: errors = 0; return true;
            case LIBUSB_TRANSFER_NO_DEVICE: gone = true; return false;
            case LIBUSB_TRANSFER_CANCELLED: return false;
            case LIBUSB_TRANSFER_STALL: halted = true; [[fallthrough]];
            default: ++errors; return false;
        }
    }

    static void LIBUSB_CALL in_done(libusb_transfer* done) {
        auto& one = *static_cast<Transfer*>(done->user_data);
        one.link->received(one);
    }
    static void LIBUSB_CALL out_done(libusb_transfer* done) {
        auto& one = *static_cast<Transfer*>(done->user_data);
        one.link->ended(one, one.link->out_halted);
    }
    static void LIBUSB_CALL carrier_done(libusb_transfer* done) {
        auto& one = *static_cast<Transfer*>(done->user_data);
        one.link->told(one);
    }

    void receive(Transfer& one) {
        libusb_fill_bulk_transfer(one.transfer, phone.handle, phone.in, one.bytes.data(), int(one.bytes.size()), in_done, &one, 0);
        submit(one);
    }
    void received(Transfer& one) {
        if (!ended(one, in_halted)) return; // asked again at the next second
        if (one.transfer->actual_length > 0) {
            if (!seen.received) { seen.received = true; fresh = true; }
            const auto block = read_phone_block(one.bytes.data(), size_t(one.transfer->actual_length), ncm, [&](const uint8_t* frame, size_t size) {
                if (::write(tap.fd(), frame, size) == ssize_t(size)) ++frames_in;
            });
            if (block == PhoneBlock::Bad) ++bad;
        }
        if (fresh) { fresh = false; show(); }
        if (!ending) receive(one);
    }
    // The interface's frames, as many as there are free transfers. None has a time-out: the first ones wait for Trust.
    void send() {
        while (Transfer* one = free_out()) {
            const ssize_t size = ::read(tap.fd(), one->bytes.data(), one->bytes.size());
            if (size <= 0) return;
            if (size_t(size) < phone_frame_min) continue;
            libusb_fill_bulk_transfer(one->transfer, phone.handle, phone.out, one->bytes.data(), int(size), out_done, one, 0);
            submit(*one);
            if (!one->busy) return;
            ++frames_out;
        }
    }
    void told(Transfer& one) {
        bool halted = false; // a control endpoint clears itself
        if (!ended(one, halted)) return;
        const uint8_t* data = libusb_control_transfer_get_data(one.transfer);
        const int size = one.transfer->actual_length;
        seen.carrier = (size == 1 && data[0] == 4) || (size >= 2 && data[1] == 4);
        show();
    }

    void second() {
        if (in_halted) { in_halted = false; libusb_clear_halt(phone.handle, phone.in); }
        if (out_halted) { out_halted = false; libusb_clear_halt(phone.handle, phone.out); }
        for (auto& one : ins) if (!one.busy && !gone) receive(one);
        if (!seen.received) ask_usbmuxd(seen);
        seen.silent = !seen.received && seen.record && seen.carrier ? seen.silent + 1 : 0;
        if (!carrier.busy && !gone) {
            libusb_fill_control_setup(carrier.bytes.data(), 0xc0, 0x45, 0, 2, 64);
            libusb_fill_control_transfer(carrier.transfer, phone.handle, carrier.bytes.data(), carrier_done, &carrier, 5000);
            submit(carrier);
        }
        show();
    }
    void show() {
        const bool on = phone_cable(seen);
        if (on != cable) {
            uint8_t old[2048];
            if (on) while (::read(tap.fd(), old, sizeof old) > 0) {} // what waited from before
            else for (auto& one : outs) if (one.busy) libusb_cancel_transfer(one.transfer);
            cable = on;
            tap.cable(on);
        }
        seen.address = cable && tap.address();
        say(phone_state(seen));
    }
    void events(long ms) {
        timeval most {ms / 1000, suseconds_t(ms % 1000 * 1000)};
        libusb_handle_events_timeout_completed(usb, &most, nullptr);
    }
    // Every transfer called back before its memory goes.
    void finish() {
        ending = true;
        const auto busy = [&] {
            return carrier.busy || std::any_of(ins.begin(), ins.end(), [](const Transfer& one) { return one.busy; }) ||
                   std::any_of(outs.begin(), outs.end(), [](const Transfer& one) { return one.busy; });
        };
        for (auto& one : ins) if (one.busy) libusb_cancel_transfer(one.transfer);
        for (auto& one : outs) if (one.busy) libusb_cancel_transfer(one.transfer);
        if (carrier.busy) libusb_cancel_transfer(carrier.transfer);
        for (const auto until = Clock::now() + milliseconds(1500); busy() && Clock::now() < until;) events(100);
        note("frames in %llu, out %llu, bad blocks %llu", frames_in, frames_out, bad);
        if (busy()) ::_exit(1);
    }

    libusb_context* usb;
    const Phone phone;
    Tap& tap;
    const bool ncm;
    PhoneSeen& seen;
    std::array<Transfer, 4> ins;
    std::array<Transfer, 8> outs;
    Transfer carrier;
    bool cable = false, gone = false, in_halted = false, out_halted = false, fresh = false, ending = false;
    unsigned errors = 0;
    unsigned long long frames_in = 0, frames_out = 0, bad = 0;
};

// True where the phone has gone or it was told to stop.
bool serve(libusb_context* usb, const Phone& phone, const std::string& name, PhoneSeen& seen) {
    const auto failed = [](const char* what, int result) {
        note("%s: %s", what, result < 0 ? libusb_error_name(result) : "too short");
        return result == LIBUSB_ERROR_NO_DEVICE;
    };
    libusb_set_auto_detach_kernel_driver(phone.handle, 1);
    if (const int result = libusb_claim_interface(phone.handle, phone.interface)) return failed("claim", result);
    uint8_t mac[64] {};
    int result = libusb_control_transfer(phone.handle, 0xc0, 0x00, 0, 2, mac, sizeof mac, 5000);
    if (result < 6) return failed("MAC address", result);
    const bool ncm = libusb_control_transfer(phone.handle, 0x41, 0x04, 0, 2, nullptr, 0, 5000) == 0; // refused by an older phone
    result = libusb_set_interface_alt_setting(phone.handle, phone.interface, phone.alternate);
    if (result) return failed("alternate setting", result);
    Tap tap;
    return tap.open(name, mac) && Link(usb, phone, tap, ncm, seen).run();
}
} // namespace

int main(int count, char** words) {
    if (count != 2 || !*words[1] || std::strlen(words[1]) >= IFNAMSIZ) {
        std::fputs("iphone-link <interface>\n", stderr);
        return 1;
    }
    struct sigaction stop {};
    stop.sa_handler = [](int) { stopping = 1; };
    for (int signal : {SIGINT, SIGTERM}) ::sigaction(signal, &stop, nullptr);
    libusb_context* usb = nullptr;
    if (const int result = libusb_init(&usb)) { note("libusb: %s", libusb_error_name(result)); return 1; }
    say(PhoneState::Starting);
    PhoneSeen seen;
    Phone phone;
    // Half a second between looks; ten seconds for usbmuxd to take its interface.
    for (unsigned looks = 0; !stopping && !find_phone(usb, looks >= 20, phone); ++looks) {
        ask_usbmuxd(seen);
        say(phone_state(seen));
        ::usleep(500000);
    }
    bool well = true;
    if (phone.handle) {
        well = serve(usb, phone, words[1], seen);
        libusb_release_interface(phone.handle, phone.interface);
        libusb_close(phone.handle);
    }
    libusb_exit(usb);
    return well ? 0 : 1;
}
