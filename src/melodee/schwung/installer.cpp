// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Portions adapted from Schwung's schwung-manager/main.go, module_config.go and atomic_install.go (v1.10.0):
// Copyright (c) 2025-2026 Charles Vestal, MIT License (licenses/Schwung-LICENSE.txt).
#include "melodee/schwung/installer.h"
#include "melodee/schwung/archive.h"
#include "melodee/schwung/python.h"
#include "melodee/shell/whole_file.h"
#include <juce_core/juce_core.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>

namespace schwung {
namespace {

namespace fs = std::filesystem;

constexpr const char* kinds[] {"sound_generators", "audio_fx", "midi_fx"};
constexpr const char* work_folder = ".installing"; // a dot first: no kind's, and hidden in a file browser
// The proof that a folder is the one this code moved (installer.h): written into a new version before it is put in
// place, and into a module before it is set apart to be removed; each holds a token of that one change. The carry
// list is written into an old version before what is the user's is carried out of it (carry()).
constexpr const char* new_marker = ".melodee-new";
constexpr const char* gone_marker = ".melodee-gone";
constexpr const char* carry_list = ".melodee-carry";
constexpr uintmax_t most_manifest = 1 << 20;

// MELODEE_SCHWUNG_CUT=<step>: the process ends here, as a pulled card or a power cut would end it (the tests).
void cut(const char* step) {
    if (const char* at = std::getenv("MELODEE_SCHWUNG_CUT"); at && !std::strcmp(at, step)) _exit(75);
}
// MELODEE_SCHWUNG_CUT=removing:<n>: the process ends once the n-th entry it removes is gone, a cut inside a removal;
// removing:<n>:reverse takes each folder's entries last name first, as a card lists them in the order they were
// written (the tests). Counted only where it is set: a forked test starts from none.
const char* removal_cut() {
    const char* at = std::getenv("MELODEE_SCHWUNG_CUT");
    return at && !std::strncmp(at, "removing:", 9) ? at + 9 : nullptr;
}
void removed_one() {
    static unsigned long removed = 0;
    if (const char* n = removal_cut(); n && std::strtoul(n, nullptr, 10) == ++removed) _exit(75);
}
bool reversed() {
    const char* n = removal_cut();
    return n && std::strstr(n, ":reverse");
}
// What is written so far on the card itself, not only in the kernel's memory: the next step relies on it.
void settle(const fs::path& root) {
    const int folder = ::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (folder < 0) return;
#ifdef __linux__
    ::syncfs(folder);
#else
    ::fsync(folder);
#endif
    ::close(folder);
}

std::string shown(const std::string& text, size_t most = 100) {
    std::string out;
    for (unsigned char c : text.substr(0, most)) out += c < 0x20 || c == 0x7f ? '?' : char(c);
    return out;
}
bool is_folder(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error));
}
bool is_there(const fs::path& path) {
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}
fs::path normal(const std::string& modules_root) {
    auto root = fs::path(modules_root).lexically_normal();
    return root.has_filename() ? root : root.parent_path();
}
// The card's top, as a person names it: modules_root is <card>/Melodee/Schwung/modules.
fs::path card_of(const fs::path& root) {
    const auto card = root.parent_path().parent_path().parent_path();
    return card.empty() ? root : card;
}

// A folder's entries, sorted; false where it could not be read whole (a card pulled part-way), which is never taken
// for all there is. A folder that is not there has none.
bool list(const fs::path& folder, std::vector<fs::path>& out) {
    out.clear();
    if (!is_there(folder)) return true;
    if (!is_folder(folder)) return false;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return !error;
}
// `path` and all in it removed, each entry before the folder holding it (a link itself, never what it leads to); false
// where any could not be. A cut part-way leaves any part of it: what calls for the removal is kept for last by the
// caller, or taken first, so that what is left still calls for it (drop_attempt(), drop_gone()).
bool remove_tree(const fs::path& path) {
    if (is_folder(path)) {
        std::vector<fs::path> entries;
        if (!list(path, entries)) return false;
        if (reversed()) std::reverse(entries.begin(), entries.end());
        for (const auto& entry : entries)
            if (!remove_tree(entry)) return false;
    }
    std::error_code error;
    if (fs::remove(path, error)) removed_one();
    return !error;
}

// What a Mac leaves on a card (Finder's .DS_Store and ._ files beside what it showed; the trash's, Spotlight's and
// fseventsd's folders): never the installer's, so passed over and never waited for. Its files are removed from the
// work folder; its folders are left as they are (a trash may hold what the user deleted).
bool mac_file(const std::string& name) { return name == ".DS_Store" || name.rfind("._", 0) == 0; }
bool mac_folder(const std::string& name) {
    return name == ".Trashes" || name == ".fseventsd" || name == ".Spotlight-V100" || name == ".TemporaryItems";
}
// An entry of the work folder the installer may have made there: a folder (it makes nothing else there), not a Mac's.
bool installers(const fs::path& entry) { return is_folder(entry) && !mac_folder(entry.filename().string()); }
// Each folder from `root` down to `path` a folder, none of them a link: what is done there stays in modules_root.
bool inside(const fs::path& root, const fs::path& path) {
    const auto rel = path.lexically_relative(root);
    if (rel.empty()) return false;
    fs::path at = root;
    for (const auto& part : rel) {
        if (part == "..") return false;
        if (part == ".") continue;
        at /= part;
        if (!is_folder(at)) return false;
    }
    return true;
}

bool read_text(const fs::path& path, std::string& out) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error || size > most_manifest || !fs::is_regular_file(fs::symlink_status(path, error))) return false;
    std::ifstream in(path, std::ios::binary);
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return bool(in) || in.eof();
}
juce::var parse(const std::string& text) {
    juce::var value;
    if (text.empty() || !juce::JSON::parse(juce::String::fromUTF8(text.data(), int(text.size())), value).wasOk()) return {};
    return value;
}
const juce::var& field(const juce::var& object, const char* name) { return object[juce::Identifier(name)]; }
std::string text(const juce::var& object, const char* name) {
    const auto& value = field(object, name);
    return value.isString() ? value.toString().toStdString() : std::string();
}
// main.go discoverInstalledModules(): component_type, else capabilities.component_type.
std::string type_of(const juce::var& manifest) {
    const auto type = text(manifest, "component_type");
    return type.empty() ? text(field(manifest, "capabilities"), "component_type") : type;
}
std::string id_in(const fs::path& folder) {
    std::string manifest;
    return read_text(folder / "module.json", manifest) ? text(parse(manifest), "id") : std::string();
}
// The module whose module.json is in `folder`: its id and kind folder, both valid; false where that cannot be told.
bool module_at(const fs::path& folder, std::string& id, const char*& kind) {
    std::string manifest_text;
    read_text(folder / "module.json", manifest_text);
    const auto manifest = parse(manifest_text);
    id = text(manifest, "id");
    kind = folder_of(type_of(manifest));
    return valid_id(id) && kind;
}

