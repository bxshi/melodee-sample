// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "drivers/platform.h"
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

// /data/UserData as Melodee alone sees it (mpc_device.h): modules name /data/UserData/schwung in their code, and
// folders beside it (UserLibrary, breakbeat-samples), and on the MPC that folder is internal storage, another app's or
// not there at all. In a mount namespace of Melodee's own a folder in RAM (the view) is seen there instead, as a
// whole: Schwung's folder in it a folder in RAM too, every other entry of either a link to the card. Nothing under it
// on the disk is read, written, moved or made: what another app left there stays as it was, unseen here, and what a
// module makes anew in the view (a name the card has not) is in RAM, gone when Melodee starts again. The rest is the
// device's as before: what Melodee and the programs it starts write anywhere else on /data reaches the disk (each
// entry at the top of a covered folder a mount of its own: a rename between two of them would fail, and Melodee makes
// none), and a card mounted or unmounted (lent to a computer through edisksd) on either side is so on the other, as
// the mounts that hold / and /media stay shared.
namespace schwung {

// Main thread, before the first thread starts (a namespace is the calling thread's). `view` is what the process sees
// at `place` from then on. Its mount alone is made private (/data on the MPC), so what is mounted there now reaches no
// other program. Where `place` is not there, a tmpfs takes the place of the folder above it that is (/data, on most
// MPCs), each of its entries bound back in from below, and `place` made in it; it is read only after, so nothing
// written there is lost in RAM unseen. False with `why`, nothing changed and the process still in the namespace it
// started in: the mounts are not shared (a card lent would stay mounted on one side), `place` is not on a mount of its
// own, other threads run, the namespace is refused, or a step after it fails. `place` on a card (under /media) is
// refused: its mount made private would stay mounted here when the card is lent.
bool show_at(const std::string& view, const std::string& place, std::string& why);

// With the folder above covered (most MPCs have no /data/UserData: the tmpfs is at /data), what Melodee does there is
// as it was without it, through these two; elsewhere and before show_at() they are create_directories() and the list
// as it is. Any thread.
//
// create_directories(), with a folder at the top of the covered folder that is not there (/data/TempProjects, the
// autosave's, gone after a reset) made on the disk as mkdir() makes it, and seen from then on: where Melodee makes a
// folder that may be on internal storage. True: one was made.
bool make_folders(const std::filesystem::path& path, std::error_code& error);
// Platform::storage()'s list, the covered folder's figures (/data's free and total space) the disk's, not the tmpfs's.
std::vector<StorageSpace> as_on_disk(std::vector<StorageSpace> spaces);

// What is in the view. Only links lead out of it, so it never holds the card: lending it lets go of it as before.
//
// As Melodee starts (main thread, before show_at()): the view emptied, as what was in it is from an earlier run (names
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
// knows nothing of usb0. In Melodee's mount namespace alone (show_at() made it), while `servers` are given ("a,b", the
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
