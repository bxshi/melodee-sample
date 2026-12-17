// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/https.h"
#include "melodee/schwung/archive.h"
#include "melodee/schwung/catalog.h"
#include "melodee/schwung/installer.h"
#include "melodee/schwung/manager_state.h"
#include "melodee/schwung/python.h"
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
// MPC's own storage, and an older Melodee may have left a Melodee folder there: each time the manager opens the card's
// folder, it first checks that the card's top folder is the top of a mount of its own (ManagerLimits::mounted), and
// does nothing there where it is not. It makes its folders one at a time, from that top folder opened, so none is ever
// made where the card was; and the file it writes stays the card's file, written to the card it was opened on or to
// nothing. No file of the manager's stays open while it waits (for the network hook too), so the card can always be
// lent.
//
// Fetching (net/https.h): the catalog and the metadata are kept 5 minutes (refresh() fetches them anyway) and taken in
// 15 s and 8 MB at the most, a module's release.json too; its archive ends when nothing has come for 30 s, or after 30
// minutes in all, at 1 GB at the most, and once what came leaves the card less than the room an unpack needs. A fetch
// that fails for the network's sake asks the network hook (set_network()), and tries once more unless it says there is
// none. A catalog that cannot be fetched is the last good copy (in memory, else the card's), with its age. Install
// fetches what a module needs first (install_order()); release.json names the download and the version, and without one
// the repository's latest release asset is taken, with module.json's own version.
//
// A module of python.h's table (Webstream) gets a Python of its own with it, one job: its archive, then the Python
// release file (python.h, from GitHub's releases, ManagerSources::python) fetched the same way into manager-cache/, its
// length and sum checked (another is refused, saying so), added to the module's unpacked folder before it is marked
// (installer.h `add`), and both removed from manager-cache/ after; one installed from a file fetches it as it
// installs. The job's progress counts both downloads.
namespace schwung {

struct ManagerSources {
    std::string catalog, metadata, raw, github; // module-catalog.json, release-metadata.json, raw files, releases
    PythonRelease python = python_release();    // below `github`: pinned (the tests' own stand-in, its own sum)
};
// Schwung Manager's own addresses (v1.10.0), each replaced by $MELODEE_SCHWUNG_CATALOG, $MELODEE_SCHWUNG_METADATA,
// $MELODEE_SCHWUNG_RAW or $MELODEE_SCHWUNG_GITHUB where set (the tests' servers; plain http from one only where
// $MELODEE_NET_PLAIN lists it, net/https.h allowed()).
ManagerSources schwung_sources();

// What the manager allows itself; the tests make them small.
struct ManagerLimits {
    unsigned list_seconds = 15;           // the catalog, the metadata, a release.json: in all
    unsigned module_idle_seconds = 30;    // a module's archive: nothing coming for this long ends it
    unsigned module_most_seconds = 1800;  // ...and this long in all
    uint64_t most_list = 8ull << 20, most_module = 1ull << 30;
    uint64_t reserve = unpack_reserve;    // what a download must leave free on the card
    // Whether the folder `top` (opened) is a card's own mount, not the folder it was mounted on; unset: its device is
    // not its parent's. The tests' cards are folders, and say so another way.
    std::function<bool(int top)> mounted;
    // The bytes free where the file `file` (opened) is; unset: fstatvfs().
    std::function<uint64_t(int file)> room;
    // Where a module's Python is prepared, in RAM (python.h add_python()); empty: $MELODEE_SCHWUNG_RUN, else
    // mpc_device.h run_folder.
    std::string ram;
};

class Manager {
public:
    explicit Manager(ManagerSources sources = schwung_sources(), ManagerLimits limits = {});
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
    // The service thread, each pass: the card's top folder, empty with no card or the card lent. Never waits. A new
    // card is taken up on the manager's thread (shown, what a cut left on it finished: finish_interrupted()). A card
    // that goes, or another put in its place (the same one again too: out and in at once), ends the running job and
    // drops those queued for it (an upload dropped is deleted); the thread lets go of it, then takes it from the view,
    // then takes up the next. A refresh begun without a card ends when one comes, and runs again once it is taken up.
    // busy_with_card() says whether the card is let go.
    void set_card(const std::string& card_top);
    // Before the card is lent (the service thread): as set_card(""), then waits until the manager has let go of the
    // card and the view no longer shows it (`wait_ms` at the most). What a job stopped for it left in manager-cache/
    // is removed then, through the card still mounted. True once let go.
    bool release_card(unsigned wait_ms = 10000);
    // Asks for the internet (the computer's, over USB) and says whether there is some; the manager's thread, after a
    // fetch fails for the network's sake, with no file of the card open. `stop` set (the card going, or stop()): give up
    // at once. False: there is none, and the fetch is not tried again. Unset: tried once more.
    void set_network(std::function<bool(const std::atomic<bool>& stop)> need);
    // Queued, any thread; false: the queue is full or the manager is not running, or (all but refresh()) there is no
    // card (the reason in the state's `last`). A job already queued is not queued twice.
    bool refresh();
    bool install(const std::string& id);
    bool remove(const std::string& id);
    bool update_all();
    // An installed module's setting typed on the page (installer.h Setting): its secrets/<key>.txt written, or deleted
    // where `value` is empty. The value is never shown again: not in the state's job, queue or last.
    bool set_setting(const std::string& id, const std::string& key, const std::string& value);
    bool install_file(const std::string& path); // an uploaded archive, deleted afterwards (not queued: the caller's;
                                                // dropped or cleared by stop(): deleted too)
    // A module's archive sent from the web page, on the page's thread (web/schwung_routes.h): `length` bytes, read by
    // `read` (web_server.h's Body: the bytes read, -1 when the computer stopped sending), streamed into a file of its
    // own in the card's manager-cache/, upload-<n>.tar.gz (`name`, whatever it is, only shown: shown_name() in the
    // state's job, queue and last), opened there as a download is (never whole in memory, never anywhere but on the
    // card taken up), then queued as install_file(). Refused before anything is read or written
    // with no card given (NoCard), the card not taken up yet, the queue full or the manager not running (Busy), more
    // than a module may be (TooLarge), or less room on the card than the archive and what an unpack must leave
    // (NoRoom; also once less than that is left as it comes). A card that goes ends it at the next part that comes
    // (CardGone): a lent one, what came is removed through the card still mounted (release_card() waits for it); one
    // pulled, it stays there and is cleared when the card is back, with every upload a cut left (a write that fails as
    // the card goes is CardGone too). `why` says why not.
    enum class Upload { Queued, NoCard, Busy, TooLarge, NoRoom, Cut, CardGone, Failed };
    Upload upload(const std::string& name, uint64_t length, const std::function<long(char*, size_t)>& read, std::string& why);
    // Whether the page may name `id`: a module of the catalog held, or (`installed_too`) one installed on the card.
    bool knows(const std::string& id, bool installed_too) const;
    bool has_card() const; // a card given (set_card()), taken up or not yet
    // Any thread, never waiting for the network or the card: what the manager knows, as JSON (below). Asking also
    // queues a fetch of the catalog when the copy held is due (5 minutes old, never fetched, or a minute after one
    // failed).
    //
    //   {"catalog": {"live", "at", "age", "error"}, "network": {"state", "why"}, "card", "job", "queue", "last",
    //    "upload": {"most", "refused"}, "host_version", "taxonomy", "modules": [...]}
    //
    // catalog.at: when the copy held was fetched (the card's copy: its file's time), seconds since 1970, 0 none; age: how
    // old it is by the MPC's clock, seconds (null none). network.state: unknown, online, offline, certificate or
    // no_library. card: the card's Schwung folder, "" none. job: null, or {do, id, step, done, total} (do: refresh,
    // install, remove, update_all, install_file, setting; step: catalog, release, download, install, remove, setting;
    // done and total in bytes while downloading, total 0 until known). queue: [{do,
    // id}]. last: null, or the last job's {do, id, ok, why} (ok with a why: installed, part of the old version held).
    // upload: the most bytes an upload may be, and why one would be refused now before it is read ("" none), for the
    // page to say so before it sends one.
    // taxonomy: the catalog's. modules: each of the catalog's, and each installed one it does not list, with its fields
    // (id, name, description, author, type, subcategory, repo, branch, asset, min_host, requires, tags, needs, latest,
    // published, in_catalog) and installed, installed_version, update, support (yes, move_only, not_working), why_not,
    // needed_by; python: null, or what comes with it, {fetch, card} (bytes fetched, about what it takes on the card);
    // again: "", or why an installed one is to be installed again (its Python is not there); settings: an installed
    // one's [{key, label, help, url, set}] (installer.h Setting: whether one is kept, never what).
    std::string state_json();
    // The same, typed (manager_state.h): state_json() is written from it. Any thread, never waiting for the network or
    // the card; asking queues a fetch of the catalog when it is due, as state_json() does.
    ManagerState state();
    bool take_changed();         // modules installed or removed since: plug-ins look again
    bool busy_with_card() const; // a job is using the card, or the card has not been let go yet

