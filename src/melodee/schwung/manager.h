// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/https.h"
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/installer.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Schwung's catalog and modules, fetched by the MPC itself and kept on its card, as Schwung Manager keeps them on the
// Move (its schwung-manager/main.go at v1.10.0). The web page queues work and reads the state; a thread of the
// manager's own does the work, one job at a time, at ordinary priority. Started only where the device keeps modules on
// a card (Device::on_card: the MPC's).
//
// On the card's Schwung folder (<card>/Melodee/Schwung, mpc_device.h): modules in modules/ (installer.h), and in
// manager-cache/ the last good catalog and release metadata and a module's archive while it comes. Without a card
// nothing is fetched to disk anywhere, and nothing is installed. A card that goes leaves its mount point, which is the
// MPC's own storage: the manager makes its folders one at a time, from the card's top folder opened as a folder of a
// mount of its own (Melodee in it only there), so none is ever made there; and the file it writes stays the card's
// file, written to the card it was opened on or to nothing. No file of the manager's stays open while it waits, so
// the card can always be lent.
//
// Fetching (net/https.h): the catalog and the metadata are kept 5 minutes (refresh() fetches them anyway) and taken in
// 15 s and 8 MB at the most, a module's release.json too; its archive in 120 s and 1 GB. A fetch that fails asks the
// network hook (set_network()), then tries once more. A catalog that cannot be fetched is the last good copy (in
// memory, else the card's), with its age. Install fetches what a module needs first (install_order()); release.json
// names the download and the version, and without one the repository's latest release asset is taken, with
// module.json's own version.
namespace schwung {

struct ManagerSources {
    std::string catalog, metadata, raw, github; // module-catalog.json, release-metadata.json, raw files, releases
    std::vector<std::string> plain;              // origins (http://host:port) plain http is taken from
};
// Schwung Manager's own addresses (v1.10.0), each replaced by $MELODEE_SCHWUNG_CATALOG, $MELODEE_SCHWUNG_METADATA,
// $MELODEE_SCHWUNG_RAW or $MELODEE_SCHWUNG_GITHUB where set: the tests' servers, the only addresses plain http is
// accepted from (a download a release.json names there too).
ManagerSources schwung_sources();

class Manager {
public:
    explicit Manager(ManagerSources sources = schwung_sources());
    ~Manager(); // stop()
    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;

    // The thread. stop() ends a running job (a fetch within about a second) and returns once it is gone. A fault in a
    // job (anything thrown) ends that job with the fault as its reason, never the thread or Melodee.
    void start();
    void stop();
    bool running() const;
    // How the card is shown to modules (mpc_device.h set_card(), then card_folder()): given the card's top folder
    // (empty: none), it shows it and gives back the card's Schwung folder. Called on the manager's thread, a card that
    // comes shown before the manager uses it, a card that goes taken away once the manager has let go of it, and again
    // every few seconds while a card is in (a card not read whole is read again then). Before start(); unset (the
    // tests), nothing is shown and the folder is <top>/Melodee/Schwung.
    void set_view(std::function<std::string(const std::string& top)> show);
    // The service thread, each pass: the card's top folder, empty with no card or the card lent. A new card is taken up
    // on the manager's thread (shown, what a cut left on it finished: finish_interrupted()). A card that goes ends the
    // running job and drops those queued for it, and this returns once nothing of the manager's is open on it (10 s at
    // the most: busy_with_card() says whether it was let go).
    void set_card(const std::string& card_top);
    // Asks for the internet (the computer's, over USB) and says whether there is some; the manager's thread, after a
    // fetch fails. Before start().
    void set_network(std::function<bool()> need);
    // Queued, any thread; false: the queue is full or the manager is not running, or (all but refresh()) there is no
    // card (the reason in the state's `last`). A job already queued is not queued twice.
    bool refresh();
    bool install(const std::string& id);
    bool remove(const std::string& id);
    bool update_all();
    bool install_file(const std::string& path); // an uploaded archive, deleted afterwards (not queued: the caller's)
    // Any thread, never waiting for the network or the card: what the manager knows, as JSON (below). Asking also
    // queues a fetch of the catalog when the copy held is due (5 minutes old, never fetched, or a minute after one
    // failed).
    //
    //   {"catalog": {"live", "at", "age", "error"}, "network": {"state", "why"}, "card", "job", "queue", "last",
    //    "host_version", "taxonomy", "modules": [...]}
    //
    // catalog.at: when the copy held was fetched (the card's copy: its file's time), seconds since 1970, 0 none; age: how
    // old it is by the MPC's clock, seconds (null none). network.state: unknown, online, offline, certificate or
    // no_library. card: the card's Schwung folder, "" none. job: null, or {do, id, step, done, total} (step: catalog,
    // release, download, install, remove; done and total in bytes while downloading, total 0 until known). queue: [{do,
    // id}]. last: null, or the last job's {do, id, ok, why} (ok with a why: installed, part of the old version held).
    // taxonomy: the catalog's. modules: each of the catalog's, and each installed one it does not list, with its fields
    // (id, name, description, author, type, subcategory, repo, branch, asset, min_host, requires, tags, needs, latest,
    // published, in_catalog) and installed, installed_version, update, support (yes, move_only, not_working), why_not,
    // needed_by.
    std::string state_json();
    bool take_changed();         // modules installed or removed since: plug-ins look again
    bool busy_with_card() const; // a job is using the card, or the card has not been let go yet

