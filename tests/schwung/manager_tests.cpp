// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Schwung's catalog, versions and installing (melodee/schwung/catalog.h, archive.h, installer.h), fetching
// (melodee/net/https.h) and the manager (melodee/schwung/manager.h), run by tests/test_schwung_manager.py:
//
//   manager_tests CATALOG ARCHIVES WORK
//   manager_tests --fetch URL [SERVERS] fetches URL, prints what came of it (the tests without libcurl); SERVERS:
//                                       the name servers libcurl is given first (use_name_servers()), printed too
//
// CATALOG holds module-catalog.json and release-metadata.json (Schwung's, cut to eleven modules), ARCHIVES the module
// archives the test made (good and hostile), WORK an empty folder to unpack and install in: a folder, or an exFAT card.
// Update rules are checked against each case of Schwung Manager's own tests for them (schwung-manager/
// module_channel_test.go, module_deps_test.go at v1.10.0). Fetching and the manager are checked against
// tests/schwung/catalog_server.py, whose addresses the environment gives (MELODEE_TEST_PLAIN, _SECURE, _WRONG, and
// MELODEE_SCHWUNG_* for the manager); without them those checks are left out.
#include "melodee/net/https.h"
#include "melodee/schwung/archive.h"
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/installer.h"
#include "melodee/schwung/manager.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/python.h"
#include "melodee/shell/update.h"
#include <juce_core/juce_core.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <regex>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

// Each file fsync()ed, by its name: what a write "through" (whole_file.h reach_card()) puts on the card before it is
// renamed into place. This program's fsync() stands in for the C library's, then calls it.
std::mutex synced_lock;
std::vector<std::string> synced;
extern "C" int fsync(int fd) {
    char link[64], path[PATH_MAX];
    std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    if (const auto length = ::readlink(link, path, sizeof path); length > 0) {
        std::lock_guard<std::mutex> held(synced_lock);
        synced.emplace_back(path, size_t(length));
    }
    static const auto real = reinterpret_cast<int (*)(int)>(::dlsym(RTLD_NEXT, "fsync"));
    return real(fd);
}

// This program's close() too: while `fail_close` is set, the next file in a manager-cache folder written beside its
// place (a .part) is closed and said not to be, as a card error may (EIO): the number is free from there, so a close
// of it again before anything has it is counted in `closed_twice`.
std::atomic<bool> fail_close {false};
std::atomic<int> closed_twice {0};
thread_local int failed_close = -1;
extern "C" int close(int fd) {
    static const auto real = reinterpret_cast<int (*)(int)>(::dlsym(RTLD_NEXT, "close"));
    if (fd >= 0 && fd == failed_close) {
        failed_close = -1;
        if (::fcntl(fd, F_GETFD) < 0) ++closed_twice; // nothing has it: closed again
    }
    char link[64], path[PATH_MAX];
    std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    if (fail_close.load() && fd >= 0) {
        const auto length = ::readlink(link, path, sizeof path - 1);
        const std::string name(path, length > 0 ? size_t(length) : 0);
        if (name.find("/manager-cache/") != std::string::npos && name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0
            && fail_close.exchange(false)) {
            real(fd);
            failed_close = fd;
            errno = EIO;
            return -1;
        }
    }
    return real(fd);
}

namespace {

int failures = 0, checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition "\n"; } } while (0)
// A reason that must name something: on failure, the reason given.
#define CHECK_SAYS(why, part) do { ++checks; if ((why).find(part) == std::string::npos) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": \"" << (why) << "\" does not say \"" << (part) << "\"\n"; } } while (0)

std::string catalog_folder, archives, work;

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    return text;
}
std::string archive(const std::string& name) { return archives + "/" + name; }
double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
// Whether any file under `folder` holds `content`: what was kept, wherever it was kept.
bool holds(const fs::path& folder, const std::string& content) {
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        if (it->is_regular_file(error) && read(it->path()) == content) return true;
    return false;
}
// A marker or a carry list as the installer writes it (installer.cpp sealed()): its text, then the FNV-1a hash of that
// text on a line of its own.
std::string sealed(const std::string& body) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : body) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
    return body + "\n" + hex + "\n";
}
std::string carry_list(const std::vector<std::string>& paths) {
    std::string body;
    for (const auto& path : paths) body += (body.empty() ? "" : std::string(1, '\0')) + path;
    return sealed(body);
}

// The manifests the archives carry (test_schwung_manager.py).
const std::string v1_manifest = R"({
  "id": "fake",
  "name": "Fake Synth",
  "version": "1.0.0",
  "component_type": "sound_generator",
  "api_version": 2
}
)";
const std::string v2_manifest = R"({
  "id"  :  "fake",
  "name": "Fake Synth \"two\"",
  "capabilities": {"version": "nested, stays", "list": [1, {"version": 3}]},
  "version": "1.9.9",
  "component_type": "sound_generator",
  "api_version": 2
}
)";

// ---------------------------------------------------------------- the catalog

void test_catalog_fixtures() {
    const auto catalog_text = read(catalog_folder + "/module-catalog.json");
    const auto metadata_text = read(catalog_folder + "/release-metadata.json");
    schwung::Catalog catalog;
    std::string why;
    CHECK(schwung::read_catalog(catalog_text, metadata_text, catalog, why));
    CHECK(why.empty());
    CHECK(catalog.version == 2);
    CHECK(catalog.modules.size() == 11);
    const auto* dexed = schwung::find_module(catalog, "dexed");
    CHECK(dexed);
    if (dexed) {
        CHECK(dexed->name == "Dexed");
        CHECK(dexed->type == "sound_generator");
        CHECK(dexed->subcategory == "fm");
        CHECK((dexed->tags == std::vector<std::string> {"needs-assets", "polyphonic", "vintage-emulation"}));
        CHECK(dexed->repo == "charlesvestal/schwung-dx7");
        CHECK(dexed->branch == "main");
        CHECK(dexed->asset == "dexed-module.tar.gz");
        CHECK(dexed->min_host == "0.3.0");
        CHECK(dexed->requires_text.rfind("Optional additional .syx", 0) == 0);
        CHECK(dexed->author.find("charlesvestal") != std::string::npos);
        CHECK(dexed->needs.empty());
        CHECK(dexed->latest == "0.5.15"); // the tag's "v" off, as module.json writes it
        CHECK(dexed->published == "2026-11-05T16:57:53Z");
        CHECK(dexed->releases.size() == 13);
        CHECK(schwung::published_at(*dexed, "0.5.15") == dexed->published);
    }
    // The stable channel's, not the top-level version (a beta there).
    const auto* davebox = schwung::find_module(catalog, "davebox-sa");
    CHECK(davebox && davebox->latest == "2.0.1" && davebox->published == "2026-11-20T22:00:29Z");
    const auto* omega = schwung::find_module(catalog, "omega");
    CHECK(omega && omega->subcategory == "drum-machine" && omega->latest == "0.6.1");
    CHECK(catalog.taxonomy_json.find("\"drum-machine\"") != std::string::npos);
    CHECK(catalog.taxonomy_json.find("\"Drum Machine\"") != std::string::npos);
    CHECK(!schwung::find_module(catalog, "nothing"));

    // Without the metadata, or with it broken: the catalog all the same, undated.
    for (const std::string& metadata : {std::string(), std::string("{\"dexed\": ["), std::string("[1, 2]"), std::string("{\"dexed\": 5}")}) {
        schwung::Catalog bare;
        CHECK(schwung::read_catalog(catalog_text, metadata, bare, why));
        CHECK(bare.modules.size() == 11);
        const auto* plain = schwung::find_module(bare, "dexed");
        CHECK(plain && plain->latest.empty() && plain->published.empty() && plain->releases.empty() && plain->name == "Dexed");
    }
    // A later catalog_version of the same shape reads; an unknown subcategory stays its slug.
    schwung::Catalog later;
    CHECK(schwung::read_catalog(replaced(catalog_text, "\"catalog_version\": 2", "\"catalog_version\": 3"), metadata_text, later, why));
    CHECK(later.version == 3 && later.modules.size() == 11);
    schwung::Catalog unknown;
    CHECK(schwung::read_catalog(replaced(catalog_text, "\"subcategory\": \"fm\"", "\"subcategory\": \"space-age\""), metadata_text, unknown, why));
    const auto* spaced = schwung::find_module(unknown, "dexed");
    CHECK(spaced && spaced->subcategory == "space-age");
    CHECK(unknown.taxonomy_json.find("space-age") == std::string::npos);

    // No catalog: false, and why.
    for (const std::string& broken : {std::string("{"), std::string("[]"), std::string("{\"modules\": 5}"), std::string()}) {
        schwung::Catalog none;
        why.clear();
        CHECK(!schwung::read_catalog(broken, metadata_text, none, why));
        CHECK(!why.empty());
    }
    // Hostile entries: an id no folder may have is left out; the first of an id kept; a field no URL can carry empty.
    schwung::Catalog hostile;
    CHECK(schwung::read_catalog(R"({"catalog_version": 2, "modules": [
        {"id": "../evil", "component_type": "audio_fx"}, {"id": "", "component_type": "audio_fx"},
        {"id": ".hidden"}, {"id": "a/b"}, {"name": "no id"}, 7,
        {"id": "ok-1", "name": "First", "component_type": "audio_fx", "github_repo": "someone/x/../y", "asset_name": "a b.tar.gz",
         "default_branch": "main", "requires_modules": ["clap", "", "../x"], "tags": ["a", 3]},
        {"id": "ok-1", "name": "Second"}]})", "", hostile, why));
    CHECK(hostile.modules.size() == 1);
    if (hostile.modules.size() == 1) {
        const auto& ok = hostile.modules[0];
        CHECK(ok.id == "ok-1" && ok.name == "First");
        CHECK(ok.repo.empty() && ok.asset.empty() && ok.branch == "main");
        CHECK((ok.needs == std::vector<std::string> {"clap"}));
        CHECK(schwung::latest_asset(ok).url.empty());
    }
}

void test_support() {
    schwung::CatalogModule module;
    std::string why;
    for (const char* type : {"sound_generator", "audio_fx", "midi_fx"}) {
        module.type = type;
        CHECK(schwung::support_of(module, why) == schwung::Support::Yes);
        CHECK(why.empty());
    }
    for (const char* type : {"tool", "overtake"}) {
        module.type = type;
        CHECK(schwung::support_of(module, why) == schwung::Support::MoveOnly);
        CHECK_SAYS(why, "Move only");
    }
    for (const char* type : {"utility", "", "other"}) {
        module.type = type;
        CHECK(schwung::support_of(module, why) == schwung::Support::NotWorking);
        CHECK(!why.empty());
    }
    module.type = "audio_fx";
    module.min_host = "1.11.0";
    CHECK(schwung::support_of(module, why) == schwung::Support::NotWorking);
    CHECK_SAYS(why, "1.11.0");
    CHECK_SAYS(why, "1.10.0");
    for (const char* fine : {"1.10.0", "1.9.4", "v1.10.0", "0.3.0", ""}) {
        module.min_host = fine;
        CHECK(schwung::support_of(module, why) == schwung::Support::Yes);
    }
    module.type = "tool"; // a tool is Move only whatever it needs
    module.min_host = "9.0.0";
    CHECK(schwung::support_of(module, why) == schwung::Support::MoveOnly);
    // Found not to work on the MPC (tools/schwung_check.py): marked, with why; any other, as its kind.
    module.min_host.clear();
    for (const char* id : {"structor", "streamrtsp", "airplay"}) {
        module.id = id;
        module.type = std::string(id) == "structor" ? "audio_fx" : "sound_generator";
        CHECK(schwung::support_of(module, why) == schwung::Support::NotWorking);
        CHECK(!why.empty());
    }
    // AirPlay: the helper it needs, which the MPC has not (the Move has it, where Schwung Manager installs, not this list).
    module.id = "airplay";
    CHECK(schwung::support_of(module, why) == schwung::Support::NotWorking
          && why == "it needs the AirPlay helper the Move has (Avahi), which the MPC doesn't have");
    // Webstream: its searches and plays all go through a Python program, which comes with it (python.h).
    module.id = "webstream";
    CHECK(schwung::support_of(module, why) == schwung::Support::Yes && why.empty());
    module.id = "cloudseed";
    module.type = "audio_fx";
    CHECK(schwung::support_of(module, why) == schwung::Support::Yes);

    schwung::Catalog catalog;
    CHECK(schwung::read_catalog(read(catalog_folder + "/module-catalog.json"), "", catalog, why));
    for (const auto& m : catalog.modules) {
        const auto support = schwung::support_of(m, why);
        if (m.type == "tool" || m.type == "overtake") CHECK(support == schwung::Support::MoveOnly);
        else CHECK(support == schwung::Support::Yes);
    }
    CHECK(std::string(schwung::folder_of("sound_generator")) == "sound_generators");
    CHECK(std::string(schwung::folder_of("audio_fx")) == "audio_fx");
    CHECK(std::string(schwung::folder_of("midi_fx")) == "midi_fx");
    CHECK(!schwung::folder_of("tool") && !schwung::folder_of("overtake") && !schwung::folder_of("utility") && !schwung::folder_of(""));
    CHECK(schwung::valid_id("dexed") && schwung::valid_id("midi-player") && schwung::valid_id("juno_control") && schwung::valid_id("v1.2"));
    for (const char* bad : {"", ".", "..", ".hidden", "a/b", "a\\b", "../x", "a b", "a:b", "\xc3\xa9"})
        CHECK(!schwung::valid_id(bad));
    CHECK(!schwung::valid_id(std::string(101, 'a')) && schwung::valid_id(std::string(100, 'a')));
}

// davebox's release history (module_channel_test.go daveboxMeta()): its tags tie in a version compare.
schwung::CatalogModule davebox(const std::string& offered) {
    schwung::CatalogModule m;
    m.id = "davebox";
    m.type = "sound_generator";
    const std::pair<const char*, const char*> releases[] {
        {"0.4.0", "2026-05-15T18:01:54Z"}, {"1.0b", "2026-05-30T01:47:25Z"}, {"1.0b2", "2026-05-30T17:16:08Z"},
        {"1.0b3", "2026-05-31T01:37:42Z"}, {"1.0b4", "2026-06-07T23:00:11Z"}, {"1.0-beta.5", "2026-06-24T17:46:32Z"},
        {"1.0-beta.6", "2026-06-25T16:19:18Z"}, {"1.0-beta.7", "2026-07-21T00:14:05Z"}, {"1.0-beta.8", "2026-07-21T14:48:40Z"},
    };
    for (const auto& [version, at] : releases) m.releases.push_back({version, at});
    m.latest = offered;
    m.published = schwung::published_at(m, offered);
    return m;
}

void test_versions() {
    CHECK(schwung::compare_versions("1.9.4", "1.10.0") < 0);
    CHECK(schwung::compare_versions("1.10.0", "1.9.4") > 0);
    CHECK(schwung::compare_versions("1.10.0", "1.10.0") == 0);
    CHECK(schwung::compare_versions("v1.10.0", "1.10.0") == 0);
    CHECK(schwung::compare_versions("1.2", "1.2.1") < 0);
    // TestChannelNewerPrereleaseLosesToBase and TestVersionNewerCarriesBetaUserBackToStable: versionNewer(a, b).
    const struct { const char *a, *b; bool newer; } newer[] {
        {"0.13.0-beta.1", "0.13.0", false}, {"0.13.0-beta.1", "0.12.9", true}, {"0.13.0-beta.2", "0.13.0-beta.1", true},
        {"1.0.0", "1.0.0-rc.5", true}, {"1.0.0-rc.5", "1.0.0-rc.5", false}, {"1.0.0-rc.5", "1.0.0", false},
        {"0.13.0", "0.13.0-beta.1", true}, {"1.3.0-beta.1", "1.2.3", true}, {"0.13.0", "0.13.0", false},
        {"0.12.9", "0.13.0", false},
    };
    for (const auto& c : newer) {
        const bool got = schwung::compare_versions(c.a, c.b) > 0;
        if (got != c.newer) std::cerr << "compare_versions(" << c.a << ", " << c.b << ")\n";
        CHECK(got == c.newer);
    }

    // TestPublishedAtNormalisesTheVPrefix.
    const auto meta = davebox("");
    CHECK(schwung::published_at(meta, "1.0b4") == "2026-06-07T23:00:11Z");
    CHECK(schwung::published_at(meta, "v1.0b4") == "2026-06-07T23:00:11Z");
    CHECK(schwung::published_at(meta, "9.9.9").empty());
    // TestUpdateAvailableOrdersByPublishDate.
    const struct { const char *offered, *installed; bool want; } dated[] {
        {"1.0b2", "1.0b", true}, {"1.0b3", "1.0b2", true}, {"1.0b4", "1.0b3", true}, {"1.0-beta.5", "1.0b4", true},
        {"1.0-beta.8", "1.0-beta.7", true}, {"1.0-beta.8", "1.0b", true}, {"1.0-beta.8", "1.0-beta.8", false},
        {"1.0b4", "1.0-beta.8", false}, {"0.4.0", "1.0-beta.8", false},
    };
    for (const auto& c : dated) {
        const auto m = davebox(c.offered);
        const bool got = schwung::update_available(c.installed, schwung::published_at(m, c.installed), m);
        if (got != c.want) std::cerr << "update_available(" << c.offered << " over " << c.installed << ")\n";
        CHECK(got == c.want);
    }
    // TestUpdateAvailableFallsBackWhenUndatable.
    schwung::CatalogModule undated;
    undated.latest = "0.5.0";
    CHECK(schwung::update_available("0.4.0", "", undated));
    undated.latest = "0.4.0";
    CHECK(!schwung::update_available("0.5.0", "", undated));
    const auto sideloaded = davebox("1.0-beta.8");
    CHECK(schwung::update_available("0.9.0", schwung::published_at(sideloaded, "0.9.0"), sideloaded));
    undated.latest = "0.13.0";
    CHECK(schwung::update_available("0.13.0-beta.1", "", undated));
    // Nothing offered, nothing installed, or the same: no update.
    undated.latest = "";
    CHECK(!schwung::update_available("1.0.0", "", undated));
    undated.latest = "1.0.0";
    CHECK(!schwung::update_available("", "", undated));
    CHECK(!schwung::update_available("1.0.0", "", undated));
    CHECK(!schwung::update_available("v1.0.0", "", undated));

    // The same through the catalog site's file.
    std::string releases = "[";
    for (const auto& r : davebox("").releases) releases += std::string(releases.size() > 1 ? "," : "") + "{\"tag\": \"v" + r.version + "\", \"published_at\": \"" + r.published + "\", \"prerelease\": false}";
    releases += "]";
    schwung::Catalog catalog;
    std::string why;
    CHECK(schwung::read_catalog(R"({"catalog_version": 2, "modules": [{"id": "davebox", "component_type": "sound_generator"}]})",
                                "{\"davebox\": {\"version\": \"v1.0-beta.8\", \"releases\": " + releases + "}}", catalog, why));
    const auto* read_back = schwung::find_module(catalog, "davebox");
    CHECK(read_back && read_back->latest == "1.0-beta.8" && read_back->published == "2026-07-21T14:48:40Z");
    if (read_back) {
        CHECK(schwung::update_available("1.0b", schwung::published_at(*read_back, "1.0b"), *read_back));
        CHECK(!schwung::update_available("1.0-beta.8", schwung::published_at(*read_back, "1.0-beta.8"), *read_back));
    }
}

