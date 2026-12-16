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

// Every function set, so a caller never checks. A function-local static: a product's use_device() and
// register_modules() may run in static initialisation (melodee-move's do), before or after this file's.
Device& current() {
    static Device made = [] {
        Device d;
        d.data_root = d.modules_root = d.code_root = d.held_back = nowhere;
        d.stage = where_it_is;
        d.unstage = nothing_to_undo;
        d.send_midi = refused;
        d.midi_sent = none_sent;
        d.light = d.knob_light = no_light;
        d.reader_on = off;
        d.lock_code = d.prefault_stack = nothing;
        return d;
    }();
    return made;
}

bool given_one = false; // set before any thread starts

} // namespace

void use_device(const Device& given) {
    given_one = true;
    Device& d = current();
    d.tag = given.tag && *given.tag ? given.tag : "SCHWUNG";
    d.data_root = given.data_root ? given.data_root : nowhere;
    d.modules_root = given.modules_root ? given.modules_root : nowhere;
    d.code_root = given.code_root ? given.code_root : nowhere;
    d.held_back = given.held_back ? given.held_back : nowhere; // none: they may
    d.stage = given.stage ? given.stage : where_it_is;
    d.unstage = given.unstage ? given.unstage : nothing_to_undo;
    d.send_midi = given.send_midi ? given.send_midi : refused;
    d.midi_sent = given.midi_sent ? given.midi_sent : none_sent;
    d.light = given.light ? given.light : no_light;
    d.knob_light = given.knob_light ? given.knob_light : d.light; // a ring as a pad, unless told otherwise
    d.reader_on = given.reader_on ? given.reader_on : off;
    d.lock_code = given.lock_code ? given.lock_code : nothing;
    d.prefault_stack = given.prefault_stack ? given.prefault_stack : nothing;
    d.midi_fx = given.midi_fx;
    d.sounds_clocked = given.sounds_clocked;
}

const Device& device() { return current(); }

bool device_given() { return given_one; }

std::string schwung_path(const std::string& path) {
    const std::string folder = schwung_folder;
    if (path.compare(0, folder.size(), folder) != 0 || (path.size() > folder.size() && path[folder.size()] != '/')) return path;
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
