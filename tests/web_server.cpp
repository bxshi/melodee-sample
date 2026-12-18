// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The web page's server (src/melodee/web/web_server.h) on a free port: what it refuses, and a body read whole.
#include "melodee/web/card_files.h"
#include "melodee/web/mdns.h"
#include <filesystem>
#include <fstream>
#include "melodee/web/web_server.h"
#include <algorithm>
#include <cstring>
#include <vector>
#include <atomic>
#include <chrono>
#include <thread>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace melodee::web;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}

// Sends `request` raw, then `body_bytes` bytes of 'x', and returns everything the server answered.
std::string ask(uint16_t port, const std::string& request, size_t body_bytes = 0) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) { ::close(fd); return {}; }
    ::send(fd, request.data(), request.size(), MSG_NOSIGNAL);
    std::string chunk(8192, 'x');
    for (size_t sent = 0; sent < body_bytes;) {
        ssize_t n = ::send(fd, chunk.data(), std::min(chunk.size(), body_bytes - sent), MSG_NOSIGNAL);
        if (n <= 0) break;
        sent += size_t(n);
    }
    std::string out;
    char buffer[4096];
    for (ssize_t n; (n = ::recv(fd, buffer, sizeof(buffer), 0)) > 0;) out.append(buffer, size_t(n));
    ::close(fd);
    return out;
}

bool status_is(const std::string& reply, int status) { return reply.rfind("HTTP/1.1 " + std::to_string(status) + " ", 0) == 0; }
std::string body_of(const std::string& reply) { auto at = reply.find("\r\n\r\n"); return at == std::string::npos ? "" : reply.substr(at + 4); }
} // namespace