void test_release() {
    schwung::CatalogModule mono;
    mono.id = "mono";
    schwung::Release release;
    CHECK(schwung::read_release(R"({"version":"1.2.3","download_url":"https://x/mod.tar.gz"})", mono, release));
    CHECK(release.version == "1.2.3" && release.url == "https://x/mod.tar.gz");
    // TestResolveStableIgnoresBeta.
    CHECK(schwung::read_release(R"({"version":"1.2.3","download_url":"https://x/1.2.3.tar.gz","channels":{
        "stable":{"version":"1.2.3","download_url":"https://x/1.2.3.tar.gz"},
        "beta":{"version":"1.3.0-beta.1","download_url":"https://x/1.3.0-beta.1.tar.gz"}}})", mono, release));
    CHECK(release.version == "1.2.3" && release.url == "https://x/1.2.3.tar.gz");
    CHECK(schwung::read_release(R"({"channels":{"stable":{"version":"1.4.0","download_url":"https://x/1.4.0.tar.gz"},
        "beta":{"version":"1.5.0-beta.1","download_url":"https://x/b.tar.gz"}}})", mono, release));
    CHECK(release.version == "1.4.0" && release.url == "https://x/1.4.0.tar.gz");
    // TestResolveTopLevelActsAsStable.
    CHECK(schwung::read_release(R"({"version":"1.2.3","download_url":"https://x/1.2.3.tar.gz",
        "channels":{"beta":{"version":"1.3.0-beta.1","download_url":"https://x/1.3.0-beta.1.tar.gz"}}})", mono, release));
    CHECK(release.version == "1.2.3" && release.url == "https://x/1.2.3.tar.gz");
    // TestResolveMultiModule.
    const std::string multi = R"({"modules":{
        "mono":{"version":"0.3.1","download_url":"https://x/mono-0.3.1.tar.gz",
                "channels":{"beta":{"version":"0.4.0-beta.1","download_url":"https://x/mono-0.4.0-beta.1.tar.gz"}}},
        "mono-voice":{"version":"0.3.1","download_url":"https://x/mono-voice-0.3.1.tar.gz"}}})";
    CHECK(schwung::read_release(multi, mono, release));
    CHECK(release.version == "0.3.1" && release.url == "https://x/mono-0.3.1.tar.gz");
    schwung::CatalogModule voice;
    voice.id = "mono-voice";
    CHECK(schwung::read_release(multi, voice, release));
    CHECK(release.url == "https://x/mono-voice-0.3.1.tar.gz");
    schwung::CatalogModule absent;
    absent.id = "absent";
    CHECK(!schwung::read_release(multi, absent, release));
    for (const std::string& broken : {std::string("{"), std::string(), std::string(R"({"version":"1.0.0"})"),
                                     std::string(R"({"version":"1.0.0","download_url":"file:///etc/passwd"})"),
                                     std::string(R"([1,2])")})
        CHECK(!schwung::read_release(broken, mono, release));

    schwung::Catalog catalog;
    std::string why;
    CHECK(schwung::read_catalog(read(catalog_folder + "/module-catalog.json"), "", catalog, why));
    const auto* dexed = schwung::find_module(catalog, "dexed");
    CHECK(dexed);
    if (dexed) {
        const auto latest = schwung::latest_asset(*dexed);
        CHECK(latest.url == "https://github.com/charlesvestal/schwung-dx7/releases/latest/download/dexed-module.tar.gz");
        CHECK(latest.version.empty());
    }
}

void test_order() {
    schwung::Catalog catalog;
    std::string why;
    CHECK(schwung::read_catalog(R"({"catalog_version": 2, "modules": [
        {"id": "a", "component_type": "sound_generator", "requires_modules": ["b"]},
        {"id": "b", "component_type": "audio_fx", "requires_modules": ["c"]},
        {"id": "c", "component_type": "audio_fx"},
        {"id": "t", "component_type": "tool"},
        {"id": "x", "component_type": "audio_fx", "requires_modules": ["t"]},
        {"id": "y", "component_type": "audio_fx", "requires_modules": ["missing"]},
        {"id": "loop1", "component_type": "midi_fx", "requires_modules": ["loop2"]},
        {"id": "loop2", "component_type": "midi_fx", "requires_modules": ["loop1"]},
        {"id": "self", "component_type": "midi_fx", "requires_modules": ["self"]},
        {"id": "old", "component_type": "audio_fx", "requires_modules": ["new"]},
        {"id": "new", "component_type": "audio_fx", "min_host_version": "1.11.0"}]})", "", catalog, why));
    std::vector<std::string> order;
    CHECK(schwung::install_order(catalog, "a", {}, order, why));
    CHECK((order == std::vector<std::string> {"c", "b", "a"}));
    std::vector<schwung::Installed> installed(1);
    installed[0].id = "c";
    CHECK(schwung::install_order(catalog, "a", installed, order, why));
    CHECK((order == std::vector<std::string> {"b", "a"})); // a dependency is a floor: never installed again
    CHECK(schwung::install_order(catalog, "c", installed, order, why));
    CHECK((order == std::vector<std::string> {"c"})); // the module asked for is, an update
    CHECK(schwung::install_order(catalog, "loop1", {}, order, why)); // a loop ends
    CHECK((order == std::vector<std::string> {"loop2", "loop1"}));
    CHECK(schwung::install_order(catalog, "self", {}, order, why));
    CHECK((order == std::vector<std::string> {"self"}));
    CHECK(!schwung::install_order(catalog, "x", {}, order, why));
    CHECK_SAYS(why, "t");
    CHECK_SAYS(why, "Move only");
    CHECK(!schwung::install_order(catalog, "y", {}, order, why));
    CHECK_SAYS(why, "missing");
    CHECK(!schwung::install_order(catalog, "nope", {}, order, why));
    CHECK_SAYS(why, "nope");
    CHECK(!schwung::install_order(catalog, "t", {}, order, why));
    CHECK_SAYS(why, "Move only");
    CHECK(!schwung::install_order(catalog, "old", {}, order, why));
    CHECK_SAYS(why, "new");
    CHECK_SAYS(why, "1.11.0");
    CHECK_SAYS(why, "1.10.0");

    // TestInstalledDependentsOf: who is here from the card, what they need from the catalog.
    schwung::Catalog deps;
    CHECK(schwung::read_catalog(R"({"modules": [{"id": "clap", "component_type": "audio_fx"},
        {"id": "dr32", "component_type": "sound_generator", "requires_modules": ["clap"]},
        {"id": "other", "component_type": "audio_fx", "requires_modules": ["clap"]}, {"id": "unrelated", "component_type": "audio_fx"}]})",
        R"({"dr32": {"version": "v1.1.0", "releases": [{"tag": "v1.0.0", "published_at": "2026-01-01T00:00:00Z"},
                                                       {"tag": "v1.1.0", "published_at": "2026-02-01T00:00:00Z"}]}})", deps, why));
    std::vector<schwung::Installed> here;
    for (const char* id : {"other", "dr32", "unrelated", "clap"}) {
        schwung::Installed module;
        module.id = id;
        module.version = "1.0.0";
        here.push_back(module);
    }
    CHECK(schwung::needing("clap", here).empty()); // the catalog not asked yet: nobody
    schwung::from_catalog(deps, here);
    CHECK((schwung::needing("clap", here) == std::vector<std::string> {"dr32", "other"}));
    CHECK(schwung::needing("dr32", here).empty());
    CHECK(here[1].installed_at == "2026-01-01T00:00:00Z" && here[0].installed_at.empty());
    CHECK(schwung::needing("clap", {here[2], here[3]}).empty());
}

// ---------------------------------------------------------------- unpacking

bool has_link(const fs::path& folder) {
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        if (it->is_symlink()) return true;
    return false;
}

struct Unpacked { bool ok = false; std::string why; fs::path folder; };
Unpacked unpack_one(const std::string& name, uint64_t free_bytes = 0, const std::atomic<bool>* stop = nullptr) {
    Unpacked out;
    out.folder = fs::path(work) / "unpack" / name;
    fs::create_directories(out.folder.parent_path()); // unpack() makes `into` alone
    schwung::UnpackLimits limits;
    limits.free_bytes = free_bytes;
    limits.stop = stop;
    out.ok = schwung::unpack(archive(name), out.folder.string(), limits, out.why);
    return out;
}

void test_unpack() {
    auto good = unpack_one("good-1.tar.gz");
    CHECK(good.ok);
    if (!good.why.empty()) std::cerr << "good-1: " << good.why << "\n";
    const auto fake = good.folder / "fake";
    CHECK(read(fake / "module.json") == v1_manifest);
    CHECK(read(fake / "dsp.so") == "dsp one");
    CHECK(read(fake / "lib/libx.so.1") == "library x");
    // Links in the archive become copies: of a file, of a link to one, of a folder; a hard link too.
    CHECK(read(fake / "lib/libx.so") == "library x");
    CHECK(read(fake / "lib/chain") == "library x");
    CHECK(fs::is_directory(fake / "lib/presets") && read(fake / "lib/presets/a.json") == "preset a one");
    CHECK(read(fake / "doc.txt") == "dsp one");
    CHECK(!has_link(good.folder));
    CHECK(fs::is_regular_file(good.folder / "._fake"));

    // pax and GNU long names, ustar's prefix.
    auto pax = unpack_one("good-2.tar.gz");
    CHECK(pax.ok && read(pax.folder / "fake/presets" / (std::string() + "a-preset-with-a-name-longer-than-a-ustar-header-holds-"
        "a-preset-with-a-name-longer-than-a-ustar-header-holds-a-preset-with-a-name-longer-than-a-ustar-header-holds-.json")) == "long");
    auto gnu = unpack_one("gnu.tar.gz");
    CHECK(gnu.ok);
    CHECK(read(gnu.folder / "fake" / std::string(150, 'g') / "file.txt") == "gnu long");
    CHECK(read(gnu.folder / "fake" / std::string(120, 'l')) == "gnu long");
    CHECK(!has_link(gnu.folder));
    auto prefix = unpack_one("prefix.tar.gz");
    CHECK(prefix.ok && read(prefix.folder / "fake" / std::string(90, 'p') / (std::string(60, 'q') + ".txt")) == "split");

    // Refused, the entry named; nothing left.
    const std::pair<const char*, std::vector<std::string>> refused[] {
        {"absolute", {"/etc/evil"}}, {"dotdot", {"fake/../../evil"}}, {"link-out", {"fake/out"}},
        {"link-absolute", {"fake/abs"}}, {"hardlink-out", {"fake/hard"}}, {"device", {"fake/dev"}}, {"fifo", {"fake/pipe"}},
        {"twins", {"fake/Readme.txt", "fake/README.TXT"}}, {"twin-folders", {"fake/Data", "fake/data"}},
        {"twins-accent", {"fake/\xc3\xa9t\xc3\xa9.txt", "fake/\xc3\x89T\xc3\x89.txt"}}, {"colon", {"fake/a:b.txt"}},
        {"question", {"fake/what?.txt"}}, {"dot-end", {"fake/name."}}, {"control", {"fake/a?b"}},
        {"long-name", {"fake/nnnn"}}, {"long-path", {"fake/dddd"}}, {"deep", {"fake/d/d/d"}}, {"link-loop", {"fake/", "circle"}},
        {"link-missing", {"fake/m"}}, {"link-into-itself", {"fake/sub/up"}}, {"file-and-folder", {"fake/thing"}},
        {"many", {"entries"}}, {"truncated", {"ends early"}}, {"trailer", {"ends early"}}, {"not-gzip", {"gzip"}},
        {"not-tar", {"damaged"}}, {"empty", {"ends early"}},
    };
    for (const auto& [name, says] : refused) {
        auto bad = unpack_one(std::string("bad-") + name + ".tar.gz");
        if (bad.ok) std::cerr << "bad-" << name << " was unpacked\n";
        CHECK(!bad.ok);
        for (const auto& part : says) CHECK_SAYS(bad.why, part);
        CHECK(!fs::exists(bad.folder));
    }
    CHECK(!fs::exists(fs::path(work) / "evil") && !fs::exists(fs::path(work) / "unpack/evil"));

    // More than the free space less 64 MB: refused, the entry named.
    auto big = unpack_one("big.tar.gz", schwung::unpack_reserve + (512u << 10));
    CHECK(!big.ok);
    CHECK_SAYS(big.why, "fake/big.bin");
    CHECK(!fs::exists(big.folder));
    big = unpack_one("big.tar.gz", schwung::unpack_reserve + (4u << 20));
    CHECK(big.ok && fs::file_size(big.folder / "fake/big.bin") == (1u << 20));

    // Sizes no file has (base-256 near 2^64, negative, pax's): refused at the header, named, nothing past the limit.
    for (const auto& [name, entry] : std::vector<std::pair<std::string, std::string>> {
             {"bad-b256-huge", "fake/huge"}, {"bad-b256-negative", "fake/negative"}, {"bad-pax-size", "fake/pax-huge"}}) {
        auto bad = unpack_one(name + ".tar.gz", schwung::unpack_reserve + (1u << 20));
        CHECK(!bad.ok);
        CHECK_SAYS(bad.why, entry);
        CHECK_SAYS(bad.why, "size");
        CHECK(!fs::exists(bad.folder));
    }
    // A link target of 64 KB, one deeper than a module: refused at once.
    auto started = std::chrono::steady_clock::now();
    auto bad = unpack_one("bad-long-link.tar.gz");
    CHECK(!bad.ok && seconds_since(started) < 5);
    CHECK_SAYS(bad.why, "fake/long");
    bad = unpack_one("bad-deep-link.tar.gz");
    CHECK(!bad.ok);
    CHECK_SAYS(bad.why, "fake/deep");
    // Hard links: naming itself, refused plainly; over a file written before it, the file it names.
    bad = unpack_one("bad-hard-self.tar.gz");
    CHECK(!bad.ok);
    CHECK_SAYS(bad.why, "fake/a");
    CHECK_SAYS(bad.why, "itself");
    auto over = unpack_one("hard-over.tar.gz");
    CHECK(over.ok && read(over.folder / "fake/x") == "new" && read(over.folder / "fake/y") == "new");
    // A link to a link that comes later, to a folder that comes later still.
    auto later = unpack_one("later.tar.gz");
    CHECK(later.ok && !has_link(later.folder));
    CHECK(read(later.folder / "fake/first/inner.txt") == "inner" && read(later.folder / "fake/first/sub/deep.txt") == "deep");
    CHECK(read(later.folder / "fake/second/sub/deep.txt") == "deep");
    // Copies of a link are charged as files: past the free space, refused, the link named.
    bad = unpack_one("copies.tar.gz", schwung::unpack_reserve + (4u << 20));
    CHECK(!bad.ok);
    CHECK_SAYS(bad.why, "fake/copy");
    CHECK(!fs::exists(bad.folder));
    // Only `into` is made: its parent must be there (a card that has gone leaves its mount point, the MPC's own).
    schwung::UnpackLimits plain;
    std::string missing_why;
    CHECK(!schwung::unpack(archive("good-1.tar.gz"), work + "/no-card/Melodee/into", plain, missing_why));
    CHECK(!fs::exists(fs::path(work) / "no-card"));
    // The card's own check behind Melodee's folding: where the filesystem takes two names for one (exFAT), with the
    // folding off, the second is still refused when it is made.
    write(fs::path(work) / "case-probe/a", "a");
    if (fs::exists(fs::path(work) / "case-probe/A")) {
        setenv("MELODEE_SCHWUNG_FOLD", "off", 1);
        auto twins = unpack_one("bad-twins.tar.gz");
        unsetenv("MELODEE_SCHWUNG_FOLD");
        CHECK(!twins.ok);
        CHECK_SAYS(twins.why, "same one on the card");
        CHECK(!fs::exists(twins.folder));
    } else {
        std::cout << "the O_EXCL and mkdir check is made on a filesystem that compares names without case (exFAT)\n";
    }
    fs::remove_all(fs::path(work) / "case-probe");

    // Stopped: ends at once, the folder left for the caller.
    std::atomic<bool> stop {true};
    fs::remove_all(pax.folder);
    auto stopped = unpack_one("good-2.tar.gz", 0, &stop);
    CHECK(!stopped.ok);
    CHECK_SAYS(stopped.why, "stopped");
    CHECK(fs::is_directory(stopped.folder));
    // Into a folder that is not empty: refused, the folder as it was.
    write(fs::path(work) / "unpack/full/keep.txt", "kept");
    schwung::UnpackLimits limits;
    std::string why;
    CHECK(!schwung::unpack(archive("good-1.tar.gz"), work + "/unpack/full", limits, why));
    CHECK(read(fs::path(work) / "unpack/full/keep.txt") == "kept");
    fs::remove_all(fs::path(work) / "unpack");
}

// ---------------------------------------------------------------- installing

void add_user_files(const fs::path& module) {
    write(module / "config.json", "{\"user\": true}");
    write(module / "secrets/key.txt", "user key");
    write(module / "roms/rom.bin", "rom");
    write(module / "MIDI/song.mid", "song");
    write(module / "presets/mine.json", "mine");
}
bool user_files_kept(const fs::path& module) {
    return read(module / "config.json") == "{\"user\": true}" && read(module / "secrets/key.txt") == "user key"
        && read(module / "roms/rom.bin") == "rom" && read(module / "MIDI/song.mid") == "song" && read(module / "presets/mine.json") == "mine";
}
bool only_whole_modules(const std::string& root) {
    bool ok = true;
    for (const char* kind : {"sound_generators", "audio_fx", "midi_fx"})
        for (const auto& found : schwung::scan_modules(root, kind))
            ok = ok && fs::path(found.dir).parent_path() == fs::path(root) / kind;
    return ok;
}

