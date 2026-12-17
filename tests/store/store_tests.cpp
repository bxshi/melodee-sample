// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The plug-in store (melodee/store/store.h) against a stand-in for ellicstudio.com and GitHub, run by tests/test_store.py:
//
//   store_tests LISTS SERVED KEY WORK
//
// LISTS holds the signed lists the test made (test_store.py store_lists()), SERVED the folder the servers answer /files/
// from, with the zips in it and the list served as plugins.json and .sig, KEY the public key, WORK is an empty folder for
// the cards. The servers' addresses come from the environment (tests/schwung/catalog_server.py), and /torn/ (test_store.py
// ListHandler). Cards are folders here, so StoreLimits::mounted says which are mounts.
#include "melodee/net/https.h"
#include "melodee/schwung/sha256.h"
#include "melodee/store/store.h"
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace melodee {
const char* melodee_version() { return "test"; } // the build's own is in shell/update.cpp
}

namespace fs = std::filesystem;
using schwung::ManagerState;
using schwung::ModuleState;

namespace {

int failures = 0;
std::string at; // the case being run, for a failure's line
#define CHECK(condition)                                                                                       \
    do {                                                                                                       \
        if (!(condition)) {                                                                                    \
            std::cout << "FAIL line " << __LINE__ << " (" << at << "): " #condition << std::endl;              \
            ++failures;                                                                                        \
        }                                                                                                      \
    } while (0)
#define CHECK_SAYS(text, part)                                                                                 \
    do {                                                                                                       \
        if ((text).find(part) == std::string::npos) {                                                          \
            std::cout << "FAIL line " << __LINE__ << " (" << at << "): '" << (text) << "' says no '" << (part) << "'" << std::endl; \
            ++failures;                                                                                        \
        }                                                                                                      \
    } while (0)

std::string lists, served, key, work, plain, secure, dead;

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
std::map<std::string, std::string> tree(const fs::path& folder) {
    std::map<std::string, std::string> out;
    if (!fs::exists(folder)) return out;
    for (const auto& e : fs::recursive_directory_iterator(folder))
        out[e.path().lexically_relative(folder).generic_string()] = e.is_directory() ? "/" : read(e.path());
    return out;
}
bool wait_for(const std::function<bool()>& what, double seconds = 20) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!what()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}
double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
// A file itself, not its name: another once it is written anew.
ino_t file_of(const fs::path& path) {
    struct stat about {};
    return ::stat(path.c_str(), &about) == 0 ? about.st_ino : 0;
}
// How often a signature was checked since Melodee's tests began.
size_t checks_run() {
    const auto runs = read(std::getenv("MELODEE_TEST_OPENSSL_RUNS"));
    return size_t(std::count(runs.begin(), runs.end(), '\n'));
}
// How often the servers were asked for `path` since the last forget().
int asked(const std::string& path) {
    std::string text;
    const std::atomic<bool> go {false};
    melodee::net::fetch(plain + "/count?path=" + path, 5, 1000, [&](const char* d, size_t n) { text.append(d, n); return true; }, go);
    return std::atoi(text.c_str());
}
void forget() {
    const std::atomic<bool> go {false};
    melodee::net::fetch(plain + "/clear", 5, 1000, [](const char*, size_t) { return true; }, go);
}
void serve(const std::string& list) { // the list `list` is ellicstudio.com's from now on
    for (const char* end : {"", ".sig"})
        fs::copy_file(lists + "/" + list + ".json" + end, served + "/plugins.json" + end, fs::copy_options::overwrite_existing);
}

// A card, its Melodee folder there as Melodee's own files make it.
struct Card {
    fs::path top, plugins, screens, cache;
    explicit Card(const std::string& name) : top(fs::path(work) / name) {
        at = name;
        fs::remove_all(top);
        fs::create_directories(top / "Melodee");
        plugins = top / "Melodee/Plugins";
        screens = top / "Melodee/Plugin Screens";
        cache = top / "Melodee/Cache/plugin-list";
    }
    std::string path() const { return top.string(); }
    void holds_list(const std::string& list) const {
        for (const char* end : {"", ".sig"}) write(cache / (std::string("plugins.json") + end), read(lists + "/" + list + ".json" + end));
    }
    // Nothing of a download or an install left.
    bool tidy() const {
        for (const auto& [name, text] : tree(top))
            if (name.find("download") != std::string::npos || name.find(".part") != std::string::npos || name.find(".melodee-store") != std::string::npos) {
                std::cout << "left on the card: " << name << std::endl;
                return false;
            }
        return true;
    }
};

