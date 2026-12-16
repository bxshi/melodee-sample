// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/private_view.h"
#include "melodee/schwung/device.h"
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <mutex>
#include <sched.h>
#include <set>
#include <sstream>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace schwung {
namespace {
namespace fs = std::filesystem;

std::string failed(const std::string& what) { return what + ": " + std::strerror(errno); }

// Whether `path` is `folder` or in it, part by part (/data2 is not in /data).
bool inside(const std::string& folder, const std::string& path) {
    if (folder == "/") return true;
    return path.compare(0, folder.size(), folder) == 0 && (path.size() == folder.size() || path[folder.size()] == '/');
}

struct Mount {
    std::string at;      // where it is mounted
    bool shared = false; // in a peer group: mounts and unmounts under it reach its peers, and theirs it
};

// mountinfo's escapes ("\040" a space) undone.
std::string unescaped(const std::string& field) {
    std::string out;
    for (size_t n = 0; n < field.size(); ++n) {
        if (field[n] == '\\' && n + 3 < field.size()) {
            const std::string digits = field.substr(n + 1, 3);
            if (digits.find_first_not_of("01234567") == std::string::npos) {
                out += char(std::strtol(digits.c_str(), nullptr, 8));
                n += 3;
                continue;
            }
        }
        out += field[n];
    }
    return out;
}

// The calling thread's mounts, in the order mountinfo gives them (one mounted over another comes after it).
std::vector<Mount> mounts() {
    std::vector<Mount> out;
    std::ifstream in("/proc/self/mountinfo");
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string id, parent, device, root, at, options, word;
        if (!(words >> id >> parent >> device >> root >> at >> options)) continue;
        Mount m;
        m.at = unescaped(at);
        while (words >> word && word != "-") m.shared = m.shared || word.rfind("shared:", 0) == 0;
        out.push_back(std::move(m));
    }
    return out;
}

// The mount that holds `path` (absolute, no link on the way): the one at its longest start, of several there the last
// (on top). -1: none.
int holding(const std::vector<Mount>& all, const std::string& path) {
    int found = -1;
    for (size_t n = 0; n < all.size(); ++n)
        if (inside(all[n].at, path) && (found < 0 || all[n].at.size() >= all[size_t(found)].at.size())) found = int(n);
    return found;
}

int threads() {
    int count = 0;
    if (DIR* tasks = opendir("/proc/self/task")) {
        while (dirent* entry = readdir(tasks)) count += entry->d_name[0] != '.';
        closedir(tasks);
    }
    return count;
}

// What show_at() covered, for make_folders() and as_on_disk(): the folder, the disk's folder under the tmpfs (open
// from then on), and the one entry of the tmpfs's own, the first folder of the place shown (UserData). Set before any
// thread starts; used under `covering` after.
struct Covered {
    std::string folder;
    int below = -1;
    std::string own;
};
Covered covered;
std::mutex covering;

// show_at() made Melodee's namespace, and the mount it made private there (the view's).
std::atomic<bool> own_namespace {false};
std::string covered_mount;

// What show_name_servers() shows: the servers written, where its file is mounted (empty: nowhere), and why it was not
// the last time it was tried, and when.
struct Names {
    std::string servers, at, why;
    std::chrono::steady_clock::time_point tried;
};
Names names;
// The length of the file naming them: the header, three servers at the most (each line 27 bytes at the most) and the
// last comment line filling it.
constexpr size_t names_file_size = 256;