void test_install() {
    const std::string root = work + "/card/Melodee/Schwung/modules";
    const fs::path fake = fs::path(root) / "sound_generators/fake";
    std::string id, why;
    // No card (its Melodee folder not there, as where a card that has gone was mounted): nothing written.
    CHECK(!schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why));
    CHECK_SAYS(why, "no card");
    CHECK(!fs::exists(fs::path(work) / "card"));
    fs::create_directories(fs::path(work) / "card/Melodee");
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why));
    if (!why.empty()) std::cerr << "install good-1: " << why << "\n";
    CHECK(id == "fake");
    CHECK(read(fake / "module.json") == v1_manifest); // already that version: not written
    CHECK(read(fake / "dsp.so") == "dsp one" && read(fake / "lib/libx.so") == "library x");
    CHECK(!has_link(root));
    CHECK(!fs::exists(fs::path(root) / ".installing"));
    auto installed = schwung::installed_in(root);
    CHECK(installed.size() == 1);
    if (installed.size() == 1) {
        CHECK(installed[0].id == "fake" && installed[0].name == "Fake Synth" && installed[0].version == "1.0.0");
        CHECK(installed[0].type == "sound_generator" && fs::path(installed[0].folder) == fake);
    }
    const auto scanned = schwung::scan_modules(root);
    CHECK(scanned.size() == 1 && scanned[0].id == "fake" && fs::path(scanned[0].dir) == fake);

    // An update keeps config.json, secrets/ and what the user added; module.json takes the release's version and
    // stays otherwise as the archive has it.
    add_user_files(fake);
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root, "fake", "2.0.0", id, why));
    if (!why.empty()) std::cerr << "install good-2: " << why << "\n";
    CHECK(read(fake / "module.json") == replaced(v2_manifest, "\"1.9.9\"", "\"2.0.0\""));
    CHECK(user_files_kept(fake));
    CHECK(read(fake / "dsp.so") == "dsp two" && read(fake / "presets/a.json") == "preset a two" && read(fake / "presets/b.json") == "preset b two");
    CHECK(read(fake / "secrets/other.txt") == "shipped other" && read(fake / "MIDI/readme.txt") == "drop .mid files here");
    CHECK(read(fake / "lib/libx.so.1") == "library x"); // the old version's own files stay, as Schwung's merge keeps them
    installed = schwung::installed_in(root);
    CHECK(installed.size() == 1 && installed[0].version == "2.0.0");
    CHECK(!fs::exists(fs::path(root) / ".installing"));
    // No version given: module.json as the archive has it.
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root, "fake", "", id, why));
    CHECK(read(fake / "module.json") == v2_manifest);
    CHECK(user_files_kept(fake));

    // Refused over an installed version: it stays as it was.
    const auto unchanged = [&] { return read(fake / "module.json") == v2_manifest && read(fake / "dsp.so") == "dsp two" && user_files_kept(fake)
                                        && !fs::exists(fs::path(root) / ".installing") && schwung::installed_in(root).size() == 1; };
    CHECK(!schwung::install_archive(archive("bad-twins.tar.gz"), root, "fake", "3.0.0", id, why));
    CHECK_SAYS(why, "fake/README.TXT");
    CHECK(unchanged());
    CHECK(!schwung::install_archive(archive("bad-truncated.tar.gz"), root, "fake", "3.0.0", id, why));
    CHECK_SAYS(why, "ends early");
    CHECK(unchanged());
    CHECK(!schwung::install_archive(archive("conflict.tar.gz"), root, "fake", "3.0.0", id, why));
    CHECK_SAYS(why, "roms");
    CHECK(unchanged());
    CHECK(!schwung::install_archive(archive("other-id.tar.gz"), root, "fake", "3.0.0", id, why));
    CHECK_SAYS(why, "other");
    CHECK_SAYS(why, "fake");
    CHECK(unchanged() && !fs::exists(fs::path(root) / "sound_generators/other"));
    CHECK(!schwung::install_archive(archive("tool.tar.gz"), root, "", "", id, why));
    CHECK_SAYS(why, "Move only");
    CHECK(!fs::exists(fs::path(root) / "tools") && !fs::exists(fs::path(root) / "other"));
    CHECK(!schwung::install_archive(archive("no-id.tar.gz"), root, "", "", id, why));
    CHECK_SAYS(why, "id");
    CHECK(!schwung::install_archive(archive("two.tar.gz"), root, "", "", id, why));
    CHECK_SAYS(why, "one");
    CHECK_SAYS(why, "two");
    CHECK(!schwung::install_archive(archive("good-1.tar.gz"), root, "../fake", "", id, why));
    CHECK(!schwung::install_archive(archive("nothing.tar.gz"), root, "fake", "", id, why));
    CHECK(unchanged());
    // A name the installer keeps for itself at the module's top (a marker, the carry list), as a file or a folder.
    for (const char* reserved : {"reserved-new", "reserved-gone", "reserved-carry"}) {
        CHECK(!schwung::install_archive(archive(std::string(reserved) + ".tar.gz"), root, "fake", "3.0.0", id, why));
        CHECK_SAYS(why, ".melodee-");
        CHECK(unchanged());
    }

    // One of two modules in an archive; a module.json at the archive's top; a version where module.json has none.
    CHECK(schwung::install_archive(archive("two.tar.gz"), root, "two", "", id, why));
    CHECK(id == "two" && read(fs::path(root) / "midi_fx/two/dsp.so") == "two" && !fs::exists(fs::path(root) / "audio_fx/one"));
    CHECK(schwung::install_archive(archive("flat.tar.gz"), root, "", "", id, why));
    CHECK(id == "flat" && read(fs::path(root) / "audio_fx/flat/flat.so") == "flat");
    CHECK(schwung::install_archive(archive("no-version.tar.gz"), root, "nov", "0.1.0", id, why));
    const auto nov = read(fs::path(root) / "midi_fx/nov/module.json");
    CHECK(nov.find("\"version\": \"0.1.0\"") != std::string::npos && nov.find("\"id\":\"nov\",\"component_type\":\"midi_fx\"}") != std::string::npos);
    installed = schwung::installed_in(root);
    CHECK(installed.size() == 4);
    CHECK(only_whole_modules(root));

    // Removing.
    for (const char* bad : {"", "..", "../fake", "a/b", ".installing", "sound_generators/fake"}) {
        why.clear();
        CHECK(!schwung::remove_module(root, bad, why));
        CHECK(!why.empty());
    }
    CHECK(fs::is_directory(fake));
    CHECK(schwung::remove_module(root, "two", why));
    CHECK(!fs::exists(fs::path(root) / "midi_fx/two") && !fs::exists(fs::path(root) / ".installing"));
    CHECK(!schwung::remove_module(root, "two", why));
    CHECK_SAYS(why, "two");
    CHECK(schwung::installed_in(root).size() == 3);
    fs::remove_all(fs::path(work) / "card");
}

// A cut at each step of an update over a version with the user's files in it (the process ends there, as a pulled
// card or a power cut ends it), then the card's next arrival: one whole version, the user's files with it.
void test_cuts() {
    const struct { const char* step; bool new_one; } cuts[] {
        {"unpacked", false}, {"kept", false}, {"versioned", false}, {"marked", false}, {"aside", false},
        {"placed", true}, {"listed", true}, {"carrying", true}, {"carried", true}, {"dropping", true},
    };
    for (const auto& cut : cuts) {
        const std::string root = work + "/cut-" + cut.step + "/modules";
        const fs::path fake = fs::path(root) / "sound_generators/fake";
        std::string id, why;
        CHECK(schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why));
        add_user_files(fake);
        const pid_t child = fork();
        if (child == 0) {
            setenv("MELODEE_SCHWUNG_CUT", cut.step, 1);
            const bool done = schwung::install_archive(archive("good-2.tar.gz"), root, "fake", "2.0.0", id, why);
            _exit(done ? 0 : 1);
        }
        int status = 0;
        waitpid(child, &status, 0);
        if (!(WIFEXITED(status) && WEXITSTATUS(status) == 75)) std::cerr << "no cut at " << cut.step << "\n";
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
        CHECK(only_whole_modules(root) && schwung::scan_modules(root).size() <= 1);
        schwung::finish_interrupted(root);
        const auto installed = schwung::installed_in(root);
        CHECK(installed.size() == 1);
        CHECK(!fs::exists(fs::path(root) / ".installing"));
        CHECK(user_files_kept(fake));
        if (cut.new_one) {
            CHECK(read(fake / "module.json") == replaced(v2_manifest, "\"1.9.9\"", "\"2.0.0\""));
            CHECK(read(fake / "dsp.so") == "dsp two" && read(fake / "presets/b.json") == "preset b two");
        } else {
            CHECK(read(fake / "module.json") == v1_manifest);
            CHECK(read(fake / "dsp.so") == "dsp one" && !fs::exists(fake / "presets/b.json") && !fs::exists(fake / "MIDI/readme.txt"));
        }
        if (installed.size() == 1) CHECK(installed[0].version == (cut.new_one ? "2.0.0" : "1.0.0"));
        CHECK(!fs::exists(fake / ".melodee-new"));
        schwung::finish_interrupted(root); // twice: nothing more
        CHECK(schwung::installed_in(root).size() == 1 && user_files_kept(fake));
        fs::remove_all(fs::path(work) / (std::string("cut-") + cut.step));
    }

    // A first install cut: before it is marked, nothing installed; once marked, put in place at the next arrival.
    for (const auto& [step, done] : std::vector<std::pair<const char*, bool>> {{"versioned", false}, {"marked", true}}) {
        const std::string root = work + "/cut-first-" + step + "/modules";
        std::string id, why;
        const pid_t child = fork();
        if (child == 0) {
            setenv("MELODEE_SCHWUNG_CUT", step, 1);
            _exit(schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why) ? 0 : 1);
        }
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
        schwung::finish_interrupted(root);
        CHECK(schwung::installed_in(root).size() == (done ? 1u : 0u) && !fs::exists(fs::path(root) / ".installing"));
        if (done) CHECK(read(fs::path(root) / "sound_generators/fake/dsp.so") == "dsp one" && !fs::exists(fs::path(root) / "sound_generators/fake/.melodee-new"));
        fs::remove_all(fs::path(work) / (std::string("cut-first-") + step));
    }

    // A cut, then the next change is another module's install, or a removal: the cut is finished first.
    const auto cut_at = [&](const std::string& root, const char* step, const char* finishing) {
        std::string id, why;
        fs::create_directories(fs::path(root).parent_path());
        CHECK(schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why));
        add_user_files(fs::path(root) / "sound_generators/fake");
        const pid_t child = fork();
        if (child == 0) {
            setenv("MELODEE_SCHWUNG_CUT", step, 1);
            schwung::install_archive(archive("good-2.tar.gz"), root, "fake", "2.0.0", id, why);
            _exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
        if (!finishing) return;
        // finish_interrupted() itself cut once it has handled the aside: run again, one whole version.
        const pid_t again = fork();
        if (again == 0) {
            setenv("MELODEE_SCHWUNG_CUT", finishing, 1);
            schwung::finish_interrupted(root);
            _exit(0);
        }
        waitpid(again, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
    };
    {
        const std::string root = work + "/cut-then/a/modules";
        std::string id, why;
        cut_at(root, "aside", nullptr);
        CHECK(schwung::install_archive(archive("two.tar.gz"), root, "two", "", id, why));
        const fs::path fake = fs::path(root) / "sound_generators/fake";
        CHECK(read(fake / "dsp.so") == "dsp one" && user_files_kept(fake) && !fs::exists(fs::path(root) / ".installing"));
    }
    {
        const std::string root = work + "/cut-then/b/modules";
        std::string id, why;
        cut_at(root, "placed", nullptr);
        CHECK(schwung::remove_module(root, "fake", why));
        CHECK(schwung::installed_in(root).empty() && !fs::exists(fs::path(root) / ".installing"));
    }
    // The finishing cut, and a cut at each step of the carry once finish_interrupted() does it.
    const std::vector<std::tuple<const char*, const char*, bool>> recoveries {
        {"aside", "finishing", false}, {"placed", "finishing", true}, {"placed", "listed", true},
        {"placed", "carrying", true}, {"placed", "carried", true}, {"placed", "dropping", true},
    };
    for (const auto& [step, finishing, new_one] : recoveries) {
        const std::string root = work + "/cut-then/finish-" + step + "-" + finishing + "/modules";
        cut_at(root, step, finishing);
        schwung::finish_interrupted(root);
        const fs::path fake = fs::path(root) / "sound_generators/fake";
        CHECK(schwung::installed_in(root).size() == 1 && user_files_kept(fake) && !fs::exists(fs::path(root) / ".installing"));
        CHECK(read(fake / "dsp.so") == (new_one ? "dsp two" : "dsp one") && !fs::exists(fake / ".melodee-new"));
    }
    // The old version put back, on the card, before the new one is removed: a put-back torn with neither name left
    // still leaves a whole version to place (the user's files lost with the old one).
    {
        const std::string root = work + "/cut-then/torn-put-back/modules";
        const fs::path fake = fs::path(root) / "sound_generators/fake";
        cut_at(root, "aside", "finishing");
        CHECK(read(fake / "dsp.so") == "dsp one" && holds(fs::path(root) / ".installing/unpack", "dsp two"));
        fs::remove_all(fake);
        schwung::finish_interrupted(root);
        CHECK(read(fake / "dsp.so") == "dsp two" && schwung::installed_in(root).size() == 1 && !fs::exists(fs::path(root) / ".installing"));
    }
    fs::remove_all(fs::path(work) / "cut-then");

    // A removal cut once the module is set apart: gone at the next arrival.
    const std::string root = work + "/cut-remove/modules";
    std::string id, why;
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root, "fake", "1.0.0", id, why));
    const pid_t child = fork();
    if (child == 0) {
        setenv("MELODEE_SCHWUNG_CUT", "taken", 1);
        _exit(schwung::remove_module(root, "fake", why) ? 0 : 1);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
    CHECK(schwung::scan_modules(root).empty());
    schwung::finish_interrupted(root);
    CHECK(schwung::installed_in(root).empty() && !fs::exists(fs::path(root) / ".installing"));

    // A half-made folder from before: never a module, gone at the next arrival.
    write(fs::path(root) / ".installing/unpack/fake/module.json", v1_manifest);
    CHECK(schwung::scan_modules(root).empty() && schwung::installed_in(root).empty());
    schwung::finish_interrupted(root);
    CHECK(!fs::exists(fs::path(root) / ".installing"));
    fs::remove_all(fs::path(work) / "cut-remove");
}

// A catalog under the download's cap, as large or as deep as it can be made: read in time, kept within bounds, and
// its dependencies followed only so far.
std::string chain(int length) {
    std::string json = "{\"modules\": [";
    for (int n = 0; n < length; ++n)
        json += std::string(n ? "," : "") + "{\"id\":\"m" + std::to_string(n) + "\",\"component_type\":\"audio_fx\""
              + (n + 1 < length ? ",\"requires_modules\":[\"m" + std::to_string(n + 1) + "\"]" : std::string()) + "}";
    return json + "]}";
}
void test_catalog_limits() {
    std::string json = "{\"modules\": [";
    for (int n = 0; n < 100000; ++n) json += std::string(n ? "," : "") + "{\"id\":\"m" + std::to_string(n) + "\"}";
    json += "]}";
    schwung::Catalog catalog;
    std::string why;
    auto started = std::chrono::steady_clock::now();
    CHECK(schwung::read_catalog(json, "", catalog, why));
    CHECK(catalog.modules.size() == 4096);
    CHECK(seconds_since(started) < 10);
    // One id said over and over: looked up, not searched for.
    json = "{\"modules\": [";
    for (int n = 0; n < 4096; ++n) json += "{\"id\":\"m" + std::to_string(n) + "\"},";
    for (int n = 0; n < 300000; ++n) json += std::string(n ? "," : "") + "{\"id\":\"m4095\"}";
    json += "]}";
    started = std::chrono::steady_clock::now();
    CHECK(schwung::read_catalog(json, "", catalog, why) && catalog.modules.size() == 4096);
    CHECK(seconds_since(started) < 10);

    // Needs followed 64 deep, no further: a plain reason, never a crash.
    std::vector<std::string> order;
    CHECK(schwung::read_catalog(chain(65), "", catalog, why));
    CHECK(schwung::install_order(catalog, "m0", {}, order, why) && order.size() == 65 && order.front() == "m64");
    CHECK(schwung::read_catalog(chain(66), "", catalog, why));
    CHECK(!schwung::install_order(catalog, "m0", {}, order, why) && order.empty());
    CHECK_SAYS(why, "64");
    CHECK(why.size() < 300);
    started = std::chrono::steady_clock::now();
    CHECK(schwung::read_catalog(chain(60000), "", catalog, why));
    CHECK(!schwung::install_order(catalog, "m0", {}, order, why));
    CHECK_SAYS(why, "64");
    CHECK(seconds_since(started) < 10);

    // A module that needs more than 64: not one Melodee follows. Lists and texts kept within bounds.
    std::string needs, tags, releases;
    for (int n = 0; n < 100; ++n) needs += std::string(n ? "," : "") + "\"n" + std::to_string(n) + "\"";
    for (int n = 0; n < 1000; ++n) tags += std::string(n ? "," : "") + "\"tag" + std::to_string(n) + "\"";
    for (int n = 0; n < 10000; ++n) releases += std::string(n ? "," : "") + "{\"tag\":\"v1." + std::to_string(n) + ".0\",\"published_at\":\"2026-01-01T00:00:00Z\"}";
    json = "{\"modules\": [{\"id\":\"wide\",\"component_type\":\"audio_fx\",\"name\":\"" + std::string(10000, 'N') + "\",\"description\":\""
         + std::string(100000, 'd') + "\",\"requires_modules\":[" + needs + "],\"tags\":[" + tags + "]}";
    for (int n = 0; n < 100; ++n) json += ",{\"id\":\"n" + std::to_string(n) + "\",\"component_type\":\"audio_fx\"}";
    json += "]}";
    CHECK(schwung::read_catalog(json, "{\"wide\": {\"version\": \"v1.0.0\", \"releases\": [" + releases + "]}}", catalog, why));
    const auto* wide = schwung::find_module(catalog, "wide");
    CHECK(wide && wide->tags.size() <= 32 && wide->description.size() <= 4096 && wide->name.size() <= 128 && wide->releases.size() <= 256);
    if (wide) {
        CHECK(schwung::support_of(*wide, why) == schwung::Support::NotWorking);
        CHECK_SAYS(why, "64");
    }
    CHECK(!schwung::install_order(catalog, "wide", {}, order, why));
    CHECK_SAYS(why, "64");
}

