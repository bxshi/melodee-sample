// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/module_list.h"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace melodee {
using schwung::ManagerState;
using schwung::ModuleState;
using schwung::Support;

namespace {
constexpr const char* types[] {"sound_generator", "audio_fx", "midi_fx"};
constexpr const char* folders[] {"sound_generators", "audio_fx", "midi_fx"};
constexpr const char* names[] {"Synths", "Audio FX", "MIDI FX"};
constexpr const char* plugin_names[] {"Instruments", "Effects", "MIDI FX"};

// The job of a module's own, as its row shows it (the page's: not a catalog check, not a file sent).
const ManagerState::Job* running_job(const ManagerState& state, const std::string& id) {
    if (!state.working || state.job.id != id || state.job.kind == "refresh" || state.job.kind == "install_file") return nullptr;
    return &state.job;
}
const ManagerState::Job* waiting_job(const ManagerState& state, const std::string& id) {
    for (const auto& j : state.queue)
        if (j.id == id && (j.kind == "install" || j.kind == "remove")) return &j;
    return nullptr;
}
std::string joined(const std::vector<std::string>& names_of) {
    std::string out;
    for (size_t n = 0; n < names_of.size(); ++n) out += (n ? ", " : "") + names_of[n];
    return out;
}
bool starts_optional(const std::string& text, size_t& after) { // "Optional ...", "optional: ..." (the page's test)
    size_t at = 0;
    while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
    static const std::string word = "optional";
    if (text.size() - at < word.size()) return false;
    for (size_t n = 0; n < word.size(); ++n)
        if (std::tolower(static_cast<unsigned char>(text[at + n])) != word[n]) return false;
    at += word.size();
    if (at < text.size() && std::isalnum(static_cast<unsigned char>(text[at]))) return false; // "optionally"
    while (at < text.size() && (std::isspace(static_cast<unsigned char>(text[at])) || text[at] == ':' || text[at] == ',' || text[at] == '-')) ++at;
    after = at;
    return true;
}
} // namespace

unsigned module_kind_of(UiState::PluginTarget target) {
    return target == UiState::PluginTarget::Instrument ? 0u : target == UiState::PluginTarget::NoteFx ? 2u : 1u;
}
const char* module_kind_type(unsigned kind) { return types[kind % 3]; }
const char* module_kind_folder(unsigned kind) { return folders[kind % 3]; }
const char* module_kind_name(unsigned kind) { return names[kind % 3]; }
const char* plugin_kind_name(unsigned kind) { return plugin_names[kind % 3]; }

const CatalogWords& catalog_words(bool plugin_list) {
    static constexpr CatalogWords catalog {"catalog", "modules"}, list {"list", "plug-ins"};
    return plugin_list ? list : catalog;
}

std::vector<std::string> module_groups(const ManagerState& state) {
    std::vector<std::string> groups;
    if (!state.plugin_list) return groups;
    for (const auto& m : state.modules)
        if (!m.subcategory.empty() && std::find(groups.begin(), groups.end(), m.subcategory) == groups.end()) groups.push_back(m.subcategory);
    return groups;
}

std::vector<unsigned> module_rows(const ManagerState& state, unsigned kind, unsigned group) {
    std::vector<unsigned> rows;
    const std::string type = module_kind_type(kind);
    const auto groups = module_groups(state);
    if (group > groups.size()) return rows;
    const std::string in = group ? groups[group - 1] : std::string();
    for (unsigned n = 0; n < state.modules.size(); ++n)
        if (state.modules[n].type == type && (!state.plugin_list || state.modules[n].subcategory == in)) rows.push_back(n);
    for (unsigned n = 0; n < state.modules.size(); ++n) // no kind of Melodee's: in no slot (schwung::folder_of())
        if (!schwung::folder_of(state.modules[n].type)) rows.push_back(n);
    return rows;
}

