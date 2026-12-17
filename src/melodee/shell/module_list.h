// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/manager_state.h"
#include "melodee/shell/ui_state.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// GET MORE's list (pages/modules_page.cpp, shell/module_jobs.cpp): which of Schwung's modules it shows for the picker's
// slot, what B3 does on one, and the words for each, from the manager's state (schwung/manager_state.h) as the web
// page's Get more tab words the same facts (src/melodee/web/static/modules.js). The same for Ellic Studio's plug-in list
// (store/store.h), whose state says which it is (ManagerState::plugin_list): its plug-ins are the "modules" here, with
// words and groups of their own. No drawing: the page draws them, and the checks read them.
namespace melodee {

// The kind of module a slot takes: 0 synths (a PLUGIN track's instrument), 1 audio FX (a chain's slot), 2 MIDI FX.
unsigned module_kind_of(UiState::PluginTarget target);
const char* module_kind_type(unsigned kind);   // as the catalog says it: sound_generator, audio_fx, midi_fx
const char* module_kind_folder(unsigned kind); // where it goes in the modules folder: sound_generators, audio_fx, midi_fx
const char* module_kind_name(unsigned kind);   // as the picker's Schwung folder names it: Synths, Audio FX, MIDI FX
const char* plugin_kind_name(unsigned kind);   // the plug-in list's, on its Get more row: Instruments, Effects

// Where the two differ in words: Schwung's catalog of modules, Ellic Studio's list of plug-ins.
struct CatalogWords { const char *list, *things; }; // "catalog", "modules"; "list", "plug-ins"
const CatalogWords& catalog_words(bool plugin_list);

// The plug-in list's groups (ModuleState::subcategory), in the order it first names them: UiState::modules_group is a
// place here from 1, 0 the top. Schwung's catalog has none (its subcategories are not shown).
std::vector<std::string> module_groups(const schwung::ManagerState& state);

// The rows for `kind`, places in `state.modules`: the kind's, installed ones too, in the catalog's order (one installed
// from a file after them), then those that run in no slot of Melodee's at all (Move only, and a kind Melodee does not
// host), each list ending with them, so what the catalog has that will not run here says so wherever one looks. Of the
// plug-in list: those of the group, at the top those of none.
std::vector<unsigned> module_rows(const schwung::ManagerState& state, unsigned kind, unsigned group = 0);
// The rows after them at the top: a folder for each group holding any of the kind, and how many.
struct ModuleFolder { unsigned group = 0; std::string name; unsigned holds = 0; };
std::vector<ModuleFolder> module_folders(const schwung::ManagerState& state, unsigned kind, unsigned group = 0);

// What B3 does on a module: installs it, updates it, installs it again (its Python missing), or loads it into the slot.
// None: it runs only on the Move or not here, or its job is under way or queued. A plug-in that is to be installed again
// (its panel missing) plays as it is: LOAD in the list, INSTALL AGAIN once `opened` (Push), beside the reason.
enum class ModuleKey : uint8_t { None, Install, Update, Again, Load };
ModuleKey module_key(const schwung::ManagerState& state, const schwung::ModuleState& module, bool opened = false);
const char* module_key_name(ModuleKey key); // INSTALL, UPDATE, INSTALL AGAIN, LOAD; "" none
// Its job runs (running) or waits in the queue.
bool module_busy(const schwung::ManagerState& state, const std::string& id, bool* running = nullptr);
// B2 REMOVE: installed, nothing of it under way.
bool module_removable(const schwung::ManagerState& state, const schwung::ModuleState& module);
// The installed modules that need it, by name, for "Needed by ..." ("" none).
std::string module_needers(const schwung::ManagerState& state, const schwung::ModuleState& module);
// What REMOVE asks about (Ask::RemoveModule's target), and the question's two lines: what goes, and what with it.
enum class RemoveAsks : uint8_t { Module, Plugin, PluginAndFiles }; // the last: files added to its folder go too
RemoveAsks module_remove_asks(const schwung::ManagerState& state, const schwung::ModuleState& module);
std::array<std::string, 2> module_remove_lines(RemoveAsks asks);

// A module's name as shown: the catalog's, else its id.
std::string module_name(const schwung::ManagerState& state, const std::string& id);
// Bytes as the page writes them: MB with one decimal under 10 MB ("2.4"), whole above ("41").
std::string module_mb(uint64_t bytes);
// A job's step in words, as on its row: "Starting", "Downloading 1.2 of 3.4 MB" (bytes only where the total is
// known; "Installing" where it is not, never "0 of 0"), "Installing", "Removing".
std::string module_job_words(const schwung::ManagerState::Job& job, bool plugin_list = false);
// The words at a row's right: its job's step, "Queued" ("Removing next"), how its last job ended where it failed, else
// "Update", "Installed" (a plug-in without its panel: "Its panel is missing"), "Move only", "Can't run here"; "" for one
// only to install. `dim`: it runs nowhere here.
std::string module_fact(const schwung::ManagerState& state, const schwung::ModuleState& module, bool& dim);
// How far its download is (0..1) while one runs, 1 for its other steps, -1 no job of it running.
float module_progress(const schwung::ManagerState& state, const schwung::ModuleState& module);

// The module opened (Push): its parts in order, each a kind of line the page draws in its own style.
struct ModuleLine {
    enum class Kind : uint8_t { Name, Author, Fact, Job, Why, Text, Note };
    Kind kind = Kind::Text;
    std::string text;
};
std::vector<ModuleLine> module_lines(const schwung::ManagerState& state, const schwung::ModuleState& module);

// The catalog as the page's line says it: "Catalog up to date, checked 2 min ago", "Saved copy of the catalog, from 3
// days ago", "Checking the catalog", "No catalog yet"; without a card, that one is needed. The plug-in list says "list".
std::string module_catalog_words(const schwung::ManagerState& state);
// The MPC can't reach the internet: the catalog not fetched just now, the last fetch finding no network.
bool modules_offline(const schwung::ManagerState& state);
// The offline words, as the page says them: a title, then what to do.
extern const char* const offline_title;
extern const char* const offline_steps;
// How long ago, as the page says it: "just now", "4 min ago", "2 h ago", "3 days ago".
std::string module_ago(int64_t seconds);
// A reason as a sentence: its first letter in capitals, a full stop at its end.
std::string module_sentence(const std::string& text);

} // namespace melodee
