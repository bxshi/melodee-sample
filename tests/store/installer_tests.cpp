// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Plug-in folders installed, updated and removed on the card (melodee/store/plugin_installer.h), run by
// tests/test_store.py:
//
//   installer_tests ZIPS WORK
//
// ZIPS holds the zips the test made (test_store.py installer_zips()); WORK is an empty folder for the cards.
#include "melodee/plugin/plugin_folders.h"
#include "melodee/schwung/sha256.h"
#include "melodee/store/plugin_installer.h"
#include <sys/wait.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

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

std::string zips, work;
const std::atomic<bool> go {false};

bool wait_for(const std::function<bool()>& what) {
    for (int n = 0; n < 20000 && !what(); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return what();
}
std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
// Everything below `folder`: each file's path with what it holds, each folder's with a '/' after it.
using Tree = std::map<std::string, std::string>;
Tree tree(const fs::path& folder) {
    Tree out;
    if (!fs::exists(folder)) return out;
    for (const auto& e : fs::recursive_directory_iterator(folder)) {
        const auto name = e.path().lexically_relative(folder).generic_string();
        if (e.is_directory()) out[name + "/"];
        else out[name] = read(e.path());
    }
    return out;
}

// The same without the records, each checked to be there by what names its folder: `recorded`, below the folder.
Tree but_record(Tree all, const std::string& recorded) {
    CHECK(all.erase(recorded + "/.melodee-files") == 1);
    return all;
}

// A card, its Melodee folder there as Melodee's own files make it.
struct Card {
    fs::path top, plugins, screens, hidden;
    explicit Card(const std::string& name) : top(fs::path(work) / name) {
        at = name;
        fs::remove_all(top);
        fs::create_directories(top / "Melodee");
        plugins = top / "Melodee/Plugins";
        screens = top / "Melodee/Plugin Screens";
        hidden = plugins / ".melodee-store";
    }
    ~Card() { fs::remove_all(top); }
    std::string path() const { return top.string(); }
};

// The list's entry for version "one" or "two" of the plug-in Good, in `folder` ("Good" or "Group/Good").
store::Entry entry(const std::string& version, const std::string& folder = "Good") {
    store::Entry e;
    e.id = "good";
    e.name = "Good";
    e.url = "https://github.com/x/y/releases/download/v1/Good.zip";
    e.folder = folder;
    e.card = 100;
    e.keep = {"Modules", "SysEx"};
    const std::string library = "library " + version;
    e.library.path = folder + "/lib/good.so";
    e.library.size = library.size();
    e.library.sha256 = schwung::sha256_hex(library.data(), library.size());
    return e;
}
store::Entry with_panel(store::Entry e) {
    e.panel = "Good Panel";
    return e;
}
std::string zip(const std::string& name) { return zips + "/" + name + ".zip"; }

bool install(const Card& card, const store::Entry& e, const std::string& name, std::string& why, const std::string& panels = {}) {
    return store::install_plugin(card.path(), e, zip(name), panels.empty() ? panels : zip(panels), go, why);
}
bool is_version(const fs::path& folder, const std::string& version) {
    const std::string other = version == "one" ? "two" : "one";
    return read(folder / "lib/good.so") == "library " + version && read(folder / "plugin.json") == version
        && fs::exists(folder / ("only-" + version + ".txt")) && !fs::exists(folder / ("only-" + other + ".txt"));
}
void add_user_files(const fs::path& folder) {
    write(folder / "Modules/mine.mmod", "my module");
    write(folder / "Modules/deep/er.mmod", "my deep module");
    write(folder / "SysEx/mine.syx", "my sysex");
    write(folder / "Presets/mine.preset", "my preset"); // in none of the kept folders
    write(folder / "lib/mine.so", "my library");
}
bool user_files_kept(const fs::path& folder) {
    return read(folder / "Modules/mine.mmod") == "my module" && read(folder / "Modules/deep/er.mmod") == "my deep module"
        && read(folder / "SysEx/mine.syx") == "my sysex" && read(folder / "Presets/mine.preset") == "my preset"
        && read(folder / "lib/mine.so") == "my library";
}
// Nothing of the installer's left anywhere on the card.
bool clean(const Card& card) {
    for (const auto& [name, text] : tree(card.top))
        if (name.find(".melodee") != std::string::npos && fs::path(name).filename() != ".melodee-files") {
            std::cout << "left on the card: " << name << std::endl;
            return false;
        }
    return true;
}
// `what` in a process of its own that ends at `step`; true where it was cut there.
bool cut(const std::string& step, const std::function<void()>& what) {
    const pid_t child = fork();
    if (child == 0) {
        setenv("MELODEE_STORE_CUT", step.c_str(), 1);
        what();
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 75;
}

void test_install() {
    Card card("install");
    std::string why = "old words";
    CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Absent);
    CHECK(install(card, entry("one"), "one", why));
    CHECK(why.empty());
    // What the zip holds, without what a Mac added to it.
    Tree whole {{"Good/", ""}, {"Good/Modules/", ""}, {"Good/Modules/factory.mmod", "factory one"}, {"Good/SysEx/", ""}, {"Good/lib/", ""},
                      {"Good/lib/good.so", "library one"}, {"Good/only-one.txt", "one"}, {"Good/plugin.json", "one"}};
    const auto record = read(card.plugins / "Good/.melodee-files");
    CHECK_SAYS(record, "\ngood\nlib/good.so\n");
    CHECK(record.find("factory") == std::string::npos); // in a kept folder: the user's
    whole["Good/.melodee-files"] = record;
    CHECK(tree(card.plugins) == whole);
    auto found = store::placed(card.path(), entry("one"));
    CHECK(found.state == store::OnCard::Same && found.folder == (card.plugins / "Good").string() && found.recorded);
    found = store::placed(card.path(), entry("two"));
    CHECK(found.state == store::OnCard::Other && found.folder == (card.plugins / "Good").string());
    // The same size, other bytes.
    write(card.plugins / "Good/lib/good.so", "library 1ne");
    CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Other);

    // The sums kept: a library of the same size and time is not read again, one written since is.
    store::Sums sums;
    const auto library = card.plugins / "Good/lib/good.so";
    write(library, "library one");
    CHECK(store::placed(card.path(), entry("one"), &sums).state == store::OnCard::Same && sums.size() == 1);
    const auto time = fs::last_write_time(library);
    write(library, "library 1ne");
    fs::last_write_time(library, time);
    CHECK(store::placed(card.path(), entry("one"), &sums).state == store::OnCard::Same);
    CHECK(store::placed(card.path(), entry("two"), &sums).state == store::OnCard::Other);
    fs::last_write_time(library, time + std::chrono::seconds(2));
    CHECK(store::placed(card.path(), entry("one"), &sums).state == store::OnCard::Other && sums.size() == 1);

    Card flat("a zip with no folder of its own"); // named for the release's zip, not for the file it was fetched into
    CHECK(install(flat, entry("one"), "flat", why));
    CHECK(read(flat.plugins / "Good/lib/good.so") == "library one");

    Card grouped("a group folder");
    CHECK(install(grouped, entry("one", "Group/Good"), "one", why));
    CHECK(is_version(grouped.plugins / "Group/Good", "one") && clean(grouped));
    CHECK(store::placed(grouped.path(), entry("one", "Group/Good")).folder == (grouped.plugins / "Group/Good").string());
}

