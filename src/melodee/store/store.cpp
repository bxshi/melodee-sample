// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/store/store.h"
#include "melodee/schwung/card_files.h"
#include "melodee/schwung/sha256.h"
#include <sched.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <system_error>
#include <utility>

namespace store {
namespace {

using melodee::net::FetchError;
using melodee::net::FetchResult;

constexpr const char* list_address = "https://ellicstudio.com/releases/list/plugins.json";
constexpr const char* github = "https://github.com"; // as read_list() has every zip's address start

// In the card's Melodee folder, which is never made here.
constexpr const char* cache_folder = "Cache/plugin-list";
constexpr const char* list_file = "plugins.json";
constexpr const char* signature_file = "plugins.json.sig";
constexpr const char* zip_file = "download.zip";
constexpr const char* panels_file = "panels.zip";
constexpr const char* panels_part = "panels.zip.part"; // until its SHA-256 is known to be right

constexpr uint64_t most_signature = 4096; // bytes; signature_ok() takes 64 and nothing else
constexpr auto failed_again = std::chrono::minutes(1); // a list that would not come: asked for again after
constexpr uint64_t unknown_room = std::numeric_limits<uint64_t>::max();
constexpr const char* no_card = "no card: put one in (plug-ins are kept on it)";
constexpr const char* other_file = "Not the file the list names";

std::string sentence(std::string text) {
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = char(text[0] - 'a' + 'A');
    return text;
}
std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item : items) out += (out.empty() ? "" : ", ") + item;
    return out;
}
bool has_panel(const std::string& top, const Entry& entry) {
    std::error_code error;
    return std::filesystem::is_regular_file(top + "/Melodee/Plugin Screens/" + entry.panel + "/screen.json", error);
}
void add_line(std::string& to, const std::string& more) {
    if (!more.empty()) to += (to.empty() ? "" : "; ") + more;
}

} // namespace

StoreSources store_sources() {
    StoreSources out {list_address, github};
    if (const char* given = std::getenv("MELODEE_STORE_LIST"); given && *given) out.list = given;
    if (const char* given = std::getenv("MELODEE_STORE_GITHUB"); given && *given) out.github = given;
    return out;
}

Store::Store(const char* key_pem, StoreSources given, StoreLimits caps) : key(key_pem), sources(std::move(given)), limits(std::move(caps)) {}

Store::~Store() { stop(); }

const char* Store::kind_name(Job::Kind kind) {
    switch (kind) {
    case Job::Kind::Install: return "install";
    case Job::Kind::Remove: return "remove";
    case Job::Kind::UpdateAll: return "update_all";
    default: return "refresh";
    }
}

void Store::start() {
    std::lock_guard<std::mutex> held(lock);
    if (started) return;
    try {
        thread = std::thread([this] { run(); });
        started = true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "store: its thread would not start: %s\n", error.what());
    }
}

void Store::stop() {
    {
        std::lock_guard<std::mutex> held(lock);
        if (!started) return;
        stopping = true;
        if (!halt.exchange(true)) halted_by = "Melodee stopped it";
    }
    wake.notify_all();
    settled.notify_all();
    if (thread.joinable()) thread.join();
    std::lock_guard<std::mutex> held(lock);
    started = stopping = false;
    jobs.clear();
    if (!current.empty()) ++wanted_turn; // started again: the card is taken up again
}

bool Store::running() const {
    std::lock_guard<std::mutex> held(lock);
    return started && !stopping;
}

void Store::set_network(std::function<bool(const std::atomic<bool>&)> given) {
    std::lock_guard<std::mutex> held(lock);
    need = std::move(given);
}

void Store::set_card(const std::string& top) {
    std::lock_guard<std::mutex> held(lock);
    change_card(top);
}

