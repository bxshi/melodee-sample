// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/store/plugin_installer.h"
#include "melodee/plugin/plugin_folders.h"
#include "melodee/schwung/sha256.h"
#include "melodee/shell/whole_file.h"
#include <juce_core/juce_core.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace store {
namespace {

namespace fs = std::filesystem;

constexpr const char* work_folder = ".melodee-store";
constexpr const char* marker = ".melodee-change"; // in a folder: the note's token (plugin_installer.h)
constexpr const char* record_file = ".melodee-files"; // in a plug-in's folder: the files an install put there
constexpr const char* own_names = ".melodee-";    // what the names above start with: no zip may ship one
constexpr uint64_t reserve = 64ull << 20;         // left free on the card by an install, at the least
constexpr uint64_t removal_reserve = 4ull << 20;  // by a removal that copies what is kept: it frees room itself
constexpr uintmax_t most_note = 64 << 10, most_record = 16 << 20;

void cut(const char* step) {
    if (const char* at = std::getenv("MELODEE_STORE_CUT"); at && !std::strcmp(at, step)) _exit(75);
}
// MELODEE_STORE_CUT=failing:<step> (the tests): the card takes nothing more at that step.
bool failing(const std::string& step) {
    const char* at = std::getenv("MELODEE_STORE_CUT");
    return at && at == "failing:" + step;
}
const char* removal_cut() {
    const char* at = std::getenv("MELODEE_STORE_CUT");
    return at && !std::strncmp(at, "removing:", 9) ? at + 9 : nullptr;
}
void removed_one() {
    static unsigned long removed = 0;
    if (const char* n = removal_cut(); n && std::strtoul(n, nullptr, 10) == ++removed) _exit(75);
}

// What is written so far on the card itself, not only in the kernel's memory: the next step relies on it.
bool settle(const fs::path& folder) {
    const int fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
#ifdef __linux__
    const bool ok = ::syncfs(fd) == 0;
#else
    const bool ok = ::fsync(fd) == 0;
#endif
    ::close(fd);
    return ok;
}

// What is at a path, a link itself and never what it leads to. Unknown: it cannot be told (the card cannot be read).
enum class Is : uint8_t { Nothing, Folder, File, Unknown };
Is what_is(const fs::path& path) {
    std::error_code error;
    switch (fs::symlink_status(path, error).type()) {
    case fs::file_type::not_found: return Is::Nothing;
    case fs::file_type::directory: return Is::Folder;
    case fs::file_type::none: case fs::file_type::unknown: return Is::Unknown;
    default: return Is::File;
    }
}
bool is_folder(const fs::path& path) { return what_is(path) == Is::Folder; }
bool is_gone(const fs::path& path) { return what_is(path) == Is::Nothing; }

// A folder's entries, sorted; false where it could not be read whole, which is never taken for all there is.
bool list(const fs::path& folder, std::vector<fs::path>& out) {
    out.clear();
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) out.push_back(it->path());
    std::sort(out.begin(), out.end());
    if (const char* n = removal_cut(); n && std::strstr(n, ":reverse")) std::reverse(out.begin(), out.end());
    return !error;
}
bool remove_tree(const fs::path& path) {
    if (is_folder(path)) {
        std::vector<fs::path> entries;
        if (!list(path, entries)) return false;
        for (const auto& entry : entries)
            if (!remove_tree(entry)) return false;
    }
    std::error_code error;
    if (fs::remove(path, error)) removed_one();
    return !error;
}
// What a Mac leaves beside files it copied or showed.
bool mac_file(const std::string& name) { return name == ".DS_Store" || name.rfind("._", 0) == 0; }
// `folder` removed where nothing is in it but a Mac's files.
void remove_if_empty(const fs::path& folder) {
    std::vector<fs::path> entries;
    if (!is_folder(folder) || !list(folder, entries)) return;
    for (const auto& entry : entries)
        if (what_is(entry) != Is::File || !mac_file(entry.filename().string())) return;
    remove_tree(folder);
}
// `folder`, each part of it below `under` made where it is not there yet; never `under` itself or above it.
bool make_below(const fs::path& under, const fs::path& folder) {
    if (!is_folder(under)) return false;
    fs::path at = under;
    for (const auto& part : folder.lexically_relative(under)) {
        if (part == "..") return false;
        if (part == ".") continue;
        at /= part;
        std::error_code error;
        if (!is_folder(at)) fs::create_directory(at, error);
        if (!is_folder(at)) return false;
    }
    return true;
}
bool move(const fs::path& from, const fs::path& to, std::string& why) {
    std::error_code error;
    fs::rename(from, to, error);
    if (error) why = error.message();
    return !error;
}

bool read_text(const fs::path& path, std::string& out, uintmax_t most = most_note) {
    std::error_code error;
    if (what_is(path) != Is::File) return false;
    const auto size = fs::file_size(path, error);
    if (error || size > most) return false;
    std::ifstream in(path, std::ios::binary);
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad() && !out.empty() && out.size() == size;
}

struct Card {
    fs::path melodee, plugins, screens, work;
    explicit Card(const std::string& card)
        : melodee(fs::path(card) / "Melodee"), plugins(melodee / "Plugins"), screens(melodee / "Plugin Screens"), work(plugins / work_folder) {}
};

// ---------------------------------------------------------------- what is there

