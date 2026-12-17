// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Portions adapted from Schwung's schwung-manager/main.go and module_channel.go (v1.10.0):
// Copyright (c) 2025-2026 Charles Vestal, MIT License (licenses/Schwung-LICENSE.txt).
#include "melodee/schwung/catalog.h"
#include <juce_core/juce_core.h>
#include <array>
#include <cctype>
#include <climits>
#include <cstdint>
#include <unordered_set>
#include <utility>

namespace schwung {
namespace {

// Modules found not to work in Melodee on the MPC (tools/schwung_check.py), with why, as a musician is told it. Read
// only where Melodee installs modules itself (Device::on_card, the MPC's): on the Move, Schwung Manager does, and a
// module here installs and plays as Schwung's own host plays it.
constexpr std::array<std::pair<const char*, const char*>, 4> not_working {{
    // Its effect writes past its own memory a moment after sound goes through it, also in a host of its own.
    {"structor", "it crashes Melodee a moment after sound goes through it"},
    // rtsp://<the device's own network>.<suffix>: on the MPC that network is the cable to the computer.
    {"streamrtsp", "it finds the phone it plays from on the network the device itself is on; the MPC's only network is "
                   "the USB-C cable to your computer, where no phone can be"},
    // Its shairport-sync announces it through Avahi (avahi-daemon, libavahi-common and -client), which the Move runs and
    // the MPC has none of: it cannot start there.
    {"airplay", "it needs the AirPlay helper the Move has (Avahi), which the MPC doesn't have"},
    // Its dsp.so runs every search and every play through bin/yt_dlp_daemon.py (`exec python3`), and its fallback is
    // yt-dlp, a Python program too. Its entry in module_fork.cpp's table stays: a copy already on the card still runs.
    {"webstream", "it needs Python for every search and every play, which the MPC doesn't have"},
}};

// What one module's entry keeps at the most: a catalog of 8 MB could otherwise fill memory with one module's tags.
constexpr size_t most_text = 128, most_description = 4096, most_requires = 1024, most_word = 64, most_tags = 32,
                 most_releases = 256, most_taxonomy = 256 << 10;

juce::var parse(const std::string& text) {
    juce::var value;
    if (text.empty() || !juce::JSON::parse(juce::String::fromUTF8(text.data(), int(text.size())), value).wasOk()) return {};
    return value;
}
const juce::var& field(const juce::var& object, const char* name) { return object[juce::Identifier(name)]; }
// A string field; anything else (a number, an object, nothing) as no text.
std::string text_of(const juce::var& value) { return value.isString() ? value.toString().toStdString() : std::string(); }
std::string text(const juce::var& object, const char* name) { return text_of(field(object, name)); }
// At most `most` bytes, cut where a character begins.
std::string capped(std::string text, size_t most) {
    if (text.size() <= most) return text;
    size_t at = most;
    while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80) --at;
    text.resize(at);
    return text;
}
// A list's strings, the first `most` of them that are at most `longest` bytes and pass `keep`.
template <typename Keep>
std::vector<std::string> texts(const juce::var& value, size_t most, size_t longest, Keep keep) {
    std::vector<std::string> out;
    if (auto* list = value.getArray())
        for (const auto& item : *list) {
            if (out.size() >= most) break;
            if (!item.isString() || item.toString().isEmpty() || size_t(item.toString().getNumBytesAsUTF8()) > longest) continue;
            auto one = item.toString().toStdString();
            if (keep(one)) out.push_back(std::move(one));
        }
    return out;
}

// module.json writes a version as its tag without the "v" (module_channel.go publishedAt()).
std::string without_v(const std::string& version) { return version.rfind('v', 0) == 0 ? version.substr(1) : version; }
std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n"), last = text.find_last_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
}

bool url_part(const std::string& part, bool slash) {
    if (part.empty() || part.size() > 200 || part.find("..") != std::string::npos || part[0] == '.' || part[0] == '/') return false;
    for (unsigned char c : part)
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-' || (slash && c == '/'))) return false;
    return part.back() != '/';
}
bool repository(const std::string& repo) {
    const auto slash = repo.find('/');
    return slash != std::string::npos && repo.find('/', slash + 1) == std::string::npos && url_part(repo, true);
}