bool Store::release_card(unsigned wait_ms) {
    std::unique_lock<std::mutex> held(lock);
    lending = true; // the card stays mounted until this returns: what a job left there can still be removed
    change_card("");
    if (!started) return true; // no thread: nothing of the store's is open on it
    settled.wait_for(held, std::chrono::milliseconds(wait_ms), [&] { return stopping || (current.empty() && current_turn == wanted_turn); });
    return current.empty();
}

// Lock held. The running job ends, where it is on the card that goes, or is a refresh begun without one; what was queued
// for that card goes.
void Store::change_card(const std::string& top) {
    if (top == wanted) return;
    const bool none = wanted.empty();
    wanted = top;
    ++wanted_turn;
    if (!top.empty()) lending = false;
    const char* reason = top.empty() ? (lending ? "the card was lent" : "the card was taken out") : none ? "a card was put in" : "another card was put in";
    for (auto it = jobs.begin(); it != jobs.end();) {
        if (it->kind == Job::Kind::Refresh) {
            ++it;
            continue;
        }
        ended(*it, false, reason);
        it = jobs.erase(it);
    }
    const bool refreshing_now = working && doing_kind == Job::Kind::Refresh;
    if (!current.empty() || refreshing_now) {
        if (!halt.exchange(true)) halted_by = reason; // the first reason is kept: out, then in at once, is out
        if (refreshing_now) again = true;
    }
    wake.notify_all();
}

void Store::ended(const Job& job, bool ok, const std::string& why) {
    last = {kind_name(job.kind), job.id, why, ok};
    have_last = true;
    ++lasts;
}

bool Store::queue(Job job) {
    std::lock_guard<std::mutex> held(lock);
    if (!started || stopping) return false;
    const bool names_one = job.kind == Job::Kind::Install || job.kind == Job::Kind::Remove;
    if (names_one && !id_ok(job.id)) return false; // no plug-in's
    if (job.kind != Job::Kind::Refresh && wanted.empty()) {
        ended(job, false, no_card);
        return false;
    }
    for (auto& queued : jobs)
        if (queued.kind == job.kind && queued.id == job.id) {
            queued.forced = queued.forced || job.forced;
            queued.all_go = queued.all_go || job.all_go;
            return true;
        }
    if (jobs.size() >= most_jobs) return false;
    jobs.push_back(std::move(job));
    wake.notify_all();
    return true;
}

bool Store::refresh() { return queue({Job::Kind::Refresh, "", true}); }
bool Store::install(const std::string& id) { return queue({Job::Kind::Install, id, true}); }
bool Store::remove(const std::string& id, bool all_go) { return queue({Job::Kind::Remove, id, true, all_go}); }
bool Store::update_all() { return queue({Job::Kind::UpdateAll, "", true}); }

bool Store::knows(const std::string& id) const {
    std::lock_guard<std::mutex> held(lock);
    return find(id) != nullptr;
}

bool Store::has_card() const {
    std::lock_guard<std::mutex> held(lock);
    return !wanted.empty();
}

bool Store::take_changed() { return changed.exchange(false); }

// ---------------------------------------------------------------- the thread

void Store::run() {
#ifdef __linux__ // ordinary, a little below the screen and the controls, whatever the thread that started it runs at
    sched_param normal {};
    sched_setscheduler(0, SCHED_OTHER, &normal);
    setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 5);
#endif
    std::unique_lock<std::mutex> held(lock);
    while (!stopping) {
        try {
            pass(held);
        } catch (...) { // never out of the thread, which would end Melodee: that pass ends, the next one comes
            if (!held.owns_lock()) held.lock();
            std::fprintf(stderr, "store: a step failed, and the store goes on\n");
            working = again = taking_up = false;
            settled.notify_all();
            wake.wait_for(held, limits.look_again);
        }
    }
}

