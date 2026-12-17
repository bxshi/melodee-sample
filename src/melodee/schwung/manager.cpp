// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Portions adapted from Schwung's schwung-manager/main.go (v1.10.0): its CatalogService (the copies kept, how old they
// are) and installModuleWithDeps(): Copyright (c) 2025-2026 Charles Vestal, MIT License (licenses/Schwung-LICENSE.txt).
#include "melodee/schwung/manager.h"
#include "melodee/schwung/archive.h"
#include "melodee/schwung/mpc_device.h"
#include <juce_core/juce_core.h>
#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

namespace schwung {
namespace {

namespace fs = std::filesystem;
using melodee::net::FetchError;
using melodee::net::FetchResult;

// Schwung Manager's own (main.go: its -catalog-url default, defaultReleaseMetaURL, rawGitHubBase), and where GitHub's
// releases are.
constexpr const char* schwung_catalog = "https://raw.githubusercontent.com/charlesvestal/schwung/main/module-catalog.json";
constexpr const char* schwung_metadata = "https://charlesvestal.github.io/schwung-catalog-site/data/release-metadata.json";
constexpr const char* schwung_raw = "https://raw.githubusercontent.com";
constexpr const char* github = "https://github.com"; // as latest_asset() names it

// In the card's Schwung folder, beside modules/: the manager's own, which may all be deleted.
constexpr const char* cache_folder = "manager-cache";
constexpr const char* catalog_copy = "catalog.json";
constexpr const char* metadata_copy = "release-metadata.json";
constexpr const char* download_file = "download.tar.gz";
constexpr const char* python_file = "python.tar.gz"; // a module's Python release (python.h), while it installs
constexpr const char* upload_prefix = "upload-"; // upload-<n>.tar.gz: each upload's own file (the name sent only shown)

constexpr auto failed_again = std::chrono::minutes(1); // a catalog that would not come: asked again after
constexpr auto look_again = std::chrono::seconds(3);   // the view given the card again, while nothing else is done
constexpr uint64_t room_step = 256u << 10;             // a download's room looked at again after this much more
constexpr uint64_t unknown_room = std::numeric_limits<uint64_t>::max();

enum Kind { refresh_job, install_job, remove_job, update_job, file_job, setting_job };
const char* kind_name(int kind) {
    switch (kind) {
    case install_job: return "install";
    case remove_job: return "remove";
    case update_job: return "update_all";
    case file_job: return "install_file";
    case setting_job: return "setting";
    default: return "refresh";
    }
}

// At most `most` bytes of text from the internet, for a reason.
std::string shown(const std::string& text, size_t most = 200) { return text.size() <= most ? text : text.substr(0, most) + "..."; }
std::string megabytes(uint64_t bytes, bool up = true) { return std::to_string((bytes + (up ? (1u << 20) - 1 : 0)) >> 20) + " MB"; }
std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item : items) out += (out.empty() ? "" : ", ") + item;
    return out;
}

// A name a person reads, kept as the catalog keeps a module's (catalog.cpp: at most 128 bytes, no character cut in two),
// control characters as '?': a module's in a reason, an upload's as it was sent.
std::string shown_name(const std::string& text) {
    size_t at = std::min<size_t>(text.size(), 128);
    while (at > 0 && at < text.size() && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80) --at;
    std::string out;
    for (unsigned char c : text.substr(0, at)) out += c < 0x20 || c == 0x7f ? '?' : char(c);
    return out;
}

bool json_object(const std::string& text) {
    juce::var value;
    return !text.empty() && juce::JSON::parse(juce::String::fromUTF8(text.data(), int(text.size())), value).wasOk() && value.isObject();
}

// The file `name` in the folder `folder` (opened), at most `most` bytes, whole; false where it is not there, larger, or
// unreadable.
bool read_small_at(int folder, const char* name, uint64_t most, std::string& out, std::time_t* written = nullptr) {
    const int file = ::openat(folder, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0) return false;
    struct stat about {};
    bool ok = ::fstat(file, &about) == 0 && S_ISREG(about.st_mode) && uint64_t(about.st_size) <= most;
    out.assign(ok ? size_t(about.st_size) : 0, '\0');
    for (size_t at = 0; ok && at < out.size();) {
        const ssize_t got = ::read(file, &out[at], out.size() - at);
        if (got < 0 && errno == EINTR) continue;
        ok = got > 0;
        if (ok) at += size_t(got);
    }
    ::close(file);
    if (written) *written = about.st_mtime;
    return ok;
}

bool write_all(int file, const char* data, size_t n, int& error) {
    for (size_t at = 0; at < n;) {
        const ssize_t wrote = ::write(file, data + at, n - at);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) {
            error = wrote < 0 ? errno : ENOSPC;
            return false;
        }
        at += size_t(wrote);
    }
    return true;
}

// `text` as the file `name` in the folder `folder` (opened), whole or not at all: written beside, then renamed over it.
bool write_whole_at(int folder, const std::string& name, const std::string& text) {
    const std::string part = name + ".part";
    const int file = ::openat(folder, part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (file < 0) return false;
    int error = 0;
    const bool wrote = write_all(file, text.data(), text.size(), error);
    const bool closed = ::close(file) == 0; // once, whatever it says: its number may be another thread's file after
    if (wrote && closed && ::renameat(folder, part.c_str(), folder, name.c_str()) == 0) return true;
    ::unlinkat(folder, part.c_str(), 0);
    return false;
}

// Whether `folder` is `top` or below it, with the parts below it in `parts` (none: `top` itself).
bool within(const std::string& top, const std::string& folder, std::vector<std::string>& parts) {
    parts.clear();
    if (top.empty() || folder.empty()) return false;
    const fs::path inside = fs::path(folder).lexically_normal().lexically_relative(fs::path(top).lexically_normal());
    if (inside.empty()) return false;
    for (const auto& part : inside) {
        if (part == "..") return false;
        if (part != "." && !part.empty()) parts.push_back(part.string());
    }
    return true;
}
// The parts of `folder` below `top` ("Melodee", "Schwung"); empty where it is not below it.
std::vector<std::string> parts_below(const std::string& top, const std::string& folder) {
    std::vector<std::string> parts;
    return within(top, folder, parts) ? parts : std::vector<std::string>();
}

// Whether the folder `at` (opened) is the top of a mount of its own: a card's, not the folder it was mounted on, which
// is what is left there when the card goes (the MPC's own storage).
bool mount_of_its_own(int at) {
    struct stat self {}, above {};
    return ::fstat(at, &self) == 0 && ::fstatat(at, "..", &above, 0) == 0 && self.st_dev != above.st_dev;
}

// The folder `parts` lead to below the folder `at` (opened: the card's top `top`; closed here), opened; each made where
// it is not there yet (with `make`), one at a time, in the one opened before it, never a chain made by path: a card that
// goes meanwhile takes what is made with it. -1 with `why`.
int open_in(int at, const std::string& top, const std::vector<std::string>& parts, bool make, std::string& why) {
    for (size_t n = 0; n < parts.size(); ++n) {
        const char* name = parts[n].c_str();
        int next = ::openat(at, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0 && errno == ENOENT && make && (::mkdirat(at, name, 0755) == 0 || errno == EEXIST))
            next = ::openat(at, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) {
            const int error = errno;
            why = n == 0 && error == ENOENT ? "no card: " + top + " is no card's (it has no " + parts[0] + " folder)"
                                            : "the card cannot be written (" + parts[n] + "): " + std::strerror(error);
            ::close(at);
            return -1;
        }
        ::close(at);
        at = next;
    }
    return at;
}

// What a cut left of uploads in the cache folder (opened): each upload-<n>-<name> removed.
void clear_uploads(int cache) {
    const int copy = ::dup(cache); // fdopendir() takes it, and closedir() closes it
    DIR* folder = copy < 0 ? nullptr : ::fdopendir(copy);
    if (!folder) {
        if (copy >= 0) ::close(copy);
        return;
    }
    std::vector<std::string> names;
    while (const dirent* entry = ::readdir(folder))
        if (std::strncmp(entry->d_name, upload_prefix, std::strlen(upload_prefix)) == 0) names.emplace_back(entry->d_name);
    ::closedir(folder);
    for (const auto& name : names) ::unlinkat(cache, name.c_str(), 0);
}

bool network_failure(const FetchResult& r) {
    return r.error == FetchError::NoNetwork || r.error == FetchError::Certificate || (r.error == FetchError::Http && r.status >= 500);
}

juce::var str(const std::string& text) { return juce::var(juce::String::fromUTF8(text.data(), int(text.size()))); }
juce::var strs(const std::vector<std::string>& items) {
    juce::Array<juce::var> out;
    for (const auto& item : items) out.add(str(item));
    return juce::var(out);
}
const char* support_name(Support support) {
    return support == Support::Yes ? "yes" : support == Support::MoveOnly ? "move_only" : "not_working";
}

} // namespace