void test_single_file() {
    Card card("a release of one file");
    const std::string library = "library one";
    store::Entry e;
    e.id = "solo";
    e.name = "Solo";
    e.url = "https://github.com/x/y/releases/download/v1/Solo.clap";
    e.folder = "Vendor - CLAP - Solo";
    e.library.path = e.folder + "/Solo.clap";
    e.size = e.library.size = library.size();
    e.sha256 = e.library.sha256 = schwung::sha256_hex(library.data(), library.size());
    CHECK(store::single_file(e) && !store::single_file(entry("one")));
    const auto download = fs::path(work) / "download.zip"; // as the store names what it fetched, whatever it is
    write(download, library);
    std::string why;
    CHECK(store::install_plugin(card.path(), e, download.string(), {}, go, why));
    CHECK(why.empty());
    CHECK(read(card.plugins / e.library.path) == library && clean(card));
    CHECK(store::placed(card.path(), e).state == store::OnCard::Same);
    fs::remove(download);
}

void test_update() {
    Card card("update");
    std::string why;
    CHECK(install(card, entry("one"), "one", why));
    add_user_files(card.plugins / "Good");
    write(card.plugins / "Good/Modules/factory.mmod", "factory, changed by the user");
    CHECK(install(card, entry("two"), "two", why));
    CHECK(why.empty() && is_version(card.plugins / "Good", "two") && user_files_kept(card.plugins / "Good") && clean(card));
    // As the user has them: not what the new version ships there.
    CHECK(read(card.plugins / "Good/Modules/factory.mmod") == "factory, changed by the user");
    CHECK(store::placed(card.path(), entry("two")).state == store::OnCard::Same);
    CHECK(install(card, entry("two"), "two", why)); // again, the same version
    CHECK(is_version(card.plugins / "Good", "two") && user_files_kept(card.plugins / "Good") && clean(card));
}

void test_copied_by_hand() {
    Card card("copied by hand");
    std::string why;
    CHECK(install(card, entry("one"), "one", why)); // directly in Plugins, as by hand
    const auto here = (card.plugins / "Good").string();
    CHECK(store::placed(card.path(), entry("one", "Group/Good")).state == store::OnCard::Same);
    const auto found = store::placed(card.path(), entry("two", "Group/Good"));
    CHECK(found.state == store::OnCard::Other && found.folder == here);
    CHECK(install(card, entry("two", "Group/Good"), "two", why));
    CHECK(is_version(here, "two") && !fs::exists(card.plugins / "Group") && clean(card));
    // Only a Mac's own files, or a folder with no library: not a plug-in.
    Card bare("no library there");
    write(bare.plugins / "Good/lib/._good.so", "a Mac's");
    write(bare.plugins / "Good/Modules/mine.mmod", "my module");
    CHECK(store::placed(bare.path(), entry("one")).state == store::OnCard::Absent);
    // The list's folder first, then the one directly in Plugins.
    write(bare.plugins / "Group/Good/any/Other.CLAP", "x"); // a library, not at this one's place
    CHECK(store::placed(bare.path(), entry("one", "Group/Good")).state == store::OnCard::Absent);
    write(bare.plugins / "Group/Good/lib/good.so", "x");
    write(bare.plugins / "Good/lib/good.so", "library one");
    CHECK(store::placed(bare.path(), entry("one", "Group/Good")).folder == (bare.plugins / "Group/Good").string());
    CHECK(store::placed(bare.path(), entry("one", "Group/Good")).state == store::OnCard::Other);
}