// The entry `name` of the folder on the disk under the tmpfs at `folder` (`below`) brought into the tmpfs as it is
// there: a link made again (a link cannot be mounted on), else a stub of its kind with the entry bound onto it, what is
// mounted under it with it (MS_REC). The tmpfs writable meanwhile.
bool bring(const std::string& folder, int below, const std::string& name, std::string& why) {
    struct stat st {};
    const std::string here = folder + "/" + name;
    // Through the descriptor the folder below the tmpfs is reached, not the tmpfs.
    const std::string from = "/proc/self/fd/" + std::to_string(below) + "/" + name;
    if (fstatat(below, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) { why = failed("cannot read " + here); return false; }
    if (S_ISLNK(st.st_mode)) {
        char target[PATH_MAX];
        const ssize_t length = readlinkat(below, name.c_str(), target, sizeof(target) - 1);
        if (length < 0 || symlink(std::string(target, size_t(length)).c_str(), here.c_str()) != 0) { why = failed("cannot keep the link " + here); return false; }
        return true;
    }
    bool made = false;
    if (S_ISDIR(st.st_mode)) made = mkdir(here.c_str(), 0700) == 0;
    else {
        const int file = open(here.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        made = file >= 0 && close(file) == 0;
    }
    if (!made) { why = failed("cannot make " + here); return false; }
    if (mount(from.c_str(), here.c_str(), nullptr, MS_BIND | MS_REC, nullptr) != 0) {
        why = failed("cannot keep " + here);
        const int error = errno;
        if (S_ISDIR(st.st_mode)) rmdir(here.c_str()); // no stub left to stand for it
        else unlink(here.c_str());
        errno = error;
        return false;
    }
    return true;
}

// `folder` (on a private mount) covered by a tmpfs holding what it held, each entry brought in from below, and the
// folders of `rest` ("/UserData") made in it. Nothing is made on the disk. `below`: the folder on the disk, open.
bool cover(const std::string& folder, const std::string& rest, int& below, std::string& why) {
    below = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); // the folder under the tmpfs, after
    if (below < 0) { why = failed("cannot open " + folder); return false; }
    struct stat own {};
    fstat(below, &own);
    char options[96];
    std::snprintf(options, sizeof(options), "mode=%o,uid=%u,gid=%u,size=1m", unsigned(own.st_mode & 07777), unsigned(own.st_uid),
                  unsigned(own.st_gid));
    if (mount("melodee-schwung", folder.c_str(), "tmpfs", MS_NOSUID | MS_NODEV, options) != 0) {
        why = failed("cannot cover " + folder);
        return false;
    }
    DIR* entries = fdopendir(dup(below));
    bool ok = entries != nullptr;
    if (!ok) why = failed("cannot read " + folder);
    while (ok) {
        errno = 0;
        dirent* entry = readdir(entries);
        if (!entry) { ok = errno == 0; if (!ok) why = failed("cannot read " + folder); break; }
        const std::string name = entry->d_name;
        if (name != "." && name != "..") ok = bring(folder, below, name, why);
    }
    if (entries) closedir(entries);
    for (size_t at = 1; ok && at <= rest.size(); at = rest.find('/', at) + 1) { // each folder of `rest` in the tmpfs
        const size_t end = rest.find('/', at);
        const std::string made = folder + rest.substr(0, end);
        if (mkdir(made.c_str(), 0755) != 0) { why = failed("cannot make " + made); ok = false; }
        if (end == std::string::npos) break;
    }
    return ok;
}

// A folder at the top of the covered folder, there on the disk now or made there (as mkdir() makes one: its mode
// and the umask's), brought into the tmpfs; nothing for one in it already (bound, a link, the tmpfs's own). Under
// `covering`. True: made on the disk.
bool reach(const std::string& name, std::error_code& error) {
    const std::string& folder = covered.folder;
    struct stat st {};
    if (name == covered.own || lstat((folder + "/" + name).c_str(), &st) == 0 || errno != ENOENT) return false;
    const bool made = mkdirat(covered.below, name.c_str(), 0777) == 0;
    if (!made && errno != EEXIST) { error.assign(errno, std::generic_category()); return false; } // EEXIST: made outside since
    std::string why;
    if (mount(nullptr, folder.c_str(), nullptr, MS_REMOUNT | MS_BIND | MS_NOSUID | MS_NODEV, nullptr) != 0) {
        error.assign(errno, std::generic_category());
        return made;
    }
    if (!bring(folder, covered.below, name, why)) error.assign(errno, std::generic_category());
    // Read only again: nothing beside its entries stays in RAM unseen.
    if (mount(nullptr, folder.c_str(), nullptr, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV, nullptr) != 0 && !error)
        error.assign(errno, std::generic_category());
    return made;
}

// ---------------------------------------------------------------- what is in the view

// Schwung's folder in the view (schwung, as schwung_folder names it), in RAM.
const std::string& own_name() {
    static const std::string name = fs::path(schwung_folder).filename().string();
    return name;
}
// In Schwung's folder: its code's links (make_view()'s), and what leads to the card's whether it has it or not: the
// folders Schwung and its modules keep there by name (made on the card when a module is loaded from it), and the
// files a module writes there by name (made on the card by the module itself, through the link: fopen() follows it).
// Taken from the names in the code of the catalog's 149 modules (2026-12-16): modules and presets (Schwung's); a
// cache (airplay, radiogarden, streamrtsp, webstream); config (webstream); module_data (frodhes, gresil); beatbank,
// groovebank, clementine-xt, helm-config, surge-config, vial-config, tinyvoice-banks (the modules named so);
// concat-cache, corpora, recordings (concat); midi (tinyhouse); forge's and weird-dreams' kits, webstream's search
// histories. What a module keeps in RAM on purpose stays there: its logs, debug switches, locks, pipes, tmp/.
constexpr const char* code_names[] = {"shared", "shadow", "host"};
constexpr const char* wanted[] = {"modules", "presets", "cache", "config", "module_data", "beatbank", "groovebank", "clementine-xt",
                                  "concat-cache", "corpora", "helm-config", "vial-config", "surge-config", "tinyvoice-banks", "midi",
                                  "recordings"};
constexpr const char* wanted_files[] = {"forge_kits.dat", "weird_dreams_kits.dat", "webstream_search_history.json",
                                        "yt_search_history.json"};
// Beside it, the same: what Schwung's modules name there (UserLibrary and breakbeat-samples: breakbeat, concat and
// others; pianoteq; war_bells' presets and loop), and where on the card what is beside it is
// (<card>/Melodee/Schwung/UserData).
constexpr const char* beside[] = {"UserLibrary", "breakbeat-samples", "pianoteq", "war_bells_presets"};
constexpr const char* beside_files[] = {"war_bells_loop.wav"};
// Of those beside it, folders a module makes links in (Breakbeat: Built-in to its own samples, User Library to
// UserLibrary's, each time it starts, and its breaks read through them): the card can hold no link (exFAT) and its
// mount follows none, so in the view each is a folder in RAM, holding the module's links and one to each entry of the
// card's (what the user keeps there).
constexpr const char* in_ram_beside[] = {"breakbeat-samples"};
constexpr const char* beside_folder = "UserData";
// Schwung's folder by its old name (Move Anything's: eucalypso writes its log there, nusaw and slicer import its code
// from there): a link in the view to Schwung's folder in it, always, never to the card.
constexpr const char* old_name = "move-anything";

bool code_name(const std::string& name) {
    for (const char* code : code_names) if (name == code) return true;
    return false;
}
// Beside Schwung's folder, names a card's UserData does not give: Schwung's folder, and it by its old name.
bool own_name_beside(const std::string& name) { return name == own_name() || name == old_name; }
bool in_ram(const std::string& name) {
    for (const char* n : in_ram_beside) if (name == n) return true;
    return false;
}
// A card's entry the view shows: not hidden (a computer's .Trashes, ._ files).
bool shown(const std::string& name) { return !name.empty() && name[0] != '.'; }

// `at` made a link to `to` in one step (a module reading through it meanwhile finds the old link or the new one). What
// a module made there itself, in RAM, gives way: the name leads to the card now. `at`'s folder is the view's own (a
// folder, no link), so nothing here reaches past it. The new link is made under a hidden name first, as no entry of
// the card is shown under one (shown()): X.new on the card is never taken for X's. False: not made (said in the log).
bool link(const fs::path& at, const fs::path& to) {
    std::error_code e;
    if (fs::read_symlink(at, e) == to) return true;
    if (fs::is_directory(fs::symlink_status(at, e))) fs::remove_all(at, e); // a rename replaces no folder
    const fs::path part = at.parent_path() / ("." + at.filename().string() + ".new");
    fs::remove(part, e);
    fs::create_symlink(to, part, e);
    if (!e) fs::rename(part, at, e);
    if (e) {
        std::fprintf(stderr, "schwung: no link %s: %s\n", at.c_str(), e.message().c_str());
        fs::remove(part, e);
        return false;
    }
    return true;
}

// Schwung's folder in the view, `own`, a folder of its own in RAM holding its code's links to `code`'s. What else a
// module left there (a link to the card made through /data/UserData/schwung, a file) goes first, as itself, never
// what it leads to: what is made and removed in it after never reaches the card. False with `e`.
// A folder in RAM at `folder`: what is there made one if it is not (a link removed, never followed).
bool ram_folder(const fs::path& folder, std::error_code& e) {
    if (!fs::is_directory(fs::symlink_status(folder, e))) {
        e.clear();
        fs::remove(folder, e); // a link, never followed; nothing there: no error
        if (!e) fs::create_directory(folder, e);
        if (e) return false;
    }
    e.clear();
    return true;
}

bool own_folder(const fs::path& own, const std::string& code, std::error_code& e) {
    if (!ram_folder(own, e)) return false;
    for (const char* name : code_names)
        if (!link(own / name, fs::path(code) / name)) e = std::make_error_code(std::errc::io_error);
    // Relative: what it leads to is the view's own folder wherever the view is seen (its place, /data/UserData).
    if (!link(own.parent_path() / old_name, own.filename())) e = std::make_error_code(std::errc::io_error);
    return !e;
}

} // namespace