// Lock held on entry and on return: the card followed, a job done, or a wait.
void Store::pass(std::unique_lock<std::mutex>& held) {
    if (current_turn != wanted_turn) {
        follow_card(held);
        return;
    }
    if (!current.empty() && !taken_up && Clock::now() >= look_again_at) {
        halt = false;
        halted_by.clear();
        held.unlock();
        const bool read = take_up();
        held.lock();
        look_again_at = Clock::now() + limits.look_again;
        taken_up = read;
        return;
    }
    if (jobs.empty()) {
        if (current.empty() || taken_up) wake.wait(held);
        else wake.wait_until(held, look_again_at);
        return;
    }
    const Job job = std::move(jobs.front());
    jobs.pop_front();
    halt = false;
    halted_by.clear();
    again = false;
    working = true;
    doing_kind = job.kind;
    doing = {kind_name(job.kind), job.id, "", 0, 0};
    held.unlock();
    std::string fault;
    try {
        work(job);
    } catch (const std::exception& error) {
        fault = error.what();
    } catch (...) {
        fault = "an unknown error";
    }
    held.lock();
    if (!fault.empty()) {
        std::fprintf(stderr, "store: the %s job failed: %s\n", kind_name(job.kind), fault.c_str());
        if (job.kind == Job::Kind::Refresh) {
            live = false;
            list_error = "The list could not be fetched: Melodee failed (" + fault + ")";
        } else {
            ended(job, false, "Melodee failed: " + fault);
            changed = true;
        }
    }
    if (again && !stopping) { // ended by a card: run again, first, once that one is followed
        const auto queued = std::find_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.kind == Job::Kind::Refresh; });
        if (queued != jobs.end()) queued->forced = queued->forced || job.forced;
        else jobs.push_front(job);
    }
    again = false;
    working = false;
    settled.notify_all();
}

// Lock held on entry and on return; one step each time. A card that goes is let go of first (no job runs now, and none
// keeps a file open between them), what a job stopped for a lend left there removed while it is still mounted.
void Store::follow_card(std::unique_lock<std::mutex>& held) {
    if (!current.empty()) {
        const bool lent = lending;
        held.unlock();
        if (lent) remove_downloads();
        sums.clear();
        held.lock();
        current.clear();
        places.clear();
        settled.notify_all();
        return;
    }
    current_turn = wanted_turn;
    current = wanted;
    if (!current.empty()) {
        halt = false;
        halted_by.clear();
        taking_up = true;
        taken_up = false;
        held.unlock();
        const bool read = take_up();
        held.lock();
        look_again_at = Clock::now() + limits.look_again;
        taken_up = read;
        taking_up = false;
    }
    settled.notify_all();
}

bool Store::take_up() {
    std::string why;
    const std::string top = card_top(why);
    if (top.empty()) return false;
    if (finish_interrupted(top, &halt)) changed = true;
    remove_downloads();
    const int cache = open_cache(false, why);
    Text text;
    std::time_t written = 0;
    bool there = false;
    if (cache >= 0) {
        there = schwung::read_small_at(cache, list_file, most_bytes, text.json, &written)
                && schwung::read_small_at(cache, signature_file, most_signature, text.signature);
        ::close(cache);
    }
    if (halt) return false;
    List cached;
    there = there && signed_text(text) && read(text, cached, why);
    if (there && (!held_list || cached.serial > list.serial)) hold(std::move(cached), std::move(text), written, false);
    else if (held_list && !there) save_list(); // the card's is older, bad or missing: the one held is its from now on
    return look_at_card();
}

void Store::work(const Job& job) {
    if (job.kind == Job::Kind::Refresh) {
        const bool new_list = fetch_list(job.forced);
        if (job.forced && !new_list && !halt) look_at_card(); // asked for: plug-ins copied onto the card are seen too
        return;
    }
    std::string why;
    bool ok = false;
    if (job.kind == Job::Kind::Install) ok = install_with_needs(job.id, why);
    else if (job.kind == Job::Kind::Remove) ok = remove_one(job.id, job.all_go, why);
    else ok = update_every(why);
    if (!ok && halt) why = stopped_why();
    if (!halt) look_at_card();
    std::lock_guard<std::mutex> held(lock);
    changed = true; // the rack looks again, whatever part of it was done
    ended(job, ok, why);
}

