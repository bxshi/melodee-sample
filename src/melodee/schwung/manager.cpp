// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Portions adapted from Schwung's schwung-manager/main.go (v1.10.0): its CatalogService (the copies kept, how old they
// are) and installModuleWithDeps(): Copyright (c) 2025-2026 Charles Vestal, MIT License (licenses/Schwung-LICENSE.txt).
#include "melodee/schwung/manager.h"
#include "melodee/schwung/archive.h"
#include <juce_core/juce_core.h>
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

constexpr auto failed_again = std::chrono::minutes(1); // a catalog that would not come: asked again after
constexpr auto look_again = std::chrono::seconds(3);   // the view given the card again, while nothing else is done
constexpr auto let_go_wait = std::chrono::seconds(10);

enum Kind { refresh_job, install_job, remove_job, update_job, file_job };
const char* kind_name(int kind) {
    switch (kind) {
    case install_job: return "install";
    case remove_job: return "remove";
    case update_job: return "update_all";
    case file_job: return "install_file";
    default: return "refresh";
    }
}

std::string lower(std::string text) {
    for (auto& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
// scheme://host[:port], in lower case; empty for what is no URL.
std::string origin(const std::string& url) {
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    return lower(url.substr(0, url.find_first_of("/?#", scheme + 3)));
}
// At most `most` bytes of text from the internet, for a reason.
std::string shown(const std::string& text, size_t most = 200) { return text.size() <= most ? text : text.substr(0, most) + "..."; }
std::string megabytes(uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20) + " MB"; }
std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item : items) out += (out.empty() ? "" : ", ") + item;
    return out;
}

bool json_object(const std::string& text) {
    juce::var value;
    return !text.empty() && juce::JSON::parse(juce::String::fromUTF8(text.data(), int(text.size())), value).wasOk() && value.isObject();
}

// A file of at most `most` bytes, whole; false where it is not there, larger, or unreadable.
bool read_small(const std::string& path, uint64_t most, std::string& out, std::time_t* written = nullptr) {
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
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
    const bool ok = write_all(file, text.data(), text.size(), error) && ::close(file) == 0;
    if (!ok) ::close(file);
    if (ok && ::renameat(folder, part.c_str(), folder, name.c_str()) == 0) return true;
    ::unlinkat(folder, part.c_str(), 0);
    return false;
}

// The parts of `folder` below `top` ("Melodee", "Schwung"); empty where it is not below it.
std::vector<std::string> parts_below(const std::string& top, const std::string& folder) {
    std::vector<std::string> parts;
    const fs::path inside = fs::path(folder).lexically_normal().lexically_relative(fs::path(top).lexically_normal());
    for (const auto& part : inside) {
        if (part == ".." || part == "." || part.empty()) return {};
        parts.push_back(part.string());
    }
    return parts;
}

// Whether the folder `at` (opened) is the top of a mount of its own: a card's, not the folder it was mounted on, which
// is what is left there when the card goes (the MPC's own storage).
bool mount_of_its_own(int at) {
    struct stat self {}, above {};
    return ::fstat(at, &self) == 0 && ::fstatat(at, "..", &above, 0) == 0 && self.st_dev != above.st_dev;
}