ManagerSources schwung_sources() {
    ManagerSources sources {schwung_catalog, schwung_metadata, schwung_raw, github};
    const std::pair<const char*, std::string*> given[] = {{"MELODEE_SCHWUNG_CATALOG", &sources.catalog},
                                                          {"MELODEE_SCHWUNG_METADATA", &sources.metadata},
                                                          {"MELODEE_SCHWUNG_RAW", &sources.raw},
                                                          {"MELODEE_SCHWUNG_GITHUB", &sources.github}};
    for (const auto& [name, field] : given) {
        const char* value = std::getenv(name);
        if (!value || !*value) continue;
        *field = value;
        if ((field == &sources.raw || field == &sources.github) && field->back() == '/') field->pop_back();
    }
    return sources;
}

Manager::Manager(ManagerSources given, ManagerLimits caps) : sources(std::move(given)), limits(std::move(caps)) {}

Manager::~Manager() { stop(); }

void Manager::start() {
    std::lock_guard<std::mutex> held(lock);
    if (started) return;
    try {
        thread = std::thread([this] { run(); });
        started = true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "schwung: the manager's thread would not start: %s\n", error.what());
    }
}

void Manager::stop() {
    {
        std::lock_guard<std::mutex> held(lock);
        if (!started) return;
        stopping = true;
        halt = true;
        halted_by = "Melodee stopped it";
    }
    wake.notify_all();
    settled.notify_all();
    if (thread.joinable()) thread.join();
    std::vector<Dropped> uploads; // queued and never installed: deleted as an install would have
    {
        std::lock_guard<std::mutex> held(lock);
        uploads.swap(dropped);
        for (const auto& job : jobs)
            if (job.kind == Job::Kind::File) uploads.push_back({job.id, wanted});
        started = stopping = working = again = false;
        jobs.clear();
        card_busy = false;
    }
    for (const auto& upload : uploads) delete_upload(upload);
}

bool Manager::running() const {
    std::lock_guard<std::mutex> held(lock);
    return started && !stopping;
}

void Manager::set_view(std::function<std::string(const std::string&)> given) {
    std::lock_guard<std::mutex> held(lock);
    show = std::move(given);
}

void Manager::set_network(std::function<bool(const std::atomic<bool>&)> given) {
    std::lock_guard<std::mutex> held(lock);
    need = std::move(given);
}

void Manager::set_card(const std::string& top) {
    std::lock_guard<std::mutex> held(lock);
    change_card(top);
}

bool Manager::release_card(unsigned wait_ms) {
    std::unique_lock<std::mutex> held(lock);
    lending = true; // the card stays mounted until this returns: what a job left on it can still be removed
    change_card("");
    if (!started) return true; // no thread: nothing of the manager's is open on it
    // Back once the thread has let go of it (it runs no job then, holds nothing open on it, and the view no longer
    // shows it), the uploads dropped with it are deleted, and no upload is coming onto it (one stops at its next part,
    // and removes what came).
    settled.wait_for(held, std::chrono::milliseconds(wait_ms), [&] {
        return stopping || (current.empty() && current_turn == wanted_turn && dropped.empty() && uploading == 0);
    });
    return current.empty() && !card_busy && uploading == 0;
}

// Lock held. What runs on the card that goes ends (a fetch within a second, a wait for the network at once, an unpack at
// its next megabyte; a swap begun is finished), what was queued for it goes, and the thread follows; a refresh begun
// without a card ends too when one comes, to run again once it is taken up.
void Manager::change_card(const std::string& top) {
    if (top == wanted) return;
    const std::string was = wanted;
    wanted = top;
    ++wanted_turn;
    if (!top.empty()) lending = false;
    const char* reason = top.empty() ? (lending ? "the card was lent" : "the card was taken out")
                       : was.empty() ? "a card was put in" : "another card was put in";
    for (auto it = jobs.begin(); it != jobs.end();) {
        if (it->kind == Job::Kind::Refresh) {
            ++it;
            continue;
        }
        last = {int(it->kind), it->shown(), reason, false};
        have_last = true;
        ++lasts;
        if (it->kind == Job::Kind::File) dropped.push_back({it->id, was});
        it = jobs.erase(it);
    }
    const bool refreshing_now = working && doing.kind == int(Job::Kind::Refresh);
    if (!current.empty() || refreshing_now) {
        if (!halt.exchange(true)) halted_by = reason; // (the first reason kept: out, then in at once, is out)
        if (refreshing_now) again = true;
    }
    wake.notify_all();
}

bool Manager::queue(Job job) {
    std::lock_guard<std::mutex> held(lock);
    if (!started || stopping) return false;
    for (auto& queued : jobs)
        if (queued.kind == job.kind && queued.id == job.id && (job.kind != Job::Kind::Setting || queued.label == job.label)) {
            queued.value = job.value; // a setting typed again before it was saved: the last one
            return true;
        }
    const bool needs_card = job.kind != Job::Kind::Refresh;
    std::string refused;
    if (needs_card && wanted.empty()) refused = "no card: put one in (modules are kept on it)";
    else if (job.kind != Job::Kind::Refresh && job.kind != Job::Kind::UpdateAll && job.kind != Job::Kind::File && !valid_id(job.id))
        refused = "'" + shown(job.id) + "' is not a module's id";
    if (!refused.empty()) {
        last = {int(job.kind), job.shown(), refused, false};
        have_last = true;
        ++lasts;
        return false;
    }
    if (jobs.size() >= most_jobs) return false;
    jobs.push_back(std::move(job));
    wake.notify_all();
    return true;
}