std::string Store::stopped_why() const {
    std::lock_guard<std::mutex> held(lock);
    return halted_by.empty() ? "stopped" : halted_by;
}

void Store::step(const std::string& id, const char* name, uint64_t done, uint64_t total) {
    std::lock_guard<std::mutex> held(lock);
    doing.id = id;
    doing.step = name;
    doing.done = done;
    doing.total = total;
}

FetchResult Store::get(const std::string& url, unsigned timeout_s, unsigned idle_s, uint64_t most, const melodee::net::Into& into) {
    return melodee::net::fetch_asking(url, timeout_s, idle_s, most, into, halt, [this](const FetchResult& result) { noted(result); }, [this] {
        // The computer's internet, over USB; given `halt`, so a lend or stop() ends the wait.
        std::function<bool(const std::atomic<bool>&)> ask;
        {
            std::lock_guard<std::mutex> held(lock);
            ask = need;
        }
        return !ask || ask(halt);
    });
}

FetchResult Store::get_text(const std::string& url, uint64_t most, std::string& text) {
    return get(url, limits.list_seconds, 0, most, melodee::net::into_text(text));
}

void Store::noted(const FetchResult& result) {
    std::lock_guard<std::mutex> held(lock);
    melodee::net::note_network(result, network_state, network_why);
}

// ---------------------------------------------------------------- the card

// The card's top folder, opened (the caller closes it), where it is the top of a mount of its own: not the folder a card
// was mounted on, which is the MPC's own storage.
int Store::open_top(std::string& top, std::string& why) const {
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
    }
    const int at = top.empty() ? -1 : ::open(top.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (at >= 0 && (limits.mounted ? limits.mounted(at) : schwung::mount_of_its_own(at))) return at;
    if (at >= 0) ::close(at);
    why = no_card;
    return -1;
}

// Asked before each path the installer is given, as it opens them by path.
std::string Store::card_top(std::string& why) const {
    std::string top;
    const int at = open_top(top, why);
    if (at < 0) return "";
    ::close(at);
    return top;
}

int Store::open_cache(bool make, std::string& why) const {
    std::string top;
    const int at = open_top(top, why);
    const int melodee = at < 0 ? -1 : schwung::open_in(at, top, {"Melodee"}, false, why); // never made here
    return melodee < 0 ? -1 : schwung::open_in(melodee, top, {"Cache", "plugin-list"}, make, why);
}

void Store::remove_downloads() const {
    std::string why;
    const int cache = open_cache(false, why);
    if (cache < 0) return;
    for (const std::string& name : {std::string(zip_file), std::string(panels_part), std::string(list_file) + ".part", std::string(signature_file) + ".part"})
        ::unlinkat(cache, name.c_str(), 0);
    ::close(cache);
}

// ---------------------------------------------------------------- the list

bool Store::due() const {
    if (!tried) return true;
    if (live) return Clock::now() - fetched_at >= kept;
    return Clock::now() - tried_at >= failed_again;
}

bool Store::refreshing() const {
    return (working && doing_kind == Job::Kind::Refresh)
           || std::any_of(jobs.begin(), jobs.end(), [](const Job& j) { return j.kind == Job::Kind::Refresh; });
}

bool Store::signed_text(const Text& text) const { return signature_ok(text.json, text.signature, key, limits.run); }

bool Store::read(const Text& text, List& out, std::string& why) const {
    if (!read_list(text.json, out, why)) {
        why = sentence(why);
        return false;
    }
    if (held_list && out.serial < list.serial) {
        why = "The list that came is older than the one held";
        return false;
    }
    return true;
}