// Go's strconv.Atoi as main.go's isNewerSemver() reads a dotted part: a sign and digits, else 0; clamped.
long long go_atoi(const std::string& part) {
    size_t at = 0;
    bool negative = false;
    if (at < part.size() && (part[at] == '+' || part[at] == '-')) negative = part[at++] == '-';
    if (at == part.size()) return 0;
    long long value = 0;
    for (; at < part.size(); ++at) {
        if (part[at] < '0' || part[at] > '9') return 0;
        const int digit = part[at] - '0';
        if (value > (LLONG_MAX - digit) / 10) return negative ? LLONG_MIN : LLONG_MAX;
        value = value * 10 + digit;
    }
    return negative ? -value : value;
}
std::vector<std::string> dotted(const std::string& version) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t dot; (dot = version.find('.', from)) != std::string::npos; from = dot + 1) parts.push_back(version.substr(from, dot - from));
    parts.push_back(version.substr(from));
    return parts;
}
// main.go isNewerSemver(): numbers by dots, more parts newer. Tolerant on purpose: checkHostCompat() compares a
// module's min_host_version with it, where a 1.4.0-beta.1 host satisfies a min of 1.4.0.
bool newer_semver(std::string latest, std::string current) {
    latest = without_v(latest);
    current = without_v(current);
    if (latest == current) return false;
    const auto l = dotted(latest), c = dotted(current);
    for (size_t i = 0; i < l.size() && i < c.size(); ++i) {
        const auto a = go_atoi(l[i]), b = go_atoi(c[i]);
        if (a != b) return a > b;
    }
    return l.size() > c.size();
}
// module_channel.go versionNewer(): as newer_semver(), but a version with a prerelease ("0.13.0-beta.1") is older
// than the same version without one.
bool version_newer(const std::string& a, const std::string& b) {
    const auto split = [](const std::string& v) {
        const auto bare = without_v(v);
        const auto dash = bare.find('-');
        return dash == std::string::npos ? std::make_pair(bare, std::string()) : std::make_pair(bare.substr(0, dash), bare.substr(dash + 1));
    };
    const auto [a_base, a_pre] = split(a);
    const auto [b_base, b_pre] = split(b);
    if (a_base == b_base && a_pre.empty() != b_pre.empty()) return a_pre.empty();
    return newer_semver(a, b);
}

} // namespace

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 100 || id[0] == '.' || id.back() == '.') return false; // Linux's exFAT drops a last '.'
    for (unsigned char c : id)
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

bool read_catalog(const std::string& json, const std::string& metadata_json, Catalog& out, std::string& why) {
    out = {};
    const auto catalog = parse(json);
    if (!catalog.isObject()) { why = "the catalog is not one: no JSON object"; return false; }
    const auto* modules = field(catalog, "modules").getArray();
    if (!modules) { why = "the catalog lists no modules"; return false; }
    const auto& version = field(catalog, "catalog_version");
    out.version = version.isInt() || version.isInt64() || version.isDouble() ? int(version) : 0;
    if (field(catalog, "taxonomy").isObject()) out.taxonomy_json = juce::JSON::toString(field(catalog, "taxonomy"), true).toStdString();
    if (out.taxonomy_json.size() > most_taxonomy) out.taxonomy_json.clear();
    // Best-effort, as Schwung Manager fetches it: without it, no latest version and no dates.
    const auto metadata = parse(metadata_json);
    std::unordered_set<std::string> ids; // the first entry of an id is the one kept
    for (const auto& entry : *modules) {
        if (out.modules.size() >= most_modules) break; // Schwung's has some 200
        if (!entry.isObject()) continue;
        CatalogModule m;
        m.id = text(entry, "id");
        if (!valid_id(m.id) || !ids.insert(m.id).second) continue;
        m.name = capped(text(entry, "name"), most_text);
        m.description = capped(text(entry, "description"), most_description);
        m.author = capped(text(entry, "author"), most_text);
        m.type = capped(text(entry, "component_type"), most_word);
        m.subcategory = capped(text(entry, "subcategory"), most_word); // a slug the taxonomy may not list: kept, shown as it is
        m.repo = text(entry, "github_repo");
        m.branch = text(entry, "default_branch");
        m.asset = text(entry, "asset_name");
        if (!repository(m.repo)) m.repo.clear();
        if (!url_part(m.branch, true)) m.branch.clear();
        if (!url_part(m.asset, false)) m.asset.clear();
        m.min_host = capped(text(entry, "min_host_version"), most_word);
        m.requires_text = capped(text(entry, "requires"), most_requires);
        m.tags = texts(field(entry, "tags"), most_tags, most_word, [](const std::string&) { return true; });
        // One more than Melodee follows, to know there are more (support_of()).
        m.needs = texts(field(entry, "requires_modules"), most_needs + 1, 100, valid_id);
        const auto& release = metadata.isObject() ? field(metadata, m.id.c_str()) : juce::var();
        if (release.isObject()) {
            // The stable channel's version (module_channel.go channelStableVersion()); Melodee offers no other.
            const auto& stable = field(field(release, "channels"), "stable");
            m.latest = without_v(stable.isObject() && !text(stable, "version").empty() ? text(stable, "version") : text(release, "version"));
            if (m.latest.size() > most_word) m.latest.clear();
            if (auto* list = field(release, "releases").getArray())
                for (const auto& r : *list) {
                    if (m.releases.size() >= most_releases) break;
                    const auto tag = r.isObject() ? text(r, "tag") : std::string(), published = r.isObject() ? text(r, "published_at") : std::string();
                    if (!tag.empty() && tag.size() <= most_word && published.size() <= most_word) m.releases.push_back({without_v(tag), published});
                }
            m.published = published_at(m, m.latest);
        }
        out.modules.push_back(std::move(m));
    }
    why.clear();
    return true;
}