// `folder`, each part of it below `under` made where it is not there yet; never `under` itself or above it: a card that
// has gone leaves its mount point, and that is the MPC's own storage.
bool make_below(const fs::path& under, const fs::path& folder) {
    if (!is_folder(under)) return false;
    fs::path at = under;
    for (const auto& part : folder.lexically_relative(under)) {
        if (part == "..") return false;
        if (part == ".") continue;
        at /= part;
        std::error_code error;
        fs::create_directory(at, error);
        if (!is_folder(at)) return false;
    }
    return true;
}

std::string token() {
    static std::atomic<unsigned> count {0};
    return std::to_string(::getpid()) + "-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "-"
         + std::to_string(count++);
}
// At a module's top, the installer's own names (its markers, its carry list and write_whole()'s temporaries of them):
// an archive that ships one is refused, and one found in an old version is never carried.
bool reserved(const std::string& name) { return name.rfind(".melodee-", 0) == 0; }

// A marker or a carry list as written: its text, then on a line of its own the FNV-1a hash of it, so one that is there
// but not whole (damaged on the card) is never taken for one. write_whole() puts it in place by a rename.
std::string hash_of(const std::string& text) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
    return hex;
}
// Through: its bytes on the card before its name, so a power cut never leaves one named but not whole (taken for
// doubt, it would hold what an ordinary cut leaves to finish).
bool seal(const fs::path& path, const std::string& body) {
    const auto text = body + "\n" + hash_of(body) + "\n";
    return melodee::write_whole(path.string(), text.data(), text.size(), true);
}
// A marker's or a list's file: not there, or its bytes. `known` false where that cannot be told (it cannot be read).
struct Mark { bool known = true, there = false; std::string bytes; };
Mark mark_at(const fs::path& path) {
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (status.type() == fs::file_type::not_found) return {};
    Mark out;
    out.there = true;
    out.known = !error && fs::is_regular_file(status) && read_text(path, out.bytes);
    return out;
}
// The text seal() wrote, where the file is there and whole.
bool unsealed(const Mark& mark, std::string& body) {
    constexpr size_t tail = 18; // "\n", 16 hex digits, "\n"
    if (!mark.known || !mark.there || mark.bytes.size() < tail) return false;
    const size_t split = mark.bytes.size() - tail;
    if (mark.bytes[split] != '\n' || mark.bytes.back() != '\n') return false;
    body = mark.bytes.substr(0, split);
    return mark.bytes.compare(split + 1, 16, hash_of(body)) == 0;
}
// A new version's marker there and whole; where `token` is given, the one this install wrote (an install's token is
// the name of the folder it unpacks into, which no archive can know beforehand).
bool marked(const fs::path& folder, const std::string& token = {}) {
    std::string body;
    return unsealed(mark_at(folder / new_marker), body) && (token.empty() || body == token);
}
// Two folders proven two, not one under two names: their `name` files differ, there in one and not the other, or with
// other bytes (one folder under two names shows one file through both). Not proven where either cannot be read.
bool apart(const fs::path& a, const fs::path& b, const char* name) {
    const auto x = mark_at(a / name), y = mark_at(b / name);
    return x.known && y.known && (x.there != y.there || x.bytes != y.bytes);
}

// A change of `id` left in doubt is kept in .installing/held/<id> until a person has looked: every later install or
// removal of it says so. One left empty (a hold whose rename failed), or with only a Mac's files, holds nothing.
fs::path held_at(const fs::path& root, const std::string& id) { return root / work_folder / "held" / id; }
bool held(const fs::path& root, const std::string& id) {
    std::vector<fs::path> entries;
    return !list(held_at(root, id), entries) || std::any_of(entries.begin(), entries.end(), installers);
}
// What is held may be the user's own (an old version's ROMs and banks), and the folder is hidden (a dot first): how to
// see it, and to copy what is theirs out before deleting it.
std::string held_reason(const fs::path& root, const std::string& id) {
    const auto card = card_of(root);
    return id + " was left half-changed on the card at " + shown(card.string(), 300) + ". What was changed is kept in "
         + shown(held_at(root, id).lexically_relative(card).generic_string(), 300)
         + ". That folder is hidden: to see it, press Cmd-Shift-period in Finder, or turn on Hidden items in Explorer's View menu."
           " It may hold your own files, such as ROMs and banks. Copy them to the computer first. Then check the card with the"
           " computer's disk check, delete that folder, and install " + id + " again. Last, copy your files back into " + id + "'s folder.";
}
// `folder` moved into held/<id> as `as`, and on the card before anything else is done: a rename removes nothing (one
// folder with two names keeps both), and what is done next may rely on it being gone from where it was.
bool hold(const fs::path& root, const fs::path& folder, const std::string& id, const std::string& as) {
    const auto into = held_at(root, id);
    if (!valid_id(id) || !make_below(root, into)) return false;
    std::error_code error;
    for (int n = 1; n < 100; ++n) {
        const auto to = into / (n == 1 ? as : as + "-" + std::to_string(n));
        if (is_there(to)) continue;
        fs::rename(folder, to, error);
        if (!error) {
            settle(root);
            return true;
        }
        break;
    }
    fs::remove(into, error); // each only when empty
    fs::remove(into.parent_path(), error);
    return false;
}