// Ids as the card sees them, and links in modules_root's way: never another module's folder, never outside it.
void test_ids_and_links() {
    CHECK(!schwung::valid_id("fake.") && !schwung::valid_id("fake..") && schwung::valid_id("fake.v2"));
    const fs::path card = fs::path(work) / "ids", root = card / "Melodee/Schwung/modules", outside = fs::path(work) / "outside";
    fs::create_directories(card / "Melodee");
    std::string id, why;
    // The folder named for the id holds another module's module.json: refused, left as it is.
    write(root / "sound_generators/fake/module.json", R"({"id": "other", "component_type": "sound_generator"})");
    CHECK(!schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    CHECK_SAYS(why, "other");
    CHECK(!schwung::remove_module(root.string(), "fake", why));
    CHECK_SAYS(why, "other");
    CHECK(read(root / "sound_generators/fake/module.json").find("other") != std::string::npos);
    fs::remove_all(root / "sound_generators/fake");
    // Ids that differ only in case are one name on the card: neither takes the other's folder.
    write(root / "sound_generators/Fake/module.json", R"({"id": "Fake", "component_type": "sound_generator"})");
    CHECK(!schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    CHECK_SAYS(why, "Fake");
    CHECK(!schwung::remove_module(root.string(), "fake", why));
    CHECK_SAYS(why, "Fake");
    std::vector<std::string> names; // by listing: on a card, "fake" names "Fake" too
    for (const auto& entry : fs::directory_iterator(root / "sound_generators")) names.push_back(entry.path().filename().string());
    CHECK(read(root / "sound_generators/Fake/module.json").find("Fake") != std::string::npos && names == std::vector<std::string> {"Fake"});
    fs::remove_all(root / "sound_generators/Fake");

    // A kind folder that is a link: not modules_root's, never listed or removed.
    write(outside / "afx/fake/module.json", R"({"id": "fake", "component_type": "audio_fx"})");
    write(outside / "afx/fake/keep.txt", "keep");
    fs::create_directory_symlink(outside / "afx", root / "audio_fx");
    CHECK(schwung::installed_in(root.string()).empty());
    CHECK(!schwung::remove_module(root.string(), "fake", why));
    CHECK(read(outside / "afx/fake/keep.txt") == "keep");
    fs::remove(root / "audio_fx");
    // .installing a link, and .installing/aside one: nothing followed out of modules_root.
    for (const char* part : {"unpack/x", "aside/sound_generators/fake", "gone/sound_generators/fake"}) write(outside / "work" / part / "keep.txt", "keep");
    fs::create_directory_symlink(outside / "work", root / ".installing");
    schwung::finish_interrupted(root.string());
    CHECK(!schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    CHECK(!schwung::remove_module(root.string(), "fake", why));
    fs::remove(root / ".installing");
    fs::create_directories(root / ".installing");
    fs::create_directory_symlink(outside / "work/aside", root / ".installing/aside");
    schwung::finish_interrupted(root.string());
    fs::remove(root / ".installing/aside");
    schwung::finish_interrupted(root.string());
    for (const char* part : {"unpack/x", "aside/sound_generators/fake", "gone/sound_generators/fake"}) CHECK(read(outside / "work" / part / "keep.txt") == "keep");
    CHECK(!fs::exists(root / "sound_generators/fake"));
    fs::remove_all(card);
    fs::remove_all(outside);
}

// Two names for one folder (a rename cut inside exFAT's own update, or a put-back cut half-way) look like an old and a
// new version, and removing one would remove what both hold: only a marker proves the live folder another one. In
// doubt nothing is removed, and the next change of that module says to check the card on a computer.
void test_doubt() {
    const fs::path card = fs::path(work) / "doubt", root = card / "Melodee/Schwung/modules";
    const fs::path fake = root / "sound_generators/fake", installing = root / ".installing";
    std::string id, why;
    const auto fresh = [&](const char* release) {
        fs::remove_all(card);
        fs::create_directories(card / "Melodee");
        CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
        if (std::string(release) == "2.0.0") CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
        add_user_files(fake);
    };
    const auto copy_to = [&](const fs::path& to) {
        fs::create_directories(to.parent_path());
        fs::copy(fake, to, fs::copy_options::recursive);
    };
    const auto held = [&] {
        CHECK(!schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
        CHECK_SAYS(why, "computer");
        CHECK_SAYS(why, card.string());
        CHECK_SAYS(why, "install fake again"); // cross-linked files may have left it damaged
        CHECK(!schwung::remove_module(root.string(), "fake", why));
        CHECK_SAYS(why, "computer");
        CHECK(schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why)); // another module: as ever
        CHECK(schwung::remove_module(root.string(), "two", why));
    };

    // The old version set aside and still in place, no marker in either: both kept.
    fresh("1.0.0");
    copy_to(installing / "aside/sound_generators/fake");
    schwung::finish_interrupted(root.string());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp one" && holds(installing, "user key"));
    held();
    fs::remove_all(installing); // the card checked on a computer, the held folder deleted
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why) && user_files_kept(fake));

    // The new version placed and still in the unpack folder, the same marker in both: the unpack folder kept.
    fresh("2.0.0");
    write(fake / ".melodee-new", "token");
    copy_to(installing / "unpack/fake");
    schwung::finish_interrupted(root.string());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && holds(installing, "user key"));
    held();

    // A removal's folder set apart and still in place, the same marker in both: kept.
    fresh("1.0.0");
    write(fake / ".melodee-gone", "token");
    copy_to(installing / "gone/sound_generators/fake");
    schwung::finish_interrupted(root.string());
    CHECK(user_files_kept(fake) && holds(installing, "user key"));
    held();

    // The live folder proven the new one, but the old one's x is a file where the new one has a folder: nothing carried,
    // the old one kept whole, nothing lost.
    fresh("2.0.0");
    write(fake / "x/user.txt", "user data");
    write(fake / ".melodee-new", sealed("token"));
    write(installing / "aside/sound_generators/fake/x", "a file named x");
    write(installing / "aside/sound_generators/fake/roms2/r.bin", "rom two");
    schwung::finish_interrupted(root.string());
    CHECK(read(fake / "x/user.txt") == "user data" && holds(installing, "rom two") && holds(installing, "a file named x"));
    held();

    // The old version set aside and still in place under its own kind, a new version proven in another kind: the one
    // in place may be the aside under a second name, so neither is removed.
    fresh("1.0.0");
    copy_to(installing / "aside/audio_fx/fake");
    copy_to(root / "audio_fx/fake");
    write(fake / ".melodee-new", sealed("token"));
    schwung::finish_interrupted(root.string());
    CHECK(user_files_kept(root / "audio_fx/fake") && user_files_kept(fake) && holds(installing, "user key"));
    held();

    // A removal cut between its two kinds: the one set apart is removed, the other is still installed, unmarked.
    fresh("1.0.0");
    write(root / "audio_fx/fake/module.json", R"({"id": "fake", "component_type": "audio_fx"})");
    write(root / "audio_fx/fake/.melodee-gone", "token");
    copy_to(installing / "gone/sound_generators/fake");
    write(installing / "gone/sound_generators/fake/.melodee-gone", "token");
    fs::remove_all(fake);
    schwung::finish_interrupted(root.string());
    CHECK(!fs::exists(installing) && fs::exists(root / "audio_fx/fake/module.json") && !fs::exists(root / "audio_fx/fake/.melodee-gone"));
    CHECK(schwung::remove_module(root.string(), "fake", why) && !fs::exists(root / "audio_fx/fake"));

    // Installed in two kinds whose files clash: refused before anything moves.
    fresh("1.0.0");
    write(fake / "x/user.txt", "user data");
    write(root / "audio_fx/fake/module.json", R"({"id": "fake", "component_type": "audio_fx"})");
    write(root / "audio_fx/fake/x", "a file named x");
    CHECK(!schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
    CHECK_SAYS(why, "x");
    CHECK(read(fake / "x/user.txt") == "user data" && read(root / "audio_fx/fake/x") == "a file named x" && read(fake / "dsp.so") == "dsp one");
    CHECK(!fs::exists(installing));
    fs::remove_all(card);
}

// Each state a cut can leave, made by hand. An ordinary cut (the process ends between two steps) always ends in one
// whole version and nothing held. A torn rename (a power cut inside exFAT's own update of one rename: both names left,
// sharing what they hold, or neither) ends with nothing removed that another name still holds, and the next change
// of the module says to check the card.
void test_torn() {
    const fs::path card = fs::path(work) / "torn", root = card / "Melodee/Schwung/modules";
    const fs::path fake = root / "sound_generators/fake", installing = root / ".installing";
    const fs::path aside = installing / "aside/sound_generators/fake", held_folder = installing / "held";
    std::string id, why;
    const auto fresh = [&] { // v1 installed, the user's files in it
        fs::remove_all(card);
        fs::create_directories(card / "Melodee");
        CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
        add_user_files(fake);
    };
    const auto new_version = [&](const fs::path& at, const std::string& token) {
        write(at / "module.json", v2_manifest);
        write(at / "dsp.so", "dsp two");
        if (!token.empty()) write(at / ".melodee-new", sealed(token));
    };
    const auto placed = [&](const std::string& token) { // v1 set aside, v2 in its place: the state after "placed"
        fresh();
        fs::create_directories(aside.parent_path());
        fs::rename(fake, aside);
        new_version(fake, token);
    };
    const auto settled = [&] {
        return !fs::exists(installing) && !fs::exists(fake / ".melodee-new") && !fs::exists(fake / ".melodee-carry")
            && !fs::exists(fake / ".melodee-carry.new") && schwung::installed_in(root.string()).size() == 1;
    };
    const auto held = [&] {
        CHECK(!schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
        CHECK_SAYS(why, "computer");
        CHECK_SAYS(why, "install fake again");
        // The held folder may hold the user's own files, and Finder and Explorer hide it: copied out before it goes.
        for (const char* part : {".installing/held/fake", "hidden", "Finder", "Explorer", "ROMs", "Copy them"}) CHECK_SAYS(why, part);
        CHECK(why.find("Copy") < why.find("delete"));
        CHECK(!schwung::remove_module(root.string(), "fake", why));
        CHECK_SAYS(why, "computer");
    };
    const auto finish = [&] { schwung::finish_interrupted(root.string()); };
    const auto nothing_waits = [&] { // another module installs and goes, its marker with it
        CHECK(schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why) && why.empty());
        CHECK(!fs::exists(root / "midi_fx/two/.melodee-new"));
        CHECK(schwung::remove_module(root.string(), "two", why) && why.empty());
    };
    const auto copy = [](const fs::path& from, const fs::path& to) {
        fs::create_directories(to.parent_path());
        fs::copy(from, to, fs::copy_options::recursive);
    };

    // A carry rename torn with both names left: roms in the old version and the new, sharing its clusters. Listed, so a
    // doubled entry: the old version held whole, nothing carried or removed.
    placed("doubled");
    fs::rename(aside / "roms", fake / "roms");
    copy(fake / "roms", aside / "roms");
    write(aside / ".melodee-carry", carry_list({"roms", "MIDI"}));
    finish();
    CHECK(read(fake / "roms/rom.bin") == "rom" && holds(held_folder, "rom") && holds(held_folder, "song") && holds(held_folder, "user key"));
    held();
    // Torn with neither name left: a listed entry in neither folder. Held.
    placed("lost");
    write(aside / ".melodee-carry", carry_list({"banks"}));
    finish();
    CHECK(holds(held_folder, "user key") && holds(held_folder, "song"));
    held();
    // A list that is there but not whole (damaged): doubt, held.
    placed("damaged");
    write(aside / ".melodee-carry", "roms\n0123456789abcdef\n");
    finish();
    CHECK(holds(held_folder, "user key"));
    held();

    // Ordinary cuts in the carry: none held.
    // The list cut while it was written (write_whole()'s temporary, never put in place): no carry had begun.
    placed("cut-list");
    write(aside / ".melodee-carry.new", "roms");
    finish();
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && settled());
    // Cut part-way through the carry: the rest carried.
    placed("part-way");
    write(aside / ".melodee-carry", carry_list({"roms", "MIDI"}));
    fs::rename(aside / "roms", fake / "roms");
    finish();
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && settled());
    // Cut while the old version was being removed: what is left of it is the new version's own, removed.
    placed("dropping");
    write(aside / ".melodee-carry", carry_list({"config.json", "secrets", "roms", "MIDI", "presets", "lib", "doc.txt"}));
    for (const char* name : {"config.json", "secrets", "roms", "MIDI", "presets", "lib", "doc.txt"}) fs::rename(aside / name, fake / name);
    finish();
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && settled());

    // A cut between the two renames that set a module in two kinds aside: put back, nothing held.
    fresh();
    copy(fake, root / "audio_fx/fake");
    fs::create_directories(aside.parent_path());
    fs::rename(fake, aside);
    new_version(installing / "unpack/a1/fake", "two-kinds");
    finish();
    CHECK(read(fake / "dsp.so") == "dsp one" && user_files_kept(fake) && user_files_kept(root / "audio_fx/fake") && !fs::exists(installing));

    // The rename that placed the new version torn with both names left: the copy in the unpack folder held, the user's
    // files carried into the one in place.
    placed("placed-twice");
    copy(fake, installing / "unpack/a1/fake");
    finish();
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && !fs::exists(aside) && holds(held_folder, "dsp two"));
    held();

    // The rename that set the old version aside torn with neither name left: the new version, marked and whole, put
    // in place (one not marked, cut before it was, removed).
    fresh();
    fs::remove_all(fake);
    new_version(installing / "unpack/neither/fake", "neither"); // an install's token: the name of its unpack folder
    new_version(installing / "unpack/shipped/fake", "marked by its archive");
    new_version(installing / "unpack/unmarked/fake", "");
    finish();
    CHECK(read(fake / "dsp.so") == "dsp two" && settled());

    // A marked new version kept nowhere else, its id's folder holding another module: only that id is refused, saying
    // why; others install.
    fresh();
    fs::remove_all(fake);
    write(fake / "module.json", R"({"id": "other", "component_type": "sound_generator"})");
    new_version(installing / "unpack/fake", "other-folder");
    finish();
    CHECK(!fs::exists(installing / "unpack"));
    CHECK(schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why));
    CHECK(!schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
    CHECK_SAYS(why, "other");

    // A held folder left empty (a hold whose rename failed) refuses nothing.
    fresh();
    fs::create_directories(held_folder / "fake");
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why) && why.empty());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && settled());

    // The installer's names below the module's top are the user's, carried; at its top, one left over is not.
    fresh();
    write(fake / "presets/.melodee-new", "the user's own");
    write(fake / ".melodee-gone.new", "left over");
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
    CHECK(read(fake / "presets/.melodee-new") == "the user's own" && !fs::exists(fake / ".melodee-gone.new") && settled());

    // A removal cut part-way, as it could be before a marker went first: the unplaced new version's module.json gone,
    // its marker still there. No module: removed, and nothing waits for it.
    fresh();
    new_version(installing / "unpack/t1/fake", "t1");
    fs::remove(installing / "unpack/t1/fake/module.json");
    finish();
    CHECK(read(fake / "dsp.so") == "dsp one" && user_files_kept(fake) && settled());
    nothing_waits();
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why) && why.empty());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && settled());
    // A removal's folder emptied but for itself, a module in its place proven another one before: removed, not held.
    fresh();
    fs::create_directories(installing / "gone/sound_generators/fake");
    finish();
    CHECK(user_files_kept(fake) && settled());
    nothing_waits();

    // A marker and the carry list each on the card before they are put in place: a power cut can leave one named but
    // not whole, and a list in doubt holds what an ordinary cut would have finished.
    fresh();
    {
        std::lock_guard<std::mutex> lock(synced_lock);
        synced.clear();
    }
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
    CHECK(schwung::remove_module(root.string(), "fake", why));
    {
        std::lock_guard<std::mutex> lock(synced_lock);
        for (const char* name : {"/.melodee-new.new", "/.melodee-carry.new", "/.melodee-gone.new"}) {
            const bool through = std::any_of(synced.begin(), synced.end(), [&](const std::string& path) {
                return path.size() > std::strlen(name) && path.compare(path.size() - std::strlen(name), std::string::npos, name) == 0;
            });
            if (!through) std::cerr << name << " not written through\n";
            CHECK(through);
        }
    }

    // Why a change waits says what the cause is, and what to do. The card did not take a change (here the put-back of
    // an old version, its kind folder a file):
    fresh();
    fs::create_directories(aside.parent_path());
    fs::rename(fake, aside);
    fs::remove_all(root / "sound_generators");
    write(root / "sound_generators", "not a folder");
    finish();
    CHECK(fs::exists(aside));
    CHECK(!schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why));
    for (const char* part : {"could not finish", "fake", card.c_str(), "Try again", "disk check"}) CHECK_SAYS(why, part);
    CHECK(why.find("could not be read") == std::string::npos);
    // A part of the card that cannot be read (here a marked new version's module.json, a folder by that name): which
    // module it is cannot be told, so every install waits.
    fresh();
    new_version(installing / "unpack/unread/fake", "unread");
    fs::remove(installing / "unpack/unread/fake/module.json");
    fs::create_directories(installing / "unpack/unread/fake/module.json");
    CHECK(!schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why));
    for (const char* part : {"could not be read", card.c_str(), "disk check", "try again"}) CHECK_SAYS(why, part);
    fs::remove_all(card);
}

// What a Mac leaves in the work folder (Finder's .DS_Store and ._ files, the trash's, Spotlight's and fseventsd's
// folders), at each level of it: no install's, and nothing waits for it. Its files are removed; its folders are left
// as they are (a trash may hold what the user deleted).
void test_strays() {
    const fs::path card = fs::path(work) / "strays", root = card / "Melodee/Schwung/modules";
    const fs::path fake = root / "sound_generators/fake", installing = root / ".installing";
    std::string id, why;
    fs::remove_all(card);
    fs::create_directories(card / "Melodee");
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    add_user_files(fake);
    const auto files = [&] {
        for (const char* level : {"", "unpack", "aside", "aside/sound_generators", "gone", "gone/sound_generators", "held", "held/fake"}) {
            write(installing / level / ".DS_Store", "Finder's");
            write(installing / level / "._fake", "Finder's");
        }
    };
    files();
    schwung::finish_interrupted(root.string());
    CHECK(!fs::exists(installing));
    files();
    CHECK(schwung::install_archive(archive("good-2.tar.gz"), root.string(), "fake", "2.0.0", id, why) && why.empty());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp two" && !fs::exists(installing) && !fs::exists(fake / ".melodee-new"));
    files();
    for (const char* level : {"", "unpack", "held/fake"})
        for (const char* folder : {".Trashes/501", ".fseventsd", ".Spotlight-V100/Store-V2"}) write(installing / level / folder / "x", "a Mac's");
    schwung::finish_interrupted(root.string());
    CHECK(schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why) && why.empty());
    CHECK(!fs::exists(root / "midi_fx/two/.melodee-new"));
    CHECK(schwung::remove_module(root.string(), "two", why) && why.empty());
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why) && why.empty());
    CHECK(user_files_kept(fake) && read(fake / "dsp.so") == "dsp one" && !fs::exists(fake / ".melodee-new"));
    CHECK(schwung::remove_module(root.string(), "fake", why) && why.empty() && !fs::exists(fake));
    CHECK(read(installing / ".Trashes/501/x") == "a Mac's" && read(installing / "unpack/.Trashes/501/x") == "a Mac's");
    CHECK(read(installing / "held/fake/.fseventsd/x") == "a Mac's");
    CHECK(!fs::exists(installing / ".DS_Store") && !fs::exists(installing / "unpack/._fake") && !fs::exists(installing / "held/fake/.DS_Store"));
    fs::remove_all(card);
}

