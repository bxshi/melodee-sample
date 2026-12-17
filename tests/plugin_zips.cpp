// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Plug-in zips left in Melodee/Plugins (src/melodee/plugin/plugin_files.h, unzip_plugins()): where each folder of a
// release goes. tests/test_plugin_zips.py builds and runs it: plugin_zips <an empty folder>.
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_folders.h"
#include <juce_core/juce_core.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
static int failed = 0;
#define CHECK(what) do { if (!(what)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #what); ++failed; } } while (0)

static void write_zip(const fs::path& path, const std::vector<std::string>& names) {
    juce::ZipFile::Builder zip;
    for (const auto& name : names)
        zip.addEntry(std::make_unique<juce::MemoryInputStream>(name.data(), name.size(), true), 5, name, juce::Time());
    juce::FileOutputStream out {juce::File(juce::String(path.string()))};
    CHECK(out.openedOk() && zip.writeToStream(out, nullptr));
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path melodee = fs::path(argv[1]) / "Melodee", plugins = melodee / "Plugins", screens = melodee / "Plugin Screens";
    fs::create_directories(plugins);
    const std::string synth = "Maker - VST - Synth";
    using Names = std::vector<std::string>;

    // A plug-in's own folder: as it is.
    write_zip(plugins / "synth.zip", {synth + "/plugin.json", synth + "/VST/synth.so"});
    CHECK(melodee::unzip_plugins(plugins.string()) == Names {synth});
    CHECK(fs::exists(plugins / synth / "VST/synth.so") && !fs::exists(plugins / "synth.zip") && !fs::exists(screens));

    // A companion screen alone goes to Plugin Screens, over an older copy.
    fs::create_directories(screens / "Synth Panel");
    std::ofstream(screens / "Synth Panel/old.so") << "old";
    write_zip(plugins / "panel.zip", {"Synth Panel/screen.json", "Synth Panel/screen-aarch64.so"});
    CHECK(melodee::unzip_plugins(plugins.string()) == Names {"Synth Panel"});
    CHECK(fs::exists(screens / "Synth Panel/screen.json") && !fs::exists(screens / "Synth Panel/old.so"));
    CHECK(!fs::exists(plugins / "Synth Panel") && !fs::exists(plugins / "panel.zip"));

    // A plug-in and its screen in the card's own folders: each to its place, nothing left named as the zip.
    for (const std::string top : {"", "Melodee/"}) {
        fs::remove_all(screens);
        fs::remove_all(plugins / synth);
        write_zip(plugins / "both.zip", {top + "Plugins/" + synth + "/plugin.json", top + "Plugins/" + synth + "/VST/synth.so",
                                         top + "Plugin Screens/Synth Panel/screen.json", "__MACOSX/._Plugins"});
        CHECK(melodee::unzip_plugins(plugins.string()).size() == 2);
        CHECK(fs::exists(plugins / synth / "VST/synth.so") && fs::exists(screens / "Synth Panel/screen.json"));
        CHECK(!fs::exists(plugins / "both") && !fs::exists(plugins / "Melodee") && !fs::exists(plugins / "Plugins"));
    }

    // What else such a zip holds is kept, in a folder named as the zip.
    write_zip(plugins / "more.zip", {"Plugins/" + synth + "/plugin.json", "README.txt"});
    CHECK(melodee::unzip_plugins(plugins.string()).size() == 2);
    CHECK(fs::exists(plugins / synth / "plugin.json") && fs::exists(plugins / "more/README.txt") && !fs::exists(plugins / "more/Plugins"));

    // Loose files: a folder named as the zip, as before. A plug-in that carries a screen.json is still a plug-in.
    write_zip(plugins / "loose.zip", {"a.so", "b.txt"});
    CHECK(melodee::unzip_plugins(plugins.string()) == Names {"loose"} && fs::exists(plugins / "loose/a.so"));
    write_zip(plugins / "own.zip", {"Own/plugin.json", "Own/screen.json"});
    CHECK(melodee::unzip_plugins(plugins.string()) == Names {"Own"} && fs::exists(plugins / "Own/screen.json"));

    // A folder of the picker's, inside Plugins: the screen still goes to the card's Plugin Screens.
    fs::create_directories(plugins / "Effects");
    write_zip(plugins / "Effects/deep.zip", {"Deep Panel/screen.json"});
    CHECK(melodee::unzip_plugins((plugins / "Effects").string()) == Names {"Deep Panel"} && fs::exists(screens / "Deep Panel/screen.json"));

    // While the plug-in store moves its folders (plugin_folders.h), nothing is put in place; after it, it is.
    write_zip(plugins / "late.zip", {"Late/plugin.json"});
    {
        std::unique_lock<std::mutex> moving(melodee::plugin_folders);
        std::thread other([&] { CHECK(melodee::unzip_plugins(plugins.string()) == Names {"Late"}); });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!fs::exists(plugins / "Late") && fs::exists(plugins / ".unzipping-late"));
        moving.unlock();
        other.join();
    }
    CHECK(fs::exists(plugins / "Late/plugin.json"));

    for (const auto& entry : fs::directory_iterator(plugins)) CHECK(entry.path().filename().string()[0] != '.');
    if (failed) return 1;
    std::puts("plugin zips ok");
}