bool Store::fetch_list(bool forced) {
    {
        std::lock_guard<std::mutex> held(lock);
        if (!forced && !due()) return false; // queued when it was due, fetched since
        tried = true;
        tried_at = Clock::now();
        doing.step = "catalog";
    }
    Text text;
    List came;
    std::string why;
    bool checked = false;
    for (int tries = 0; tries < 2 && !checked; ++tries) { // both fetched once more where the signature is not the list's
        auto result = get_text(sources.list, most_bytes, text.json);
        if (result.error == FetchError::None) result = get_text(sources.list + ".sig", most_signature, text.signature);
        why = result.error == FetchError::None ? "" : "The list could not be fetched: " + result.why;
        if (halt || !why.empty()) break;
        checked = signed_text(text);
    }
    if (!checked && why.empty()) why = "The list could not be checked";
    const bool good = !halt && checked && read(text, came, why);
    if (halt) {
        std::lock_guard<std::mutex> held(lock);
        tried = false; // stopped: no attempt, asked for again when next due
        return false;
    }
    if (!good) {
        std::lock_guard<std::mutex> held(lock);
        live = false;
        list_error = why;
        return false;
    }
    hold(std::move(came), std::move(text), std::time(nullptr), true);
    look_at_card();
    if (!halt) save_list();
    return true;
}

// The list from now on; what of it is on the card is looked at next (look_at_card()).
void Store::hold(List next, Text text, std::time_t at, bool fetched) {
    {
        std::lock_guard<std::mutex> held(lock);
        list = std::move(next);
        list_text = std::move(text);
        held_list = true;
        list_at = at;
        live = fetched;
        if (fetched) {
            fetched_at = Clock::now();
            list_error.clear();
        }
    }
}

// As the card's copy: what is shown when the internet is not there. Written only where it is another than the card's;
// the same one is only dated anew, as its time says when the list was last known to be the latest. Best effort.
void Store::save_list() const {
    std::string unused;
    const int cache = open_cache(true, unused);
    if (cache < 0) return;
    Text there;
    if (schwung::read_small_at(cache, list_file, most_bytes, there.json) && there.json == list_text.json
        && schwung::read_small_at(cache, signature_file, most_signature, there.signature) && there.signature == list_text.signature) {
        struct timespec times[2] {};
        times[0].tv_sec = times[1].tv_sec = list_at;
        ::utimensat(cache, list_file, times, AT_SYMLINK_NOFOLLOW);
    } else if (schwung::write_whole_at(cache, list_file, list_text.json)) schwung::write_whole_at(cache, signature_file, list_text.signature);
    ::close(cache);
}

bool Store::have_list(std::string& why) {
    bool fetch = false;
    {
        std::lock_guard<std::mutex> held(lock);
        fetch = !held_list || due();
    }
    if (fetch) fetch_list(!held_list); // none held: tried now, however soon after the last try
    if (held_list) return true;
    std::lock_guard<std::mutex> held(lock);
    why = list_error.empty() ? "There is no list yet" : list_error;
    return false;
}

Store::There Store::look_at(const std::string& top, const Entry& entry) {
    There out {placed(top, entry, &sums), false};
    if (out.copy.state != OnCard::Absent && !entry.panel.empty() && !list.panels.url.empty()) // without the panels' zip, none to be had
        out.no_panel = !has_panel(top, entry);
    return out;
}

// The libraries are read here, without the lock; what was seen before is kept where the card cannot be read, or is going.
bool Store::look_at_card() {
    std::map<std::string, There> found;
    std::string why;
    const std::string top = card_top(why);
    if (top.empty()) return false;
    for (const auto& entry : list.entries) {
        if (halt) return false;
        auto one = look_at(top, entry);
        if (one.copy.state != OnCard::Absent) found.emplace(entry.id, std::move(one));
    }
    // A folder that cannot be read looks like one that is not there.
    std::error_code error;
    const std::filesystem::directory_iterator plugins(top + "/Melodee/Plugins", error);
    if ((error && error != std::errc::no_such_file_or_directory) || card_top(why).empty()) return false;
    std::lock_guard<std::mutex> held(lock);
    places = std::move(found);
    return true;
}