// A cut inside each removal, after each entry it removes (MELODEE_SCHWUNG_CUT=removing:<n>), with each folder's
// entries in name order and the other way round (a card lists them in the order they were written): the next arrival
// finishes it, one whole version with the user's files, nothing held, and no later change waits for it.
void test_cut_removing() {
    const fs::path card = fs::path(work) / "cut-removing", root = card / "Melodee/Schwung/modules";
    const fs::path fake = root / "sound_generators/fake";
    std::string id, why;
    const auto cut = [](const std::string& step, const std::function<void()>& what) { // true where it was cut there
        const pid_t child = fork();
        if (child == 0) {
            setenv("MELODEE_SCHWUNG_CUT", step.c_str(), 1);
            what();
            _exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        return WIFEXITED(status) && WEXITSTATUS(status) == 75;
    };
    const auto install = [&](const char* name, const char* version) {
        return [&, name, version] { schwung::install_archive(archive(name), root.string(), "", version, id, why); };
    };
    struct Case { const char* name; bool installed; const char* before; std::function<void()> removing; const char* dsp; };
    const std::vector<Case> cases {
        {"an update", true, nullptr, install("good-2.tar.gz", "2.0.0"), "dsp two"},
        {"its recovery cut aside", true, "aside", [&] { schwung::finish_interrupted(root.string()); }, "dsp one"},
        {"its recovery cut placed", true, "placed", [&] { schwung::finish_interrupted(root.string()); }, "dsp two"},
        {"a refused update", true, nullptr, install("reserved-new.tar.gz", "3.0.0"), "dsp one"},
        {"a removal", true, nullptr, [&] { schwung::remove_module(root.string(), "fake", why); }, nullptr},
        {"a first install", false, nullptr, install("good-1.tar.gz", "1.0.0"), "dsp one"},
    };
    for (const auto& each : cases)
        for (const std::string order : {"", ":reverse"}) {
            for (int n = 1; n < 200; ++n) {
                fs::remove_all(card);
                fs::create_directories(card / "Melodee");
                if (each.installed) {
                    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
                    add_user_files(fake);
                }
                if (each.before) CHECK(cut(each.before, install("good-2.tar.gz", "2.0.0")));
                const bool was_cut = cut("removing:" + std::to_string(n) + order, each.removing);
                if (n == 1 && !was_cut) std::cerr << each.name << order << ": no removal cut\n";
                if (n == 1) CHECK(was_cut);
                schwung::finish_interrupted(root.string());
                const bool settled = !fs::exists(root / ".installing") && !fs::exists(fake / ".melodee-new") && !fs::exists(fake / ".melodee-gone");
                const bool whole = each.dsp ? schwung::installed_in(root.string()).size() == 1 && read(fake / "dsp.so") == each.dsp
                                                  && (!each.installed || user_files_kept(fake))
                                            : schwung::installed_in(root.string()).empty();
                if (!settled || !whole) std::cerr << each.name << " cut at removing:" << n << order << ": not finished\n";
                CHECK(settled && whole);
                CHECK(schwung::install_archive(archive("two.tar.gz"), root.string(), "two", "", id, why) && why.empty());
                CHECK(!fs::exists(root / "midi_fx/two/.melodee-new") && schwung::remove_module(root.string(), "two", why) && why.empty());
                if (!was_cut) break;
            }
        }
    fs::remove_all(card);
}

// ---------------------------------------------------------------- fetching and the manager (catalog_server.py)

// http, plain http's only origin with the address nothing answers at; https by the tests' CA; https self-signed; a
// server that drops the TLS handshake.
std::string plain_site, secure_site, wrong_site, dead_site, handshake_site;

// The stand-in's own pages (counts, the log, what release.json says).
std::string get(const std::string& url) {
    std::string out;
    const std::atomic<bool> never {false};
    melodee::net::fetch(url, 10, 4 << 20, [&](const char* data, size_t n) { out.append(data, n); return true; }, never);
    return out;
}
int count(const std::string& path) { return std::atoi(get(plain_site + "/count?path=" + path).c_str()); }
void control(const std::string& what) { get(plain_site + "/control?" + what); }
std::vector<std::string> server_log() {
    std::vector<std::string> out;
    const auto list = juce::JSON::parse(juce::String(get(plain_site + "/log")));
    if (auto* each = list.getArray())
        for (const auto& line : *each) out.push_back(line.toString().toStdString());
    return out;
}
// Where `line` is in the log, the first time at or after `from`; -1 not there.
int logged_at(const std::vector<std::string>& log, const std::string& line, int from = 0) {
    for (int n = from; n < int(log.size()); ++n)
        if (log[size_t(n)] == line) return n;
    return -1;
}

juce::var state_of(schwung::Manager& manager) { return juce::JSON::parse(juce::String(manager.state_json())); }
std::string text(const juce::var& value) { return value.toString().toStdString(); }
// A list's item, none where it is no list or too short (juce::var's own [] reads past either).
juce::var item(const juce::var& list, int n) {
    const auto* each = list.getArray();
    return each && n >= 0 && n < each->size() ? each->getReference(n) : juce::var();
}
juce::var module_in(const juce::var& state, const std::string& id) {
    if (auto* each = state["modules"].getArray())
        for (const auto& module : *each)
            if (text(module["id"]) == id) return module;
    return {};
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
// Waits for a job of `kind` on `id` to end: its `last`.
juce::var last_of(schwung::Manager& manager, const std::string& kind, const std::string& id) {
    juce::var last;
    wait_until([&] {
        const auto state = state_of(manager);
        last = state["last"];
        return state["job"].isVoid() && state["queue"].size() == 0 && text(last["do"]) == kind && text(last["id"]) == id;
    });
    return last;
}
// Waits until the job running is a download of more than `bytes`.
bool downloading(schwung::Manager& manager, int64_t bytes = 64 << 10) {
    return wait_until([&] {
        const auto job = state_of(manager)["job"];
        return text(job["step"]) == "download" && juce::int64(job["done"]) > bytes;
    });
}
// Each file under `folder` with its size and time: what was written.
using Snapshot = std::map<std::string, std::pair<uintmax_t, long long>>;
Snapshot snapshot(const fs::path& folder) {
    Snapshot out;
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        struct stat about {};
        if (::lstat(it->path().c_str(), &about) == 0)
            out[it->path().string()] = {uintmax_t(about.st_size), (long long)about.st_mtim.tv_sec * 1000000000LL + about.st_mtim.tv_nsec};
    }
    return out;
}
// Whether this process holds a file open under `folder` (the card cannot be lent while it does).
bool open_under(const fs::path& folder) {
    std::error_code error;
    for (fs::directory_iterator it("/proc/self/fd", error), end; !error && it != end; it.increment(error)) {
        std::error_code e;
        const auto target = fs::read_symlink(it->path(), e).string();
        if (!e && target.rfind(folder.string() + "/", 0) == 0) return true;
    }
    return false;
}
std::time_t file_time(const fs::path& path) {
    struct stat about {};
    return ::stat(path.c_str(), &about) == 0 ? about.st_mtime : 0;
}
schwung::ManagerSources sources_at(const std::string& site) {
    return {site + "/catalog/module-catalog.json", site + "/catalog/release-metadata.json", site + "/raw", site + "/github"};
}
// The tests' cards are folders, not mounts: one counts as a card's own mount where it holds .mount (the seam
// ManagerLimits::mounted gives). The folder a card leaves behind has none, as a mount point has nothing of the card's.
schwung::ManagerLimits test_limits() {
    schwung::ManagerLimits limits;
    limits.mounted = [](int top) { return ::faccessat(top, ".mount", F_OK, 0) == 0; };
    return limits;
}
// A card's top folder, Melodee's folder on it, as the card has it.
fs::path fresh_card(const std::string& name) {
    const fs::path card = fs::path(work) / name;
    fs::remove_all(card);
    fs::create_directories(card / "Melodee");
    std::ofstream(card / ".mount") << "";
    return card;
}
// What a view was given (on the manager's thread), with what was on the card then; given "" it takes `slow_away` ms
// (a view slow to let go: what the manager's callers wait for, or not).
struct ViewLog {
    std::mutex lock;
    struct Shown { std::string top; bool unpack_left, file_open; };
    std::vector<Shown> shown;
    std::atomic<int> slow_away {0};
    void attach(schwung::Manager& manager, std::vector<fs::path> cards) {
        manager.set_view([this, cards](const std::string& top) {
            bool open = false, left = false;
            for (const auto& card : cards) {
                open = open || open_under(card);
                left = left || fs::exists(card / "Melodee/Schwung/modules/.installing/unpack");
            }
            if (top.empty() && slow_away) std::this_thread::sleep_for(std::chrono::milliseconds(slow_away.load()));
            std::lock_guard<std::mutex> held(lock);
            shown.push_back({top, left, open});
            return top.empty() ? top : top + "/Melodee/Schwung";
        });
    }
    // Each time it was given a card that differs from the one before (the same card is given again every few seconds,
    // as a card not read whole is read again).
    std::vector<Shown> changes() {
        std::lock_guard<std::mutex> held(lock);
        std::vector<Shown> out;
        for (const auto& s : shown)
            if (out.empty() || out.back().top != s.top) out.push_back(s);
        return out;
    }
    void clear() {
        std::lock_guard<std::mutex> held(lock);
        shown.clear();
    }
};
std::string version_of(const fs::path& folder) {
    return text(juce::JSON::parse(juce::String(read(folder / "module.json")))["version"]);
}

void test_fetch() {
    using melodee::net::FetchError;
    using melodee::net::fetch;
    const std::atomic<bool> never {false};
    std::string got;
    const auto take = [&](const char* data, size_t n) { got.append(data, n); return true; };
    const auto good = read(archive("good-1.tar.gz"));
    // A file, whole, its length told before it comes.
    uint64_t told = 0;
    auto result = fetch(plain_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never, [&](uint64_t n) { told = n; });
    CHECK(result.error == FetchError::None && result.status == 200 && got == good && told == good.size());
    // Not found: the status, nothing taken.
    got.clear();
    result = fetch(plain_site + "/status/404", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::Http && result.status == 404 && got.empty());
    CHECK_SAYS(result.why, "404");
    // A redirect to https, its certificate checked (the tests' CA): followed.
    got.clear();
    result = fetch(plain_site + "/redirect?to=" + secure_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::None && got == good);
    // A redirect from https to plain http: refused, nothing taken.
    got.clear();
    result = fetch(secure_site + "/redirect?to=" + plain_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error != FetchError::None && got.empty());
    // Plain http only from the origins the environment names (MELODEE_NET_PLAIN): the same server by another name is
    // refused before anything is sent.
    std::string other_name = plain_site;
    other_name.replace(other_name.find("127.0.0.1"), 9, "localhost");
    const int asked = count("/files/good-1.tar.gz");
    result = fetch(other_name + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::Other && got.empty() && count("/files/good-1.tar.gz") == asked);
    CHECK_SAYS(result.why, "https");
    CHECK(melodee::net::allowed(plain_site + "/x") && melodee::net::allowed("https://example.org/x"));
    CHECK(!melodee::net::allowed(other_name + "/x") && !melodee::net::allowed("ftp://example.org/x"));
    CHECK(!melodee::net::allowed(plain_site + ".evil.example/x") && !melodee::net::allowed("http://example.org/x"));
    // A certificate no one trusted signed: refused, saying so (the clock is right here, so not the clock).
    result = fetch(wrong_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::Certificate && got.empty());
    CHECK_SAYS(result.why, "certificate was refused");
    // A clock not set yet (before 2026): every certificate looks not yet valid, and the reason says the clock.
    CHECK_SAYS(melodee::net::clock_note(1700000000), "2023-11-14");
    CHECK(melodee::net::clock_note(std::time(nullptr)).empty());
    // A TLS handshake the network drops: no internet, not a certificate.
    result = fetch(handshake_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::NoNetwork && got.empty());
    // Larger than allowed: by the length it says, or as it comes.
    result = fetch(plain_site + "/big", 10, 8 << 20, take, never);
    CHECK(result.error == FetchError::TooLarge && got.empty());
    result = fetch(plain_site + "/files/good-1.tar.gz", 10, 100, take, never);
    CHECK(result.error == FetchError::TooLarge && got.empty());
    CHECK_SAYS(result.why, "1 MB");
    // What came not taken.
    result = fetch(plain_site + "/files/good-1.tar.gz", 10, 1 << 20, [](const char*, size_t) { return false; }, never);
    CHECK(result.error == FetchError::Write);
    // A connection cut part-way: no internet, as a network that went would leave it.
    result = fetch(plain_site + "/cut/good-2.tar.gz", 10, 1 << 20, [](const char*, size_t) { return true; }, never);
    CHECK(result.error == FetchError::NoNetwork);
    result = fetch(dead_site + "/files/good-1.tar.gz", 10, 1 << 20, take, never);
    CHECK(result.error == FetchError::NoNetwork && got.empty());
    // A server that sends nothing: the timeout ends it, or nothing coming for `idle` seconds; stop ends it sooner.
    auto start = std::chrono::steady_clock::now();
    result = fetch(plain_site + "/stall", 2, 1 << 20, take, never);
    CHECK(result.error == FetchError::NoNetwork && seconds_since(start) < 4);
    start = std::chrono::steady_clock::now();
    result = fetch(plain_site + "/stall", 60, 1 << 20, take, never, {}, 1);
    CHECK(result.error == FetchError::NoNetwork && seconds_since(start) < 4);
    start = std::chrono::steady_clock::now();
    result = fetch(plain_site + "/pause/slow.tar.gz", 60, 8 << 20, [](const char*, size_t) { return true; }, never, {}, 1);
    CHECK(result.error == FetchError::NoNetwork && seconds_since(start) < 5);
    std::atomic<bool> stop {false};
    std::thread later([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        stop = true;
    });
    start = std::chrono::steady_clock::now();
    result = fetch(plain_site + "/stall", 60, 1 << 20, take, stop);
    later.join();
    CHECK(result.error == FetchError::Stopped && seconds_since(start) < 2);
    CHECK(fetch("file:///etc/passwd", 10, 1 << 20, take, never).error == FetchError::Other && got.empty());
    // What was sent: Melodee and its version, nothing of the user or the device.
    CHECK(get(plain_site + "/agents") == std::string("Melodee/") + melodee::melodee_version());
    const auto headers = get(plain_site + "/headers");
    CHECK(headers.find("cookie") == std::string::npos && headers.find("referer") == std::string::npos
          && headers.find("authorization") == std::string::npos);
}

// The catalog fetched when asked for, kept five minutes and a copy on the card; the copy with its age when the server
// is gone; what the network hook is asked, and its answer; a fault in a job; a card that comes during a refresh.
void test_catalog_fetched() {
    const fs::path card = fresh_card("fetch-card"), cache = card / "Melodee/Schwung/manager-cache";
    const std::string catalog_path = "/catalog/module-catalog.json", metadata_path = "/catalog/release-metadata.json";
    get(plain_site + "/clear");
    {
        schwung::Manager manager(schwung::schwung_sources(), test_limits());
        std::vector<std::string> shown;
        manager.set_view([&](const std::string& top) {
            shown.push_back(top);
            return top.empty() ? top : top + "/Melodee/Schwung";
        });
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        manager.set_card(card.string());
        CHECK(wait_until([&] { return bool(state_of(manager)["catalog"]["live"]); }));
        const auto state = state_of(manager);
        CHECK(count(catalog_path) == 1 && count(metadata_path) == 1);
        CHECK(text(state["network"]["state"]) == "online" && text(state["card"]) == (card / "Melodee/Schwung").string());
        CHECK(std::llabs((long long)(juce::int64(state["catalog"]["at"])) - (long long)std::time(nullptr)) < 60);
        CHECK(int(state["catalog"]["age"]) >= 0 && text(state["catalog"]["error"]).empty());
        const auto fake = module_in(state, "fake");
        CHECK(text(fake["name"]) == "Fake" && text(fake["latest"]) == "2.0.0" && text(fake["support"]) == "yes");
        CHECK(!bool(fake["installed"]) && !bool(fake["update"]) && bool(fake["in_catalog"]));
        CHECK(text(fake["repo"]) == "test/fake" && text(fake["published"]) == "2026-06-01T10:00:00Z");
        CHECK(text(module_in(state, "samplerobot")["support"]) == "move_only");
        CHECK(text(module_in(state, "future")["support"]) == "not_working");
        CHECK_SAYS(text(module_in(state, "future")["why_not"]), "9.0.0");
        CHECK(text(item(module_in(state, "two")["needs"], 0)) == "one");
        CHECK(state["taxonomy"]["categories"].isArray() && text(state["host_version"]) == schwung::host_version);
        CHECK(state["job"].isVoid() && state["last"].isVoid() && state["queue"].size() == 0);
        // Kept five minutes: asked again, nothing is fetched; refresh() fetches.
        for (int n = 0; n < 5; ++n) state_of(manager);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(count(catalog_path) == 1);
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return count(catalog_path) == 2 && count(metadata_path) == 2; }));
        manager.stop();
        CHECK(!shown.empty() && shown.front() == card.string()); // (the thread is gone: read alone)
    }
    // The last good copies on the card, as they came.
    const auto served = get(plain_site + catalog_path);
    CHECK(read(cache / "catalog.json") == served && read(cache / "release-metadata.json") == get(plain_site + metadata_path));
    const std::time_t copied = file_time(cache / "catalog.json");

    // The server gone: the card's copy, with its age; the network hook asked once, and as it says there is none, the
    // fetch not tried again.
    {
        schwung::Manager manager(sources_at(dead_site), test_limits());
        int asked = 0;
        manager.set_network([&](const std::atomic<bool>&) { ++asked; return false; });
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        manager.set_card(card.string());
        CHECK(wait_until([&] { return !text(state_of(manager)["catalog"]["error"]).empty(); }));
        const auto state = state_of(manager);
        CHECK(!bool(state["catalog"]["live"]) && (std::time_t)juce::int64(state["catalog"]["at"]) == copied);
        CHECK(int(state["catalog"]["age"]) >= 0 && text(module_in(state, "fake")["name"]) == "Fake");
        CHECK(text(state["network"]["state"]) == "offline" && !text(state["network"]["why"]).empty());
        CHECK(asked == 1);
        CHECK(read(cache / "catalog.json") == served); // the copy kept as it was
    }
    // No copy and no server: no catalog, and the network says why.
    {
        const fs::path bare = fresh_card("fetch-bare");
        schwung::Manager manager(sources_at(dead_site), test_limits());
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        manager.set_card(bare.string());
        CHECK(wait_until([&] { return !text(state_of(manager)["catalog"]["error"]).empty(); }));
        const auto state = state_of(manager);
        CHECK(state["modules"].size() == 0 && juce::int64(state["catalog"]["at"]) == 0 && state["catalog"]["age"].isVoid());
        CHECK(text(state["network"]["state"]) == "offline" && !text(state["network"]["why"]).empty());
        CHECK(!fs::exists(bare / "Melodee/Schwung/manager-cache/catalog.json"));
        fs::remove_all(bare);
    }
    // A server that answers 503: the network asked, then once more; not again where the hook says there is no network.
    {
        auto failing = schwung::schwung_sources();
        failing.catalog = plain_site + "/status/503";
        schwung::Manager manager(failing, test_limits());
        int asked = 0;
        bool there = true;
        manager.set_network([&](const std::atomic<bool>&) { ++asked; return there; });
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return !text(state_of(manager)["catalog"]["error"]).empty(); }));
        CHECK(count("/status/503") == 2 && asked == 1);
        there = false;
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return asked == 2 && state_of(manager)["job"].isVoid(); }));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(count("/status/503") == 3);
        // A fault in a job (here the network hook's): that job ends with it as its reason, the thread goes on.
        manager.set_network([](const std::atomic<bool>&) -> bool { throw std::runtime_error("the hook broke"); });
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return text(state_of(manager)["catalog"]["error"]).find("the hook broke") != std::string::npos; }));
        CHECK(manager.running() && count("/status/503") == 4);
        manager.set_network({});
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return count("/status/503") == 6; }));
        // A hook that waits for the network: stop() ends its wait.
        std::atomic<bool> waiting {false};
        manager.set_network([&](const std::atomic<bool>& stop) {
            waiting = true;
            for (int n = 0; n < 2000 && !stop; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            return false;
        });
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return bool(waiting); }));
        const auto start = std::chrono::steady_clock::now();
        manager.stop();
        CHECK(seconds_since(start) < 2 && !manager.running());
    }
    // stop() while the server sends nothing: back within two seconds.
    auto stalling = schwung::schwung_sources();
    stalling.catalog = plain_site + "/stall";
    {
        schwung::Manager manager(stalling, test_limits());
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return count("/stall") == 1; }));
        const auto start = std::chrono::steady_clock::now();
        manager.stop();
        CHECK(seconds_since(start) < 2 && !manager.running());
    }
    // A card that comes while a refresh begun without one waits for nothing: taken up at once, the refresh asked again.
    {
        get(plain_site + "/clear");
        schwung::Manager manager(stalling, test_limits());
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        CHECK(manager.refresh());
        CHECK(wait_until([&] { return count("/stall") == 1; }));
        const auto start = std::chrono::steady_clock::now();
        manager.set_card(card.string());
        CHECK(wait_until([&] { return !text(state_of(manager)["card"]).empty(); }, 10) && seconds_since(start) < 3);
        CHECK(wait_until([&] { return count("/stall") == 2; }, 10));
        manager.stop();
    }
    fs::remove_all(card);
}