// An entry that names a folder of its own below Plugins: read_list() takes no other, but whole folders are removed here.
bool sound(const Entry& e) {
    return id_ok(e.id) && path_ok(e.folder) && folded(e.folder.substr(0, e.folder.find('/'))) != work_folder && path_ok(e.library.path)
        && e.library.path.rfind(e.folder + "/", 0) == 0 && std::all_of(e.keep.begin(), e.keep.end(), path_ok)
        && (e.panel.empty() || (path_ok(e.panel) && e.panel.find('/') == std::string::npos));
}
std::string name_of(const Entry& e) { return e.name.empty() ? e.id : e.name; }
std::string last_part(const Entry& e) { return fs::path(e.folder).filename().string(); }
std::string library_below(const Entry& e) { return e.library.path.substr(e.folder.size() + 1); } // in its folder

bool is_library(const fs::path& file, const Library& library, Sums* sums = nullptr) {
    std::error_code error;
    if (what_is(file) != Is::File || fs::file_size(file, error) != library.size || error) return false;
    const auto time = fs::last_write_time(file, error); // before it is read: a change meanwhile is a new time
    const auto written = int64_t(time.time_since_epoch().count());
    const bool keeps = sums && !error;
    if (keeps)
        if (const auto kept = sums->find(file.string()); kept != sums->end() && kept->second.size == library.size && kept->second.written == written)
            return kept->second.sha256 == library.sha256;
    const int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::string why;
    const auto sum = schwung::sha256_of(fd, why);
    ::close(fd);
    if (keeps && !sum.empty()) (*sums)[file.string()] = {library.size, written, sum};
    return !sum.empty() && sum == library.sha256;
}

// The record of an install: a first line, the plug-in's id, each file it put there as a path below the folder, then the
// SHA-256 of all of that, so one that is not whole is never taken for one. The files in the kept folders are not in
// it: those are the user's, whoever put them there. One naming no file is what a removal leaves beside the user's
// files: no plug-in is there, and the next install takes the folder over.
constexpr const char* record_head = "Melodee plug-in files 1";
struct Record {
    bool whole = false;
    bool unreadable = false; // one is there, and what it says cannot be known: neither whole nor damaged
    std::set<std::string> files; // folded
};
bool write_record(const fs::path& folder, const std::string& id, const std::vector<std::string>& files) {
    std::string text = std::string(record_head) + "\n" + id + "\n";
    for (const auto& file : files) text += file + "\n";
    text += schwung::sha256_hex(text.data(), text.size()) + "\n";
    return text.size() <= most_record && melodee::write_whole((folder / record_file).string(), text.data(), text.size(), true);
}
Record read_record(const fs::path& folder, const std::string& id) {
    constexpr size_t sum = 65; // 64 digits and a line's end
    const std::string head = std::string(record_head) + "\n" + id + "\n";
    std::string text;
    if (!read_text(folder / record_file, text, most_record)) {
        std::error_code error;
        const auto is = what_is(folder / record_file);
        const auto size = is == Is::File ? fs::file_size(folder / record_file, error) : 0;
        Record out; // an empty file, or one larger than any record, is a damaged one
        out.unreadable = is != Is::Nothing && (is != Is::File || error || (size != 0 && size <= most_record));
        return out;
    }
    if (text.size() < head.size() + sum || text.compare(0, head.size(), head) != 0) return {};
    const auto end = text.size() - sum;
    if (text.substr(end) != schwung::sha256_hex(text.data(), end) + "\n") return {};
    Record out;
    out.whole = true;
    for (size_t at = head.size(); at < end;) {
        const auto line = text.find('\n', at);
        out.files.insert(folded(text.substr(at, line - at)));
        at = line + 1;
    }
    return out;
}

std::vector<fs::path> places(const Card& card, const Entry& e) {
    std::vector<fs::path> out {card.plugins / e.folder};
    if (e.folder.find('/') != std::string::npos) out.push_back(card.plugins / last_part(e));
    return out;
}

// All that is at `path`, a folder's entries below it: each file's size and time written.
using Seen = std::map<std::string, std::pair<uintmax_t, fs::file_time_type>>;
bool see(const fs::path& path, Seen& out) { // false where it cannot be read whole
    const auto is = what_is(path);
    if (is == Is::Nothing) return true;
    if (is == Is::Unknown) return false;
    auto& one = out[path.string()];
    if (is == Is::File) {
        std::error_code error, untimed;
        one = {fs::file_size(path, error), fs::last_write_time(path, untimed)};
        return !error && !untimed;
    }
    std::vector<fs::path> entries;
    return list(path, entries) && std::all_of(entries.begin(), entries.end(), [&](const fs::path& e) { return see(e, out); });
}
bool see(const std::vector<fs::path>& paths, Seen& out) {
    return std::all_of(paths.begin(), paths.end(), [&](const fs::path& path) { return see(path, out); });
}

bool is_kept(const std::string& path, const std::vector<std::string>& keep) {
    return std::any_of(keep.begin(), keep.end(), [&](const std::string& k) { return folded(k) == folded(path); });
}
bool is_own(const std::string& path) { return folded(path).rfind(own_names, 0) == 0; } // at the folder's top