store::StoreSources sources(const std::string& kind = "files") { return {secure + "/files/plugins.json", secure + "/" + kind}; }
store::StoreSources unreachable() { return {dead + "/files/plugins.json", dead + "/files"}; }

struct Shop {
    store::Store store;
    static store::StoreLimits limits(store::StoreLimits given = {}) {
        if (!given.mounted) given.mounted = [](int) { return true; };
        given.run = work;
        return given;
    }
    explicit Shop(const store::StoreSources& from = sources(), const store::StoreLimits& given = {}) : store(key.c_str(), from, limits(given)) { store.start(); }
    ManagerState state() { return store.state(); }
    ModuleState plugin(const std::string& id) {
        const auto now = state();
        const auto* found = now.find(id);
        return found ? *found : ModuleState {};
    }
    bool idle() {
        const auto now = state();
        return !now.working && now.queue.empty() && !now.refreshing();
    }
    // The card taken up, and the list fetched, or not (state() asks for it).
    bool ready(const Card& card) {
        store.set_card(card.path());
        return wait_for([&] { const auto now = state(); return now.card == card.path() && (now.live || !now.catalog_error.empty()) && idle(); });
    }
    bool refreshed() { return store.refresh() && wait_for([&] { return idle(); }); }
    // What one job ended with.
    ManagerState::Last result(const std::function<bool()>& job) {
        const auto before = state().lasts;
        CHECK(job());
        CHECK(wait_for([&] { return state().lasts > before && idle(); }, 40));
        return state().last;
    }
    ManagerState::Last install(const std::string& id) { return result([&] { return store.install(id); }); }
    ManagerState::Last remove(const std::string& id, bool all_go = false) { return result([&] { return store.remove(id, all_go); }); }
};

void test_sources() { // before any thread: it changes the environment
    at = "the addresses";
    auto from = store::store_sources();
    CHECK(from.list == "https://ellicstudio.com/releases/list/plugins.json" && from.github == "https://github.com");
    setenv("MELODEE_STORE_LIST", "http://127.0.0.1:1/plugins.json", 1);
    setenv("MELODEE_STORE_GITHUB", "http://127.0.0.1:1", 1);
    from = store::store_sources();
    CHECK(from.list == "http://127.0.0.1:1/plugins.json" && from.github == "http://127.0.0.1:1");
    unsetenv("MELODEE_STORE_LIST");
    unsetenv("MELODEE_STORE_GITHUB");
}

void test_list() {
    Card card("the list fetched and kept");
    serve("one");
    forget();
    Shop shop;
    CHECK(shop.state().card.empty());
    CHECK(shop.ready(card));
    const auto now = shop.state();
    CHECK(now.live && now.catalog_error.empty() && now.network == "online" && now.catalog_at > 0 && now.catalog_age >= 0);
    CHECK(now.modules.size() == 10 && !now.have_last && now.upload_most == 0);
    for (const char* end : {"plugins.json", "plugins.json.sig"}) CHECK(!read(card.cache / end).empty() && read(card.cache / end) == read(served + "/" + end));
    CHECK(card.tidy());
    const auto good = shop.plugin("good"), echo = shop.plugin("echo"), chain = shop.plugin("chain");
    CHECK(good.name == "Good" && good.description == "A synth" && good.author == "Tests" && good.type == "sound_generator" && good.subcategory.empty());
    CHECK(good.latest == "1.0.0" && good.in_catalog && !good.installed && !good.update && !good.takes_all && good.installed_version.empty() && good.folder.empty());
    CHECK(good.support == schwung::Support::Yes && good.requires.empty() && good.needs.empty());
    CHECK(echo.type == "audio_fx" && echo.subcategory == "Group");
    CHECK(chain.needs == std::vector<std::string> {"good"} && chain.requires.empty()); // "good, some text"
    CHECK(shop.plugin("self").needs.empty() && shop.plugin("ring-a").needs == std::vector<std::string> {"ring-b"});
    // Kept: not fetched again by looking, only when asked.
    const int before = asked("/files/plugins.json");
    CHECK(before >= 1);
    for (int n = 0; n < 20; ++n) shop.state();
    CHECK(shop.idle() && asked("/files/plugins.json") == before);
    const auto checked = checks_run();
    const auto files = [&] { return std::pair(file_of(card.cache / "plugins.json"), file_of(card.cache / "plugins.json.sig")); };
    const auto written = files();
    fs::last_write_time(card.cache / "plugins.json", fs::last_write_time(card.cache / "plugins.json") - std::chrono::hours(48));
    CHECK(shop.refreshed() && asked("/files/plugins.json") == before + 1 && checks_run() == checked + 1);
    CHECK(files() == written); // the same list: not written again, its time that of the last check
    CHECK(fs::last_write_time(card.cache / "plugins.json") > fs::file_time_type::clock::now() - std::chrono::minutes(5));
    for (const char* end : {"plugins.json", "plugins.json.sig"}) { // one of the two not as it was: both written
        write(card.cache / end, "another");
        CHECK(shop.refreshed() && read(card.cache / end) == read(served + "/" + end));
    }
}