// Why a change of `id` must wait, or "": one of it that could not be finished (a rename the card did not take, a
// folder that could not be read) is left as it was, and the next change of it waits for it; others do not. An unpack
// folder that cannot be read, or a new version marked by its install whose module.json cannot be read, holds up
// every install: which module it is cannot be told (settle_unpacked()).
std::string unfinished(const fs::path& root, const std::string& id) {
    const auto work = root / work_folder;
    const auto card = shown(card_of(root).string(), 300);
    bool unread = false, waits = false;
    std::vector<fs::path> attempts;
    if (is_folder(work / "unpack") && !list(work / "unpack", attempts)) unread = true;
    for (const auto& attempt : attempts) {
        if (!installers(attempt)) continue;
        std::vector<fs::path> tops;
        if (!list(attempt, tops)) unread = true;
        tops.insert(tops.begin(), attempt);
        for (const auto& top : tops) {
            std::string its;
            const char* kind = nullptr;
            if (!is_folder(top) || !is_there(top / new_marker) || !is_there(top / "module.json")) continue;
            if (module_at(top, its, kind)) waits = waits || its == id;
            else if (marked(top, attempt.filename().string())) unread = true;
        }
    }
    for (const char* kind : kinds) {
        if (is_folder(work / "aside" / kind / id) || is_folder(work / "gone" / kind / id)) waits = true;
        if (is_there(root / kind / id / new_marker) || is_there(root / kind / id / gone_marker)) waits = true;
    }
    if (unread)
        return "Part of the card at " + card + " could not be read, so an earlier install there was not finished. Check the card on a"
               " computer with its disk check, then try again.";
    if (waits)
        return "Melodee could not finish the last change of " + id + " on the card at " + card + ". Try again. If it fails again, check"
               " the card on a computer with its disk check.";
    return {};
}

// The work folder's empty folders removed, a Mac's files first, and the work folder itself once nothing is left in
// it: what is held, and what could not be settled yet, stay. fs::remove() takes a folder only when it is empty, and a
// link itself, never what it leads to.
void tidy(const fs::path& root) {
    const auto work = root / work_folder;
    if (!inside(root, work)) return;
    std::error_code error;
    const auto sweep = [&](const fs::path& folder) {
        std::vector<fs::path> entries;
        if (list(folder, entries))
            for (const auto& entry : entries)
                if (!is_folder(entry) && mac_file(entry.filename().string())) fs::remove(entry, error);
        fs::remove(folder, error);
    };
    for (const std::string part : {"unpack", "aside", "gone", "held"}) {
        std::vector<fs::path> entries;
        if (is_folder(work / part) && list(work / part, entries))
            for (const auto& entry : entries) {
                if (!installers(entry)) continue;
                if (part == "unpack") fs::remove(entry, error); // what is in one is its archive's
                else sweep(entry);
            }
        if (is_folder(work / part)) sweep(work / part);
    }
    sweep(work);
}

bool same_but_case(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}
// Where `id` is installed: each kind folder holding it (one, unless a module changed its kind by hand). False, `why`
// saying so, where a folder cannot be read, where the folder named for it holds another module's module.json, or
// where another name is the same one on the card (exFAT does not tell case apart). A kind folder that is a link is
// not modules_root's: never looked in.
bool where(const fs::path& root, const std::string& id, std::vector<fs::path>& found, std::string& why) {
    found.clear();
    for (const char* kind : kinds) {
        const auto folder = root / kind;
        if (!inside(root, folder)) continue;
        std::vector<fs::path> entries;
        if (!list(folder, entries)) {
            why = std::string(kind) + " cannot be read";
            return false;
        }
        bool named = false;
        for (const auto& entry : entries) {
            const auto name = entry.filename().string(), as_shown = shown(std::string(kind) + "/" + name);
            if (name == id) {
                named = true;
                if (!is_folder(entry)) {
                    why = as_shown + " is not a module's folder";
                    return false;
                }
                if (const auto other = id_in(entry); !other.empty() && other != id) {
                    why = as_shown + " holds " + shown(other) + "'s module.json, not " + id + "'s";
                    return false;
                }
                found.push_back(entry);
            } else if (same_but_case(name, id)) {
                why = as_shown + " is another module's folder, and the card takes it for " + id + "'s (it does not tell case apart)";
                return false;
            }
        }
        if (!named && is_there(folder / id)) {
            why = std::string(kind) + " holds another name the card takes for " + id + " (it does not tell case apart)";
            return false;
        }
    }
    return true;
}

// The JSON object's text with its top-level "version" as `version`, the rest byte for byte as it was (main.go
// pinInstalledModuleVersion() writes it anew; the author's file, its order and its spacing, are kept here).
std::string with_version(const std::string& text, const std::string& version) {
    const auto parsed = parse(text);
    if (!parsed.isObject() || (field(parsed, "version").isString() && field(parsed, "version").toString().toStdString() == version)) return text;
    const auto quoted = juce::JSON::toString(juce::var(juce::String::fromUTF8(version.data(), int(version.size())))).toStdString();
    // The values of the object's own "version" keys (where a key is: after '{' or ',' one level in).
    std::vector<std::pair<size_t, size_t>> spans;
    size_t open = std::string::npos;
    int depth = 0;
    bool key_next = false, version_key = false;
    const auto string_end = [&](size_t at) { // `at` on the opening quote; the index after the closing one
        for (++at; at < text.size(); ++at) {
            if (text[at] == '\\') ++at;
            else if (text[at] == '"') return at + 1;
        }
        return text.size();
    };
    for (size_t at = 0; at < text.size();) {
        const char c = text[at];
        if (c == '"') {
            const auto end = string_end(at);
            if (depth == 1 && key_next) {
                version_key = text.compare(at, end - at, "\"version\"") == 0;
                key_next = false;
            }
            at = end;
            continue;
        }
        if (c == '{' || c == '[') {
            if (depth == 0 && c == '{' && open == std::string::npos) open = at;
            ++depth;
            key_next = depth == 1;
        } else if (c == '}' || c == ']') {
            --depth;
        } else if (c == ',' && depth == 1) {
            key_next = true;
        } else if (c == ':' && depth == 1 && version_key) {
            version_key = false;
            size_t start = at + 1;
            while (start < text.size() && std::strchr(" \t\r\n", text[start])) ++start;
            size_t end = start;
            if (end < text.size() && text[end] == '"') end = string_end(end);
            else { // a number, true, an object: to where it ends
                int inner = 0;
                for (; end < text.size(); ++end) {
                    if (text[end] == '"') { end = string_end(end) - 1; continue; }
                    if (text[end] == '{' || text[end] == '[') ++inner;
                    else if ((text[end] == '}' || text[end] == ']') && inner-- == 0) break;
                    else if (text[end] == ',' && inner == 0) break;
                }
                while (end > start && std::strchr(" \t\r\n", text[end - 1])) --end;
            }
            spans.emplace_back(start, end);
            at = end;
            continue;
        }
        ++at;
    }
    auto out = text;
    for (auto span = spans.rbegin(); span != spans.rend(); ++span) out.replace(span->first, span->second - span->first, quoted);
    if (spans.empty() && open != std::string::npos) { // none: the first member, spaced as the next one is
        size_t first = open + 1;
        while (first < out.size() && std::strchr(" \t\r\n", out[first])) ++first;
        const auto space = out.substr(open + 1, first - open - 1);
        out.insert(first, "\"version\": " + quoted + (first < out.size() && out[first] == '}' ? std::string() : "," + (space.empty() ? std::string(" ") : space)));
    }
    // What it says must be what was meant, the rest as it was: else written anew, as Schwung does.
    const auto wanted = juce::String::fromUTF8(version.data(), int(version.size()));
    const auto rest = [](const juce::var& object) {
        auto copy = object.clone();
        copy.getDynamicObject()->removeProperty("version");
        return juce::JSON::toString(copy, true);
    };
    const auto written = parse(out);
    if (written.isObject() && field(written, "version").toString() == wanted && field(written, "version").isString() && rest(written) == rest(parsed)) return out;
    auto meant = parsed.clone();
    meant.getDynamicObject()->setProperty("version", wanted);
    return juce::JSON::toString(meant).toStdString() + "\n";
}