// The files in `folder` from `below` on, as paths below it, that are in none of the `keep` folders, not `recorded` and
// not Melodee's own; a folder's Mac files only where others of it are among them. False where it cannot be read whole.
bool others(const fs::path& folder, const fs::path& below, const std::vector<std::string>& keep, const std::set<std::string>& recorded,
            std::vector<std::string>& out) {
    std::vector<fs::path> entries;
    if (!list(folder / below, entries)) return false;
    const auto before = out.size();
    bool any = false; // more than a Mac's files
    for (const auto& entry : entries) {
        const auto name = entry.filename().string(), path = (below / name).generic_string();
        const auto is = what_is(entry);
        if (is == Is::Unknown) return false;
        if (is_kept(path, keep) || (below.empty() && is_own(name))) continue;
        if (is == Is::Folder) {
            const auto was = out.size();
            if (!others(folder, path, keep, recorded, out)) return false;
            any = any || out.size() > was;
        } else if (!recorded.count(folded(path))) {
            out.push_back(path);
            any = any || !mac_file(name);
        }
    }
    if (!any) out.resize(before);
    return true;
}
// The bytes of the files at or below `path`, and whether there is any but a Mac's. False where it cannot be read whole.
bool measure(const fs::path& path, uint64_t& bytes, bool& any) {
    const auto is = what_is(path);
    if (is == Is::Nothing) return true;
    if (is == Is::Unknown) return false;
    std::error_code error;
    if (is == Is::File) {
        bytes += fs::file_size(path, error);
        any = any || !mac_file(path.filename().string());
        return !error;
    }
    std::vector<fs::path> entries;
    return list(path, entries) && std::all_of(entries.begin(), entries.end(), [&](const fs::path& e) { return measure(e, bytes, any); });
}
bool copy_tree(const fs::path& from, const fs::path& to, const std::atomic<bool>* stop, std::string& why) {
    if (stop && stop->load()) {
        why = "stopped";
        return false;
    }
    std::error_code error;
    if (!is_folder(from)) {
        if (fs::copy_file(from, to, error)) return true;
        why = from.filename().string() + " cannot be copied: " + error.message();
        return false;
    }
    std::vector<fs::path> entries;
    if (!list(from, entries) || (fs::create_directory(to, error), error)) {
        why = from.filename().string() + " cannot be copied";
        return false;
    }
    return std::all_of(entries.begin(), entries.end(), [&](const fs::path& e) { return copy_tree(e, to / e.filename(), stop, why); });
}
// The folder or file `kept` of the plug-in at `from`, in the new one at `to` as it is there, in place of its own.
bool keep_one(const fs::path& from, const fs::path& to, const std::string& kept, const std::atomic<bool>* stop, std::string& why) {
    if (is_gone(from / kept)) return true;
    if (!make_below(to, (to / kept).parent_path()) || !remove_tree(to / kept)) {
        why = kept + " cannot be kept: the card cannot be written";
        return false;
    }
    return copy_tree(from / kept, to / kept, stop, why);
}
bool has_room(const Card& card, uint64_t bytes, uint64_t left) {
    std::error_code error;
    const auto space = fs::space(card.plugins, error);
    return !error && space.available >= bytes && space.available - bytes >= left;
}

// ---------------------------------------------------------------- the zips

// What a Mac adds to a zip (plugin_files.cpp unzip_plugins() leaves the same out).
bool mac_extra(const std::string& entry) { return entry.rfind("__MACOSX/", 0) == 0 || mac_file(fs::path(entry).filename().string()); }

// A zip's entries, all checked before any is written.
struct Zip {
    struct Item { int index; std::string path; bool folder; uint64_t size; }; // path: in the zip, no '/' at its end
    std::unique_ptr<juce::ZipFile> file;
    std::string plain; // open_file()'s
    std::vector<Item> items;

    bool open(const std::string& path, std::string& why) {
        file = std::make_unique<juce::ZipFile>(juce::File(juce::String(path)));
        std::map<std::string, bool> seen; // as the card compares names: whether it is a folder
        for (int n = 0; n < file->getNumEntries(); ++n) {
            const auto& entry = *file->getEntry(n);
            Item item {n, entry.filename.toStdString(), false, uint64_t(entry.uncompressedSize)};
            if (mac_extra(item.path)) continue;
            const auto refuse = [&](const std::string& reason) {
                why = "the zip is refused: " + item.path.substr(0, 200) + ": " + reason;
                return false;
            };
            // Unix's file type, where the zip has one: a folder, a file, or nothing to write here.
            const auto type = entry.externalFileAttributes >> 28;
            if (entry.isSymbolicLink || (type != 0 && type != 4 && type != 8)) return refuse("a link, or no file");
            if (item.path.rfind('/', 0) == 0) return refuse("an absolute path");
            if (("/" + item.path + "/").find("/../") != std::string::npos) return refuse("'..' in a path");
            if (!item.path.empty() && item.path.back() == '/') {
                item.folder = true;
                item.path.pop_back();
            }
            if (!path_ok(item.path)) return refuse("a name the card cannot hold");
            if (folded("/" + item.path).find(std::string("/") + own_names) != std::string::npos) return refuse("a name Melodee keeps for its own files");
            // A name is a folder or one file, however often a folder is named.
            auto name = folded(item.path);
            const auto twice = [&](const std::string& as, bool folder) {
                const auto [was, is_new] = seen.emplace(as, folder);
                return !is_new && !(was->second && folder);
            };
            if (twice(name, item.folder)) return refuse("there twice");
            for (size_t slash; (slash = name.rfind('/')) != std::string::npos;) {
                name.resize(slash);
                if (twice(name, true)) return refuse("there twice, as a file and as a folder");
            }
            items.push_back(std::move(item));
        }
        if (items.empty()) why = "the zip cannot be read, or is empty";
        return !items.empty();
    }

    // A release that is one file: that file alone, as `name`, as if a zip held only it. Its SHA-256 was checked
    // when it came.
    bool open_file(const std::string& path, const std::string& name, std::string& why) {
        std::error_code error;
        const auto size = fs::file_size(path, error);
        if (error || size == 0) {
            why = "the download cannot be read, or is empty";
            return false;
        }
        plain = path;
        items = {{-1, name, false, uint64_t(size)}};
        return true;
    }