    static constexpr unsigned list_seconds = 15, module_seconds = 120;
    static constexpr uint64_t most_list = 8ull << 20, most_module = 1ull << 30;
    static constexpr std::chrono::minutes kept {5};
    static constexpr size_t most_jobs = 16;

private:
    struct Job {
        enum class Kind { Refresh, Install, Remove, UpdateAll, File } kind = Kind::Refresh;
        std::string id; // the module, or the file
        bool forced = true; // a refresh asked for (not one state_json() queued)
    };
    using Clock = std::chrono::steady_clock;

    bool queue(Job job);
    void run();
    void pass(std::unique_lock<std::mutex>& held);
    void follow_card(std::unique_lock<std::mutex>& held);
    std::string show_card(const std::string& top);
    void work(const Job& job);
    std::string stopped_why() const;
    void step(const std::string& id, const char* step, uint64_t done = 0, uint64_t total = 0);
    // A fetch from an address allowed (https, or plain http from the tests' own), asking the network and trying once
    // more where it failed for the network's sake; `again` clears what the first one took.
    bool allowed(const std::string& url) const;
    melodee::net::FetchResult get(const std::string& url, unsigned timeout_s, uint64_t most,
                                  const std::function<bool(const char*, size_t)>& take, const std::function<void()>& again,
                                  const std::function<void(uint64_t)>& size = {});
    void noted(const melodee::net::FetchResult& result);
    bool due() const;        // lock held
    bool refreshing() const; // lock held
    void fetch_catalog(bool forced);
    void load_copies(const std::string& schwung);
    bool have_catalog(std::string& why);
    bool card_ready(std::string& why);
    std::vector<Installed> installed_now(); // the card's, with what the catalog says of them
    void look_at_card();                    // ...and kept for the state
    bool install_with_needs(const std::string& id, std::string& why);
    bool install_module(const CatalogModule& module, std::string& why);
    bool remove_one(const std::string& id, std::string& why);
    bool update_every(std::string& why);
    bool install_upload(const std::string& path, std::string& id, std::string& why);

    const ManagerSources sources;
    mutable std::mutex lock;
    std::condition_variable wake, settled;
    std::thread thread;
    bool started = false, stopping = false;
    std::atomic<bool> halt {false};  // the running job ends (the card goes, or stop()), saying why:
    std::string halted_by;
    std::atomic<bool> changed {false}, card_busy {false};
    std::function<std::string(const std::string&)> show;
    std::function<bool()> need;
    std::deque<Job> jobs;
    // The card: as set_card() last gave it, as the thread has taken it up, and that one's Schwung folder.
    std::string wanted, current, folder;
    Clock::time_point shown_at {};
    // The catalog held: parsed, as text (the metadata's, for the next fetch that gets no metadata), where it came from.
    Catalog catalog;
    bool held_catalog = false, live = false;
    std::string metadata_text, catalog_error;
    std::time_t catalog_at = 0;
    bool fetched = false, tried = false; // a fetch reached the catalog / was tried, at:
    Clock::time_point fetched_at {}, tried_at {};
    std::string network_state = "unknown", network_why;
    std::vector<Installed> installed;
    struct Doing { int kind = 0; std::string id, step; uint64_t done = 0, total = 0; } doing;
    bool working = false;
    struct Last { int kind = 0; std::string id, why; bool ok = false; } last;
    bool have_last = false;
};

} // namespace schwung