// ---------------------------------------------------------------- the card's jobs

const Entry* Store::find(const std::string& id) const {
    const auto found = std::find_if(list.entries.begin(), list.entries.end(), [&](const Entry& e) { return e.id == id; });
    return found == list.entries.end() ? nullptr : &*found;
}

// The other entries' ids among the words of `needs` ("good, echo"); any other word is passed over.
std::vector<std::string> Store::needs_of(const Entry& entry) const {
    std::vector<std::string> out;
    const char* const between = ", ";
    for (size_t from = entry.needs.find_first_not_of(between); from != std::string::npos;) {
        const size_t to = std::min(entry.needs.find_first_of(between, from), entry.needs.size());
        const std::string id = entry.needs.substr(from, to - from);
        if (id != entry.id && find(id)) out.push_back(id);
        from = entry.needs.find_first_not_of(between, to);
    }
    return out;
}

bool Store::on_card(const std::string& id) const { return places.count(id) != 0; }

// The installed ones that need `id`, but those it needs itself: two that need each other could not be removed at all.
std::vector<std::string> Store::needing(const std::string& id) const {
    std::vector<std::string> out;
    const auto* needed = find(id);
    const auto its = needed ? needs_of(*needed) : std::vector<std::string>();
    for (const auto& entry : list.entries) {
        if (entry.needs.empty() || !on_card(entry.id) || std::find(its.begin(), its.end(), entry.id) != its.end()) continue;
        const auto needs = needs_of(entry);
        if (std::find(needs.begin(), needs.end(), id) != needs.end()) out.push_back(entry.id);
    }
    return out;
}

bool Store::install_with_needs(const std::string& id, std::string& why) {
    if (card_top(why).empty() || !have_list(why)) return false;
    const auto* asked = find(id);
    if (!asked) {
        why = "It is not in the list";
        return false;
    }
    // What it needs and is not there, each after what it needs itself; one that needs itself, through others, once.
    std::vector<const Entry*> order, open {asked};
    std::vector<std::string> seen {id};
    while (!open.empty()) {
        const Entry* each = open.back();
        const Entry* first = nullptr;
        for (const auto& need_id : needs_of(*each))
            if (!first && !on_card(need_id) && std::find(seen.begin(), seen.end(), need_id) == seen.end()) first = find(need_id);
        if (first) {
            seen.push_back(first->id);
            open.push_back(first);
            continue;
        }
        order.push_back(each);
        open.pop_back();
    }
    std::string notes;
    for (const Entry* each : order) {
        if (!install_one(*each, why)) {
            if (each != asked && !halt) why = asked->name + " needs " + each->name + ", which did not install: " + why;
            return false;
        }
        add_line(notes, why);
        if (const std::string top = halt ? std::string() : card_top(why); !top.empty()) { // there for what comes after it
            auto there = look_at(top, *each);
            std::lock_guard<std::mutex> held(lock);
            places[each->id] = std::move(there);
        }
    }
    why = notes;
    return true;
}