    // Only what is in the top folder `name`, its path from there. `named`: the zip's own name, for one that does not
    // have a single top folder (unzip_plugins()); empty where other top folders are just left out. False where that
    // leaves nothing.
    bool keep_folder(const std::string& name, const std::string& named, std::string& why) {
        const auto top = [](const Item& item) { return item.path.substr(0, item.path.find('/')); };
        const bool shared = std::all_of(items.begin(), items.end(), [&](const Item& item) {
            return top(item) == top(items[0]) && (item.folder || item.path.find('/') != std::string::npos);
        });
        if (shared || named.empty()) {
            if (!named.empty() && top(items[0]) != name) {
                why = "the zip holds " + top(items[0]) + ", not " + name;
                return false;
            }
            std::vector<Item> in;
            for (auto& item : items)
                if (item.path.rfind(name + "/", 0) == 0) {
                    item.path.erase(0, name.size() + 1);
                    in.push_back(std::move(item));
                }
            items = std::move(in);
        } else if (named != name) {
            why = "the zip has no folder of its own and is named " + named + ", not " + name;
            return false;
        }
        if (items.empty()) why = "the zip holds no " + name;
        return !items.empty();
    }
    uint64_t bytes() const {
        uint64_t sum = 0;
        for (const auto& item : items) sum += item.size;
        return sum;
    }
    bool has_file(const std::string& path) const {
        return std::any_of(items.begin(), items.end(), [&](const Item& item) { return !item.folder && item.path == path; });
    }

    // Its files but those in the kept folders: what the record names.
    std::vector<std::string> own_files(const std::vector<std::string>& keep) const {
        std::vector<std::string> out;
        for (const auto& item : items) {
            bool kept = item.folder;
            for (fs::path at = item.path; !kept && !at.empty(); at = at.parent_path()) kept = is_kept(at.generic_string(), keep);
            if (!kept) out.push_back(item.path);
        }
        return out;
    }

    // Whether one of its folders or files has the place of `path`, a file of the user's: as a file there the zip's wins;
    // `clash` where one has a folder and the other a file, so both cannot be.
    bool ships(const std::string& path, bool& clash) const {
        const auto mine = folded(path);
        for (const auto& item : items) {
            const auto its = folded(item.path);
            if (its == mine && !item.folder) return true;
            clash = clash || its == mine || its.rfind(mine + "/", 0) == 0 || (!item.folder && mine.rfind(its + "/", 0) == 0);
        }
        return false;
    }

    // All of it into the new folder `into`, whose parent is there.
    bool unpack(const fs::path& into, const std::atomic<bool>& stop, std::string& why) {
        if (!make_below(into.parent_path(), into)) {
            why = "the card cannot be written";
            return false;
        }
        for (const auto& item : items) {
            const auto to = into / item.path;
            if (!make_below(into, item.folder ? to : to.parent_path())) {
                why = item.path + " cannot be written to the card";
                return false;
            }
            if (!item.folder && !write(item, to, stop, why)) return false;
            if (stop.load()) {
                why = "stopped";
                return false;
            }
        }
        return true;
    }

private:
    bool write(const Item& item, const fs::path& to, const std::atomic<bool>& stop, std::string& why) {
        const std::unique_ptr<juce::InputStream> in(item.index < 0 ? new juce::FileInputStream(juce::File(juce::String(plain)))
                                                                   : file->createStreamForEntry(item.index));
        const int fd = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0) {
            why = item.path + " cannot be written to the card: " + std::strerror(errno);
            return false;
        }
        std::vector<char> chunk(1 << 16);
        uint64_t written = 0;
        why.clear();
        while (in && why.empty()) {
            const int got = in->read(chunk.data(), int(chunk.size()));
            if (got <= 0) break;
            if (written + uint64_t(got) > item.size) { // more than the zip says
                why = "the zip is damaged: " + item.path;
                break;
            }
            for (int done = 0; done < got && why.empty();) {
                const auto n = ::write(fd, chunk.data() + done, size_t(got - done));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) why = item.path + " cannot be written to the card: " + std::strerror(errno);
                else done += int(n);
            }
            written += uint64_t(got);
            if (stop.load()) why = "stopped";
        }
        if (::close(fd) != 0 && why.empty()) why = item.path + " cannot be written to the card: " + std::strerror(errno);
        if (why.empty() && written != item.size) why = "the zip is damaged: " + item.path;
        return why.empty();
    }
};

// The release zip's name without .zip, as its link has it.
std::string zip_name(const Entry& e) { return fs::path(e.url.substr(e.url.rfind('/') + 1)).stem().string(); }

// ---------------------------------------------------------------- a change

// The note <id>.json. The folders as the card has them below Plugins and Plugin Screens, so another mount point of it
// changes nothing.
struct Note {
    std::string id, token, folder, panel; // panel: empty for none
    bool removal = false, leaves = false; // leaves: a removal, and a folder with what is kept takes the plug-in's place
};
fs::path note_at(const Card& card, const std::string& id) { return card.work / (id + ".json"); }
bool write_note(const Card& card, const Note& note) {
    auto* object = new juce::DynamicObject;
    const juce::var value(object);
    const auto text = [](const std::string& s) { return juce::var(juce::String::fromUTF8(s.data(), int(s.size()))); };
    object->setProperty("token", text(note.token));
    object->setProperty("folder", text(note.folder));
    object->setProperty("panel", text(note.panel));
    object->setProperty("removal", note.removal);
    object->setProperty("leaves", note.leaves);
    const auto json = juce::JSON::toString(value).toStdString();
    return melodee::write_whole(note_at(card, note.id).string(), json.data(), json.size(), true);
}
bool read_note(const Card& card, const std::string& id, Note& note) {
    std::string json;
    juce::var value;
    if (!read_text(note_at(card, id), json) || !juce::JSON::parse(juce::String::fromUTF8(json.data(), int(json.size())), value).wasOk()) return false;
    const auto text = [&](const char* name) { return value[juce::Identifier(name)].toString().toStdString(); };
    note = {id, text("token"), text("folder"), text("panel"), bool(value["removal"]), bool(value["leaves"])};
    return !note.token.empty() && path_ok(note.folder) && folded(note.folder.substr(0, note.folder.find('/'))) != work_folder
        && (note.panel.empty() || (path_ok(note.panel) && note.panel.find('/') == std::string::npos));
}
std::string token() {
    static unsigned count = 0;
    return std::to_string(::getpid()) + "-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "-" + std::to_string(count++);
}