// Installing, needs first; removing, refused while needed; the release asset when there is no release.json; an update
// cut part-way, the network hook's answers; update all; an uploaded archive; a success with a reason; and without a
// card, nothing at all.
// Issue 7 of the final review: a copy of the catalog into the manager's cache whose close() fails (a card error) is
// closed once, never again (its number may be another thread's file by then), and the copy is not kept.
void test_close_once() {
    const fs::path card = fresh_card("close-card"), cache = card / "Melodee/Schwung/manager-cache";
    get(plain_site + "/clear");
    schwung::Manager manager(schwung::schwung_sources(), test_limits());
    manager.set_view([](const std::string& top) { return top.empty() ? top : top + "/Melodee/Schwung"; });
    closed_twice = 0;
    fail_close = true;
    manager.start();
    CHECK(manager.running());
    if (!manager.running()) { fail_close = false; return; }
    manager.set_card(card.string());
    CHECK(wait_until([&] { return bool(state_of(manager)["catalog"]["live"]) && !fail_close; }));
    manager.stop();
    CHECK(!fail_close && closed_twice == 0);
    if (closed_twice) std::cerr << "a cache copy closed again after its close failed: " << closed_twice << " time(s)\n";
    fail_close = false;
    std::error_code e;
    for (const auto& f : fs::directory_iterator(cache, e)) CHECK(f.path().extension() != ".part"); // none left beside
}

void test_manager_jobs() {
    get(plain_site + "/clear");
    control("fake=good");
    const auto fetched_for_modules = [] {
        for (const auto& line : server_log())
            if (line.find("/raw/") != std::string::npos || line.find("/files/") != std::string::npos
                || line.find("/github/") != std::string::npos || line.find("/slow/") != std::string::npos)
                return true;
        return false;
    };
    // Without a card: refused with the reason; nothing fetched for it, nothing written anywhere.
    {
        schwung::Manager manager(schwung::schwung_sources(), test_limits());
        manager.start();
        CHECK(manager.running());
        if (!manager.running()) return; // (none of what follows could end)
        const Snapshot before = snapshot(work);
        CHECK(!manager.install("fake"));
        const auto state = state_of(manager);
        CHECK(text(state["last"]["do"]) == "install" && text(state["last"]["id"]) == "fake" && !bool(state["last"]["ok"]));
        CHECK_SAYS(text(state["last"]["why"]), "card");
        CHECK(!manager.remove("fake") && !manager.update_all() && !manager.install_file(archive("good-1.tar.gz")));
        CHECK(text(state_of(manager)["card"]).empty() && !manager.busy_with_card());
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!fetched_for_modules() && snapshot(work) == before && fs::exists(archive("good-1.tar.gz")));
        // A folder that is no card's mount (what a card that went leaves where it was mounted, the MPC's own storage),
        // empty, or holding a Melodee folder an older part of Melodee left there with an install's leftovers in it:
        // nothing fetched for a module, nothing made, finished or copied in it.
        const fs::path bare = fs::path(work) / "mount-point";
        for (const bool left : {false, true}) {
            fs::remove_all(bare);
            fs::create_directory(bare);
            if (left) {
                fs::create_directories(bare / "Melodee/Schwung/modules/.installing/unpack/old/fake");
                std::ofstream(bare / "Melodee/Schwung/modules/.installing/unpack/old/fake/half.bin") << "half";
            }
            const Snapshot there = snapshot(bare);
            manager.set_card(bare.string());
            CHECK(manager.install("fake"));
            const auto last = last_of(manager, "install", "fake");
            CHECK(!bool(last["ok"]));
            CHECK_SAYS(text(last["why"]), "card");
            const int fetched = count("/catalog/release-metadata.json");
            CHECK(manager.refresh());
            CHECK(wait_until([&] {
                const auto now = state_of(manager);
                return count("/catalog/release-metadata.json") > fetched && now["job"].isVoid() && now["queue"].size() == 0;
            }));
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            CHECK(bool(state_of(manager)["catalog"]["live"]) && snapshot(bare) == there && !fetched_for_modules());
            manager.release_card();
        }
        fs::remove_all(bare);
    }

    const fs::path card = fresh_card("jobs-card"), root = card / "Melodee/Schwung/modules";
    const fs::path cache = card / "Melodee/Schwung/manager-cache";
    schwung::Manager manager(schwung::schwung_sources(), test_limits());
    manager.start();
    CHECK(manager.running());
    if (!manager.running()) return;
    manager.set_card(card.string());

    // What a module needs, first: one, then two, each from its own release (release.json's multi-module shape).
    get(plain_site + "/clear");
    CHECK(manager.install("two"));
    auto last = last_of(manager, "install", "two");
    CHECK(bool(last["ok"]) && text(last["why"]).empty());
    auto log = server_log();
    const int one_at = logged_at(log, "plain /files/one.tar.gz"), two_at = logged_at(log, "plain /files/two-only.tar.gz");
    CHECK(logged_at(log, "plain /raw/test/pair/main/release.json") >= 0 && one_at >= 0 && two_at > one_at);
    CHECK(logged_at(log, "plain /raw/test/pair/main/release.json", one_at) > one_at);
    CHECK(version_of(root / "audio_fx/one") == "1.0.0" && version_of(root / "midi_fx/two") == "2.0.0");
    auto state = state_of(manager);
    CHECK(bool(module_in(state, "one")["installed"]) && text(module_in(state, "one")["installed_version"]) == "1.0.0");
    CHECK(text(item(module_in(state, "one")["needed_by"], 0)) == "two" && module_in(state, "one")["needed_by"].size() == 1);
    CHECK(manager.take_changed() && !manager.take_changed());
    CHECK(!fs::exists(cache / "download.tar.gz") && !fs::exists(root / ".installing"));
    // Removing one that is needed: refused, naming what needs it.
    CHECK(manager.remove("one"));
    last = last_of(manager, "remove", "one");
    CHECK(!bool(last["ok"]) && fs::exists(root / "audio_fx/one/module.json"));
    CHECK_SAYS(text(last["why"]), "One is needed by Two"); // by the catalog's names, not the ids
    CHECK(manager.remove("two"));
    CHECK(bool(last_of(manager, "remove", "two")["ok"]) && !fs::exists(root / "midi_fx/two"));
    CHECK(manager.remove("one"));
    CHECK(bool(last_of(manager, "remove", "one")["ok"]) && !fs::exists(root / "audio_fx/one"));
    CHECK(manager.take_changed());

    // No release.json: the repository's latest release asset, through GitHub's redirect to https, module.json's own
    // version.
    get(plain_site + "/clear");
    CHECK(manager.install("flat"));
    CHECK(bool(last_of(manager, "install", "flat")["ok"]) && version_of(root / "audio_fx/flat") == "0.2.0");
    log = server_log();
    const int asked_release = logged_at(log, "plain /raw/test/flat/main/release.json");
    const int asked_asset = logged_at(log, "plain /github/test/flat/releases/latest/download/flat-module.tar.gz");
    CHECK(asked_release >= 0 && asked_asset > asked_release && logged_at(log, "secure /files/flat.tar.gz") > asked_asset);

    // An update cut part-way: the network asked, with nothing of the manager's open on the card meanwhile, and the
    // download tried once more; the old version as it was, the reason.
    std::string id, why;
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    CHECK(manager.refresh()); // a module copied onto the card: seen once the card is looked at again
    CHECK(wait_until([&] { return text(module_in(state_of(manager), "fake")["installed_version"]) == "1.0.0"; }));
    state = state_of(manager);
    CHECK(text(module_in(state, "fake")["installed_version"]) == "1.0.0" && bool(module_in(state, "fake")["update"]));
    std::atomic<int> asked {0};
    std::atomic<bool> open_while_asked {false}, there {true};
    manager.set_network([&](const std::atomic<bool>&) {
        ++asked;
        open_while_asked = open_while_asked || open_under(card);
        return bool(there);
    });
    control("fake=cut");
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && !text(last["why"]).empty() && count("/cut/good-2.tar.gz") == 2 && asked == 1 && !open_while_asked);
    CHECK(read(root / "sound_generators/fake/dsp.so") == "dsp one" && version_of(root / "sound_generators/fake") == "1.0.0");
    CHECK(!fs::exists(cache / "download.tar.gz") && !fs::exists(root / ".installing"));
    // The hook says there is no network: not tried again.
    there = false;
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && count("/cut/good-2.tar.gz") == 3 && asked == 2 && !open_while_asked);
    CHECK(!fs::exists(cache / "download.tar.gz"));
    // Update all, the update failing: the module named as the catalog names it.
    CHECK(manager.update_all());
    last = last_of(manager, "update_all", "");
    CHECK(!bool(last["ok"]) && version_of(root / "sound_generators/fake") == "1.0.0");
    CHECK_SAYS(text(last["why"]), "Fake: ");
    manager.set_network({});
    // Update all: each module the catalog has a newer release of. A module playing while it is updated runs from a copy
    // in RAM, its other files linked to the card (mpc_device.h stage()), mapped or open: the update never writes into
    // a file in place (a file mapped and cut short would stop Melodee with SIGBUS), so what it has stays as it was
    // until it is opened again.
    control("fake=good");
    const int held = ::open((root / "sound_generators/fake/dsp.so").c_str(), O_RDONLY | O_CLOEXEC);
    void* mapped = held >= 0 ? ::mmap(nullptr, 7, PROT_READ, MAP_SHARED, held, 0) : MAP_FAILED;
    CHECK(mapped != MAP_FAILED);
    CHECK(manager.update_all());
    CHECK(bool(last_of(manager, "update_all", "")["ok"]));
    CHECK(read(root / "sound_generators/fake/dsp.so") == "dsp two" && version_of(root / "sound_generators/fake") == "2.0.0");
    if (mapped != MAP_FAILED) {
        CHECK(std::string(static_cast<const char*>(mapped), 7) == "dsp one");
        ::munmap(mapped, 7);
    }
    char was[8] {};
    CHECK(held >= 0 && ::pread(held, was, 7, 0) == 7 && std::string(was) == "dsp one");
    if (held >= 0) ::close(held);
    state = state_of(manager);
    CHECK(text(module_in(state, "fake")["installed_version"]) == "2.0.0" && !bool(module_in(state, "fake")["update"]));
    // A download at an address the environment did not give, in plain http: refused, the module as it was.
    control("fake=http");
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && read(root / "sound_generators/fake/dsp.so") == "dsp two");
    CHECK_SAYS(text(last["why"]), "https");
    // An archive sent to it (the page's upload): installed with module.json's own version, then deleted.
    const fs::path upload = card / "upload.tar.gz";
    fs::copy_file(archive("good-1.tar.gz"), upload);
    CHECK(manager.install_file(upload.string()));
    CHECK(bool(last_of(manager, "install_file", "fake")["ok"]) && !fs::exists(upload));
    CHECK(version_of(root / "sound_generators/fake") == "1.0.0");
    // Installed, and part of the old version held (here a carry list no install wrote, found in it): ok, and the
    // installer's reason kept for the page.
    std::ofstream(root / "sound_generators/fake/.melodee-carry") << "not a list Melodee wrote\n";
    control("fake=good");
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(bool(last["ok"]) && version_of(root / "sound_generators/fake") == "2.0.0");
    CHECK_SAYS(text(last["why"]), "half-changed");
    fs::remove_all(root / ".installing/held"); // as a person would, as the reason says
    manager.stop();
    fs::remove_all(card);
}

// The card going during a download, as it is pulled (where it was mounted is the MPC's own storage again, and empty,
// before the service thread notices) or lent; another card, or the same one, at once after; uploads dropped with it.
void test_card_comes_and_goes() {
    const fs::path card = fresh_card("moving-card"), other = fresh_card("moving-other");
    const fs::path away = fs::path(work) / "moving-card-away", root = card / "Melodee/Schwung/modules";
    const fs::path cache = card / "Melodee/Schwung/manager-cache";
    fs::remove_all(away);
    std::string id, why;
    CHECK(schwung::install_archive(archive("good-1.tar.gz"), root.string(), "fake", "1.0.0", id, why));
    schwung::Manager manager(schwung::schwung_sources(), test_limits());
    ViewLog view;
    view.attach(manager, {card, away, other});
    manager.start();
    CHECK(manager.running());
    if (!manager.running()) return;
    manager.set_card(card.string());
    control("fake=slow");

    // Pulled: the download goes on into the file opened on the card that went, never where it was mounted. set_card("")
    // waits for nothing (the view here slow to let go); the job ends within a second, the view is told last, and
    // nothing is written after, on either. What the cut left stays on the card until it comes back.
    view.slow_away = 300;
    view.clear();
    CHECK(manager.install("fake"));
    CHECK(downloading(manager));
    CHECK(juce::int64(state_of(manager)["job"]["total"]) == juce::int64(fs::file_size(archive("slow.tar.gz"))));
    CHECK(manager.busy_with_card());
    fs::rename(card, away);
    fs::create_directory(card);
    const auto done_then = juce::int64(state_of(manager)["job"]["done"]);
    CHECK(wait_until([&] { return juce::int64(state_of(manager)["job"]["done"]) > done_then; }, 10));
    auto start = std::chrono::steady_clock::now();
    manager.set_card("");
    CHECK(seconds_since(start) < 0.1 && manager.busy_with_card());
    CHECK(wait_until([&] { return !manager.busy_with_card(); }, 1.5));
    CHECK(!open_under(away) && !open_under(card));
    auto seen = view.changes();
    CHECK(!seen.empty() && seen.back().top.empty() && !seen.back().file_open);
    const Snapshot then = snapshot(away);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK(fs::is_empty(card) && snapshot(away) == then && fs::exists(away / "Melodee/Schwung/manager-cache/download.tar.gz"));
    auto last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]));
    CHECK_SAYS(text(last["why"]), "card");
    CHECK(text(state_of(manager)["card"]).empty());
    // Back: shown to modules first, then what the cut left finished (an unpack folder planted as a cut would leave
    // one, and the download); the module as it was.
    fs::remove(card);
    fs::rename(away, card);
    fs::create_directories(root / ".installing/unpack/fake");
    std::ofstream(root / ".installing/unpack/fake/half.bin") << "half";
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state_of(manager)["card"]).empty() && !manager.busy_with_card(); }));
    seen = view.changes();
    CHECK(seen.size() >= 2 && seen[seen.size() - 2].top.empty() && seen.back().top == card.string() && seen.back().unpack_left);
    CHECK(!fs::exists(root / ".installing") && !fs::exists(cache / "download.tar.gz"));
    CHECK(read(root / "sound_generators/fake/dsp.so") == "dsp one" && version_of(root / "sound_generators/fake") == "1.0.0");

    // Lent: release_card() waits until the manager has let go and the view was told; what was being fetched is
    // removed through the folder still open, so nothing of the manager's is left on the lent card.
    view.clear();
    CHECK(manager.install("fake"));
    CHECK(downloading(manager));
    start = std::chrono::steady_clock::now();
    CHECK(manager.release_card());
    CHECK(seconds_since(start) >= 0.3 && seconds_since(start) < 2 && !manager.busy_with_card() && !open_under(card));
    seen = view.changes();
    CHECK(!seen.empty() && seen.back().top.empty() && !seen.back().file_open);
    CHECK(!fs::exists(cache / "download.tar.gz") && read(root / "sound_generators/fake/dsp.so") == "dsp one");
    CHECK_SAYS(text(last_of(manager, "install", "fake")["why"]), "lent");
    // Lent with nothing running: let go at once (the view's own time).
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state_of(manager)["card"]).empty() && !manager.busy_with_card(); }));
    start = std::chrono::steady_clock::now();
    CHECK(manager.release_card() && seconds_since(start) < 1 && !open_under(card) && view.changes().back().top.empty());

    // Pulled, and another card in at once: the first let go of and taken from the view, then the other shown and used.
    manager.set_card(card.string());
    CHECK(wait_until([&] { return !text(state_of(manager)["card"]).empty() && !manager.busy_with_card(); }));
    view.clear();
    CHECK(manager.install("fake"));
    CHECK(downloading(manager));
    start = std::chrono::steady_clock::now();
    manager.set_card("");
    manager.set_card(other.string());
    CHECK(seconds_since(start) < 0.1);
    CHECK(wait_until([&] { return text(state_of(manager)["card"]) == (other / "Melodee/Schwung").string() && !manager.busy_with_card(); }));
    seen = view.changes();
    CHECK(seen.size() == 2 && seen[0].top.empty() && !seen[0].file_open && seen[1].top == other.string());
    CHECK_SAYS(text(last_of(manager, "install", "fake")["why"]), "card");
    // The same card out and in again at once (another card in the same slot, at the same mount point): let go of,
    // taken from the view and shown again, what the cut left finished.
    manager.set_card(card.string());
    CHECK(wait_until([&] { return text(state_of(manager)["card"]) == (card / "Melodee/Schwung").string() && !manager.busy_with_card(); }));
    view.clear();
    CHECK(manager.install("fake"));
    CHECK(downloading(manager));
    manager.set_card("");
    manager.set_card(card.string());
    CHECK(wait_until([&] {
        const auto now = view.changes();
        return now.size() == 2 && !manager.busy_with_card() && !text(state_of(manager)["card"]).empty();
    }));
    seen = view.changes();
    CHECK(seen.size() == 2 && seen[0].top.empty() && seen[1].top == card.string());
    CHECK(!fs::exists(cache / "download.tar.gz") && read(root / "sound_generators/fake/dsp.so") == "dsp one");
    view.slow_away = 0;
    manager.stop();

    // An upload queued behind a refresh, the card lent: dropped, deleted, and named by its file's name; one queued
    // when stop() comes: deleted too.
    auto stalling = schwung::schwung_sources();
    stalling.catalog = plain_site + "/stall";
    {
        schwung::Manager slow(stalling, test_limits());
        slow.start();
        slow.set_card(card.string());
        const fs::path upload = card / "upload one.tar.gz";
        fs::copy_file(archive("good-1.tar.gz"), upload);
        const int stalls = count("/stall");
        CHECK(slow.refresh());
        CHECK(wait_until([&] { return count("/stall") == stalls + 1; }));
        CHECK(slow.install_file(upload.string()));
        CHECK(slow.release_card());
        const auto dropped = state_of(slow)["last"];
        CHECK(text(dropped["do"]) == "install_file" && text(dropped["id"]) == "upload one.tar.gz" && !bool(dropped["ok"]));
        CHECK(!fs::exists(upload));
        slow.set_card(card.string());
        const fs::path second = card / "upload two.tar.gz";
        fs::copy_file(archive("good-1.tar.gz"), second);
        CHECK(wait_until([&] { return count("/stall") >= stalls + 2; }));
        CHECK(slow.install_file(second.string()));
        slow.stop();
        CHECK(!fs::exists(second));
    }
    control("fake=good");
    fs::remove_all(card);
    fs::remove_all(other);
}