void test_offline() {
    Card card("offline");
    card.holds_list("one");
    Shop shop(unreachable());
    std::atomic<int> wanted {0};
    shop.store.set_network([&](const std::atomic<bool>&) { ++wanted; return false; });
    CHECK(shop.ready(card));
    const auto now = shop.state();
    CHECK(!now.live && now.network == "offline" && now.modules.size() == 10 && now.catalog_at > 0 && wanted >= 1);
    CHECK_SAYS(now.catalog_error, "could not be fetched");
    const auto last = shop.install("good");
    CHECK(!last.ok && last.kind == "install" && last.id == "good" && !fs::exists(card.plugins / "Good") && card.tidy());
    CHECK_SAYS(last.why, "download failed");

    Card edited("a cached list someone edited");
    edited.holds_list("one");
    write(edited.cache / "plugins.json", read(edited.cache / "plugins.json") + " ");
    Shop other(unreachable());
    CHECK(other.ready(edited) && other.state().modules.empty() && other.state().catalog_at == 0);
}

void test_refused_lists() {
    Card card("a list whose signature is bad");
    serve("one");
    Shop shop;
    CHECK(shop.ready(card));
    serve("bad");
    forget();
    const auto checked = checks_run();
    CHECK(shop.refreshed() && checks_run() == checked + 2);
    auto now = shop.state();
    CHECK(!now.live && now.modules.size() == 10 && shop.plugin("good").latest == "1.0.0");
    CHECK(now.catalog_error == "The list could not be checked");
    CHECK(asked("/files/plugins.json") == 2 && asked("/files/plugins.json.sig") == 2); // both once more, then bad
    CHECK(read(card.cache / "plugins.json") == read(lists + "/one.json"));
    serve("format");
    CHECK(shop.refreshed() && shop.state().catalog_error == "Update Melodee to see this list" && shop.plugin("good").latest == "1.0.0");

    at = "the list and its signature replaced between two fetches";
    serve("one");
    Shop torn({secure + "/torn/plugins.json", secure + "/files"});
    CHECK(torn.ready(card) && torn.state().live && torn.state().catalog_error.empty() && asked("/torn/plugins.json") == 2);

    at = "a lower serial";
    serve("two");
    CHECK(shop.refreshed() && shop.state().live && shop.plugin("good").latest == "2.0.0");
    serve("one");
    CHECK(shop.refreshed());
    now = shop.state();
    CHECK(!now.live && shop.plugin("good").latest == "2.0.0" && read(card.cache / "plugins.json") == read(lists + "/two.json"));
    CHECK_SAYS(now.catalog_error, "older");
    Shop later; // another run of Melodee: the card's list is the one held
    CHECK(later.ready(card) && !later.state().live && later.plugin("good").latest == "2.0.0");
    // Another card, with an older list: the one held stays, and is the card's from then on.
    Card old("a card with an older list");
    old.holds_list("one");
    CHECK(shop.ready(old) && shop.plugin("good").latest == "2.0.0" && read(old.cache / "plugins.json") == read(lists + "/two.json"));
}