// The user's own: config.json and secrets/*.txt over what the archive ships (module_config.go
// snapshotModuleUserState()), from the installed version into the new one.
bool keep_user_state(const fs::path& from, const fs::path& to, std::string& why) {
    std::error_code error;
    if (fs::is_regular_file(fs::symlink_status(from / "config.json", error)) && !fs::copy_file(from / "config.json", to / "config.json", fs::copy_options::overwrite_existing, error)) {
        why = "config.json cannot be kept: " + error.message();
        return false;
    }
    if (!is_folder(from / "secrets")) return true;
    std::vector<fs::path> secrets;
    if (!list(from / "secrets", secrets)) {
        why = "secrets/ cannot be read";
        return false;
    }
    for (const auto& secret : secrets) {
        const auto name = secret.filename().string();
        if (name.size() < 5 || name.compare(name.size() - 4, 4, ".txt") || !fs::is_regular_file(fs::symlink_status(secret, error))) continue;
        fs::create_directory(to / "secrets", error); // one folder, in one that is there: never a chain
        if (!is_folder(to / "secrets") || !fs::copy_file(secret, to / "secrets" / name, fs::copy_options::overwrite_existing, error)) {
            why = "secrets/" + shown(name) + " cannot be kept: " + error.message();
            return false;
        }
    }
    return true;
}

// A file in one where the other has a folder, or a folder where it has a file: what the user put in that folder would
// be lost (atomic_install.go installTreeAtomically() fails the same way).
bool kinds_agree(const fs::path& a, const std::string& a_is, const fs::path& b, const std::string& b_is, std::string& why) {
    std::error_code error;
    fs::recursive_directory_iterator it(a, error), end;
    for (; !error && it != end; it.increment(error)) {
        const auto rel = it->path().lexically_relative(a);
        const auto there = b / rel;
        if (!is_there(there)) {
            if (is_folder(it->path())) it.disable_recursion_pending();
            continue;
        }
        const bool folder = is_folder(it->path());
        if (folder != is_folder(there)) {
            why = shown(rel.generic_string()) + ": a " + (folder ? "folder" : "file") + " in " + a_is + ", a " + (folder ? "file" : "folder") + " in " + b_is;
            return false;
        }
    }
    if (error) why = a_is + " cannot be read whole: " + error.message();
    return !error;
}

