// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/device.h"
#include <string>

// Schwung's modules on the MPC Sample (device.h). They live on the card, in Melodee/Schwung: modules/<kind>/<id>, with
// presets and the manager's cache beside modules. Modules name /data/UserData/schwung in their code: there Melodee
// shows a folder in RAM, the view (run_folder/view), in a mount namespace of its own (private_view.h). In the view
// modules, presets and every other entry of the card's folder are links to the card, so it holds no reference to the
// card and lending the card lets go of it as before; shared/, shadow/ and host/ are links to Schwung's screen code,
// carried in the binary (tools/schwung_pack.py) and unpacked into run_folder/root the first time it is wanted. The
// card is noexec: a module's libraries and programs run from a copy in RAM (run_folder/stage/<n>), the rest of its
// folder linked to the card.
namespace schwung {

constexpr const char* run_folder = "/run/melodee-schwung"; // MELODEE_SCHWUNG_RUN in the tests

// main(), before the app and before show_at() (one thread): the MPC's device used, Schwung's modules registered as a
// plug-in kind and the view made. False, nothing done, in a build that does not carry Schwung's code for the MPC
// (every product's main() calls it: only Melodee's own Makefile links that code in, not melodee-move's or the
// Brick's), or where a product gave its own device first (melodee-move's Move): that one stays. Its modules load only
// while the view is shown at Schwung's folder (Device::held_back); until then each is listed with why it cannot.
bool use_mpc();
// What show_at() shows at schwung_folder.
std::string view_folder();
// The service thread, each time it changes: the card's top folder, empty with no card or the card lent. The view's
// links to the card are made again for it (none without). Nothing where the MPC's device is not the one in use.
void set_card(const std::string& top);
// "<card>/Melodee/Schwung", empty without a card. Any thread.
std::string card_folder();
// Where the view must be shown for a module to load: schwung_folder; the tests, where they cannot show it, name the
// view itself.
void set_view_place(const std::string& place);
// The device use_mpc() gives use_device() (the tests give it themselves).
Device mpc_device();

} // namespace schwung
