// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <vector>

// The internet a computer shares over the MPC's USB-C cable. usb0 is the MPC's own network (192.168.155.1/28 and its
// DHCP server, systemd-networkd's), which offers no router. A computer that shares its internet answers DHCP in a range
// of its own (macOS 192.168.2.1, Windows 192.168.137.1, Linux 10.42.0.1), so the MPC asks it for a lease there: a second
// address on usb0 beside its own, which stays, with its DHCP server, as it was.
//
// BusyBox udhcpc asks, a child of Melodee's in the foreground (it ends with Melodee, PR_SET_PDEATHSIG, a kill too),
// with a script of ours in run/ that only writes down what each of udhcpc's events says. Melodee checks every value of
// it, then adds the address (labelled <interface>:melodee) and a default route through the lease's router (metric 2048,
// protocol 77) with ip, and keeps the DNS servers offered for libcurl (https.h use_name_servers()): the MPC's
// /etc/resolv.conf names a resolver on localhost alone (::1, 127.0.0.1), which knows nothing of usb0, and nothing
// system-wide is set for names. An offer is refused whose address, router or range lies in a range the MPC keeps (its own
// 192.168.155.0/28, whose server is its own, and every other address on the interface), whose mask is wider than /8,
// or that names no router in its range. The kernel itself proves what is Melodee's when it is taken away: the address
// is deleted by its label, the route by its protocol and metric, and only as run/held says they were added (what an
// earlier run left, Melodee killed, is taken away at the next start the same way).
//
// rp_filter is 2 on usb0 and there is no default route, so nothing from a computer outside the MPC's range is even
// heard before there is a lease: the page cannot open to ask. So it asks by itself: when the cable comes up, when
// need() asks, and at a look every 30 seconds while no computer answers in the MPC's own range. A look asks each
// computer /proc/net/arp lists there (it keeps stale ones) with ARP requests of its own, as arping does: three a
// second apart, the first answer ends it. Nothing is asked while one answers or while a lease is held. A computer
// that never sent the MPC a packet leaves no entry, and nothing simple tells it is there: then it is asked at each look
// for three minutes after the cable came up, need() asked or a computer stopped answering, and once every five
// minutes after that. An ask from a look is one DISCOVER, waited for three seconds.
//
// So a computer that turns sharing on while plugged in, having talked to the MPC (the page open, a file shared), has
// its lease within a look and about seven seconds (30 s; three ARP requests; its DHCP answer): 37 s at the most. One
// never heard from that starts sharing after those first three minutes: within five minutes and those seconds, or at
// once when need() asks.
//
// While a lease is held its router is asked the same way every 30 seconds, and at once when need() asks: three looks
// unanswered in a row (one, for need(), whose fetch failed already) end it, and it looks again. Its address and route
// are looked at every two seconds and put back where something took them away (systemd-networkd drops foreign ones
// when it configures the link again). A cable that goes takes the lease with it; one that comes asks again.
//
// Who may ask Melodee (may_ask()): the MPC's own range, the lease's router (the computer itself, as it is on its own
// network) and loopback. Others on the computer's shared network reach the lease's address too (macOS bridges every
// port it shares to): the web page answers none of them (web/web_app.h only_from()).
//
// Its own thread, at ordinary priority a little below the screen; nothing here is waited for by the service or audio
// threads. Nothing is written but in run/ (RAM), and no sysctl, firewall, resolver or other daemon is touched.
namespace melodee::net {

enum class LeaseState { Off, NoCable, Asking, Held, None };
const char* lease_state_name(LeaseState state); // "off", "no_cable", "asking", "held", "none"

// An IPv4 range, network order: an address and its mask.
struct Range { uint32_t address = 0, mask = 0; };

// How it runs; the tests make the waits short and name their own programs and folder.
struct LeaseSetup {
    std::string run = "/run/melodee-net"; // its script, what udhcpc said, what it added (RAM only)
    // Where BusyBox's udhcpc and ip are looked for, in turn (firmware 1.3 has both in /usr/sbin): absolute paths alone.
    std::vector<std::string> udhcpc = {"/usr/sbin/udhcpc", "/sbin/udhcpc", "/bin/udhcpc"};
    std::vector<std::string> ip = {"/usr/sbin/ip", "/sbin/ip", "/bin/ip"};
    unsigned every_ms = 30000;            // a look: for a computer in the MPC's range, or at the lease's router
    unsigned early_ms = 180000;           // asked at each look nobody answers, this long after the cable, need() or a
                                          // computer that stopped answering
    unsigned seldom_ms = 300000;          // after that, an ask this often at the most
    unsigned arp_ms = 1000;               // an ARP request's wait for its answer; three a look
    unsigned verify_ms = 2000;            // a lease held: its address and route looked at
    std::vector<Range> kept = {{htonl(0xc0a89b00u), htonl(0xfffffff0u)}}; // never leased: the MPC's 192.168.155.0/28
};

// A lease, as checked: the address with its mask, the router, the DNS servers (at most three). Network order.
struct Offer { uint32_t address = 0, mask = 0, router = 0; std::vector<uint32_t> dns; };

class UsbLease {
public:
    explicit UsbLease(std::string interface = "usb0", LeaseSetup setup = {});
    ~UsbLease(); // stop()
    UsbLease(const UsbLease&) = delete;
    UsbLease& operator=(const UsbLease&) = delete;

