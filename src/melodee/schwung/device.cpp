// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/device.h"
#include "melodee/schwung/module_host.h"

namespace schwung {
namespace {

std::string nowhere() { return {}; }
bool where_it_is(const ModuleInfo&, std::string&, std::string&, std::string&) { return true; }
void nothing_to_undo(const std::string&) {}
int refused(const uint8_t*, int, int) { return 0; }
uint64_t none_sent() { return 0; }
uint32_t no_light(int) { return light_none; }
bool off() { return false; }
void nothing() {}

// `given` whole, every plain field as it is, and each function it leaves null its default, so a caller never checks.
// Copied whole first: a field added to Device reaches the app without a line here (on_card and shared_internet once
// did not, and the MPC's manager and lease never started).
Device filled(Device d) {
    if (!d.tag || !*d.tag) d.tag = "SCHWUNG";
    if (!d.data_root) d.data_root = nowhere;
    if (!d.modules_root) d.modules_root = nowhere;
    if (!d.code_root) d.code_root = nowhere;
    if (!d.held_back) d.held_back = nowhere; // none: they may
    if (!d.stage) d.stage = where_it_is;
    if (!d.unstage) d.unstage = nothing_to_undo;
    if (!d.send_midi) d.send_midi = refused;
    if (!d.midi_sent) d.midi_sent = none_sent;
    if (!d.light) d.light = no_light;
    if (!d.knob_light) d.knob_light = d.light; // a ring as a pad, unless told otherwise
    if (!d.reader_on) d.reader_on = off;
    if (!d.lock_code) d.lock_code = nothing;
    if (!d.prefault_stack) d.prefault_stack = nothing;
    return d;
}

// A function-local static: a product's use_device() and register_modules() may run in static initialisation
// (melodee-move's do), before or after this file's.
Device& current() {
    static Device made = filled(Device {});
    return made;
}

bool given_one = false; // set before any thread starts

} // namespace

void use_device(const Device& given) {
    given_one = true;
    current() = filled(given);
}

const Device& device() { return current(); }

bool device_given() { return given_one; }

namespace {
// Whether `path` is `folder` or in it, part by part (/data/UserData2 is not in /data/UserData).
bool under_folder(const std::string& path, const std::string& folder) {
    return path.compare(0, folder.size(), folder) == 0 && (path.size() == folder.size() || path[folder.size()] == '/');
}
} // namespace

bool alias_user_data(std::string& bytes) {
    const char* alias = device().user_data_alias;
    const size_t length = std::char_traits<char>::length(user_data_at);
    if (!alias || std::char_traits<char>::length(alias) != length) return false;
    bool any = false;
    for (size_t at = bytes.find(user_data_at); at != std::string::npos; at = bytes.find(user_data_at, at + length)) {
        bytes.replace(at, length, alias);
        any = true;
    }
    return any;
}

std::string schwung_path(const std::string& named) {
    const std::string folder = schwung_folder;
    // A path as a module's rewritten code names it (alias_user_data()): the one it stands for.
    const char* alias = device().user_data_alias;
    const std::string path = alias && under_folder(named, alias)
                                 ? user_data_at + named.substr(std::char_traits<char>::length(alias))
                                 : named;
    if (!under_folder(path, folder)) {
        return alias && under_folder(path, user_data_at) ? alias + path.substr(std::char_traits<char>::length(user_data_at)) : path;
    }
    const std::string rest = path.substr(folder.size()); // "" or "/…"
    auto under = [&](const char* part) {
        const std::string named = std::string("/") + part;
        return rest.compare(0, named.size(), named) == 0 && (rest.size() == named.size() || rest[named.size()] == '/');
    };
    const bool code = under("shared") || under("shadow") || under("host");
    const std::string root = code ? device().code_root() : device().data_root();
    return root.empty() ? path : root + rest;
}

} // namespace schwung
