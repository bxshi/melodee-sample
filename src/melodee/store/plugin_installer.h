// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/store/list.h"
#include <atomic>
#include <cstdint>
#include <map>
#include <string>

// The list's plug-ins on the card: what is there, and installing, updating and removing one, each a step the card can
// lose power after. `card` is the card's top folder: plug-ins are in <card>/Melodee/Plugins, their companion panels in
// <card>/Melodee/Plugin Screens. Both are made where missing, never Melodee itself or anything above it: a card that
// has gone leaves its mount point, the MPC's own storage. One thread, one call at a time, never the audio thread.
//
// The work is done in Melodee/Plugins/.melodee-store (a dot first: the plug-in picker passes it by):
//   new/<id>, new/<id>.panel    the new version and its panel, unpacked; its own names until they are moved into place
//   old/<id>, old/<id>.panel    what they replace, or what is being removed
//   <id>.json                   the note: which folders the change is of. There from before the first rename until
//                               the change is done, so a new/<id> no note names was never moved, and can go.
// Each step is on the card (syncfs) before the next relies on it. A change is of two folders, the plug-in's and its
// panel's, and is made by renames: the panel's old folder aside, the plug-in's old folder aside, the new plug-in into
// place, the new panel into place. The plug-in's own folder going aside is the point of no return: a change cut before
// it is undone, one cut after it is finished, by finish_interrupted(). The install itself ends through the same code.
//
// Which files are the plug-in's: an install writes .melodee-files into its folder, before the folder is moved into place:
// the id and the files it put there, sealed with their SHA-256 (a damaged one counts as none). Files in entry.keep's
// folders are not in it: they are the user's. Every other file there is taken for the user's own, and stays.
// A removal that leaves files of the user's leaves a record naming none: no plug-in is there, and the next install takes
// the folder over with all that is in it.
//
// exFAT keeps no journal: a power cut inside a rename can leave a folder under both names, sharing what it holds
// (removing one damages the other), or under neither. So a file .melodee-change, holding the note's token, is in the
// new folder before it is moved into place, and in a folder being removed before it is set aside: two folders are
// known to be two, and the old one removed, only where one has it and the other has not. What cannot be told apart (a
// rename torn, a plug-in copied there by hand after a cut, a note that cannot be read) is left as it is, nothing
// removed, and every change of that plug-in is refused, `why` saying what to do; other plug-ins are not held up.
//
// MELODEE_STORE_CUT=<step> (the tests) ends the process at a step, as a pulled card would: unpacked, kept, noted,
// panel-aside, aside, placed, panel, dropped, unmarked; removing:<n> once the n-th entry it removes is gone
// (removing:<n>:reverse takes each folder's entries last name first). failing:aside: the card takes nothing more
// there.
namespace store {

enum class OnCard : uint8_t { Absent, Same, Other }; // Other: there, not this version's library
struct Placed {
    OnCard state = OnCard::Absent;
    std::string folder;    // absolute; empty where Absent
    bool recorded = false; // .melodee-files there says which files are the plug-in's
};
// The plug-in's copy on the card: at entry.folder, else directly in Plugins under its last name (copied there by
// hand). A folder is the plug-in's only where it has a whole record of this id, or a file at entry.library.path's
// place below it. Same: that file has the entry's size and SHA-256 (read only where the size is right). Other: it has
// not. Absent: no such folder; what remove_plugin() leaves (a record naming no file) is none, nor is a folder of
// others' plug-ins.
// `sums`, where given: the libraries' SHA-256 kept from one call to the next by path, size and time written, so a file
// that has not changed is not read again. The caller's, of one card: emptied for another.
struct Sum {
    uint64_t size = 0;
    int64_t written = 0;
    std::string sha256;
};
using Sums = std::map<std::string, Sum>;
Placed placed(const std::string& card, const Entry& entry, Sums* sums = nullptr);

// Installs or updates the plug-in from `zip`, whose SHA-256 the caller has checked. An update goes where placed()
// finds the copy; a new install at entry.folder, taking over the folder a removal left there, every file in it
// carried as an update's are. The zip's layout is plugin_files.h unzip_plugins()'s: one top folder, else a folder
// named for the zip (the release's name, as in entry.url), a Mac's extras left out; it must come to the last name of
// entry.folder. From the copy there into the new one are copied each entry.keep folder, whole, in place of what the
// zip has of it, and every other file the zip does not ship, but those the old copy's record names: without a record
// all of them, the old version's own too.
// Refused, with `why`, and what is on the card untouched: an entry of the zip that is a link, has an absolute path,
// "..", a name exFAT cannot hold or one starting ".melodee-", or is there twice; a zip without entry.library.path, or
// with another library than the entry's; less room than the plug-in takes (entry.card at the least), what is copied
// over, and 64 MiB; a folder there that is not the plug-in's and holds files that are not in `keep`; a file there
// where the zip has a folder, or the other way round; a .melodee-files there that cannot be read; a change of the
// plug-in left in doubt; a file in the plug-in's folder written, added or gone since the install looked there first,
// seen once the folders are its to move.
// `panels`: the panels' zip, empty for none; only entry.panel's folder of it is used, in place of one already there.
// The folders are moved with melodee::plugin_folders held (plugin/plugin_folders.h), waited for once all is unpacked.
// `stop` set before the first rename, or during that wait: false, `why` "stopped", and what was unpacked is left for finish_interrupted()
// (the card may be going). After it, the change is finished.
// True with `why` set: the plug-in is in, and its panel is missing or still the old one, or the change could not be finished.
bool install_plugin(const std::string& card, const Entry& entry, const std::string& zip, const std::string& panels,
                    const std::atomic<bool>& stop, std::string& why);

// Removes the copy placed() finds, and the entry's panel. entry.keep folders with files in them stay and, where the
// copy is `recorded`, so does every file the record does not name. Without a record all but `keep` goes: the question
// before it is to say that files added to the folder go too. `all_go`: it did; false, it said they stay, and a copy
// without a record by now is refused ("the card changed"). What stays is put in place as an update is, a folder of
// copies (it needs that room on the card, and 4 MiB); empty folders go, also the one the plug-in was in
// (GreasyCratez). Refused where the record is there and cannot be read. True with `why` as install_plugin().
// melodee::plugin_folders is held throughout; `stop` set while it is waited for: false, `why` "stopped".
bool remove_plugin(const std::string& card, const Entry& entry, std::string& why, const std::atomic<bool>* stop = nullptr, bool all_go = true);

// Finishes or undoes what a cut or a stop left (above). At a card's arrival; install_plugin() and remove_plugin() call
// it first. Safe without a card, and again at any time no install runs. True where there was something of one.
// Holds melodee::plugin_folders; `stop` set while it is waited for: nothing is done, and it is false.
bool finish_interrupted(const std::string& card, const std::atomic<bool>* stop = nullptr);

} // namespace store