// One folder of a change: where it lives, and its two places in the work folder. `goes`: it is removed, and nothing
// takes its place.
struct Part { fs::path live, fresh, old; bool goes = false; };
Part plugin_part(const Card& card, const Note& note) {
    return {card.plugins / note.folder, card.work / "new" / note.id, card.work / "old" / note.id, note.removal && !note.leaves};
}
Part panel_part(const Card& card, const Note& note) {
    return {card.screens / note.panel, card.work / "new" / (note.id + ".panel"), card.work / "old" / (note.id + ".panel"), note.removal};
}

bool mark(const fs::path& folder, const std::string& token) {
    return melodee::write_whole((folder / marker).string(), token.data(), token.size(), true);
}
enum class Folder : uint8_t { None, Marked, Unmarked, Unknown };
Folder look(const fs::path& folder, const std::string& token) {
    const auto is = what_is(folder);
    if (is == Is::Nothing) return Folder::None;
    if (is != Is::Folder) return Folder::Unknown;
    std::string text;
    if (is_gone(folder / marker)) return Folder::Unmarked;
    if (!read_text(folder / marker, text)) return Folder::Unknown;
    return text == token ? Folder::Marked : Folder::Unmarked;
}

// Done: the new one is in place, or the one removed is out of it; `old`, where there is one, is proven another folder
// than the one in place. Kept: as it was before the change, `old` empty. Doubt: neither can be told, or the card did
// not take a rename: all left as it is.
enum class Outcome : uint8_t { Done, Kept, Doubt };

Outcome put_back(const Card& card, const Part& part, std::string& why) {
    if (is_gone(part.old)) return Outcome::Kept;
    if (!is_folder(part.old) || !is_gone(part.live) || !make_below(card.melodee, part.live.parent_path()) || !move(part.old, part.live, why))
        return Outcome::Doubt;
    return settle(card.plugins) ? Outcome::Kept : Outcome::Doubt;
}
// One folder of a noted change brought to its end from where the renames got to. Nothing is removed here.
Outcome settle_part(const Card& card, const Part& part, const std::string& token, std::string& why) {
    const auto live = look(part.live, token), fresh = look(part.fresh, token), old = look(part.old, token);
    if (live == Folder::Unknown || fresh == Folder::Unknown || old == Folder::Unknown) return Outcome::Doubt;
    if (part.goes) {
        if (old == Folder::None) return live == Folder::Marked ? Outcome::Kept : Outcome::Done; // marked: not set aside yet
        // Another one there (copied there since) is told by the marker it has not.
        return live == Folder::None || (live == Folder::Unmarked && old == Folder::Marked) ? Outcome::Done : Outcome::Doubt;
    }
    if (live == Folder::Marked) return fresh == Folder::None ? Outcome::Done : Outcome::Doubt; // in both: one folder, torn
    if (live == Folder::Unmarked) return old == Folder::None ? Outcome::Kept : Outcome::Doubt;
    if (fresh == Folder::None) return put_back(card, part, why); // lost by a torn rename, or never there
    if (fresh != Folder::Marked) return old == Folder::None ? Outcome::Doubt : put_back(card, part, why); // damaged: not whole for sure
    if (!make_below(card.melodee, part.live.parent_path()) || !move(part.fresh, part.live, why)) return put_back(card, part, why);
    return settle(card.plugins) ? Outcome::Done : Outcome::Doubt;
}

// An old folder removed, its marker last and after the rest is on the card: part of one is still told from a folder
// in its place.
bool drop(const Card& card, const fs::path& folder) {
    if (is_gone(folder)) return true;
    std::vector<fs::path> entries;
    if (!is_folder(folder) || !list(folder, entries)) return false;
    for (const auto& entry : entries)
        if (entry.filename() != marker && !remove_tree(entry)) return false;
    return settle(card.plugins) && remove_tree(folder);
}
// The marker of this change taken off `folder`, and what a cut left of writing it.
bool unmark(const fs::path& folder, const std::string& token) {
    const auto is = look(folder, token);
    if (is == Folder::None) return true;
    if (is == Folder::Unknown) return false;
    const bool ok = is != Folder::Marked || remove_tree(folder / marker);
    return remove_tree(folder / (std::string(marker) + ".new")) && ok;
}

// The work folder's own folders, once nothing is left in them; a Mac's files there go, anything else stays.
void tidy(const Card& card) {
    std::vector<fs::path> entries;
    for (const auto& folder : {card.work / "new", card.work / "old", card.work}) {
        if (!is_folder(folder) || !list(folder, entries)) continue;
        for (const auto& entry : entries)
            if (what_is(entry) == Is::File && mac_file(entry.filename().string())) remove_tree(entry);
        remove_if_empty(folder);
    }
    settle(card.plugins);
}

