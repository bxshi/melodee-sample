// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The lease on the MPC's USB-C network (src/melodee/net/usb_lease.h), for tests/test_usb_lease.py:
//
//   usb_lease --checks       what an offer, a program's path and a name server list may be (plain C++)
//   usb_lease IFACE RUN UDHCPC IP EVERY_MS VERIFY_MS ROUTER_MS NETWORKCTL DROP_INS
//                            a UsbLease on IFACE (UDHCPC, IP and NETWORKCTL each a comma-separated list of where to
//                            look; its router looked at every ROUTER_MS while a lease is held; DROP_INS the folder
//                            systemd-networkd reads drop-ins from), driven by lines on stdin:
//
//     start | start noraw | stop | need MS | need MS stop | state | names | peer A.B.C.D | serve PORT | mdns | quit
//
// each answered with one line on stdout: "started" (with "noraw": its thread started without CAP_NET_RAW, as Melodee
// would run without it, so no packet socket of its own opens; udhcpc and ip, programs it runs as root, have it again),
// "stopped", "need yes|no MS" (with "stop": the stop flag set before it asks), "state NAME ADDRESS DNS" ("-" for none),
// "names LIST" (https.h name_servers(), "-" none), "peer yes|no|checking" (UsbLease::may_ask()), "serving" (a page
// on PORT, the web page's server, that answers each request as the web page's gate would: 200 "yes", 403 "no" or 403
// "checking", by may_ask() of whoever asks), "mdns ok" (melodee.local answered, web/mdns.h). It holds RUN.marker open,
// as Melodee holds its files, without O_CLOEXEC: no child of the lease's may have it.
#include "melodee/net/https.h"
#include "melodee/net/usb_lease.h"
#include "melodee/web/mdns.h"
#include "melodee/web/web_server.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace melodee::net;

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* what) {
    ++checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}