std::vector<ModuleFolder> module_folders(const ManagerState& state, unsigned kind, unsigned group) {
    std::vector<ModuleFolder> folders;
    if (group) return folders;
    const auto groups = module_groups(state);
    for (unsigned g = 1; g <= groups.size(); ++g)
        if (const auto rows = module_rows(state, kind, g); !rows.empty()) folders.push_back({g, groups[g - 1], unsigned(rows.size())});
    return folders;
}

bool module_busy(const ManagerState& state, const std::string& id, bool* running) {
    const bool now = running_job(state, id) != nullptr;
    if (running) *running = now;
    return now || waiting_job(state, id) != nullptr;
}

ModuleKey module_key(const ManagerState& state, const ModuleState& module, bool opened) {
    if (module_busy(state, module.id) || module.support != Support::Yes) return ModuleKey::None;
    if (module.installed) {
        if (module.in_catalog && module.update) return ModuleKey::Update;
        if (module.in_catalog && !module.again.empty() && (opened || !state.plugin_list)) return ModuleKey::Again;
        return module.folder.empty() ? ModuleKey::None : ModuleKey::Load;
    }
    return module.in_catalog ? ModuleKey::Install : ModuleKey::None;
}

const char* module_key_name(ModuleKey key) {
    switch (key) {
    case ModuleKey::Install: return "INSTALL";
    case ModuleKey::Update: return "UPDATE";
    case ModuleKey::Again: return "INSTALL AGAIN";
    case ModuleKey::Load: return "LOAD";
    default: return "";
    }
}

bool module_removable(const ManagerState& state, const ModuleState& module) {
    return module.installed && !module_busy(state, module.id);
}

std::string module_needers(const ManagerState& state, const ModuleState& module) {
    std::vector<std::string> by;
    for (const auto& id : module.needed_by) by.push_back(module_name(state, id));
    return joined(by);
}

RemoveAsks module_remove_asks(const ManagerState& state, const ModuleState& module) {
    return !state.plugin_list ? RemoveAsks::Module : module.takes_all ? RemoveAsks::PluginAndFiles : RemoveAsks::Plugin;
}

std::array<std::string, 2> module_remove_lines(RemoveAsks asks) {
    if (asks == RemoveAsks::Module) return {"The module goes. Get more brings it back.", "Undo can't."};
    return {"The plug-in goes. Get more brings it back.",
            asks == RemoveAsks::PluginAndFiles ? "Undo can't. Files you added go too." : "Undo can't. Files you added stay."};
}

std::string module_name(const ManagerState& state, const std::string& id) {
    const auto* m = state.find(id);
    return m && !m->name.empty() ? m->name : id;
}

std::string module_mb(uint64_t bytes) {
    char text[32];
    const double mb = double(bytes) / 1048576.0;
    std::snprintf(text, sizeof text, bytes < 10485760 ? "%.1f" : "%.0f", mb);
    return text;
}

std::string module_job_words(const ManagerState::Job& job, bool plugin_list) {
    if (job.step == "release") return "Starting";
    if (job.step == "download")
        return job.total ? "Downloading " + module_mb(job.done) + " of " + module_mb(job.total) + " MB" : "Installing";
    if (job.step == "install") return "Installing";
    if (job.step == "remove") return "Removing";
    if (job.step == "catalog") return std::string("Checking the ") + catalog_words(plugin_list).list;
    if (job.step == "setting") return "Saving";
    return job.kind == "remove" ? "Removing" : "Starting";
}

std::string module_fact(const ManagerState& state, const ModuleState& module, bool& dim) {
    dim = module.support != Support::Yes && !module.installed;
    if (const auto* job = running_job(state, module.id)) return module_job_words(*job, state.plugin_list);
    if (const auto* waiting = waiting_job(state, module.id)) return waiting->kind == "remove" ? "Removing next" : "Queued";
    if (state.have_last && !state.last.ok && state.last.id == module.id) {
        if (state.last.kind == "remove") return "Not removed";
        if (state.last.kind == "install") return module.installed ? "Not updated" : "Not installed";
    }
    if (module.update) return "Update";
    if (module.installed && state.plugin_list) return module.again.empty() ? "Installed" : module.again; // its panel missing: it loads all the same
    if (module.installed) return !module.again.empty() ? "Install again" : module.in_catalog ? "Installed" : "From a file";
    if (module.support == Support::MoveOnly) return "Move only";
    if (module.support == Support::NotWorking) return "Can't run here";
    return module.latest;
}