void test_panel() {
    Card card("panel");
    std::string why;
    const auto good = with_panel(entry("one", "Group/Good"));
    CHECK(install(card, good, "one", why, "panels-one"));
    CHECK(why.empty() && read(card.screens / "Good Panel/screen.json") == "panel one" && !fs::exists(card.screens / "Other Panel"));
    write(card.screens / "Mine/screen.json", "mine");
    CHECK(install(card, with_panel(entry("two", "Group/Good")), "two", why, "panels-two"));
    CHECK(why.empty() && read(card.screens / "Good Panel/screen.json") == "panel two" && !fs::exists(card.screens / "Good Panel/one.txt"));
    CHECK(clean(card));
    // A panels' zip with nothing for it, or that is not a zip: the plug-in is in, its older panel as it was.
    for (const char* panels : {"one", "garbage", "panel-dotdot"}) {
        CHECK(install(card, good, "one", why, panels));
        CHECK_SAYS(why, "panel");
        CHECK(is_version(card.plugins / "Group/Good", "one") && read(card.screens / "Good Panel/screen.json") == "panel two" && clean(card));
    }
    {
        Card odd("a file where the panel goes");
        write(odd.screens / "Good Panel", "mine");
        CHECK(install(odd, good, "one", why, "panels-one"));
        CHECK_SAYS(why, "not a folder");
        CHECK(read(odd.screens / "Good Panel") == "mine" && clean(odd));
    }
    CHECK(install(card, good, "one", why)); // none given: none said
    CHECK(why.empty() && read(card.screens / "Good Panel/screen.json") == "panel two");
    // The removal takes the panel and the empty group; what is the user's stays.
    fs::remove(card.plugins / "Group/Good/Modules/factory.mmod");
    CHECK(store::remove_plugin(card.path(), good, why));
    CHECK(why.empty() && tree(card.plugins).empty());
    CHECK((tree(card.screens) == Tree {{"Mine/", ""}, {"Mine/screen.json", "mine"}}));
    CHECK(!store::remove_plugin(card.path(), good, why));
    CHECK_SAYS(why, "not installed");
}

void test_remove_keeps() {
    Card card("remove keeps");
    std::string why;
    CHECK(install(card, entry("one"), "one", why));
    fs::remove(card.plugins / "Good/Modules/factory.mmod");
    write(card.plugins / "Good/SysEx/mine.syx", "my sysex");
    CHECK(store::remove_plugin(card.path(), entry("one"), why));
    CHECK((but_record(tree(card.plugins), "Good") == Tree {{"Good/", ""}, {"Good/SysEx/", ""}, {"Good/SysEx/mine.syx", "my sysex"}}));
    CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Absent);
    CHECK(!store::remove_plugin(card.path(), entry("one"), why));
    // A new install takes them over.
    CHECK(install(card, entry("two"), "two", why));
    CHECK(is_version(card.plugins / "Good", "two") && read(card.plugins / "Good/SysEx/mine.syx") == "my sysex" && clean(card));
    // What is the user's own and in no kept folder is not taken over, and not removed.
    Card mine("a folder of the user's");
    write(mine.plugins / "Good/notes.txt", "mine");
    const auto before = tree(mine.top);
    CHECK(!install(mine, entry("one"), "one", why));
    CHECK_SAYS(why, "notes.txt");
    CHECK(tree(mine.top) == before);
    // Others' libraries in a folder of its name: not this plug-in, neither replaced nor removed.
    Card vendors("a folder of other plug-ins");
    write(vendors.plugins / "Good/Vendor A/a.so", "a");
    write(vendors.plugins / "Good/Vendor B/b.clap", "b");
    write(vendors.plugins / "Good/notes.txt", "mine");
    const auto theirs = tree(vendors.top);
    CHECK(store::placed(vendors.path(), entry("one")).state == store::OnCard::Absent);
    CHECK(!store::remove_plugin(vendors.path(), entry("one"), why));
    CHECK(!install(vendors, entry("one"), "one", why));
    CHECK_SAYS(why, "Melodee/Plugins/Good");
    CHECK(tree(vendors.top) == theirs);
    // Another plug-in in the group: the group stays.
    Card group("a group with another in it");
    write(group.plugins / "Group/Else/else.so", "else");
    CHECK(install(group, entry("one", "Group/Good"), "one", why));
    fs::remove_all(group.plugins / "Group/Good/Modules");
    CHECK(store::remove_plugin(group.path(), entry("one", "Group/Good"), why));
    CHECK((tree(group.plugins) == Tree {{"Group/", ""}, {"Group/Else/", ""}, {"Group/Else/else.so", "else"}}));
}