    static constexpr std::chrono::minutes kept {5};
    static constexpr size_t most_jobs = 16;

private:
    struct Job {
        enum class Kind { Refresh, Install, Remove, UpdateAll, File, Setting } kind = Kind::Refresh;
        std::string id; // the module, or the file
        bool forced = true; // a refresh asked for (not one state_json() queued)
        std::string label;  // a file's, as the page shows it: an upload's name as it was sent (shown_name()); a setting's key
        std::string value;  // a setting's
        const std::string& shown() const { return kind == Kind::File ? label : id; }
    };
    using Clock = std::chrono::steady_clock;

    struct Dropped { std::string path, top; }; // an upload, the card it was sent for
    using Sink = std::function<bool(const char*, size_t)>;
    // Where one try of a fetch goes: opened before it (false with why: not tried), closed after it, with its result.
    struct Into {
        std::function<bool(std::string& why)> open;
        Sink take;
        std::function<void(uint64_t)> size;
        std::function<void(const melodee::net::FetchResult&)> close;
    };

    bool queue(Job job);
    void change_card(const std::string& top); // lock held
    void run();
    void pass(std::unique_lock<std::mutex>& held);
    void follow_card(std::unique_lock<std::mutex>& held);
    std::string show_card(const std::string& top);
    void work(const Job& job);
    std::string stopped_why() const;
    void step(const std::string& id, const char* step, uint64_t done = 0, uint64_t total = 0);
    // A fetch, asking the network and trying once more where it failed for the network's sake (unless the hook says
    // there is none), into `into`, closed before the hook is asked.
    melodee::net::FetchResult get(const std::string& url, unsigned timeout_s, unsigned idle_s, uint64_t most, const Into& into);
    melodee::net::FetchResult get_text(const std::string& url, std::string& text); // a list, into memory
    // The card's top folder opened, where it is a mount of its own (-1 with why); the folder `parts` lead to below it,
    // each made where it is not there (with `make`), one at a time, never a chain made by path.
    int open_top(const std::string& top, std::string& why) const;
    int open_below(const std::string& top, const std::vector<std::string>& parts, bool make, std::string& why) const;
    int open_cache(bool make, std::string& why); // the card taken up's manager-cache/
    bool card_mounted(std::string& top, std::string& schwung, std::string& why); // before each path the installer takes
    uint64_t room_at(int file) const;
    void delete_upload(const Dropped& upload) const;
    void remove_download(); // through the card's folder, where it is still the card's
    void noted(const melodee::net::FetchResult& result);
    bool due() const;        // lock held
    bool refreshing() const; // lock held
    void fetch_catalog(bool forced);
    void load_copies(int cache);
    bool have_catalog(std::string& why);
    bool card_ready(std::string& why);
    std::vector<Installed> installed_now(); // the card's, with what the catalog says of them
    void look_at_card();                    // ...and kept for the state
    bool install_with_needs(const std::string& id, std::string& why);
    bool install_module(const CatalogModule& module, std::string& why);
    // A download into the card's manager-cache/`name`, as `id`'s job: `base` bytes of the job's progress before it,
    // `more` to come after it. `known`: its length (a pinned file's), counted from the start and the most taken; 0:
    // as the server says, ManagerLimits::most_module at the most. `fetched`: its bytes.
    bool download(const std::string& id, const std::string& url, const char* name, uint64_t base, uint64_t more,
                  uint64_t& fetched, std::string& why, uint64_t known = 0);
    bool fetch_python(const std::string& id, uint64_t base, std::string& why); // the release, its pinned length at the most
    // What install_archive() adds to a module (its Python where it gets one); `fetched`: the release is in the cache.
    AddToModule python_adder(bool& fetched);
    bool remove_one(const std::string& id, std::string& why);
    bool save_setting(const Job& job, std::string& why);
    bool update_every(std::string& why);
    bool install_upload(const Job& job, std::string& id, std::string& why);
    std::string name_of(const std::string& id, const std::vector<Installed>& here = {}) const;
    std::string upload_refused() const; // lock held: why an upload would be refused before it is read, "" none

