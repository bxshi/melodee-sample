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

std::string shown(const std::string& text) {
    std::string out;
    for (unsigned char c : text.substr(0, 100)) out += c < 0x20 || c == 0x7f ? '?' : char(c);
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

// `folder`, each part of it below `under` made where it is not there yet; never `under` itself or above it: a card that
// has gone leaves its mount point, and that is the MPC's own storage.
bool make_below(const fs::path& under, const fs::path& folder) {
    if (!is_folder(under)) return false;
    fs::path at = under;
    for (const auto& part : folder.lexically_relative(under)) {
        if (part == "..") return false;
        at /= part;
        std::error_code error;
        fs::create_directory(at, error);
        if (!is_folder(at)) return false;
    }
    return true;
}

// The work folder without what is no one's (a version never put in place, a module being removed), and gone when
// nothing is left in it. An old version that could not be put back stays, for the next finish_interrupted().
void tidy(const fs::path& work) {
    std::error_code error;
    fs::remove_all(work / "unpack", error);
    fs::remove_all(work / "gone", error);
    for (const char* kind : kinds) fs::remove(work / "aside" / kind, error); // each only when empty
    fs::remove(work / "aside", error);
    fs::remove(work, error);
}

// Where `id` is installed: each kind folder holding it (one, unless a module changed its kind by hand).
std::vector<fs::path> where(const fs::path& root, const std::string& id) {
    std::vector<fs::path> found;
    for (const char* kind : kinds)
        if (is_folder(root / kind / id)) found.push_back(root / kind / id);
    return found;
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
    for (const auto& secret : fs::directory_iterator(from / "secrets", error)) {
        const auto name = secret.path().filename().string();
        if (name.size() < 5 || name.compare(name.size() - 4, 4, ".txt") || !fs::is_regular_file(secret.symlink_status(error))) continue;
        fs::create_directories(to / "secrets", error);
        if (error || !fs::copy_file(secret.path(), to / "secrets" / name, fs::copy_options::overwrite_existing, error)) {
            why = "secrets/" + shown(name) + " cannot be kept: " + error.message();
            return false;
        }
    }
    return true;
}

// A file where the other has a folder, or a folder where it has a file: what the user put in that folder would be
// lost (atomic_install.go installTreeAtomically() fails the same way).
bool kinds_agree(const fs::path& installed, const fs::path& update, std::string& why) {
    std::error_code error;
    for (fs::recursive_directory_iterator it(installed, error), end; !error && it != end; it.increment(error)) {
        const auto rel = it->path().lexically_relative(installed);
        const auto there = update / rel;
        if (!is_there(there)) {
            if (it->is_directory(error)) it.disable_recursion_pending();
            continue;
        }
        const bool folder = is_folder(it->path());
        if (folder != is_folder(there)) {
            why = shown(rel.generic_string()) + (folder ? ": a folder in the installed version, a file in the update" : ": a file in the installed version, a folder in the update");
            return false;
        }
    }
    return true;
}

// What the old version has that the new one does not (the user's banks, ROMs, MIDI files, presets) moved into it;
// what both have stays the new version's. Each a rename on the one card. `moved` after each; false where one failed.
bool carry(const fs::path& from, const fs::path& to, const std::function<void()>& moved) {
    std::error_code error;
    std::vector<fs::path> entries;
    for (const auto& entry : fs::directory_iterator(from, error)) entries.push_back(entry.path());
    bool all = !error;
    for (const auto& entry : entries) {
        const auto there = to / entry.filename();
        if (!is_there(there)) {
            fs::rename(entry, there, error);
            if (error) all = false;
            else moved();
        } else if (is_folder(entry) && is_folder(there)) {
            all = carry(entry, there, moved) && all;
        }
    }
    return all;
}

// The new version is in place, `aside` the old one: what is the user's moved over, the rest of it removed. Where a
// move failed, nothing is removed: finish_interrupted() tries again.
void carry_and_drop(const fs::path& root, const fs::path& aside, const fs::path& live, bool cut_after_first = false) {
    bool first = true;
    const bool all = carry(aside, live, [&] {
        if (first && cut_after_first) {
            settle(root);
            cut("carrying");
        }
        first = false;
    });
    std::error_code error;
    if (all) fs::remove_all(aside, error);
}

// A module.json of the archive's: its folder, the id it gives.
struct Found { fs::path folder; std::string id; };
std::vector<Found> modules_in(const fs::path& unpacked) {
    std::vector<Found> found;
    std::string manifest;
    if (read_text(unpacked / "module.json", manifest)) return {{unpacked, text(parse(manifest), "id")}};
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(unpacked, error))
        if (is_folder(entry.path()) && read_text(entry.path() / "module.json", manifest)) found.push_back({entry.path(), text(parse(manifest), "id")});
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.folder < b.folder; });
    return found;
}

