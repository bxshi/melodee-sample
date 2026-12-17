// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/installer.h"
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

// What Schwung's manager knows (manager.h Manager::state()), typed: the facts the web page's state_json() is written
// from, and the device's own Get more list (pages/modules_page.cpp) reads as they are, so both say the same. Plain
// values only: a copy is the device's to keep while it draws.
namespace schwung {

struct ModuleState {
    std::string id, name, description, author, type, subcategory, repo, branch, asset, min_host, requires, latest, published;
    std::vector<std::string> tags, needs, needed_by; // needs: modules it installs first; needed_by: installed ones needing it
    bool in_catalog = false, installed = false, update = false;
    std::string installed_version;
    std::string folder;        // an installed one's on the card (installer.h Installed::folder), "" none
    Support support = Support::Yes;
    std::string why_not;       // why it does not run here (Move only, not working)
    bool takes_all = false;    // removing it takes the files added to its folder too (store/store.h; never Schwung's)
    uint64_t size = 0;         // bytes fetched to install it (store/store.h's; 0 not known: Schwung's)
    std::string again;         // why an installed one is to be installed again ("" none)
    bool python = false;       // it comes with a Python of its own (python.h):
    uint64_t python_fetch = 0, python_card = 0; // bytes fetched for it, about what it takes on the card
    std::vector<Setting> settings; // an installed one's, never what was typed
};

struct ManagerState {
    // Ellic Studio's plug-in list (store/store.h), not Schwung's catalog: its words and its groups are GET MORE's
    // (shell/module_list.h).
    bool plugin_list = false;
    // The catalog held: fetched just now (live), when (0 none), how old by the MPC's clock (-1 none), why the last
    // fetch failed.
    bool live = false;
    std::time_t catalog_at = 0;
    int64_t catalog_age = -1;
    std::string catalog_error;
    std::string network = "unknown", network_why; // unknown, online, offline, certificate, no_library
    std::string card;          // the card's Schwung folder, "" none
    // A job: kind refresh, install, remove, update_all, install_file or setting; step catalog, release, download,
    // install, remove or setting; done and total bytes while downloading, total 0 until known.
    struct Job {
        std::string kind, id, step;
        uint64_t done = 0, total = 0;
    };
    bool working = false;
    Job job;
    std::vector<Job> queue;    // kind and id (a refresh the state asked for itself not among them)
    struct Last {
        std::string kind, id, why;
        bool ok = false;
    };
    bool have_last = false;
    Last last;
    uint64_t lasts = 0;        // how many jobs have ended with a result: a new `last` since a look
    uint64_t upload_most = 0;
    std::string upload_refused;
    std::string taxonomy;      // the catalog's, as JSON text; "" none
    std::vector<ModuleState> modules; // the catalog's, then each installed one it does not list

    const ModuleState* find(const std::string& module) const {
        for (const auto& m : modules)
            if (m.id == module) return &m;
        return nullptr;
    }
    bool refreshing() const { // the catalog is being checked, or asked to be
        if (working && (job.kind == "refresh" || job.step == "catalog")) return true;
        for (const auto& j : queue)
            if (j.kind == "refresh") return true;
        return false;
    }
};

// It as the web page reads it (manager.cpp). Ellic Studio's list (plugin_list) says `takes_all` and `size` of each
// plug-in too, and leaves out the Schwung version modules are run for.
std::string state_json(const ManagerState& state);

} // namespace schwung
