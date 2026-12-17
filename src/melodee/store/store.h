// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/fetch_asking.h"
#include "melodee/net/https.h"
#include "melodee/schwung/manager_state.h"
#include "melodee/shell/update.h"
#include "melodee/store/list.h"
#include "melodee/store/plugin_installer.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Ellic Studio's plug-in list (list.h), fetched by the MPC itself, and its plug-ins installed, updated and removed on the
// card (plugin_installer.h). To its callers it is what schwung::Manager is for Schwung's modules, the calls' names and
// meaning and the state's shape the same, so GET MORE's page reads both. A thread of its own does the work, one job at a
// time, at ordinary priority; nothing here is for the audio thread. Started only where plug-ins are kept on a card
// (schwung::Device::on_card: the MPC's).
//
// The list: taken where its signature verifies, it reads, and its `serial` is not lower than the one held's, in that
// order; else the one held stays, and the state's catalog_error says why. The list and its signature are two files,
// replaced one after the other on the server: where the signature does not verify, both are fetched once more before the
// list is called bad. Kept 5 minutes (refresh() fetches it anyway).
//
// On the card, in Melodee/Cache/plugin-list/ (all of it may be deleted): plugins.json and plugins.json.sig, the last
// good list, checked again as a fetched one is whenever a card comes, since anyone may edit a card; download.zip, the
// release zip being fetched, removed once installed or failed, and at the next card; panels.zip, the companion panels'
// zip, used while its SHA-256 is the one the list names. Melodee itself is never made there, and nothing is written but
// where the card's top folder is the top of a mount of its own (StoreLimits::mounted). No file of the card's stays open
// while the network hook is waited for.
//
// A zip's length and SHA-256 are checked as it comes: another file than the list names is refused before anything of the
// plug-in is touched. The room for it, for what it unpacks to and for `reserve` is checked before it is fetched. Where a
// plug-in's panel cannot be fetched, the plug-in is installed without it, and the state's `last.why` says so; a plug-in
// there without its panel is to be installed again, which fetches it.
namespace store {

struct StoreSources {
    std::string list;   // plugins.json; its signature is at the same address with .sig after it
    std::string github; // put in place of https://github.com at the start of a zip's address
};
// https://ellicstudio.com/releases/list/plugins.json and https://github.com, replaced by $MELODEE_STORE_LIST and
// $MELODEE_STORE_GITHUB where set (the tests' servers; plain http only where $MELODEE_NET_PLAIN lists it, net/https.h).
StoreSources store_sources();

// What the store allows itself; the tests make them small.
struct StoreLimits {
    unsigned list_seconds = 15;        // the list, its signature: each, in all
    unsigned zip_idle_seconds = 30;    // a zip: nothing coming for this long ends it
    unsigned zip_most_seconds = 1800;  // ...and this long in all
    uint64_t reserve = 64ull << 20;    // left free on the card, as install_plugin() leaves it
    std::function<bool(int top)> mounted;   // as schwung::ManagerLimits::mounted
    std::function<uint64_t(int file)> room; // as schwung::ManagerLimits::room
    std::chrono::milliseconds look_again {3000}; // between two looks at a card that could not be read
    std::string run = "/run";          // where signature_ok() writes: RAM, there already
};

class Store {
public:
    // `key_pem`: the public key the list is signed for; kept by address.
    explicit Store(const char* key_pem = melodee::release_key_pem, StoreSources sources = store_sources(), StoreLimits limits = {});
    ~Store(); // stop()
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    // The thread. stop() ends a running job (a fetch within about a second; a change of folders already begun is
    // finished) and returns once it is gone. Anything thrown in a job ends that job, with the fault as its reason.
    void start();
    void stop();
    bool running() const;
    // The service thread, each pass: the card's top folder, empty with no card or the card lent. Never waits. A new card
    // is taken up on the store's thread: what a cut left on it finished, its list read, its plug-ins looked at; one that
    // cannot be read is tried again every few seconds. A card that goes, or another in its place, ends the running job and drops those queued for it.
    void set_card(const std::string& card_top);
    // Before the card is lent (the service thread): as set_card(""), then waits, `wait_ms` at the most, until nothing of
    // the store's is open on the card; what a fetch left there is removed then. True once let go. Called again, it waits
    // on: with 0 first, the store begins to let go while something else is waited for.
    bool release_card(unsigned wait_ms = 10000);
    // As schwung::Manager::set_network(): asks for the internet after a fetch fails for the network's sake, on the
    // store's thread. False: there is none, and the fetch is not tried again. Unset: tried once more.
    void set_network(std::function<bool(const std::atomic<bool>& stop)> need);
    // Queued, any thread; false, nothing queued: the queue is full or the store not running, or (all but refresh())
    // there is no card (the reason in the state's `last`). A job already queued is not queued twice.
    bool refresh();
    // Installs or updates the plug-in, after those its `needs` names by id. Queued whatever is on the card: a version
    // already there is installed again.
    bool install(const std::string& id);
    // Refused in `last` while an installed plug-in needs it, but one it needs itself. `all_go`: the question before it
    // said that files added to its folder go too. Where it did not, and the copy there is by then one whose removal takes
    // them (the state's takes_all), it is refused as well, nothing changed.
    bool remove(const std::string& id, bool all_go = false);
    // Each plug-in there of another version than the list's, but those copied there by hand (takes_all): what was added to
    // one's folder cannot be told from its own files, so each of those is updated by itself, on its own UPDATE.
    bool update_all();
    // As schwung::Manager's: whether the page may name `id`, a plug-in of the list held; a card given, taken up or not yet.
    bool knows(const std::string& id) const;
    bool has_card() const;
    // Any thread, never waiting for the network or the card; asking queues a fetch of the list when it is due (5 minutes
    // old, never fetched, or a minute after one failed). As manager_state.h says, with these meanings:
    //   card: the card's top folder. job.step: catalog (the list), download, install, remove. A card being taken up is a
    //   refresh under way: what is installed on it is not known yet.
    //   modules: the list's plug-ins alone, support always Yes. type: sound_generator or audio_fx; subcategory: the
    //   list's group; latest: its version; installed_version: that version where the copy on the card is it, else empty;
    //   update: the copy is another version's, or one copied there by hand whose library differs; takes_all: a removal
    //   takes the files added to its folder too, so the question before it has to say so. needs: the other entries' ids in
    //   the list's `needs`. size: its zip's. again: the copy on the card has no companion panel, and the list names one
    //   and where to get it.
    // last.ok with a `why`: done, with something to tell (the panel is missing, or is still the old one).
    schwung::ManagerState state();
    bool take_changed(); // plug-ins installed, updated or removed since: the rack looks again

