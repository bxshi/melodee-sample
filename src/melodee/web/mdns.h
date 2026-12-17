// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

// Answers multicast DNS (RFC 6762) for one name, "melodee.local", so a
// computer on the MPC's USB-C network opens the web page (web/web_app.h) at
// http://melodee.local. A questions for that name are answered with the
// MPC's IPv4 address in the asking computer's own range, sent from that
// address (address_for()): 192.168.155.1 to a computer the MPC's DHCP server
// gave an address, the lease's to one that shares its internet over the
// cable and is on its own range alone (net/usb_lease.h), whose filter would
// drop an answer from another range. An address that comes (the lease) is
// announced, from itself, as the name is at the start. While File
// sharing serves the card (base drivers/file_share.h), the SMB server is
// offered too (DNS-SD, RFC 6763): "Melodee" of type _smb._tcp, port 445 on
// melodee.local, which a computer's file browser lists by itself.
// systemd-resolved keeps answering for the MPC's own name (mpc-sample.local)
// on the same port: both sockets share it (SO_REUSEADDR), and each multicast
// packet reaches both. It stops with Melodee, so the name goes with it.
namespace melodee::web {

constexpr const char* mdns_name = "melodee.local";
constexpr const char* mdns_smb_type = "_smb._tcp.local";
constexpr const char* mdns_smb_name = "Melodee._smb._tcp.local";

// One of the MPC's IPv4 addresses with its mask, network order.
struct OwnAddress { uint32_t address, mask; };
// The address of `own` whose range holds `asker` (the narrowest, where two do), else the first; 0 with none. Network
// order. The first is the MPC's own: own_addresses() lists an interface's own address before its labelled ones.
uint32_t address_for(uint32_t asker, const std::vector<OwnAddress>& own);

// The interface the name is answered on (the first of them alone is joined): the place in `all`, which is as the
// kernel lists the addresses, of one with a cable (running), else one without; among those an interface's own address
// before a labelled one (the lease's). So a USB Ethernet adapter (net/adapter.h) beside a usb0 with no computer on it,
// and beside an iPhone, which comes after the others with a cable as it does there.
struct Candidate { unsigned index; bool running, labelled; bool phone = false; };
size_t first_interface(const std::vector<Candidate>& all); // 0 with none

class Mdns {
public:
    ~Mdns() { stop(); }
    // Its own thread; announces the name twice, a second apart. While the MPC has no address yet (networkd still
    // configuring usb0) it looks again each second and answers from then on. It looks at the addresses each second,
    // and announces one that came twice, from itself.
    bool start(std::string& error);
    void stop();
    // Any thread: offer the SMB server or not. On announces it twice; off says goodbye (TTL 0).
    void share_files(bool on) { smb.store(on); }

private:
    void run();
    int socket_fd = -1;
    std::atomic<bool> stopping {false}, smb {false};
    std::thread thread;
};

// The answer to one mDNS packet `query` (`size` bytes) for `name` at
// `address` (network order), or empty when it asks nothing of `name`.
// `legacy`: a one-shot query from a port other than 5353, answered with
// its id and question, as RFC 6762 6.7 says. `smb`: the SMB server is
// offered, so questions for _smb._tcp, for "Melodee" of that type and for
// the list of types (_services._dns-sd._udp) are answered too. Plain C++,
// for the tests.
std::vector<uint8_t> mdns_answer(const uint8_t* query, size_t size, const std::string& name, uint32_t address, bool legacy, bool smb = false);
// An unsolicited announcement of `name` at `address`, with the SMB server's
// records when `smb`; `goodbye`: those records' end (TTL 0) instead.
std::vector<uint8_t> mdns_announce(const std::string& name, uint32_t address, bool smb = false, bool goodbye = false);

} // namespace melodee::web