bool Store::install_one(const Entry& entry, std::string& why) {
    why.clear();
    const bool wants_panel = !entry.panel.empty();
    bool panel = wants_panel && have_panels();
    const bool fetch_panel = wants_panel && !panel && !list.panels.url.empty();
    const uint64_t total = entry.size + (fetch_panel ? list.panels.size : 0);
    step(entry.id, "download", 0, total);

    const int cache = open_cache(true, why);
    if (cache < 0) return false;
    struct statvfs room {};
    const uint64_t free_bytes = limits.room ? limits.room(cache) : ::fstatvfs(cache, &room) == 0 ? uint64_t(room.f_bavail) * room.f_frsize : unknown_room;
    ::close(cache);
    if (const uint64_t needed = total + entry.card + limits.reserve; free_bytes < needed) {
        why = "The card is too full: " + entry.name + " needs " + std::to_string((needed >> 20) + 1) + " MB free";
        return false;
    }

    if (!fetch_zip(entry, entry.url, entry.sha256, entry.size, zip_file, 0, total, why)) return false;
    std::string panel_why;
    if (fetch_panel) panel = fetch_zip(entry, list.panels.url, list.panels.sha256, list.panels.size, panels_part, entry.size, total, panel_why);
    const std::string top = halt ? std::string() : card_top(why);
    if (top.empty()) return false; // what came is removed as the card is lent, or comes back
    step(entry.id, "install");
    const std::string folder = top + "/Melodee/" + cache_folder + "/";
    const bool ok = install_plugin(top, entry, folder + zip_file, panel ? folder + panels_file : std::string(), halt, why);
    if (!halt) remove_downloads();
    if (ok && wants_panel && !panel)
        add_line(why, entry.name + " is installed, but its panel " + (has_panel(top, entry) ? "was not updated" : "is missing") + (panel_why.empty() ? "" : ": " + panel_why));
    return ok;
}