// The folder `parts` lead to below the card's top `top`, opened; each made where it is not there yet (with `make`),
// one at a time, in the one opened before it, never a chain made by path: a card that goes meanwhile takes what is
// made with it, and nothing is made where it was mounted. The first (Melodee's own folder) is made only in a top that
// is a mount of its own; without it, the top is no card's. -1 with `why`.
int open_below(const std::string& top, const std::vector<std::string>& parts, bool make, std::string& why) {
    int at = top.empty() ? -1 : ::open(top.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (at < 0) {
        why = "no card: put one in (modules are kept on it)";
        return -1;
    }
    for (size_t n = 0; n < parts.size(); ++n) {
        const char* name = parts[n].c_str();
        int next = ::openat(at, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0 && errno == ENOENT && make && (n > 0 || mount_of_its_own(at)) && (::mkdirat(at, name, 0755) == 0 || errno == EEXIST))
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
    ManagerSources sources {schwung_catalog, schwung_metadata, schwung_raw, github, {}};
    const std::pair<const char*, std::string*> given[] = {{"MELODEE_SCHWUNG_CATALOG", &sources.catalog},
                                                          {"MELODEE_SCHWUNG_METADATA", &sources.metadata},
                                                          {"MELODEE_SCHWUNG_RAW", &sources.raw},
                                                          {"MELODEE_SCHWUNG_GITHUB", &sources.github}};
    for (const auto& [name, field] : given) {
        const char* value = std::getenv(name);
        if (!value || !*value) continue;
        *field = value;
        if ((field == &sources.raw || field == &sources.github) && field->back() == '/') field->pop_back();
        if (field->rfind("http://", 0) == 0) sources.plain.push_back(origin(*field));
    }
    return sources;
}

Manager::Manager(ManagerSources given) : sources(std::move(given)) {}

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
    std::lock_guard<std::mutex> held(lock);
    started = stopping = working = false;
    jobs.clear();
    card_busy = false;
}

bool Manager::running() const {
    std::lock_guard<std::mutex> held(lock);
    return started && !stopping;
}

void Manager::set_view(std::function<std::string(const std::string&)> given) {
    std::lock_guard<std::mutex> held(lock);
    show = std::move(given);
}

void Manager::set_network(std::function<bool()> given) {
    std::lock_guard<std::mutex> held(lock);
    need = std::move(given);
}

void Manager::set_card(const std::string& top) {
    std::unique_lock<std::mutex> held(lock);
    if (top == wanted) return;
    wanted = top;
    if (!current.empty() && current != top) {
        // What runs on it ends (a fetch within a second, an unpack at its next megabyte; a swap begun is finished), and
        // what was queued for it goes.
        halt = true;
        halted_by = top.empty() ? "the card was lent or taken out" : "another card was put in";
        for (auto it = jobs.begin(); it != jobs.end();) {
            if (it->kind == Job::Kind::Refresh) { ++it; continue; }
            last = {int(it->kind), it->id, halted_by, false};
            have_last = true;
            it = jobs.erase(it);
        }
    }
    wake.notify_all();
    if (!started || current.empty()) return;
    // Back once the thread has let go of it (it runs no job then, and holds nothing open on it).
    settled.wait_for(held, let_go_wait, [&] { return current.empty() || current == wanted || stopping; });
}

bool Manager::queue(Job job) {
    std::lock_guard<std::mutex> held(lock);
    if (!started || stopping) return false;
    for (const auto& queued : jobs)
        if (queued.kind == job.kind && queued.id == job.id) return true;
    const bool needs_card = job.kind != Job::Kind::Refresh;
    std::string refused;
    if (needs_card && wanted.empty()) refused = "no card: put one in (modules are kept on it)";
    else if ((job.kind == Job::Kind::Install || job.kind == Job::Kind::Remove) && !valid_id(job.id))
        refused = "'" + shown(job.id) + "' is not a module's id";
    if (!refused.empty()) {
        last = {int(job.kind), job.kind == Job::Kind::File ? fs::path(job.id).filename().string() : job.id, refused, false};
        have_last = true;
        return false;
    }
    if (jobs.size() >= most_jobs) return false;
    jobs.push_back(std::move(job));
    wake.notify_all();
    return true;
}

bool Manager::refresh() { return queue({Job::Kind::Refresh, "", true}); }
bool Manager::install(const std::string& id) { return queue({Job::Kind::Install, id, true}); }
bool Manager::remove(const std::string& id) { return queue({Job::Kind::Remove, id, true}); }
bool Manager::update_all() { return queue({Job::Kind::UpdateAll, "", true}); }
bool Manager::install_file(const std::string& path) { return queue({Job::Kind::File, path, true}); }

bool Manager::take_changed() { return changed.exchange(false); }

bool Manager::busy_with_card() const {
    std::lock_guard<std::mutex> held(lock);
    return card_busy || (!current.empty() && current != wanted);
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
            working = false;
            card_busy = false;
            doing = {};
            settled.notify_all();
            wake.wait_for(held, look_again);
        }
    }
}