bool Manager::refresh() { return queue({Job::Kind::Refresh, "", true, "", ""}); }
bool Manager::install(const std::string& id) { return queue({Job::Kind::Install, id, true, "", ""}); }
bool Manager::remove(const std::string& id) { return queue({Job::Kind::Remove, id, true, "", ""}); }
bool Manager::update_all() { return queue({Job::Kind::UpdateAll, "", true, "", ""}); }
bool Manager::set_setting(const std::string& id, const std::string& key, const std::string& value) {
    return queue({Job::Kind::Setting, id, true, key, value});
}
bool Manager::install_file(const std::string& path) { return queue({Job::Kind::File, path, true, shown_name(fs::path(path).filename().string()), ""}); }

bool Manager::take_changed() { return changed.exchange(false); }

bool Manager::knows(const std::string& id, bool installed_too) const {
    std::lock_guard<std::mutex> held(lock);
    if (held_catalog && find_module(catalog, id)) return true;
    return installed_too && std::any_of(installed.begin(), installed.end(), [&](const Installed& i) { return i.id == id; });
}

bool Manager::has_card() const {
    std::lock_guard<std::mutex> held(lock);
    return !wanted.empty();
}

bool Manager::busy_with_card() const {
    std::lock_guard<std::mutex> held(lock);
    return card_busy || (!current.empty() && current_turn != wanted_turn);
}

// ---------------------------------------------------------------- the thread

void Manager::run() {
    // Whatever the thread that started it runs at, this one takes what the screen and the controls leave: ordinary, a
    // little below them. Where Melodee keeps its threads off the audio's cores, it does so for this one as for every
    // thread of its own (MelodeeApp::keep_rest_off()); started on the service thread, it begins where that one is.
    sched_param normal {};
    sched_setscheduler(0, SCHED_OTHER, &normal);
    setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 5);
    std::unique_lock<std::mutex> held(lock);
    while (!stopping) {
        try {
            pass(held);
        } catch (...) { // never out of the thread, which would end Melodee: that pass ends, the next one comes
            if (!held.owns_lock()) held.lock();
            std::fprintf(stderr, "schwung: the manager failed a step and goes on\n");
            working = again = false;
            card_busy = false;
            doing = {};
            settled.notify_all();
            wake.wait_for(held, look_again);
        }
    }
}

// Lock held on entry and on return: the card followed, a job done, the card shown again, or a wait.
void Manager::pass(std::unique_lock<std::mutex>& held) {
    if (current_turn != wanted_turn || !dropped.empty()) {
        follow_card(held);
        return;
    }
    if (!jobs.empty()) {
        const Job job = std::move(jobs.front());
        jobs.pop_front();
        halt = false;
        halted_by.clear();
        again = false;
        working = true;
        card_busy = !current.empty();
        doing = {int(job.kind), job.shown(), "", 0, 0};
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
        if (!fault.empty()) { // that job ends with it as its reason; the thread, and Melodee, go on
            std::fprintf(stderr, "schwung: the manager's %s job failed: %s\n", kind_name(int(job.kind)), fault.c_str());
            if (job.kind == Job::Kind::Refresh) {
                live = false;
                catalog_error = "The catalog could not be fetched: Melodee failed (" + fault + ")";
            } else {
                last = {int(job.kind), doing.id, "Melodee failed: " + fault, false};
                have_last = true;
                ++lasts;
                changed = true;
            }
        }
        if (again && !stopping) { // ended for a card that came: run again once it is taken up (first in the queue)
            const auto queued = std::find_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.kind == Job::Kind::Refresh; });
            if (queued != jobs.end()) queued->forced = queued->forced || job.forced;
            else jobs.push_front(job);
        }
        again = false;
        working = false;
        card_busy = false;
        doing = {};
        settled.notify_all();
        return;
    }
    // The card given to the view again now and then (one not read whole, as it was going or failing, is read again
    // then: not at each pass of the service thread).
    if (!current.empty() && Clock::now() - shown_at >= look_again) {
        const std::string top = current;
        held.unlock();
        show_card(top);
        held.lock();
        shown_at = Clock::now();
        return;
    }
    wake.wait_for(held, look_again);
}

std::string Manager::show_card(const std::string& top) {
    std::function<std::string(const std::string&)> hook;
    {
        std::lock_guard<std::mutex> held(lock);
        hook = show;
    }
    try {
        if (hook) return hook(top);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "schwung: the card not shown to modules: %s\n", error.what());
    } catch (...) {
        std::fprintf(stderr, "schwung: the card not shown to modules\n");
    }
    return top.empty() ? top : top + "/Melodee/Schwung";
}

// Lock held on entry and on return; one step each time, the loop comes back for the next. Uploads of jobs dropped:
// deleted first, while the card they were sent for may still be there. A card that goes (or the same one, out and in
// again): let go of first (this thread runs no job now, and keeps nothing open between them), what a job stopped for a
// lend left removed while the card is still mounted, then taken from modules' view. A card that comes: shown to modules
// first, then, where it is a mount of its own, what a cut left on it finished, its copies of the catalog read, what is
// installed on it read.
void Manager::follow_card(std::unique_lock<std::mutex>& held) {
    if (!dropped.empty()) {
        const auto uploads = std::move(dropped);
        dropped.clear();
        held.unlock();
        for (const auto& upload : uploads) delete_upload(upload);
        held.lock();
        return;
    }
    taken_up = false; // no upload begins until the card coming is taken up whole
    if (!current.empty()) {
        const bool lent = lending;
        held.unlock();
        if (lent) remove_download();
        show_card("");
        held.lock();
        current.clear();
        folder.clear();
        installed.clear();
        card_busy = false;
        settled.notify_all();
        return;
    }
    current_turn = wanted_turn;
    if (wanted.empty()) {
        settled.notify_all();
        return;
    }
    const std::string top = wanted;
    current = top;
    card_busy = true;
    halt = false;
    halted_by.clear();
    held.unlock();
    const std::string schwung = show_card(top);
    held.lock();
    folder = schwung;
    held.unlock();
    std::vector<Installed> found;
    try {
        std::string here, unused, why;
        if (!halt && card_mounted(here, unused, why)) {
            finish_interrupted(schwung + "/modules");
            const int cache = open_cache(false, why);
            if (cache >= 0) { // what a cut left of the manager's own (uploads too), then its copies
                for (const std::string& name : {std::string(download_file), std::string(python_file), std::string(catalog_copy) + ".part",
                                                std::string(metadata_copy) + ".part"})
                    ::unlinkat(cache, name.c_str(), 0);
                clear_uploads(cache);
                load_copies(cache);
                ::close(cache);
            }
            found = installed_in(schwung + "/modules");
        }
    } catch (const std::exception& error) { // the card taken up all the same: what can be read of it is read later
        std::fprintf(stderr, "schwung: the card could not be read: %s\n", error.what());
    } catch (...) {
        std::fprintf(stderr, "schwung: the card could not be read\n");
    }
    held.lock();
    shown_at = Clock::now();
    if (held_catalog) from_catalog(catalog, found);
    installed = std::move(found);
    card_busy = false;
    taken_up = true;
    settled.notify_all();
}