void test_install() {
    Card card("install, update, remove");
    serve("one");
    Shop shop;
    CHECK(shop.ready(card));
    shop.store.take_changed();
    const auto last = shop.install("good");
    CHECK(last.ok && last.why.empty() && last.id == "good" && last.kind == "install");
    CHECK(read(card.plugins / "Good/good.so") == "library one" && card.tidy());
    CHECK(shop.store.take_changed() && !shop.store.take_changed());
    auto good = shop.plugin("good");
    CHECK(good.installed && good.installed_version == "1.0.0" && good.folder == (card.plugins / "Good").string() && !good.update && !good.takes_all);
    write(card.plugins / "Good/mine.preset", "mine");
    serve("two");
    CHECK(shop.refreshed());
    good = shop.plugin("good");
    CHECK(good.installed && good.update && good.installed_version.empty() && good.latest == "2.0.0" && !good.takes_all);
    CHECK(shop.install("good").ok && read(card.plugins / "Good/good.so") == "library two" && read(card.plugins / "Good/mine.preset") == "mine");
    CHECK(shop.plugin("good").installed_version == "2.0.0" && !shop.plugin("good").update);
    shop.store.take_changed();
    const auto gone = shop.remove("good");
    CHECK(gone.ok && gone.kind == "remove" && !fs::exists(card.plugins / "Good/good.so") && read(card.plugins / "Good/mine.preset") == "mine");
    CHECK(!shop.plugin("good").installed && shop.store.take_changed() && card.tidy());
    const auto none = shop.remove("good");
    CHECK(!none.ok);
    CHECK_SAYS(none.why, "not installed");
    CHECK(!shop.install("not-there").ok);
    CHECK_SAYS(shop.state().last.why, "not in the list");

    at = "progress";
    Card slow("progress");
    serve("one");
    Shop shown(sources("slow"));
    CHECK(shown.ready(slow));
    CHECK(shown.store.install("big"));
    uint64_t seen = 0, size = fs::file_size(served + "/big.zip");
    bool right = true, part = false;
    wait_for([&] {
        const auto now = shown.state();
        if (!now.working || now.job.step != "download") return now.have_last;
        right = right && now.job.kind == "install" && now.job.id == "big" && now.job.total == size && now.job.done >= seen && now.job.done <= size;
        seen = now.job.done;
        part = part || (seen > 0 && seen < size);
        return false;
    }, 40);
    CHECK(right && part && shown.state().last.ok && shown.plugin("big").installed);
}

// GitHub answers with another file than the list names: refused, and the version there untouched.
void test_other_file() {
    Card card("another file than the list names");
    serve("one");
    Shop shop;
    CHECK(shop.ready(card) && shop.install("good").ok);
    const auto before = tree(card.plugins);
    serve("replaced"); // good's SHA-256, big's length (too long), echo's length (too short)
    CHECK(shop.refreshed());
    for (const char* id : {"good", "big", "echo"}) {
        at = std::string("another file than the list names: ") + id;
        const auto last = shop.install(id);
        CHECK(!last.ok && tree(card.plugins) == before && card.tidy());
        CHECK_SAYS(last.why, "Not the file the list names");
    }
    at = "a connection cut";
    Shop cut(sources("cut"));
    CHECK(cut.ready(card) && !cut.install("big").ok && tree(card.plugins) == before && card.tidy());
    at = "not on the server";
    CHECK(!shop.install("missing").ok && tree(card.plugins) == before && card.tidy());
    CHECK_SAYS(shop.state().last.why, "404");
}

