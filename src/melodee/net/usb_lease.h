// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <arpa/inet.h>
#include <array>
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
// heard before there is a lease: the page cannot open to ask. So it asks by itself, at a look every 30 seconds while no
// lease is held (at once when the cable comes up): it first asks every other address of the MPC's own range
// (192.168.155.2 to .14) with ARP requests of its own, as arping does, all at once, and waits a second for any answer.
// Someone answers: nothing more. That is a computer that does not share (it took its address from the MPC's server,
// whether or not it ever sent the MPC a packet); but also one that shares and keeps an address in the MPC's range too,
// or a device it bridges to that took one there: then the MPC asks for a lease only when need() asks (the Get more tab's
// Try again). No one answers: it asks by DHCP, one DISCOVER waited for three seconds (where it cannot tell, no packet
// socket of its own, it asks too). need() asks at once, three DISCOVERs.
//
// So a computer that shares its internet, with no one answering in the MPC's range, has its lease within a look and its
// DHCP answer: sharing turned on while plugged in, a server started late, a computer back from sleep. The next look
// within 30 s, a second of ARP, its server's offer within the DISCOVER's three seconds (BusyBox's udhcpd offers after
// a check of about two): 34 s and a REQUEST answered, about 35 s at the most. One that does not share is sent no
// DHCP once it answers, and none while it does.
//
// While a lease is held its router (the computer itself) is asked every 10 seconds (router_ms; nothing else asks
// more often than every_ms, 30 s), and at once when need() asks or when someone in the MPC's range was refused
// (below): three ARP requests a second apart, the first answer ends it. A look unanswered has the next come five
// seconds after it began; three unanswered in a row (one, for need() or a refusal) end the lease, about 13 s after the
// first and 23 s after the computer went at the most, and it looks again at once. A computer asleep (USB keeps its
// carrier) loses its lease so, and has it again as above once awake. need() is told yes only when the router answered
// or a lease came: where whether it answers cannot be told, the lease is kept and need() told no. Its address and
// route are looked at every two seconds and put back where something took them away (systemd-networkd drops foreign
// ones when it configures the link again). A cable that goes takes the lease with it.
//
// A Mac that stops sharing may be left with no address on the cable at all: macOS's IPConfiguration still holds the
// lease it had from the MPC's server before sharing began, the address is gone from the interface, and it asks again
// only when the interface's link changes, as a replug does (bootp's IPConfiguration.bproj: on the link inactive past
// LINK_INACTIVE_WAIT_SECS it forgets the address, on the link active again it asks, INIT-REBOOT). The MPC can make
// that change itself: the interface down, its NCM function tells the computer "disconnected", and up, "connected"
// (f_ncm.c ncm_close()/ncm_open() through u_ether.c eth_stop()/eth_open(), in the 6.12 and 6.18 kernels of firmware
// 1.3 and 1.4); the USB audio, MIDI and card functions on the cable are not touched. So the first look after a lease
// ended for its router (its silence, or need()'s look; once need()'s ask is over), the cable still in, where no one
// answers in the MPC's range, turns the link off for five seconds and on again (`ip link set usb0 down`, `up`), once:
// never while a lease is held or someone answers in the range, never again until another lease has ended so, and never
// for a lease udhcpc ended (a NAK, a lease it could not keep), the cable, or stop(). A refusal's end finds the one
// refused answering in the range. A computer asleep has its link turned off and on once while it sleeps, which it does
// not see.
//
// systemd-networkd (255 on the MPC) manages usb0 by /usr/lib/systemd/network/50-usb-gadget.network, whose
// ActivationPolicy=always-up raises a link taken down at once ("Activation policy is "always-up", forcing link up.",
// in the same second as the down, measured on the MPC). So where networkd manages the interface with any policy but
// manual, it is told to leave the link alone for the pause first: the .network it uses, as its own answer names it
// (`networkctl --json=short status usb0`, "NetworkFile"), gets a drop-in of Melodee's in networkd's folder in RAM,
// /run/systemd/network/<that file's name>.d/melodee-relink.conf, holding "[Link] ActivationPolicy=manual" (the folder
// 0755 and the file 0644, as networkd reads them as its own user; a folder that was there stays, and nothing else in
// it is touched), then `networkctl reload`, and networkd's answer is looked at until it says ActivationPolicy=manual
// (networkd 255 takes a reload a moment after it answered), two seconds at the most (policy_ms) from the reload. Where
// any of that fails, it is said once, the drop-in taken away (networkd reloaded where it may have read it) and the link
// left alone. Only then does the link go down; once it is up again the drop-in goes (its folder too, where it was made
// for it and is empty) and networkd is reloaded, which gives it its own setting back; a reload it refuses then is tried
// again every two seconds, said once. Where networkctl is not there, does not answer (no networkd), names no network
// file, or the policy is manual already, the link goes down and up with nothing written. Measured on the MPC with the
// drop-in put there by hand: the reload ("Reconfiguring with ...") left the link, its address and an open ssh
// connection as they were. networkd's own state file (/run/systemd/netif/links/<index>, "This is private data. Do not
// parse.") is not read.
//
// "The link goes down" is logged once `ip link set usb0 down` took and the link stayed down; where ip failed, "would
// not go down" with its exit status; where ip took it down but something else turned it on again at once, or before the
// five seconds were over, that is what is said. Where it did not stay down, nothing waits and the rest is undone. The
// MPC's address stays (the kernel keeps an interface's IPv4 addresses while it is down and puts their routes back as it
// comes up); networkd sees the carrier go and come back, as a cable pulled and put back gives it, on which it
// configures the link again, its DHCP server with it; the SMB server's socket on the interface goes and comes with it
// (ksmbd's netdev events), sshd's listening socket is not closed, and melodee.local's responder joins its group again
// (web/mdns.cpp).
//
// Neither the link nor networkd's drop-in is left behind. run/down says what is to be undone while it is (the
// interface, and the drop-in with whether its folder was made for it): stop() undoes it before it returns. Before the
// drop-in is written (or, with no networkd to tell, just before the link goes off), a guard starts that outlives
// Melodee: /bin/sh with nothing of Melodee's open (its input and output /dev/null), in a session of its own, without
// PR_SET_PDEATHSIG, that sleeps the time networkd is given, the pause and a second (8 s; 6 s with no networkd to tell),
// then runs `ip link set usb0 up`, takes the drop-in away (`rm -f`, and `rmdir` of a folder made for it, which fails
// where anything else is in it) and runs `networkctl reload`; at SIGTERM it does all that at once and ends (systemd
// stopping the unit, which it does when Melodee's process ends, sends SIGTERM to every process left in it), so it never
// holds the stop up. Melodee kills it and its sleep as soon as all that is done. So Melodee killed or crashed in the
// pause leaves the link on again, and networkd as it was, within eight seconds of the guard's start (about eight after
// the link went down: telling networkd takes a fraction of a second). Where both are killed (SIGKILL to the whole
// unit), the next start does it (run/down), and says so only where it was so; doing it again changes nothing.
//
// Sharing turned off to the computer answered at 192.168.155.1: the router's next look (within 10 s, 5 s on average),
// three looks unanswered (13 s), a second of ARP in the range, networkd told (a fraction of a second), the five
// seconds, and the computer's own DHCP (about two seconds from BusyBox's udhcpd): about 26 s on average, 34 s at the
// most. Measured on the MPC with a Mac, the drop-in put there by hand: 26 s.
//
// Who may ask Melodee (may_ask()): loopback; the lease's router, the computer as it is on its own network; and in the
// MPC's own range, anyone while no lease is held (a device the computer bridges into it as well). While a lease is
// held, others the computer bridges to (its Wi-Fi shared too) reach the lease's address, and may take one in the MPC's
// range from its own DHCP server; so in the range only the computer passes then: the peer whose hardware address on the
// interface, as the kernel's neighbour table has it, is the router's, as the lease's own ARP answers give it (the web
// page answers no one else, web/web_app.h only_from()). A request that reached the page leaves the kernel an entry for
// its sender (its SYN was answered), kept with its hardware address while stale; the router's is learnt before the
// lease's address is added. Where either is not known, no one in the range passes while a lease is held. A device that
// forges the computer's hardware and IPv4 addresses on purpose is not told apart: nothing here can.
//
// One refused in the range while a lease is held may be the computer itself: macOS shares through a bridge
// (bridge100) with a hardware address of its own, and turned off, takes an address in the MPC's range on its USB
// interface's. So such a refusal (Peer::Checking, "try again in a moment") has the lease look at its router at once,
// and one look unanswered ends the lease, as for need(); at most one such look every two seconds, so no one keeps the
// thread busy, and a router that answers keeps its lease (the one refused stays refused). The computer that stopped
// sharing is answered a few seconds after its first request: a quarter second for the thread, three of ARP.
//
// Its own thread, at ordinary priority a little below the screen; nothing here is waited for by the service or audio
// threads. Nothing is written but in run/ and, for the pause, networkd's drop-in (both RAM). No sysctl, firewall or
// resolver is touched, and of the daemons only systemd-networkd, told to leave the link alone for the pause and given
// its own setting back after (above). /run is one file system in Melodee's mount namespace and outside it (made a
// slave there, not another mount), so networkd reads what Melodee writes there. (The name servers it keeps are shown
// to Schwung's modules in Melodee's mount namespace alone: schwung/mpc_device.h give_name_servers().)
namespace melodee::net {

enum class LeaseState { Off, NoCable, Asking, Held, None };
const char* lease_state_name(LeaseState state); // "off", "no_cable", "asking", "held", "none"

// may_ask()'s answer: yes; no; not now (in the MPC's range while a lease is held, not the router's hardware address:
// the lease looks at its router, and where it has gone the one refused may pass a moment later).
enum class Peer { Yes, No, Checking };

// An IPv4 range, network order: an address and its mask.
struct Range { uint32_t address = 0, mask = 0; };

// How it runs; the tests make the waits short and name their own programs and folder.
struct LeaseSetup {
    std::string run = "/run/melodee-net"; // its script, what udhcpc said, what it added (RAM only)
    // Where BusyBox's udhcpc and ip are looked for, in turn (firmware 1.3 has both in /usr/sbin): absolute paths alone.
    std::vector<std::string> udhcpc = {"/usr/sbin/udhcpc", "/sbin/udhcpc", "/bin/udhcpc"};
    std::vector<std::string> ip = {"/usr/sbin/ip", "/sbin/ip", "/bin/ip"};
    unsigned every_ms = 30000;            // while no lease is held: a look for a computer in the MPC's range, an ask
    unsigned router_ms = 10000;           // a look at the lease's router while one is held
    unsigned arp_ms = 1000;               // an ARP request's wait for its answer: one a look in the range, three at the
                                          // router
    unsigned verify_ms = 2000;            // a lease held: its address and route looked at
    unsigned again_ms = 5000;             // a look its router did not answer: the next, from its start (router_ms where
                                          // that is sooner)
    unsigned down_ms = 5000;              // the link off, once a lease ended and no one answers (above): longer than
                                          // the 4 s older macOS waited before it took a link as gone
    // systemd-networkd, where it manages the interface (above): its networkctl, looked for in turn (absolute paths
    // alone), the folder in RAM it reads drop-ins from beside its own, and how long its answer is waited for to say
    // that the drop-in is in force.
    std::vector<std::string> networkctl = {"/usr/bin/networkctl", "/bin/networkctl"};
    std::string network_drop_ins = "/run/systemd/network";
    unsigned policy_ms = 2000;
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
    // Any thread, never waiting on the network: whether `peer` (IPv4, network order) is the computer joined by the
    // cable, which alone the web page answers: loopback, the router of the lease held, or in the MPC's own range
    // (LeaseSetup::kept): anyone with no lease, the router's hardware address with one (above). Checking: the lease's
    // thread is told to look at its router.
    Peer may_ask(uint32_t peer) const;

private:
    using Clock = std::chrono::steady_clock;
    struct Child { pid_t pid = -1; bool for_need = false; };
    struct ArpAsk { uint32_t target, from; }; // an address asked for, from one of the MPC's
    using Hardware = std::array<uint8_t, 6>;
    void run();
    void look();                     // one pass: the cable, udhcpc, its events, the lease's state, an ask when due
    bool pause(unsigned ms);         // false: stopped meanwhile
    // 1: one answered (its hardware address in `heard`); 0: none; -1: cannot tell (no packet socket). `rounds` requests
    // each, `arp_ms` apart, all at once in each.
    int arp_answers(const std::vector<ArpAsk>& asked, int rounds, Hardware* heard = nullptr);
    int someone_answers();           // in the MPC's own range, as arp_answers()
    void ask(bool patient);
    void answer_need(bool yes);      // what need() waits for
    void end_child();
    void take_event(const std::string& text);
    bool apply(const Offer& offer, std::string& why, const Hardware* router = nullptr); // its router's hardware address, as heard
    void drop();                     // what it added, as run/held says, taken away
    bool in_place(const Offer& offer) const;
    std::vector<Range> own_on_interface() const; // the interface's addresses, the lease's aside
    std::vector<Range> kept_now() const; // setup.kept and the interface's own addresses
    void publish(LeaseState state, const Offer* held = nullptr);
    void set_router(uint32_t router, const Hardware* heard = nullptr); // for may_ask(): another router unheard as yet
    void say(std::string& said, const std::string& text); // logged where it is not what was said last
    void clean_up_earlier();
    bool write_script(std::string& why);
    void relink();                   // the link off for setup.down_ms and on again, run/down saying so meanwhile
    // The link on and networkd's own setting back (the drop-in taken away, networkd reloaded where it may have read
    // it); then run/down taken away and the guard ended. False where the link would not come up or networkd would not
    // reload: tried again every two seconds (look()).
    bool restore();
    bool undoing() const { return lowered || reload_due || !drop_in.empty(); } // restore() has something left to do
    void end_guard();                // the guard ended (killed) and waited for
    bool link_up() const;            // the interface up (IFF_UP)
    // systemd-networkd's .network for the interface and the ActivationPolicy in force (empty where it does not say), as
    // networkctl answers within `ms`; false where nothing answers so (no networkctl, no networkd, a link not its).
    bool networkd_answer(unsigned ms, std::string& network_file, std::string& policy);
    // The drop-in written, networkd reloaded, and its answer looked at until it says ActivationPolicy=manual,
    // setup.policy_ms at the most from the reload (cut short by stop()); false with why.
    bool tell_networkd(std::string& why);
    bool our_drop_in(const std::string& path) const; // a path relink() would name its drop-in by (run/down)