// Lock held on entry and on return: the card followed, a job done, the card shown again, or a wait.
void Manager::pass(std::unique_lock<std::mutex>& held) {
    if (wanted != current) {
        follow_card(held);
        return;
    }
    if (!jobs.empty()) {
        const Job job = std::move(jobs.front());
        jobs.pop_front();
        halt = false;
        halted_by.clear();
        working = true;
        card_busy = !current.empty();
        doing = {int(job.kind), job.kind == Job::Kind::File ? fs::path(job.id).filename().string() : job.id, "", 0, 0};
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
                changed = true;
            }
        }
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

// Lock held on entry and on return. A card that goes: let go of first (this thread runs no job now, and keeps nothing
// open between them), then taken from modules' view. A card that comes: shown to modules first, then what a cut left on
// it finished, its copies of the catalog read, what is installed on it read.
void Manager::follow_card(std::unique_lock<std::mutex>& held) {
    if (!current.empty()) {
        held.unlock();
        show_card("");
        held.lock();
        current.clear();
        folder.clear();
        installed.clear();
        card_busy = false;
        settled.notify_all();
        return; // the loop comes back for a card that came meanwhile
    }
    const std::string top = wanted;
    current = top;
    card_busy = true;
    halt = false;
    halted_by.clear();
    held.unlock();
    const std::string schwung = show_card(top);
    std::vector<Installed> found;
    try {
        if (!halt && !schwung.empty()) {
            finish_interrupted(schwung + "/modules");
            const std::string cache = schwung + "/" + cache_folder + "/"; // what a cut left of the manager's own
            for (const std::string& name : {std::string(download_file), std::string(catalog_copy) + ".part", std::string(metadata_copy) + ".part"})
                ::unlink((cache + name).c_str());
            load_copies(schwung);
            found = installed_in(schwung + "/modules");
        }
    } catch (const std::exception& error) { // the card taken up all the same: what can be read of it is read later
        std::fprintf(stderr, "schwung: the card could not be read: %s\n", error.what());
    } catch (...) {
        std::fprintf(stderr, "schwung: the card could not be read\n");
    }
    held.lock();
    folder = schwung;
    shown_at = Clock::now();
    if (held_catalog) from_catalog(catalog, found);
    installed = std::move(found);
    card_busy = false;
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
    case Job::Kind::File: ok = install_upload(job.id, id, why); break;
    default: break;
    }
    if (!ok && halt) why = stopped_why();
    if (!halt) look_at_card();
    std::lock_guard<std::mutex> held(lock);
    changed = true; // plug-ins look again, whatever part of it was done
    last = {int(job.kind), id, why, ok};
    have_last = true;
}

void Manager::look_at_card() {
    std::string schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        schwung = folder;
    }
    auto found = schwung.empty() ? std::vector<Installed>() : installed_in(schwung + "/modules");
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

bool Manager::allowed(const std::string& url) const {
    if (url.rfind("https://", 0) == 0) return true;
    return url.rfind("http://", 0) == 0 && std::find(sources.plain.begin(), sources.plain.end(), origin(url)) != sources.plain.end();
}