bool show_at(const std::string& view, const std::string& place, std::string& why) {
    why.clear();
    if (view.empty() || place.size() < 2 || place[0] != '/') { why = "no place to show it"; return false; }
    // The nearest folder that is there: `place` itself, or one above it (`rest` the part below it).
    std::string there = place, rest;
    struct stat st {};
    while (lstat(there.c_str(), &st) != 0) {
        if (errno != ENOENT) { why = failed("cannot look at " + there); return false; }
        const size_t cut = there.rfind('/');
        rest = there.substr(cut) + rest;
        there = cut == 0 ? "/" : there.substr(0, cut);
    }
    if (rest.empty() && (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode))) { why = place + " is not a folder"; return false; }
    char real[PATH_MAX];
    if (!realpath(there.c_str(), real)) { why = failed("cannot look at " + there); return false; }
    const std::string folder = real, target = (folder == "/" ? std::string() : folder) + rest;

    // Shared mounts, so a card lent (unmounted by edisksd) or put back is so on both sides; the folder on a mount of
    // its own, so making that one private touches neither / nor /media.
    const auto all = mounts();
    const int root = holding(all, "/"), media = holding(all, "/media"), data = holding(all, folder);
    if (root < 0 || media < 0 || !all[size_t(root)].shared || !all[size_t(media)].shared) {
        why = "the mounts are not shared: a card lent would stay mounted here";
        return false;
    }
    if (data < 0 || data == root || data == media || inside("/media", all[size_t(data)].at)) {
        why = folder + " is not on a mount of its own";
        return false;
    }
    if (threads() != 1) { why = "threads are running already"; return false; }

    const int started_in = open("/proc/self/ns/mnt", O_RDONLY | O_CLOEXEC);
    const int cwd = open(".", O_PATH | O_DIRECTORY | O_CLOEXEC); // setns() leaves the process at /
    if (started_in < 0 || cwd < 0) {
        why = failed("cannot keep the namespace it started in");
        if (started_in >= 0) close(started_in);
        if (cwd >= 0) close(cwd);
        return false;
    }
    if (unshare(CLONE_NEWNS) != 0) {
        why = failed("no mount namespace of its own");
        close(started_in);
        close(cwd);
        return false;
    }
    // From here a failure goes back to the namespace it started in; the new one, nothing left in it, goes away with
    // all it mounted.
    int below = -1;
    auto back = [&](const std::string& what) {
        why = what;
        if (below >= 0) close(below);
        if (setns(started_in, CLONE_NEWNS) != 0) why += "; " + failed("still in its own namespace");
        if (fchdir(cwd) != 0) why += "; " + failed("not back in its folder");
        close(started_in);
        close(cwd);
        return false;
    };
    const std::string& mount_at = all[size_t(data)].at;
    // That mount alone private: what is mounted on it here reaches no other program, and the others' none here.
    if (mount(nullptr, mount_at.c_str(), nullptr, MS_PRIVATE, nullptr) != 0) return back(failed("cannot make " + mount_at + " private"));
    std::string step;
    if (!rest.empty() && !cover(folder, rest, below, step)) return back(step);
    if (mount(view.c_str(), target.c_str(), nullptr, MS_BIND, nullptr) != 0) return back(failed("cannot show " + view));
    // A bind of a shared mount (/run) joins its peers: this one is Melodee's alone.
    if (mount(nullptr, target.c_str(), nullptr, MS_PRIVATE, nullptr) != 0) return back(failed("cannot make " + target + " private"));
    // The tmpfs read only: anything written beside the bound entries fails, rather than staying in RAM unseen.
    if (!rest.empty() && mount(nullptr, folder.c_str(), nullptr, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV, nullptr) != 0)
        return back(failed("cannot make the cover of " + folder + " read only"));
    close(started_in);
    close(cwd);
    if (below >= 0) covered = {folder, below, rest.substr(1, rest.find('/', 1) - 1)};
    covered_mount = mount_at;
    own_namespace = true;
    return true;
}