void Manager::work(const Job& job) {
    if (job.kind == Job::Kind::Refresh) {
        fetch_catalog(job.forced);
        if (job.forced && !halt) look_at_card(); // asked for: the card looked at again too (modules copied onto it)
        return;
    }
    std::string why, id = job.id;
    bool ok = false;
    switch (job.kind) {
    case Job::Kind::Install: ok = install_with_needs(job.id, why); break;
    case Job::Kind::Remove: ok = remove_one(job.id, why); break;
    case Job::Kind::UpdateAll: ok = update_every(why); break;
    case Job::Kind::File: ok = install_upload(job, id, why); break;
    case Job::Kind::Setting: ok = save_setting(job, why); break;
    default: break;
    }
    if (!ok && halt) why = stopped_why();
    if (!halt) look_at_card();
    std::lock_guard<std::mutex> held(lock);
    changed = true; // plug-ins look again, whatever part of it was done
    last = {int(job.kind), id, why, ok};
    have_last = true;
        ++lasts;
}

void Manager::look_at_card() {
    std::string top, schwung, why;
    if (!card_mounted(top, schwung, why)) return; // what was read before kept: the card may be going
    auto found = installed_in(schwung + "/modules");
    std::lock_guard<std::mutex> held(lock);
    if (held_catalog) from_catalog(catalog, found);
    installed = std::move(found);
}

std::string Manager::stopped_why() const {
    std::lock_guard<std::mutex> held(lock);
    return halted_by.empty() ? "stopped" : halted_by;
}

void Manager::step(const std::string& id, const char* name, uint64_t done, uint64_t total) {
    std::lock_guard<std::mutex> held(lock);
    doing.id = id;
    doing.step = name;
    doing.done = done;
    doing.total = total;
}

FetchResult Manager::get(const std::string& url, unsigned timeout_s, unsigned idle_s, uint64_t most, const Into& into) {
    for (int tries = 0;; ++tries) {
        std::string why;
        if (!into.open(why)) return {FetchError::Write, 0, why};
        auto result = melodee::net::fetch(url, timeout_s, most, into.take, halt, into.size, idle_s);
        into.close(result);
        noted(result);
        if (tries > 0 || !network_failure(result) || halt) return result;
        // The internet asked for (the computer's, over USB), with nothing of the card's open, so a lend waits for
        // nothing; given `halt`, so a lend or stop() ends the wait. Then once more, unless there is none.
        std::function<bool(const std::atomic<bool>&)> ask;
        {
            std::lock_guard<std::mutex> held(lock);
            ask = need;
        }
        const bool there = !ask || ask(halt);
        if (halt) return {FetchError::Stopped, 0, "stopped"};
        if (!there) return result;
    }
}

FetchResult Manager::get_text(const std::string& url, std::string& text) {
    const Into into {[&](std::string&) {
                         text.clear();
                         return true;
                     },
                     [&](const char* data, size_t n) {
                         text.append(data, n);
                         return true;
                     },
                     {}, [](const FetchResult&) {}};
    return get(url, limits.list_seconds, 0, limits.most_list, into);
}

// ---------------------------------------------------------------- the card's folders

int Manager::open_top(const std::string& top, std::string& why) const {
    const int at = top.empty() ? -1 : ::open(top.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (at < 0) {
        why = "no card: put one in (modules are kept on it)";
        return -1;
    }
    bool own = false;
    try {
        own = limits.mounted ? limits.mounted(at) : mount_of_its_own(at);
    } catch (...) {
        own = false;
    }
    if (!own) { // the folder a card was mounted on (the MPC's own storage), whatever an older Melodee left in it
        ::close(at);
        why = "no card: " + top + " is no card's (no card is mounted there)";
        return -1;
    }
    return at;
}

int Manager::open_below(const std::string& top, const std::vector<std::string>& parts, bool make, std::string& why) const {
    const int at = open_top(top, why);
    return at < 0 ? -1 : open_in(at, top, parts, make, why);
}

int Manager::open_cache(bool make, std::string& why) {
    std::string top, schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
        schwung = folder;
    }
    auto parts = parts_below(top, schwung);
    if (parts.empty()) {
        why = "no card: put one in (modules are kept on it)";
        return -1;
    }
    parts.push_back(cache_folder);
    return open_below(top, parts, make, why);
}

// The card taken up, and its Schwung folder, where its top is still a mount of its own: checked before each path the
// installer is given (it opens them by path), so none leads into the MPC's own storage.
bool Manager::card_mounted(std::string& top, std::string& schwung, std::string& why) {
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
        schwung = folder;
    }
    if (schwung.empty()) {
        why = "no card: put one in (modules are kept on it)";
        return false;
    }
    const int at = open_top(top, why);
    if (at < 0) return false;
    ::close(at);
    return true;
}

uint64_t Manager::room_at(int file) const {
    if (limits.room) return limits.room(file);
    struct statvfs room {};
    return ::fstatvfs(file, &room) == 0 ? uint64_t(room.f_bavail) * room.f_frsize : unknown_room;
}

// An upload, deleted: on the card it was sent for, through that card's folders while it is still a mount of its own
// (never by a path that may now lead into the MPC's own storage; a card that went keeps it); elsewhere, by its path.
void Manager::delete_upload(const Dropped& upload) const {
    const fs::path path(upload.path);
    const std::string name = path.filename().string();
    std::vector<std::string> parts;
    if (name.empty() || name == "." || name == "..") return;
    if (!within(upload.top, path.parent_path().string(), parts)) {
        ::unlink(upload.path.c_str());
        return;
    }
    std::string why;
    const int at = open_below(upload.top, parts, false, why);
    if (at < 0) return;
    ::unlinkat(at, name.c_str(), 0);
    ::close(at);
}

void Manager::remove_download() {
    std::string why;
    const int cache = open_cache(false, why);
    if (cache < 0) return;
    ::unlinkat(cache, download_file, 0);
    ::unlinkat(cache, python_file, 0);
    ::close(cache);
}

void Manager::noted(const FetchResult& result) {
    std::lock_guard<std::mutex> held(lock);
    switch (result.error) {
    case FetchError::None:
    case FetchError::Http:
    case FetchError::TooLarge:
    case FetchError::Write: network_state = "online"; network_why.clear(); break;
    case FetchError::NoNetwork: network_state = "offline"; network_why = result.why; break;
    case FetchError::Certificate: network_state = "certificate"; network_why = result.why; break;
    case FetchError::NoLibrary: network_state = "no_library"; network_why = result.why; break;
    default: break; // stopped, or another fault: says nothing of the network
    }
}

