// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Schwung's catalog, versions and installing (melodee/schwung/catalog.h, archive.h, installer.h), run by
// tests/test_schwung_manager.py:
//
//   manager_tests CATALOG ARCHIVES WORK
//
// CATALOG holds module-catalog.json and release-metadata.json (Schwung's, cut to eleven modules), ARCHIVES the module
// archives the test made (good and hostile), WORK an empty folder to unpack and install in: a folder, or an exFAT card.
// Update rules are checked against each case of Schwung Manager's own tests for them (schwung-manager/
// module_channel_test.go, module_deps_test.go at v1.10.0).
#include "melodee/schwung/archive.h"
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/installer.h"
#include "melodee/schwung/module_host.h"
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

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
        {"unpacked", false}, {"kept", false}, {"versioned", false}, {"aside", false},
        {"placed", true}, {"carrying", true}, {"carried", true},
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
    for (const auto& [step, new_one] : std::vector<std::pair<const char*, bool>> {{"aside", false}, {"placed", true}}) {
        const std::string root = work + "/cut-then/finish-" + step + "/modules";
        cut_at(root, step, "finishing");
        schwung::finish_interrupted(root);
        const fs::path fake = fs::path(root) / "sound_generators/fake";
        CHECK(schwung::installed_in(root).size() == 1 && user_files_kept(fake) && !fs::exists(fs::path(root) / ".installing"));
        CHECK(read(fake / "dsp.so") == (new_one ? "dsp two" : "dsp one") && !fs::exists(fake / ".melodee-new"));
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

    // The live folder proven the new one, but the old one's x is a file where the new one has a folder: what can be
    // carried is, the rest kept, nothing lost.
    fresh("2.0.0");
    write(fake / "x/user.txt", "user data");
    write(fake / ".melodee-new", "token");
    write(installing / "aside/sound_generators/fake/x", "a file named x");
    write(installing / "aside/sound_generators/fake/roms2/r.bin", "rom two");
    schwung::finish_interrupted(root.string());
    CHECK(read(fake / "x/user.txt") == "user data" && read(fake / "roms2/r.bin") == "rom two" && holds(installing, "a file named x"));
    held();

    // The old version set aside and still in place under its own kind, a new version proven in another kind: the one
    // in place may be the aside under a second name, so neither is removed.
    fresh("1.0.0");
    copy_to(installing / "aside/audio_fx/fake");
    copy_to(root / "audio_fx/fake");
    write(fake / ".melodee-new", "token");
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

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: manager_tests CATALOG ARCHIVES WORK\n";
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
    test_catalog_limits();
    std::cout << "schwung-manager: " << checks - failures << " of " << checks << " checks passed\n";
    return failures ? 1 : 0;
}