bool make_folders(const std::filesystem::path& path, std::error_code& error) {
    error.clear();
    bool made = false;
    {
        std::lock_guard<std::mutex> held(covering);
        const std::filesystem::path whole = path.lexically_normal(), in = whole.lexically_relative(covered.folder);
        if (covered.below >= 0 && whole.is_absolute() && !in.empty() && *in.begin() != "." && *in.begin() != "..")
            made = reach(in.begin()->string(), error);
    }
    if (error) return false;
    const bool deeper = std::filesystem::create_directories(path, error);
    return !error && (made || deeper);
}

std::vector<StorageSpace> as_on_disk(std::vector<StorageSpace> spaces) {
    std::lock_guard<std::mutex> held(covering);
    if (covered.below < 0) return spaces;
    for (auto& space : spaces) {
        struct statvfs stat {};
        if (space.path != covered.folder || fstatvfs(covered.below, &stat) != 0) continue;
        space.free_bytes = uint64_t(stat.f_bavail) * stat.f_frsize; // as Platform::storage() reads them
        space.total_bytes = uint64_t(stat.f_blocks) * stat.f_frsize;
    }
    return spaces;
}

bool make_view(const std::string& view, const std::string& code, std::string& why) {
    why.clear();
    std::error_code e;
    fs::create_directories(view, e);
    std::vector<fs::path> old; // links and folders, never followed
    for (auto it = fs::directory_iterator(view, e); !e && it != fs::directory_iterator(); it.increment(e))
        old.push_back(it->path());
    for (const auto& path : old) if (!e) fs::remove_all(path, e);
    if (!e) own_folder(fs::path(view) / own_name(), code, e);
    if (e) why = "cannot make " + view + ": " + e.message();
    return !e;
}

