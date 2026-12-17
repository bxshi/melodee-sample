// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The web page (src/melodee/web/web_app.h) as the app runs it, given a rule of who may ask (WebApp::only_from(), which
// the MPC takes from its lease, net/usb_lease.h may_ask()): one the rule refuses is answered 403 before any route,
// page or upload body. Run by tests/test_web_server.py, linked with the objects make built:
//
//   web_peer CARD      the checks; CARD an empty folder, the card
//
// The page takes port 80, or 8080 where that is held (web_app.h); here on loopback, where 127.0.0.1 may ask, 127.0.0.2
// may not, and 127.0.0.3 not yet (Asker::Checking: the MPC checks whether it is the computer after all). Exits 77 where
// it gets neither port.
#include "melodee/net/page_access.h"
#include "melodee/store/store.h"
#include "melodee/web/web_app.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
using namespace melodee::web;

namespace {

int checks = 0, failures = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition "\n"; } } while (0)

uint32_t address(const char* text) {
    in_addr out {};
    inet_pton(AF_INET, text, &out);
    return out.s_addr;
}

// What the page answered a request sent from `from`: its head, then `body` (none of it where `body` is empty, whatever
// the head says); read until the page closes. `seconds`: how long the answer took.
std::string ask(const char* from, uint16_t port, const std::string& head, const std::string& body, double& seconds) {
    const auto start = std::chrono::steady_clock::now();
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in here {}, there {};
    here.sin_family = there.sin_family = AF_INET;
    here.sin_addr.s_addr = address(from);
    there.sin_addr.s_addr = address("127.0.0.1");
    there.sin_port = htons(port);
    timeval limit {30, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    std::string out;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&here), sizeof here) == 0
        && ::connect(fd, reinterpret_cast<sockaddr*>(&there), sizeof there) == 0) {
        const std::string sent = head + body;
        ::send(fd, sent.data(), sent.size(), MSG_NOSIGNAL);
        char buffer[4096];
        for (ssize_t n; (n = ::recv(fd, buffer, sizeof buffer, 0)) > 0;) out.append(buffer, size_t(n));
    }
    ::close(fd);
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return out;
}

bool status_is(const std::string& reply, int status) { return reply.rfind("HTTP/1.1 " + std::to_string(status) + " ", 0) == 0; }

std::string upload(const std::string& name, uint64_t length) {
    return "POST /upload?path=&name=" + name + " HTTP/1.1\r\nHost: localhost\r\nX-Melodee: 1\r\nContent-Length: "
        + std::to_string(length) + "\r\n\r\n";
}

