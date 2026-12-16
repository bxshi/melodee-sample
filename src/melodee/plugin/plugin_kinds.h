// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace juce { class AudioPluginInstance; }

// A device's own kind of plug-in beside VST3, CLAP, LV2 and VST2 (plugin/plugin_files.h): Ableton Move's are Schwung's
// modules (melodee/schwung/: the module host), which melodee-move registers before the app starts. The picker
// lists them (PluginFormat::Device, the kind's tag), a project names them by path as any, the rack opens them on its
// own thread through open() and plays them as any plug-in (a juce::AudioPluginInstance, its parameters, state and
// programs; a page of its own through plugin/screen_source.h). The MPC and the Brick register none.
namespace melodee {

struct PluginFile;

struct PluginKind {
    const char* tag = "";      // as format_tag() shows it ("MOVE")
    // Whether `path` (a folder or a file) is one of its plug-ins; if so `out` describes it (name, instrument or
    // effect, why it cannot load) and `out.library` is what open() is given.
    bool (*describe)(const std::string& path, PluginFile& out) = nullptr;
    // Opens it at `rate`, `block` frames at most a call (the rack's thread); null with `why` when it cannot.
    std::unique_ptr<juce::AudioPluginInstance> (*open)(const PluginFile& file, double rate, int block, std::string& why) = nullptr;
    // Folders of its plug-ins outside the card (Schwung's modules), each shown as a folder at the top of the
    // picker's Plugins folder; none: null.
    std::vector<std::pair<std::string, std::string>> (*folders)() = nullptr; // {path, name as listed}
    // What the kind says of one it opened, after it played (--melodee-plugin-open, for the device's checks: what
    // reached it of the rack's play head, what it sent out); none: null.
    std::string (*report)(juce::AudioPluginInstance& instance) = nullptr;
};

inline std::vector<PluginKind>& plugin_kinds() {
    static std::vector<PluginKind> kinds;
    return kinds;
}
// Before the app starts (a static initializer of the device's): the rack's thread and the picker read them after.
inline void register_plugin_kind(const PluginKind& kind) { plugin_kinds().push_back(kind); }
// The kind whose tag a file's describe gave it, null none.
inline const PluginKind* plugin_kind(const std::string& tag) {
    for (const auto& k : plugin_kinds())
        if (tag == k.tag) return &k;
    return nullptr;
}

} // namespace melodee