bool show_card(const std::string& view, const std::string& card, const std::string& code) {
    const fs::path top = view, own = top / own_name();
    std::error_code e;
    if (!own_folder(own, code, e)) { // nothing linked into what it is now; tried again with the next card
        std::fprintf(stderr, "schwung: no folder %s: %s\n", own.c_str(), e.message().c_str());
        return true;
    }
    bool listed = true;
    std::set<std::string> in_own, at_top; // linked to the card now
    std::map<std::string, std::set<std::string>> in_folders; // in each folder in RAM beside it
    auto link_to = [](const fs::path& folder, std::set<std::string>& linked, const std::string& name, const fs::path& to) {
        if (linked.insert(name).second) link(folder / name, to);
    };
    // Each entry of a folder of the card given to `take`. Not there (no Schwung folder on the card yet): none. Not read
    // whole (the card going while it is read): `listed` false. (Error codes throughout: the service thread must not
    // throw.)
    auto list = [&listed](const fs::path& folder, const auto& take) {
        std::error_code e;
        fs::directory_iterator it(folder, e);
        if (e) {
            listed = listed && e == std::errc::no_such_file_or_directory;
            return;
        }
        for (; !e && it != fs::directory_iterator(); it.increment(e)) take(it->path().filename().string(), it->path());
        if (e) listed = false;
    };
    if (!card.empty()) {
        const fs::path from = card, user_data = from / beside_folder;
        for (const char* name : wanted) link_to(own, in_own, name, from / name);
        for (const char* name : wanted_files) link_to(own, in_own, name, from / name);
        for (const char* name : beside)
            if (!in_ram(name)) link_to(top, at_top, name, user_data / name);
        for (const char* name : beside_files) link_to(top, at_top, name, user_data / name);
        list(from, [&](const std::string& name, const fs::path& path) {
            if (shown(name) && name != beside_folder && !code_name(name)) link_to(own, in_own, name, path);
        });
        list(user_data, [&](const std::string& name, const fs::path& path) {
            if (shown(name) && !own_name_beside(name) && !in_ram(name)) link_to(top, at_top, name, path);
        });
    }
    for (const char* name : in_ram_beside) {
        std::error_code made;
        if (!ram_folder(top / name, made)) {
            std::fprintf(stderr, "schwung: no folder %s: %s\n", (top / name).c_str(), made.message().c_str());
            continue;
        }
        auto& linked = in_folders[name];
        if (!card.empty())
            list(fs::path(card) / beside_folder / name, [&](const std::string& entry, const fs::path& path) {
                if (shown(entry)) link_to(top / name, linked, entry, path);
            });
    }
    // Links to a card no longer there go (the code's and the old name's stay); what a module made that is no link stays till Melodee
    // starts again. The card not read whole, none goes: what it was not read for may be there still.
    if (!listed) return false;
    std::vector<std::pair<fs::path, std::set<std::string>*>> folders {{own, &in_own}, {top, &at_top}};
    for (auto& [name, linked] : in_folders) folders.emplace_back(top / name, &linked);
    for (const auto& [folder, linked] : folders) {
        std::vector<fs::path> gone;
        e.clear();
        for (auto it = fs::directory_iterator(folder, e); !e && it != fs::directory_iterator(); it.increment(e)) {
            const std::string name = it->path().filename().string();
            std::error_code kind;
            if (!it->is_symlink(kind) || linked->count(name) || (folder == own && code_name(name)) || (folder == top && name == old_name))
                continue;
            // In a folder in RAM beside it, only the links made here (to <a card's UserData>/<folder>/<name>) go: the
            // module's own (to its samples, to UserLibrary) stay.
            const fs::path to = fs::read_symlink(it->path(), kind);
            if (folder != own && folder != top
                && !(to.filename() == name && to.parent_path().filename() == folder.filename()
                     && to.parent_path().parent_path().filename() == beside_folder))
                continue;
            gone.push_back(it->path());
        }
        for (const auto& path : gone) fs::remove(path, e);
    }
    return true;
}