// The user's files outside the kept folders, with the record an install writes and without it.
void test_user_files() {
    std::string why;
    const auto preset = [](const Card& card) { return card.plugins / "Good/Presets/mine.preset"; };
    auto none_kept = entry("one"), none_kept_two = entry("two");
    none_kept.keep.clear();
    none_kept_two.keep.clear();
    {
        Card card("presets through two updates");
        CHECK(install(card, none_kept, "one", why));
        write(preset(card), "my preset");
        write(card.plugins / "Good/only-two.txt", "the user's, until the new version ships one");
        CHECK(install(card, none_kept_two, "two", why) && why.empty());
        CHECK(is_version(card.plugins / "Good", "two") && read(preset(card)) == "my preset");
        CHECK(read(card.plugins / "Good/only-two.txt") == "two");
        CHECK(install(card, none_kept, "one", why) && why.empty()); // only-two.txt, recorded, goes
        CHECK(is_version(card.plugins / "Good", "one") && read(preset(card)) == "my preset" && clean(card));
        // Its removal leaves them where they are, and what is empty then goes.
        CHECK(store::remove_plugin(card.path(), none_kept, why) && why.empty());
        CHECK((but_record(tree(card.plugins), "Good") == Tree {{"Good/", ""}, {"Good/Presets/", ""}, {"Good/Presets/mine.preset", "my preset"}}));
        // No plug-in there, and the next install takes the folder over with what is in it.
        CHECK(store::placed(card.path(), none_kept).state == store::OnCard::Absent);
        CHECK(!store::remove_plugin(card.path(), none_kept, why));
        write(card.plugins / "Good/later.txt", "added since");
        CHECK(install(card, none_kept_two, "two", why) && why.empty());
        const auto found = store::placed(card.path(), none_kept_two);
        CHECK(found.state == store::OnCard::Same && found.recorded && is_version(card.plugins / "Good", "two"));
        CHECK(read(preset(card)) == "my preset" && read(card.plugins / "Good/later.txt") == "added since" && clean(card));
        // With nothing of the user's: no folder.
        fs::remove_all(card.plugins / "Good/Presets");
        fs::remove(card.plugins / "Good/later.txt");
        CHECK(store::remove_plugin(card.path(), none_kept_two, why) && tree(card.plugins).empty());
    }
    for (const std::string step : {"unpacked", "kept", "noted", "panel-aside", "aside", "placed", "panel", "dropped", "unmarked"}) {
        Card card("installed again beside a preset, cut at " + step);
        const auto folder = card.plugins / "Good";
        CHECK(install(card, none_kept, "one", why));
        write(preset(card), "my preset");
        const auto remove = [&] { store::remove_plugin(card.path(), none_kept, why); };
        if (step != "unpacked") CHECK(cut(step, remove)); // a removal unpacks nothing
        store::finish_interrupted(card.path());
        CHECK(read(preset(card)) == "my preset" && clean(card));
        if (store::placed(card.path(), none_kept).state != store::OnCard::Absent) remove();
        CHECK(store::placed(card.path(), none_kept).state == store::OnCard::Absent && read(preset(card)) == "my preset");
        CHECK(cut(step, [&] { install(card, none_kept_two, "two", why); }));
        store::finish_interrupted(card.path());
        CHECK(read(preset(card)) == "my preset" && clean(card));
        if (store::placed(card.path(), none_kept_two).state == store::OnCard::Absent) CHECK(install(card, none_kept_two, "two", why));
        const auto found = store::placed(card.path(), none_kept_two);
        CHECK(found.state == store::OnCard::Same && found.recorded && is_version(folder, "two") && read(preset(card)) == "my preset");
    }
    for (const bool damaged : {false, true}) {
        Card card(damaged ? "a damaged record" : "no record");
        const auto record = card.plugins / "Good/.melodee-files";
        const auto by_hand = [&] {
            CHECK(install(card, entry("one"), "one", why));
            if (damaged) write(record, read(record).replace(20, 1, "?"));
            else fs::remove(record);
            add_user_files(card.plugins / "Good");
            const auto found = store::placed(card.path(), entry("one"));
            CHECK(found.state == store::OnCard::Same && !found.recorded);
        };
        by_hand();
        CHECK(install(card, entry("two"), "two", why) && why.empty());
        CHECK(read(card.plugins / "Good/lib/good.so") == "library two" && user_files_kept(card.plugins / "Good"));
        CHECK(read(card.plugins / "Good/only-one.txt") == "one"); // not told from the user's: carried
        CHECK(store::placed(card.path(), entry("two")).recorded && clean(card));
        CHECK(store::remove_plugin(card.path(), entry("two"), why));
        CHECK(user_files_kept(card.plugins / "Good") && read(card.plugins / "Good/only-one.txt") == "one");
        CHECK(!fs::exists(card.plugins / "Good/lib/good.so") && fs::exists(record));
        fs::remove_all(card.plugins / "Good");
        by_hand(); // its removal: all but the kept folders
        CHECK(store::remove_plugin(card.path(), entry("one"), why));
        CHECK(!fs::exists(card.plugins / "Good/Presets") && !fs::exists(card.plugins / "Good/lib"));
        CHECK(read(card.plugins / "Good/Modules/deep/er.mmod") == "my deep module");
    }
    {
        Card card("another plug-in's record");
        CHECK(install(card, entry("one"), "one", why));
        auto other = entry("one");
        other.id = "other";
        CHECK(!store::placed(card.path(), other).recorded);
        fs::remove(card.plugins / "Good/lib/good.so");
        CHECK(store::placed(card.path(), other).state == store::OnCard::Absent);
        CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Other);
    }
    {
        Card card("a Mac's files");
        CHECK(install(card, entry("one"), "one", why));
        write(card.plugins / "Good/Modules/mine.mmod", "my module");
        write(card.plugins / "Good/Modules/._mine.mmod", "mac");
        write(card.plugins / "Good/Modules/.DS_Store", "mac");
        write(card.plugins / "Good/.DS_Store", "mac");
        CHECK(install(card, entry("two"), "two", why) && why.empty());
        CHECK(read(card.plugins / "Good/Modules/._mine.mmod") == "mac" && read(card.plugins / "Good/Modules/.DS_Store") == "mac");
        fs::remove_all(card.plugins / "Good/Modules");
        write(card.plugins / "Good/Modules/.DS_Store", "mac");
        write(card.plugins / "Good/lib/._good.so", "mac");
        CHECK(store::remove_plugin(card.path(), entry("two"), why)); // they alone keep no folder
        CHECK(tree(card.plugins).empty());
    }
    for (const bool as_file : {true, false}) {
        Card card(as_file ? "a file where the update has a folder" : "a folder where the update has a file");
        CHECK(install(card, entry("one"), "one", why));
        if (as_file) {
            write(card.plugins / "Good/extra", "mine");
        } else {
            write(card.plugins / "Good/only-two.txt/mine", "mine");
        }
        const auto before = tree(card.top);
        CHECK(!install(card, entry("two"), as_file ? "extra-folder" : "two", why));
        CHECK_SAYS(why, as_file ? "extra" : "only-two.txt");
        CHECK(tree(card.top) == before);
    }
    {
        Card card("no room for the user's files");
        CHECK(install(card, entry("one"), "one", why));
        write(card.plugins / "Good/Presets/big.bin", std::string(16 << 20, 'x'));
        auto large = entry("two");
        large.card = fs::space(card.top).available - (72ull << 20); // it fits with 64 MiB left; with them it does not
        const auto before = tree(card.top);
        CHECK(!install(card, large, "two", why));
        CHECK_SAYS(why, "full");
        CHECK(tree(card.top) == before);
    }
    // The card refuses a step past the old folder's going aside, and what finishes it does finish it: said so.
    for (const bool removal : {false, true}) {
        Card card(removal ? "a removal finished after a failure" : "an update finished after a failure");
        CHECK(install(card, entry("one"), "one", why));
        fs::remove_all(card.plugins / "Good/Modules");
        setenv("MELODEE_STORE_CUT", "failing:aside", 1);
        CHECK(removal ? store::remove_plugin(card.path(), entry("one"), why) : install(card, entry("two"), "two", why));
        unsetenv("MELODEE_STORE_CUT");
        CHECK(why.empty() && clean(card));
        CHECK(removal ? tree(card.plugins).empty() : is_version(card.plugins / "Good", "two"));
    }
}