float module_progress(const ManagerState& state, const ModuleState& module) {
    const auto* job = running_job(state, module.id);
    if (!job) return -1;
    if (job->step == "download" && job->total) return float(double(job->done) / double(job->total));
    return 1;
}

std::vector<ModuleLine> module_lines(const ManagerState& state, const ModuleState& module) {
    using Kind = ModuleLine::Kind;
    std::vector<ModuleLine> out;
    out.push_back({Kind::Name, module.name.empty() ? module.id : module.name});
    if (!module.author.empty()) out.push_back({Kind::Author, module.author}); // as the catalog says it ("X by Y (port: Z)")
    // Its version: the one out, or the one installed (where it is known) and the one out after it.
    std::string version = !module.installed ? module.latest : module.installed_version.empty() ? "" : module.installed_version + " installed";
    if (module.installed && module.update && !module.latest.empty()) version += (version.empty() ? "" : ", ") + module.latest + " out";
    if (!version.empty()) out.push_back({Kind::Fact, "Version " + version});
    if (const auto* job = running_job(state, module.id)) out.push_back({Kind::Job, module_job_words(*job, state.plugin_list)});
    else if (const auto* waiting = waiting_job(state, module.id)) out.push_back({Kind::Job, waiting->kind == "remove" ? "Removing next" : "Queued"});
    // Why it will not run here, or what stands in the way, as the page's line under it says.
    std::vector<std::string> first; // what installing it installs first
    for (const auto& id : module.needs)
        if (const auto* need = state.find(id); !need || !need->installed) first.push_back(module_name(state, id));
    // A plug-in's last job was done, but not all of it: its panel did not come (store/store.h).
    const bool part_done = state.plugin_list && state.have_last && state.last.ok && !state.last.why.empty() && state.last.id == module.id
                           && module.installed && !module_busy(state, module.id);
    if (module.support == Support::MoveOnly) {
        std::string why = module.why_not;
        size_t at = 0;
        while (at < why.size() && std::isspace(static_cast<unsigned char>(why[at]))) ++at;
        if (why.compare(at, 9, "Move only") == 0 || why.compare(at, 9, "move only") == 0) { // the catalog's reason says it too
            at += 9;
            while (at < why.size() && (std::isspace(static_cast<unsigned char>(why[at])) || why[at] == ':' || why[at] == '.' || why[at] == ',' || why[at] == '-')) ++at;
        }
        why = why.substr(at);
        while (!why.empty() && std::isspace(static_cast<unsigned char>(why.back()))) why.pop_back();
        const bool ends = !why.empty() && (why.back() == '.' || why.back() == '!' || why.back() == '?');
        out.push_back({Kind::Why, "Runs only on Ableton Move" + (why.empty() ? std::string(".") : ": " + why + (ends ? "" : "."))});
    } else if (module.support == Support::NotWorking) {
        out.push_back({Kind::Why, module_sentence(module.why_not)});
    } else if (part_done) {
        out.push_back({Kind::Why, module_sentence(state.last.why)});
    } else if (module.installed && !module.again.empty()) {
        out.push_back({Kind::Why, module_sentence(module.again)});
    } else if (!module.needed_by.empty()) {
        const std::string by = module_needers(state, module);
        out.push_back({Kind::Note, module.needed_by.size() > 1 ? by + " need it: remove them first." : by + " needs it: remove " + by + " first."});
    } else if (!module.installed && !first.empty()) {
        out.push_back({Kind::Note, "Installs " + joined(first) + " first."});
    }
    // How its last job ended, where it failed.
    if (state.have_last && !state.last.ok && state.last.id == module.id && !module_busy(state, module.id)) {
        const std::string name = module.name.empty() ? module.id : module.name;
        const std::string not_done = state.last.kind == "remove" ? "Not removed: " : "Not installed: ";
        out.push_back({Kind::Why, not_done + name + "." + (state.last.why.empty() ? "" : " " + module_sentence(state.last.why))});
    }
    if (!module.description.empty()) out.push_back({Kind::Text, module.description});
    // Files of its own it needs (samples, sound fonts), or may be given, and where they go.
    const char* folder = schwung::folder_of(module.type);
    if (!module.requires.empty() && folder && module.support != Support::MoveOnly) {
        size_t after = 0;
        const bool optional = starts_optional(module.requires, after);
        std::string where = std::string("Melodee/Schwung/modules/") + folder + "/" + module.id + "/";
        out.push_back({Kind::Note, (optional ? "Files you can add: " : "Needs files of your own: ") + module_sentence(module.requires.substr(after)) +
                                       " They go in " + where + (module.installed ? "" : ", once it is installed.")});
    }
    if (module.python)
        out.push_back({Kind::Note, "Comes with Python 3.13 of its own: " + module_mb(module.python_fetch) + " MB more to download, about " +
                                       module_mb(module.python_card) + " MB on the card."});
    if (module.installed && !module.settings.empty()) {
        std::vector<std::string> labels;
        for (const auto& s : module.settings) labels.push_back(s.label.empty() ? s.key : s.label);
        out.push_back({Kind::Note, "Its settings (" + joined(labels) + ") are typed on the web page's Get more tab."});
    }
    if (!module.min_host.empty() && module.support == Support::Yes) out.push_back({Kind::Fact, "Needs Schwung " + module.min_host + " or newer"});
    return out;
}