// ---------------------------------------------------------------- the catalog

bool Manager::due() const {
    if (!tried) return true;
    if (live) return Clock::now() - fetched_at >= kept;
    return Clock::now() - tried_at >= failed_again;
}

bool Manager::refreshing() const {
    if (working && doing.kind == int(Job::Kind::Refresh)) return true;
    return std::any_of(jobs.begin(), jobs.end(), [](const Job& j) { return j.kind == Job::Kind::Refresh; });
}

void Manager::fetch_catalog(bool forced) {
    {
        std::lock_guard<std::mutex> held(lock);
        if (!forced && tried && !due()) return; // queued when it was due, fetched since
        tried = true;
        tried_at = Clock::now();
        doing.step = "catalog";
    }
    std::string text, metadata;
    auto result = get_text(sources.catalog, text);
    const auto not_tried = [&] {
        std::lock_guard<std::mutex> held(lock);
        tried = false; // stopped: no attempt, asked again when next due
    };
    if (result.error == FetchError::Stopped) return not_tried();
    Catalog parsed;
    std::string why;
    if (result.error != FetchError::None) why = "The catalog could not be fetched: " + result.why;
    else if (!read_catalog(text, "", parsed, why)) why = "The catalog that came is not one: " + why;
    if (!why.empty()) {
        std::lock_guard<std::mutex> held(lock);
        live = false;
        catalog_error = why;
        return;
    }
    // Its release metadata, as Schwung Manager takes it: best effort, the last that came where it does not.
    result = get_text(sources.metadata, metadata);
    if (result.error == FetchError::Stopped) return not_tried();
    const bool fresh = result.error == FetchError::None && json_object(metadata);
    std::string using_metadata;
    {
        std::lock_guard<std::mutex> held(lock);
        using_metadata = fresh ? metadata : metadata_text;
    }
    Catalog dated; // the same, with when each version came out
    if (!using_metadata.empty() && read_catalog(text, using_metadata, dated, why)) parsed = std::move(dated);
    {
        std::lock_guard<std::mutex> held(lock);
        catalog = std::move(parsed);
        held_catalog = live = fetched = true;
        catalog_at = std::time(nullptr);
        fetched_at = Clock::now();
        catalog_error.clear();
        metadata_text = using_metadata;
        from_catalog(catalog, installed);
    }
    // The last good copies, on the card: what is shown when the internet is not there.
    if (halt) return;
    std::string unused;
    const int cache = open_cache(true, unused);
    if (cache < 0) return;
    write_whole_at(cache, catalog_copy, text);
    if (fresh) write_whole_at(cache, metadata_copy, metadata);
    ::close(cache);
}

// The card's copies (in its manager-cache/, opened), where they are newer than what is held (a card that comes, with
// nothing fetched yet).
void Manager::load_copies(int cache) {
    std::string text, metadata;
    std::time_t written = 0;
    if (!read_small_at(cache, catalog_copy, limits.most_list, text, &written)) return;
    read_small_at(cache, metadata_copy, limits.most_list, metadata);
    {
        std::lock_guard<std::mutex> held(lock);
        if (held_catalog && catalog_at >= written) return;
    }
    Catalog parsed;
    std::string why;
    if (!read_catalog(text, metadata, parsed, why)) return;
    std::lock_guard<std::mutex> held(lock);
    catalog = std::move(parsed);
    held_catalog = true;
    live = false;
    catalog_at = written;
    if (!metadata.empty()) metadata_text = metadata;
}

bool Manager::have_catalog(std::string& why) {
    bool none = false, fetch = false;
    {
        std::lock_guard<std::mutex> held(lock);
        none = !held_catalog;
        fetch = none || due();
    }
    if (fetch) fetch_catalog(none); // none held: tried now, however soon after the last try
    std::lock_guard<std::mutex> held(lock);
    if (held_catalog) return true;
    why = catalog_error.empty() ? "no catalog yet" : catalog_error;
    return false;
}

// ---------------------------------------------------------------- the card's jobs

// The card's folder for the manager's own, there or made: before anything is fetched for a module, so nothing is
// fetched for one that has nowhere to go.
bool Manager::card_ready(std::string& why) {
    const int cache = open_cache(true, why);
    if (cache < 0) return false;
    ::close(cache);
    return true;
}

std::vector<Installed> Manager::installed_now() {
    std::string top, schwung, why;
    auto found = card_mounted(top, schwung, why) ? installed_in(schwung + "/modules") : std::vector<Installed>();
    from_catalog(catalog, found); // (this thread alone changes the catalog: read without the lock)
    return found;
}

// A module as a person knows it, for a reason: the catalog's name, else the card's (its module.json's), else its id.
std::string Manager::name_of(const std::string& id, const std::vector<Installed>& here) const {
    if (const auto* module = held_catalog ? find_module(catalog, id) : nullptr; module && !module->name.empty()) return shown_name(module->name);
    for (const auto& one : here)
        if (one.id == id && !one.name.empty()) return shown_name(one.name);
    return shown_name(id);
}

bool Manager::install_with_needs(const std::string& id, std::string& why) {
    if (!card_ready(why) || !have_catalog(why)) return false;
    std::vector<std::string> order;
    if (!install_order(catalog, id, installed_now(), order, why)) return false;
    std::string notes;
    for (const auto& each : order) {
        const auto* module = find_module(catalog, each);
        if (!module) {
            why = shown_name(each) + " is not in the catalog";
            return false;
        }
        if (!install_module(*module, why)) {
            if (each != id && !halt) why = name_of(id) + " needs " + name_of(each) + ", which did not install: " + why;
            return false;
        }
        if (!why.empty()) notes += (notes.empty() ? "" : "; ") + name_of(each) + ": " + why; // installed, part of the old one held
    }
    why = notes;
    return true;
}

