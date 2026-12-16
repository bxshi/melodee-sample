// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Portions adapted from Schwung's schwung-manager/main.go, module_config.go and atomic_install.go (v1.10.0):
// Copyright (c) 2025-2026 Charles Vestal, MIT License (licenses/Schwung-LICENSE.txt).
#include "melodee/schwung/installer.h"
#include "melodee/schwung/archive.h"
#include "melodee/shell/whole_file.h"
#include <juce_core/juce_core.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <chrono>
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
// place, and into a module before it is set apart to be removed; each holds a token of that one change.
constexpr const char* new_marker = ".melodee-new";
constexpr const char* gone_marker = ".melodee-gone";
constexpr uintmax_t most_manifest = 1 << 20;

// MELODEE_SCHWUNG_CUT=<step>: the process ends here, as a pulled card or a power cut would end it (the tests).
void cut(const char* step) {
    if (const char* at = std::getenv("MELODEE_SCHWUNG_CUT"); at && !std::strcmp(at, step)) _exit(75);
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
std::string marker_of(const fs::path& folder, const char* name) {
    std::string text;
    return read_text(folder / name, text) && text.size() <= 256 ? text : std::string();
}
bool mark(const fs::path& folder, const char* name, const std::string& token) {
    return melodee::write_whole((folder / name).string(), token.data(), token.size());
}

// A change of `id` left in doubt, or files of it that could not be put anywhere, are kept in .installing/held/<id>
// until a person has looked: every later install or removal of it says so.
bool held(const fs::path& root, const std::string& id) { return is_there(root / work_folder / "held" / id); }
std::string held_reason(const fs::path& root, const std::string& id) {
    const auto card = card_of(root);
    return id + " was left half-changed on the card at " + shown(card.string(), 300)
         + " (cut off part-way, or old files that clash with new ones): check the card on a computer (its disk check), then delete "
         + shown((root / work_folder / "held" / id).lexically_relative(card).generic_string(), 300);
}
// `folder` moved into held/<id> as `as`: a rename, which removes nothing (one folder with two names keeps both).
bool hold(const fs::path& root, const fs::path& folder, const std::string& id, const std::string& as) {
    const auto into = root / work_folder / "held" / id;
    if (!valid_id(id) || !make_below(root, into)) return false;
    for (int n = 1; n < 100; ++n) {
        const auto to = into / (n == 1 ? as : as + "-" + std::to_string(n));
        if (is_there(to)) continue;
        std::error_code error;
        fs::rename(folder, to, error);
        return !error;
    }
    return false;
}

// The work folder's empty folders removed, and the work folder itself once nothing is left in it: what is held, and
// what could not be settled yet, stay. fs::remove() takes a folder only when it is empty, and a link itself, never
// what it leads to.
void tidy(const fs::path& root) {
    const auto work = root / work_folder;
    if (!inside(root, work)) return;
    std::error_code error;
    for (const char* part : {"unpack", "aside", "gone"}) {
        if (is_folder(work / part))
            for (const char* kind : kinds) fs::remove(work / part / kind, error);
        fs::remove(work / part, error);
    }
    fs::remove(work, error);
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

// What the old version has that the new one does not (the user's banks, ROMs, MIDI files, presets) moved into it;
// what both have as files stays the new version's. Each a rename on the one card, `moved` after each. What stays
// behind is said: `clash`, a file where the other has a folder (it can never be carried); `unread`, a listing not read
// whole or a rename that failed (a card going: tried again at its next arrival).
struct Carried { bool clash = false, unread = false; };
void carry(const fs::path& from, const fs::path& to, const std::function<void()>& moved, Carried& out) {
    std::vector<fs::path> entries;
    if (!list(from, entries)) out.unread = true;
    for (const auto& entry : entries) {
        const auto name = entry.filename().string();
        if (name == new_marker || name == gone_marker) continue; // an old change's, gone with the old version
        const auto there = to / name;
        if (!is_there(there)) {
            std::error_code error;
            fs::rename(entry, there, error);
            if (error) out.unread = true;
            else moved();
        } else if (is_folder(entry) != is_folder(there)) {
            out.clash = true;
        } else if (is_folder(entry)) {
            carry(entry, there, moved, out);
        }
    }
}

// The old version `aside` and the live folder of its id. Only a live folder proven another one (its new version's
// marker in it, not in the aside: one folder under two names would show it in both) takes what is the user's, and
// the aside is then removed. In doubt, or with files that clash, the aside is held; what could not be read or moved
// stays where it is for the next arrival. Never removed unless all of it is carried. False unless it is gone.
bool settle_aside(const fs::path& root, const fs::path& aside, const fs::path& live, const std::string& id, bool cut_after_first) {
    const auto token = marker_of(live, new_marker);
    if (token.empty() || marker_of(aside, new_marker) == token) {
        hold(root, aside, id, "old");
        return false;
    }
    bool first = true;
    Carried carried;
    carry(aside, live, [&] {
        if (first && cut_after_first) {
            settle(root);
            cut("carrying");
        }
        first = false;
    }, carried);
    if (carried.unread) return false;
    if (carried.clash) {
        hold(root, aside, id, "old");
        return false;
    }
    std::error_code error;
    fs::remove_all(aside, error);
    return true;
}

// An aside of `kind` against what is installed now: settled with the live folder that carries a new version's marker.
// In doubt it is held: no such folder, or a folder at the aside's own place that is not that one (the aside itself
// under a second name, from a rename cut inside the card's update, would be there and hold what the aside holds).
// False unless the aside is gone; a folder that cannot be read leaves it for the next arrival.
bool settle_with_live(const fs::path& root, const fs::path& aside, const std::string& kind, const std::string& id, bool cut_after_first) {
    std::vector<fs::path> live;
    std::string why;
    if (!where(root, id, live, why)) return false;
    fs::path to;
    for (const auto& folder : live)
        if (!marker_of(folder, new_marker).empty()) to = folder;
    const auto own = root / kind / id;
    if (to.empty() || (is_there(own) && own != to)) {
        hold(root, aside, id, "old");
        return false;
    }
    return settle_aside(root, aside, to, id, cut_after_first);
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
            out.push_back(std::move(module));
        }
    }
    std::sort(out.begin(), out.end(), [](const Installed& a, const Installed& b) { return a.id < b.id; });
    return out;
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
                     std::string& installed_id, std::string& why, const std::atomic<bool>* stop) {
    installed_id.clear();
    why.clear();
    if (!id.empty() && !valid_id(id)) {
        why = "'" + shown(id) + "' is not a module's id";
        return false;
    }
    const auto root = normal(modules_root);
    const fs::path work = root / work_folder, unpacked = work / "unpack", card = root.parent_path().parent_path();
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
    if (is_there(unpacked)) { // kept by finish_interrupted(): it could not tell what it is
        why = "an earlier install on this card is not finished yet (part of the card cannot be read)";
        return false;
    }
    const auto refuse = [&](const std::string& reason) { // what was unpacked is this call's own, never placed
        why = reason;
        std::error_code ignored;
        if (is_folder(unpacked)) fs::remove_all(unpacked, ignored);
        tidy(root);
        return false;
    };
    if (!id.empty() && held(root, id)) return refuse(held_reason(root, id));
    if (!make_below(root, work)) return refuse("the card cannot be written: " + shown(work.string(), 300));

    // 1. Unpacked beside, on the same card, so each later step is a rename.
    UnpackLimits limits;
    limits.stop = stop;
    if (!unpack(archive, unpacked.string(), limits, why)) {
        if (stop && stop->load()) return false; // the card may be going: left for finish_interrupted()
        return refuse(why);
    }
    cut("unpacked");

    // 2. Its module: the archive's top, or the folder holding the module asked for (Schwung's are <id>/...).
    const auto found = modules_in(unpacked);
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
    if (held(root, module_id)) return refuse(held_reason(root, module_id));
    CatalogModule as_listed;
    as_listed.id = module_id;
    as_listed.type = type_of(manifest);
    std::string reason;
    if (support_of(as_listed, reason) != Support::Yes) return refuse(module_id + ": " + reason);
    const fs::path live = root / folder_of(as_listed.type) / module_id;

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
    // The marker that proves the live folder the new one once it is placed (settle_aside()).
    if (!mark(chosen->folder, new_marker, token())) return refuse("the card cannot be written: " + shown(chosen->folder.string(), 300));
    settle(root);
    if (stop && stop->load()) {
        why = "stopped";
        return false;
    }

    // 5. The swap: the old version set aside, the new one put in its place, the user's files moved over. Each step
    // reaches the card before the next, so finish_interrupted() finds one whole version, or the parts to make it.
    std::vector<std::pair<fs::path, fs::path>> moved; // live, aside
    const auto put_back = [&] {
        for (const auto& [was, at] : moved) fs::rename(at, was, error);
        settle(root);
    };
    for (const auto& folder : old) {
        const auto aside = work / "aside" / folder.parent_path().filename() / module_id;
        if (!make_below(root, aside.parent_path())) error = std::make_error_code(std::errc::io_error);
        else fs::rename(folder, aside, error);
        if (error) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be set aside: " + error.message();
            put_back();
            return refuse(why);
        }
        moved.emplace_back(folder, aside);
    }
    settle(root);
    cut("aside");
    if (!make_below(root, live.parent_path())) error = std::make_error_code(std::errc::io_error);
    else fs::rename(chosen->folder, live, error);
    if (error) {
        why = shown(live.lexically_relative(root).generic_string()) + " cannot be put in place: " + error.message();
        put_back();
        return refuse(why);
    }
    settle(root);
    cut("placed");
    for (size_t n = 0; n < moved.size(); ++n)
        settle_with_live(root, moved[n].second, moved[n].first.parent_path().filename().string(), module_id, n == 0);
    settle(root);
    cut("carried");
    finish_interrupted(root.string()); // the marker, the work folder, an aside left by a card that went part-way
    installed_id = module_id;
    if (held(root, module_id)) why = held_reason(root, module_id); // installed; what could not be carried is held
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
    std::vector<fs::path> old;
    if (!where(root, id, old, why)) return false;
    if (old.empty()) {
        why = id + " is not installed";
        return false;
    }
    // Marked, then set apart in one rename, then removed: a cut between leaves no half a module where scan_modules()
    // looks, and the marker tells the set-apart folder from the module still in place should a cut leave both.
    const auto taken = token();
    for (const auto& folder : old)
        if (!mark(folder, gone_marker, taken)) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be written";
            return false;
        }
    settle(root);
    std::error_code error;
    for (const auto& folder : old) {
        const auto apart = root / work_folder / "gone" / folder.parent_path().filename() / id;
        if (!make_below(root, apart.parent_path())) error = std::make_error_code(std::errc::io_error);
        else fs::rename(folder, apart, error);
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
    std::string why;

    // 1. A version never put in place is removed, unless the live folder of its id carries its marker: the rename
    // that placed it was cut inside the card's own update, and the two are one folder under two names.
    const auto unpacked = work / "unpack";
    bool whole = true; // every folder read: the markers of what is done can go
    if (is_folder(unpacked)) {
        std::vector<fs::path> tops;
        bool sure = list(unpacked, tops);
        tops.insert(tops.begin(), unpacked);
        for (const auto& top : tops) {
            const auto token = is_folder(top) ? marker_of(top, new_marker) : std::string();
            const auto id = token.empty() ? std::string() : id_in(top);
            std::vector<fs::path> live;
            if (token.empty() || !valid_id(id)) continue;
            if (!where(root, id, live, why)) {
                sure = false; // cannot tell: kept for the next arrival
                continue;
            }
            for (const auto& folder : live)
                if (marker_of(folder, new_marker) == token) {
                    sure = hold(root, top, id, "new") && sure;
                    break;
                }
        }
        std::error_code error;
        if (sure) fs::remove_all(unpacked, error);
        whole = sure;
    }

    // 2. Old versions set aside: put back where the new one is not in place, else settled with it (settle_aside()).
    std::set<std::string> pending; // ids whose change is not done: their markers stay
    for (const char* kind : kinds) {
        const auto folder = work / "aside" / kind;
        std::vector<fs::path> asides;
        if (!inside(root, folder)) continue;
        if (!list(folder, asides)) whole = false;
        for (const auto& aside : asides) {
            const auto id = aside.filename().string();
            if (!valid_id(id) || !is_folder(aside)) continue; // not one this code set aside: left as it is
            std::vector<fs::path> live;
            std::error_code error;
            if (!where(root, id, live, why)) {
                pending.insert(id); // cannot tell: left for the next arrival
                continue;
            }
            if (live.empty()) { // the new version is not in place: the old one put back
                if (make_below(root, root / kind)) fs::rename(aside, root / kind / id, error);
                else error = std::make_error_code(std::errc::io_error);
            } else {
                settle_with_live(root, aside, kind, id, false);
            }
            if (is_there(aside)) pending.insert(id); // not put back, settled or held: left for the next arrival
            settle(root);
            cut("finishing");
        }
    }

    // 3. A removal's folders are removed, unless the module still in place carries the same marker (one folder under
    // two names).
    for (const char* kind : kinds) {
        const auto folder = work / "gone" / kind;
        std::vector<fs::path> gone;
        if (!inside(root, folder)) continue;
        if (!list(folder, gone)) whole = false;
        for (const auto& apart : gone) {
            const auto id = apart.filename().string();
            const auto token = marker_of(apart, gone_marker);
            std::vector<fs::path> live;
            if (!valid_id(id) || !where(root, id, live, why)) {
                pending.insert(id);
                continue;
            }
            // Only the folder at its own place can be it under a second name; one in another kind was marked by
            // the same removal, cut before it was set apart.
            const bool same = !token.empty() && is_there(root / kind / id) && marker_of(root / kind / id, gone_marker) == token;
            std::error_code error;
            if (same) hold(root, apart, id, "removed");
            else fs::remove_all(apart, error);
            if (is_there(apart)) pending.insert(id);
        }
    }

    // 4. The markers of changes that are done. Not while a folder of the work folder could not be read, nor for an id
    // whose change is not settled: the marker is all that tells a folder from itself under a second name.
    for (const char* kind : kinds) {
        std::vector<fs::path> modules;
        if (!whole || !inside(root, root / kind) || !list(root / kind, modules)) continue;
        for (const auto& module : modules) {
            if (pending.count(module.filename().string()) || !is_folder(module)) continue;
            std::error_code error;
            for (const char* name : {new_marker, gone_marker})
                if (is_there(module / name)) fs::remove(module / name, error);
        }
    }
    settle(root);
    tidy(root);
    settle(root);
}

} // namespace schwung