std::string module_ago(int64_t seconds) {
    if (seconds < 90) return "just now";
    if (seconds < 3600) return std::to_string((seconds + 30) / 60) + " min ago";
    if (seconds < 86400 * 2) return std::to_string((seconds + 1800) / 3600) + " h ago";
    return std::to_string((seconds + 43200) / 86400) + " days ago";
}

std::string module_catalog_words(const ManagerState& state) {
    const auto& words = catalog_words(state.plugin_list);
    const std::string list = words.list;
    std::string title = list;
    title[0] = char(std::toupper(static_cast<unsigned char>(title[0])));
    if (state.card.empty()) return std::string("No SD card in the MPC. Put one in to install ") + words.things + ".";
    if (state.refreshing()) return "Checking the " + list;
    if (state.live) return title + " up to date, checked " + module_ago(std::max<int64_t>(0, state.catalog_age));
    if (state.catalog_at) return "Saved copy of the " + list + ", from " + module_ago(std::max<int64_t>(0, state.catalog_age));
    if (!state.catalog_error.empty()) return "No " + list + " yet";
    return "Reading the " + list;
}

bool modules_offline(const ManagerState& state) { return !state.live && state.network == "offline"; }

const char* const offline_title = "The MPC can't reach the internet";
const char* const offline_steps = "It goes online through your computer, over the USB cable: share its internet with the USB "
                                  "network the MPC makes (it may be listed as MPC Sample). Or use an iPhone or a USB Ethernet "
                                  "adapter: Settings > SYSTEM > NETWORK.";

std::string module_sentence(const std::string& text) {
    size_t from = 0, to = text.size();
    while (from < to && std::isspace(static_cast<unsigned char>(text[from]))) ++from;
    while (to > from && (std::isspace(static_cast<unsigned char>(text[to - 1])) || text[to - 1] == ',' || text[to - 1] == ';' || text[to - 1] == ':')) --to;
    if (from == to) return {};
    std::string out = text.substr(from, to - from);
    out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
    const char last = out.back();
    if (last != '.' && last != '!' && last != '?') out += '.';
    return out;
}

} // namespace melodee