void test_panels() {
    Card card("panels");
    serve("one");
    Shop shop;
    CHECK(shop.ready(card));
    forget();
    CHECK(shop.install("echo").ok && shop.state().last.why.empty());
    CHECK(read(card.plugins / "Group/Echo/echo.so") == "echo one" && read(card.screens / "Echo Panel/screen.json") == "echo panel");
    CHECK(read(card.cache / "panels.zip") == read(served + "/panels.zip") && card.tidy());
    CHECK(shop.install("echo").ok && asked("/files/panels.zip") == 1); // kept
    write(card.cache / "panels.zip", "not the panels");
    CHECK(shop.install("echo").ok && asked("/files/panels.zip") == 2 && read(card.cache / "panels.zip") == read(served + "/panels.zip"));
    CHECK(shop.remove("echo").ok && !fs::exists(card.screens / "Echo Panel") && !fs::exists(card.plugins / "Group"));

    Card bare("a panel that cannot be fetched");
    fs::rename(served + "/panels.zip", served + "/panels.away");
    CHECK(shop.ready(bare));
    const auto last = shop.install("echo");
    CHECK(last.ok && shop.plugin("echo").installed && !fs::exists(bare.screens / "Echo Panel") && bare.tidy());
    CHECK_SAYS(last.why, "its panel is missing");
    auto echo = shop.plugin("echo");
    CHECK(echo.again == "Its panel is missing" && !echo.update && echo.installed_version == "1.0.0" && shop.plugin("good").again.empty());
    fs::rename(served + "/panels.away", served + "/panels.zip");
    CHECK(shop.install("echo").ok && shop.state().last.why.empty() && fs::exists(bare.screens / "Echo Panel/screen.json"));
    CHECK(shop.plugin("echo").again.empty());

    at = "a panel that cannot be fetched again, the old one there";
    fs::rename(served + "/panels.zip", served + "/panels.away");
    fs::remove(bare.cache / "panels.zip");
    const auto kept = shop.install("echo");
    CHECK(kept.ok && shop.plugin("echo").again.empty() && read(bare.screens / "Echo Panel/screen.json") == "echo panel");
    CHECK_SAYS(kept.why, "its panel was not updated");
    fs::rename(served + "/panels.away", served + "/panels.zip");

    Card copied("copied there by hand without its panel");
    write(copied.plugins / "Group/Echo/echo.so", "echo one");
    fs::create_directories(copied.screens / "Echo Panel"); // a folder is not a panel
    CHECK(shop.ready(copied) && shop.plugin("echo").installed && !shop.plugin("echo").update && shop.plugin("echo").again == "Its panel is missing");
    CHECK(shop.install("echo").ok && shop.plugin("echo").again.empty() && read(copied.screens / "Echo Panel/screen.json") == "echo panel");

    Card without("a list that has no panels to give");
    write(without.plugins / "Group/Echo/echo.so", "echo one");
    serve("no-panels");
    Shop none;
    CHECK(none.ready(without) && none.plugin("echo").installed && none.plugin("echo").again.empty());
}

void test_needs() {
    Card card("a plug-in another needs");
    serve("one");
    Shop shop;
    CHECK(shop.ready(card));
    CHECK(shop.install("chain").ok && shop.plugin("chain").installed && shop.plugin("good").installed);
    CHECK(shop.plugin("good").needed_by == std::vector<std::string> {"chain"});
    const auto refused = shop.remove("good");
    CHECK(!refused.ok && shop.plugin("good").installed);
    CHECK_SAYS(refused.why, "Chain");
    CHECK(shop.remove("chain").ok && shop.remove("good").ok);
    at = "two that need each other, and one that needs itself";
    CHECK(shop.install("ring-a").ok && shop.plugin("ring-a").installed && shop.plugin("ring-b").installed);
    CHECK(shop.remove("ring-a").ok && shop.remove("ring-b").ok);
    CHECK(shop.install("self").ok && shop.plugin("self").needed_by.empty() && shop.remove("self").ok);

    Card both("two updated that need a third");
    CHECK(shop.ready(both) && shop.install("chain").ok && shop.install("link").ok);
    write(both.plugins / "Chain/chain.so", "chain zero");
    write(both.plugins / "Link/link.so", "link zero");
    fs::remove_all(both.plugins / "Good");
    CHECK(shop.refreshed() && shop.plugin("chain").update && shop.plugin("link").update && !shop.plugin("good").installed);
    forget();
    CHECK(shop.result([&] { return shop.store.update_all(); }).ok && shop.plugin("good").installed && !shop.plugin("link").update);
    CHECK(asked("/files/good-1.zip") == 1);
    CHECK(shop.ready(card));

    at = "a plug-in another needs, not installed";
    serve("replaced"); // good does not install there: nor what needs it
    CHECK(shop.refreshed());
    const auto last = shop.install("chain");
    CHECK(!last.ok && !shop.plugin("chain").installed);
    CHECK_SAYS(last.why, "needs Good");
}

