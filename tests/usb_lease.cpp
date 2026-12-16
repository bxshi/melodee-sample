// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The lease on the MPC's USB-C network (src/melodee/net/usb_lease.h), for tests/test_usb_lease.py:
//
//   usb_lease --checks                                       what an offer and a name server list may be (plain C++)
//   usb_lease IFACE RUN UDHCPC IP EVERY_MS PROBE_MS VERIFY_MS a UsbLease on IFACE, driven by lines on stdin:
//
//     start | stop | need MS | state | names | mdns | quit
//
// each answered with one line on stdout: "started", "stopped", "need yes|no MS", "state NAME ADDRESS DNS" ("-" for
// none), "names LIST" (https.h name_servers(), "-" none), "mdns ok" (melodee.local answered, web/mdns.h).
#include "melodee/net/https.h"
#include "melodee/net/usb_lease.h"
#include "melodee/web/mdns.h"
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdio>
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
    if (argc != 8) {
        std::cerr << "usage: usb_lease --checks | IFACE RUN UDHCPC IP EVERY_MS PROBE_MS VERIFY_MS\n";
        return 2;
    }
    LeaseSetup setup;
    setup.run = argv[2];
    setup.udhcpc = argv[3];
    setup.ip = argv[4];
    setup.every_ms = unsigned(std::atoi(argv[5]));
    setup.probe_ms = unsigned(std::atoi(argv[6]));
    setup.verify_ms = unsigned(std::atoi(argv[7]));
    UsbLease lease(argv[1], setup);
    melodee::web::Mdns mdns;
    const std::atomic<bool> never {false};
    const auto shown = [](const std::string& text) { return text.empty() ? std::string("-") : text; };
    for (std::string line; std::getline(std::cin, line);) {
        if (line == "start") {
            lease.start();
            std::cout << "started" << std::endl;
        } else if (line == "stop") {
            lease.stop();
            std::cout << "stopped" << std::endl;
        } else if (line.rfind("need ", 0) == 0) {
            const auto from = std::chrono::steady_clock::now();
            const bool held = lease.need(unsigned(std::atoi(line.c_str() + 5)), never);
            const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
            std::cout << "need " << (held ? "yes " : "no ") << took << std::endl;
        } else if (line == "state") {
            std::cout << "state " << lease_state_name(lease.state()) << ' ' << shown(lease.address()) << ' ' << shown(lease.dns())
                      << std::endl;
        } else if (line == "names") {
            std::cout << "names " << shown(name_servers()) << std::endl;
        } else if (line == "mdns") {
            std::string why;
            std::cout << (mdns.start(why) ? "mdns ok" : "mdns failed: " + why) << std::endl;
        } else if (line == "quit") {
            break;
        } else {
            std::cout << "unknown " << line << std::endl;
        }
    }
    mdns.stop();
    lease.stop();
    return 0;
}