const CatalogModule* find_module(const Catalog& catalog, const std::string& id) {
    for (const auto& m : catalog.modules)
        if (m.id == id) return &m;
    return nullptr;
}

bool read_release(const std::string& release_json, const CatalogModule& module, Release& out) {
    out = {};
    auto release = parse(release_json);
    if (!release.isObject()) return false;
    // The multi-module shape (main.go ReleaseJSON.forModule()): one repository's several catalog entries.
    const auto& modules = field(release, "modules");
    if (auto* each = modules.getDynamicObject(); each && each->getProperties().size() > 0) {
        const juce::var own = field(modules, module.id.c_str()); // a copy: `modules` goes with `release`
        if (!own.isObject()) return false;
        release = own;
    }
    // module_channel.go stableEntry(): channels.stable where it names something, else the top-level pair.
    const auto& stable = field(field(release, "channels"), "stable");
    const bool from_channel = stable.isObject() && (!text(stable, "version").empty() || !text(stable, "download_url").empty());
    const auto& entry = from_channel ? stable : release;
    out.version = text(entry, "version");
    out.url = text(entry, "download_url");
    const bool web = out.url.rfind("https://", 0) == 0 || out.url.rfind("http://", 0) == 0;
    bool printable = out.version.size() <= 64 && out.url.size() <= 2048;
    for (unsigned char c : out.version + out.url) printable = printable && c >= 0x20 && c != 0x7f;
    if (!web || !printable) { out = {}; return false; }
    return true;
}

Release latest_asset(const CatalogModule& module) {
    if (!repository(module.repo) || !url_part(module.asset, false)) return {};
    return {"", "https://github.com/" + module.repo + "/releases/latest/download/" + module.asset};
}

int compare_versions(const std::string& a, const std::string& b) {
    return version_newer(a, b) ? 1 : version_newer(b, a) ? -1 : 0;
}

std::string published_at(const CatalogModule& module, const std::string& version) {
    const auto wanted = without_v(trimmed(version));
    if (wanted.empty()) return {};
    for (const auto& r : module.releases)
        if (r.version == wanted) return r.published;
    return {};
}

// module_channel.go updateAvailable(): a release published later supersedes one published earlier, whatever its
// name; where either cannot be dated (a sideloaded build, metadata without dates), the version compare.
bool update_available(const std::string& installed, const std::string& installed_at, const CatalogModule& module) {
    const auto& offered = module.latest;
    if (offered.empty() || installed.empty() || offered == without_v(installed)) return false;
    if (!module.published.empty() && !installed_at.empty()) return module.published > installed_at; // RFC 3339, UTC: as text
    return version_newer(offered, installed);
}

Support support_of(const CatalogModule& module, std::string& why) {
    why.clear();
    if (!folder_of(module.type)) {
        if (module.type == "tool" || module.type == "overtake") {
            why = "Move only: it takes over the Move's pads, steps and screen";
            return Support::MoveOnly;
        }
        why = module.type.empty() ? "the catalog names no kind for it" : "Melodee does not host " + module.type + " modules";
        return Support::NotWorking;
    }
    if (module.needs.size() > most_needs) {
        why = "it needs more than " + std::to_string(most_needs) + " other modules, more than Melodee follows";
        return Support::NotWorking;
    }
    // main.go checkHostCompat(), against the Schwung whose code Melodee carries.
    if (!module.min_host.empty() && newer_semver(module.min_host, host_version)) {
        why = "needs Schwung " + module.min_host + " or later; Melodee carries Schwung " + host_version;
        return Support::NotWorking;
    }
    for (const auto& [id, reason] : not_working)
        if (module.id == id) {
            why = reason;
            return Support::NotWorking;
        }
    return Support::Yes;
}

const char* folder_of(const std::string& type) {
    if (type == "sound_generator") return "sound_generators";
    if (type == "audio_fx") return "audio_fx";
    if (type == "midi_fx") return "midi_fx";
    return nullptr;
}

} // namespace schwung