std::string listed(const std::vector<Found>& found) {
    std::string out;
    for (const auto& f : found) out += (out.empty() ? "" : ", ") + shown(f.id.empty() ? f.folder.filename().string() : f.id);
    return out;
}

} // namespace

std::vector<Installed> installed_in(const std::string& modules_root) {
    std::vector<Installed> out;
    std::set<std::string> seen;
    std::error_code error;
    for (const char* kind : kinds)
        for (const auto& folder : fs::directory_iterator(fs::path(modules_root) / kind, error)) {
            std::string manifest_text;
            if (!is_folder(folder.path()) || !read_text(folder.path() / "module.json", manifest_text)) continue;
            const auto manifest = parse(manifest_text);
            Installed module;
            module.id = text(manifest, "id"); // main.go discoverInstalledModules(): a module.json naming no id is no module
            if (!manifest.isObject() || module.id.empty() || !seen.insert(module.id).second) continue;
            module.name = text(manifest, "name");
            module.version = text(manifest, "version");
            module.type = type_of(manifest);
            module.folder = folder.path().string();
            out.push_back(std::move(module));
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
// floor, never installed again (that would undo an update the user chose); `seen` ends a loop.
bool install_order(const Catalog& catalog, const std::string& id, const std::vector<Installed>& installed, std::vector<std::string>& order,
                   std::string& why) {
    order.clear();
    why.clear();
    std::set<std::string> seen, here;
    for (const auto& module : installed) here.insert(module.id);
    std::function<bool(const CatalogModule&)> visit = [&](const CatalogModule& module) {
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
            if (!visit(*needed)) {
                why = module.id + " needs " + need + ", which cannot be installed: " + why;
                return false;
            }
        }
        order.push_back(module.id);
        return true;
    };
    const auto* asked = find_module(catalog, id);
    if (!asked) why = shown(id) + " is not in the catalog";
    if (!asked || !visit(*asked)) {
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
    auto root = fs::path(modules_root).lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    const fs::path work = root / work_folder, unpacked = work / "unpack", card = root.parent_path().parent_path();
    std::error_code error;
    if (!fs::is_regular_file(archive, error)) {
        why = "no archive to install: " + shown(archive);
        return false;
    }
    // Schwung/modules is made where it is not there yet, only in the card's Melodee folder.
    if (!make_below(card, work)) {
        why = is_folder(card) ? "the card cannot be written: " + shown(work.string()) : "no card: " + shown(card.string()) + " is not there";
        return false;
    }
    finish_interrupted(root.string());
    if (!make_below(root, work)) {
        why = "the card cannot be written: " + shown(work.string());
        return false;
    }
    const auto refuse = [&](const std::string& reason) {
        why = reason;
        tidy(work);
        return false;
    };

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
    CatalogModule as_listed;
    as_listed.id = module_id;
    as_listed.type = type_of(manifest);
    std::string reason;
    if (support_of(as_listed, reason) != Support::Yes) return refuse(module_id + ": " + reason);
    const fs::path live = root / folder_of(as_listed.type) / module_id;
    if (is_there(live) && !is_folder(live)) return refuse(shown(folder_of(as_listed.type) + ("/" + module_id)) + " is a file, where the module goes");

    // 3. The user's files: what the update cannot take the place of, and what it must not overwrite.
    const auto old = where(root, module_id);
    for (const auto& folder : old)
        if (!kinds_agree(folder, chosen->folder, why) || !keep_user_state(folder, chosen->folder, why)) return refuse(why);
    cut("kept");

    // 4. module.json says the release's version (main.go pinInstalledModuleVersion(): one a bump behind its release
    // would be offered as an update for ever).
    if (!version.empty()) {
        const auto pinned = with_version(manifest_text, version);
        if (pinned != manifest_text && !melodee::write_whole((chosen->folder / "module.json").string(), pinned.data(), pinned.size()))
            return refuse("its module.json cannot be written");
    }
    cut("versioned");
    settle(root);
    if (stop && stop->load()) {
        why = "stopped";
        return false;
    }

    // 5. The swap: the old version set aside, the new one put in its place, the user's files moved over. Each step
    // reaches the card before the next, so finish_interrupted() finds one whole version, or the parts to make it.
    std::vector<std::pair<fs::path, fs::path>> moved; // live, aside
    for (const auto& folder : old) {
        const auto aside = work / "aside" / folder.parent_path().filename() / module_id;
        if (!make_below(root, aside.parent_path())) error = std::make_error_code(std::errc::io_error);
        else fs::rename(folder, aside, error);
        if (error) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be set aside: " + error.message();
            for (const auto& [was, at] : moved) fs::rename(at, was, error);
            settle(root);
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
        for (const auto& [was, at] : moved) fs::rename(at, was, error);
        settle(root);
        return refuse(why);
    }
    settle(root);
    cut("placed");
    bool first = true;
    for (const auto& [was, at] : moved) {
        carry_and_drop(root, at, live, first);
        first = false;
    }
    settle(root);
    cut("carried");
    tidy(work);
    settle(root);
    installed_id = module_id;
    return true;
}

bool remove_module(const std::string& modules_root, const std::string& id, std::string& why) {
    why.clear();
    if (!valid_id(id)) {
        why = "'" + shown(id) + "' is not a module's id";
        return false;
    }
    auto root = fs::path(modules_root).lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    finish_interrupted(root.string());
    const fs::path gone = root / work_folder / "gone";
    const auto old = where(root, id);
    if (old.empty()) {
        why = id + " is not installed";
        return false;
    }
    std::error_code error;
    // Set apart in one rename, then removed: a cut between leaves no half a module where scan_modules() looks.
    for (const auto& folder : old) {
        const auto apart = gone / folder.parent_path().filename() / id;
        if (!make_below(root, apart.parent_path())) error = std::make_error_code(std::errc::io_error);
        else fs::rename(folder, apart, error);
        if (error) {
            why = shown(folder.lexically_relative(root).generic_string()) + " cannot be removed: " + error.message();
            return false;
        }
    }
    settle(root);
    cut("taken");
    tidy(root / work_folder);
    settle(root);
    return true;
}

void finish_interrupted(const std::string& modules_root) {
    const fs::path root(modules_root), work = root / work_folder;
    std::error_code error;
    if (!is_folder(work)) return;
    fs::remove_all(work / "unpack", error); // never in place: its version never was
    for (const char* kind : kinds) {
        std::vector<fs::path> asides;
        for (const auto& entry : fs::directory_iterator(work / "aside" / kind, error)) asides.push_back(entry.path());
        for (const auto& aside : asides) {
            const auto id = aside.filename().string();
            if (!valid_id(id)) { // not one this code set aside
                fs::remove_all(aside, error);
                continue;
            }
            const auto live = where(root, id);
            if (!live.empty()) { // the new version is in place: the user's files into it
                carry_and_drop(root, aside, live.front());
                continue;
            }
            if (make_below(root, root / kind)) fs::rename(aside, root / kind / id, error); // it is not: the old one put back
        }
    }
    settle(root);
    tidy(work); // with "gone", whose removal the cut stopped
    settle(root);
}

} // namespace schwung