// What carrying the old version `from` into the new one `to` moves (Schwung's merge): each entry the new one does not
// have, in the folders both have, as a path below `from`; what both have as files stays the new one's. False where a
// folder cannot be read, or where the two disagree on what a name is (a file in one, a folder in the other): `clash`.
bool to_carry(const fs::path& from, const fs::path& to, const fs::path& below, std::vector<std::string>& out, bool& clash) {
    std::vector<fs::path> entries;
    if (!list(from / below, entries)) return false;
    for (const auto& entry : entries) {
        const auto name = entry.filename();
        if (below.empty() && reserved(name.string())) continue; // the installer's own, at the top only
        const auto there = to / below / name;
        if (!is_there(there)) {
            out.push_back((below / name).generic_string());
        } else if (is_folder(entry) != is_folder(there)) {
            clash = true;
            return false;
        } else if (is_folder(entry) && !to_carry(from, to, below / name, out, clash)) {
            return false;
        }
    }
    return true;
}
std::vector<std::string> split(const std::string& body) {
    std::vector<std::string> out;
    for (size_t at = 0; !body.empty() && at <= body.size();) {
        const auto end = std::min(body.find('\0', at), body.size());
        out.push_back(body.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// The old version `aside` settled with the new one `live`: what is the user's carried over, the rest removed. Before
// its first rename the list of what is carried is written into the aside, whole, and settled; the list is removed
// last, once the rest of the aside is removed and settled. So an aside with no list and anything else in it never
// began its carry. One with a list shows where each listed rename got to: in the new version alone (done), in the old
// one alone (to do), in both or in neither (a rename torn by a power cut: both names sharing what they hold, or none).
// Those, and a list that is there but not whole, hold the aside: nothing carried or removed. False when not done
// (held, or left for the next arrival as the card could not be read or written).
bool carry(const fs::path& root, const fs::path& aside, const fs::path& live, const std::string& id) {
    const auto listed_at = aside / carry_list;
    const auto listed = mark_at(listed_at);
    std::string body;
    bool doubt = listed.there && !unsealed(listed, body);
    for (const auto& path : split(body)) {
        const fs::path below(path);
        const bool safe = below.is_relative() && std::none_of(below.begin(), below.end(), [](const fs::path& part) { return part == ".."; });
        doubt = doubt || !safe || is_there(aside / below) == is_there(live / below);
    }
    std::vector<std::string> moving;
    bool clash = false;
    if (!doubt && !to_carry(aside, live, {}, moving, clash) && !clash) return false;
    if (doubt || clash) {
        hold(root, aside, id, "old");
        return false;
    }
    if (!listed.there && !moving.empty()) {
        std::string text;
        for (const auto& path : moving) text += (text.empty() ? "" : std::string(1, '\0')) + path;
        if (!seal(listed_at, text)) return false;
        settle(root);
        cut("listed");
    }
    std::error_code error;
    for (size_t n = 0; n < moving.size(); ++n) {
        fs::rename(aside / moving[n], live / moving[n], error);
        if (error) return false;
        if (n == 0) {
            settle(root);
            cut("carrying");
        }
    }
    settle(root);
    cut("carried");
    std::vector<fs::path> rest; // the new version's own, in their old versions: a cut part-way leaves only such
    if (!list(aside, rest)) return false;
    if (reversed()) std::reverse(rest.begin(), rest.end());
    for (const auto& entry : rest)
        if (entry != listed_at && !remove_tree(entry)) return false;
    settle(root);
    cut("dropping");
    return remove_tree(aside) && !is_there(aside);
}

// An old version set aside, against what is in place now, found by name (never by listing a kind folder: one that
// cannot be read changes nothing here). The new version in place (its marker whole, not in the aside): settled with
// it. None in place, and its own place free: put back. Anything else (two new ones, or its own place taken by a
// folder that may be the aside under a second name: a rename torn by a power cut): held.
void settle_aside(const fs::path& root, const fs::path& aside, const char* kind, const std::string& id) {
    const auto own = root / kind / id;
    std::vector<fs::path> placed;
    for (const char* each : kinds)
        if (inside(root, root / each / id) && marked(root / each / id)) placed.push_back(root / each / id);
    std::error_code error;
    if (placed.empty() && !is_there(own)) {
        if (make_below(root, own.parent_path())) fs::rename(aside, own, error);
    } else if (placed.size() != 1 || (is_there(own) && own != placed[0]) || !apart(aside, placed[0], new_marker)) {
        hold(root, aside, id, "old");
    } else {
        carry(root, aside, placed[0], id);
    }
}

// A version of `id` anywhere: in place in a kind folder, or set aside.
bool anywhere(const fs::path& root, const std::string& id) {
    for (const char* kind : kinds)
        if (is_there(root / kind / id) || is_there(root / work_folder / "aside" / kind / id)) return true;
    return false;
}

// An install's unpack folder removed: the markers of the versions in it first, and on the card before the rest, so a
// cut part-way leaves only what no marker calls a new version, which the next arrival removes as never placed
// (settle_unpacked()). On exFAT a marker is the last entry written to its folder, and a removal in the card's order
// would take its module.json first. False where it could not be.
bool drop_attempt(const fs::path& root, const fs::path& attempt) {
    std::vector<fs::path> tops;
    if (!list(attempt, tops)) return false;
    tops.insert(tops.begin(), attempt);
    for (const auto& top : tops)
        if (is_folder(top) && !remove_tree(top / new_marker)) return false;
    settle(root);
    return remove_tree(attempt);
}
// A removal's folder removed, its marker last and the rest on the card before it: a cut part-way leaves it marked, so
// still told from a module in its place, or empty, which no module in its place can be (finish_interrupted()).
bool drop_gone(const fs::path& root, const fs::path& apart_at) {
    std::vector<fs::path> entries;
    if (!list(apart_at, entries)) return false;
    if (reversed()) std::reverse(entries.begin(), entries.end());
    for (const auto& entry : entries)
        if (entry.filename() != gone_marker && !remove_tree(entry)) return false;
    settle(root);
    return remove_tree(apart_at);
}

// One install's unpack folder (its module at its top, or in a folder of it). A version never marked was never put in
// place: removed. A marked one whose place is taken is removed too where that folder is proven another one; else it
// may be that folder under a second name (the rename that placed it torn): held. A marked, whole one with no version
// of its module anywhere (none, or the old one lost to a rename torn with neither name left) is put in place: never
// one an archive shipped marked, as the token is the attempt's name, made up as it was unpacked. Where a
// rename fails, the attempt stays and its module goes in `pending`; false where what stays is no known module's (the
// attempt, or a module.json in it, cannot be read). One with no module.json is no module: a removal of it cut
// part-way. What is left is removed only where `drop` (finish_interrupted() does it once old versions are put back).
bool settle_unpacked(const fs::path& root, const fs::path& attempt, std::set<std::string>& pending, bool drop) {
    std::vector<fs::path> tops;
    if (!list(attempt, tops)) return false;
    tops.insert(tops.begin(), attempt);
    bool done = true, known = true;
    for (const auto& top : tops) {
        if (!is_folder(top) || !is_there(top / new_marker) || !is_there(top / "module.json")) continue;
        const bool ours = marked(top, attempt.filename().string());
        std::string id;
        const char* kind = nullptr;
        if (!module_at(top, id, kind)) { // ours was marked once its module.json was read whole: it cannot be read now
            if (ours) done = known = false;
            continue;
        }
        const auto live = root / kind / id;
        std::error_code error;
        if (is_there(live)) {
            if (!apart(top, live, new_marker) && !hold(root, top, id, "new")) error = std::make_error_code(std::errc::io_error);
        } else if (ours && !anywhere(root, id)) {
            if (make_below(root, live.parent_path())) fs::rename(top, live, error);
            else error = std::make_error_code(std::errc::io_error);
            if (!error) settle(root);
        }
        if (error) {
            done = false;
            pending.insert(id);
        }
    }
    if (drop && done) drop_attempt(root, attempt); // what is left is never in place under another name
    return known;
}

// A module.json of the archive's: its folder, the id it gives.
struct Found { fs::path folder; std::string id; };
std::vector<Found> modules_in(const fs::path& unpacked) {
    std::vector<Found> found;
    std::string manifest;
    if (read_text(unpacked / "module.json", manifest)) return {{unpacked, text(parse(manifest), "id")}};
    std::vector<fs::path> entries;
    list(unpacked, entries);
    for (const auto& entry : entries)
        if (is_folder(entry) && read_text(entry / "module.json", manifest)) found.push_back({entry, text(parse(manifest), "id")});
    return found;
}

std::string listed(const std::vector<Found>& found) {
    std::string out;
    for (const auto& f : found) out += (out.empty() ? "" : ", ") + shown(f.id.empty() ? f.folder.filename().string() : f.id);
    return out;
}

} // namespace

std::vector<Installed> installed_in(const std::string& modules_root) {
    const auto root = normal(modules_root);
    std::vector<Installed> out;
    std::set<std::string> seen;
    for (const char* kind : kinds) {
        std::vector<fs::path> folders;
        if (!inside(root, root / kind) || !list(root / kind, folders)) continue; // a link is not modules_root's
        for (const auto& folder : folders) {
            std::string manifest_text;
            if (!is_folder(folder) || !read_text(folder / "module.json", manifest_text)) continue;
            const auto manifest = parse(manifest_text);
            Installed module;
            module.id = text(manifest, "id"); // main.go discoverInstalledModules(): a module.json naming no id is no module
            if (!manifest.isObject() || module.id.empty() || !seen.insert(module.id).second) continue;
            module.name = text(manifest, "name");
            module.version = text(manifest, "version");
            module.type = type_of(manifest);
            module.folder = folder.string();
            module.lacks_python = needs_python(module.id) && !has_python(module.folder);
            module.settings = settings_of(module.folder);
            out.push_back(std::move(module));
        }
    }
    std::sort(out.begin(), out.end(), [](const Installed& a, const Installed& b) { return a.id < b.id; });
    return out;
}

// A key a file is named by: letters, digits, '_' and '-', 64 at the most.
static bool secret_key(const std::string& key) {
    if (key.empty() || key.size() > 64) return false;
    for (unsigned char c : key)
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    return true;
}

std::vector<Setting> settings_of(const std::string& folder) {
    std::vector<Setting> out;
    std::string schema;
    if (!read_text(fs::path(folder) / "settings-schema.json", schema)) return out;
    const auto items = field(parse(schema), "items");
    if (!items.isArray()) return out;
    for (const auto& item : *items.getArray()) {
        Setting setting;
        setting.key = text(item, "key");
        if (text(item, "type") != "password" || !secret_key(setting.key) || out.size() >= 16) continue;
        setting.label = shown(text(item, "label"), 60);
        if (setting.label.empty()) setting.label = setting.key;
        setting.help = shown(text(item, "help"), 400);
        const auto url = text(item, "help_url");
        if (url.rfind("https://", 0) == 0 && url.size() <= 300) setting.url = shown(url, 300);
        std::error_code error;
        const auto file = fs::path(folder) / "secrets" / (setting.key + ".txt");
        setting.set = fs::is_regular_file(fs::symlink_status(file, error)) && fs::file_size(file, error) > 0 && !error;
        out.push_back(std::move(setting));
    }
    return out;
}

bool set_secret(const std::string& folder, const std::string& key, const std::string& typed, std::string& why) {
    const auto from = typed.find_first_not_of(' '), to = typed.find_last_not_of(' ');
    const std::string value = from == std::string::npos ? std::string() : typed.substr(from, to - from + 1);
    bool asked = false;
    for (const auto& setting : settings_of(folder)) asked = asked || setting.key == key;
    if (!asked) {
        why = "the module asks for no setting called '" + shown(key, 64) + "'";
        return false;
    }
    if (value.size() > 1024) {
        why = "that is too long for a key or a token";
        return false;
    }
    for (unsigned char c : value)
        if (c < 0x20 || c == 0x7f) {
            why = "a key or a token is one line of text";
            return false;
        }
    const auto secrets = fs::path(folder) / "secrets";
    const auto file = (secrets / (key + ".txt")).string();
    if (!is_folder(folder)) {
        why = "the module is no longer on the card";
        return false;
    }
    if (value.empty()) {
        if (::unlink(file.c_str()) != 0 && errno != ENOENT) {
            why = "the card cannot be written: " + std::string(std::strerror(errno));
            return false;
        }
        return true;
    }
    if (::mkdir(secrets.c_str(), 0700) != 0 && !(errno == EEXIST && is_folder(secrets))) {
        why = "the card cannot be written: " + std::string(std::strerror(errno));
        return false;
    }
    std::error_code error;
    if (is_there(file) && !fs::is_regular_file(fs::symlink_status(file, error))) {
        why = "secrets/" + key + ".txt is not a file";
        return false;
    }
    const std::string line = value + "\n";
    if (!melodee::write_whole(file, line.data(), line.size(), true)) {
        why = "the card cannot be written: secrets/" + key + ".txt";
        return false;
    }
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, error); // exFAT keeps no modes; elsewhere 0600
    return true;
}

void from_catalog(const Catalog& catalog, std::vector<Installed>& installed) {
    for (auto& module : installed) {
        const auto* listed_module = find_module(catalog, module.id);
        module.needs = listed_module ? listed_module->needs : std::vector<std::string>();
        module.installed_at = listed_module ? published_at(*listed_module, module.version) : std::string();
    }
}

// main.go installModuleWithDeps(), as an order: what a module needs first, depth first; one already installed is a
// floor, never installed again (that would undo an update the user chose); `seen` ends a loop. Followed most_needs
// deep at the most: a catalog's chain past that is no module's.
bool install_order(const Catalog& catalog, const std::string& id, const std::vector<Installed>& installed, std::vector<std::string>& order,
                   std::string& why) {
    order.clear();
    why.clear();
    std::set<std::string> seen, here;
    for (const auto& module : installed) here.insert(module.id);
    bool too_deep = false;
    std::function<bool(const CatalogModule&, size_t)> visit = [&](const CatalogModule& module, size_t depth) {
        if (depth > most_needs) {
            too_deep = true;
            why = shown(id) + " needs modules that need others more than " + std::to_string(most_needs) + " deep, more than Melodee follows";
            return false;
        }
        seen.insert(module.id);
        std::string reason;
        if (support_of(module, reason) != Support::Yes) {
            why = module.id + ": " + reason;
            return false;
        }
        for (const auto& need : module.needs) {
            if (need == module.id || seen.count(need)) continue;
            if (here.count(need)) {
                seen.insert(need);
                continue;
            }
            const auto* needed = find_module(catalog, need);
            if (!needed) {
                why = module.id + " needs " + need + ", which is not in the catalog";
                return false;
            }
            if (!visit(*needed, depth + 1)) {
                if (!too_deep) why = module.id + " needs " + need + ", which cannot be installed: " + why;
                return false;
            }
        }
        order.push_back(module.id);
        return true;
    };
    const auto* asked = find_module(catalog, id);
    if (!asked) why = shown(id) + " is not in the catalog";
    if (!asked || !visit(*asked, 0)) {
        order.clear();
        return false;
    }
    return true;
}

std::vector<std::string> needing(const std::string& id, const std::vector<Installed>& installed) {
    std::vector<std::string> out;
    for (const auto& module : installed)
        if (module.id != id && std::find(module.needs.begin(), module.needs.end(), id) != module.needs.end()) out.push_back(module.id);
    std::sort(out.begin(), out.end());
    return out;
}
bool install_archive(const std::string& archive, const std::string& modules_root, const std::string& id, const std::string& version,
                     std::string& installed_id, std::string& why, const std::atomic<bool>* stop, const AddToModule& add) {
    installed_id.clear();
    why.clear();
    if (!id.empty() && !valid_id(id)) {
        why = "'" + shown(id) + "' is not a module's id";
        return false;
    }
    const auto root = normal(modules_root);
    const fs::path work = root / work_folder, card = root.parent_path().parent_path();
    std::error_code error;
    if (!fs::is_regular_file(archive, error)) {
        why = "no archive to install: " + shown(archive);
        return false;
    }
    // Schwung/modules is made where it is not there yet, only in the card's Melodee folder.
    if (!make_below(card, work)) {
        why = is_folder(card) ? "the card cannot be written: " + shown(work.string(), 300) : "no card: " + shown(card.string(), 300) + " is not there";
        return false;
    }
    finish_interrupted(root.string());
    const auto attempt = work / "unpack" / token(); // this install's own: one left by another never stands in its way
    const auto refuse = [&](const std::string& reason) { // what was unpacked, never placed
        why = reason;
        if (is_folder(attempt)) drop_attempt(root, attempt);
        tidy(root);
        return false;
    };
    const auto waits = [&](const std::string& module) { // a change of it left held, or not finished
        const auto reason = held(root, module) ? held_reason(root, module) : unfinished(root, module);
        if (!reason.empty()) refuse(reason);
        return !reason.empty();
    };
    if (!id.empty() && waits(id)) return false;
    if (!make_below(root, attempt.parent_path())) return refuse("the card cannot be written: " + shown(work.string(), 300));

    // 1. Unpacked beside, on the same card, so each later step is a rename.
    UnpackLimits limits;
    limits.stop = stop;
    if (!unpack(archive, attempt.string(), limits, why)) {
        if (stop && stop->load()) return false; // the card may be going: left for finish_interrupted()
        return refuse(why);
    }
    cut("unpacked");

    // 2. Its module: the archive's top, or the folder holding the module asked for (Schwung's are <id>/...).
    const auto found = modules_in(attempt);
    if (found.empty()) return refuse("the archive holds no module.json");
    const Found* chosen = nullptr;
    for (const auto& f : found)
        if (!id.empty() && f.id == id) chosen = &f;
    if (id.empty() && found.size() == 1) chosen = &found[0];
    if (!chosen && id.empty()) return refuse("the archive holds several modules (" + listed(found) + "): which one is not said");
    if (!chosen) return refuse("the archive holds " + listed(found) + ", not " + id);
    std::string manifest_text;
    read_text(chosen->folder / "module.json", manifest_text);
    const auto manifest = parse(manifest_text);
    const auto module_id = text(manifest, "id");
    if (!manifest.isObject()) return refuse("its module.json is not a JSON object");
    if (module_id.empty()) return refuse("its module.json gives no id");
    if (!valid_id(module_id)) return refuse("its module.json's id '" + shown(module_id) + "' is not one a folder can be named");
    CatalogModule as_listed;
    as_listed.id = module_id;
    as_listed.type = type_of(manifest);
    std::string reason;
    if (support_of(as_listed, reason) != Support::Yes) return refuse(module_id + ": " + reason);
    for (const auto& module : found) { // each module's top in the archive, not only this one's: none left marked
        std::vector<fs::path> shipped;
        if (!list(module.folder, shipped)) return refuse("what was unpacked cannot be read");
        for (const auto& entry : shipped)
            if (reserved(entry.filename().string()))
                return refuse(shown(entry.lexically_relative(attempt).generic_string()) + ": a name Melodee keeps for its own use at a module's top");
    }
    if (waits(module_id)) return false; // after: a marker it ships is not taken for one of an install left unfinished
    const fs::path live = root / folder_of(as_listed.type) / module_id;
    // What comes with it (its Python), in its folder before it is marked: placed with it or not at all.
    if (add) {
        std::string reason;
        if (!add(module_id, chosen->folder.string(), reason)) {
            if (stop && stop->load()) { // the card may be going: left for finish_interrupted()
                why = "stopped";
                return false;
            }
            return refuse(reason);
        }
        cut("added");
    }

    // 3. The user's files: what the update cannot take the place of, and what it must not overwrite.
    std::vector<fs::path> old;
    if (!where(root, module_id, old, why)) return refuse(why);
    for (size_t n = 0; n < old.size(); ++n) {
        const auto named = old[n].lexically_relative(root).generic_string();
        if (!kinds_agree(old[n], "the installed version", chosen->folder, "the update", why)) return refuse(why);
        for (size_t m = n + 1; m < old.size(); ++m)
            if (!kinds_agree(old[n], named, old[m], old[m].lexically_relative(root).generic_string(), why)) return refuse(why);
        if (!keep_user_state(old[n], chosen->folder, why)) return refuse(why);
    }
    cut("kept");

    // 4. module.json says the release's version (main.go pinInstalledModuleVersion(): one a bump behind its release
    // would be offered as an update for ever).
    if (!version.empty()) {
        const auto pinned = with_version(manifest_text, version);
        if (pinned != manifest_text && !melodee::write_whole((chosen->folder / "module.json").string(), pinned.data(), pinned.size()))
            return refuse("its module.json cannot be written");
    }
    cut("versioned");
    if (stop && stop->load()) { // the last moment it stops: once marked, it is finished
        why = "stopped";
        return false;
    }
    // 5. Marked, once all of it is on the card: the marker proves the folder in place the new version, and a marked
    // one whole (settle_unpacked(), settle_aside()).
    settle(root);
    if (!seal(chosen->folder / new_marker, attempt.filename().string())) return refuse("the card cannot be written: " + shown(chosen->folder.string(), 300));
    settle(root);
    cut("marked");

    // 6. The swap: the old version set aside, the new one put in its place, each step on the card before the next.
    // The rest (the user's files carried over, the old version and the marker removed) is finish_interrupted()'s, as
    // after a cut; so is undoing a rename that failed.
    const auto failed = [&](const fs::path& folder, const std::string& what) {
        why = shown(folder.lexically_relative(root).generic_string()) + " cannot be " + what + ": " + error.message();
        finish_interrupted(root.string());
        if (old.empty() && is_folder(live) && !is_there(chosen->folder)) { // put in place by it after all
            installed_id = module_id;
            why.clear();
            return true;
        }
        return false;
    };
    for (const auto& folder : old) {
        const auto aside = work / "aside" / folder.parent_path().filename() / module_id;
        if (make_below(root, aside.parent_path())) fs::rename(folder, aside, error);
        else error = std::make_error_code(std::errc::io_error);
        if (error) return failed(folder, "set aside");
    }
    settle(root);
    cut("aside");
    if (make_below(root, live.parent_path())) fs::rename(chosen->folder, live, error);
    else error = std::make_error_code(std::errc::io_error);
    if (error) return failed(live, "put in place");
    settle(root);
    cut("placed");
    finish_interrupted(root.string());
    installed_id = module_id;
    if (held(root, module_id)) why = held_reason(root, module_id); // installed; part of the old version held
    else why = unfinished(root, module_id);
    return true;
}

bool remove_module(const std::string& modules_root, const std::string& id, std::string& why) {
    why.clear();
    if (!valid_id(id)) {
        why = "'" + shown(id) + "' is not a module's id";
        return false;
    }
    const auto root = normal(modules_root);
    finish_interrupted(root.string());
    if (held(root, id)) {
        why = held_reason(root, id);
        return false;
    }
    if (why = unfinished(root, id); !why.empty()) return false;
    std::vector<fs::path> old;
    if (!where(root, id, old, why)) return false;
    if (old.empty()) {
        why = id + " is not installed";
        return false;
    }
    // Marked, then set apart in one rename, then removed: a cut between leaves no half a module where scan_modules()
    // looks, and the marker tells the set-apart folder from the module still in place should a torn rename leave both.
    const auto taken = token();
    std::error_code error;
    for (const auto& folder : old)
        if (!seal(folder / gone_marker, taken)) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be written";
            finish_interrupted(root.string());
            return false;
        }
    settle(root);
    for (const auto& folder : old) {
        const auto apart_at = root / work_folder / "gone" / folder.parent_path().filename() / id;
        if (make_below(root, apart_at.parent_path())) fs::rename(folder, apart_at, error);
        else error = std::make_error_code(std::errc::io_error);
        if (error) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be removed: " + error.message();
            finish_interrupted(root.string());
            return false;
        }
    }
    settle(root);
    cut("taken");
    finish_interrupted(root.string()); // removes what was set apart
    return true;
}