bool Manager::install_module(const CatalogModule& module, std::string& why) {
    why.clear();
    // The release: release.json on its default branch names it and its version; without one (or one that does not name
    // this module), the repository's latest release asset, module.json's own version kept (main.go
    // resolveDownloadURL()). One that cannot be reached at all is not guessed past.
    step(module.id, "release");
    Release release;
    if (!module.repo.empty() && !module.branch.empty()) {
        std::string text;
        const auto got = get_text(sources.raw + "/" + module.repo + "/" + module.branch + "/release.json", text);
        if (got.error == FetchError::None) {
            if (!read_release(text, module, release)) release = {};
        } else if (got.error != FetchError::Http) {
            why = got.error == FetchError::Stopped ? stopped_why() : "its release.json could not be fetched: " + got.why;
            return false;
        }
    }
    if (release.url.empty()) {
        release = latest_asset(module);
        if (release.url.rfind(github, 0) == 0) release.url = sources.github + release.url.substr(std::strlen(github));
    }
    if (release.url.empty()) {
        why = "the catalog names no download for it";
        return false;
    }
    if (!melodee::net::allowed(release.url)) {
        why = "its download is not an https address: " + shown(release.url);
        return false;
    }

    // The archive, then (for a module of python.h's table) its Python, onto the card; one progress for both.
    const bool python = needs_python(module.id);
    uint64_t fetched = 0;
    if (!download(module.id, release.url, download_file, 0, python ? sources.python.size : 0, fetched, why)) return false;
    bool have_python = false;
    if (python) {
        if (!fetch_python(module.id, fetched, why)) {
            if (!halt) remove_download();
            return false;
        }
        have_python = true;
    }

    // Unpacked beside the old version and swapped in (installer.h): stopped while it unpacks, the card is left for
    // finish_interrupted(); a swap begun is finished.
    step(module.id, "install");
    std::string top, schwung, installed_id;
    if (!card_mounted(top, schwung, why)) return false;
    const bool ok = install_archive(schwung + "/" + cache_folder + "/" + download_file, schwung + "/modules", module.id,
                                    release.version, installed_id, why, &halt, python_adder(have_python));
    if (!halt) remove_download();
    if (!ok && halt) why = stopped_why();
    return ok;
}

bool Manager::download(const std::string& id, const std::string& url, const char* name, uint64_t base, uint64_t more,
                       uint64_t& fetched, std::string& why, uint64_t known) {
    // Onto the card: each try into a file opened there for it (a card that goes takes it along), closed before the
    // network is asked; ended where what comes would leave the card less room than an unpack needs (archive.h
    // unpack_reserve), by the length the server says and, every so often, by what has come.
    int cache = -1, file = -1, write_error = 0;
    uint64_t done = 0, checked = 0, needed = 0, free_bytes = unknown_room;
    bool short_of_room = false;
    Into into;
    into.open = [&](std::string& open_why) {
        cache = open_cache(true, open_why);
        if (cache < 0) return false;
        file = ::openat(cache, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (file < 0) {
            open_why = std::string("the card cannot be written: ") + std::strerror(errno);
            ::close(cache);
            cache = -1;
            return false;
        }
        done = checked = needed = 0;
        write_error = 0;
        short_of_room = false;
        free_bytes = room_at(file);
        step(id, "download", base, base + known + more);
        return true;
    };
    into.take = [&](const char* data, size_t n) {
        if (needed || !write_all(file, data, n, write_error)) return false;
        done += n;
        if (done - checked >= room_step) {
            checked = done;
            if (const uint64_t room = room_at(file); room < limits.reserve) {
                short_of_room = true;
                free_bytes = room;
                return false;
            }
        }
        std::lock_guard<std::mutex> held(lock);
        doing.done = base + done;
        return true;
    };
    into.size = [&](uint64_t total) {
        if (free_bytes != unknown_room && total + limits.reserve > free_bytes) needed = total + limits.reserve;
        std::lock_guard<std::mutex> held(lock);
        doing.total = base + total + more;
    };
    into.close = [&](const FetchResult& result) {
        ::close(file);
        file = -1;
        // Not whole: not kept, but where it was stopped (the card may be going: left, cleared when it comes back,
        // removed when it is lent).
        if (result.error != FetchError::None && !halt) ::unlinkat(cache, name, 0);
        ::close(cache);
        cache = -1;
    };
    step(id, "download", base, base + known + more);
    const auto got = get(url, limits.module_most_seconds, limits.module_idle_seconds, known ? known : limits.most_module, into);
    if (got.error != FetchError::None) {
        if (got.error == FetchError::Stopped || halt) {
            why = stopped_why();
            return false;
        }
        why = needed ? "not enough room on the card: " + megabytes(needed) + " needed, " + megabytes(free_bytes, false) + " free"
            : short_of_room ? "not enough room on the card: what came leaves less than the " + megabytes(limits.reserve)
                                  + " installing needs free"
            : write_error ? std::string("the card cannot be written: ") + std::strerror(write_error)
            : got.error == FetchError::TooLarge ? "its download is " + got.why
                                                : "its download failed: " + got.why;
        return false;
    }
    fetched = done;
    return true;
}

// The release, no more than its pinned length; its length and sum are checked on the copy it is unpacked from
// (add_python()).
bool Manager::fetch_python(const std::string& id, uint64_t base, std::string& why) {
    const std::string url = sources.github + "/" + sources.python.path;
    uint64_t fetched = 0;
    if (!download(id, url, python_file, base, 0, fetched, why, sources.python.size)) {
        if (!halt) why = "its Python: " + why;
        return false;
    }
    return true;
}

AddToModule Manager::python_adder(bool& fetched) {
    return [this, &fetched](const std::string& id, const std::string& folder, std::string& why) {
        if (!needs_python(id)) return true;
        if (!fetched && !fetch_python(id, 0, why)) return false; // a file sent: fetched now
        fetched = true;
        step(id, "install");
        std::string top, schwung;
        if (!card_mounted(top, schwung, why)) return false;
        std::string ram = limits.ram;
        if (ram.empty()) {
            const char* given = std::getenv("MELODEE_SCHWUNG_RUN");
            ram = given && *given ? given : run_folder;
        }
        return add_python(schwung + "/" + cache_folder + "/" + python_file, sources.python, folder, ram, &halt, why);
    };
}

bool Manager::remove_one(const std::string& id, std::string& why) {
    std::string top, schwung;
    if (!card_mounted(top, schwung, why)) return false;
    // Refused while an installed module needs it (main.go's removal rule): Remove it first.
    const auto here = installed_now();
    const auto by = needing(id, here);
    if (!by.empty()) {
        std::vector<std::string> names;
        for (const auto& each : by) names.push_back(name_of(each, here));
        why = name_of(id, here) + " is needed by " + joined(names) + ": remove " + (by.size() > 1 ? "those" : "it") + " first";
        return false;
    }
    step(id, "remove");
    if (!card_mounted(top, schwung, why)) return false;
    return remove_module(schwung + "/modules", id, why);
}

bool Manager::save_setting(const Job& job, std::string& why) {
    std::string top, schwung;
    if (!card_mounted(top, schwung, why)) return false;
    for (const auto& module : installed_now())
        if (module.id == job.id) {
            step(job.id, "setting");
            if (!card_mounted(top, schwung, why)) return false;
            if (!set_secret(module.folder, job.label, job.value, why)) return false;
            why = job.value.find_first_not_of(' ') == std::string::npos ? "cleared" : "saved";
            for (const auto& setting : module.settings)
                if (setting.key == job.label) why = setting.label + " " + why;
            return true;
        }
    why = name_of(job.id) + " is not installed";
    return false;
}

bool Manager::update_every(std::string& why) {
    if (!card_ready(why) || !have_catalog(why)) return false;
    std::vector<std::string> newer;
    for (const auto& module : installed_now()) {
        const auto* listed = find_module(catalog, module.id);
        std::string reason;
        if (listed && support_of(*listed, reason) == Support::Yes && update_available(module.version, module.installed_at, *listed))
            newer.push_back(module.id);
    }
    std::string failed, notes;
    for (const auto& id : newer) {
        std::string reason;
        if (!install_with_needs(id, reason)) failed += (failed.empty() ? "" : "; ") + name_of(id) + ": " + reason;
        else if (!reason.empty()) notes += (notes.empty() ? "" : "; ") + reason;
        if (halt) break;
    }
    why = failed.empty() ? notes : failed;
    return failed.empty();
}

// Deleted afterwards, whatever came of it (on the card it was sent for: through that card while it is still there).
bool Manager::install_upload(const Job& job, std::string& id, std::string& why) {
    const std::string& path = job.id;
    id = job.label;
    std::string top, schwung, installed_id;
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
    }
    bool ok = false, have_python = false;
    if (card_ready(why) && card_mounted(top, schwung, why)) {
        step(id, "install");
        ok = install_archive(path, schwung + "/modules", "", "", installed_id, why, &halt, python_adder(have_python));
        if (ok) id = installed_id;
        if (!ok && halt) why = stopped_why();
        if (have_python && !halt) remove_download();
    }
    delete_upload({path, top});
    return ok;
}