FetchResult Manager::get(const std::string& url, unsigned timeout_s, uint64_t most, const std::function<bool(const char*, size_t)>& take,
                         const std::function<void()>& again, const std::function<void(uint64_t)>& size) {
    if (!allowed(url)) return {FetchError::Other, 0, "not an https address: " + shown(url)};
    auto result = melodee::net::fetch(url, timeout_s, most, take, halt, size);
    noted(result);
    if (!network_failure(result) || halt) return result;
    // The internet asked for (the computer's, over USB), then once more.
    std::function<bool()> ask;
    {
        std::lock_guard<std::mutex> held(lock);
        ask = need;
    }
    if (ask) ask();
    if (halt) return {FetchError::Stopped, 0, "stopped"};
    again();
    result = melodee::net::fetch(url, timeout_s, most, take, halt, size);
    noted(result);
    return result;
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
    const auto into = [](std::string& out) { return [&out](const char* data, size_t n) { out.append(data, n); return true; }; };
    auto result = get(sources.catalog, list_seconds, most_list, into(text), [&] { text.clear(); });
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
    result = get(sources.metadata, list_seconds, most_list, into(metadata), [&] { metadata.clear(); });
    if (result.error == FetchError::Stopped) return not_tried();
    const bool fresh = result.error == FetchError::None && json_object(metadata);
    std::string using_metadata;
    {
        std::lock_guard<std::mutex> held(lock);
        using_metadata = fresh ? metadata : metadata_text;
    }
    Catalog dated; // the same, with when each version came out
    if (!using_metadata.empty() && read_catalog(text, using_metadata, dated, why)) parsed = std::move(dated);
    std::string schwung, top;
    {
        std::lock_guard<std::mutex> held(lock);
        catalog = std::move(parsed);
        held_catalog = live = fetched = true;
        catalog_at = std::time(nullptr);
        fetched_at = Clock::now();
        catalog_error.clear();
        metadata_text = using_metadata;
        from_catalog(catalog, installed);
        schwung = folder;
        top = current;
    }
    // The last good copies, on the card: what is shown when the internet is not there.
    if (schwung.empty() || halt) return;
    auto parts = parts_below(top, schwung);
    if (parts.empty()) return;
    parts.push_back(cache_folder);
    std::string unused;
    const int cache = open_below(top, parts, true, unused);
    if (cache < 0) return;
    write_whole_at(cache, catalog_copy, text);
    if (fresh) write_whole_at(cache, metadata_copy, metadata);
    ::close(cache);
}

// The card's copies, where they are newer than what is held (a card that comes, with nothing fetched yet).
void Manager::load_copies(const std::string& schwung) {
    const std::string cache = schwung + "/" + cache_folder + "/";
    std::string text, metadata;
    std::time_t written = 0;
    if (!read_small(cache + catalog_copy, most_list, text, &written)) return;
    read_small(cache + metadata_copy, most_list, metadata);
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
    std::string top, schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
        schwung = folder;
    }
    auto parts = parts_below(top, schwung);
    if (top.empty() || parts.empty()) {
        why = "no card: put one in (modules are kept on it)";
        return false;
    }
    parts.push_back(cache_folder);
    const int cache = open_below(top, parts, true, why);
    if (cache < 0) return false;
    ::close(cache);
    return true;
}

std::vector<Installed> Manager::installed_now() {
    std::string schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        schwung = folder;
    }
    auto found = schwung.empty() ? std::vector<Installed>() : installed_in(schwung + "/modules");
    from_catalog(catalog, found); // (this thread alone changes the catalog: read without the lock)
    return found;
}

bool Manager::install_with_needs(const std::string& id, std::string& why) {
    if (!card_ready(why) || !have_catalog(why)) return false;
    std::vector<std::string> order;
    if (!install_order(catalog, id, installed_now(), order, why)) return false;
    std::string notes;
    for (const auto& each : order) {
        const auto* module = find_module(catalog, each);
        if (!module) {
            why = each + " is not in the catalog";
            return false;
        }
        if (!install_module(*module, why)) {
            if (each != id && !halt) why = id + " needs " + each + ", which did not install: " + why;
            return false;
        }
        if (!why.empty()) notes += (notes.empty() ? "" : "; ") + each + ": " + why; // installed, part of the old one held
    }
    why = notes;
    return true;
}

