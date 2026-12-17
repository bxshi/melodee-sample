// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Get more's requests (melodee/web/schwung_routes.h) on the web page's own server (web_server.h), asked as the page asks
// them, with a manager (schwung/manager.h) fed by the stand-in catalog in its page form (tests/schwung/catalog_server.py),
// then with a store (store/store.h) fed by the signed lists of tests/test_store.py, and a card that is a folder. Run by
// tests/test_web_server.py:
//
//   web_modules ARCHIVES WORK          the checks with a manager; ARCHIVES the module archives
//                                      tests/test_schwung_manager.py makes, WORK an empty folder (the card is made in it)
//   web_modules --store ARCHIVES WORK LISTS KEY   those with a store; ARCHIVES what is served, the list there too
//                                      (plugins.json), LISTS the lists to serve, KEY the public key they are signed for
//   web_modules --serve PORT WORK      the whole page served on PORT (the bundle, the tab, a stand-in /status), and
//                                      /test/card?to=home|none|lent to take the card away, /test/network?wait=S for a
//                                      check that fails for the network's sake after S seconds: for a browser to look at
//
// The stand-in's addresses come from the environment (MELODEE_SCHWUNG_*, MELODEE_STORE_*, MELODEE_NET_*,
// MELODEE_TEST_PLAIN). Each request goes through the handler WebApp::handle() is (web_app.cpp): modules_request() and
// store_request() first, then the bundle by bundled_reply().
#include "melodee/net/https.h"
#include "melodee/schwung/manager.h"
#include "melodee/store/store.h"
#include "melodee/web/schwung_routes.h"
#include "melodee/web/web_bundle.h"
#include "melodee/web/web_server.h"
#include <juce_core/juce_core.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace melodee::web;

namespace {

int failures = 0, checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition "\n"; } } while (0)
#define CHECK_SAYS(why, part) do { ++checks; if ((why).find(part) == std::string::npos) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": \"" << (why) << "\" does not say \"" << (part) << "\"\n"; } } while (0)

// The stand-in's hostile text (catalog_server.py HOSTILE_NAME, HOSTILE_TEXT).
const std::string hostile_name = "<img src=x onerror=alert(1)>";
const std::string hostile_text = "<script>alert(\"text\")</script><b onmouseover=alert(2)>bold</b>";

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
template <typename Done>
bool wait_until(Done done, double seconds = 30) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (seconds_since(start) > seconds) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

// What the web page is: the tab's requests first, then the bundle, as WebApp::handle() serves them; a stand-in for the
// device page's /status, for the header's link.
struct Page {
    schwung::Manager* manager = nullptr;
    store::Store* plugins = nullptr;
    std::atomic<bool> lent {false};
    Reply operator()(const Request& request, const Body& body) {
        Reply reply;
        if (modules_request(manager, lent, request, body, reply)) return reply;
        if (store_request(plugins, lent, request, reply)) return reply;
        if (request.path == "/status")
            return {200, "application/json; charset=utf-8", "{\"version\":\"test\",\"card\":true,\"offer\":null,\"phase\":\"none\","
                    "\"error\":\"\",\"card_free\":20000000000,\"card_total\":32000000000}"};
        if (auto file = bundled(request.path)) return bundled_reply(file, manager != nullptr);
        return {404, "application/json; charset=utf-8", "{\"error\":\"Not found\"}"};
    }
};

// One connection to the server, as a browser's: the head, then the body in as many parts as the test sends.
struct Connection {
    int fd = -1;
    explicit Connection(uint16_t port) {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) { ::close(fd); fd = -1; }
    }
    ~Connection() { if (fd >= 0) ::close(fd); }
    void send(const std::string& data) {
        for (size_t at = 0; fd >= 0 && at < data.size();) {
            const ssize_t n = ::send(fd, data.data() + at, data.size() - at, MSG_NOSIGNAL);
            if (n <= 0) break;
            at += size_t(n);
        }
    }
    // Done sending (a body cut short ends here); everything the server answered.
    std::string answer() {
        if (fd < 0) return {};
        ::shutdown(fd, SHUT_WR);
        std::string out;
        char buffer[8192];
        for (ssize_t n; (n = ::recv(fd, buffer, sizeof(buffer), 0)) > 0;) out.append(buffer, size_t(n));
        return out;
    }
};

