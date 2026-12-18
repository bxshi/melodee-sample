// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/device.h"
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

// Schwung's modules on the MPC Sample (device.h). They live on the card, in Melodee/Schwung: modules/<kind>/<id>, with
// presets, the manager's cache and the folders modules keep their data in (cache, config, surge-config ...) beside
// modules, and in UserData what modules keep beside Schwung's folder (UserLibrary, breakbeat-samples, pianoteq ...).
// Modules name /data/UserData/schwung in their code, and those folders beside it:
// at /data/UserData Melodee shows a folder in RAM, the view (run_folder/view), in a mount namespace of its own
// (private_view.h), and nothing of what is really there is seen or used. In the view Schwung's folder (schwung, in RAM)
// holds links to modules, presets, the data folders and every other entry of the card's folder; beside it UserLibrary,
// breakbeat-samples, the others modules name and every other entry of the card's UserData are links to the card
// (private_view.h show_card()). So it holds no reference to the card, and lending
// the card lets go of it as before. shared/, shadow/ and host/ in Schwung's folder are links to Schwung's screen code,
// carried in the binary (tools/schwung_pack.py) and unpacked into run_folder/root the first time it is wanted. The
// card is noexec: a module's libraries and programs run from a copy in RAM (run_folder/stage/<n>), the rest of its
// folder linked to the card.
namespace schwung {

constexpr const char* run_folder = "/run/melodee-schwung"; // MELODEE_SCHWUNG_RUN in the tests
// Where the memory free for a module's copy in RAM is read (MemAvailable): MELODEE_SCHWUNG_MEMINFO in the tests.
constexpr const char* meminfo_file = "/proc/meminfo";
// What a module's copy leaves free of that: it is laid out only where MemAvailable is at least what it copies and this
// (with Melodee running the MPC has about 1.28 GB available, so Webstream's 390 MB with its Python fits); unreadable,
// /run's room alone.
constexpr uintmax_t memory_reserve = uintmax_t(300) << 20;
// MemAvailable (meminfo_file), in bytes; false where it cannot be read.
inline bool memory_available(uintmax_t& bytes) {
    const char* given = std::getenv("MELODEE_SCHWUNG_MEMINFO");
    std::ifstream in(given && *given ? given : meminfo_file);
    std::string name, rest;
    uintmax_t kb = 0;
    while (in >> name >> kb) {
        if (name == "MemAvailable:") {
            bytes = kb * 1024;
            return true;
        }
        std::getline(in, rest);
    }
    return false;
}
// The rule for anything Melodee puts in RAM for a module (a module's copy, mpc_device.cpp stage(); its Python as it is
// prepared, python.h): `bytes` more in `folder` (a tmpfs) leave room there for them and 16 MB, and MemAvailable at
// least them and memory_reserve. MemAvailable unreadable: the room alone. A copy that left the MPC too little would end
// Melodee.
inline bool fits_in_memory(const std::string& folder, uintmax_t bytes) {
    std::error_code e;
    const auto room = std::filesystem::space(folder, e);
    uintmax_t available = 0;
    if (!e && room.available < bytes + (uintmax_t(16) << 20)) return false;
    return !(memory_available(available) && available < bytes + memory_reserve);
}
// Where the view is shown: the folder schwung_folder is in, as modules name folders beside it too.
constexpr const char* view_at = "/data/UserData";

// main(), before the app and before show_at() (one thread): the MPC's device used, Schwung's modules registered as a
// plug-in kind and the view made (make_view(): what an earlier run left in it gone). False, nothing done, in a build
// that does not carry Schwung's code for the MPC (every product's main() calls it: only Melodee's own Makefile links
// that code in, not melodee-move's or the Brick's), or where a product gave its own device first (melodee-move's
// Move): that one stays. Its modules load only while the view is shown at view_at (Device::held_back); until then
// each is listed with why it cannot.
bool use_mpc();
// What show_at() shows at view_at.
std::string view_folder();
// One thread, each time it changes (the manager's, manager.h set_view(), where it runs; else the service thread): the
// card's top folder, empty with no card or the card lent. The view's
// links to the card are made again for it (none without; show_card()); the card not read whole, again when the same
// card is given again. Nothing is made on the card: what modules want there is made when one is
// loaded from it. Nothing where the MPC's device is not the one in use.
void set_card(const std::string& top);
// "<card>/Melodee/Schwung", empty without a card. Any thread.
std::string card_folder();
// The service thread, each pass: the name servers of the lease held on the computer's shared internet ("a,b", empty
// none: net/usb_lease.h UsbLease::dns()), shown to modules in place of the file /etc/resolv.conf leads to (connman's,
// naming a resolver on localhost alone), in Melodee's namespace alone (private_view.h show_name_servers()); none, the
// system's file as it is. What cannot be done is said in the log once. Nothing where the MPC's device is not the one
// in use.
void give_name_servers(const std::string& servers);
// Where the view must be shown for a module to load: view_at; the tests, where they cannot show it, name the view
// itself.
void set_view_place(const std::string& place);
// main(), when show_at() fails: its reason, added to the message each module is listed with ("Schwung's folder is not
// set up: <why>"), so the module's row says why.
void set_view_failure(const std::string& why);
// The device use_mpc() gives use_device() (the tests give it themselves).
Device mpc_device();

} // namespace schwung