void test_hand_copies() {
    Card card("copied there by hand");
    serve("two");
    write(card.plugins / "Echo/echo.so", "echo zero"); // in Plugins itself, where the list says Group/Echo
    write(card.plugins / "Good/good.so", "library two");
    Shop shop;
    CHECK(shop.ready(card));
    auto echo = shop.plugin("echo"), good = shop.plugin("good");
    CHECK(echo.installed && echo.update && echo.takes_all && echo.installed_version.empty() && echo.folder == (card.plugins / "Echo").string());
    CHECK(good.installed && !good.update && good.takes_all && good.installed_version == "2.0.0");
    // With no record of its files it is not one of Update all's: only updated by itself.
    const auto before = tree(card.plugins);
    const auto last = shop.result([&] { return shop.store.update_all(); });
    CHECK(last.ok && last.kind == "update_all" && last.why.empty() && tree(card.plugins) == before && shop.plugin("echo").update);
    CHECK(shop.install("echo").ok);
    echo = shop.plugin("echo");
    CHECK(echo.installed && !echo.update && !echo.takes_all && read(card.plugins / "Echo/echo.so") == "echo one" && !fs::exists(card.plugins / "Group"));
    CHECK(shop.plugin("good").takes_all); // not one to update: left alone
    // Copied there while Melodee runs: seen when the list is asked for again.
    write(card.plugins / "Big/big.so", "big");
    CHECK(!shop.plugin("big").installed && shop.refreshed() && shop.plugin("big").installed);

    at = "a removal whose question said otherwise";
    write(card.plugins / "Good/mine.txt", "mine");
    const auto refused = shop.remove("good");
    CHECK(!refused.ok && refused.why == "the card changed. Look again" && read(card.plugins / "Good/mine.txt") == "mine");
    CHECK(shop.remove("good", true).ok && !fs::exists(card.plugins / "Good"));
    write(card.plugins / "Echo/mine.txt", "mine"); // its files are recorded: what was added stays, whatever was said
    CHECK(shop.remove("echo", true).ok && read(card.plugins / "Echo/mine.txt") == "mine" && !fs::exists(card.plugins / "Echo/echo.so"));
}

void test_card_goes() {
    Card card("lent in a download");
    serve("one");
    Shop shop(sources("slow"));
    CHECK(shop.ready(card));
    const auto loading = [&] { const auto now = shop.state(); return now.job.step == "download" && now.job.done > 0; };
    CHECK(shop.store.install("big") && shop.store.install("good") && wait_for(loading));
    CHECK(fs::exists(card.cache / "download.zip"));
    auto start = std::chrono::steady_clock::now();
    CHECK(shop.store.release_card() && seconds_since(start) < 10);
    auto now = shop.state();
    CHECK(now.card.empty() && !now.working && now.queue.empty() && !now.last.ok && now.last.id == "big" && now.last.why == "the card was lent");
    CHECK(card.tidy() && !fs::exists(card.plugins / "Big") && !shop.plugin("good").installed);
    CHECK(!shop.store.install("good")); // no card
    CHECK_SAYS(shop.state().last.why, "no card");

    at = "pulled in a download";
    CHECK(shop.ready(card) && shop.store.install("big") && wait_for(loading));
    shop.store.set_card("");
    CHECK(wait_for([&] { return shop.state().card.empty(); }, 10));
    CHECK(shop.state().last.why == "the card was taken out" && fs::exists(card.cache / "download.zip"));
    write(card.cache / "panels.zip.part", "cut");
    write(card.plugins / ".melodee-store/new/good/good.so", "half of one");
    shop.store.take_changed();
    CHECK(shop.ready(card) && card.tidy() && shop.store.take_changed());

    at = "another card in a download";
    Card other("another card in a download");
    CHECK(shop.store.install("big") && wait_for(loading) && shop.ready(other));
    CHECK(shop.state().last.why == "another card was put in" && !fs::exists(other.plugins));

    at = "lent while the network is asked for";
    Shop waits(unreachable());
    std::atomic<bool> asking {false};
    waits.store.set_network([&](const std::atomic<bool>& stop) {
        asking = true;
        while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return false;
    });
    waits.store.set_card(card.path());
    CHECK(waits.store.refresh() && wait_for([&] { return asking.load(); }));
    start = std::chrono::steady_clock::now();
    waits.store.release_card(0); // told first, waited for after
    CHECK(waits.store.release_card() && seconds_since(start) < 2);
    waits.store.stop();
    CHECK(!waits.store.running() && !waits.store.refresh() && waits.store.release_card());

    at = "stopped in a download";
    CHECK(shop.ready(card) && shop.store.install("big") && wait_for(loading));
    start = std::chrono::steady_clock::now();
    shop.store.stop();
    CHECK(seconds_since(start) < 3 && !fs::exists(card.plugins / "Big"));
    shop.store.start();
    CHECK(wait_for([&] { return shop.state().card == card.path(); }) && shop.store.running());
}