// The card taken away once the change is noted, before the old folder goes aside: not done, and not said to be.
void test_card_taken() {
    std::string why;
    for (const bool removal : {true, false}) {
        bool taken = false;
        for (int attempt = 0; attempt < 50 && !taken; ++attempt) { // a race: once more where the change was over first
            Card card(removal ? "the card taken in a removal" : "the card taken in an update");
            const auto away = fs::path(work) / "away";
            CHECK(install(card, entry("one"), "one", why));
            add_user_files(card.plugins / "Good");
            std::atomic<bool> over {false};
            std::thread takes([&] {
                while (!over && ::access((card.hidden / "good.json").c_str(), F_OK) != 0) {}
                ::rename(card.top.c_str(), away.c_str());
            });
            const bool done = removal ? store::remove_plugin(card.path(), entry("one"), why) : install(card, entry("two"), "two", why);
            const auto said = why;
            over = true;
            takes.join();
            fs::remove_all(card.top);
            fs::rename(away, card.top);
            taken = fs::exists(card.hidden) && !fs::exists(card.hidden / "old/good");
            store::finish_interrupted(card.path());
            CHECK(user_files_kept(card.plugins / "Good") && clean(card));
            if (!taken) continue;
            CHECK(!done);
            CHECK(!said.empty());
            CHECK(is_version(card.plugins / "Good", "one"));
        }
        CHECK(taken);
    }
}

// What is there but cannot be read: nothing is replaced or removed on a guess.
void test_unreadable() {
    std::string why;
    const auto refused = [&](Card& card) {
        const auto before = tree(card.plugins / "Good/Presets");
        CHECK(!install(card, entry("two"), "two", why));
        CHECK_SAYS(why, "cannot be read");
        CHECK(!store::remove_plugin(card.path(), entry("one"), why));
        CHECK_SAYS(why, "cannot be read");
        CHECK(is_version(card.plugins / "Good", "one") && tree(card.plugins / "Good/Presets") == before && !fs::exists(card.hidden));
    };
    {
        Card card("a folder where the record is");
        CHECK(install(card, entry("one"), "one", why));
        add_user_files(card.plugins / "Good");
        fs::remove(card.plugins / "Good/.melodee-files");
        fs::create_directory(card.plugins / "Good/.melodee-files");
        refused(card);
    }
    {
        Card card("an empty record"); // it reads: damaged, so none
        CHECK(install(card, entry("one"), "one", why));
        write(card.plugins / "Good/.melodee-files", "");
        CHECK(install(card, entry("two"), "two", why) && store::placed(card.path(), entry("two")).recorded);
    }
    if (::geteuid() == 0) return; // root reads everything
    {
        Card card("a record without read permission");
        CHECK(install(card, entry("one"), "one", why));
        add_user_files(card.plugins / "Good");
        fs::permissions(card.plugins / "Good/.melodee-files", fs::perms::none);
        refused(card);
    }
    {
        Card card("a library that cannot be seen");
        write(card.plugins / "Good/lib/good.so", "library one");
        write(card.plugins / "Good/notes.txt", "mine");
        fs::permissions(card.plugins / "Good/lib", fs::perms::none);
        CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Absent);
        CHECK(!store::remove_plugin(card.path(), entry("one"), why));
        CHECK(!install(card, entry("two"), "two", why));
        fs::permissions(card.plugins / "Good/lib", fs::perms::owner_all);
        CHECK(read(card.plugins / "Good/lib/good.so") == "library one" && read(card.plugins / "Good/notes.txt") == "mine" && clean(card));
    }
}

void test_refusals() {
    const struct { const char* zip; const char* says; } bad[] {
        {"dotdot", ".."}, {"absolute", "absolute"}, {"link", "link"}, {"colon", "cannot hold"}, {"backslash", "cannot hold"},
        {"trailing-dot", "cannot hold"}, {"no-library", "lib/good.so"}, {"other-library", "lib/good.so"}, {"other-folder", "Good"},
        {"twice", "twice"}, {"file-and-folder", "twice"}, {"garbage", "zip"}, {"damaged", "damaged"}, {"not-there", "zip"},
        {"oversize", "damaged"}, {"reserved", ".melodee-"},
    };
    std::string why;
    for (const bool update : {true, false})
        for (const auto& each : bad) {
            Card card(std::string("refused ") + each.zip + (update ? "" : ", nothing there"));
            if (update) {
                CHECK(install(card, entry("one"), "one", why));
                add_user_files(card.plugins / "Good");
            } else {
                fs::create_directories(card.plugins);
            }
            const auto before = tree(card.top);
            CHECK(!install(card, entry("two"), each.zip, why));
            CHECK_SAYS(why, each.says);
            CHECK(tree(card.top) == before);
            CHECK(!fs::exists(fs::path(work) / "out.txt") && !fs::exists(card.top / "out.txt"));
        }

    Card card("too full");
    CHECK(install(card, with_panel(entry("one")), "one", why, "panels-one"));
    const auto before = tree(card.top);
    auto large = with_panel(entry("two"));
    large.card = fs::space(card.top).available - (32u << 20); // it would fit, with less than 64 MiB left
    CHECK(!install(card, large, "two", why, "panels-two"));
    CHECK_SAYS(why, "full");
    CHECK(tree(card.top) == before);
    CHECK(read(card.plugins / "Good/lib/good.so") == "library one");
    large.card = uint64_t(1) << 53;
    CHECK(!install(card, large, "two", why));
    CHECK_SAYS(why, "full");

    // An entry no list would have: nothing touched.
    for (const char* folder : {"", "..", "/Good", "Good/..", ".melodee-store", ".Melodee-Store/new"}) {
        auto odd = entry("one");
        odd.folder = folder;
        odd.library.path = std::string(folder) + "/lib/good.so";
        CHECK(!install(card, odd, "one", why));
        CHECK(!store::remove_plugin(card.path(), odd, why));
        CHECK(store::placed(card.path(), odd).state == store::OnCard::Absent);
    }
    CHECK(tree(card.top) == before);
}