// A zip of the list's into the cache folder as `name`; panels_part, once it is the file the list names, as panels_file.
// `base` and `total`: the job's progress before it, and in all.
bool Store::fetch_zip(const Entry& entry, const std::string& url, const std::string& sha256, uint64_t size, const char* name,
                      uint64_t base, uint64_t total, std::string& why) {
    int cache = -1, file = -1, write_error = 0;
    uint64_t done = 0;
    bool other = false; // not the file the list names: by the length said, by what came, or by its sum
    schwung::Sha256 sum;
    melodee::net::Into into;
    // Each try into a file opened for it in the card's folder (a card that goes takes it along), closed before the
    // network is asked for.
    into.open = [&](std::string& open_why) {
        cache = open_cache(true, open_why);
        if (cache < 0) return false;
        file = ::openat(cache, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (file < 0) {
            open_why = std::string("the card cannot be written: ") + std::strerror(errno);
            ::close(cache);
            return false;
        }
        done = 0;
        write_error = 0;
        other = false;
        sum = {};
        step(entry.id, "download", base, total);
        return true;
    };
    into.size = [&](uint64_t said) { other = said != size; };
    into.take = [&](const char* data, size_t n) {
        if (other || !schwung::write_all(file, data, n, write_error)) return false;
        sum.add(reinterpret_cast<const unsigned char*>(data), n);
        done += n;
        std::lock_guard<std::mutex> held(lock);
        doing.done = base + done;
        return true;
    };
    into.close = [&](const FetchResult& result) {
        const bool closed = ::close(file) == 0;
        if (result.error == FetchError::TooLarge) other = true;
        if (result.error == FetchError::None) {
            other = other || done != size || sum.hex() != sha256;
            if (!closed) write_error = EIO;
        }
        const bool good = result.error == FetchError::None && !other && !write_error;
        if (good && !std::strcmp(name, panels_part) && ::renameat(cache, name, cache, panels_file) != 0) write_error = errno;
        // Stopped: the card may be going. What came is removed as it is lent, or when it is back.
        if ((!good || write_error) && !halt) ::unlinkat(cache, name, 0);
        ::close(cache);
    };
    std::string address = url;
    if (address.rfind(std::string(github) + "/", 0) == 0) address = sources.github + address.substr(std::strlen(github));
    const auto got = get(address, limits.zip_most_seconds, limits.zip_idle_seconds, size, into);
    if (halt) why = stopped_why();
    else if (other) why = other_file;
    else if (write_error) why = std::string("the card cannot be written: ") + std::strerror(write_error);
    else if (got.error != FetchError::None) why = "the download failed: " + got.why;
    else return true;
    return false;
}

bool Store::have_panels() const {
    std::string why;
    const int cache = open_cache(false, why);
    if (cache < 0) return false;
    const int file = ::openat(cache, panels_file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    ::close(cache);
    if (file < 0) return false;
    struct stat about {};
    const bool same = ::fstat(file, &about) == 0 && S_ISREG(about.st_mode) && uint64_t(about.st_size) == list.panels.size
                      && schwung::sha256_of(file, why) == list.panels.sha256;
    ::close(file);
    return same;
}

bool Store::remove_one(const std::string& id, bool all_go, std::string& why) {
    const auto* entry = find(id);
    if (!entry) {
        why = held_list ? "It is not in the list" : "The list has not been read yet";
        return false;
    }
    if (const auto by = needing(id); !by.empty()) {
        std::vector<std::string> names;
        for (const auto& each : by) names.push_back(find(each)->name);
        why = entry->name + " is needed by " + joined(names) + ": remove " + (by.size() > 1 ? "those" : "it") + " first";
        return false;
    }
    step(id, "remove");
    const std::string top = card_top(why);
    return !top.empty() && remove_plugin(top, *entry, why, &halt, all_go);
}

bool Store::update_every(std::string& why) {
    if (card_top(why).empty() || !have_list(why)) return false;
    std::vector<std::string> newer;
    for (const auto& [id, there] : places)
        if (there.copy.state == OnCard::Other && there.copy.recorded) newer.push_back(id);
    std::string failed, notes;
    for (const auto& id : newer) {
        std::string reason;
        if (!install_with_needs(id, reason)) add_line(failed, (find(id) ? find(id)->name : id) + ": " + reason);
        else add_line(notes, reason);
        if (halt) break;
    }
    why = failed.empty() ? notes : failed;
    return failed.empty();
}

// ---------------------------------------------------------------- the state

schwung::ManagerState Store::state() {
    std::lock_guard<std::mutex> held(lock);
    if (started && !stopping && due() && !refreshing() && jobs.size() < most_jobs) {
        jobs.push_back({Job::Kind::Refresh, "", false});
        wake.notify_all();
    }
    schwung::ManagerState out;
    out.plugin_list = true;
    out.live = live;
    out.catalog_at = held_list ? list_at : 0;
    out.catalog_age = held_list ? int64_t(std::max<std::time_t>(0, std::time(nullptr) - list_at)) : -1;
    out.catalog_error = list_error;
    out.network = network_state;
    out.network_why = network_why;
    out.card = current;
    const bool following = started && (taking_up || (!wanted.empty() && current_turn != wanted_turn));
    out.working = working || following;
    if (working) out.job = doing;
    else if (following) out.job = {"refresh", "", "catalog", 0, 0};
    for (const auto& j : jobs)
        if (j.kind != Job::Kind::Refresh || j.forced) out.queue.push_back({kind_name(j.kind), j.id, "", 0, 0});
    out.have_last = have_last;
    out.last = last;
    out.lasts = lasts;
    for (const auto& entry : list.entries) {
        schwung::ModuleState one;
        one.id = entry.id;
        one.name = entry.name;
        one.description = entry.about;
        one.author = entry.author;
        one.type = entry.type == "instrument" ? "sound_generator" : entry.type == "midi-fx" ? "midi_fx" : "audio_fx";
        one.subcategory = entry.group;
        one.latest = entry.version;
        one.in_catalog = true;
        one.size = entry.size;
        one.needs = needs_of(entry);
        if (const auto there = places.find(entry.id); there != places.end()) {
            const bool same = there->second.copy.state == OnCard::Same;
            one.installed = true;
            one.installed_version = same ? entry.version : std::string();
            one.update = !same;
            one.folder = there->second.copy.folder;
            one.takes_all = !there->second.copy.recorded;
            if (there->second.no_panel) one.again = "Its panel is missing";
            one.needed_by = needing(entry.id);
        }
        out.modules.push_back(std::move(one));
    }
    return out;
}

} // namespace store