struct Answer {
    int status = 0;
    std::string head, type, body;
    juce::var json() const { return juce::JSON::parse(juce::String::fromUTF8(body.data(), int(body.size()))); }
    std::string error() const { return json()["error"].toString().toStdString(); }
};
Answer parsed(const std::string& raw) {
    Answer out;
    const auto end = raw.find("\r\n\r\n");
    if (raw.rfind("HTTP/1.1 ", 0) != 0 || end == std::string::npos) return out;
    out.status = std::atoi(raw.c_str() + 9);
    out.head = raw.substr(0, end);
    out.body = raw.substr(end + 4);
    const auto type = out.head.find("Content-Type: ");
    if (type != std::string::npos) out.type = out.head.substr(type + 14, out.head.find("\r\n", type) - type - 14);
    return out;
}
std::string head(const std::string& method, const std::string& target, uint64_t length, bool melodee = true) {
    return method + " " + target + " HTTP/1.1\r\nHost: 192.168.155.1\r\n" + (melodee ? "X-Melodee: 1\r\n" : "")
         + (method == "POST" ? "Content-Length: " + std::to_string(length) + "\r\n" : "") + "\r\n";
}
Answer ask(uint16_t port, const std::string& method, const std::string& target, const std::string& body = "", bool melodee = true) {
    Connection c(port);
    c.send(head(method, target, body.size(), melodee) + body);
    return parsed(c.answer());
}
std::string side = "/schwung"; // which of the two the checks below ask: /schwung or /store
juce::var state(uint16_t port) { return ask(port, "GET", side + "/state").json(); }
// A query's value as the page's encodeURIComponent() sends it: every byte but letters and digits as %XX.
std::string encoded(const std::string& text) {
    std::string out;
    for (unsigned char c : text) {
        char hex[4];
        std::snprintf(hex, sizeof(hex), "%%%02X", c);
        out += std::isalnum(c) ? std::string(1, char(c)) : std::string(hex);
    }
    return out;
}
std::string text(const juce::var& value) { return value.toString().toStdString(); }
juce::var module_in(const juce::var& state, const std::string& id) {
    if (auto* each = state["modules"].getArray())
        for (const auto& module : *each)
            if (text(module["id"]) == id) return module;
    return {};
}
// Waits for a job of `kind` on `id` to end, nothing after it: its `last`.
juce::var last_of(uint16_t port, const std::string& kind, const std::string& id, double seconds = 60) {
    juce::var last;
    wait_until([&] {
        const auto now = state(port);
        last = now["last"];
        return now["job"].isVoid() && now["queue"].size() == 0 && text(last["do"]) == kind && text(last["id"]) == id;
    }, seconds);
    return last;
}
bool settled(uint16_t port) {
    return wait_until([&] { const auto now = state(port); return now["job"].isVoid() && now["queue"].size() == 0; }, 90);
}

// The stand-in's own pages (its /control).
std::string plain_site;
void control(const std::string& what) {
    const std::atomic<bool> never {false};
    melodee::net::fetch(plain_site + "/control?" + what, 10, 1 << 20, [](const char*, size_t) { return true; }, never);
}

// The uploads in the card's manager-cache/: upload-<n>-<name>, with their sizes.
std::vector<std::pair<std::string, uintmax_t>> uploads_in(const fs::path& cache) {
    std::vector<std::pair<std::string, uintmax_t>> out;
    std::error_code error;
    for (fs::directory_iterator it(cache, error), end; !error && it != end; it.increment(error))
        if (it->path().filename().string().rfind("upload-", 0) == 0) out.push_back({it->path().filename().string(), it->file_size(error)});
    return out;
}
// Every file under `folder`, with its size: what was written.
std::vector<std::pair<std::string, uintmax_t>> snapshot(const fs::path& folder) {
    std::vector<std::pair<std::string, uintmax_t>> out;
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        out.push_back({it->path().string(), it->is_regular_file(error) ? it->file_size(error) : 0});
    return out;
}
// Whether this program holds a file open under `folder`.
bool open_under(const fs::path& folder) {
    std::error_code error;
    for (fs::directory_iterator it("/proc/self/fd", error), end; !error && it != end; it.increment(error)) {
        const auto target = fs::read_symlink(it->path(), error).string();
        if (!error && target.rfind(folder.string(), 0) == 0) return true;
    }
    return false;
}

// ---------------------------------------------------------------- without a manager (melodee-move)

