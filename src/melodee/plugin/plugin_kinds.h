// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace juce { class AudioPluginInstance; }

// A device's own kind of plug-in beside VST3, CLAP, LV2 and VST2 (plugin/plugin_files.h): Schwung's modules
// (melodee/schwung/: the module host), which melodee-move registers for Ableton Move before the app starts and
// Melodee's main() for the MPC (schwung/mpc_device.h), in the MPC's own build alone: the one that carries Schwung's
// code for it. The picker lists them (PluginFormat::Device, the kind's tag), a project names them by path as any, the
// rack opens them on its own thread through open() and plays them as any plug-in (a juce::AudioPluginInstance, its
// parameters, state and programs; a page of its own through plugin/screen_source.h). The Brick, which builds the same
// main() without that code, registers none.
namespace melodee {

struct PluginFile;

struct PluginKind {
    const char* tag = "";      // as format_tag() shows it ("MOVE")
    // Whether `path` (a folder or a file) is one of its plug-ins; if so `out` describes it (name, instrument or
    // effect, why it cannot load) and `out.library` is what open() is given.
    bool (*describe)(const std::string& path, PluginFile& out) = nullptr;
    // Opens it at `rate` (its PluginFile::fixed_rate where it gave one, else the device's), `block` frames at most a
    // call (the rack's thread); null with `why` when it cannot.
    std::unique_ptr<juce::AudioPluginInstance> (*open)(const PluginFile& file, double rate, int block, std::string& why) = nullptr;
    // Its folders, as the picker lists them, {path, name as listed}: with `in` empty those shown at the top of the
    // Plugins folder (Schwung's, where there is a module); with `in` one of those, the rows it shows in place of what
    // is in it (Schwung's Synths and Audio FX), each a folder opened as any. None: null.
    std::vector<std::pair<std::string, std::string>> (*folders)(const std::string& in) = nullptr;
    // What the kind says of one it opened, after it played (--melodee-plugin-open, for the device's checks: what
    // reached it of the rack's play head, what it sent out); none: null.
    std::string (*report)(juce::AudioPluginInstance& instance) = nullptr;
    // Whether it has a catalog to get more from on the device (Schwung's on the MPC: schwung/manager.h): its folder at
    // the top of Plugins is listed even with nothing in it yet, ending with a Get more row (PluginFile::more), and
    // without a card that row alone, saying it needs one. None: null, or false (Schwung's on the Move, where its own
    // Schwung Manager installs).
    bool (*more)() = nullptr;
};
// Whether a kind has its catalog on this device (PluginKind::more).
inline bool kind_has_more(const PluginKind& kind) { return kind.more && kind.more(); }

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