const std::string status = "GET /status HTTP/1.1\r\nHost: localhost\r\n\r\n";
const std::string refusal = "Only the computer joined to the MPC by its cable";
const std::string again = "try again in a moment";

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: web_peer CARD\n";
        return 2;
    }
    const fs::path card = argv[1];
    WebApp app;
    store::Store plugins; // not started: it answers its state, and queues nothing
    app.use_store(&plugins);
    app.only_from([](uint32_t peer) {
        return peer == address("127.0.0.1") ? Asker::Yes : peer == address("127.0.0.3") ? Asker::Checking : Asker::No;
    });
    std::string error;
    if (!app.start(error)) {
        std::cout << "skipped: the page has neither of its ports: " << error << std::endl;
        return 77;
    }
    Facts facts;
    facts.version = "test";
    facts.card = card.string();
    app.publish(facts);
    double took = 0;
    uint16_t port = 80;
    if (ask("127.0.0.1", port, status, "", took).empty()) port = 8080;

    // The one it answers: the page, and an upload whose body is read and written to the card.
    std::string reply = ask("127.0.0.1", port, status, "", took);
    CHECK(status_is(reply, 200));
    CHECK(reply.find("\"version\":\"test\"") != std::string::npos);
    reply = ask("127.0.0.1", port, upload("asked.txt", 5), "hello", took);
    CHECK(status_is(reply, 200));
    std::ifstream written(card / "asked.txt");
    CHECK(std::string(std::istreambuf_iterator<char>(written), {}) == "hello");

    // Anyone else: refused, the page's own words and nothing of it.
    reply = ask("127.0.0.2", port, status, "", took);
    CHECK(status_is(reply, 403));
    CHECK(reply.find(refusal) != std::string::npos);
    CHECK(reply.find("version") == std::string::npos);
    CHECK(reply.find(again) == std::string::npos);
    reply = ask("127.0.0.2", port, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n", "", took);
    CHECK(status_is(reply, 403));
    const std::string update = "POST /store/update-all HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n";
    CHECK(status_is(ask("127.0.0.1", port, "GET /store/state HTTP/1.1\r\nHost: localhost\r\n\r\n", "", took), 200));
    CHECK(status_is(ask("127.0.0.1", port, update + "X-Melodee: 1\r\n\r\n", "", took), 409)); // no card
    CHECK(status_is(ask("127.0.0.1", port, "GET /store/state HTTP/1.1\r\nHost: example.com\r\n\r\n", "", took), 421));
    reply = ask("127.0.0.2", port, update + "X-Melodee: 1\r\n\r\n", "", took);
    CHECK(status_is(reply, 403) && reply.find(refusal) != std::string::npos);
    // Not yet: refused too, and told to try again in a moment (it may be the computer, back in the MPC's range).
    reply = ask("127.0.0.3", port, status, "", took);
    CHECK(status_is(reply, 403));
    CHECK(reply.find(again) != std::string::npos);
    CHECK(reply.find("version") == std::string::npos);
    reply = ask("127.0.0.3", port, upload("refused.txt", uint64_t(100) << 20), "", took);
    CHECK(status_is(reply, 403));
    CHECK(took < 3);
    // An upload's body unread: 100 MB announced and none of it sent, the refusal comes at once (the server waits 15 s
    // for a body a handler reads), and nothing reaches the card.
    reply = ask("127.0.0.2", port, upload("refused.txt", uint64_t(100) << 20), "", took);
    CHECK(status_is(reply, 403));
    CHECK(reply.find(refusal) != std::string::npos);
    CHECK(took < 3);
    CHECK(!fs::exists(card / "refused.txt"));
    CHECK(!fs::exists(card / ".melodee-upload.part"));
    reply = ask("127.0.0.2", port, upload("refused.txt", 5), "hello", took);
    CHECK(status_is(reply, 403));
    CHECK(!fs::exists(card / "refused.txt"));

    // Over a network (Asker::Pin): the PIN's page, and nothing else of it before the PIN.
    uint64_t now = 1000;
    melodee::net::PageAccess access([&] { return now; }), before([&] { return now; });
    app.only_from([](uint32_t) { return Asker::Pin; });
    auto get = [&](const std::string& path, const std::string& cookie = {}) {
        return ask("127.0.0.2", port, "GET " + path + " HTTP/1.1\r\nHost: melodee.local\r\n"
                   + (cookie.empty() ? "" : "Cookie: " + cookie + "\r\n") + "\r\n", "", took);
    };
    auto enter = [&](const std::string& pin) {
        return ask("127.0.0.2", port, "POST /pin HTTP/1.1\r\nHost: melodee.local\r\nX-Melodee: 1\r\nContent-Length: "
                   + std::to_string(pin.size()) + "\r\n\r\n", pin, took);
    };
    auto pin_page = [](const std::string& text) {
        return status_is(text, 401) && text.find("text/html") != std::string::npos && text.find("inputmode=\"numeric\"") != std::string::npos;
    };
    const std::string pin_words = "{\"error\":\"Enter the PIN shown on the MPC\"}";
    CHECK(status_is(get("/"), 403) && status_is(enter("123456"), 403)); // no PIN to ask for: refused
    app.use_access(&access);
    for (auto path : {"/", "/files", "/docs/quickstart"}) CHECK(pin_page(get(path)));
    for (auto path : {"/status", "/list?path=", "/file?path=asked.txt", "/plugins", "/mirror", "/app.js", "/modules.js", "/schwung/state",
                      "/store/state", "/nothing"}) {
        reply = get(path);
        CHECK(status_is(reply, 401) && reply.find(pin_words) != std::string::npos);
    }
    CHECK(get("/").find(access.pin()) == std::string::npos);
    reply = ask("127.0.0.2", port, upload("refused.txt", uint64_t(100) << 20), "", took);
    CHECK(status_is(reply, 401) && took < 3 && !fs::exists(card / "refused.txt") && !fs::exists(card / ".melodee-upload.part"));
    CHECK(status_is(ask("127.0.0.2", port, "POST /delete?path=asked.txt HTTP/1.1\r\nHost: localhost\r\nX-Melodee: 1\r\nContent-Length: 0\r\n\r\n", "", took), 401));
    CHECK(fs::exists(card / "asked.txt"));
    reply = ask("127.0.0.2", port, update + "X-Melodee: 1\r\n\r\n", "", took); // Ellic Studio's plug-ins: no session, no job
    CHECK(status_is(reply, 401) && reply.find(pin_words) != std::string::npos);
    const std::string wrong = access.pin() == "000000" ? "000001" : "000000";
    CHECK(status_is(enter(std::string(17, '1')), 400));
    for (int i = 0; i < 5; ++i) {
        reply = enter(wrong);
        CHECK(status_is(reply, 401) && reply.find("Set-Cookie") == std::string::npos);
    }
    reply = enter(access.pin());
    CHECK(status_is(reply, 429) && reply.find("Too many wrong PINs. Try again in a minute") != std::string::npos);
    now += 60000;
    reply = enter(access.pin());
    const std::string mark = "\r\nSet-Cookie: melodee=";
    const size_t at = reply.find(mark);
    CHECK(status_is(reply, 200) && at != std::string::npos);
    const std::string token = at == std::string::npos ? "" : reply.substr(at + mark.size(), 32);
    CHECK(reply.find(mark + token + "; Path=/; HttpOnly; SameSite=Strict\r\n") != std::string::npos);
    CHECK(status_is(get("/status", "melodee=" + token), 200) && get("/status", "melodee=" + token).find("\"version\":\"test\"") != std::string::npos);
    CHECK(status_is(ask("127.0.0.2", port, "POST /upload?path=&name=in.txt HTTP/1.1\r\nHost: localhost\r\nX-Melodee: 1\r\nCookie: melodee=" + token
                        + "\r\nContent-Length: 5\r\n\r\n", "hello", took), 200) && fs::exists(card / "in.txt"));
    CHECK(status_is(get("/store/state", "melodee=" + token), 200));
    CHECK(status_is(ask("127.0.0.2", port, update + "X-Melodee: 1\r\nCookie: melodee=" + token + "\r\n\r\n", "", took), 409)); // in: no card
    reply = ask("127.0.0.2", port, update + "Cookie: melodee=" + token + "\r\n\r\n", "", took); // a session, and not Melodee's page
    CHECK(status_is(reply, 403) && reply.find("Not from Melodee's page") != std::string::npos);
    // A cookie from before a restart: the PIN's page again, no error.
    std::string old;
    CHECK(before.enter(before.pin(), old) == melodee::net::PageAccess::Entry::In);
    CHECK(pin_page(get("/", "melodee=" + old)));
    access.renew(); // NEW PIN
    CHECK(pin_page(get("/", "melodee=" + token)) && status_is(get("/status", "melodee=" + token), 401));
    app.only_from([](uint32_t) { return Asker::Yes; }); // back on the cable: no PIN, and the PIN's page still open gets on
    CHECK(status_is(get("/status"), 200) && status_is(enter("123456"), 200));

    // Who is asked for it (asker_for()): nobody on the MPC itself, everyone else while there is a network.
    int asked_cable = 0;
    const auto cable = [&](uint32_t) { ++asked_cable; return Asker::Checking; };
    for (bool network : {true, false}) CHECK(asker_for(address("127.0.0.1"), network, cable) == Asker::Yes);
    CHECK(asker_for(address("192.168.1.9"), true, cable) == Asker::Pin && asker_for(address("192.168.155.2"), true, cable) == Asker::Pin);
    CHECK(asker_for(0, true, cable) == Asker::Pin && asked_cable == 0);
    CHECK(asker_for(address("192.168.155.2"), false, cable) == Asker::Checking && asked_cable == 1);

    // No rule (melodee-move, where nothing else reaches the page): whoever reaches it.
    app.only_from({});
    CHECK(status_is(ask("127.0.0.2", port, status, "", took), 200));
    app.stop();
    std::cout << "web-peer: " << checks - failures << " of " << checks << " checks passed" << std::endl;
    return failures ? 1 : 0;
}