void test_without_manager() {
    Page page;
    Server server;
    std::string error;
    CHECK(server.start(0, [&](const Request& r, const Body& b) { return page(r, b); }, error));
    const uint16_t port = server.port();
    for (const char* path : {"/modules", "/modules/", "/modules.js", "/schwung/state", "/schwung/nothing", "/store/state", "/store/nothing"})
        CHECK(ask(port, "GET", path).status == 404);
    for (const char* path : {"/schwung/refresh", "/schwung/install?id=fake", "/schwung/remove?id=fake", "/schwung/update-all",
                             "/schwung/upload?name=fake.tar.gz", "/store/refresh", "/store/install?id=good", "/store/remove?id=good",
                             "/store/update-all"})
        CHECK(ask(port, "POST", path, "x").status == 404);
    // No page's menu has the tab: it is not there at all, not only dead.
    for (const char* path : {"/", "/files", "/docs/quickstart", "/docs/manual"}) {
        const auto got = ask(port, "GET", path);
        CHECK(got.status == 200 && got.body.find("<nav class=\"tabs\"") != std::string::npos);
        CHECK(got.body.find("/modules") == std::string::npos && got.body.find(">Get more<") == std::string::npos);
    }
    server.stop();
    // The bundle's pages hold the tab; taken out, only its line goes.
    const auto file = bundled("/");
    CHECK(bool(file));
    if (file) {
        const std::string whole(file.data, file.size), tab = "<a href=\"/modules\">Get more</a>";
        CHECK(bundled_reply(file, true).body == whole && whole.find(tab) != std::string::npos);
        const auto at = whole.find(tab);
        if (at != std::string::npos) {
            const auto from = whole.rfind('\n', at) + 1, to = whole.find('\n', at) + 1;
            CHECK(bundled_reply(file, false).body == whole.substr(0, from) + whole.substr(to));
        }
    }
    const auto script = bundled("/app.js");
    CHECK(script && bundled_reply(script, false).body == std::string(script.data, script.size));
}

// ---------------------------------------------------------------- with one