void test_stop() {
    Card card("stop");
    std::string why;
    CHECK(install(card, entry("one"), "one", why));
    add_user_files(card.plugins / "Good");
    const auto before = tree(card.top);
    std::atomic<bool> stop {false}, done {false};
    std::thread presses([&] { // once a file is being written
        std::error_code error;
        while (!done && !(fs::file_size(card.hidden / "new/good/lib/big.bin", error) > 0 && !error)) std::this_thread::yield();
        stop = true;
    });
    CHECK(!store::install_plugin(card.path(), entry("two"), zip("big"), "", stop, why));
    done = true;
    presses.join();
    CHECK(why == "stopped");
    CHECK(fs::exists(card.hidden)); // left as it is: the card may be going
    store::finish_interrupted(card.path());
    CHECK(tree(card.top) == before);
    CHECK(!store::install_plugin(card.path(), entry("two"), zip("two"), "", stop, why) && why == "stopped");
    store::finish_interrupted(card.path());
    CHECK(tree(card.top) == before);
}

// Another that moves plug-in folders (unzip_plugins()) has them: nothing is moved meanwhile, and a stop ends the wait.
void test_waits() {
    Card card("while a zip's folders are moved");
    std::string why;
    CHECK(install(card, entry("one"), "one", why));
    std::atomic<bool> stop {false}, ok {false}, done {false};
    const auto during = [&](const std::function<bool()>& change, bool ended) { // `ended`: by a stop
        std::unique_lock<std::mutex> moving(melodee::plugin_folders);
        stop = ok = done = false;
        std::thread other([&] { ok = change(); done = true; });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!done && is_version(card.plugins / "Good", "one"));
        if (ended) stop = true;
        else moving.unlock();
        other.join();
        CHECK(ok == !ended && (!ended || why == "stopped"));
    };
    const auto update = [&] { return store::install_plugin(card.path(), entry("two"), zip("two"), {}, stop, why); };
    const auto remove = [&] { return store::remove_plugin(card.path(), entry("two"), why, &stop); };
    during(update, true);
    CHECK(is_version(card.plugins / "Good", "one"));
    during(remove, true);
    CHECK(is_version(card.plugins / "Good", "one"));
    during([&] { return store::finish_interrupted(card.path(), &stop) || (why = "stopped", false); }, true);
    during(update, false);
    CHECK(is_version(card.plugins / "Good", "two") && clean(card));
}

// The card is another by the time the zip is unpacked and the folders are the installer's to move: refused, all of it
// left as it is now.
void test_changed_meanwhile() {
    std::string why;
    const auto during = [&](const Card& card, const store::Entry& e, const std::function<void()>& change) {
        std::atomic<bool> done {false};
        bool ok = true;
        std::thread other([&] { ok = store::install_plugin(card.path(), e, zip("big"), {}, go, why); done = true; });
        CHECK(wait_for([&] { return fs::exists(card.hidden / "new/good"); })); // past its own look at what a cut left
        std::unique_lock<std::mutex> moving(melodee::plugin_folders);
        CHECK(wait_for([&] { return fs::exists(card.hidden / "new/good/.melodee-change"); })); // unpacked, the lock waited for
        CHECK(!done);
        change();
        const auto then = tree(card.plugins);
        moving.unlock();
        other.join();
        CHECK(!ok && clean(card));
        CHECK_SAYS(why, "changed");
        auto left = then; // but for the work folder
        for (auto it = left.begin(); it != left.end();) it = it->first.rfind(".melodee-store", 0) == 0 ? left.erase(it) : std::next(it);
        CHECK(tree(card.plugins) == left);
    };
    {
        Card card("a folder put there while an install waits");
        during(card, entry("two"), [&] { write(card.plugins / "Good/mine.txt", "mine"); });
        CHECK(install(card, entry("one", "Group/Good"), "one", why) && read(card.plugins / "Good/mine.txt") == "mine");
    }
    {
        Card card("a copy put in Plugins itself while an install waits");
        during(card, entry("two", "Group/Good"), [&] { write(card.plugins / "Good/lib/good.so", "by hand"); });
    }
    {
        Card card("a file added, changed and removed while an update waits");
        CHECK(install(card, entry("one"), "one", why));
        add_user_files(card.plugins / "Good");
        during(card, entry("two"), [&] { write(card.plugins / "Good/Modules/new.mmod", "new"); });
        during(card, entry("two"), [&] { write(card.plugins / "Good/Presets/mine.preset", "my preset, longer"); });
        during(card, entry("two"), [&] { fs::remove(card.plugins / "Good/lib/mine.so"); });
        during(card, entry("two"), [&] { fs::remove_all(card.plugins / "Good"); });
        CHECK(install(card, entry("two"), "two", why) && is_version(card.plugins / "Good", "two"));
    }
}

// What the question before a removal said of files added to the folder, against the copy there now.
void test_removal_as_asked() {
    Card card("a removal as it was asked");
    std::string why;
    CHECK(install(card, entry("one"), "one", why));
    write(card.plugins / "Good/mine.txt", "mine");
    fs::remove(card.plugins / "Good/.melodee-files"); // as one copied there by hand since
    const auto before = tree(card.top);
    CHECK(!store::remove_plugin(card.path(), entry("one"), why, nullptr, false) && tree(card.top) == before);
    CHECK(why == "the card changed. Look again");
    CHECK(store::remove_plugin(card.path(), entry("one"), why) && !fs::exists(card.plugins / "Good/mine.txt") && !fs::exists(card.plugins / "Good/lib"));
    CHECK(install(card, entry("one"), "one", why)); // with a record, what is added stays whatever was said
    write(card.plugins / "Good/mine.txt", "mine");
    CHECK(store::remove_plugin(card.path(), entry("one"), why, nullptr, false) && read(card.plugins / "Good/mine.txt") == "mine");
}