void test_refused_jobs() {
    Card card("a folder no card is mounted on");
    serve("one");
    const auto before = tree(card.top);
    store::StoreLimits limits;
    limits.mounted = [](int) { return false; };
    Shop unmounted(sources(), limits);
    unmounted.store.set_card(card.path());
    CHECK(!unmounted.install("good").ok && tree(card.top) == before);
    CHECK_SAYS(unmounted.state().last.why, "no card");

    Card late("a card that cannot be read at first");
    write(late.plugins / "Good/good.so", "library one");
    std::atomic<bool> readable {false};
    limits.mounted = [&](int) { return readable.load(); };
    Shop patient(sources(), limits);
    patient.store.set_card(late.path());
    CHECK(wait_for([&] { return patient.state().live && patient.idle(); }) && !patient.plugin("good").installed);
    readable = true;
    CHECK(wait_for([&] { return patient.plugin("good").installed; }, 8)); // nothing asked for it

    at = "a card that is slow to say it cannot be read";
    std::mutex times;
    std::vector<std::chrono::steady_clock::time_point> began, ended;
    limits.mounted = [&](int) {
        { std::lock_guard<std::mutex> held(times); began.push_back(std::chrono::steady_clock::now()); }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        std::lock_guard<std::mutex> held(times);
        ended.push_back(std::chrono::steady_clock::now());
        return false;
    };
    limits.look_again = std::chrono::milliseconds(100);
    Shop slow(unreachable(), limits);
    slow.store.set_card(late.path());
    CHECK(wait_for([&] { std::lock_guard<std::mutex> held(times); return ended.size() >= 4; }, 5));
    slow.store.stop();
    for (size_t n = 1; n < ended.size(); ++n) CHECK(began[n] - ended[n - 1] >= std::chrono::milliseconds(90)); // left alone between two looks
    limits.look_again = store::StoreLimits().look_again;

    Card unread("a list not read yet");
    Shop blind(unreachable());
    CHECK(blind.ready(unread) && !blind.remove("good").ok && blind.state().last.why == "The list has not been read yet");

    Card empty("a card without a Melodee folder");
    fs::remove(empty.top / "Melodee");
    Shop shop;
    CHECK(shop.ready(empty) && !shop.install("good").ok && fs::is_empty(empty.top));

    Card full("a full card");
    limits = {};
    limits.room = [](int) { return uint64_t(70) << 20; };
    limits.reserve = 64 << 20;
    Shop little(sources(), limits);
    CHECK(little.ready(full));
    forget();
    CHECK(!little.install("roomy").ok && asked("/files/roomy.zip") == 0 && full.tidy());
    CHECK_SAYS(little.state().last.why, "The card is too full: Roomy needs ");
    CHECK(little.install("good").ok);

    Card busy("a full queue");
    Shop many(sources("slow"));
    CHECK(!many.store.install("good") && !many.store.remove("good") && !many.store.update_all());
    CHECK(many.ready(busy) && many.store.install("big") && wait_for([&] { return many.state().working; }));
    CHECK(many.store.install("good") && many.store.install("good") && many.state().queue.size() == 1);
    for (int n = 1; n < 16; ++n) CHECK(many.store.install("p" + std::to_string(n)));
    CHECK(!many.store.install("one-more") && !many.store.refresh());
    CHECK(!many.store.install("../Good"));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "usage: store_tests LISTS SERVED KEY WORK" << std::endl;
        return 2;
    }
    lists = argv[1];
    served = argv[2];
    key = read(argv[3]);
    work = argv[4];
    plain = std::getenv("MELODEE_TEST_PLAIN");
    secure = std::getenv("MELODEE_TEST_SECURE");
    dead = std::getenv("MELODEE_TEST_DEAD");
    test_sources();
    test_list();
    test_offline();
    test_refused_lists();
    test_install();
    test_other_file();
    test_panels();
    test_needs();
    test_hand_copies();
    test_card_goes();
    test_refused_jobs();
    std::cout << (failures ? "FAILED: " + std::to_string(failures) + " checks" : std::string("all checks passed")) << std::endl;
    return failures ? 1 : 0;
}
