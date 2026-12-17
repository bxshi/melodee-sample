// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/catalog.h"
#include <atomic>
#include <functional>
#include <string>
#include <vector>

// Schwung's modules on the card: what is installed, in which order a module and those it needs install, and
// installing, updating and removing one, each a step the card can lose power after. Only under `modules_root`
// (<card>/Melodee/Schwung/modules): a module is <modules_root>/<kind folder>/<id>, and the work in progress is in
// <modules_root>/.installing, which no kind folder holds, so scan_modules() never takes it for a module. The manager's
// thread, one call at a time, never the audio thread.
//
// A new version is unpacked beside the old one (.installing/unpack/<one per install>), checked, marked, and swapped in
// whole: the old folder is set aside, the new one put in its place, then what the user keeps in the old one
// (config.json, secrets/, and every file the new version does not ship: banks, ROMs, MIDI files) moved into it and the
// rest of the old one removed. After the two renames of the swap, install_archive() leaves the rest to
// finish_interrupted(), which does it the same way after a cut: one path, proved once. MELODEE_SCHWUNG_CUT=<step> (the
// tests) ends the process at a step, as a pulled card or a power cut would: unpacked, added, kept, versioned, marked, aside,
// placed, listed, carrying, carried, dropping, finishing, taken (a removal); removing:<n> once the n-th entry of what
// it removes is gone (removing:<n>:reverse takes each folder's entries last name first).
//
// Nothing is removed on a guess. exFAT keeps no journal: a power cut inside one rename can leave both names, sharing
// what they hold (removing one frees what the other holds), or neither. So:
// - A new version is marked (.melodee-new, sealed with a hash so a damaged one is never taken for one) once all of it
//   is on the card, before it is placed; a module is marked (.melodee-gone) before it is set apart to be removed. An
//   old or unplaced copy is removed only where the folder at the place a torn rename would leave its twin is proven
//   another one (their markers differ); each marker goes once its change is done and every rename is on the card.
//   Each marker, and the carry list below, is written through: on the card whole before it is named.
// - A removal cut at any entry leaves what still calls for it: an unplaced version's marker goes first (what is left is
//   unmarked, or has no module.json: no module), a removal's marker last (what is left is marked, or empty); an old
//   version put back is on the card before the unplaced new one is removed.
// - The old version's carry list (.melodee-carry) is written into it, whole, before anything is carried, and removed
//   last: a listed name found in both folders or in neither is a torn rename. No list in an aside that holds anything
//   else proves its carry never began.
// - An ordinary cut never ends held. What is in doubt (a torn rename, a damaged marker or list, a file where the other
//   version has a folder) is renamed into .installing/held/<id>; nothing is removed, and every install or removal of
//   that id is refused, saying to copy the user's own files out of the held folder (hidden in Finder and Explorer),
//   check that card on a computer, delete the folder, then install it again (files two names shared may be damaged).
//   What could not be finished refuses that id only; a part of the card that cannot be read, every install.
// What a Mac leaves in .installing (.DS_Store and ._ files, .Trashes, .fseventsd and Spotlight folders) is never the
// installer's and blocks nothing: its files are removed, its folders left.
// A listing that cannot be read whole is never taken for all there is. Kind folders and .installing are never
// followed through a link. A module's top may not ship a name starting ".melodee-": the archive is refused.
namespace schwung {

// What a module's settings-schema.json asks the user for, as Schwung Manager shows it: each item of type "password" (an
// API key, a token), typed on the page and kept in <folder>/secrets/<key>.txt, which the module reads; never shown
// again. Other types are not offered.
struct Setting {
    std::string key, label, help, url; // url: an https:// page where one is made (help_url), else empty
    bool set = false;                  // its file is there, and not empty
};
struct Installed {
    std::string id, name, version, type, folder, installed_at;
    std::vector<std::string> needs;
    bool lacks_python = false; // one that gets a Python of its own (python.h) without it: installed by an earlier Melodee
    std::vector<Setting> settings;
};
std::vector<Setting> settings_of(const std::string& folder);
// <folder>/secrets/<key>.txt written whole (mode 0600), or deleted where `value` is empty, for a key settings_of()
// lists; refused (with why) for any other key, or a value over 1 KB or with a line break or control character in it.
// Spaces at its ends are not kept.
bool set_secret(const std::string& folder, const std::string& key, const std::string& value, std::string& why);
// Each module in the kind folders (one with a module.json naming its id), by id; `folder` its path. What only the
// catalog knows (`needs`, `installed_at`) is empty until from_catalog().
std::vector<Installed> installed_in(const std::string& modules_root);
// What the catalog says of what is installed (Schwung asks the catalog what a module needs and the card what is
// there): each one's requires_modules, and when its version was published (published_at()).
void from_catalog(const Catalog& catalog, std::vector<Installed>& installed);
// Needed modules first, each once, followed most_needs deep at the most. False with `why` naming what is missing, not
// for the MPC, or too deep.
bool install_order(const Catalog&, const std::string& id, const std::vector<Installed>&, std::vector<std::string>& order, std::string& why);
std::vector<std::string> needing(const std::string& id, const std::vector<Installed>&); // installed modules that need it

// Unpacks beside, checks module.json (id, type), keeps config.json and secrets/, sets the version, swaps. `id` empty:
// the archive's own. `version` empty: module.json's own is kept. `stop` set while unpacking: false ("stopped"), the
// card left as it is for finish_interrupted(); once the swap has begun it is finished. Schwung/modules is made only in
// the card's Melodee folder (<modules_root>/../..): without it, "no card", as where a card that has gone was mounted
// is the MPC's own storage. Refused where the folder for the id holds another module's module.json, where another
// name is the same one on the card (case), where the module ships a name the installer keeps, or where a change of
// the id is held or not finished. True with `why` set: installed, and part of the old version held or not finished.
// `add`, where given: what is added to the module once it is unpacked and checked, before anything of the user's is
// kept in it and before it is marked (a module's Python: manager.h), given its id and its unpacked folder; false with
// `why` refuses the install (`stop` set: left as a stopped unpack is), so the module and what is added come together
// or not at all.
using AddToModule = std::function<bool(const std::string& id, const std::string& folder, std::string& why)>;
bool install_archive(const std::string& archive, const std::string& modules_root, const std::string& id, const std::string& version,
                     std::string& installed_id, std::string& why, const std::atomic<bool>* stop = nullptr,
                     const AddToModule& add = {});
bool remove_module(const std::string& modules_root, const std::string& id, std::string& why); // refused as install is
// At a card's arrival, and before each install and removal: an unplaced version removed (or put in place where it is
// marked whole and no version of it is left), an old version put back when the new one is not in place or settled with
// it when it is, a removal finished; what is in doubt held.
void finish_interrupted(const std::string& modules_root);

} // namespace schwung