void test_with_manager(const fs::path& archives, const fs::path& work) {
    const fs::path card = work / "card", cache = card / "Melodee/Schwung/manager-cache";
    fs::create_directories(card / "Melodee");
    std::atomic<uint64_t> room {uint64_t(1) << 40};
    schwung::ManagerLimits limits;
    limits.mounted = [](int) { return true; }; // the card is a folder here
    limits.room = [&](int) { return room.load(); };
    limits.ram = (work / "ram").string(); // where a Python is prepared (python.h)
    fs::create_directories(limits.ram);
    auto sources = schwung::schwung_sources();
    sources.python.sha256 = read(archives / "python.sha256"); // the stand-in's (tests/test_schwung_manager.py make_python())
    sources.python.size = fs::file_size(archives / "python.tar.gz");
    schwung::Manager manager(sources, limits);
    manager.start();
    manager.set_card(card.string());
    Page page;
    page.manager = &manager;
    Server server;
    std::string error;
    CHECK(server.start(0, [&](const Request& r, const Body& b) { return page(r, b); }, error));
    const uint16_t port = server.port();

    // The page and its script; the tab in every page's menu.
    auto got = ask(port, "GET", "/modules");
    CHECK(got.status == 200 && got.type == "text/html; charset=utf-8" && got.body.find("<script src=\"/modules.js\"") != std::string::npos);
    CHECK(got.body.find("<a href=\"/modules\" aria-current=\"page\">Get more</a>") != std::string::npos);
    got = ask(port, "GET", "/modules.js");
    CHECK(got.status == 200 && got.type == "text/javascript; charset=utf-8" && !got.body.empty());
    CHECK(ask(port, "GET", "/").body.find("<a href=\"/modules\">Get more</a>") != std::string::npos);

    // The state, the catalog's text in it as text: JSON, never HTML.
    CHECK(wait_until([&] { return bool(state(port)["catalog"]["live"]); }));
    got = ask(port, "GET", "/schwung/state");
    CHECK(got.status == 200 && got.type == "application/json; charset=utf-8" && got.head.find("X-Content-Type-Options: nosniff") != std::string::npos);
    auto now = got.json();
    CHECK(now.isObject() && now["lent"].isBool() && !bool(now["lent"]) && !text(now["card"]).empty() && text(now["host_version"]) == "1.10.0");
    // What an upload may be, and nothing to refuse one for now: the page checks a file before it sends it.
    CHECK(juce::int64(now["upload"]["most"]) == juce::int64(limits.most_module) && now["upload"]["refused"].isString()
          && text(now["upload"]["refused"]).empty());
    const auto hostile = module_in(now, "hostile");
    CHECK(text(hostile["name"]) == hostile_name && text(hostile["description"]) == hostile_text && text(hostile["author"]) == hostile_text
          && text(hostile["requires"]) == hostile_text);
    CHECK(got.body.find(hostile_name) != std::string::npos); // as it came, in a JSON string: no entity, nothing cut out
    CHECK(!hostile.hasProperty("takes_all") && !hostile.hasProperty("size")); // the store's alone
    CHECK(text(module_in(now, "dexed")["requires"]).find(".syx") != std::string::npos && text(module_in(now, "control")["support"]) == "move_only");

    // A post needs X-Melodee (the server's own refusal, before the tab sees it), and only the tab's ids.
    CHECK(ask(port, "POST", "/schwung/install?id=fake", "", false).status == 403);
    for (const char* target : {"/schwung/install", "/schwung/install?id=", "/schwung/install?id=nope", "/schwung/install?id=../../x",
                               "/schwung/remove?id=nope", "/schwung/remove?id="}) {
        got = ask(port, "POST", target);
        CHECK(got.status == 400 && !got.error().empty());
    }
    CHECK(ask(port, "GET", "/schwung/install?id=fake").status == 404 && ask(port, "POST", "/schwung/nothing").status == 404
          && ask(port, "POST", "/schwung/state").status == 404);

    // Install, with what a module needs first; a removal refused while another needs it; update all; refresh.
    got = ask(port, "POST", "/schwung/install?id=fake");
    CHECK(got.status == 202);
    auto last = last_of(port, "install", "fake");
    CHECK(bool(last["ok"]) && bool(module_in(state(port), "fake")["installed"]));
    CHECK(ask(port, "POST", "/schwung/install?id=two").status == 202);
    CHECK(bool(last_of(port, "install", "two")["ok"]) && bool(module_in(state(port), "one")["installed"]));
    CHECK(ask(port, "POST", "/schwung/remove?id=one").status == 202);
    last = last_of(port, "remove", "one");
    CHECK(!bool(last["ok"]));
    CHECK_SAYS(text(last["why"]), "One is needed by Two"); // by name, not by id
    CHECK(ask(port, "POST", "/schwung/remove?id=two").status == 202 && bool(last_of(port, "remove", "two")["ok"]));
    CHECK(ask(port, "POST", "/schwung/update-all").status == 202);
    CHECK(bool(last_of(port, "update_all", "")["ok"]));
    CHECK(ask(port, "POST", "/schwung/refresh").status == 202);
    CHECK(settled(port));

    // A setting typed on the page: the body its value, never in the address nor in the state afterwards.
    CHECK(ask(port, "POST", "/schwung/install?id=webstream").status == 202);
    last = last_of(port, "install", "webstream");
    CHECK(bool(last["ok"]));
    if (!bool(last["ok"])) std::cerr << "webstream: " << text(last["why"]) << "\n";
    const auto token_file = card / "Melodee/Schwung/modules/sound_generators/webstream/secrets/discogs_token.txt";
    CHECK(ask(port, "POST", "/schwung/setting?id=webstream&key=discogs_token", "tok-42").status == 202);
    last = last_of(port, "setting", "webstream");
    CHECK(bool(last["ok"]) && read(token_file) == "tok-42\n");
    got = ask(port, "GET", "/schwung/state");
    CHECK(got.body.find("tok-42") == std::string::npos && got.body.find("\"discogs_token\"") != std::string::npos);
    CHECK(ask(port, "POST", "/schwung/setting?id=webstream&key=discogs_token", std::string(1025, 'a')).status == 413);
    for (const char* target : {"/schwung/setting?id=nope&key=discogs_token", "/schwung/setting?id=webstream", "/schwung/setting?id=&key=k"})
        CHECK(ask(port, "POST", target, "x").status == 400);
    CHECK(ask(port, "POST", "/schwung/setting?id=webstream&key=discogs_token", "").status == 202
          && bool(last_of(port, "setting", "webstream")["ok"]) && !fs::exists(token_file));
    CHECK(ask(port, "POST", "/schwung/remove?id=webstream").status == 202 && bool(last_of(port, "remove", "webstream")["ok"]));

    // The queue full: 409, saying so.
    control("fake=slow");
    CHECK(ask(port, "POST", "/schwung/install?id=fake").status == 202);
    CHECK(wait_until([&] { return text(state(port)["job"]["step"]) == "download"; }));
    int queued = 0, full = 0;
    std::string full_why;
    now = state(port);
    if (auto* each = now["modules"].getArray())
        for (const auto& module : *each) {
            if (text(module["id"]) == "fake") continue;
            got = ask(port, "POST", "/schwung/install?id=" + text(module["id"]));
            queued += got.status == 202;
        }
    got = ask(port, "POST", "/schwung/remove?id=flat");
    full = got.status == 409;
    full_why = got.error();
    CHECK(queued == 16 && full);
    CHECK_SAYS(full_why, "busy");
    CHECK_SAYS(text(state(port)["upload"]["refused"]), "queue is full");
    control("fake=good");
    CHECK(settled(port));

    // The card away: 409, the card's state said, and nothing of an upload stored anywhere.
    manager.set_card("");
    CHECK(wait_until([&] { return text(state(port)["card"]).empty(); }));
    const auto archive = read(archives / "good-1.tar.gz");
    for (const char* target : {"/schwung/install?id=fake", "/schwung/remove?id=fake", "/schwung/update-all"}) {
        got = ask(port, "POST", target);
        CHECK(got.status == 409);
        CHECK_SAYS(got.error(), "No SD card");
    }
    const auto before = snapshot(work);
    got = ask(port, "POST", "/schwung/upload?name=fake.tar.gz", archive);
    CHECK(got.status == 409 && snapshot(work) == before);
    page.lent = true;
    got = ask(port, "POST", "/schwung/install?id=fake");
    CHECK(got.status == 409);
    CHECK_SAYS(got.error(), "computer");
    CHECK(bool(state(port)["lent"]));
    CHECK(ask(port, "POST", "/schwung/refresh").status == 202); // the catalog needs no card
    page.lent = false;
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state(port)["card"]).empty(); }));
    CHECK(settled(port));

    // Uploads: by name a module's archive, not empty, not more than a module may be, room on the card for it.
    for (const char* target : {"/schwung/upload?name=fake.zip", "/schwung/upload?name=", "/schwung/upload?name=.tgz",
                               "/schwung/upload?name=faketar.gz", "/schwung/upload"})
        CHECK(ask(port, "POST", target, archive).status == 400);
    CHECK(ask(port, "POST", "/schwung/upload?name=fake.tar.gz", "").status == 400);
    {
        Connection c(port);
        c.send(head("POST", "/schwung/upload?name=fake.tar.gz", uint64_t(2) << 30)); // nothing of it sent
        CHECK(parsed(c.answer()).status == 413);
    }
    room = archive.size() + schwung::unpack_reserve - 1;
    got = ask(port, "POST", "/schwung/upload?name=fake.tar.gz", archive);
    CHECK(got.status == 507 && uploads_in(cache).empty());
    CHECK_SAYS(got.error(), "room");
    room = uint64_t(1) << 40;

    // One that installs: its own name on the card, then installed (module.json's id), then deleted.
    got = ask(port, "POST", "/schwung/upload?name=Fake%20Synth.tar.gz", archive);
    CHECK(got.status == 202);
    last = last_of(port, "install_file", "fake");
    CHECK(bool(last["ok"]) && uploads_in(cache).empty());
    CHECK(wait_until([&] { return bool(module_in(state(port), "fake")["installed"]); }, 5));

    // Two of one name, and names no card's file could have, while another job runs: any .tar.gz or .tgz taken, a file
    // each named by the manager, the page shown the name sent (as a catalog's name is kept: 128 bytes, control
    // characters as '?').
    control("fake=slow");
    CHECK(ask(port, "POST", "/schwung/install?id=fake").status == 202);
    CHECK(wait_until([&] { return text(state(port)["job"]["step"]) == "download"; }));
    const std::vector<std::string> names = {"same.tar.gz", "same.tar.gz", "a:b?*\"<>|.tar.gz", " lead.TGZ", "../up.tar.gz",
                                            ".hidden.tgz", std::string(250, 'x') + ".tar.gz", "bell\x07.tgz"};
    const std::vector<std::string> shown = {"same.tar.gz", "same.tar.gz", "a:b?*\"<>|.tar.gz", " lead.TGZ", "../up.tar.gz",
                                            ".hidden.tgz", std::string(128, 'x'), "bell?.tgz"};
    for (const auto& name : names) {
        got = ask(port, "POST", "/schwung/upload?name=" + encoded(name), archive);
        CHECK(got.status == 202);
        if (got.status != 202) std::cerr << "  refused: " << name << ": " << got.error() << "\n";
    }
    const auto files = uploads_in(cache);
    CHECK(files.size() == names.size());
    std::vector<std::string> on_card;
    for (const auto& [name, size] : files) {
        CHECK(std::regex_match(name, std::regex("upload-[0-9]+\\.tar\\.gz")) && size == archive.size());
        on_card.push_back(name);
    }
    std::sort(on_card.begin(), on_card.end());
    CHECK(std::adjacent_find(on_card.begin(), on_card.end()) == on_card.end());
    now = state(port);
    std::vector<std::string> labels;
    if (auto* each = now["queue"].getArray())
        for (const auto& job : *each)
            if (text(job["do"]) == "install_file") labels.push_back(text(job["id"]));
    CHECK(labels == shown);
    control("fake=good");
    CHECK(settled(port) && uploads_in(cache).empty());

    // One cut short: refused, nothing left.
    {
        Connection c(port);
        c.send(head("POST", "/schwung/upload?name=cut.tar.gz", archive.size()) + archive.substr(0, archive.size() / 2));
        got = parsed(c.answer());
        CHECK(got.status == 400 && uploads_in(cache).empty());
        CHECK_SAYS(got.error(), "stopped");
    }

    // The card pulled as one comes: it ends at the next part, what came stays on the card, and is cleared when the
    // card is back.
    const auto big = read(archives / "slow.tar.gz");
    const size_t half = big.size() / 2;
    {
        Connection c(port);
        c.send(head("POST", "/schwung/upload?name=big.tar.gz", big.size()) + big.substr(0, half));
        CHECK(wait_until([&] { const auto u = uploads_in(cache); return u.size() == 1 && u[0].second >= (256u << 10); }, 10));
        manager.set_card("");
        CHECK(wait_until([&] { return text(state(port)["card"]).empty(); }));
        c.send(big.substr(half));
        got = parsed(c.answer());
        CHECK(got.status == 409 && uploads_in(cache).size() == 1);
        CHECK_SAYS(got.error(), "taken out");
    }
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state(port)["card"]).empty() && uploads_in(cache).empty(); }));
    CHECK(text(state(port)["last"]["do"]) != "install_file" || text(state(port)["last"]["id"]) != "big.tar.gz");

    // Lent as one comes: the lend waits for it to end, what came is removed through the card still there, nothing of
    // it is open when the lend goes on.
    {
        Connection c(port);
        c.send(head("POST", "/schwung/upload?name=big.tar.gz", big.size()) + big.substr(0, half));
        CHECK(wait_until([&] { const auto u = uploads_in(cache); return u.size() == 1 && u[0].second >= (256u << 10); }, 10));
        std::atomic<bool> released {false}, returned {false};
        bool open_then = true;
        std::thread lender([&] {
            released = manager.release_card(10000);
            open_then = open_under(card);
            returned = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!returned); // waiting for the upload
        c.send(big.substr(half));
        got = parsed(c.answer());
        lender.join();
        CHECK(released && !open_then && got.status == 409 && uploads_in(cache).empty());
        CHECK_SAYS(got.error(), "lent");
    }
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state(port)["card"]).empty(); }));
    CHECK(settled(port) && wait_until([&] { return text(state(port)["upload"]["refused"]).empty(); }));

    // The card pulled between a part's check and its write: the write fails (here by the file size limit, the card
    // taken out as it fails: SIGXFSZ comes to this thread as the write returns), and that is said as the card gone, not
    // as a card that cannot be written.
    {
        static schwung::Manager* pulled_from = nullptr;
        static rlimit before {};
        pulled_from = &manager;
        ::getrlimit(RLIMIT_FSIZE, &before);
        struct sigaction pull {}, was {};
        pull.sa_handler = [](int) {
            ::setrlimit(RLIMIT_FSIZE, &before);
            pulled_from->set_card("");
        };
        ::sigaction(SIGXFSZ, &pull, &was);
        size_t at = 0;
        int parts = 0;
        std::string why;
        const auto result = manager.upload("pulled.tar.gz", big.size(), [&](char* into, size_t most) -> long {
            if (++parts == 2) { // the first part is on the card: the next write fails
                const rlimit cap {rlim_t(at), before.rlim_max};
                ::setrlimit(RLIMIT_FSIZE, &cap);
            }
            const size_t n = std::min(most, big.size() - at);
            std::memcpy(into, big.data() + at, n);
            at += n;
            return long(n);
        }, why);
        ::sigaction(SIGXFSZ, &was, nullptr);
        ::setrlimit(RLIMIT_FSIZE, &before);
        CHECK(parts == 2 && result == schwung::Manager::Upload::CardGone);
        CHECK_SAYS(why, "taken out");
    }
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state(port)["card"]).empty() && uploads_in(cache).empty(); }));

    server.stop(); // the page's thread first, as in the app (MelodeeApp: web after modules)
    manager.stop();
}