bool Manager::install_module(const CatalogModule& module, std::string& why) {
    why.clear();
    std::string top, schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        top = current;
        schwung = folder;
    }
    // The release: release.json on its default branch names it and its version; without one (or one that does not name
    // this module), the repository's latest release asset, module.json's own version kept (main.go
    // resolveDownloadURL()). One that cannot be reached at all is not guessed past.
    step(module.id, "release");
    Release release;
    if (!module.repo.empty() && !module.branch.empty()) {
        std::string text;
        const auto got = get(sources.raw + "/" + module.repo + "/" + module.branch + "/release.json", list_seconds, most_list,
                             [&](const char* data, size_t n) { text.append(data, n); return true; }, [&] { text.clear(); });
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
    if (!allowed(release.url)) {
        why = "its download is not an https address: " + shown(release.url);
        return false;
    }

    // The archive, onto the card: into a file opened there once, so a card that goes takes it along.
    step(module.id, "download");
    auto parts = parts_below(top, schwung);
    parts.push_back(cache_folder);
    const int cache = open_below(top, parts, true, why);
    if (cache < 0) return false;
    const int file = ::openat(cache, download_file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    const int open_error = errno;
    struct statvfs room {};
    const bool measured = ::fstatvfs(cache, &room) == 0;
    ::close(cache);
    if (file < 0) {
        why = std::string("the card cannot be written: ") + std::strerror(open_error);
        return false;
    }
    const uint64_t free_bytes = measured ? uint64_t(room.f_bavail) * room.f_frsize : 0;
    uint64_t done = 0, needed = 0;
    int write_error = 0;
    const auto take = [&](const char* data, size_t n) {
        if (needed || !write_all(file, data, n, write_error)) return false;
        done += n;
        std::lock_guard<std::mutex> held(lock);
        doing.done = done;
        return true;
    };
    const auto again = [&] {
        if (::ftruncate(file, 0) == 0) ::lseek(file, 0, SEEK_SET);
        done = 0;
        step(module.id, "download");
    };
    const auto size = [&](uint64_t total) {
        // It and what it unpacks to (at least as much again) must leave the card its room (archive.h unpack_reserve).
        if (measured && total + unpack_reserve > free_bytes) needed = total + unpack_reserve;
        std::lock_guard<std::mutex> held(lock);
        doing.total = total;
    };
    const auto got = get(release.url, module_seconds, most_module, take, again, size);
    ::close(file);
    const std::string archive = schwung + "/" + cache_folder + "/" + download_file;
    if (got.error != FetchError::None) {
        if (got.error == FetchError::Stopped || halt) { // the card may be going: left as it is, cleared when it comes
            why = stopped_why();
            return false;
        }
        ::unlink(archive.c_str());
        why = needed ? "not enough room on the card: " + megabytes(needed) + " needed, " + megabytes(free_bytes) + " free"
            : write_error ? std::string("the card cannot be written: ") + std::strerror(write_error)
            : got.error == FetchError::TooLarge ? "its download is " + got.why
                                                : "its download failed: " + got.why;
        return false;
    }

    // Unpacked beside the old version and swapped in (installer.h): stopped while it unpacks, the card is left for
    // finish_interrupted(); a swap begun is finished.
    step(module.id, "install");
    std::string installed_id;
    const bool ok = install_archive(archive, schwung + "/modules", module.id, release.version, installed_id, why, &halt);
    if (!halt) ::unlink(archive.c_str());
    if (!ok && halt) why = stopped_why();
    return ok;
}

bool Manager::remove_one(const std::string& id, std::string& why) {
    std::string schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        schwung = folder;
    }
    if (schwung.empty()) {
        why = "no card: put one in (modules are kept on it)";
        return false;
    }
    // Refused while an installed module needs it (main.go's removal rule): Remove it first.
    const auto by = needing(id, installed_now());
    if (!by.empty()) {
        why = id + " is needed by " + joined(by) + ": remove " + (by.size() > 1 ? "those" : "it") + " first";
        return false;
    }
    step(id, "remove");
    return remove_module(schwung + "/modules", id, why);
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
        if (!install_with_needs(id, reason)) failed += (failed.empty() ? "" : "; ") + id + ": " + reason;
        else if (!reason.empty()) notes += (notes.empty() ? "" : "; ") + reason;
        if (halt) break;
    }
    why = failed.empty() ? notes : failed;
    return failed.empty();
}