    const ManagerSources sources;
    const ManagerLimits limits;
    mutable std::mutex lock;
    std::condition_variable wake, settled;
    std::thread thread;
    bool started = false, stopping = false;
    std::atomic<bool> halt {false};  // the running job ends (the card goes, or stop()), saying why:
    std::string halted_by;
    bool again = false;              // ...and a refresh halted by a card that came runs again
    std::atomic<bool> lending {false}; // the card going is lent (release_card()), not pulled: still mounted
    std::atomic<bool> changed {false}, card_busy {false};
    std::vector<Dropped> dropped;    // uploads of jobs dropped, deleted on the manager's thread
    // Uploads coming in (upload(), on the page's thread), and how many were made, for each a name of its own; the card
    // taken up whole (what an earlier cut left cleared): no upload begins before.
    unsigned uploading = 0;
    uint64_t uploads_made = 0;
    bool taken_up = false;
    std::function<std::string(const std::string&)> show;
    std::function<bool(const std::atomic<bool>&)> need;
    std::deque<Job> jobs;
    // The card: as set_card() last gave it, as the thread has taken it up, and that one's Schwung folder; each change
    // of the one given counted, so the same card out and in again is followed too.
    std::string wanted, current, folder;
    uint64_t wanted_turn = 0, current_turn = 0;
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
    uint64_t lasts = 0; // results so far (ManagerState::lasts)
};

} // namespace schwung