// ---------------------------------------------------------------- with a store: /store/...

void test_with_store(const fs::path& archives, const fs::path& work, const fs::path& lists, const fs::path& key) {
    side = "/store";
    const fs::path card = work / "card", plugins = card / "Melodee/Plugins", ram = work / "ram";
    fs::create_directories(plugins);
    fs::create_directories(ram);
    const auto serve_list = [&](const std::string& name) {
        for (const char* end : {"", ".sig"})
            fs::copy_file(lists / (name + ".json" + end), archives / (std::string("plugins.json") + end), fs::copy_options::overwrite_existing);
    };
    serve_list("one");
    store::StoreLimits limits;
    limits.mounted = [](int) { return true; }; // the card is a folder here
    limits.room = [](int) { return uint64_t(1) << 40; };
    limits.run = ram.string();
    const std::string key_pem = read(key);
    store::Store store(key_pem.c_str(), store::store_sources(), limits);
    store.start();
    store.set_card(card.string());
    Page page;
    page.plugins = &store;
    Server server;
    std::string error;
    CHECK(server.start(0, [&](const Request& r, const Body& b) { return page(r, b); }, error));
    const uint16_t port = server.port();

    // The state: as the manager's, with what the page needs of a plug-in and Schwung's has not.
    CHECK(wait_until([&] { const auto now = state(port); return bool(now["catalog"]["live"]) && now["job"].isVoid(); }));
    auto got = ask(port, "GET", "/store/state");
    CHECK(got.status == 200 && got.type == "application/json; charset=utf-8");
    auto now = got.json();
    CHECK(now["lent"].isBool() && !bool(now["lent"]) && text(now["card"]) == card.string() && now["last"].isVoid() && now["queue"].isArray());
    const auto echo = module_in(now, "echo"), good = module_in(now, "good");
    CHECK(text(echo["name"]) == "Echo" && text(echo["type"]) == "audio_fx" && text(echo["subcategory"]) == "Group" && text(echo["author"]) == "Tests"
          && text(echo["latest"]) == "1.0.0" && text(echo["again"]).empty() && !bool(echo["installed"]));
    CHECK(juce::int64(echo["size"]) == juce::int64(fs::file_size(archives / "echo.zip")));
    CHECK(text(good["type"]) == "sound_generator" && text(good["subcategory"]).empty() && good["takes_all"].isBool() && !bool(good["takes_all"]));
    CHECK(module_in(now, "chain")["needs"].size() == 1 && text(module_in(now, "chain")["support"]) == "yes");

    // A post needs X-Melodee (the server's refusal, as for every post), only the list's ids, and only these paths.
    for (const char* target : {"/store/install?id=good", "/store/remove?id=good", "/store/update-all", "/store/refresh"})
        CHECK(ask(port, "POST", target, "", false).status == 403);
    for (const char* target : {"/store/install", "/store/install?id=", "/store/install?id=nope", "/store/install?id=../../x", "/store/remove?id=nope"}) {
        got = ask(port, "POST", target);
        CHECK(got.status == 400);
        CHECK_SAYS(got.error(), "No plug-in");
    }
    for (const char* target : {"/store/state", "/store/nothing", "/store/upload?name=good.zip", "/store/setting?id=good&key=k"})
        CHECK(ask(port, "POST", target, "x").status == 404);
    CHECK(ask(port, "GET", "/store/install?id=good").status == 404 && ask(port, "GET", "/store/nothing").status == 404);
    CHECK(text(state(port)["last"]).empty()); // nothing of all that was queued

    // Installed, with what it needs first; removed.
    got = ask(port, "POST", "/store/install?id=chain");
    CHECK(got.status == 202 && text(got.json()["queued"]) == "chain" && bool(last_of(port, "install", "chain")["ok"]));
    now = state(port);
    CHECK(bool(module_in(now, "good")["installed"]) && text(module_in(now, "good")["installed_version"]) == "1.0.0"
          && text(module_in(now, "good")["needed_by"][0]) == "chain");
    CHECK(ask(port, "POST", "/store/remove?id=good").status == 202);
    auto last = last_of(port, "remove", "good");
    CHECK(!bool(last["ok"]));
    CHECK_SAYS(text(last["why"]), "Chain");
    CHECK(ask(port, "POST", "/store/remove?id=chain").status == 202 && bool(last_of(port, "remove", "chain")["ok"]) && !fs::exists(plugins / "Chain"));

    // One copied there by hand, and one whose panel is gone: what the page asks and offers goes by these.
    CHECK(ask(port, "POST", "/store/install?id=echo").status == 202 && bool(last_of(port, "install", "echo")["ok"]));
    store.set_card("");
    fs::remove_all(card / "Melodee/Plugin Screens/Echo Panel");
    fs::create_directories(plugins / "Link");
    std::ofstream(plugins / "Link/link.so", std::ios::binary) << "link";
    store.set_card(card.string());
    CHECK(wait_until([&] { const auto s = state(port); return s["job"].isVoid() && bool(module_in(s, "link")["installed"]); }));
    now = state(port);
    CHECK(bool(module_in(now, "link")["takes_all"]) && !bool(module_in(now, "echo")["takes_all"]));
    CHECK_SAYS(text(module_in(now, "echo")["again"]), "panel is missing");

    // A removal says what its question did of files added there: without it, one that takes them is refused.
    for (const char* target : {"/store/remove?id=link", "/store/remove?id=link&takes_all=0", "/store/remove?id=link&takes_all="}) {
        std::ofstream(plugins / "Link/mine.txt") << target;
        CHECK(ask(port, "POST", target).status == 202);
        last = last_of(port, "remove", "link");
        CHECK(!bool(last["ok"]) && read(plugins / "Link/mine.txt") == target);
        CHECK_SAYS(text(last["why"]), "the card changed");
        CHECK(ask(port, "POST", "/store/install?id=missing").status == 202 && !bool(last_of(port, "install", "missing")["ok"])); // another result between two
    }
    CHECK(ask(port, "POST", "/store/remove?id=link&takes_all=1").status == 202 && bool(last_of(port, "remove", "link")["ok"]) && !fs::exists(plugins / "Link"));

    // A newer list: the version there is not known any more, and Update all.
    serve_list("two");
    CHECK(ask(port, "POST", "/store/refresh").status == 202);
    CHECK(wait_until([&] { return bool(module_in(state(port), "good")["update"]); }));
    now = state(port);
    CHECK(text(module_in(now, "good")["latest"]) == "2.0.0" && text(module_in(now, "good")["installed_version"]).empty());
    CHECK(ask(port, "POST", "/store/update-all").status == 202 && bool(last_of(port, "update_all", "")["ok"]));
    CHECK(read(plugins / "Good/good.so") == "library two");

    // The queue full: 409, saying so.
    control("zips=slow");
    CHECK(ask(port, "POST", "/store/install?id=big").status == 202);
    CHECK(wait_until([&] { return text(state(port)["job"]["step"]) == "download"; }));
    CHECK(juce::int64(state(port)["job"]["total"]) == juce::int64(fs::file_size(archives / "big.zip")));
    int queued = 0;
    Answer full;
    for (const char* what : {"install", "remove"})
        for (const char* id : {"good", "echo", "chain", "link", "self", "ring-a", "ring-b", "roomy", "missing"}) {
            got = ask(port, "POST", std::string("/store/") + what + "?id=" + id);
            if (got.status == 202) ++queued;
            else full = got;
        }
    CHECK(queued == int(store::Store::most_jobs) && full.status == 409);
    CHECK_SAYS(full.error(), "busy with other plug-ins");
    control("zips=good");

    // The card away, or with the computer: 409, saying which; the list needs none.
    store.set_card("");
    for (const char* target : {"/store/install?id=good", "/store/remove?id=good", "/store/update-all"}) {
        got = ask(port, "POST", target);
        CHECK(got.status == 409);
        CHECK_SAYS(got.error(), "No SD card in the MPC: plug-ins are kept on the card");
    }
    page.lent = true;
    got = ask(port, "POST", "/store/install?id=good");
    CHECK(got.status == 409 && bool(state(port)["lent"]));
    CHECK_SAYS(got.error(), "with the computer");
    CHECK(ask(port, "POST", "/store/refresh").status == 202);

    server.stop();
    store.stop();
}