bool Manager::install_upload(const std::string& path, std::string& id, std::string& why) {
    id = fs::path(path).filename().string();
    if (!card_ready(why)) {
        if (!halt) ::unlink(path.c_str());
        return false;
    }
    std::string schwung;
    {
        std::lock_guard<std::mutex> held(lock);
        schwung = folder;
    }
    step(id, "install");
    std::string installed_id;
    const bool ok = install_archive(path, schwung + "/modules", "", "", installed_id, why, &halt);
    if (!halt) ::unlink(path.c_str());
    if (ok) id = installed_id;
    return ok;
}

// ---------------------------------------------------------------- the state

std::string Manager::state_json() {
    std::lock_guard<std::mutex> held(lock);
    if (started && !stopping && due() && !refreshing() && jobs.size() < most_jobs) {
        jobs.push_back({Job::Kind::Refresh, "", false});
        wake.notify_all();
    }
    auto* root = new juce::DynamicObject();
    const juce::var state(root);

    auto* about = new juce::DynamicObject();
    about->setProperty("live", live);
    about->setProperty("at", juce::int64(held_catalog ? catalog_at : 0));
    about->setProperty("age", held_catalog && catalog_at ? juce::var(juce::int64(std::max<std::time_t>(0, std::time(nullptr) - catalog_at))) : juce::var());
    about->setProperty("error", str(catalog_error));
    root->setProperty("catalog", juce::var(about));

    auto* network = new juce::DynamicObject();
    network->setProperty("state", str(network_state));
    network->setProperty("why", str(network_why));
    root->setProperty("network", juce::var(network));

    root->setProperty("card", str(folder));
    if (working) {
        auto* job = new juce::DynamicObject();
        job->setProperty("do", kind_name(doing.kind));
        job->setProperty("id", str(doing.id));
        job->setProperty("step", str(doing.step));
        job->setProperty("done", juce::int64(doing.done));
        job->setProperty("total", juce::int64(doing.total));
        root->setProperty("job", juce::var(job));
    } else {
        root->setProperty("job", juce::var());
    }
    juce::Array<juce::var> queued;
    for (const auto& j : jobs) {
        if (j.kind == Job::Kind::Refresh && !j.forced) continue; // the state's own asking
        auto* one = new juce::DynamicObject();
        one->setProperty("do", kind_name(int(j.kind)));
        one->setProperty("id", str(j.kind == Job::Kind::File ? fs::path(j.id).filename().string() : j.id));
        queued.add(juce::var(one));
    }
    root->setProperty("queue", queued);
    if (have_last) {
        auto* done = new juce::DynamicObject();
        done->setProperty("do", kind_name(last.kind));
        done->setProperty("id", str(last.id));
        done->setProperty("ok", last.ok);
        done->setProperty("why", str(last.why));
        root->setProperty("last", juce::var(done));
    } else {
        root->setProperty("last", juce::var());
    }
    root->setProperty("host_version", host_version);
    juce::var taxonomy;
    if (held_catalog && !catalog.taxonomy_json.empty())
        taxonomy = juce::JSON::parse(juce::String::fromUTF8(catalog.taxonomy_json.data(), int(catalog.taxonomy_json.size())));
    root->setProperty("taxonomy", taxonomy);

    juce::Array<juce::var> modules;
    const auto entry = [&](const CatalogModule& m, const Installed* here, bool listed) {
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
        one->setProperty("requires", str(m.requires_text));
        one->setProperty("tags", strs(m.tags));
        one->setProperty("needs", strs(m.needs));
        one->setProperty("latest", str(m.latest));
        one->setProperty("published", str(m.published));
        one->setProperty("in_catalog", listed);
        one->setProperty("installed", here != nullptr);
        one->setProperty("installed_version", str(here ? here->version : std::string()));
        one->setProperty("update", here && listed && update_available(here->version, here->installed_at, m));
        std::string why_not;
        one->setProperty("support", support_name(support_of(m, why_not)));
        one->setProperty("why_not", str(why_not));
        one->setProperty("needed_by", strs(needing(m.id, installed)));
        modules.add(juce::var(one));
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
    root->setProperty("modules", modules);
    return juce::JSON::toString(state, true).toStdString();
}

} // namespace schwung
