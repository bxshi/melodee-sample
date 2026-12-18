// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <filesystem>
#include <string>
#include <system_error>

// The view: a folder in RAM (mpc_device.h view_folder()) holding Schwung's folder and links to the card's folders,
// where modules' paths lead (mpc_device.h user_data_alias: /data/UserData in their code is rewritten to it). Nothing of
// it is at /data: internal storage is never covered, linked, read or written for modules.
namespace schwung {

// Main thread, before the first thread starts (a namespace is the calling thread's): Melodee in a mount namespace of its
// own, for show_name_servers() alone. Nothing is mounted by this. False with `why`, nothing changed: the mounts are not
// shared (a card lent would stay mounted on one side), other threads run, or the namespace is refused.
bool enter_own_namespace(std::string& why);

// What is in the view. Only links lead out of it, so it never holds the card: lending it lets go of it as before.
//
// As Melodee starts (main thread, before enter_own_namespace()): the view emptied, as what was in it is from an earlier run (names
// a module made in RAM, links to a card; links removed as themselves, never followed), and Schwung's folder made in it
// (schwung, in RAM) with its code's shared/, shadow/ and host/ in it, links to those of `code` (there or not yet), and
// beside it move-anything, a link to it (Schwung's folder by its old name, as some modules name it). False with `why`.
bool make_view(const std::string& view, const std::string& code, std::string& why);
// The view's links to a card, made again each time it changes (the service thread, while it may be shown): in
// Schwung's folder one to each entry of the card's Schwung folder `card` ("<card>/Melodee/Schwung") but UserData, and
// beside it one to each entry of the card's UserData (<card>/Melodee/Schwung/UserData) but schwung and move-anything.
// What Schwung and its modules keep there by name leads to the card whether it holds it or not (private_view.cpp
// lists them): in Schwung's folder modules, presets and the folders and files modules keep their data in (cache,
// config, surge-config, forge_kits.dat ...), beside it UserLibrary, pianoteq, war_bells_presets and
// war_bells_loop.wav; the folders among them make_card_folders() makes, a file the module makes through its link.
// breakbeat-samples, where Breakbeat makes links each time it starts (the card can hold none), is a folder in RAM in
// the view, with a link to each entry of the card's (UserData/breakbeat-samples, made as the others are) and the
// module's own links, which stay till Melodee starts again. `card` empty (none in, or lent): none. Links to a card no longer there go; what a
// module made in the view under a name that leads to the card now gives way to it; the rest stays. Schwung's folder
// made a link or a file by a module is a folder in RAM again first, with `code`'s links: nothing done in it reaches
// what it led to. False: the card not read whole (going while it is read), and then no link removed: to be tried
// again with the same card. A link or Schwung's folder not made is said in the log, and tried again with the next
// card (not at once: that would fail and be said again).
bool show_card(const std::string& view, const std::string& card, const std::string& code);
// The card's folders the view's fixed links lead to, made in its Schwung folder `card` (those beside Schwung's folder
// in UserData), each in the folder above it as it is: when a module is loaded from the card, so a card without one gets
// none, and a card gone meanwhile (its mount point left empty) gets none either. Each is tried; false with the first
// failure in `error`.
bool make_card_folders(const std::string& card, std::error_code& error);

// The name servers a module's lookups go to. getaddrinfo(), and the programs a module starts, read /etc/resolv.conf,
// and on the MPC it leads to connman's file in /run, which names a resolver on localhost alone (::1, 127.0.0.1) that
// knows nothing of usb0. In Melodee's mount namespace alone (enter_own_namespace() made it), while `servers` are given ("a,b", the
// lease's, as UsbLease::dns() gives them; IPv4 addresses, three at the most), `own` (a file of Melodee's in RAM) naming
// them is shown in place of the file `resolver` leads to, read only; changed servers are written into it in place, at
// one length (a lookup never finds it empty or short), and only when they change.
// Given none (no lease, or it went), that file is seen again as it is. Nothing of the system's changes: the mount that
// holds that file is made a slave here first, so what is mounted on it here reaches no other program (theirs still
// reach Melodee), and none is made there. The file connman replaces (a rename takes the one shown with it) is shown on
// again at the next call. glibc reads the file again at a lookup once it changed, so a module running before sees the
// names from its next lookup; c-ares (and resolvers like it) read it when a channel is made, so one made before keeps
// what it read until it makes another. The service thread (one thread). False with `why`, nothing shown: not in a
// namespace of Melodee's own, a server that is not one, `resolver` leading to nothing (connman's not written yet: tried
// again at a call a second later), or to a file on /, /media or the view's mount (not on a mount of its own), or a step
// refused.
bool show_name_servers(const std::string& servers, std::string& why, const std::string& resolver, const std::string& own);

} // namespace schwung