struct Finished {
    Outcome plugin = Outcome::Doubt, panel = Outcome::Doubt;
    std::string why, panel_why; // what a rename said
};
// A noted change, from wherever it got to, to its end: the install's own and finish_interrupted()'s. The note goes last,
// once every marker is off; where it stays, the next call goes on from there.
Finished finish_change(const Card& card, const Note& note) {
    Finished out;
    const auto plugin = plugin_part(card, note), panel = panel_part(card, note);
    const bool has_panel = !note.panel.empty();
    if ((out.plugin = settle_part(card, plugin, note.token, out.why)) == Outcome::Doubt) return out;
    cut("placed");
    const bool done = out.plugin == Outcome::Done;
    if (!has_panel) out.panel = out.plugin;
    else out.panel = done ? settle_part(card, panel, note.token, out.panel_why) : put_back(card, panel, out.panel_why);
    if (out.panel == Outcome::Doubt) return out;
    cut("panel");
    if (done && !drop(card, plugin.old)) return out;
    if (done && has_panel && !drop(card, panel.old)) return out;
    if (!settle(card.plugins)) return out;
    cut("dropped");
    if (plugin.live.parent_path() != card.plugins) remove_if_empty(plugin.live.parent_path());
    if (!unmark(plugin.live, note.token) || (has_panel && !unmark(panel.live, note.token)) || !settle(card.plugins)) return out;
    cut("unmarked");
    if (!remove_tree(note_at(card, note.id)) || !settle(card.plugins)) return out;
    remove_tree(plugin.fresh); // one not used: never in place, and no note names it now
    remove_tree(panel.fresh);
    tidy(card);
    return out;
}

// Why a change of the plug-in must wait, or "": one of it that finish_interrupted() left.
std::string unfinished(const Card& card, const Entry& e) {
    bool waits = what_is(card.work) == Is::Unknown || !is_gone(note_at(card, e.id));
    for (const char* in : {"new", "old"})
        for (const auto& name : {e.id, e.id + ".panel"}) waits = waits || !is_gone(card.work / in / name);
    if (!waits) return {};
    return "The last change of " + name_of(e) + " could not be finished. Try again. If it fails again, look at the card on a computer:"
           " the folder Melodee/Plugins/" + work_folder + " (hidden) has what was being changed, and may hold your own files. Copy them out,"
           " check the card with the computer's disk check, delete that folder, then install " + name_of(e) + " again.";
}

// The change noted and its old folders set aside: the panel's, then the plug-in's, the point of no return. False: it was
// not reached, or the card takes nothing more; finish_interrupted() goes on from there.
bool begin_change(const Card& card, const Note& note, std::string& why, std::string& panel_why) {
    const auto plugin = plugin_part(card, note), panel = panel_part(card, note);
    const auto unwritten = [&] {
        why = "the card cannot be written";
        return false;
    };
    if (!make_below(card.work, card.work / "old") || !settle(card.plugins) || !write_note(card, note) || !settle(card.plugins)) return unwritten();
    cut("noted");
    if (plugin.goes && !mark(plugin.live, note.token)) return unwritten();
    if (panel.goes && !note.panel.empty() && !mark(panel.live, note.token)) return unwritten();
    if (!settle(card.plugins)) return unwritten();
    if (!note.panel.empty() && !is_gone(panel.live) && !move(panel.live, panel.old, panel_why) && note.removal) {
        why = panel_why;
        return false;
    }
    if (!settle(card.plugins)) return unwritten();
    cut("panel-aside");
    if (!is_gone(plugin.live) && !move(plugin.live, plugin.old, why)) return false;
    if (!settle(card.plugins) || failing("aside")) return unwritten();
    cut("aside");
    return true;
}

// finish_interrupted(), melodee::plugin_folders held.
bool finish_left(const std::string& card_path) {
    const Card card(card_path);
    // Each a folder, none a link.
    if (!is_folder(card.melodee) || !is_folder(card.plugins) || !is_folder(card.work)) return false;
    std::vector<fs::path> entries;
    if (!list(card.work, entries)) return false;
    const std::string json = ".json";
    for (const auto& entry : entries) {
        const auto name = entry.filename().string();
        if (name.size() <= json.size() || name.compare(name.size() - json.size(), json.size(), json) != 0) continue;
        Note note;
        const auto id = name.substr(0, name.size() - json.size());
        if (id_ok(id) && read_note(card, id, note)) finish_change(card, note);
    }
    // What no note names was never moved: unpacked, or a note half written. Where an old folder is there without one,
    // the note was lost: nothing of it is touched.
    for (const auto& entry : entries) {
        const auto name = entry.filename().string();
        const auto id = name.substr(0, name.find('.'));
        if (id_ok(id) && name == id + json + ".new" && is_gone(note_at(card, id))) remove_tree(entry);
    }
    if (is_folder(card.work / "new") && list(card.work / "new", entries))
        for (const auto& entry : entries) {
            const auto name = entry.filename().string();
            const auto id = name.substr(0, name.find('.'));
            if (!id_ok(id) || (name != id && name != id + ".panel") || !is_gone(note_at(card, id))) continue;
            if (is_gone(card.work / "old" / id) && is_gone(card.work / "old" / (id + ".panel"))) remove_tree(entry);
        }
    tidy(card);
    return true;
}

} // namespace

Placed placed(const std::string& card_path, const Entry& entry, Sums* sums) {
    if (!sound(entry)) return {};
    const Card card(card_path);
    for (const auto& folder : places(card, entry)) {
        if (!is_folder(folder)) continue;
        const auto library = folder / library_below(entry);
        const bool recorded = !read_record(folder, entry.id).files.empty(); // one naming none: what a removal left
        if (is_library(library, entry.library, sums)) return {OnCard::Same, folder.string(), recorded};
        if (recorded || what_is(library) == Is::File) return {OnCard::Other, folder.string(), recorded};
    }
    return {};
}