void finish_interrupted(const std::string& modules_root) {
    const auto root = normal(modules_root);
    const auto work = root / work_folder;
    if (!inside(root, work)) return; // none, or a link: never followed
    bool whole = true;              // every module left in the work folder known: the markers of what is done can go
    std::set<std::string> pending;  // ids with something left: their markers stay

    // 1. What installs unpacked, placed or held (settle_unpacked()); what is left is removed in 3, once every old
    // version put back is on the card: a put-back torn with neither name left still leaves the new version to place.
    std::vector<fs::path> attempts;
    if (inside(root, work / "unpack") && !list(work / "unpack", attempts)) whole = false;
    attempts.erase(std::remove_if(attempts.begin(), attempts.end(), [](const fs::path& entry) { return !installers(entry); }), attempts.end());
    for (const auto& attempt : attempts)
        if (!settle_unpacked(root, attempt, pending, false)) whole = false;

    // 2. Old versions set aside (settle_aside()).
    for (const char* kind : kinds) {
        const auto folder = work / "aside" / kind;
        std::vector<fs::path> asides;
        if (!inside(root, folder)) continue;
        if (!list(folder, asides)) whole = false;
        for (const auto& aside : asides) {
            const auto id = aside.filename().string();
            if (!valid_id(id) || !is_folder(aside)) continue; // not one this code set aside: left as it is
            settle_aside(root, aside, kind, id);
            if (is_there(aside)) pending.insert(id);
            settle(root);
            cut("finishing");
        }
    }

    // 3. What is left of each install's unpack folder: removed (drop_attempt()).
    settle(root);
    for (const auto& attempt : attempts)
        if (!settle_unpacked(root, attempt, pending, true)) whole = false;

    // 4. A removal's folders: removed, unless the folder at their own place may be the same one (its marker the same;
    // one emptied by a removal cut part-way never is, drop_gone()).
    for (const char* kind : kinds) {
        const auto folder = work / "gone" / kind;
        std::vector<fs::path> gone;
        if (!inside(root, folder)) continue;
        if (!list(folder, gone)) whole = false;
        for (const auto& apart_at : gone) {
            const auto id = apart_at.filename().string();
            if (!valid_id(id) || !is_folder(apart_at)) continue; // not one this code set apart: left as it is
            const auto own = root / kind / id;
            std::vector<fs::path> left;
            const bool emptied = list(apart_at, left) && left.empty();
            if (!is_there(own) || emptied || apart(apart_at, own, gone_marker)) drop_gone(root, apart_at);
            else hold(root, apart_at, id, "removed");
            if (is_there(apart_at)) pending.insert(id);
        }
    }

    // 5. The markers of changes that are done, once every rename above is on the card (a marker removed before a hold
    // that may not be would leave a folder with two names, one unmarked, for the next arrival to remove).
    settle(root);
    for (const char* kind : kinds) {
        std::vector<fs::path> modules;
        if (!whole || !inside(root, root / kind) || !list(root / kind, modules)) continue;
        for (const auto& module : modules) {
            if (pending.count(module.filename().string()) || !is_folder(module)) continue;
            std::error_code error;
            for (const std::string name : {new_marker, gone_marker})
                for (const auto& file : {module / name, module / (name + ".new")})
                    if (fs::is_regular_file(fs::symlink_status(file, error))) fs::remove(file, error);
        }
    }
    settle(root);
    tidy(root);
    settle(root);
}

} // namespace schwung