int main() {
    check(json_text("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\n\\u0001\"", "json_text escapes");
    check(url_decode("Melodee%20Poly+v1.zip") == "Melodee Poly v1.zip", "url_decode");
    check(host_allowed("192.168.155.1:8080") && host_allowed("192.168.155.1") && host_allowed("localhost:8080")
          && host_allowed("[::1]:8080") && host_allowed("melodee.local") && host_allowed("MPC-Sample.local:80"),
          "host_allowed takes addresses and .local names");
    check(!host_allowed("") && !host_allowed("evil.example") && !host_allowed("evil.example:8080")
          && !host_allowed("192.168.155.1.evil.example") && !host_allowed("melodee.local.evil.example")
          && !host_allowed(".local"), "host_allowed refuses names");
    check(origin_allowed("", "melodee.local") && origin_allowed("http://melodee.local", "melodee.local")
          && origin_allowed("http://MELODEE.local:8080", "melodee.local:8080") && origin_allowed("https://192.168.155.1", "192.168.155.1"),
          "origin_allowed takes no Origin and the page's own");
    check(!origin_allowed("null", "melodee.local") && !origin_allowed("http://evil.example", "melodee.local")
          && !origin_allowed("http://melodee.local", "melodee.local:8080") && !origin_allowed("http://melodee.local.evil.example", "melodee.local")
          && !origin_allowed("http://melodee.local", ""), "origin_allowed refuses other sites and null");
    // A computer sharing its internet reaches the MPC at the address it leased there (net/usb_lease.h), by number or
    // by melodee.local, which answers it with that address.
    check(host_allowed("192.168.2.5") && host_allowed("192.168.2.5:80") && host_allowed("10.42.0.17:8080")
          && host_allowed("192.168.137.40") && host_allowed("melodee.local:80"), "host_allowed takes a leased address");

    // melodee.local's address for the computer asking: the MPC's own in its range, the lease's in the sharing
    // computer's, the MPC's own (the first) for anyone else.
    const auto ipv4 = [](const char* text) { in_addr a {}; inet_pton(AF_INET, text, &a); return uint32_t(a.s_addr); };
    const std::vector<OwnAddress> both = {{ipv4("192.168.155.1"), ipv4("255.255.255.240")}, {ipv4("192.168.2.5"), ipv4("255.255.255.0")}};
    check(address_for(ipv4("192.168.2.1"), both) == ipv4("192.168.2.5"), "address_for: the lease's for the sharing computer");
    check(address_for(ipv4("192.168.155.3"), both) == ipv4("192.168.155.1"), "address_for: the MPC's own for a computer in its range");
    check(address_for(ipv4("10.42.0.1"), both) == ipv4("192.168.155.1") && address_for(0, both) == ipv4("192.168.155.1"),
          "address_for: the first for an unknown range");
    check(address_for(ipv4("192.168.155.17"), both) == ipv4("192.168.155.1"), "address_for: just past the /28 is not in it");
    check(address_for(ipv4("192.168.2.1"), {}) == 0, "address_for: none without an address");
    const std::vector<OwnAddress> nested = {{ipv4("10.0.0.1"), ipv4("255.0.0.0")}, {ipv4("10.42.0.9"), ipv4("255.255.255.0")}};
    check(address_for(ipv4("10.42.0.1"), nested) == ipv4("10.42.0.9") && address_for(ipv4("10.1.0.1"), nested) == ipv4("10.0.0.1"),
          "address_for: the narrowest range that holds the asker");

    // The interface melodee.local is answered on: one with a cable first; among equals an interface's own address before
    // a labelled one, then as the kernel lists them.
    check(first_interface({}) == 0 && first_interface({{2, true, false}}) == 0, "first_interface: the only one");
    check(first_interface({{2, false, false}, {3, true, false}}) == 1, "first_interface: the one with a cable");
    check(first_interface({{2, true, false}, {3, true, false}}) == 0 && first_interface({{2, false, false}, {3, false, false}}) == 0,
          "first_interface: the first among equals");
    check(first_interface({{2, true, true}, {2, true, false}}) == 1, "first_interface: its own address before the lease's");
    check(first_interface({{2, false, false}, {3, true, true}}) == 1, "first_interface: a cable before a name");
    check(first_interface({{2, true, false, true}, {3, true, false}}) == 1 && first_interface({{2, false, false}, {3, true, false, true}}) == 1,
          "first_interface: an iPhone after an adapter with a cable, before one without");

    // melodee.local's answers: an A question gets the address, anything else nothing.
    const uint32_t address = htonl(0xC0A89B01); // 192.168.155.1
    auto query = [](const char* name, uint16_t type, uint16_t id) {
        std::vector<uint8_t> q = {uint8_t(id >> 8), uint8_t(id), 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};
        std::string n = name;
        for (size_t from = 0; from < n.size();) {
            size_t dot = n.find('.', from);
            if (dot == std::string::npos) dot = n.size();
            q.push_back(uint8_t(dot - from));
            q.insert(q.end(), n.begin() + long(from), n.begin() + long(dot));
            from = dot + 1;
        }
        q.push_back(0);
        q.push_back(0); q.push_back(uint8_t(type)); q.push_back(0x80); q.push_back(1); // the unicast-answer bit set
        return q;
    };
    auto a = query("Melodee.LOCAL", 1, 0x1234);
    auto reply = mdns_answer(a.data(), a.size(), mdns_name, address, false);
    const size_t a_record = 15 + 10 + 4, nsec = 15 + 10 + 15 + 3;
    check(reply.size() == 12 + a_record + nsec && reply[2] == 0x84 && reply[7] == 1 && reply[11] == 1 && reply[4] == 0 && reply[5] == 0
          && std::memcmp(reply.data() + 12 + a_record - 4, &address, 4) == 0 && reply[0] == 0 && reply[1] == 0
          && reply[12 + a_record + 15 + 1] == 47 && reply.back() == 0x40, "mDNS answers A, with NSEC beside it");
    auto legacy = mdns_answer(a.data(), a.size(), mdns_name, address, true);
    check(legacy.size() > reply.size() && legacy[0] == 0x12 && legacy[1] == 0x34 && legacy[5] == 1, "mDNS legacy answer keeps id and question");
    auto aaaa = query("melodee.local", 28, 0);
    auto none = mdns_answer(aaaa.data(), aaaa.size(), mdns_name, address, false);
    check(none.size() == 12 + nsec + a_record && none[12 + 15 + 1] == 47
          && std::memcmp(none.data() + none.size() - 4, &address, 4) == 0, "mDNS answers AAAA with NSEC: there is none");
    auto other = query("mpc-sample.local", 1, 0);
    check(mdns_answer(other.data(), other.size(), mdns_name, address, false).empty(), "mDNS leaves other names alone");
    a[2] = 0x84;
    check(mdns_answer(a.data(), a.size(), mdns_name, address, false).empty(), "mDNS ignores responses");
    check(mdns_answer(a.data(), 5, mdns_name, address, false).empty(), "mDNS ignores a cut packet");
    // File sharing's SMB server by name (DNS-SD): only while offered; the type's PTR with SRV, TXT and A beside it.
    auto browse = query("_smb._tcp.local", 12, 0);
    check(mdns_answer(browse.data(), browse.size(), mdns_name, address, false).empty(), "mDNS offers no SMB server while File sharing is off");
    auto smb = mdns_answer(browse.data(), browse.size(), mdns_name, address, false, true);
    auto has = [](const std::vector<uint8_t>& packet, const char* text) {
        std::string label = text;
        return std::search(packet.begin(), packet.end(), label.begin(), label.end()) != packet.end();
    };
    check(smb.size() > 12 && smb[7] == 1 && smb[11] == 3 && has(smb, "Melodee") && has(smb, "_smb")
          && std::memcmp(smb.data() + smb.size() - 4, &address, 4) == 0, "mDNS answers _smb._tcp: Melodee, SRV, TXT and the address");
    const uint8_t port445[] = {0, 0, 0, 0, 0x01, 0xbd}; // SRV: priority, weight, port 445
    check(std::search(smb.begin(), smb.end(), port445, port445 + 6) != smb.end(), "mDNS SRV names port 445");
    auto srv = query("melodee._smb._tcp.local", 33, 0);
    auto srv_reply = mdns_answer(srv.data(), srv.size(), mdns_name, address, false, true);
    check(srv_reply.size() > 12 && srv_reply[7] == 1 && srv_reply[11] == 1, "mDNS answers the SRV, with the address beside it");
    auto types = query("_services._dns-sd._udp.local", 12, 0);
    auto types_reply = mdns_answer(types.data(), types.size(), mdns_name, address, false, true);
    check(types_reply.size() > 12 && types_reply[7] == 1 && has(types_reply, "_smb"), "mDNS lists _smb._tcp among its types");
    auto hello = mdns_announce(mdns_name, address, true), bye = mdns_announce(mdns_name, address, false, true);
    const uint8_t a_record_head[] = {5, 'l', 'o', 'c', 'a', 'l', 0, 0, 1, 0x80, 1}; // melodee.local A, cache flush
    check(hello[7] == 5 && has(hello, "_services") && std::search(hello.begin(), hello.end(), a_record_head, a_record_head + 11) != hello.end()
          && bye[7] == 3 && std::search(bye.begin(), bye.end(), a_record_head, a_record_head + 11) == bye.end(),
          "mDNS announces the SMB server with the address, and says goodbye without it");
    check(safe_name("Melodee-MPC-Sample-v0.3.0.zip", ".zip") == "Melodee-MPC-Sample-v0.3.0.zip", "safe_name keeps a name");
    check(safe_name("Poly.ZIP", ".zip") == "Poly.ZIP", "safe_name any case");
    check(safe_name("../autorun.zip", ".zip").empty() && safe_name("a/b.zip", ".zip").empty()
          && safe_name(".hidden.zip", ".zip").empty() && safe_name("a.zip.exe", ".zip").empty()
          && safe_name(".zip", ".zip").empty() && safe_name("a\nb.zip", ".zip").empty()
          && safe_name(std::string(300, 'a') + ".zip", ".zip").empty(), "safe_name refuses");

    // The Files tab's places: inside the card only.
    namespace fs = std::filesystem;
    fs::path card = fs::temp_directory_path() / ("melodee-web-test-" + std::to_string(::getpid()));
    fs::create_directories(card / "Samples/Kicks");
    fs::create_directories(card / "autorun");
    fs::create_directories(card.string() + "-outside");
    { std::ofstream(card / "Samples/Kicks/kick.wav") << "RIFFxxxx"; }
    std::error_code e;
    fs::create_directory_symlink(card.string() + "-outside", card / "Samples/away", e);
    fs::path place;
    std::string why;
    check(card_place(card.string(), "", place, why) && place == card, "card_place: the top");
    check(card_place(card.string(), "Samples/Kicks", place, why) && place == card / "Samples/Kicks", "card_place: a folder");
    check(card_place(card.string(), "Samples/new.wav", place, why), "card_place: a file not there yet");
    check(!card_place(card.string(), "../etc", place, why) && !card_place(card.string(), "Samples/../../x", place, why)
          && !card_place(card.string(), "Samples//Kicks", place, why) && !card_place(card.string(), ".hidden", place, why)
          && !card_place(card.string(), "Samples\\..\\x", place, why) && !card_place(card.string(), "/etc", place, why)
          && !card_place(card.string(), "Samples/away", place, why) && !card_place(card.string(), "Samples/away/x", place, why)
          && !card_place("", "Samples", place, why), "card_place refuses ways off the card");
    check(card_writable("") && card_writable("Samples") && card_writable("Melodee/Plugins") && !card_writable("autorun")
          && !card_writable("autorun/melodee") && !card_writable("Autorun") && !card_writable("sample-base/x"), "card_writable");
    check(free_path(card / "Samples/Kicks", "kick.wav") == card / "Samples/Kicks/kick 2.wav"
          && free_path(card / "Samples/Kicks", "snare.wav") == card / "Samples/Kicks/snare.wav", "free_path");
    auto listing = folder_json(card / "Samples");
    check(listing.find("\"name\":\"Kicks\",\"dir\":true") != std::string::npos, "folder_json lists folders");
    fs::create_directories(card / "sample-base");
    fs::create_directory_symlink(card / "autorun", card / "Samples/run", e);
    check(!card_place(card.string(), "autorun", place, why) && !card_place(card.string(), "AUTORUN/melodee", place, why)
          && !card_place(card.string(), "sample-base", place, why) && !card_place(card.string(), "Samples/run", place, why),
          "card_place keeps autorun and sample-base out of reach");
    auto top = folder_json(card, true);
    check(top.find("\"Samples\"") != std::string::npos && top.find("autorun") == std::string::npos
          && top.find("sample-base") == std::string::npos, "folder_json leaves autorun and sample-base out at the top");
    check(file_type("A.WAV") == "audio/wav" && file_type("x.flac") == "audio/flac" && file_type("x.html") == "application/octet-stream",
          "file_type");

    Server server;
    std::string error;
    bool started = server.start(0, [](const Request& request, const Body& body) {
        if (request.path == "/early") return Reply {409, "text/plain", "early"}; // the body left unread
        if (request.path == "/cookie" || request.path == "/split" || request.path == "/who" || request.path == "/wait") {
            Reply reply {request.path == "/who" ? 401 : request.path == "/wait" ? 429 : 200, "text/plain", "x"};
            if (request.path == "/cookie") reply.cookie = "a=b; Path=/";
            if (request.path == "/split") reply.cookie = "a=b\r\nX-Evil: 1";
            return reply;
        }
        if (request.path == "/sample") return Reply {200, "audio/wav", {}, request.query.at("file"), "kick \"1\".wav"};
        uint64_t got = 0;
        bool all_x = true;
        char buffer[3000];
        for (long n; (n = body(buffer, sizeof(buffer))) > 0;) {
            for (long i = 0; i < n; ++i) all_x = all_x && buffer[i] == 'x';
            got += uint64_t(n);
        }
        auto name = request.query.count("name") ? request.query.at("name") : std::string("-");
        return Reply {200, "text/plain", request.method + " " + request.path + " " + name + " " + std::to_string(got) + (all_x ? " x" : " ?")};
    }, error);
    check(started, "server starts on a free port");
    if (!started) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    const uint16_t port = server.port();
    const std::string host = "Host: 192.168.155.1:8080\r\n";

    auto r = ask(port, "GET /status HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 200) && body_of(r) == "GET /status - 0 x", "GET answered");
    r = ask(port, "GET / HTTP/1.1\r\nHost: evil.example\r\n\r\n");
    check(status_is(r, 421), "a named Host is refused");
    r = ask(port, "GET / HTTP/1.1\r\n\r\n");
    check(status_is(r, 421), "no Host is refused");
    r = ask(port, "OPTIONS /plugin HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 405), "OPTIONS is refused");
    r = ask(port, "POST /plugin?name=a.zip HTTP/1.1\r\n" + host + "Content-Length: 10\r\n\r\n", 10);
    check(status_is(r, 403), "POST without X-Melodee is refused");
    r = ask(port, "POST /plugin?name=a.zip HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nOrigin: http://evil.example\r\nContent-Length: 10\r\n\r\n", 10);
    check(status_is(r, 403), "POST from another site's page is refused");
    r = ask(port, "POST /plugin?name=a.zip HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nOrigin: null\r\nContent-Length: 10\r\n\r\n", 10);
    check(status_is(r, 403), "POST from a null Origin is refused");
    r = ask(port, "POST /status HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nOrigin: http://192.168.155.1:8080\r\nContent-Length: 0\r\n\r\n");
    check(status_is(r, 200), "POST from the page's own Origin is answered");
    r = ask(port, "POST /plugin?name=a.zip HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nTransfer-Encoding: chunked\r\n\r\n");
    check(status_is(r, 411), "chunked is refused");
    r = ask(port, "POST /plugin?name=a.zip HTTP/1.1\r\n" + host + "X-Melodee: 1\r\n\r\n");
    check(status_is(r, 411), "POST without a length is refused");
    r = ask(port, "POST /plugin?name=Melodee%20Poly.zip HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nContent-Length: 1000000\r\n\r\n", 1000000);
    check(status_is(r, 200) && body_of(r) == "POST /plugin Melodee Poly.zip 1000000 x", "a body read whole");
    r = ask(port, "POST /early HTTP/1.1\r\n" + host + "X-Melodee: 1\r\nContent-Length: 200000\r\n\r\n", 200000);
    check(status_is(r, 409) && body_of(r) == "early", "a reply before the body still arrives");
    r = ask(port, "HEAD /status HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 200) && body_of(r).empty() && r.find("Content-Length: 18") != std::string::npos, "HEAD has no body");
    r = ask(port, "GARBAGE\r\n\r\n");
    check(status_is(r, 400), "a bad request line");
    r = ask(port, "GET / HTTP/1.1\r\n" + host + "X-Big: " + std::string(20000, 'a') + "\r\n\r\n");
    check(status_is(r, 400), "a head over 16 KB");
    r = ask(port, "GET /sample?file=" + (card / "Samples/Kicks/kick.wav").string() + " HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 200) && body_of(r) == "RIFFxxxx" && r.find("Content-Length: 8") != std::string::npos
          && r.find("filename=\"kick _1_.wav\"") != std::string::npos && r.find("filename*=UTF-8''kick%20%221%22.wav") != std::string::npos,
          "a file sent from disk, named for a save");
    r = ask(port, "GET /sample?file=" + (card / "Samples").string() + " HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 404), "a folder is not sent as a file");
    r = ask(port, "GET /cookie HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 200) && r.find("\r\nSet-Cookie: a=b; Path=/\r\n") != std::string::npos, "a reply sets a cookie");
    r = ask(port, "GET /split HTTP/1.1\r\n" + host + "\r\n");
    check(status_is(r, 200) && r.find("Set-Cookie") == std::string::npos && r.find("X-Evil") == std::string::npos, "a cookie of two lines is not sent");
    r = ask(port, "GET /status HTTP/1.1\r\n" + host + "\r\n");
    check(r.find("Set-Cookie") == std::string::npos, "no cookie without one");
    check(ask(port, "GET /who HTTP/1.1\r\n" + host + "\r\n").rfind("HTTP/1.1 401 Unauthorized\r\n", 0) == 0
          && ask(port, "GET /wait HTTP/1.1\r\n" + host + "\r\n").rfind("HTTP/1.1 429 Too Many Requests\r\n", 0) == 0, "401 and 429 by name");

    // One that sends its head a byte a second holds the page from the others for 15 seconds, and no longer after it.
    const auto began = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    std::atomic<bool> over {false};
    std::thread slow([&] {
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in to {};
        to.sin_family = AF_INET; to.sin_port = htons(port); to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0)
            while (!over.load() && seconds() < 60 && ::send(fd, "G", 1, MSG_NOSIGNAL) == 1) std::this_thread::sleep_for(std::chrono::seconds(1));
        ::close(fd);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the slow one is in first
    r = ask(port, "GET /status HTTP/1.1\r\n" + host + "\r\n");
    const double waited = seconds();
    over.store(true);
    slow.join();
    check(status_is(r, 200) && waited > 10 && waited < 18, "a slow head lets the next one in");
    server.stop();
    fs::remove_all(card, e);
    fs::remove_all(card.string() + "-outside", e);
    if (failures) return 1;
    std::printf("web server ok\n");
    return 0;
}