// The page's thread. The file is the card's from the start: opened in the cache folder opened from the card's top
// (checked to be a mount of its own), never by a path, so what comes goes to that card or nowhere, as a download does.
// Lock held.
std::string Manager::upload_refused() const {
    if (wanted.empty()) return "no card: put one in (modules are kept on it)";
    if (!started || stopping) return "the manager is not running";
    if (!taken_up || current != wanted || current_turn != wanted_turn) return "the card is still being read: try again in a moment";
    if (jobs.size() >= most_jobs) return "the queue is full: try again once a job is done";
    return "";
}

Manager::Upload Manager::upload(const std::string& sent, uint64_t length, const std::function<long(char*, size_t)>& read, std::string& why) {
    why.clear();
    const std::string label = shown_name(sent); // only shown: the card's file is named here
    if (length > limits.most_module) {
        why = "it is " + megabytes(length) + ", and a module is " + megabytes(limits.most_module) + " at the most";
        return Upload::TooLarge;
    }
    uint64_t turn = 0;
    {
        std::lock_guard<std::mutex> held(lock);
        why = upload_refused();
        if (!why.empty()) return wanted.empty() ? Upload::NoCard : Upload::Busy;
        turn = wanted_turn;
        ++uploading;
    }
    // The card given since, or Melodee stopping: the upload ends. Lent, what came is removed at once, the card still
    // mounted (release_card() waits for this); pulled, it is left, as a cut download is, and cleared when the card is
    // back (follow_card()); Melodee stopping, the card is still there.
    bool keep = false;
    const auto gone = [&] {
        std::lock_guard<std::mutex> held(lock);
        if (!stopping && wanted_turn == turn) return false;
        keep = !stopping && !lending;
        why = stopping ? "Melodee stopped" : lending ? "the card was lent as the file came" : "the card was taken out as the file came";
        return true;
    };
    int cache = -1, file = -1;
    std::string file_name;
    const auto done = [&](Upload result) {
        if (file >= 0) ::close(file);
        if (cache >= 0) {
            if (!keep && !file_name.empty()) ::unlinkat(cache, file_name.c_str(), 0);
            ::close(cache);
        }
        std::lock_guard<std::mutex> held(lock);
        --uploading;
        settled.notify_all();
        return result;
    };
    // A write that fails as the card goes (pulled between one part's check and its write) is the card gone, said so.
    const auto failed = [&](const std::string& reason) {
        if (gone()) return done(Upload::CardGone);
        why = reason;
        return done(Upload::Failed);
    };
    cache = open_cache(true, why);
    if (cache < 0) return failed(why);
    for (int tries = 0; file < 0 && tries < 1000; ++tries) { // a name no other upload has, nor one a cut left
        {
            std::lock_guard<std::mutex> held(lock);
            file_name = upload_prefix + std::to_string(++uploads_made) + ".tar.gz";
        }
        file = ::openat(cache, file_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (file < 0 && errno != EEXIST) break;
    }
    if (file < 0) {
        const int error = errno;
        file_name.clear();
        return failed(std::string("the card cannot be written: ") + std::strerror(error));
    }
    // Room for it and for what its unpack must leave free (archive.h unpack_reserve), by the length sent, then every so
    // often by what is left as it comes (a download of the manager's may be filling the card meanwhile).
    if (const uint64_t room = room_at(file); room != unknown_room && length + limits.reserve > room) {
        why = "not enough room on the card: " + megabytes(length + limits.reserve) + " needed, " + megabytes(room, false) + " free";
        return done(Upload::NoRoom);
    }
    std::vector<char> buffer(256u << 10); // as the page's other uploads take a body (web_app.cpp receive())
    for (uint64_t got = 0, checked = 0; got < length;) {
        const long n = read(buffer.data(), size_t(std::min<uint64_t>(buffer.size(), length - got)));
        if (gone()) return done(Upload::CardGone);
        if (n <= 0) {
            why = "the upload stopped before the end";
            return done(Upload::Cut);
        }
        int error = 0;
        if (!write_all(file, buffer.data(), size_t(n), error)) return failed(std::string("the card cannot be written: ") + std::strerror(error));
        got += uint64_t(n);
        if (got - checked >= room_step) {
            checked = got;
            if (room_at(file) < limits.reserve) {
                why = "not enough room on the card: what came leaves less than the " + megabytes(limits.reserve) + " installing needs free";
                return done(Upload::NoRoom);
            }
        }
    }
    if (::fsync(file) != 0) // on the card before it is queued, as the page's other uploads are
        return failed(std::string("the card cannot be written: ") + std::strerror(errno));
    if (gone()) return done(Upload::CardGone);
    auto result = Upload::Queued;
    { // queued for the card it was written to, checked in the same hold, or not at all
        std::lock_guard<std::mutex> held(lock);
        if (wanted_turn != turn || stopping) {
            result = Upload::CardGone;
            keep = !stopping && !lending;
            why = stopping ? "Melodee stopped" : lending ? "the card was lent as the file came" : "the card was taken out as the file came";
        } else if (!(why = upload_refused()).empty()) {
            result = Upload::Busy;
        } else {
            jobs.push_back({Job::Kind::File, folder + "/" + cache_folder + "/" + file_name, true, label, ""});
            wake.notify_all();
            keep = true;
        }
    }
    return done(result);
}

// ---------------------------------------------------------------- the state

ManagerState Manager::state() {
    std::lock_guard<std::mutex> held(lock);
    if (started && !stopping && due() && !refreshing() && jobs.size() < most_jobs) {
        jobs.push_back({Job::Kind::Refresh, "", false, "", ""});
        wake.notify_all();
    }
    ManagerState out;
    out.live = live;
    out.catalog_at = held_catalog ? catalog_at : 0;
    out.catalog_age = held_catalog && catalog_at ? int64_t(std::max<std::time_t>(0, std::time(nullptr) - catalog_at)) : -1;
    out.catalog_error = catalog_error;
    out.network = network_state;
    out.network_why = network_why;
    out.card = folder;
    out.working = working;
    if (working) out.job = {kind_name(doing.kind), doing.id, doing.step, doing.done, doing.total};
    for (const auto& j : jobs) {
        if (j.kind == Job::Kind::Refresh && !j.forced) continue; // the state's own asking
        out.queue.push_back({kind_name(int(j.kind)), j.shown(), "", 0, 0});
    }
    out.have_last = have_last;
    if (have_last) out.last = {kind_name(last.kind), last.id, last.why, last.ok};
    out.lasts = lasts;
    out.upload_most = limits.most_module;
    out.upload_refused = upload_refused();
    if (held_catalog) out.taxonomy = catalog.taxonomy_json;

    const auto entry = [&](const CatalogModule& m, const Installed* here, bool listed) {
        ModuleState one;
        one.id = m.id; one.name = m.name; one.description = m.description; one.author = m.author; one.type = m.type;
        one.subcategory = m.subcategory; one.repo = m.repo; one.branch = m.branch; one.asset = m.asset;
        one.min_host = m.min_host; one.requires = m.requires_text; one.tags = m.tags; one.needs = m.needs;
        one.latest = m.latest; one.published = m.published;
        one.in_catalog = listed;
        one.installed = here != nullptr;
        one.installed_version = here ? here->version : std::string();
        one.folder = here ? here->folder : std::string();
        one.update = here && listed && update_available(here->version, here->installed_at, m);
        one.support = support_of(m, one.why_not);
        one.needed_by = needing(m.id, installed);
        one.python = needs_python(m.id);
        if (one.python) { one.python_fetch = sources.python.size; one.python_card = python_on_card; }
        if (here && here->lacks_python)
            one.again = "Its Python is not on the card (installed by an earlier Melodee, or copied there): install it "
                        "again, and it comes with it, for searches and plays";
        if (here) one.settings = here->settings;
        out.modules.push_back(std::move(one));
    };
    const auto installed_as = [&](const std::string& id) -> const Installed* {
        for (const auto& i : installed)
            if (i.id == id) return &i;
        return nullptr;
    };
    if (held_catalog)
        for (const auto& m : catalog.modules) entry(m, installed_as(m.id), true);
    for (const auto& i : installed) // installed, and not (or no longer) in the catalog: a file sent to it, say
        if (!held_catalog || !find_module(catalog, i.id)) {
            CatalogModule own;
            own.id = i.id;
            own.name = i.name;
            own.type = i.type;
            entry(own, &i, false);
        }
    return out;
}

std::string Manager::state_json() {
    const ManagerState now = state();
    auto* root = new juce::DynamicObject();
    const juce::var state(root);

    auto* about = new juce::DynamicObject();
    about->setProperty("live", now.live);
    about->setProperty("at", juce::int64(now.catalog_at));
    about->setProperty("age", now.catalog_age >= 0 ? juce::var(juce::int64(now.catalog_age)) : juce::var());
    about->setProperty("error", str(now.catalog_error));
    root->setProperty("catalog", juce::var(about));

    auto* network = new juce::DynamicObject();
    network->setProperty("state", str(now.network));
    network->setProperty("why", str(now.network_why));
    root->setProperty("network", juce::var(network));

    root->setProperty("card", str(now.card));
    if (now.working) {
        auto* job = new juce::DynamicObject();
        job->setProperty("do", str(now.job.kind));
        job->setProperty("id", str(now.job.id));
        job->setProperty("step", str(now.job.step));
        job->setProperty("done", juce::int64(now.job.done));
        job->setProperty("total", juce::int64(now.job.total));
        root->setProperty("job", juce::var(job));
    } else {
        root->setProperty("job", juce::var());
    }
    juce::Array<juce::var> queued;
    for (const auto& j : now.queue) {
        auto* one = new juce::DynamicObject();
        one->setProperty("do", str(j.kind));
        one->setProperty("id", str(j.id));
        queued.add(juce::var(one));
    }
    root->setProperty("queue", queued);
    if (now.have_last) {
        auto* done = new juce::DynamicObject();
        done->setProperty("do", str(now.last.kind));
        done->setProperty("id", str(now.last.id));
        done->setProperty("ok", now.last.ok);
        done->setProperty("why", str(now.last.why));
        root->setProperty("last", juce::var(done));
    } else {
        root->setProperty("last", juce::var());
    }
    auto* upload = new juce::DynamicObject();
    upload->setProperty("most", juce::int64(now.upload_most));
    upload->setProperty("refused", str(now.upload_refused));
    root->setProperty("upload", juce::var(upload));
    root->setProperty("host_version", host_version);
    juce::var taxonomy;
    if (!now.taxonomy.empty()) taxonomy = juce::JSON::parse(juce::String::fromUTF8(now.taxonomy.data(), int(now.taxonomy.size())));
    root->setProperty("taxonomy", taxonomy);

    juce::Array<juce::var> modules;
    for (const auto& m : now.modules) {
        auto* one = new juce::DynamicObject();
        one->setProperty("id", str(m.id));
        one->setProperty("name", str(m.name));
        one->setProperty("description", str(m.description));
        one->setProperty("author", str(m.author));
        one->setProperty("type", str(m.type));
        one->setProperty("subcategory", str(m.subcategory));
        one->setProperty("repo", str(m.repo));
        one->setProperty("branch", str(m.branch));
        one->setProperty("asset", str(m.asset));
        one->setProperty("min_host", str(m.min_host));
        one->setProperty("requires", str(m.requires));
        one->setProperty("tags", strs(m.tags));
        one->setProperty("needs", strs(m.needs));
        one->setProperty("latest", str(m.latest));
        one->setProperty("published", str(m.published));
        one->setProperty("in_catalog", m.in_catalog);
        one->setProperty("installed", m.installed);
        one->setProperty("installed_version", str(m.installed_version));
        one->setProperty("update", m.update);
        one->setProperty("support", support_name(m.support));
        one->setProperty("why_not", str(m.why_not));
        one->setProperty("needed_by", strs(m.needed_by));
        if (m.python) {
            auto* python = new juce::DynamicObject();
            python->setProperty("fetch", juce::int64(m.python_fetch));
            python->setProperty("card", juce::int64(m.python_card));
            one->setProperty("python", juce::var(python));
        } else {
            one->setProperty("python", juce::var());
        }
        one->setProperty("again", str(m.again));
        juce::Array<juce::var> settings; // what it asks for, never what was typed
        for (const auto& setting : m.settings) {
            auto* item = new juce::DynamicObject();
            item->setProperty("key", str(setting.key));
            item->setProperty("label", str(setting.label));
            item->setProperty("help", str(setting.help));
            item->setProperty("url", str(setting.url));
            item->setProperty("set", setting.set);
            settings.add(juce::var(item));
        }
        one->setProperty("settings", settings);
        modules.add(juce::var(one));
    }
    root->setProperty("modules", modules);
    return juce::JSON::toString(state, true).toStdString();
}

} // namespace schwung