    void start();
    void stop();       // stop() takes away the address and route it added, nothing else
    bool need(unsigned wait_ms, const std::atomic<bool>& stop); // asks now; true once a lease with a router is held
    LeaseState state() const;
    std::string address() const;
    std::string dns() const;         // "a,b", of the lease held; empty none
    // Any thread: whether `peer` (IPv4, network order) is the computer joined by the cable, which alone the web page
    // answers: in the MPC's own range (LeaseSetup::kept), the router of the lease held, or loopback.
    bool may_ask(uint32_t peer) const;

private:
    using Clock = std::chrono::steady_clock;
    struct Child { pid_t pid = -1; bool for_need = false; };
    struct ArpAsk { uint32_t target, from; }; // an address asked for, from one of the MPC's in its range
    void run();
    void look();                     // one pass: the cable, udhcpc, its events, the lease's state, an ask when due
    bool pause(unsigned ms);         // false: stopped meanwhile
    int arp_answers(const std::vector<ArpAsk>& asked); // 1: one answered; 0: none; -1: cannot tell (no packet socket)
    bool someone_answers();          // a computer in the MPC's own range answers
    void ask(bool patient);
    void end_child();
    void take_event(const std::string& text);
    bool apply(const Offer& offer, std::string& why);
    void drop();                     // what it added, as run/held says, taken away
    bool in_place(const Offer& offer) const;
    std::vector<Range> own_on_interface() const; // the interface's addresses, the lease's aside
    std::vector<Range> kept_now() const; // setup.kept and the interface's own addresses
    void publish(LeaseState state, const Offer* held = nullptr);
    void set_router(uint32_t router); // for may_ask()
    void say(std::string& said, const std::string& text); // logged where it is not what was said last
    void clean_up_earlier();
    bool write_script(std::string& why);

    const std::string interface, label;
    const LeaseSetup setup;
    mutable std::mutex lock;
    std::condition_variable changed;
    std::thread thread;
    bool started = false, stopping = false;
    bool wanted = false;               // need() asks: the router looked at, or an ask started as soon as none runs
    uint64_t answered = 0;             // what need() asked done (a lease or none)
    LeaseState now = LeaseState::Off;  // off until the thread's first look
    std::string address_text, dns_text;
    uint32_t router_now = 0;           // the lease's router while it is held or being added; 0 none
    // The thread's own.
    Child child;
    bool cable = false, cable_known = false;
    bool have = false;                 // `offer` is added (run/held says so)
    Offer offer;
    std::string event_seen;
    std::string udhcpc_at, ip_at;      // where they are (program_at())
    Clock::time_point next_look {}, next_verify {}, next_router {}, quiet_since {}, last_ask {};
    unsigned misses = 0;               // the router's looks unanswered in a row
    bool asked_once = false;           // last_ask is one
    std::string refusal_said, start_said, arp_said; // what was logged last of each
    bool usable = false;               // the script is written, its folder is ours, and udhcpc and ip are there
};

// What udhcpc's event says, as its script writes it down (one value a line: the address, the mask, the routers, the
// DNS servers), checked: dotted IPv4 addresses alone, a mask of /8 to /30, an address that is neither the range's
// first nor its last, a router in the range (the first such of those named), DNS servers that are ordinary unicast
// addresses (at most three; the others left out); and nothing of it in `kept` (address, router or range). False with
// why. Plain C++, for the tests.
bool check_offer(const std::string& ip, const std::string& subnet, const std::string& routers, const std::string& dns,
                 const std::vector<Range>& kept, Offer& offer, std::string& why);
// "a.b.c.d", nothing else (no leading zeros, no spaces): the address in network order.
bool ipv4_text(const std::string& text, uint32_t& address);
std::string ipv4_name(uint32_t address);
// The first of `places` that is an absolute path to a program (a file that runs, or a link to one); empty none.
std::string program_at(const std::vector<std::string>& places);

} // namespace melodee::net