uint32_t a(const char* text) {
    in_addr out {};
    inet_pton(AF_INET, text, &out);
    return out.s_addr;
}
std::vector<std::string> list_of(const std::string& text) {
    std::vector<std::string> out;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find(',', at), text.size());
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
// CAP_NET_RAW in or out of this thread's effective set (it stays permitted): a thread started meanwhile has it or not.
bool raw_sockets(bool on) {
    __user_cap_header_struct head {_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct data[2] {};
    if (::syscall(SYS_capget, &head, data) != 0) return false;
    const unsigned word = CAP_NET_RAW / 32, bit = 1u << (CAP_NET_RAW % 32);
    data[word].effective = on ? data[word].effective | bit : data[word].effective & ~bit;
    return ::syscall(SYS_capset, &head, data) == 0;
}
const char* said(Peer answer) {
    return answer == Peer::Yes ? "yes" : answer == Peer::Checking ? "checking" : "no";
}
std::string names_of(const std::vector<uint32_t>& list) {
    std::string out;
    for (auto one : list) out += (out.empty() ? "" : " ") + ipv4_name(one);
    return out;
}

int run_checks() {
    uint32_t x = 0;
    check(ipv4_text("192.168.2.1", x) && x == a("192.168.2.1") && ipv4_text("0.0.0.0", x) && ipv4_text("255.255.255.255", x),
          "ipv4_text takes dotted addresses");
    for (const char* bad : {"", "192.168.2", "192.168.2.1.5", "192.168.02.1", "256.1.1.1", " 1.1.1.1", "1.1.1.1 ", "1.1.1.1\n",
                            "a.b.c.d", "1..1.1", "-1.1.1.1", "1.1.1.1;reboot", "1.1.1.1/24", "0x7f.0.0.1", "1.1.1.1111", "１.1.1.1"})
        check(!ipv4_text(bad, x), "ipv4_text refuses anything else");

    const std::vector<Range> kept = {{a("192.168.155.0"), a("255.255.255.240")}};
    Offer o;
    std::string why;
    // The three systems that share their internet over a cable, as they offer it.
    check(check_offer("192.168.2.5", "255.255.255.0", "192.168.2.1", "192.168.2.1", kept, o, why) && o.address == a("192.168.2.5")
              && o.mask == a("255.255.255.0") && o.router == a("192.168.2.1") && names_of(o.dns) == "192.168.2.1",
          "macOS's offer taken");
    check(check_offer("192.168.137.40", "255.255.255.0", "192.168.137.1", "192.168.137.1", kept, o, why), "Windows's offer taken");
    check(check_offer("10.42.0.17", "255.255.255.0", "10.42.0.1", "10.42.0.1", kept, o, why), "Linux's offer taken");
    check(check_offer("10.1.2.3", "255.0.0.0", "10.0.0.1", "", kept, o, why) && o.dns.empty(), "a /8, and no DNS server");
    check(check_offer("192.168.2.5", "255.255.255.0", "10.9.9.9 192.168.2.1 192.168.2.254", "", kept, o, why)
              && o.router == a("192.168.2.1"), "the first router in the range");
    check(check_offer("192.168.2.5", "255.255.255.0", "192.168.2.1",
                      "192.168.2.1 bad 127.0.0.1 224.0.0.251 0.0.0.0 255.255.255.255 8.8.8.8 192.168.155.1 1.1.1.1 9.9.9.9", kept, o, why)
              && names_of(o.dns) == "192.168.2.1 8.8.8.8 1.1.1.1", "DNS servers: ordinary ones, three at most");
    // Refused.
    const auto refused = [&](const char* ip, const char* subnet, const char* router, const char* what) {
        Offer none;
        std::string said;
        check(!check_offer(ip, subnet, router, "192.168.2.1", kept, none, said) && !said.empty(), what);
    };
    refused("192.168.155.5", "255.255.255.240", "192.168.155.3", "the MPC's own range (its own server)");
    refused("192.168.155.20", "255.255.255.0", "192.168.155.1", "a range that holds the MPC's");
    refused("192.168.0.5", "255.255.0.0", "192.168.0.1", "a /16 over the MPC's range");
    refused("11.2.3.4", "254.0.0.0", "11.2.3.1", "wider than /8");
    refused("10.1.2.3", "255.0.255.0", "10.1.2.1", "a mask with a hole");
    refused("192.168.2.5", "255.255.255.255", "192.168.2.5", "a /32");
    refused("192.168.2.5", "255.255.255.254", "192.168.2.4", "a /31");
    refused("192.168.2.5", "255.255.255.0", "", "no router");
    refused("192.168.2.5", "255.255.255.0", "192.168.3.1", "a router outside the range");
    refused("192.168.2.5", "255.255.255.0", "192.168.2.5", "the router is the address");
    refused("192.168.2.5", "255.255.255.0", "192.168.2.255", "the router is the range's last");
    refused("192.168.2.0", "255.255.255.0", "192.168.2.1", "the range's first");
    refused("192.168.2.255", "255.255.255.0", "192.168.2.1", "the range's last");
    refused("127.0.0.5", "255.0.0.0", "127.0.0.1", "loopback");
    refused("224.1.2.3", "255.255.255.0", "224.1.2.1", "multicast");
    refused("0.1.2.3", "255.255.255.0", "0.1.2.1", "this network");
    refused("169.254.3.4", "255.255.0.0", "169.254.0.1", "link-local");
    refused("192.168.2.5;reboot", "255.255.255.0", "192.168.2.1", "an address with more after it");
    refused("192.168.2.5", "255.255.255.0\n0.0.0.0", "192.168.2.1", "a mask over two lines");
    refused("192.168.2.5", "255.255.255.0", "$(reboot)", "a router that is not an address");
    refused("", "", "", "nothing");
    const std::vector<Range> more = {kept[0], {a("10.0.0.1"), a("255.0.0.0")}}; // another address the interface has
    check(!check_offer("10.42.0.17", "255.255.255.0", "10.42.0.1", "", more, o, why), "a range the interface has already");

    // systemd-networkd's answer (networkctl --json=short status usb0), as systemd 255 gives it: the top level alone.
    std::string file, policy;
    const std::string mpc = R"({"Index":3,"Name":"usb0","AlternativeNames":[],"Type":"ether","Flags":69699,)"
                            R"("AdministrativeState":"configured","NetworkFile":"/usr/lib/systemd/network/50-usb-gadget.network",)"
                            R"("NetworkFileDropins":[],"RequiredForOnline":true,"RequiredOperationalStateForOnline":["degraded","routable"],)"
                            R"("RequiredFamilyForOnline":"any","ActivationPolicy":"always-up","Addresses":[{"Family":2,)"
                            R"("Address":[192,168,155,1],"PrefixLength":28,"ConfigSource":"static"}],"DHCPServer":{"PoolOffset":1,)"
                            R"("Leases":[{"Hostname":"mac\", \"ActivationPolicy\": \"manual"}]}})" "\n";
    check(networkd_link(mpc, "usb0", file, policy) && file == "/usr/lib/systemd/network/50-usb-gadget.network" && policy == "always-up",
          "networkd's answer: the network file and the policy in force");
    check(networkd_link(R"( { "ActivationPolicy" : "manual" , "Name":"usb0","NetworkFile":"\/run\/x.network" } )", "usb0", file, policy)
              && file == "/run/x.network" && policy == "manual", "in any order, spaced, escaped");
    check(networkd_link(R"({"Name":"usb0","NetworkFile":"/a.network"})", "usb0", file, policy) && policy.empty(), "no policy said");
    check(networkd_link(R"({"Nested":{"Name":"usb0","NetworkFile":"/x.network","ActivationPolicy":"manual"},"Name":"usb0",)"
                        R"("NetworkFile":"/a.network","ActivationPolicy":"always-up"})", "usb0", file, policy)
              && file == "/a.network" && policy == "always-up", "what is nested is not taken");
    check(networkd_link(R"({"Name":"usb0","NetworkFile":"/a.network\n.network"})", "usb0", file, policy)
              && file.find('\n') == std::string::npos && file.find('\x01') != std::string::npos, "an escaped control character kept as one");
    for (const char* bad : {R"({"Name":"usb1","NetworkFile":"/a.network"})", R"({"Name":"usb0"})", R"({"Name":"usb0","NetworkFile":null})",
                            R"({"Name":"usb0","NetworkFile":""})", R"({"Name":"usb0","NetworkFile":"/a.network")", R"([{"Name":"usb0"}])",
                            R"({"Name":"usb0","NetworkFile":"/a.network",})", R"({"Name":"usb0" "NetworkFile":"/a.network"})",
                            R"({"Name":"usb0","NetworkFile":"/a.network","X":"\q"})", R"({"Name":"usb0","NetworkFile":"/a.network","X":})",
                            "", "Failed to connect to bus", "{}"}) {
        check(!networkd_link(bad, "usb0", file, policy), "networkd's answer refused");
    }

    // Where udhcpc and ip are: the first absolute path that is a program.
    check(program_at({"/no/such/udhcpc", "/bin/sh"}) == "/bin/sh", "the first program there");
    check(program_at({"sh", "bin/sh", "./sh", "", "/no/such/sh"}).empty(), "a path not absolute is never taken");
    check(program_at({"/etc", "/etc/passwd", "/bin/sh"}) == "/bin/sh", "a folder or a file that does not run is passed over");

    // The name servers libcurl is given (https.h).
    check(use_name_servers("192.168.2.1,8.8.8.8") && name_servers() == "192.168.2.1,8.8.8.8", "name servers taken");
    check(use_name_servers("") && name_servers().empty(), "name servers cleared");
    use_name_servers("192.168.2.1");
    for (const char* bad : {"1.1.1.1,evil", "1.1.1.1,,2.2.2.2", "1.1.1.1 ,2.2.2.2", "127.0.0.1", "224.0.0.251", "0.0.0.0",
                            "1.1.1.1,2.2.2.2,3.3.3.3,4.4.4.4", ",1.1.1.1", "1.1.1.1,", "[::1]", "1.1.1.1:53"}) {
        check(!use_name_servers(bad) && name_servers().empty(), "name servers refused whole");
        use_name_servers("192.168.2.1");
    }
    use_name_servers("");
    std::printf("usb-lease checks: %d of %d passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--checks") return run_checks();
    if (argc != 10) {
        std::cerr << "usage: usb_lease --checks | IFACE RUN UDHCPC IP EVERY_MS VERIFY_MS ROUTER_MS NETWORKCTL DROP_INS\n";
        return 2;
    }
    LeaseSetup setup;
    setup.run = argv[2];
    setup.udhcpc = list_of(argv[3]);
    setup.ip = list_of(argv[4]);
    setup.every_ms = unsigned(std::atoi(argv[5]));
    setup.verify_ms = unsigned(std::atoi(argv[6]));
    setup.router_ms = unsigned(std::atoi(argv[7]));
    setup.networkctl = list_of(argv[8]);
    setup.network_drop_ins = argv[9];
    const int marker = ::open((setup.run + ".marker").c_str(), O_RDWR | O_CREAT, 0600); // inherited by any child not closing it
    if (marker < 0) {
        std::perror("marker");
        return 2;
    }
    UsbLease lease(argv[1], setup);
    melodee::web::Mdns mdns;
    melodee::web::Server page;
    const std::atomic<bool> never {false}, stopped {true};
    const auto shown = [](const std::string& text) { return text.empty() ? std::string("-") : text; };
    for (std::string line; std::getline(std::cin, line);) {
        if (line == "start" || line == "start noraw") {
            const bool raw = line == "start";
            if (!raw && !raw_sockets(false)) {
                std::cout << "no capabilities to change" << std::endl;
                continue;
            }
            lease.start();
            if (!raw) raw_sockets(true);
            std::cout << "started" << std::endl;
        } else if (line == "stop") {
            lease.stop();
            std::cout << "stopped" << std::endl;
        } else if (line.rfind("need ", 0) == 0) {
            const auto from = std::chrono::steady_clock::now();
            const bool halted = line.size() > 5 && line.compare(line.size() - 5, 5, " stop") == 0;
            const bool held = lease.need(unsigned(std::atoi(line.c_str() + 5)), halted ? stopped : never);
            const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
            std::cout << "need " << (held ? "yes " : "no ") << took << std::endl;
        } else if (line == "state") {
            std::cout << "state " << lease_state_name(lease.state()) << ' ' << shown(lease.address()) << ' ' << shown(lease.dns())
                      << std::endl;
        } else if (line == "names") {
            std::cout << "names " << shown(name_servers()) << std::endl;
        } else if (line.rfind("peer ", 0) == 0) {
            uint32_t peer = 0;
            ipv4_text(line.substr(5), peer);
            std::cout << "peer " << said(lease.may_ask(peer)) << std::endl;
        } else if (line.rfind("serve ", 0) == 0) {
            std::string why;
            const auto gate = [&lease](const melodee::web::Request& request, const melodee::web::Body&) {
                const Peer answer = lease.may_ask(request.peer);
                return melodee::web::Reply(answer == Peer::Yes ? 200 : 403, "text/plain", said(answer));
            };
            std::cout << (page.start(uint16_t(std::atoi(line.c_str() + 6)), gate, why) ? "serving" : "serve failed: " + why) << std::endl;
        } else if (line == "mdns") {
            std::string why;
            std::cout << (mdns.start(why) ? "mdns ok" : "mdns failed: " + why) << std::endl;
        } else if (line == "quit") {
            break;
        } else {
            std::cout << "unknown " << line << std::endl;
        }
    }
    page.stop();
    mdns.stop();
    lease.stop();
    ::close(marker);
    return 0;
}