// A module's download: ended when nothing comes for a while, or after its time in all; the room the card must keep,
// by the length the server says and as it comes. Limits made small, the card's room as the test says.
void test_limits_and_room() {
    const fs::path card = fresh_card("limits-card"), root = card / "Melodee/Schwung/modules";
    const fs::path cache = card / "Melodee/Schwung/manager-cache";
    auto limits = test_limits();
    limits.module_idle_seconds = 1;
    limits.module_most_seconds = 10;
    limits.reserve = 256 << 10;
    std::atomic<bool> unsized_room {false};
    limits.room = [&](int file) -> uint64_t {
        struct stat about {};
        const uint64_t written = ::fstat(file, &about) == 0 ? uint64_t(about.st_size) : 0;
        const uint64_t room = 512u << 10; // the slow archive (over 1 MB) and the reserve do not fit
        return unsized_room ? room - std::min(written, room) : room;
    };
    schwung::Manager manager(schwung::schwung_sources(), limits);
    manager.set_network([](const std::atomic<bool>&) { return false; }); // no network: no second try
    manager.start();
    CHECK(manager.running());
    if (!manager.running()) return;
    manager.set_card(card.string());
    // Its length said, more than the room leaves: refused before it comes.
    control("fake=slow");
    auto start = std::chrono::steady_clock::now();
    CHECK(manager.install("fake"));
    auto last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && seconds_since(start) < 2 && !fs::exists(cache / "download.tar.gz") && !fs::exists(root / "sound_generators/fake"));
    CHECK_SAYS(text(last["why"]), "room");
    // Its length not said: stopped once what came leaves less than the reserve.
    unsized_room = true;
    control("fake=unsized");
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && !fs::exists(cache / "download.tar.gz") && !fs::exists(root / "sound_generators/fake"));
    CHECK_SAYS(text(last["why"]), "room");
    unsized_room = false;
    // Nothing coming for a second: ended.
    control("fake=pause");
    start = std::chrono::steady_clock::now();
    CHECK(manager.install("fake"));
    last = last_of(manager, "install", "fake");
    CHECK(!bool(last["ok"]) && seconds_since(start) < 4 && !fs::exists(cache / "download.tar.gz"));
    manager.stop();
    // Coming, but slower than its time in all allows (2 s here, 30 minutes on the MPC): ended.
    auto timed = test_limits();
    timed.module_idle_seconds = 30;
    timed.module_most_seconds = 2;
    schwung::Manager slow(schwung::schwung_sources(), timed);
    slow.set_network([](const std::atomic<bool>&) { return false; });
    slow.start();
    slow.set_card(card.string());
    control("fake=slow");
    start = std::chrono::steady_clock::now();
    CHECK(slow.install("fake"));
    last = last_of(slow, "install", "fake");
    CHECK(!bool(last["ok"]) && seconds_since(start) < 4.5 && !fs::exists(cache / "download.tar.gz"));
    slow.stop();
    control("fake=good");
    fs::remove_all(card);
}

} // namespace

// ---------------------------------------------------------------- a module's Python (python.h)

// What the stand-in release's sum is (the test's hashlib), and a manager that fetches it from the stand-in.
schwung::PythonRelease stand_in_python() {
    schwung::PythonRelease release = schwung::python_release();
    release.sha256 = read(archive("python.sha256"));
    release.size = fs::file_size(archive("python.tar.gz"));
    return release;
}
schwung::ManagerLimits python_limits() {
    auto limits = test_limits();
    limits.ram = work + "/ram";
    return limits;
}
bool ram_clean() {
    std::error_code error;
    return !fs::exists(work + "/ram", error) || fs::is_empty(work + "/ram", error);
}
// The names a zip holds (the standard library's: no start line before it).
std::vector<std::string> zip_names(const fs::path& zip) {
    std::vector<std::string> out;
    juce::ZipFile file(juce::File(zip.string()));
    for (int n = 0; n < file.getNumEntries(); ++n) out.push_back(file.getEntry(n)->filename.toStdString());
    return out;
}
bool has(const std::vector<std::string>& names, const std::string& name) { return std::find(names.begin(), names.end(), name) != names.end(); }
// What running `program` prints (stdout and stderr), and its exit.
std::string run_out(const std::string& command, int& code) {
    std::string out;
    FILE* pipe = ::popen((command + " 2>&1").c_str(), "r");
    char buffer[512];
    while (pipe && std::fgets(buffer, sizeof buffer, pipe)) out += buffer;
    code = pipe ? ::pclose(pipe) : -1;
    return out;
}
// /proc/<pid>/limits of this program's child called `name` ("" none).
std::string child_limits(const std::string& name) {
    std::error_code error;
    for (fs::directory_iterator it("/proc", error), end; !error && it != end; it.increment(error)) {
        const std::string pid = it->path().filename().string();
        if (pid.find_first_not_of("0123456789") != std::string::npos) continue;
        std::ifstream stat(it->path() / "stat");
        std::string line;
        std::getline(stat, line);
        const auto open = line.find('('), close = line.rfind(')');
        if (open == std::string::npos || close == std::string::npos || line.substr(open + 1, close - open - 1) != name) continue;
        if (std::atoi(line.c_str() + close + 4) != ::getpid()) continue;
        return read(it->path() / "limits");
    }
    return "";
}
// A Webstream with its Python, as the installer leaves it: what it holds, and what runs.
void check_python_in(const fs::path& folder) {
    CHECK(schwung::has_python(folder.string()));
    CHECK(read(folder / "bin/python3").rfind("#!/bin/sh\n", 0) == 0); // the stand-in's python3.13
    CHECK(fs::is_regular_file(folder / "lib/python3.13/lib-dynload/math.cpython-313-aarch64-linux-gnu.so")
          && fs::is_regular_file(folder / "lib/python3.13/lib-dynload/_ssl.cpython-313-aarch64-linux-gnu.so"));
    CHECK(!fs::exists(folder / "lib/python3.13/lib-dynload/_tkinter.cpython-313-aarch64-linux-gnu.so")
          && !fs::exists(folder / "lib/python3.13/lib-dynload/_testcapi.cpython-313-aarch64-linux-gnu.so"));
    CHECK(!fs::exists(folder / "lib/libpython3.13.so.1.0") && !fs::exists(folder / "lib/libtcl9.0.so") && !fs::exists(folder / "include")
          && !fs::exists(folder / "bin/pip3") && !fs::exists(folder / "lib/python3.13/test") && !fs::exists(folder / "lib/python3.13/os.py"));
    // Few files: the binary, the zip, the shared objects kept, the name that says it is there.
    size_t files = 0;
    std::error_code listed;
    for (fs::recursive_directory_iterator it(folder / "lib", listed), end; !listed && it != end; it.increment(listed)) files += it->is_regular_file();
    CHECK(files == 4);
    const auto names = zip_names(folder / "lib/python313.zip");
    CHECK(has(names, "os.pyc") && has(names, "encodings/__init__.pyc") && has(names, "sitecustomize.pyc") && has(names, "LICENSE.txt"));
    CHECK(has(names, "broken.py") && !has(names, "os.py")); // what does not compile stays its source
    for (const char* dropped : {"test/test_os.pyc", "tkinter/__init__.pyc", "idlelib/idle.pyc", "ensurepip/__init__.pyc",
                                "site-packages/pip/__init__.pyc", "__pycache__/os.cpython-313.pyc", "lib-dynload/math.cpython-313-aarch64-linux-gnu.so"})
        CHECK(!has(names, dropped));
    // yt-dlp: a start line that runs the Python beside it, then its zip precompiled; run as a program it runs.
    const auto program = read(folder / "bin/yt-dlp");
    CHECK(program.rfind("#!/bin/sh\nexec \"${0%/*}/python3\" \"$0\" \"$@\"\nexit 1\n", 0) == 0);
    CHECK(program.find("__main__.pyc") != std::string::npos && program.find("yt_dlp/__init__.pyc") != std::string::npos
          && program.find("yt_dlp/data.txt") != std::string::npos);
    std::error_code error; // exFAT has no modes: its files run as they are
    fs::permissions(folder / "bin/yt-dlp", fs::perms::owner_all, error);
    fs::permissions(folder / "bin/python3", fs::perms::owner_all, error);
    int code = 0;
    const auto said = run_out("env PATH=/usr/local/bin:/usr/bin:/bin " + (folder / "bin/yt-dlp").string(), code);
    CHECK(code == 0 && said == "fake yt-dlp kept as it is\n");
    if (said != "fake yt-dlp kept as it is\n") std::cerr << "yt-dlp said: " << said << "\n";
}

