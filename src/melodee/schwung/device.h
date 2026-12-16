// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>
#include <string>

// What the module host (Schwung's modules in Melodee, melodee/schwung/) needs of the device it runs on, as functions a
// product fills in before the app starts, never an #ifdef: where Schwung's folders are, where a module's library is
// opened from, where its MIDI out goes, what Schwung's light colours are there, whether the screen reader is on, and
// the memory a realtime thread wants locked. melodee-move fills it in for the Move (its src/hooks/schwung_modules.cpp),
// then registers the plug-in kind (module_plugin.h).
namespace schwung {

struct ModuleInfo; // module_host.h

struct Device {
    const char* tag = "SCHWUNG";             // as the picker shows it (the Move: "MOVE")
    // Schwung's folder, as modules name it (schwung_folder) and where its own files are (its presets, module lists,
    // settings): every path under schwung_folder but its code leads here. Empty: schwung_folder itself, nothing moved.
    std::string (*data_root)() = nullptr;
    std::string (*modules_root)() = nullptr; // sound_generators/, audio_fx/, midi_fx/ are in it. Empty: no module
    // shared/, shadow/ and host/ (Schwung's screen code and font): schwung_folder's lead here. Empty: none (their paths
    // left as named), and a module's pages are not shown.
    std::string (*code_root)() = nullptr;
    // Why no module may be opened now ("" when they may): each is still listed, with this as why it cannot load, and
    // no library is opened while it says so. The MPC's: while its view is not shown where modules name Schwung's
    // folder (mpc_device.h), as their own paths would reach internal storage.
    std::string (*held_back)() = nullptr;
    // Opened elsewhere than where it is: `library` is what dlopen() gets, `folder` what the module is told is its own.
    // Null: where it is. False with `why`: not opened. Each `library` staged is handed back once with unstage(): when
    // the module did not load after all, or when it is closed. The library itself stays open (never dlclose()d: a
    // module may own threads), so only what is beside it may go then.
    bool (*stage)(const ModuleInfo& module, std::string& library, std::string& folder, std::string& why) = nullptr;
    void (*unstage)(const std::string& library) = nullptr;
    // A module's MIDI out (any thread): one message of `size` bytes, on the USB-MIDI cable the module named. Non-zero
    // when taken; the default refuses it.
    int (*send_midi)(const uint8_t* bytes, int size, int cable) = nullptr;
    uint64_t (*midi_sent)() = nullptr;       // for report(): what modules sent out so far
    // A Move LED colour (Schwung's palette, 0-127) as 0xRRGGBB, for a pad Schwung's keyboard lights; light_none (the
    // default): left to Melodee.
    uint32_t (*light)(int palette) = nullptr;
    uint32_t (*knob_light)(int palette) = nullptr; // the same for a knob's ring; the default: light()'s
    bool (*reader_on)() = nullptr;           // the screen reader on: Schwung's pages lay their lists out for it
    void (*lock_code)() = nullptr;           // after a dlopen()
    void (*prefault_stack)() = nullptr;      // first on a thread that renders
    // The app puts Schwung's MIDI effects in a track's MIDI FX slots (the MPC's): they are listed for them. Off (the
    // Move's, which shows no MIDI FX): none is listed.
    bool midi_fx = false;
    // Sound generators are played Move's clock and transport as Schwung's MIDI effects are (midi_fx.h: Start, Continue
    // and Stop as the play head starts and stops, the clock's 24 pulses a quarter while it plays), through on_midi,
    // before the block they fall in is made: Breakbeat plays its breaks from them alone. Off (the Move's): none.
    bool sounds_clocked = false;
    // Modules are kept on a card the app shows them through (the MPC's, mpc_device.h set_card()): Melodee fetches and
    // installs them there itself (manager.h). Off (the Move's, where Schwung Manager does): Melodee's manager is never
    // started.
    bool on_card = false;
    // The interface a computer plugged in may share its internet on (the MPC's usb0: melodee/net/usb_lease.h), asked
    // by the manager when a fetch fails for the network's sake. Null (the Move's): none asked, nothing added.
    const char* shared_internet = nullptr;
};
constexpr uint32_t light_none = 0xffffffffu; // as melodee::ScreenLights::none

// Before the app starts (one thread); every thread reads it after. A null function keeps the default, which does
// nothing.
void use_device(const Device& device);
const Device& device(); // every function set
bool device_given();    // whether use_device() was called: a product gave its own (melodee-move's Move)

// Schwung's folder, as its code and its modules name it.
constexpr const char* schwung_folder = "/data/UserData/schwung";
// A path as Schwung names it, where it is on this device: under schwung_folder, shared/, shadow/ and host/ lead to
// code_root() and the rest to data_root() (each where it is set); any other path as it is.
std::string schwung_path(const std::string& path);

} // namespace schwung