    const std::string interface, label;
    const LeaseSetup setup;
    mutable std::mutex lock;
    std::condition_variable changed;
    std::thread thread;
    bool started = false, stopping = false;
    bool wanted = false;               // need() asks: the router looked at, or an ask started as soon as none runs
    uint64_t answered = 0;             // what need() asked done (a lease or none)
    bool answered_yes = false;         // the last answer: a lease held, its router answering
    LeaseState now = LeaseState::Off;  // off until the thread's first look
    std::string address_text, dns_text;
    uint32_t router_now = 0;           // the lease's router while it is held or being added; 0 none
    Hardware router_hardware {};       // its hardware address, as it answered the lease's ARP requests
    bool router_heard = false;         // router_hardware is that
    mutable std::atomic<bool> doubted {false}; // may_ask() refused one in the range for its hardware address
    // The thread's own.
    Child child;
    bool cable = false, cable_known = false;
    bool have = false;                 // `offer` is added (run/held says so)
    Offer offer;
    std::string event_seen;
    std::string udhcpc_at, ip_at;      // where they are (program_at())
    Clock::time_point next_look {}, next_verify {}, next_router {}, next_doubt {}, next_raise {};
    unsigned misses = 0;               // the router's looks unanswered in a row
    bool relink_due = false;           // a lease ended for its router: the next look in the MPC's range decides
    bool lowered = false;              // the link is off by Melodee's doing (run/down), to be turned on
    pid_t guard = -1;                  // the shell that turns it on should Melodee end meanwhile (relink()), -1 none
    std::string networkctl_at;         // where networkctl is (program_at()); empty none
    std::string drop_in;               // relink()'s drop-in for networkd while it may be there (run/down names it)
    bool folder_made = false;          // its folder made for it: taken away with it, where empty
    bool reload_due = false;           // networkd may hold the drop-in in force: reloaded once it is gone
    std::string refusal_said, start_said, arp_said, raise_said, networkd_said; // what was logged last of each
    bool usable = false;               // the script is written, its folder is ours, and udhcpc and ip are there
};

// What udhcpc's event says, as its script writes it down (one value a line: the address, the mask, the routers, the
// DNS servers), checked: dotted IPv4 addresses alone, a mask of /8 to /30, an address that is neither the range's
// first nor its last, a router in the range (the first such of those named), DNS servers that are ordinary unicast
// addresses (at most three; the others left out); and nothing of it in `kept` (address, router or range). False with
// why. Plain C++, for the tests.
bool check_offer(const std::string& ip, const std::string& subnet, const std::string& routers, const std::string& dns,
                 const std::vector<Range>& kept, Offer& offer, std::string& why);
// systemd-networkd's answer for one link, as `networkctl --json=short status IFACE` gives it (systemd 255's link
// description, one JSON object): its top-level "NetworkFile" and "ActivationPolicy" (empty where it has none), nothing
// nested or escaped in another member taken for them. False where it is not one object, names no network file, or its
// "Name" is not `interface`. Plain C++, for the tests.
bool networkd_link(const std::string& json, const std::string& interface, std::string& network_file, std::string& policy);
// "a.b.c.d", nothing else (no leading zeros, no spaces): the address in network order.
bool ipv4_text(const std::string& text, uint32_t& address);
std::string ipv4_name(uint32_t address);
// The first of `places` that is an absolute path to a program (a file that runs, or a link to one); empty none.
std::string program_at(const std::vector<std::string>& places);

} // namespace melodee::net