void test_python() {
    // SHA-256, by FIPS 180-2's examples and the stand-in release's own sum.
    CHECK(schwung::sha256_hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(schwung::sha256_hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(schwung::sha256_hex(two_blocks.data(), two_blocks.size()) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const std::string million(1000000, 'a');
    CHECK(schwung::sha256_hex(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    std::string why;
    const int fd = ::open(archive("python.tar.gz").c_str(), O_RDONLY);
    CHECK(schwung::sha256_of(fd, why) == read(archive("python.sha256")));
    ::close(fd);
    // The pinned release, and which modules get one.
    const auto pinned = schwung::python_release();
    CHECK(pinned.sha256 == "6ba18019c976442543df14609e3c8d32943a85dff417900cea3fc9290a61748d" && pinned.size == 27388148);
    CHECK(pinned.path == "astral-sh/python-build-standalone/releases/download/20261215/"
                         "cpython-3.13.18%2B20261215-aarch64-unknown-linux-gnu-install_only_stripped.tar.gz");
    CHECK(schwung::needs_python("webstream") && !schwung::needs_python("fake") && !schwung::needs_python("radiogarden"));

    // The installer with the Python added: placed with it, or not at all.
    const std::string ram = work + "/ram";
    const auto adder = [&](const std::atomic<bool>* stop) {
        return [&, stop](const std::string& id, const std::string& folder, std::string& reason) {
            return !schwung::needs_python(id) || schwung::add_python(archive("python.tar.gz"), stand_in_python(), folder, ram, stop, reason);
        };
    };
    {
        const std::string root = work + "/python-install/modules";
        const fs::path folder = fs::path(root) / "sound_generators/webstream";
        std::string id;
        const auto start = std::chrono::steady_clock::now();
        CHECK(schwung::install_archive(archive("webstream-1.tar.gz"), root, "", "", id, why, nullptr, adder(nullptr)));
        std::cout << "python: added in " << seconds_since(start) << " s (stand-in)\n";
        CHECK(id == "webstream" && why.empty() && ram_clean() && !fs::exists(fs::path(root) / ".installing"));
        check_python_in(folder);
        const auto installed = schwung::installed_in(root);
        CHECK(installed.size() == 1 && installed[0].id == "webstream" && !installed[0].lacks_python);
        // Its settings (settings-schema.json's password items, a link only to an https page): typed on the page, kept in
        // its secrets/ folder, never shown; a text item not offered.
        CHECK(installed.size() == 1 && installed[0].settings.size() == 2);
        if (installed.size() == 1 && installed[0].settings.size() == 2) {
            const auto& token = installed[0].settings[0];
            const auto& key = installed[0].settings[1];
            CHECK(token.key == "discogs_token" && token.label == "Discogs Token" && token.help == "Optional. Raises the rate limit."
                  && token.url == "https://www.discogs.com/settings/developers" && !token.set);
            CHECK(key.key == "freesound_api_key" && key.url.empty() && !key.set);
        }
        const auto secret = folder / "secrets/discogs_token.txt";
        CHECK(schwung::set_secret(folder.string(), "discogs_token", "  abc123  ", why) && read(secret) == "abc123\n");
        CHECK((fs::status(secret).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
        CHECK(schwung::settings_of(folder.string()).at(0).set && !schwung::settings_of(folder.string()).at(1).set);
        CHECK(!schwung::set_secret(folder.string(), "region", "eu", why) && !fs::exists(folder / "secrets/region.txt"));
        CHECK_SAYS(why, "the module asks for no setting called 'region'");
        CHECK(!schwung::set_secret(folder.string(), "../module", "x", why) && !schwung::set_secret(folder.string(), "", "x", why));
        CHECK(!schwung::set_secret(folder.string(), "discogs_token", "abc\ndef", why) && read(secret) == "abc123\n");
        CHECK(!schwung::set_secret(folder.string(), "discogs_token", std::string(1025, 'a'), why) && read(secret) == "abc123\n");
        // Updated: the new one with its own; nothing of the old Python carried beside it; what was typed kept.
        CHECK(schwung::install_archive(archive("webstream-2.tar.gz"), root, "webstream", "0.6.0", id, why, nullptr, adder(nullptr)));
        CHECK(read(folder / "dsp.so") == "dsp 2" && version_of(folder) == "0.6.0" && ram_clean());
        check_python_in(folder);
        CHECK(read(secret) == "abc123\n");
        CHECK(schwung::set_secret(folder.string(), "discogs_token", "", why) && !fs::exists(secret)
              && !schwung::settings_of(folder.string()).at(0).set);
        CHECK(schwung::set_secret(folder.string(), "discogs_token", "", why)); // cleared again: nothing to do
        // Without it (installed by an earlier Melodee): as it was, said so. (An install over one with its Python would
        // carry it into the new version, as every file the new one does not ship is carried.)
        CHECK(schwung::remove_module(root, "webstream", why));
        CHECK(schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why));
        CHECK(!schwung::has_python(folder.string()) && !fs::exists(folder / "bin/python3") && !fs::exists(folder / "lib"));
        const auto bare = schwung::installed_in(root);
        CHECK(bare.size() == 1 && bare[0].lacks_python);
        // Removed: its Python with it.
        CHECK(schwung::remove_module(root, "webstream", why) && !fs::exists(folder) && schwung::installed_in(root).empty());
        fs::remove_all(work + "/python-install");
    }
    // Its Python could not be prepared: refused, saying why; nothing of it anywhere.
    {
        const std::string root = work + "/python-fails/modules";
        std::string id;
        setenv("MELODEE_TEST_PYTHON_FAIL", "1", 1);
        CHECK(!schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why, nullptr, adder(nullptr)));
        unsetenv("MELODEE_TEST_PYTHON_FAIL");
        CHECK_SAYS(why, "its Python could not be prepared: SyntaxError: what it was given");
        CHECK(schwung::installed_in(root).empty() && !fs::exists(fs::path(root) / ".installing/unpack") && ram_clean());
        fs::remove_all(work + "/python-fails");
    }
    // Too little memory (MemAvailable, mpc_device.h meminfo_file: the tests' here) for it to be prepared in RAM while
    // Melodee keeps memory_reserve free, as for a module's copy: refused before anything is unpacked, saying so.
    {
        const std::string root = work + "/python-memory/modules";
        const fs::path meminfo = fs::path(work) / "meminfo";
        std::string id;
        setenv("MELODEE_SCHWUNG_MEMINFO", meminfo.c_str(), 1);
        std::ofstream(meminfo) << "MemTotal:        3887372 kB\nMemAvailable:     358400 kB\n"; // 350 MB
        CHECK(!schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why, nullptr, adder(nullptr)));
        CHECK_SAYS(why, "not enough memory to prepare its Python");
        CHECK(schwung::installed_in(root).empty() && ram_clean());
        std::ofstream(meminfo) << "MemTotal:        3887372 kB\nMemAvailable:    1258291 kB\n"; // 1.2 GB
        CHECK(schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why, nullptr, adder(nullptr)));
        unsetenv("MELODEE_SCHWUNG_MEMINFO");
        fs::remove(meminfo);
        fs::remove_all(work + "/python-memory");
    }
    // A yt-dlp that says it holds more than Melodee takes (64 MB in all; 0.5.1's is 11): refused before any of it is
    // read, saying so: one file too large, or many that are together.
    for (const char* name : {"webstream-big.tar.gz", "webstream-wide.tar.gz"}) {
        const std::string root = work + "/python-big/modules";
        std::string id;
        CHECK(!schwung::install_archive(archive(name), root, "webstream", "0.5.1", id, why, nullptr, adder(nullptr)));
        CHECK_SAYS(why, "the module's yt-dlp is larger than Melodee takes");
        CHECK(schwung::installed_in(root).empty() && ram_clean());
        fs::remove_all(work + "/python-big");
    }
    // Stopped while it precompiles (the card going): its program ended at once, the RAM given back, the unpacked
    // folder left for the next arrival, which clears it. Meanwhile its program is limited: address space and file size.
    {
        const std::string root = work + "/python-stop/modules";
        std::string id;
        std::atomic<bool> stop {false};
        setenv("MELODEE_TEST_PYTHON_SLOW", "20", 1);
        std::string limits;
        std::thread stopper([&] {
            wait_until([&] { return fs::exists(fs::path(ram)) && !fs::is_empty(fs::path(ram)); }, 10);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            limits = child_limits("python3.13");
            stop = true;
        });
        const auto start = std::chrono::steady_clock::now();
        const bool done = schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why, &stop, adder(&stop));
        stopper.join();
        unsetenv("MELODEE_TEST_PYTHON_SLOW");
        CHECK(!done && why == "stopped" && seconds_since(start) < 5 && ram_clean());
        CHECK(fs::exists(fs::path(root) / ".installing/unpack") && schwung::installed_in(root).empty());
        CHECK(std::regex_search(limits, std::regex("Max file size +134217728 +134217728 +bytes"))
              && std::regex_search(limits, std::regex("Max address space +536870912 +536870912 +bytes")));
        if (limits.find("536870912") == std::string::npos) std::cerr << "its limits:\n" << limits << "\n";
        schwung::finish_interrupted(root);
        CHECK(!fs::exists(fs::path(root) / ".installing") && schwung::installed_in(root).empty());
        fs::remove_all(work + "/python-stop");
    }
    // Cut once it is added, before it is marked: nothing of the new one at the next arrival (the old one as it was).
    for (const bool first : {true, false}) {
        const std::string root = work + "/python-cut/modules";
        const fs::path folder = fs::path(root) / "sound_generators/webstream";
        std::string id;
        if (!first) CHECK(schwung::install_archive(archive("webstream-1.tar.gz"), root, "webstream", "0.5.1", id, why));
        const pid_t child = fork();
        if (child == 0) {
            setenv("MELODEE_SCHWUNG_CUT", "added", 1);
            _exit(schwung::install_archive(archive("webstream-2.tar.gz"), root, "webstream", "0.6.0", id, why, nullptr, adder(nullptr)) ? 0 : 1);
        }
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 75);
        schwung::finish_interrupted(root);
        CHECK(!fs::exists(fs::path(root) / ".installing") && schwung::installed_in(root).size() == (first ? 0u : 1u));
        if (!first) CHECK(read(folder / "dsp.so") == "dsp 1" && !fs::exists(folder / "bin/python3"));
        fs::remove_all(work + "/python-cut");
        fs::remove_all(ram); // what the cut child left in RAM (a restart empties /run)
    }
}

void test_python_manager() {
    get(plain_site + "/clear");
    control("python=good");
    control("webstream=1");
    const fs::path card = fresh_card("python-card"), root = card / "Melodee/Schwung/modules";
    const fs::path cache = card / "Melodee/Schwung/manager-cache", folder = root / "sound_generators/webstream";
    auto sources = sources_at(plain_site);
    sources.python = stand_in_python();
    const auto module_size = int64_t(fs::file_size(archive("webstream-1.tar.gz"))), python_size = int64_t(sources.python.size);
    std::atomic<bool> python_room_short {false};
    auto limits = python_limits();
    limits.room = [&](int file) -> uint64_t {
        char link[64], path[PATH_MAX];
        std::snprintf(link, sizeof link, "/proc/self/fd/%d", file);
        const auto length = ::readlink(link, path, sizeof path - 1);
        const std::string name(path, length > 0 ? size_t(length) : 0);
        if (python_room_short && name.find("python.tar.gz") != std::string::npos) return 1 << 20;
        return 8ull << 30;
    };
    schwung::Manager manager(sources, limits);
    ViewLog view;
    const fs::path away = fs::path(work) / "python-card-away";
    fs::remove_all(away);
    view.attach(manager, {card, away});
    manager.start();
    CHECK(manager.running());
    if (!manager.running()) return;
    manager.set_card(card.string());
    CHECK(manager.refresh());
    CHECK(wait_until([&] { return !module_in(state_of(manager), "webstream").isVoid() && state_of(manager)["job"].isVoid(); }));
    // On the page: it installs here, with what comes with it.
    auto module = module_in(state_of(manager), "webstream");
    CHECK(text(module["support"]) == "yes" && text(module["why_not"]).empty() && text(module["again"]).empty());
    CHECK(juce::int64(module["python"]["fetch"]) == python_size && juce::int64(module["python"]["card"]) == int64_t(schwung::python_on_card));
    CHECK(module_in(state_of(manager), "fake")["python"].isVoid());

    // Installed: one job, the module then its Python, one progress for both; nothing else fetched; the cache emptied.
    get(plain_site + "/clear");
    control("python=slow");
    CHECK(manager.install("webstream"));
    CHECK(wait_until([&] { const auto job = state_of(manager)["job"]; return text(job["step"]) == "download" && juce::int64(job["done"]) > module_size + (64 << 10); }));
    auto job = state_of(manager)["job"];
    CHECK(text(job["do"]) == "install" && text(job["id"]) == "webstream" && juce::int64(job["total"]) == module_size + python_size);
    auto last = last_of(manager, "install", "webstream");
    CHECK(bool(last["ok"]) && text(last["why"]).empty());
    check_python_in(folder);
    CHECK(!fs::exists(cache / "download.tar.gz") && !fs::exists(cache / "python.tar.gz") && !fs::exists(root / ".installing") && ram_clean());
    const auto log = server_log();
    const int at_module = logged_at(log, "plain /files/webstream-1.tar.gz");
    const int at_python = logged_at(log, "plain /github/astral-sh/python-build-standalone/releases/download/20261215/"
                                         "cpython-3.13.18%2B20261215-aarch64-unknown-linux-gnu-install_only_stripped.tar.gz");
    CHECK(at_module >= 0 && at_python > at_module && logged_at(log, "secure /slow/python.tar.gz", at_python) > at_python);
    for (const auto& line : log)
        CHECK(line.find("webstream") != std::string::npos || line.find("python") != std::string::npos || line.find("release.json") != std::string::npos);
    module = module_in(state_of(manager), "webstream");
    CHECK(bool(module["installed"]) && text(module["again"]).empty());

    // Its settings on the page: what it asks for, whether one is kept, never what; typed, saved in its secrets/.
    const auto setting_of = [&](const char* key) {
        const auto settings = module_in(state_of(manager), "webstream")["settings"]; // held while it is looked through
        if (auto* each = settings.getArray())
            for (const auto& item : *each)
                if (text(item["key"]) == key) return item;
        return juce::var();
    };
    CHECK(module["settings"].size() == 2 && text(setting_of("discogs_token")["label"]) == "Discogs Token"
          && text(setting_of("discogs_token")["url"]) == "https://www.discogs.com/settings/developers"
          && !bool(setting_of("discogs_token")["set"]) && module_in(state_of(manager), "fake")["settings"].size() == 0);
    CHECK(manager.set_setting("webstream", "discogs_token", " secret-token-1 "));
    last = last_of(manager, "setting", "webstream");
    CHECK(bool(last["ok"]) && text(last["why"]) == "Discogs Token saved" && read(folder / "secrets/discogs_token.txt") == "secret-token-1\n");
    CHECK(bool(setting_of("discogs_token")["set"]) && !bool(setting_of("freesound_api_key")["set"]));
    CHECK(manager.state_json().find("secret-token-1") == std::string::npos);
    CHECK(manager.set_setting("webstream", "region", "eu"));
    last = last_of(manager, "setting", "webstream");
    CHECK(!bool(last["ok"]));
    CHECK_SAYS(text(last["why"]), "asks for no setting called 'region'");
    CHECK(manager.set_setting("fake", "discogs_token", "x"));
    last = last_of(manager, "setting", "fake");
    CHECK(!bool(last["ok"]) && !fs::exists(root / "sound_generators/fake/secrets"));
    CHECK(!manager.set_setting("../x", "discogs_token", "x"));

    // Updated: its new version, a Python with it.
    control("python=good");
    control("webstream=2");
    CHECK(manager.install("webstream"));
    last = last_of(manager, "install", "webstream");
    CHECK(bool(last["ok"]) && read(folder / "dsp.so") == "dsp 2");
    check_python_in(folder);
    CHECK(read(folder / "secrets/discogs_token.txt") == "secret-token-1\n" && bool(setting_of("discogs_token")["set"]));
    CHECK(manager.set_setting("webstream", "discogs_token", ""));
    last = last_of(manager, "setting", "webstream");
    CHECK(bool(last["ok"]) && text(last["why"]) == "Discogs Token cleared" && !fs::exists(folder / "secrets/discogs_token.txt")
          && !bool(setting_of("discogs_token")["set"]));

    // A wrong sum, a cut download, too little room: refused, saying so; the installed one as it was, nothing left.
    for (const char* kind : {"other", "cut", "room"}) {
        control(std::string("python=") + (std::string(kind) == "room" ? "good" : kind));
        python_room_short = std::string(kind) == "room";
        CHECK(manager.install("webstream"));
        last = last_of(manager, "install", "webstream");
        python_room_short = false;
        CHECK(!bool(last["ok"]));
        CHECK_SAYS(text(last["why"]), std::string(kind) == "other" ? "its Python's download is not the release Melodee knows"
                                      : std::string(kind) == "cut" ? "its Python: its download failed" : "its Python: not enough room on the card");
        CHECK(read(folder / "dsp.so") == "dsp 2" && schwung::has_python(folder.string()));
        CHECK(!fs::exists(cache / "download.tar.gz") && !fs::exists(cache / "python.tar.gz") && !fs::exists(root / ".installing") && ram_clean());
    }
    control("python=good");

    // Removed: its Python with it.
    CHECK(manager.remove("webstream"));
    last = last_of(manager, "remove", "webstream");
    CHECK(bool(last["ok"]) && !fs::exists(folder));

    // From a file: its Python fetched as it installs.
    const fs::path sent = fs::path(work) / "webstream-sent.tar.gz";
    fs::copy_file(archive("webstream-1.tar.gz"), sent, fs::copy_options::overwrite_existing);
    CHECK(manager.install_file(sent.string()));
    CHECK(wait_until([&] { const auto s = state_of(manager); return s["job"].isVoid() && text(s["last"]["do"]) == "install_file"; }));
    last = state_of(manager)["last"];
    CHECK(bool(last["ok"]) && text(last["id"]) == "webstream" && read(folder / "dsp.so") == "dsp 1");
    check_python_in(folder);
    CHECK(!fs::exists(sent) && !fs::exists(cache / "python.tar.gz") && ram_clean());

    // One without its Python (an earlier Melodee's): the page offers to install it again, saying why; then it has it.
    std::string id, why;
    CHECK(schwung::remove_module(root.string(), "webstream", why));
    CHECK(schwung::install_archive(archive("webstream-1.tar.gz"), root.string(), "webstream", "0.5.1", id, why));
    CHECK(manager.refresh());
    CHECK(wait_until([&] { return !text(module_in(state_of(manager), "webstream")["again"]).empty(); }));
    CHECK_SAYS(text(module_in(state_of(manager), "webstream")["again"]), "Its Python is not on the card");
    control("webstream=1");
    CHECK(manager.install("webstream"));
    last = last_of(manager, "install", "webstream");
    CHECK(bool(last["ok"]));
    check_python_in(folder);
    CHECK(manager.refresh());
    CHECK(wait_until([&] { return state_of(manager)["job"].isVoid() && text(module_in(state_of(manager), "webstream")["again"]).empty(); }));

    // The card pulled while its Python comes, then while it is precompiled: nothing of the new one written where the
    // card was, the one installed as it was when the card is back, nothing left in the cache or in RAM.
    for (const bool compiling : {false, true}) {
        control(compiling ? "python=good" : "python=slow");
        control("webstream=2");
        if (compiling) setenv("MELODEE_TEST_PYTHON_SLOW", "20", 1);
        CHECK(manager.install("webstream"));
        if (compiling) CHECK(wait_until([&] { return fs::exists(work + "/ram") && !fs::is_empty(work + "/ram"); }, 20));
        else CHECK(wait_until([&] { const auto j = state_of(manager)["job"]; return text(j["step"]) == "download" && juce::int64(j["done"]) > juce::int64(fs::file_size(archive("webstream-2.tar.gz"))) + (64 << 10); }));
        fs::rename(card, away);
        fs::create_directory(card);
        manager.set_card("");
        CHECK(wait_until([&] { return !manager.busy_with_card(); }, 5));
        unsetenv("MELODEE_TEST_PYTHON_SLOW");
        last = last_of(manager, "install", "webstream");
        CHECK(!bool(last["ok"]));
        CHECK_SAYS(text(last["why"]), "card");
        CHECK(fs::is_empty(card) && ram_clean());
        fs::remove(card);
        fs::rename(away, card);
        manager.set_card(card.string());
        CHECK(wait_until([&] { return !text(state_of(manager)["card"]).empty() && !manager.busy_with_card(); }));
        CHECK(!fs::exists(root / ".installing") && !fs::exists(cache / "python.tar.gz") && !fs::exists(cache / "download.tar.gz"));
        CHECK(read(folder / "dsp.so") == "dsp 1");
        check_python_in(folder);
    }
    manager.stop();
    control("python=good");
    control("webstream=1");
    fs::remove_all(card);
}

// The real Python release added to a real module archive (tools: not run by the tests): how long, and what is left on
// the card. Its python3 and yt-dlp are run as the module runs them.
static int measure_python(const std::string& release, const std::string& module, const std::string& at) {
    const std::string root = at + "/modules", ram = at + "/ram";
    fs::create_directories(root);
    fs::create_directories(ram);
    int fd = ::open(release.c_str(), O_RDONLY | O_CLOEXEC);
    std::string id, why;
    const auto summed = std::chrono::steady_clock::now();
    const std::string sum = schwung::sha256_of(fd, why);
    ::close(fd);
    std::cout << "sha256 " << sum << (sum == schwung::python_release().sha256 ? " (the pinned one)" : " (NOT the pinned one)") << " in "
              << std::chrono::duration<double>(std::chrono::steady_clock::now() - summed).count() << " s\n";
    double added = 0;
    const auto add = [&](const std::string&, const std::string& folder, std::string& reason) {
        const auto began = std::chrono::steady_clock::now();
        const bool ok = schwung::add_python(release, schwung::python_release(), folder, ram, nullptr, reason);
        added = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        rusage used {};
        ::getrusage(RUSAGE_CHILDREN, &used);
        std::cout << "its program at its largest: " << used.ru_maxrss << " kB resident\n";
        return ok;
    };
    const auto began = std::chrono::steady_clock::now();
    const bool ok = schwung::install_archive(module, root, "", "", id, why, nullptr, add);
    std::cout << "install " << (ok ? "ok" : "failed: " + why) << " in "
              << std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() << " s, of it the Python " << added
              << " s\n";
    if (!ok) return 1;
    const fs::path folder = fs::path(root) / "sound_generators" / id;
    uintmax_t files = 0, bytes = 0, python = 0, python_files = 0;
    std::error_code e;
    for (fs::recursive_directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
        if (!it->is_regular_file()) continue;
        const auto size = it->file_size();
        const std::string name = fs::relative(it->path(), folder).string();
        ++files, bytes += size;
        if (name == "bin/python3" || name == "bin/yt-dlp" || name.rfind("lib/", 0) == 0) {
            ++python_files, python += size;
            if (name.rfind("lib/python3.13/lib-dynload/", 0) != 0) std::cout << "  " << name << " " << size << "\n";
        }
    }
    uintmax_t so = 0, so_bytes = 0;
    for (fs::directory_iterator it(folder / "lib/python3.13/lib-dynload", e), end; !e && it != end; it.increment(e))
        ++so, so_bytes += it->file_size();
    std::cout << "  lib/python3.13/lib-dynload: " << so << " files, " << so_bytes << " bytes\n"
              << "the module: " << files << " files, " << bytes << " bytes; its Python (with yt-dlp): " << python_files << " files, "
              << python << " bytes\n"
              << "left in RAM: " << (fs::is_empty(ram, e) ? "nothing" : "SOMETHING") << "\n";
    for (const std::string& line : {"\"" + (folder / "bin/python3").string() + "\" -c 'import sys, ssl, json, http.client, sqlite3, "
                                    "subprocess; print(sys.version.split()[0], sys.prefix, ssl.OPENSSL_VERSION)'",
                                    "\"" + (folder / "bin/yt-dlp").string() + "\" --version"}) {
        const auto ran = std::chrono::steady_clock::now();
        int code = 0;
        std::cout << "run: " << run_out(line, code) << " (exit " << code << ", " << std::chrono::duration<double>(std::chrono::steady_clock::now() - ran).count()
                  << " s)\n";
    }
    return 0;
}

int main(int argc, char** argv) {
    if ((argc == 3 || argc == 4) && std::string(argv[1]) == "--fetch") {
        const std::atomic<bool> never {false};
        if (argc == 4) {
            const bool taken = melodee::net::use_name_servers(argv[3]);
            std::cout << "names " << (taken ? "taken" : "refused") << ": " << melodee::net::name_servers() << "\n";
        }
        const auto result = melodee::net::fetch(argv[2], 10, 1 << 20, [](const char*, size_t) { return true; }, never);
        std::cout << (result.error == melodee::net::FetchError::None ? "ok" : melodee::net::error_name(result.error)) << ": "
                  << result.why << "\n";
        return 0;
    }
    if (argc == 5 && std::string(argv[1]) == "--measure-python") return measure_python(argv[2], argv[3], argv[4]);
    if (argc != 4) {
        std::cerr << "usage: manager_tests CATALOG ARCHIVES WORK | --fetch URL [SERVERS] | --measure-python RELEASE MODULE WORK\n";
        return 2;
    }
    catalog_folder = argv[1];
    archives = argv[2];
    work = fs::absolute(argv[3]).string();
    test_catalog_fixtures();
    test_support();
    test_versions();
    test_release();
    test_order();
    test_unpack();
    test_install();
    test_cuts();
    test_ids_and_links();
    test_doubt();
    test_torn();
    test_strays();
    test_cut_removing();
    test_catalog_limits();
    test_python();
    const char* plain = std::getenv("MELODEE_TEST_PLAIN");
    const char* secure = std::getenv("MELODEE_TEST_SECURE");
    const char* wrong = std::getenv("MELODEE_TEST_WRONG");
    const char* dead = std::getenv("MELODEE_TEST_DEAD");
    const char* handshake = std::getenv("MELODEE_TEST_HANDSHAKE");
    if (plain && secure && wrong && dead && handshake) {
        plain_site = plain;
        secure_site = secure;
        wrong_site = wrong;
        dead_site = dead;
        handshake_site = handshake;
        test_fetch();
        test_catalog_fetched();
        test_close_once();
        test_manager_jobs();
        test_card_comes_and_goes();
        test_limits_and_room();
        test_python_manager();
    } else {
        std::cout << "schwung-manager: no stand-in server given: fetching and the manager not checked\n";
    }
    std::cout << "schwung-manager: " << checks - failures << " of " << checks << " checks passed\n";
    return failures ? 1 : 0;
}