void test_no_card() {
    Card card("no card");
    std::string why;
    fs::remove_all(card.top / "Melodee");
    store::finish_interrupted(card.path());
    CHECK(!install(card, entry("one"), "one", why));
    CHECK(why == "no card: it has no Melodee folder");
    CHECK(!store::remove_plugin(card.path(), entry("one"), why));
    CHECK(tree(card.top).empty());
    fs::remove_all(card.top);
    store::finish_interrupted(card.path());
    CHECK(!install(card, entry("one"), "one", why));
    CHECK(store::placed(card.path(), entry("one")).state == store::OnCard::Absent);
    CHECK(!fs::exists(card.top));
}

const char* const steps[] {"unpacked", "kept", "noted", "panel-aside", "aside", "placed", "panel", "dropped", "unmarked"};
// From the plug-in's own folder being set aside, an update is finished; before that the old version stays.
bool past_the_point(const std::string& step) { return step == "aside" || step == "placed" || step == "panel" || step == "dropped" || step == "unmarked"; }

void test_cuts() {
    std::string why;
    for (const std::string step : steps) {
        Card card("update cut at " + step);
        const auto folder = card.plugins / "Group/Good";
        CHECK(install(card, with_panel(entry("one", "Group/Good")), "one", why, "panels-one"));
        add_user_files(folder);
        write(card.plugins / "Mine/mine.so", "mine");
        CHECK(cut(step, [&] { install(card, with_panel(entry("two", "Group/Good")), "two", why, "panels-two"); }));
        store::finish_interrupted(card.path());
        const std::string now = past_the_point(step) ? "two" : "one";
        CHECK(is_version(folder, now) && user_files_kept(folder) && clean(card));
        CHECK(read(card.screens / "Good Panel/screen.json") == "panel " + now);
        CHECK(read(card.plugins / "Mine/mine.so") == "mine");
        const auto after = tree(card.top);
        store::finish_interrupted(card.path()); // twice: nothing more
        CHECK(tree(card.top) == after);
    }
    // A first install: whole, or nothing of it.
    for (const std::string step : steps) {
        Card card("first install cut at " + step);
        CHECK(cut(step, [&] { install(card, with_panel(entry("one", "Group/Good")), "one", why, "panels-one"); }));
        store::finish_interrupted(card.path());
        CHECK(clean(card));
        if (step == "unpacked" || step == "kept") CHECK(tree(card.plugins).empty() && tree(card.screens).empty());
        else CHECK(is_version(card.plugins / "Group/Good", "one") && read(card.screens / "Good Panel/screen.json") == "panel one");
    }
    // A removal: gone with its panel, or there whole with it. `kept`: the user's files there, and stay.
    for (const bool keeps : {true, false})
        for (const std::string step : {"noted", "panel-aside", "aside", "placed", "panel", "dropped", "unmarked"}) {
            Card card(std::string(keeps ? "removal with kept files" : "removal") + " cut at " + step);
            const auto folder = card.plugins / "Group/Good";
            CHECK(install(card, with_panel(entry("one", "Group/Good")), "one", why, "panels-one"));
            fs::remove_all(folder / "Modules");
            if (keeps) add_user_files(folder);
            CHECK(cut(step, [&] { store::remove_plugin(card.path(), with_panel(entry("one", "Group/Good")), why); }));
            store::finish_interrupted(card.path());
            CHECK(clean(card));
            if (keeps) CHECK(user_files_kept(folder));
            if (past_the_point(step)) {
                CHECK(store::placed(card.path(), entry("one", "Group/Good")).state == store::OnCard::Absent);
                CHECK(!fs::exists(card.screens / "Good Panel") && fs::exists(card.plugins / "Group") == keeps);
            } else {
                CHECK(is_version(folder, "one") && read(card.screens / "Good Panel/screen.json") == "panel one");
            }
        }
    // The next change finishes what was cut before it begins.
    Card card("cut, then another change");
    CHECK(install(card, entry("one"), "one", why));
    add_user_files(card.plugins / "Good");
    CHECK(cut("aside", [&] { install(card, entry("two"), "two", why); }));
    CHECK(install(card, entry("one"), "one", why));
    CHECK(is_version(card.plugins / "Good", "one") && user_files_kept(card.plugins / "Good") && clean(card));
}

// A cut after each entry removed (MELODEE_STORE_CUT=removing:<n>), in the change itself and in what finishes it.
void test_cuts_in_removals() {
    std::string why;
    const auto one = with_panel(entry("one", "Group/Good")), two = with_panel(entry("two", "Group/Good"));
    const struct { const char* name; const char* before; bool removal; bool keeps; } cases[] {
        {"an update", nullptr, false, true}, {"an update cut when noted", "noted", false, true}, {"an update cut aside", "aside", false, true},
        {"a removal", nullptr, true, false}, {"a removal that keeps", nullptr, true, true}, {"a removal cut aside", "aside", true, false},
    };
    for (const auto& each : cases)
        for (const std::string order : {"", ":reverse"}) {
            int n = 1;
            for (; n < 100; ++n) {
                Card card(std::string(each.name) + order + " cut at entry " + std::to_string(n));
                const auto folder = card.plugins / "Group/Good";
                CHECK(install(card, one, "one", why, "panels-one"));
                fs::remove_all(folder / "Modules");
                if (each.keeps) add_user_files(folder);
                const auto change = [&] {
                    if (each.removal) store::remove_plugin(card.path(), one, why);
                    else install(card, two, "two", why, "panels-two");
                };
                if (each.before) CHECK(cut(each.before, change));
                const bool was_cut = cut("removing:" + std::to_string(n) + order, [&] {
                    if (each.before) store::finish_interrupted(card.path());
                    else change();
                });
                store::finish_interrupted(card.path());
                CHECK(clean(card));
                if (each.keeps) CHECK(user_files_kept(folder));
                if (each.removal) {
                    CHECK(!fs::exists(folder / "lib/good.so") && !fs::exists(card.screens / "Good Panel"));
                } else {
                    // Cut in the update itself: either, whole. Else as the cut before it says.
                    const std::string now = each.before ? (std::string(each.before) == "noted" ? "one" : "two")
                                            : was_cut && is_version(folder, "one") ? "one" : "two";
                    CHECK(is_version(folder, now) && read(card.screens / "Good Panel/screen.json") == "panel " + now);
                }
                if (!was_cut) break;
            }
            CHECK(n > 3 && n < 100);
        }
}