    static constexpr std::chrono::minutes kept {5};
    static constexpr size_t most_jobs = 16;

private:
    using Clock = std::chrono::steady_clock;
    struct Job {
        enum class Kind : uint8_t { Refresh, Install, Remove, UpdateAll } kind = Kind::Refresh;
        std::string id;
        bool forced = true; // a refresh asked for (not one state() queued)
        bool all_go = false; // a removal whose question said that added files go too
    };
    struct Text { std::string json, signature; };
    struct There { // a plug-in on the card
        Placed copy;
        bool no_panel = false; // the list has a panel for it, and it is not on the card
    };

    static const char* kind_name(Job::Kind kind);
    bool queue(Job job);
    void ended(const Job& job, bool ok, const std::string& why); // lock held: the state's `last`
    void change_card(const std::string& top);                    // lock held
    void run();
    void pass(std::unique_lock<std::mutex>& held);
    void follow_card(std::unique_lock<std::mutex>& held);
    bool take_up(); // false: it could not be read
    void work(const Job& job);
    std::string stopped_why() const;
    void step(const std::string& id, const char* step, uint64_t done = 0, uint64_t total = 0);
    melodee::net::FetchResult get(const std::string& url, unsigned timeout_s, unsigned idle_s, uint64_t most, const melodee::net::Into& into);
    melodee::net::FetchResult get_text(const std::string& url, uint64_t most, std::string& text);
    void noted(const melodee::net::FetchResult& result);

    // The card taken up: its top folder opened, where it is a mount of its own, or only its path; its cache folder,
    // opened (-1, or empty, with why where not); what the store left there, removed.
    int open_top(std::string& top, std::string& why) const;
    std::string card_top(std::string& why) const;
    int open_cache(bool make, std::string& why) const;
    void remove_downloads() const;

    bool due() const;        // lock held
    bool refreshing() const; // lock held
    bool fetch_list(bool forced); // false: the one held, if any, stays
    bool signed_text(const Text& text) const;
    bool read(const Text& text, List& out, std::string& why) const; // a signed text: read_list(), then serial
    void hold(List list, Text text, std::time_t at, bool fetched);
    void save_list() const;
    bool have_list(std::string& why);
    bool look_at_card(); // false: it could not be read, or is going
    There look_at(const std::string& top, const Entry& entry);

    const Entry* find(const std::string& id) const; // in the list held
    std::vector<std::string> needs_of(const Entry& entry) const;
    std::vector<std::string> needing(const std::string& id) const; // installed ones
    bool on_card(const std::string& id) const;
    bool install_with_needs(const std::string& id, std::string& why);
    bool install_one(const Entry& entry, std::string& why);
    bool fetch_zip(const Entry& entry, const std::string& url, const std::string& sha256, uint64_t size, const char* name,
                   uint64_t base, uint64_t total, std::string& why);
    bool have_panels() const; // the cache's panels.zip is the list's
    bool remove_one(const std::string& id, bool all_go, std::string& why);
    bool update_every(std::string& why);

    const char* const key;
    const StoreSources sources;
    const StoreLimits limits;
    mutable std::mutex lock;
    std::condition_variable wake, settled;
    std::thread thread;
    bool started = false, stopping = false;
    std::atomic<bool> halt {false}; // the running job ends (the card goes, or stop()), saying why:
    std::string halted_by;
    bool again = false;             // ...and a refresh halted by a card runs again
    bool taking_up = false;         // a card that came is being looked at
    bool lending = false;           // the card going is lent, not pulled: still mounted
    std::atomic<bool> changed {false};
    std::function<bool(const std::atomic<bool>&)> need;
    std::deque<Job> jobs;
    // The card as set_card() last gave it, and as the thread has taken it up; each change of the one given counted, so the
    // same card out and in again is followed too.
    std::string wanted, current;
    uint64_t wanted_turn = 0, current_turn = 0;
    bool taken_up = false; // the one taken up has been read; else tried again at:
    Clock::time_point look_again_at {};
    // The list held, and what of it is on the card: changed by the thread alone, with the lock held, so the thread reads
    // them without it.
    List list;
    Text list_text;
    bool held_list = false, live = false;
    std::map<std::string, There> places; // by id; an id not there: nothing on the card
    Sums sums;                            // the thread's: the card's libraries, hashed once (placed())
    std::time_t list_at = 0;
    std::string list_error;
    bool tried = false; // a fetch was tried, at; one that came, at:
    Clock::time_point tried_at {}, fetched_at {};
    std::string network_state = "unknown", network_why;
    bool working = false;
    Job::Kind doing_kind = Job::Kind::Refresh;
    schwung::ManagerState::Job doing;
    bool have_last = false;
    schwung::ManagerState::Last last;
    uint64_t lasts = 0;
};

} // namespace store