// ---------------------------------------------------------------- --serve

std::atomic<bool> leaving {false};

int serve(uint16_t port, const fs::path& work) {
    const fs::path card = work / "card";
    fs::create_directories(card / "Melodee");
    schwung::ManagerLimits limits;
    limits.mounted = [](int) { return true; };
    schwung::Manager manager(schwung::schwung_sources(), limits);
    manager.start();
    manager.set_card(card.string());
    store::StoreLimits store_limits;
    store_limits.mounted = limits.mounted;
    store_limits.run = work.string();
    store::Store plugins(melodee::release_key_pem, store::store_sources(), store_limits);
    plugins.start();
    plugins.set_card(card.string());
    Page page;
    page.manager = &manager;
    page.plugins = &plugins;
    Server server;
    std::string error;
    const bool started = server.start(port, [&](const Request& r, const Body& b) {
        if (r.path == "/test/card") { // what the service thread tells the page, the manager and the store
            const auto to = r.query.count("to") ? r.query.at("to") : std::string();
            page.lent = to == "lent";
            manager.set_card(to == "home" ? card.string() : std::string());
            plugins.set_card(to == "home" ? card.string() : std::string());
            return Reply {200, "text/plain", to};
        }
        if (r.path == "/test/network") { // the computer's internet asked for (as net/usb_lease.h is): none, `wait` s on
            const int wait = r.query.count("wait") ? std::atoi(r.query.at("wait").c_str()) : 0;
            const auto none = [wait](const std::atomic<bool>& stop) {
                for (int i = 0; i < wait * 10 && !stop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                return false;
            };
            manager.set_network(none);
            plugins.set_network(none);
            return Reply {200, "text/plain", "network"};
        }
        return page(r, b);
    }, error);
    if (!started) {
        std::fprintf(stderr, "web_modules: port %u: %s\n", unsigned(port), error.c_str());
        return 1;
    }
    std::signal(SIGTERM, [](int) { leaving = true; });
    std::signal(SIGINT, [](int) { leaving = true; });
    std::printf("serving on %u\n", unsigned(server.port()));
    std::fflush(stdout);
    while (!leaving) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    server.stop();
    plugins.stop();
    manager.stop();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--serve") return serve(uint16_t(std::atoi(argv[2])), argv[3]);
    const bool store = argc == 6 && std::string(argv[1]) == "--store";
    if (argc != 3 && !store) {
        std::fprintf(stderr, "usage: web_modules ARCHIVES WORK | --store ARCHIVES WORK LISTS KEY | --serve PORT WORK\n");
        return 2;
    }
    if (const char* plain = std::getenv("MELODEE_TEST_PLAIN")) plain_site = plain;
    if (!store) test_without_manager();
    if (store) test_with_store(argv[2], argv[3], argv[4], argv[5]);
    else if (!plain_site.empty()) test_with_manager(argv[1], argv[2]);
    else std::printf("web modules: with a manager not checked (no stand-in catalog)\n");
    std::printf("web-modules: %d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