// What a torn rename leaves on exFAT (both names for one folder, or neither), and what a person does between a cut
// and the next arrival.
void test_doubt() {
    std::string why;
    const auto update_cut = [&](Card& card, const char* step) {
        CHECK(install(card, entry("one"), "one", why));
        add_user_files(card.plugins / "Good");
        CHECK(cut(step, [&] { install(card, entry("two"), "two", why); }));
    };
    const auto stays = [&](Card& card) { // in doubt: nothing removed, and each change of it refused
        const auto before = tree(card.top);
        store::finish_interrupted(card.path());
        CHECK(tree(card.top) == before);
        CHECK(!install(card, entry("two"), "two", why));
        CHECK_SAYS(why, ".melodee-store");
        CHECK(!store::remove_plugin(card.path(), entry("two"), why));
        CHECK_SAYS(why, ".melodee-store");
        CHECK(tree(card.top) == before);
    };
    const auto twin = fs::copy_options::recursive;
    {
        Card card("the old version under both names");
        update_cut(card, "aside");
        fs::copy(card.hidden / "old/good", card.plugins / "Good", twin);
        stays(card);
        // Another plug-in is not held up by it.
        auto other = entry("two", "Bad");
        other.id = "bad";
        CHECK(install(card, other, "other-folder", why));
        CHECK(is_version(card.plugins / "Bad", "two"));
    }
    {
        Card card("the new version under both names");
        update_cut(card, "placed");
        fs::copy(card.plugins / "Good", card.hidden / "new/good", twin);
        stays(card);
        CHECK(is_version(card.plugins / "Good", "two"));
    }
    {
        Card card("the old version under neither");
        update_cut(card, "aside");
        fs::remove_all(card.hidden / "old/good");
        store::finish_interrupted(card.path());
        CHECK(is_version(card.plugins / "Good", "two") && user_files_kept(card.plugins / "Good") && clean(card));
    }
    {
        Card card("the new version under neither");
        update_cut(card, "placed");
        fs::remove_all(card.plugins / "Good");
        store::finish_interrupted(card.path());
        CHECK(is_version(card.plugins / "Good", "one") && user_files_kept(card.plugins / "Good") && clean(card));
    }
    {
        Card card("files added after a cut");
        update_cut(card, "noted");
        write(card.plugins / "Good/Modules/later.mmod", "added on a computer");
        store::finish_interrupted(card.path());
        CHECK(is_version(card.plugins / "Good", "one") && read(card.plugins / "Good/Modules/later.mmod") == "added on a computer" && clean(card));
    }
    {
        Card card("copied again after a cut removal");
        CHECK(install(card, entry("one"), "one", why));
        fs::remove_all(card.plugins / "Good/Modules");
        CHECK(cut("aside", [&] { store::remove_plugin(card.path(), entry("one"), why); }));
        write(card.plugins / "Good/lib/good.so", "library one");
        store::finish_interrupted(card.path());
        CHECK((tree(card.plugins) == Tree {{"Good/", ""}, {"Good/lib/", ""}, {"Good/lib/good.so", "library one"}}));
    }
    {
        Card card("the new version's marker damaged");
        update_cut(card, "aside");
        write(card.hidden / "new/good/.melodee-change", "?");
        store::finish_interrupted(card.path());
        CHECK(is_version(card.plugins / "Good", "one") && user_files_kept(card.plugins / "Good") && clean(card));
    }
    {
        Card card("a damaged note");
        update_cut(card, "aside");
        write(card.hidden / "good.json", "{\"folder\": \"Go");
        stays(card);
    }
    {
        Card card("an old version no note names");
        update_cut(card, "aside");
        fs::remove(card.hidden / "good.json");
        stays(card);
    }
    {
        Card card("a note that leads out");
        update_cut(card, "aside");
        auto note = read(card.hidden / "good.json");
        const auto from = note.find("\"Good\"");
        CHECK(from != std::string::npos);
        if (from != std::string::npos) write(card.hidden / "good.json", note.replace(from, 6, "\"../../Good\""));
        stays(card);
    }
    {
        Card card("a Mac's files and the user's");
        CHECK(install(card, entry("one"), "one", why));
        write(card.hidden / ".DS_Store", "mac");
        write(card.hidden / "new/._good", "mac");
        store::finish_interrupted(card.path());
        CHECK(clean(card));
        write(card.hidden / "mine/notes.txt", "mine");
        store::finish_interrupted(card.path());
        CHECK(read(card.hidden / "mine/notes.txt") == "mine");
        CHECK(install(card, entry("two"), "two", why) && is_version(card.plugins / "Good", "two"));
        CHECK(read(card.hidden / "mine/notes.txt") == "mine");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: installer_tests ZIPS WORK" << std::endl;
        return 2;
    }
    zips = argv[1];
    work = argv[2];
    test_install();
    test_single_file();
    test_update();
    test_copied_by_hand();
    test_panel();
    test_remove_keeps();
    test_user_files();
    test_card_taken();
    test_unreadable();
    test_refusals();
    test_stop();
    test_waits();
    test_changed_meanwhile();
    test_removal_as_asked();
    test_no_card();
    test_cuts();
    test_cuts_in_removals();
    test_doubt();
    std::cout << (failures ? "FAILED: " + std::to_string(failures) + " checks" : std::string("all checks passed")) << std::endl;
    return failures ? 1 : 0;
}
