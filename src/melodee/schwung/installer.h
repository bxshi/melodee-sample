// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/catalog.h"
#include <atomic>
#include <string>
#include <vector>

// Schwung's modules on the card: what is installed, in which order a module and those it needs install, and
// installing, updating and removing one, each a step the card can lose power after. Only under `modules_root`
// (<card>/Melodee/Schwung/modules): a module is <modules_root>/<kind folder>/<id>, and the work in progress is in
// <modules_root>/.installing, which no kind folder holds, so scan_modules() never takes it for a module. The manager's
// thread, one call at a time, never the audio thread.
//
// A new version is unpacked beside the old one, checked, and swapped in whole: the old folder is set aside, the new
// one put in its place, then what the user keeps in the old one (config.json, secrets/, and every file the new
// version does not ship: banks, ROMs, MIDI files) moved into it. finish_interrupted() completes or undoes what a cut
// left. MELODEE_SCHWUNG_CUT=<step> (the tests) ends the process at a step of it, as a pulled card or a power cut
// would: unpacked, kept, versioned, aside, placed, carrying, carried, taken (a removal), finishing.
//
// Nothing is removed on a guess. exFAT keeps no journal: a power cut inside a rename can leave the folder under both
// names, sharing its contents, and removing one removes the other's. So a new version carries a marker (.melodee-new)
// before it is placed, and a module one (.melodee-gone) before it is set apart to be removed; an old version is
// removed only once the live folder is proven another one (its marker in it, not in the old one), and each marker
// goes once its change is done. In doubt, or where the old version's files clash with the new one's (a file where
// the other has a folder), both are left and the old one is moved to .installing/held/<id>: every install or removal
// of that id is then refused, saying which card to check on a computer, until a person deletes it. A listing that
// cannot be read whole (a card going) is never taken for all there is. Kind folders and .installing are never
// followed through a link.
namespace schwung {

struct Installed { std::string id, name, version, type, folder, installed_at; std::vector<std::string> needs; };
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
// name is the same one on the card (case), or where the id is held. True with `why` set: installed, and what of the
// old version could not be carried over is held.
bool install_archive(const std::string& archive, const std::string& modules_root, const std::string& id, const std::string& version,
                     std::string& installed_id, std::string& why, const std::atomic<bool>* stop = nullptr);
bool remove_module(const std::string& modules_root, const std::string& id, std::string& why); // refused as install is
// At a card's arrival, and before each install and removal: half-made folders gone, an old version put back when the
// new one is not in place or settled with it when it is, a removal finished; what is in doubt held.
void finish_interrupted(const std::string& modules_root);

} // namespace schwung