bool make_card_folders(const std::string& card, std::error_code& error) {
    error.clear();
    if (card.empty()) { error = std::make_error_code(std::errc::no_such_file_or_directory); return false; }
    const fs::path from = card;
    std::vector<fs::path> folders;
    for (const char* name : wanted) folders.push_back(from / name);
    folders.push_back(from / beside_folder);
    for (const char* name : beside) folders.push_back(from / beside_folder / name);
    // create_directory(), never create_directories(): with the card gone its mount point is a folder on whatever holds
    // /media, where nothing of it may be made. Each tried, the first failure kept: one that cannot be made (a file of
    // that name) leaves the others made.
    for (const auto& folder : folders) {
        std::error_code made;
        fs::create_directory(folder, made);
        if (made && !error) error = made;
    }
    return !error;
}

bool show_name_servers(const std::string& servers, std::string& why, const std::string& resolver, const std::string& own) {
    why.clear();
    auto& n = names;
    if (servers.empty() && n.servers.empty() && n.at.empty()) return true; // none given, none shown
    if (!own_namespace.load()) { why = "not in a namespace of Melodee's own"; return false; }
    auto shown_now = [&] { // the file the resolver leads to is still the one shown (not replaced since)
        struct stat a {}, b {};
        return n.at.size() && stat(resolver.c_str(), &a) == 0 && stat(own.c_str(), &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
    };
    auto let_go = [&] {
        if (!n.at.empty()) umount2(n.at.c_str(), MNT_DETACH); // gone already where the file was replaced
        n.at.clear();
    };
    if (servers.empty()) {
        let_go();
        unlink(own.c_str());
        n.servers.clear();
        return true;
    }
    // Each an IPv4 address of its own, written as inet_ntop() writes it: nothing else reaches the file.
    std::string text = "# Melodee: the name servers of the computer's shared internet, for Schwung's modules\n";
    int count = 0;
    for (size_t at = 0; at <= servers.size(); ++count) {
        const size_t end = std::min(servers.find(',', at), servers.size());
        in_addr address {};
        char back[INET_ADDRSTRLEN] {};
        const std::string one = servers.substr(at, end - at);
        if (count == 3 || inet_pton(AF_INET, one.c_str(), &address) != 1 || !inet_ntop(AF_INET, &address, back, sizeof back) || one != back) {
            why = "not a name server (an IPv4 address; three at the most)";
            return false;
        }
        text += std::string("nameserver ") + back + "\n";
        at = end + 1;
    }
    // Written only when they change (or the file went), not at each pass while it cannot be shown. In place, the file
    // shown being this one by its inode, and at one length whatever the servers (a last comment line fills it): one
    // write over the old text, so a lookup meanwhile never finds it empty or short, nor a line of the old after it.
    struct stat st {};
    if (servers != n.servers || lstat(own.c_str(), &st) != 0) {
        text += "#" + std::string(names_file_size - text.size() - 2, ' ') + "\n";
        const int file = open(own.c_str(), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        const bool written = file >= 0 && fchmod(file, 0644) == 0 && pwrite(file, text.data(), text.size(), 0) == ssize_t(text.size())
                             && fstat(file, &st) == 0 && (st.st_size == off_t(text.size()) || ftruncate(file, off_t(text.size())) == 0);
        if (file >= 0) close(file);
        if (!written) { why = failed("cannot write " + own); return false; }
        n.servers = servers;
    }
    if (shown_now()) return true;
    // Not shown (yet, or the file was replaced): shown on the file the resolver leads to now; while that is not
    // there, tried again a second after.
    const auto now = std::chrono::steady_clock::now();
    if (!n.why.empty() && now - n.tried < std::chrono::seconds(1)) { why = n.why; return false; }
    n.tried = now;
    let_go();
    auto refused = [&](const std::string& what) { why = n.why = what; return false; };
    char real[PATH_MAX];
    if (!realpath(resolver.c_str(), real)) return refused(failed(resolver + " leads to nothing"));
    const std::string target = real;
    const auto all = mounts();
    const int root = holding(all, "/"), media = holding(all, "/media"), at = holding(all, target);
    const bool view = at >= 0 && covered_mount == all[size_t(at)].at;
    if (at < 0 || at == root || at == media || inside("/media", all[size_t(at)].at) || view)
        return refused(target + " is not on a mount of its own");
    // That mount a slave here: what is mounted on it here reaches no other program (/run is shared on the MPC).
    const std::string& mount_at = all[size_t(at)].at;
    if (mount(nullptr, mount_at.c_str(), nullptr, MS_SLAVE, nullptr) != 0) return refused(failed("cannot make " + mount_at + " a slave"));
    if (mount(own.c_str(), target.c_str(), nullptr, MS_BIND, nullptr) != 0) return refused(failed("cannot show " + own + " at " + target));
    n.at = target;
    if (mount(nullptr, target.c_str(), nullptr, MS_PRIVATE, nullptr) != 0
        || mount(nullptr, target.c_str(), nullptr, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) != 0) {
        const std::string what = failed("cannot make " + target + " read only");
        let_go();
        return refused(what);
    }
    n.why.clear();
    return true;
}

} // namespace schwung