bool install_plugin(const std::string& card_path, const Entry& entry, const std::string& zip_path, const std::string& panels_path,
                    const std::atomic<bool>& stop, std::string& why) {
    why.clear();
    const Card card(card_path);
    if (!sound(entry)) {
        why = "the list's entry for this plug-in is not one to install";
        return false;
    }
    if (!is_folder(card.melodee)) {
        why = "no card: it has no Melodee folder";
        return false;
    }
    if (!make_below(card.melodee, card.plugins)) {
        why = "the card cannot be written";
        return false;
    }
    finish_interrupted(card_path, &stop);
    if (why = unfinished(card, entry); !why.empty()) return false;

    // 1. Where it goes: where a copy is, else where a removal left the user's files, else the list's folder.
    const auto all = places(card, entry);
    Seen before; // what the rest goes by: looked at again before anything is moved
    const bool readable = see(all, before);
    const auto found = placed(card_path, entry);
    const auto left_over = [&](const fs::path& folder) { // no plug-in there: a removal's record, or nothing but what is kept
        std::vector<std::string> other;
        return is_folder(folder) && (read_record(folder, entry.id).whole || (others(folder, {}, entry.keep, {}, other) && other.empty()));
    };
    fs::path live = found.state == OnCard::Absent ? all.front() : fs::path(found.folder);
    if (found.state == OnCard::Absent && is_gone(live) && left_over(all.back())) live = all.back();
    const auto named = live.lexically_relative(card.plugins).generic_string();
    if (!is_gone(live) && !is_folder(live)) {
        why = "Melodee/Plugins/" + named + " is not a folder";
        return false;
    }
    if (read_record(live, entry.id).unreadable) {
        why = "Melodee/Plugins/" + named + "/" + record_file + " cannot be read, so your own files there cannot be told from the plug-in's";
        return false;
    }
    if (found.state == OnCard::Absent && !is_gone(live) && !left_over(live)) {
        std::vector<std::string> other;
        const bool known = others(live, {}, entry.keep, {}, other);
        why = "Melodee/Plugins/" + named + (known && !other.empty() ? " holds " + other[0] + ", which is not the plug-in's. Move it away first" : " cannot be read");
        return false;
    }

    if (!readable) {
        why = "the folder of " + name_of(entry) + " on the card cannot be read";
        return false;
    }

    // 2. The zips read and checked whole, and room for what they hold, before anything is written.
    Zip zip, panels;
    if (single_file(entry) ? !zip.open_file(zip_path, fs::path(entry.library.path).filename().string(), why)
                           : !zip.open(zip_path, why) || !zip.keep_folder(last_part(entry), zip_name(entry), why))
        return false;
    if (!zip.has_file(library_below(entry))) {
        why = "the zip holds no " + library_below(entry);
        return false;
    }
    std::string panel_why;
    const auto no_panel = [&](const std::string& reason) {
        const bool there = what_is(card.screens / entry.panel / "screen.json") == Is::File;
        return name_of(entry) + " is installed, but its panel " + (there ? "was not updated" : "is missing") + (reason.empty() ? "" : ": " + reason);
    };
    const bool wants_panel = !entry.panel.empty() && !panels_path.empty();
    bool has_panel = wants_panel && panels.open(panels_path, panel_why) && panels.keep_folder(entry.panel, {}, panel_why);
    if (has_panel && !is_gone(card.screens / entry.panel) && !is_folder(card.screens / entry.panel)) {
        has_panel = false;
        panel_why = "Melodee/Plugin Screens/" + entry.panel + " is not a folder";
    }
    // What comes over from the copy there: the kept folders, and each file that is not the old version's own.
    std::vector<std::string> staying;
    if (!is_gone(live) && !others(live, {}, entry.keep, read_record(live, entry.id).files, staying)) {
        why = "Melodee/Plugins/" + named + " cannot be read";
        return false;
    }
    std::vector<std::string> carried = entry.keep;
    for (const auto& file : staying) {
        bool clash = false;
        if (zip.ships(file, clash)) continue;
        if (clash) {
            why = "Melodee/Plugins/" + named + "/" + file + " is in the way of the new version's files. Move it away first";
            return false;
        }
        carried.push_back(file);
    }
    uint64_t kept = 0;
    bool any = false;
    for (const auto& path : carried)
        if (!measure(live / path, kept, any)) {
            why = "Melodee/Plugins/" + named + "/" + path + " cannot be read";
            return false;
        }
    const uint64_t needed = std::max(entry.card, zip.bytes() + (has_panel ? panels.bytes() : 0)) + kept;
    if (!has_room(card, needed, reserve)) {
        why = "The card is too full: " + name_of(entry) + " needs " + std::to_string(((needed + reserve) >> 20) + 1) + " MB free";
        return false;
    }

    // 3. Unpacked beside, with what comes over copied in.
    Note note {entry.id, token(), named, has_panel ? entry.panel : std::string(), false, false};
    const auto fresh = plugin_part(card, note).fresh, fresh_panel = card.work / "new" / (entry.id + ".panel");
    const auto refuse = [&](const std::string& reason) {
        why = reason;
        if (stop.load()) return false; // the card may be going: left for finish_interrupted()
        remove_tree(fresh);
        remove_tree(fresh_panel);
        tidy(card);
        return false;
    };
    if (!make_below(card.plugins, fresh.parent_path())) return refuse("the card cannot be written");
    if (!zip.unpack(fresh, stop, why)) return refuse(why);
    if (has_panel && !panels.unpack(fresh_panel, stop, panel_why)) {
        if (stop.load()) return refuse("stopped");
        has_panel = false; // the plug-in goes on without it
        note.panel.clear();
        if (!remove_tree(fresh_panel)) return refuse("the card cannot be written");
    }
    cut("unpacked");
    for (const auto& path : carried)
        if (!keep_one(live, fresh, path, &stop, why)) return refuse(why);
    cut("kept");
    if (!is_library(fresh / library_below(entry), entry.library)) return refuse(library_below(entry) + " in the zip is not the one the list names");
    if (!write_record(fresh, entry.id, zip.own_files(entry.keep)) || !mark(fresh, note.token) || (has_panel && !mark(fresh_panel, note.token))) return refuse("the card cannot be written");
    std::unique_lock<std::mutex> moving;
    if (!melodee::hold_plugin_folders(moving, &stop) || stop.load()) return refuse("stopped");
    // The web page, the picker or a computer may have written there since: what came over would not be all of it.
    if (Seen now; !see(all, now) || now != before) return refuse("the folder of " + name_of(entry) + " on the card changed meanwhile. Try again");

    // 4. The change, from here on finished whatever `stop` says.
    if (!begin_change(card, note, why, panel_why)) {
        finish_left(card_path);
        const auto now = placed(card_path, entry); // finished by it after all, where the card takes it again
        if (now.state != OnCard::Same || now.folder != live.string()) return false;
        why = unfinished(card, entry);
        if (why.empty() && wants_panel && !is_folder(card.screens / entry.panel)) why = no_panel(panel_why);
        return true;
    }
    const auto end = finish_change(card, note);
    if (end.plugin != Outcome::Done) {
        why = end.plugin == Outcome::Kept ? "Melodee/Plugins/" + named + " cannot be put in place: " + end.why : unfinished(card, entry);
        return false;
    }
    why = unfinished(card, entry);
    if (why.empty() && wants_panel && (!has_panel || end.panel != Outcome::Done))
        why = no_panel(end.panel_why.empty() ? panel_why : end.panel_why);
    return true;
}

bool remove_plugin(const std::string& card_path, const Entry& entry, std::string& why, const std::atomic<bool>* stop, bool all_go) {
    why.clear();
    const Card card(card_path);
    std::unique_lock<std::mutex> moving;
    if (!melodee::hold_plugin_folders(moving, stop)) {
        why = "stopped";
        return false;
    }
    finish_left(card_path);
    if (sound(entry) && is_folder(card.plugins))
        if (why = unfinished(card, entry); !why.empty()) return false;
    const auto found = placed(card_path, entry);
    if (found.state == OnCard::Absent) {
        why = name_of(entry) + " is not installed";
        return false;
    }
    if (!found.recorded && !all_go) {
        why = "the card changed. Look again";
        return false;
    }
    const fs::path live = found.folder;
    const auto record = read_record(live, entry.id);
    if (record.unreadable) {
        why = std::string(record_file) + " in the folder of " + name_of(entry) + " cannot be read, so your own files there cannot be told from the plug-in's";
        return false;
    }
    // What stays: the kept folders with files in them and, where a record says which files are the plug-in's, all others.
    std::vector<std::string> leaves;
    if (found.recorded && !others(live, {}, entry.keep, record.files, leaves)) {
        why = "the folder of " + name_of(entry) + " cannot be read";
        return false;
    }
    uint64_t kept = 0;
    for (const auto& file : leaves) {
        bool any = false;
        if (!measure(live / file, kept, any)) {
            why = file + " in " + name_of(entry) + " cannot be read";
            return false;
        }
    }
    for (const auto& folder : entry.keep) {
        bool any = false;
        if (!measure(live / folder, kept, any)) {
            why = folder + " in " + name_of(entry) + " cannot be read";
            return false;
        }
        if (any) leaves.push_back(folder);
    }
    if (!leaves.empty() && !has_room(card, kept, removal_reserve)) {
        why = "The card is too full: removing " + name_of(entry) + " needs " + std::to_string(((kept + removal_reserve) >> 20) + 1) + " MB free to keep your files";
        return false;
    }
    const Note note {entry.id, token(), live.lexically_relative(card.plugins).generic_string(),
                     !entry.panel.empty() && is_folder(card.screens / entry.panel) ? entry.panel : std::string(), true, !leaves.empty()};
    const auto part = plugin_part(card, note);
    const auto refuse = [&](const std::string& reason) {
        why = reason;
        remove_tree(part.fresh);
        tidy(card);
        return false;
    };
    if (!make_below(card.plugins, part.fresh.parent_path())) return refuse("the card cannot be written");
    if (!leaves.empty()) {
        if (!make_below(part.fresh.parent_path(), part.fresh)) return refuse("the card cannot be written");
        for (const auto& path : leaves)
            if (!keep_one(live, part.fresh, path, nullptr, why)) return refuse(why);
        cut("kept");
        if (!write_record(part.fresh, entry.id, {}) || !mark(part.fresh, note.token)) return refuse("the card cannot be written");
    }
    std::string panel_why;
    if (!begin_change(card, note, why, panel_why)) {
        why = name_of(entry) + " cannot be removed: " + why;
        finish_left(card_path);
        // Finished by it after all, where the card takes it again: seen on the card, which may have gone instead.
        const auto left = read_record(live, entry.id);
        if (!(is_gone(live) || (left.whole && left.files.empty())) || !is_folder(card.plugins)) return false;
        why = unfinished(card, entry);
        return true;
    }
    const auto end = finish_change(card, note);
    if (end.plugin == Outcome::Kept) why = name_of(entry) + " cannot be removed: " + end.why;
    else why = unfinished(card, entry);
    return end.plugin == Outcome::Done;
}

bool finish_interrupted(const std::string& card_path, const std::atomic<bool>* stop) {
    std::unique_lock<std::mutex> moving;
    return melodee::hold_plugin_folders(moving, stop) && finish_left(card_path);
}

} // namespace store
