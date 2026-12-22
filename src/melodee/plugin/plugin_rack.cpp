// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/engine/dsp.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/clap_instance.h"
#include <sample_host/companion_host.h>
#include "melodee/plugin/companion_package.h"
#include "melodee/plugin/companion_screen.h"
#include "melodee/plugin/idle_gate.h"
#include "melodee/plugin/page_file.h"
#include "melodee/plugin/page_library.h"
#include "melodee/plugin/plugin_skin.h"
#include "melodee/plugin/plugin_pages.h"
#include "melodee/plugin/program_jobs.h"
#include "melodee/plugin/plugin_runner.h"
#include "melodee/plugin/plugin_support.h"
#include "melodee/plugin/rate_bridge.h"
#include "melodee/plugin/timed_state.h"
#include "melodee/plugin/nam.h"
#include "melodee/plugin/vst2_bridge_instance.h"
#include "melodee/plugin/vst2_instance.h"
#include "melodee/plugin/xpl_preset.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/whole_file.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include "melodee/plugin/screen_ids.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <system_error>
#include <utility>
#include <unistd.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace melodee {
namespace fs = std::filesystem;

namespace {
constexpr int bridge_block_ms = 40; // a 32-bit plug-in that has not answered by then counts as crashed
constexpr std::chrono::milliseconds state_wait {200}; // a state read (all of a project's at once) waits this long at most
// A sleep or an opening again put off is tried again (Entry::put_off()) without waiting for a thread that holds the
// plug-in, and gives one that is not held this long to answer (a few of a module's blocks): the shell, which waits for
// the rack's lock, waits no longer than that for a retry.
constexpr std::chrono::milliseconds retry_answer {10};

// A state read's time, with `left` still to read by `until` (this one among them): an equal share of what is left, so
// that one that does not answer does not use up the time of those after it.
std::chrono::steady_clock::time_point share_of(std::chrono::steady_clock::time_point until, size_t left) {
    const auto now = std::chrono::steady_clock::now();
    if (left <= 1 || now >= until) return until;
    return now + (until - now) / long(left);
}

// A plug-in's state into `out`, any call into it given up at `until` where it can be asked so (plugin/timed_state.h: a
// Schwung module's, the last it kept with its values as they are now past that, said Late; `wait` false: Held, nothing
// written, while another thread holds it); any other as JUCE reads it.
StateRead read_state(juce::AudioPluginInstance& instance, std::vector<uint8_t>& out, std::chrono::steady_clock::time_point until,
                     bool wait = true) {
    juce::MemoryBlock block;
    StateRead read = StateRead::Whole;
    if (auto* timed = dynamic_cast<TimedState*>(&instance)) {
        read = timed->stateBy(block, until, wait);
        if (read == StateRead::Held) return read;
    } else {
        instance.getStateInformation(block);
    }
    out.assign(static_cast<const uint8_t*>(block.getData()), static_cast<const uint8_t*>(block.getData()) + block.getSize());
    return read;
}

// JUCE's message thread, for VST3 plug-ins: made and torn down on it.
class MessageThread {
public:
    void start() {
        std::lock_guard<std::mutex> once(starting); // two racks' threads (the live one's and a print host's) may ask at once
        if (thread.joinable()) return;
        std::mutex m;
        std::condition_variable up;
        bool ready = false;
        thread = std::thread([&] {
            auto* messages = juce::MessageManager::getInstance();
            messages->setCurrentThreadAsMessageThread();
            { std::lock_guard<std::mutex> held(m); ready = true; }
            up.notify_one();
            messages->runDispatchLoop();
        });
        std::unique_lock<std::mutex> held(m);
        up.wait(held, [&] { return ready; });
    }
    void stop() {
        std::lock_guard<std::mutex> once(starting);
        if (!thread.joinable()) return;
        juce::MessageManager::getInstance()->stopDispatchLoop();
        thread.join();
        juce::MessageManager::deleteInstance();
    }
    bool running() const { return thread.joinable(); }
    template <class F> void run(F&& f) { if (running()) juce::MessageManager::callSync(std::forward<F>(f)); else f(); }
private:
    std::thread thread;
    std::mutex starting;
};
MessageThread& message_thread() { static MessageThread t; return t; }
// Racks alive: the message thread stops with the last (a print host's rack goes while the live one plays on).
std::atomic<unsigned> racks {0};

void put(char* to, size_t room, const std::string& text) {
    std::snprintf(to, room, "%s", text.c_str());
}

// A plain number as a plug-in may write it ("75.000000", "0.010000"): without the zeros that say nothing.
std::string tidy(std::string text) {
    size_t dot = text.find('.');
    if (dot == std::string::npos || text.find_first_not_of("-+0123456789.") != std::string::npos) return text;
    size_t last = text.find_last_not_of('0');
    text.erase(last == dot ? dot : last + 1);
    return text.empty() || text == "-" ? "0" : text == "-0" ? "0" : text;
}

// Where plug-ins are copied to run from: RAM (/run on the MPC; the card is noexec).
fs::path stage_root() {
    if (const char* own = std::getenv("MELODEE_PLUGIN_STAGE")) return own;
    std::error_code error;
    if (fs::is_directory("/run", error) && access("/run", W_OK) == 0) return "/run/melodee-plugins/stage";
    return fs::temp_directory_path(error) / "melodee-plugins/stage";
}

// The folders beside a plug-in on the card, linked beside its copy: one that looks beside itself for its data finds
// it there (Surge XT: its SurgeXTData folder, patches and wavetables).
void link_neighbours(const fs::path& from, const fs::path& to) {
    std::error_code e;
    for (auto it = fs::directory_iterator(from.parent_path(), e); !e && it != fs::directory_iterator(); it.increment(e)) {
        std::error_code f;
        auto name = it->path().filename();
        if (it->path() == from || name.string().empty() || name.string()[0] == '.' || !it->is_directory(f)) continue;
        if (!fs::exists(to / name, f)) fs::create_directory_symlink(it->path(), to / name, f);
    }
}

// What a plug-in may load or run, so copied off the card (mounted noexec): a library (x.so, libx.so.1), or an ARM
// program without an extension.
bool runs(const fs::path& path) {
    auto name = path.filename().string();
    for (auto& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (name.size() > 3 && name.compare(name.size() - 3, 3, ".so") == 0) return true;
    if (name.find(".so.") != std::string::npos) return true;
    return !path.has_extension() && arm_elf(path.string()) != 0;
}

// The folders in an MPC plug-in folder holding something that runs(), each relative to it.
std::vector<fs::path> folders_that_run(const fs::path& from) {
    std::vector<fs::path> out;
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(from, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        std::error_code f;
        if (it->is_directory(f) || !runs(it->path())) continue;
        for (auto dir = it->path().lexically_relative(from).parent_path(); !dir.empty(); dir = dir.parent_path())
            if (std::find(out.begin(), out.end(), dir) == out.end()) out.push_back(dir);
    }
    return out;
}

// A plug-in's files into `to`: a VST3 bundle without other machines' builds, an MPC plug-in folder (its folders with
// no library linked, so its data stays on the card: OxZygen's samples are 160 MB), a .so alone; the folders beside it
// linked.
bool stage_copy(const PluginFile& file, const fs::path& to, std::string& error) {
    std::error_code e;
    fs::create_directories(to, e);
    fs::path from(file.path);
    link_neighbours(from, to);
    if (!fs::is_directory(from, e)) {
        fs::copy_file(from, to / from.filename(), fs::copy_options::overwrite_existing, e);
        if (e) { error = "Could not copy: " + e.message(); return false; }
        return true;
    }
    fs::path target = to / from.filename();
    fs::create_directories(target, e);
    bool mpc_folder = file.format == PluginFormat::Vst2 || file.format == PluginFormat::Vst2Arm32;
    std::vector<fs::path> copied = mpc_folder ? folders_that_run(from) : std::vector<fs::path> {};
    for (auto it = fs::recursive_directory_iterator(from, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        auto rel = fs::relative(it->path(), from, e);
        auto first = rel.begin(), second = std::next(first);
        // Contents/<other machine>: not needed here.
        if (file.format == PluginFormat::Vst3 && *first == "Contents" && second != rel.end() && *second != "aarch64-linux" && *second != "Resources") {
            if (it->is_directory(e)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_directory(e)) {
            if (mpc_folder && std::find(copied.begin(), copied.end(), rel) == copied.end()) {
                fs::create_directory_symlink(it->path(), target / rel, e);
                it.disable_recursion_pending();
            } else {
                fs::create_directories(target / rel, e);
            }
        } else {
            fs::copy_file(it->path(), target / rel, fs::copy_options::overwrite_existing, e);
        }
        if (e) { error = "Could not copy: " + e.message(); return false; }
    }
    return !e;
}

// The staged copy of the plug-in's library (the same place inside `to`).
std::string staged_library(const PluginFile& file, const fs::path& to) {
    fs::path from(file.path);
    std::error_code e;
    if (!fs::is_directory(from, e)) return (to / from.filename()).string();
    return (to / from.filename() / fs::relative(file.library, from, e)).string();
}
std::string staged_path(const PluginFile& file, const fs::path& to) { return (to / fs::path(file.path).filename()).string(); }

// A VST3 or LV2 bundle or a CLAP library: listed by its file's name until it is opened, then by its plug-ins' own
// names.
bool named_inside(PluginFormat format) {
    return format == PluginFormat::Vst3 || format == PluginFormat::Lv2 || format == PluginFormat::Clap;
}

// The formats JUCE hosts: made, scanned and freed on its message thread.
bool juce_hosted(PluginFormat format) { return format == PluginFormat::Vst3 || format == PluginFormat::Lv2; }
// A host for one of them. An LV2 one is a lilv world of its own (the plug-ins it opens keep it), so two copies of the
// same bundle staged for two entries never meet in one world.
std::unique_ptr<juce::AudioPluginFormat> juce_format(PluginFormat format) {
    if (format == PluginFormat::Lv2) return std::make_unique<juce::LV2PluginFormatHeadless>();
    return std::make_unique<juce::VST3PluginFormatHeadless>();
}
// Whether a JUCE-described plug-in is an instrument. JUCE's LV2 host asks for lv2:GeneratorPlugin up the plug-in's
// class tree, which it cannot walk without lv2core's own description (every LV2 comes back as an effect, of category
// "Plugin"), so for LV2 one with audio out and no audio in counts as an instrument.
bool described_instrument(const juce::PluginDescription& d) {
    if (d.isInstrument) return true;
    return d.pluginFormatName == "LV2" && d.numInputChannels == 0 && d.numOutputChannels > 0;
}

// The plug-ins a staged bundle holds, by a host made for it on the message thread. An LV2 one makes its plug-ins
// only from the world that read their bundle, so the same host makes the one picked (then is freed there too).
std::unique_ptr<juce::AudioPluginFormat> juce_types(PluginFormat format, const std::string& path,
                                                   juce::OwnedArray<juce::PluginDescription>& types) {
    std::unique_ptr<juce::AudioPluginFormat> host;
    message_thread().start();
    message_thread().run([&] {
        host = juce_format(format);
        host->findAllTypesForFile(types, juce::String(path));
    });
    return host;
}
void free_juce_host(std::unique_ptr<juce::AudioPluginFormat>& host) { message_thread().run([&] { host.reset(); }); }

bool hidden(const juce::AudioProcessorParameter& p) {
    auto name = p.getName(64);
    return !p.isAutomatable() || name.startsWith("MIDI Ch.") || name.startsWith("MIDI CC");
}

// Where a plug-in's own page file is (docs/PLUGIN_PAGES.md): in its VST3 bundle's Resources, its LV2 bundle or MPC
// plug-in folder, else beside its .clap or .so as <name>.sample-pages.json. `base`: "sample-pages" (the plug-in
// SDK's name) or "melodee-pages" (Melodee's earlier one).
fs::path package_page_file(const PluginFile& file, const std::string& base) {
    fs::path at(file.path);
    std::error_code e;
    if (file.format == PluginFormat::Vst3) return at / "Contents" / "Resources" / (base + ".json");
    if (fs::is_directory(at, e)) return at / (base + ".json");
    return at.parent_path() / (at.stem().string() + "." + base + ".json");
}

std::string text_of(const fs::path& file, size_t most) {
    std::error_code e;
    if (!fs::is_regular_file(file, e) || fs::file_size(file, e) > most) return {};
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

// Who a plug-in is, as page files and companion screens name it (plugin/page_file.h).
PluginIdentity identity_of(juce::AudioPluginInstance& instance, ClapInstance* clap, const PluginFile& file) {
    juce::PluginDescription description;
    instance.fillInPluginDescription(description);
    PluginIdentity who;
    who.name = description.name.toStdString();
    who.vendor = description.manufacturerName.toStdString();
    if (clap) who.clap = clap->clapId();
    if (file.format == PluginFormat::Vst2 || file.format == PluginFormat::Vst2Arm32) who.vst2 = description.uniqueId;
    if (file.format == PluginFormat::Lv2) who.lv2 = description.fileOrIdentifier.toStdString();
    return who;
}

// The pages of the first page file for this plug-in (plugin/page_file.h): the card's Melodee/Plugin Pages folder, its
// own package, Melodee's library (plugin/page_library.h). Empty: none. Its skin, where it has one, into `skin`
// (plugin/plugin_skin.h; images from the file's folder, so none from the library). `problems` gets, by file, what
// kept a file out or what it names that the plug-in lacks (the library's files say nothing). Rack's thread.
std::vector<PluginPage> file_pages(juce::AudioPluginInstance& instance, ClapInstance* clap, const PluginFile& file,
                                   const std::string& card_top, const std::vector<int>& shown,
                                   std::map<std::string, std::vector<std::string>>& problems,
                                   std::shared_ptr<const PluginSkin>& skin) {
    skin = nullptr;
    const PluginIdentity who = identity_of(instance, clap, file);
    std::vector<std::string> names, ids;
    for (auto* p : instance.getParameters()) {
        names.push_back(p->getName(64).trim().toStdString());
        auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*>(p);
        ids.push_back(hosted ? hosted->getParameterID().toStdString() : std::to_string(p->getParameterIndex()));
    }
    auto use = [&](const std::string& text, const std::string& source, bool tell, const fs::path& folder) -> std::vector<PluginPage> {
        PageFile page_file;
        std::string why;
        if (!read_page_file(text, page_file, why)) { if (tell) problems[source] = {why}; return {}; }
        if (!page_file_matches(page_file, who)) { if (tell) problems.erase(source); return {}; }
        std::vector<std::string> missing;
        auto pages = resolve_page_file(page_file, shown, names, ids, missing);
        if (!pages.empty()) skin = load_skin(page_file.skin, folder, shown, names, ids, missing);
        if (tell) { if (missing.empty()) problems.erase(source); else problems[source] = missing; }
        return pages;
    };
    if (!card_top.empty()) {
        std::error_code e;
        std::vector<fs::path> found;
        for (fs::directory_iterator it(fs::path(card_top) / "Melodee" / "Plugin Pages", e), end; !e && it != end; it.increment(e))
            if (it->path().extension() == ".json" && it->path().filename().string().rfind("._", 0) != 0) found.push_back(it->path());
        std::sort(found.begin(), found.end());
        for (const auto& path : found)
            if (auto pages = use(text_of(path, 64 << 10), path.filename().string(), true, path.parent_path()); !pages.empty()) return pages;
    }
    for (const char* base : {"sample-pages", "melodee-pages"})
        if (auto own = package_page_file(file, base); !text_of(own, 64 << 10).empty())
            if (auto pages = use(text_of(own, 64 << 10), own.string(), true, own.parent_path()); !pages.empty()) return pages;
    for (const char* json : page_library)
        if (auto pages = use(json, "", false, {}); !pages.empty()) return pages;
    return {};
}

// A plug-in's pages (plugin/plugin_pages.h, docs/PLUGIN_PAGES_PLAN.md): a page file's (`from_file`), else its own
// pages (CLAP remote-controls, else an Open MPC skin's Q-Link pages); then its parameter groups (VST3 units, LV2 port
// groups, CLAP modules) for the parameters those leave out (pages_with_groups()); with none, its list on one page.
// Rack's thread: a CLAP plug-in is asked for its pages now.
std::vector<PluginPage> plugin_pages(juce::AudioPluginInstance& instance, ClapInstance* clap, PluginFormat format,
                                     const std::string& folder, const std::vector<int>& shown,
                                     const std::vector<PluginPage>& from_file) {
    std::vector<PluginPage> own = from_file;
    if (own.empty() && clap)
        for (auto& r : clap->remotePages()) own.push_back({r.name.empty() ? r.section : r.name, std::move(r.params)});
    if (own.empty() && (format == PluginFormat::Vst2 || format == PluginFormat::Vst2Arm32)) own = qlink_pages(folder);
    keep_only(own, shown);
    std::vector<std::string> groups(shown.size());
    if (clap) {
        for (size_t i = 0; i < shown.size(); ++i) groups[i] = clap->module(shown[i]);
    } else {
        std::vector<std::pair<int, std::string>> found; // parameter index, its group's path
        std::function<void(const juce::AudioProcessorParameterGroup&, const std::string&)> walk =
            [&](const juce::AudioProcessorParameterGroup& group, const std::string& path) {
                for (const auto* node : group) {
                    if (auto* p = node->getParameter()) found.push_back({p->getParameterIndex(), path});
                    else if (auto* g = node->getGroup()) {
                        std::string name = g->getName().trim().toStdString();
                        walk(*g, name.empty() ? path : path.empty() ? name : path + "/" + name);
                    }
                }
            };
        walk(instance.getParameterTree(), "");
        for (size_t i = 0; i < shown.size(); ++i)
            for (const auto& [index, path] : found)
                if (index == shown[i]) { groups[i] = path; break; }
    }
    return pages_with_groups(std::move(own), shown, groups);
}

// The pages laid out in rows of three, with each page's picture found from the parameters' names (plugin_pages.h).
PluginLayout layout_of(juce::AudioPluginInstance& instance, const std::vector<PluginPage>& pages) {
    auto layout = lay_out(pages);
    std::vector<std::string> names;
    for (auto* p : instance.getParameters()) names.push_back(p->getName(64).trim().toStdString());
    find_pictures(layout, names);
    return layout;
}

// The programs PRESETS lists: those with a name. Plug-ins that keep a fixed
// number of slots name the unused ones "(empty)" (TONE3000), or leave them blank.
// An MPC plug-in folder's own presets (Presets/, its .xpl files: plugin/xpl_preset.h) as PRESETS rows, numbered
// from xpl_first, so never one of the plug-in's own program numbers.
constexpr int xpl_first = 1 << 20;
constexpr size_t xpl_most = 8u << 20; // the largest .xpl read
bool has_mpc_presets(const PluginFile& file) {
    std::error_code e;
    return (file.format == PluginFormat::Vst2 || file.format == PluginFormat::Vst2Arm32)
           && fs::is_directory(fs::path(file.path) / "Presets", e);
}
// Its .xpl files (folders below Presets/ kept as preset folders, in name order) after the plug-in's own programs
// `own`: at the top when it lists none of its own, else in a Presets folder. One made for another plug-in (`id`, its
// unique id; 0 not known: any) is left out, and so is one named as a program it lists already (same_preset_name()).
// `files`: each row's file, in the same order.
std::vector<PluginProgram> mpc_presets(const std::string& folder, const PluginProgramList& own, int32_t id,
                                       std::vector<std::string>& files) {
    fs::path root = fs::path(folder) / "Presets";
    std::vector<fs::path> found;
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(root, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        std::error_code f;
        auto name = it->path().filename().string();
        bool dir = it->is_directory(f);
        if (name.empty() || name[0] == '.') { if (dir) it.disable_recursion_pending(); continue; }
        auto ext = it->path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (!dir && ext == ".xpl") found.push_back(it->path().lexically_relative(root));
        if (found.size() >= 4096) break;
    }
    std::sort(found.begin(), found.end(), [](const fs::path& a, const fs::path& b) {
        return juce::String(a.generic_string()).compareNatural(juce::String(b.generic_string())) < 0;
    });
    std::vector<PluginProgram> out;
    for (const auto& rel : found) {
        auto preset = xpl_preset_in(text_of(root / rel, xpl_most), false);
        if (id != 0 && !preset.for_plugin(id)) continue;
        std::string name = preset.name.empty() ? rel.stem().string() : preset.name;
        if (std::any_of(own.begin(), own.end(), [&](const PluginProgram& p) { return same_preset_name(p.name, name); })) continue;
        std::string where = own.empty() ? "" : "Presets", below = rel.parent_path().generic_string();
        if (!below.empty()) where = where.empty() ? below : where + "/" + below;
        out.push_back({xpl_first + int(files.size()), name, where});
        files.push_back((root / rel).string());
    }
    return out;
}

PluginProgramList named_programs(juce::AudioPluginInstance& instance) {
    std::vector<PluginProgram> out;
    for (int i = 0; i < instance.getNumPrograms(); ++i) {
        auto name = instance.getProgramName(i).trim();
        if (name.isEmpty() || name.equalsIgnoreCase("(empty)")) continue;
        out.push_back({i, name.toStdString(), {}});
    }
    return PluginProgramList(std::move(out));
}

// Where Melodee keeps what a CLAP plug-in's preset files said (plugin/clap_instance.h), in the plug-ins' home on the
// card: read again only where a file changed. None without a card.
juce::File clap_preset_cache(const std::string& home, const std::string& id) {
    if (home.empty()) return {};
    std::string name = id;
    for (auto& c : name) if (!std::isalnum((unsigned char) c) && c != '.' && c != '-' && c != '_') c = '_';
    return juce::File(juce::String((fs::path(home) / ".cache" / "melodee" / ("clap-presets-" + name + ".txt")).string()));
}

// Where plug-ins keep presets and settings: Melodee/Plugin Data on the card,
// as their home folder. They lay it out as on a Linux computer: most under
// .config (TONE3000: .config/TONE3000/Presets), which a Mac's Finder hides.
fs::path plugin_home(const std::string& card_top) {
    if (const char* own = std::getenv("MELODEE_PLUGIN_HOME")) return own;
    if (card_top.empty()) return {};
    return fs::path(card_top) / "Melodee" / "Plugin Data";
}

// Whether `inside` is `folder` or in it, part by part (so /media/card2 is not in /media/card).
bool under(const fs::path& folder, const fs::path& inside) {
    if (folder.empty()) return false;
    auto rel = inside.lexically_normal().lexically_relative(folder.lexically_normal());
    return !rel.empty() && *rel.begin() != "..";
}

// A device's own plug-in folders (plugin/plugin_kinds.h) that are there, {path, name as listed}: with `in` empty those
// at the top of the Plugins folder (one with a catalog on this device even before it is made: its Get more row), else
// the rows that one of them (as it was given) shows.
std::vector<std::pair<std::string, std::string>> device_folders(const std::string& in = {}) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& kind : plugin_kinds()) {
        if (!kind.folders) continue;
        for (auto& folder : kind.folders(in)) {
            std::error_code e;
            if (fs::is_directory(folder.first, e) || (in.empty() && kind_has_more(kind))) out.push_back(std::move(folder));
        }
    }
    return out;
}
// Whether a device's folder at the top of Plugins (as its kind gave it) ends with its catalog's Get more row.
bool has_more(const std::string& top) {
    for (const auto& kind : plugin_kinds())
        if (kind.folders && kind_has_more(kind))
            for (const auto& folder : kind.folders({}))
                if (folder.first == top) return true;
    return false;
}
// That row (PluginFile::more): `why` without a card.
PluginFile more_row(const std::string& top, const char* why = "") {
    PluginFile f;
    f.path = top; f.name = "Get more"; f.folder = true; f.more = true; f.why = why;
    return f;
}
// Ellic Studio's list's (PluginFile::store), ending the Plugins folder `plugins`.
PluginFile store_row(const std::string& plugins, const char* why = "") {
    PluginFile f = more_row(plugins, why);
    f.store = true;
    return f;
}

} // namespace

// Melodee's transport as a plug-in hears it (plugin/host_time.h): set before each of its processBlocks.
class PluginClock final : public juce::AudioPlayHead {
public:
    juce::Optional<PositionInfo> getPosition() const override { return position; }
    PositionInfo position;
};

// What the audio thread runs (PluginRunner): the plug-in, its buffers made up
// front, and MIDI gathered between renders. Made on the rack's thread. A
// plug-in at a rate of its own (an Open MPC one at 44.1 kHz) is heard at the
// device's through a PluginRateBridge.
class PluginHandle final : public PluginRunner {
public:
    // `for_notes`: for a MIDI FX slot, so at the device's rate.
    PluginHandle(std::unique_ptr<juce::AudioPluginInstance> plugin, bool is_instrument, double rate, double plugin_rate, bool for_notes)
        : instance(std::move(plugin)), instrument(is_instrument), note_fx(for_notes), sample_rate(rate), plugin_rate(plugin_rate > 0 ? plugin_rate : rate) {
        channels = std::max({2, instance->getTotalNumInputChannels(), instance->getTotalNumOutputChannels()});
        memory.assign(size_t(channels) * EngineHost::block, 0.0f);
        // Its inputs as JUCE lays them out: the main bus's channels, then an effect's sidechain's (the rack left its
        // second input bus on), which hears what keys its slot (set_key()).
        main_ins = instance->getBusCount(true) > 0 && instance->getBus(true, 0)->isEnabled() ? instance->getChannelCountOfBus(true, 0) : 0;
        if (!is_instrument && !for_notes && instance->getBusCount(true) > 1 && instance->getBus(true, 1)->isEnabled())
            side_ins = std::min(instance->getChannelCountOfBus(true, 1), channels - main_ins);
        bridge.reset(unsigned(std::lround(plugin_rate)), unsigned(std::lround(rate)), is_instrument);
        bridge.set_side(side_ins > 0);
        // Room for all render_notes() hands over, so nothing allocates, nor what it sends (NoteOutput::room): a message
        // takes 9 bytes in it.
        midi_in.ensureSize(16384);
        auto* bypass = instance->getBypassParameter(); // the slot's own Bypass does that job
        for (auto& p : instance->getParameters()) if (!hidden(*p) && p != bypass) shown.push_back(p->getParameterIndex());
        instance->setPlayHead(&clock);
        idle.reset(is_instrument, this->plugin_rate,
                   IdleGate::effect_tail(instance->getPluginDescription().pluginFormatName.toStdString(), instance->getTailLengthSeconds()));
        clap = dynamic_cast<ClapInstance*>(instance.get());
        screen_source = waker = dynamic_cast<ScreenSource*>(instance.get());
        has_screen = screen_source && screen_source->hasScreen();
        // Design: MIDI FX, Formats. VST3 and LV2 are not tested and a 32-bit VST2's notes stay in its bridge: asked of
        // the instance (CLAP, VST2, a Schwung MIDI effect say yes).
        const auto* sender = dynamic_cast<const NoteSender*>(instance.get());
        sends_notes = note_fx && sender && sender->sendsNotes();
    }
    // A companion screen in place of a screen of its own (rack's thread, before it is offered).
    void use_companion(std::unique_ptr<CompanionScreen> screen) {
        companion = std::move(screen);
        screen_source = companion.get();
        has_screen = true;
    }
    ~PluginHandle() override {
        if (!instance) return;
        instance->releaseResources();
        instance->setPlayHead(nullptr); // the clock goes before it
    }

    void midi(uint8_t status, uint8_t data1, uint8_t data2) override {
        if (pending_count < pending.size()) pending[pending_count++] = {status, data1, data2};
        idle.midi(status, data1, data2);
    }
    void silence() override {
        for (uint8_t ch = 0; ch < 16; ++ch) {
            midi(uint8_t(0xb0 | ch), 120, 0); // all sound off
            midi(uint8_t(0xb0 | ch), 123, 0); // all notes off
        }
    }
    // Roadmap P4: what the plug-in reports (at its own rate, so scaled to the device's) and the rate bridge's.
    // In a MIDI FX slot that the notes go past (render_notes() gives -1) it holds nothing back.
    unsigned latency() const override {
        if (note_fx && !(sends_notes && runs())) return 0;
        int own = std::max(instance->getLatencySamples(), 0);
        return unsigned(std::lround(own * (sample_rate / plugin_rate))) + bridge.latency();
    }
    // Not on the audio thread: blocks of silence through it before it is offered (PluginRack::load), so its code and
    // buffers are paged in, and whatever it does on its first calls is done, here rather than in the audio thread's
    // first blocks with it.
    // It hears the transport stopped at the top meanwhile: the engine host's clock belongs to the audio thread.
    void warm_up(unsigned blocks = 8) {
        std::array<float, EngineHost::block> l {}, r {};
        warming = true;
        for (unsigned b = 0; b < blocks; ++b) {
            l.fill(0.0f);
            r.fill(0.0f);
            if (note_fx) render_notes(nullptr, 0, nullptr, 0, EngineHost::block);
            else render(l.data(), r.data(), EngineHost::block);
        }
        warming = false;
        load.store(0.0f, std::memory_order_relaxed); // what it costs to play counts from here
    }
    void set_key(const float* left, const float* right) override { key_l = left; key_r = right; }
    bool has_side() const { return side_ins > 0; }
    void render(float* left, float* right, unsigned frames) override {
        frames = std::min(frames, EngineHost::block);
        if (!frames) return;
        follow_clock(frames);
        if (held_out(frames)) return;
        const bool stopping = stopped.load(std::memory_order_acquire) == Stopped::Asked;
        // Asleep (plugin/idle_gate.h): not run at all. An effect's input is as quiet as its output; it gives silence.
        // MIDI for it wakes it, and so does a plug-in's own request to be run (CLAP's request_process, a screen input
        // its audio side takes) or a value waiting for it (a pot turned): else neither reaches it until a note does.
        double tail_seconds;
        if (!instrument && clap && clap->takeTailChange(tail_seconds)) idle.set_tail(plugin_rate, tail_seconds);
        const bool waiting = pending_count > 0 || (waker && waker->wantsProcess()) || poked.exchange(false, std::memory_order_acq_rel);
        bool sleeping = !warming && idle.asleep(waiting, now.playing, instrument ? nullptr : left, instrument ? nullptr : right, frames);
        asleep.store(sleeping, std::memory_order_relaxed);
        if (sleeping) {
            if (!instrument) { std::fill(left, left + frames, 0.0f); std::fill(right, right + frames, 0.0f); }
            if (watched.load(std::memory_order_relaxed)) {
                static const std::array<float, EngineHost::block> quiet {};
                measure(quiet.data(), quiet.data(), frames, true);
                measure(quiet.data(), quiet.data(), frames, false);
            }
            load.store(load.load(std::memory_order_relaxed) * 0.95f, std::memory_order_relaxed);
            if (stopping) let_go();
            return;
        }
        count_load(frames, [&] {
            if (bridge.converting())
                bridge.render(left, right, frames, [&](float* l, float* r, unsigned n) { run(l, r, n, false, bridge.key_left(), bridge.key_right()); },
                              key_l, key_r);
            else run(left, right, frames, instrument, key_l, key_r);
        });
        if (!stopping) return;
        for (unsigned f = 0; f < frames; ++f) {
            const float fade = 1.0f - float(f + 1) / float(frames);
            left[f] *= fade; right[f] *= fade;
        }
        let_go();
    }
    // Stop with the transport stopped (PluginRack::stop_tails()): an effect's tail ends now, whatever it reports. Its
    // next block fades out; then what it held is cleared, or it would come back with the next sound, and it sleeps. A
    // CLAP plug-in is cleared by its own next block. The others may allocate as they clear: the rack's thread does that
    // (clear_stopped()), and render() leaves them alone from Clearing to Cleared.
    void stop_tail() {
        auto none = Stopped::None;
        if (!instrument && !note_fx) stopped.compare_exchange_strong(none, Stopped::Asked, std::memory_order_acq_rel);
    }
    bool to_clear() const { return stopped.load(std::memory_order_acquire) == Stopped::Clearing; }
    void clear() { // the rack's thread, or JUCE's message thread for it
        if (format == PluginFormat::Lv2) instance->prepareToPlay(plugin_rate, int(EngineHost::block)); // JUCE's LV2 host has no reset(): made again with its state
        else instance->reset();
        stopped.store(Stopped::Cleared, std::memory_order_release);
    }
    // Whether its last processBlock() ran it: a CLAP plug-in may refuse to start. Audio thread.
    bool runs() const { return !clap || clap->ran(); }
    // In a MIDI FX slot, in place of render(): silence in, its audio out left alone, and it runs every block, as it may
    // play a note of its own with nothing to show for it yet (no IdleGate). What midi() and silence() queued goes first.
    int render_notes(const RunnerNote* in, unsigned count, RunnerNote* out, unsigned room, unsigned frames) override {
        if (!sends_notes) { // the notes go past it
            if (note_fx) pending_count = 0;
            return -1;
        }
        frames = std::min(frames, EngineHost::block);
        if (!frames) return 0;
        follow_clock(frames);
        asleep.store(false, std::memory_order_relaxed);
        unsigned made = 0;
        count_load(frames, [&] {
            std::array<float*, 64> pointers {};
            for (int c = 0; c < channels && c < 64; ++c) pointers[size_t(c)] = memory.data() + size_t(c) * EngineHost::block;
            juce::AudioBuffer<float> buffer(pointers.data(), std::min(channels, 64), int(frames));
            buffer.clear();
            gather_midi();
            for (unsigned n = 0; n < count; ++n) {
                const uint8_t bytes[3] {in[n].status, in[n].data1, in[n].data2};
                midi_in.addEvent(bytes, 3, std::min<int>(in[n].at, int(frames) - 1)); // a channel's pressure: its 2 bytes
            }
            stamp_clock(frames);
            instance->processBlock(buffer, midi_in);
            for (const auto sent : midi_in) // in time order (ClapInstance, Vst2Instance)
                if (made < room && sent.numBytes == 3) out[made++] = {uint16_t(sent.samplePosition), sent.data[0], sent.data[1], sent.data[2]};
        });
        return runs() ? int(made) : -1;
    }
    // One processBlock of `frames`: an effect's input in left/right, its sidechain's in kl/kr (null: silence); the output
    // added there (`add`) or in their place.
    void run(float* left, float* right, unsigned frames, bool add, const float* kl = nullptr, const float* kr = nullptr) {
        int ins = main_ins, outs = instance->getTotalNumOutputChannels();
        std::array<float*, 64> pointers {};
        for (int c = 0; c < channels && c < 64; ++c) pointers[size_t(c)] = memory.data() + size_t(c) * EngineHost::block;
        juce::AudioBuffer<float> buffer(pointers.data(), std::min(channels, 64), int(frames));
        buffer.clear();
        if (!instrument) {
            if (ins == 1) for (unsigned f = 0; f < frames; ++f) pointers[0][f] = 0.5f * (left[f] + right[f]);
            else if (ins >= 2) { std::copy(left, left + frames, pointers[0]); std::copy(right, right + frames, pointers[1]); }
            if (side_ins && kl && kr && main_ins + side_ins <= 64) {
                float* sl = pointers[size_t(main_ins)];
                if (side_ins == 1) for (unsigned f = 0; f < frames; ++f) sl[f] = 0.5f * (kl[f] + kr[f]);
                else { std::copy(kl, kl + frames, sl); std::copy(kr, kr + frames, pointers[size_t(main_ins) + 1]); }
            }
        }
        const bool watching = watched.load(std::memory_order_relaxed) && !warming;
        if (watching && !instrument) measure(left, right, frames, true);
        gather_midi();
        stamp_clock(frames);
        instance->processBlock(buffer, midi_in);
        if (outs <= 0) {
            if (!add) { std::fill(left, left + frames, 0.0f); std::fill(right, right + frames, 0.0f); }
            return;
        }
        const float* l = pointers[0];
        const float* r = outs >= 2 ? pointers[1] : pointers[0];
        if (watching) measure(l, r, frames, false);
        auto safe = [](float x) { return std::isfinite(x) ? std::clamp(x, -8.0f, 8.0f) : 0.0f; };
        float peak = 0; // taken while passing the samples by: avoids walking the output buffer a second time
        if (add && unheard.load(std::memory_order_relaxed)) { // bypassed: it plays on, unheard, so nothing jumps when it is back
            for (unsigned f = 0; f < frames; ++f) peak = std::max({peak, std::fabs(safe(l[f])), std::fabs(safe(r[f]))});
        } else if (add) {
            for (unsigned f = 0; f < frames; ++f) {
                const float sl = safe(l[f]), sr = safe(r[f]);
                peak = std::max({peak, std::fabs(sl), std::fabs(sr)});
                left[f] += sl; right[f] += sr;
            }
        } else {
            for (unsigned f = 0; f < frames; ++f) {
                const float sl = safe(l[f]), sr = safe(r[f]);
                peak = std::max({peak, std::fabs(sl), std::fabs(sr)});
                left[f] = sl; right[f] = sr;
            }
        }
        idle.heardPeak(peak, frames);
    }

    enum class Stopped : uint8_t { None, Asked, Clearing, Cleared };
    std::atomic<Stopped> stopped {Stopped::None};
    unsigned flushed = 0; // blocks since it was let go
    void let_go() {
        flushed = 0;
        if (clap) { clap->reset(); idle.rest(); }
        stopped.store(clap ? Stopped::None : Stopped::Clearing, std::memory_order_release);
    }
    // While the rack's thread clears it, what comes in goes past it; the rate converter is emptied of its last sound.
    bool held_out(unsigned frames) {
        const auto now_at = stopped.load(std::memory_order_acquire);
        if (now_at != Stopped::Clearing && now_at != Stopped::Cleared) return false;
        if (now_at == Stopped::Cleared && flushed >= 4) {
            idle.rest();
            stopped.store(Stopped::None, std::memory_order_release);
            return false;
        }
        ++flushed;
        if (bridge.converting()) {
            std::array<float, EngineHost::block> l {}, r {};
            bridge.render(l.data(), r.data(), frames, [](float* a, float* b, unsigned n) { std::fill(a, a + n, 0.0f); std::fill(b, b + n, 0.0f); });
        }
        asleep.store(true, std::memory_order_relaxed);
        return true;
    }

    std::unique_ptr<juce::AudioPluginInstance> instance;
    int main_ins = 0, side_ins = 0;       // its main input bus's channels; its sidechain's, 0 none (an effect's alone)
    const float* key_l = nullptr;         // set_key(): what keys it this block, null none
    const float* key_r = nullptr;
    // Its companion screen (plugin/companion_screen.h), null none: after `instance`, so it goes first.
    std::unique_ptr<CompanionScreen> companion;
    ClapInstance* clap = nullptr;        // the instance, when it is a CLAP plug-in
    // The screen the screen thread draws: the instance's own (CLAP, VST2 that draw one), else its companion; and the
    // instance as the audio thread asks whether it wants its next block run.
    ScreenSource* screen_source = nullptr;
    ScreenSource* waker = nullptr;
    std::atomic<bool> poked {false};     // a companion's edit: its next block runs although it sleeps
    uint32_t generation = 0;             // its entry's when it was loaded
    const bool instrument;
    const bool note_fx;                  // opened for a MIDI FX slot
    bool sends_notes = false;            // and this host takes the notes its format sends
    const double sample_rate;
    const double plugin_rate;            // what the plug-in itself runs at (an Open MPC one: 44.1 kHz)
    std::vector<int> shown;              // parameter indices any page may show: not hidden, not the bypass
    PluginLayout layout;                 // its pages in rows of three (plugin/plugin_pages.h), under the rack's lock
    std::string folder;                  // where it was picked from (an Open MPC folder holds its skin)
    std::vector<PluginPage> file_pages;  // a page file's pages (plugin/page_file.h), kept for a CLAP page change
    std::shared_ptr<const PluginSkin> skin; // its skin (plugin/plugin_skin.h), null none
    // Its own screen (plugin/plugin_screen.h): whether it offers one; once it has drawn (under the rack's lock), and
    // the parameters it puts on K1-K3 (indices in getParameters(), -1 none).
    bool has_screen = false;
    bool screen_drawn = false;
    std::array<int, 3> screen_controls {-1, -1, -1};
    bool qlinks = false;
    std::atomic<bool> transport {true};  // TRANSPORT: it hears Play and Stop (off: always stopped), set by the rack
    std::atomic<bool> unheard {false};   // an instrument bypassed (set_unheard()): it plays its notes, none heard
    std::atomic<float> load {0};         // share of a block's time
    std::atomic<bool> asleep {false};    // its last render skipped (plugin/idle_gate.h)
    unsigned load_tick = 0;              // renders run, for 1-in-16 load sampling (audio thread)
    // Its sound as the page in view shows it (plugin_panel.h `scope`): written by the audio thread only while
    // `watched` (the panel's plug-in), a block's lowest and highest sample per entry, and peak levels in and out.
    std::atomic<bool> watched {false};
    std::array<std::atomic<uint32_t>, 64> scope {};
    std::atomic<uint32_t> scope_head {0};
    std::atomic<float> level_in {0}, level_out {0};
    void measure(const float* l, const float* r, unsigned frames, bool input) {
        float peak = 0, lo[2] {0, 0}, hi[2] {0, 0};
        for (unsigned f = 0; f < frames; ++f) {
            float a = std::isfinite(l[f]) ? l[f] : 0.0f, b = std::isfinite(r[f]) ? r[f] : 0.0f;
            lo[0] = std::min(lo[0], a); hi[0] = std::max(hi[0], a);
            lo[1] = std::min(lo[1], b); hi[1] = std::max(hi[1], b);
        }
        peak = std::max({-lo[0], hi[0], -lo[1], hi[1]});
        auto& level = input ? level_in : level_out;
        level.store(std::max(peak, level.load(std::memory_order_relaxed) * 0.9f), std::memory_order_relaxed);
        if (input) return;
        auto byte = [](float v) { return uint32_t(uint8_t(int8_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 127)))); };
        uint32_t packed = byte(lo[0]) | byte(hi[0]) << 8 | byte(lo[1]) << 16 | byte(hi[1]) << 24;
        uint32_t at = scope_head.load(std::memory_order_relaxed);
        scope[at % scope.size()].store(packed, std::memory_order_relaxed);
        scope_head.store(at + 1, std::memory_order_release);
    }
    std::string stage;                   // the RAM copy it runs from, removed with it
    PluginFormat format = PluginFormat::Vst3;
    PluginProgramList programs;          // its named programs, as it listed them on opening (a CLAP one's: once found)
    int program = -1;                    // the one picked last here (under the rack's lock)
    bool switching = false;              // a pick queued for the rack's thread (under the rack's lock)
    bool finding = false;                // a CLAP plug-in's presets still being looked for (under the rack's lock)
    std::vector<std::string> preset_files; // an MPC plug-in's .xpl presets, program xpl_first on (under the rack's lock)

private:
    // Into midi_in: what midi() and silence() sent since the last block, at its first frame.
    void gather_midi() {
        midi_in.clear();
        for (unsigned n = 0; n < pending_count; ++n) {
            const auto& m = pending[n];
            uint8_t bytes[3] {m.status, m.data1, m.data2};
            int size = (m.status & 0xf0) == 0xc0 || (m.status & 0xf0) == 0xd0 ? 2 : 3;
            midi_in.addEvent(bytes, size, 0);
        }
        pending_count = 0;
    }
    // Runs a block of `frames` and counts its time into `load`: 1 block in 16, instead of taking two clock reads per
    // plug-in on every block.
    template <class Block> void count_load(unsigned frames, Block&& block) {
        const bool sample_load = (++load_tick & 15) == 0;
        std::chrono::steady_clock::time_point t0;
        if (sample_load) t0 = std::chrono::steady_clock::now();
        block();
        if (!sample_load) return;
        double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        float share = float(took / (frames / sample_rate));
        load.store(load.load(std::memory_order_relaxed) * 0.8f + share * 0.2f, std::memory_order_relaxed);
    }
    // The engine host's clock at its block's start (engine/effects.h, EffectClock), counted on by the device frames
    // this plug-in has played of the block already: an instrument is played in parts, between the block's steps.
    void follow_clock(unsigned frames) {
        if (warming) { now = EffectClock {}; quarters = 0; per_frame = 0; return; }
        now = *effect_clock_now;
        if (!transport.load(std::memory_order_relaxed)) now.playing = false; // TRANSPORT off: the place, never Play
        if (now.block != block_seen) { block_seen = now.block; into_block = 0; }
        double quarter = std::max(now.quarter, 1.0);
        quarters = now.playing ? now.song + into_block / quarter : now.song;
        per_frame = now.playing ? sample_rate / plugin_rate / quarter : 0.0; // quarter notes a frame at its rate
        into_block += frames;
    }
    // Where this processBlock of `frames` (at the plug-in's rate) starts; the next one starts after it.
    void stamp_clock(unsigned frames) {
        using Head = juce::AudioPlayHead;
        const bool looping = now.playing && now.loop_to > now.loop_from;
        // An instrument's part of a block after the loop's end: round to its top, as the next block's place will be.
        if (looping && quarters >= now.loop_to - 1e-9) quarters -= now.loop_to - now.loop_from;
        double bar = 4.0 * now.sig_beats / now.sig_unit, bpm = now.bpm > 0 ? now.bpm : 120.0;
        double bars = std::floor(quarters / bar + 1e-9), seconds = quarters * 60.0 / bpm;
        Head::PositionInfo p;
        p.setIsPlaying(now.playing);
        p.setIsRecording(false);
        p.setIsLooping(looping);
        if (looping) p.setLoopPoints(Head::LoopPoints {now.loop_from, now.loop_to});
        p.setBpm(bpm);
        p.setTimeSignature(Head::TimeSignature {int(now.sig_beats), int(now.sig_unit)});
        p.setPpqPosition(quarters);
        p.setPpqPositionOfLastBarStart(bars * bar);
        p.setBarCount(int64_t(bars));
        p.setTimeInSeconds(seconds);
        p.setTimeInSamples(int64_t(std::llround(seconds * plugin_rate)));
        clock.position = p;
        quarters += frames * per_frame;
    }

    struct Midi { uint8_t status = 0, data1 = 0, data2 = 0; };
    PluginClock clock;
    EffectClock now;           // the engine host's clock as this render found it
    uint64_t block_seen = ~uint64_t(0);
    double into_block = 0;     // device frames of that block played already
    double quarters = 0;       // where the next processBlock starts, quarter notes from the song's top
    double per_frame = 0;      // and how far a frame at the plug-in's rate moves it
    bool warming = false;
    PluginRateBridge bridge;
    IdleGate idle;             // when it may sleep
    std::array<Midi, 512> pending {};
    unsigned pending_count = 0;
    int channels = 2;
    std::vector<float> memory;
    juce::MidiBuffer midi_in;
};

PluginRack::PluginRack(EngineHost& engine, std::string stage)
    : host(engine), stage_tag(std::move(stage)), companions(std::make_unique<CompanionHost>()) {
    racks.fetch_add(1);
    thread = std::thread([this] { run(); });
}

PluginRack::~PluginRack() {
    {
        std::lock_guard<std::mutex> held(screen_lock);
        screen_stop = true;
    }
    screen_wake.notify_all();
    if (screen_thread.joinable()) screen_thread.join(); // before the plug-ins it draws go
    {
        std::lock_guard<std::mutex> held(lock);
        stopping = true;
    }
    wake.notify_all();
    if (thread.joinable()) thread.join();
    // The audio has stopped: whatever the host held is ours to free.
    std::vector<std::unique_ptr<PluginHandle>> all;
    {
        std::lock_guard<std::mutex> held(lock);
        all.swap(handles);
    }
    for (auto& h : all) {
        std::string stage = h->stage;
        if (juce_hosted(h->format)) message_thread().run([&] { h.reset(); });
        else h.reset();
        std::error_code e;
        if (!stage.empty()) fs::remove_all(stage, e);
    }
    if (racks.fetch_sub(1) == 1) message_thread().stop();
    give_back_memory();
}

void PluginRack::push(Job job) {
    {
        std::lock_guard<std::mutex> held(lock);
        jobs.push_back(std::move(job));
    }
    wake.notify_one();
}

bool PluginRack::referenced(const Project& project, unsigned entry) const { return plugin_used_by(project, entry); }

bool PluginRack::asleep(unsigned entry) const {
    std::lock_guard<std::mutex> held(lock);
    return entry < max_plugins && entries[entry].asleep;
}

bool PluginRack::idle(unsigned entry) const {
    std::lock_guard<std::mutex> held(lock);
    return entry < max_plugins && entries[entry].live && entries[entry].live->asleep.load(std::memory_order_relaxed);
}

void PluginRack::sync(const Project& project, uint32_t asleep, uint32_t senders) {
    double rate = dsp::sample_rate();
    const auto state_by = std::chrono::steady_clock::now() + state_wait; // a rate change reads them all: by one time
    std::vector<Job> wanted;
    std::vector<unsigned> rerated;
    bool moved = false;
    {
        std::lock_guard<std::mutex> held(lock);
        for (unsigned e = 0; e < max_plugins; ++e) {
            auto& entry = entries[e];
            entry.transport = project.plugins[e].transport;
            if (entry.live) entry.live->transport.store(entry.transport, std::memory_order_relaxed);
            entry.preset = project.plugins[e].preset;
            if (entry.live && entry.live->program < 0) entry.live->program = program_keyed(entry.live->programs, entry.preset);
            std::string want = project.plugins[e].used() && referenced(project, e) ? project.plugins[e].path : "";
            int32_t id = want.empty() ? 0 : project.plugins[e].id;
            // Freeze plan F2d: used only by deep-frozen tracks, it sleeps (plugin/plugin_sleep.h).
            bool only_asleep = !want.empty() && asleep && !plugin_used_awake(project, e, asleep, senders);
            const bool note_fx = !want.empty() && plugin_plays_notes(project, e);
            // Its sleep not taken yet (put off, its state not read whole) and wanted awake again: it plays on as it is,
            // the sleep dropped, rather than opened again from the state it had before.
            if (entry.sleeping && !only_asleep && !want.empty() && want == entry.path && id == entry.id && !entry.reload) {
                entry.sleeping = entry.sleep_put_off = false;
                entry.asleep = false;
                entry.status = PluginStatus::Ready;
                entry.generation = entry.live->generation; // the generation it plays as (the sleep's dropped)
                jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [e](const Job& j) { return j.kind == Job::Kind::Sleep && j.entry == e; }),
                           jobs.end());
                moved = true;
            }
            const bool working = entry.live && entry.status == PluginStatus::Ready;
            auto step = plan_plugin(entry, want, id, only_asleep, rate, entry.live != nullptr, note_fx);
            if (step == PluginStep::Keep) continue;
            moved = true;
            entry.error.clear();
            entry.sleeping = step == PluginStep::Sleep && working;
            entry.sleep_put_off = false;
            switch (step) {
            case PluginStep::Keep: case PluginStep::Changed: break;
            case PluginStep::Sleep: {
                Job sleep {Job::Kind::Sleep, e, entry.generation, {}, 0};
                sleep.until = state_by; // those this sync() puts to sleep: by one time
                wanted.push_back(std::move(sleep));
                break;
            }
            case PluginStep::Unload: wanted.push_back({Job::Kind::Unload, e, entry.generation, {}, 0}); break;
            case PluginStep::Rerate: rerated.push_back(e); [[fallthrough]]; // its state read below, before it opens again
            case PluginStep::Load: wanted.push_back({Job::Kind::Load, e, entry.generation, want, rate, id, {}, note_fx}); break;
            }
        }
        // Kept through the reload: what it is now. Not put off (the plug-in in place is opened for the rate before, or
        // the slot before, and would play wrongly meanwhile): one that cannot be read whole in its share of the time
        // gives its last state with its values as they are now (plugin/timed_state.h).
        for (size_t n = 0; n < rerated.size(); ++n)
            read_state(*entries[rerated[n]].live->instance, entries[rerated[n]].state, share_of(state_by, rerated.size() - n));
    }
    if (!moved) return;
    changed();
    for (auto& job : wanted) push(std::move(job));
}

void PluginRack::set_states(PluginStates states) {
    std::lock_guard<std::mutex> held(lock);
    for (unsigned e = 0; e < max_plugins; ++e) {
        entries[e].state = std::move(states[e]);
        entries[e].reload = true; // a new project: every entry it uses loads again, with its state
    }
}

// Under the rack's lock, which the shell waits on: by one time for them all (plugin/timed_state.h), each timed one its
// share of what is left, those another thread holds last, so that one held, or one that does not answer, does not use
// up the time of those that do.
PluginStates PluginRack::states(uint32_t* late) const {
    static_assert(max_plugins <= 32, "a bit an entry in `late`");
    PluginStates out;
    uint32_t not_whole = 0;
    std::lock_guard<std::mutex> held(lock);
    const auto until = std::chrono::steady_clock::now() + state_wait;
    std::array<bool, max_plugins> later {};
    size_t left = 0; // timed reads not done yet
    for (const auto& entry : entries)
        if (entry.readable() && dynamic_cast<TimedState*>(entry.live->instance.get())) ++left;
    for (unsigned e = 0; e < max_plugins; ++e) {
        const auto& entry = entries[e];
        if (!entry.readable()) { out[e] = entry.state; continue; }
        if (auto* timed = dynamic_cast<TimedState*>(entry.live->instance.get())) {
            juce::MemoryBlock block;
            const auto read = timed->stateBy(block, share_of(until, left), false);
            if (read == StateRead::Held) { later[e] = true; continue; }
            --left;
            if (read != StateRead::Whole) not_whole |= 1u << e;
            out[e].assign(static_cast<const uint8_t*>(block.getData()), static_cast<const uint8_t*>(block.getData()) + block.getSize());
        } else {
            read_state(*entry.live->instance, out[e], until);
        }
    }
    for (unsigned e = 0; e < max_plugins; ++e)
        if (later[e]) {
            if (read_state(*entries[e].live->instance, out[e], share_of(until, left)) != StateRead::Whole) not_whole |= 1u << e;
            --left;
        }
    if (late) *late = not_whole;
    return out;
}

void PluginRack::clone(unsigned entry, unsigned copy) {
    if (entry >= max_plugins || copy >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    auto& from = entries[entry];
    std::vector<uint8_t> state = from.state;
    if (from.readable()) read_state(*from.live->instance, state, std::chrono::steady_clock::now() + state_wait);
    entries[copy].state = std::move(state);
}

std::string PluginRack::summary() const {
    static const char* const states[] {"none", "opening", "ready", "failed", "crashed"};
    std::string out;
    std::lock_guard<std::mutex> held(lock);
    for (unsigned e = 0; e < max_plugins; ++e) {
        const auto& entry = entries[e];
        if (entry.path.empty()) continue;
        auto status = entry.status;
        if (entry.asleep) { // freeze plan F2d
            std::string name = entry.file.name.empty() ? fs::path(entry.path).stem().string() : entry.file.name;
            for (auto& ch : name) if (ch == ' ' || ch == ',' || ch == ':') ch = '_';
            if (!out.empty()) out += ',';
            out += std::to_string(e) + ":asleep:" + name + ':' + format_tag(entry.file.format) + ":0";
            continue;
        }
        if (auto* h = entry.live)
            if (auto* bridged = dynamic_cast<Vst2BridgeInstance*>(h->instance.get()); bridged && bridged->bridgeDied()) status = PluginStatus::Crashed;
        std::string name = entry.file.name.empty() ? fs::path(entry.path).stem().string() : entry.file.name;
        for (auto& ch : name) if (ch == ' ' || ch == ',' || ch == ':') ch = '_';
        int load = entry.live ? int(entry.live->load.load(std::memory_order_relaxed) * 1000) : 0;
        if (!out.empty()) out += ',';
        out += std::to_string(e) + ':' + states[unsigned(status) % 5] + ':' + name + ':' + format_tag(entry.file.format) + ':' + std::to_string(load);
    }
    return out.empty() ? "none" : out;
}

PluginRack::Usage PluginRack::usage() const {
    Usage out;
    std::lock_guard<std::mutex> held(lock);
    for (const auto& entry : entries) {
        if (!entry.live || entry.status != PluginStatus::Ready) continue;
        ++out.loaded;
        out.load += entry.live->load.load(std::memory_order_relaxed);
    }
    return out;
}

// For it to open again with. False where it could not be read whole (another thread holds it, or a Schwung module's own
// state not answered in time): `state` left as it was and the opening again put off, tried again later
// (retry_put_off()), so that it never opens again from an older state.
bool PluginRack::keep_state(Entry& e, std::chrono::steady_clock::time_point until, bool wait) {
    if (!e.live || e.status != PluginStatus::Ready) return true;
    auto* bridged = dynamic_cast<Vst2BridgeInstance*>(e.live->instance.get());
    if (bridged && bridged->bridgeDied()) return true; // a working one keeps what it is now; a dead bridge has nothing to say
    std::vector<uint8_t> now;
    if (read_state(*e.live->instance, now, until, wait) != StateRead::Whole) {
        e.put_off(false, std::chrono::steady_clock::now());
        return false;
    }
    e.state = std::move(now);
    e.reopen_put_off = false;
    return true;
}

// The rack's thread, while it has nothing else to do: a sleep put off (sleep()) asked again, and an opening again put
// off (keep_state()) tried again, when its time comes; dropped where the entry changed since. A sleep put off whose
// entry was given a state since (a project opened, an undo) goes now: that state is the one it keeps. One entry a hold
// of the lock, a module another thread holds not waited for, one that is not given retry_answer: the shell, waiting
// for the lock meanwhile, waits that long at most.
void PluginRack::retry_put_off() {
    for (unsigned n = 0; n < max_plugins; ++n) {
        uint32_t generation = 0;
        {
            std::lock_guard<std::mutex> held(lock);
            auto& e = entries[n];
            if (!e.sleep_put_off && !e.reopen_put_off) continue;
            if (e.generation != e.put_off_generation || !e.live) { e.sleep_put_off = e.reopen_put_off = false; continue; }
            const auto now = std::chrono::steady_clock::now();
            if (!e.sleep_put_off) {
                if (e.reload || e.status != PluginStatus::Ready) e.reopen_put_off = false;
                else if (now >= e.retry_at && keep_state(e, now + retry_answer, false)) e.reload = true; // the next sync() opens it again
                continue;
            }
            if (now < e.retry_at && !e.reload) continue;
            generation = e.generation;
        }
        sleep(n, generation, std::chrono::steady_clock::now() + retry_answer, false); // takes the lock again itself
    }
}

void PluginRack::reload(unsigned entry) {
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    auto& e = entries[entry];
    if (keep_state(e, std::chrono::steady_clock::now() + state_wait)) e.reload = true; // else once its state is read whole
}

std::string PluginRack::reload_notice() {
    std::lock_guard<std::mutex> held(lock);
    if (reload_notices.empty()) return {};
    std::string first = reload_notices.front();
    reload_notices.erase(reload_notices.begin());
    return first;
}

// Milliseconds on a clock that only goes up (plugin/plugin_watch.h's).
static uint32_t rack_ms() {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The file each plug-in in use was opened from, every watch_every_ms: one changed, once it held still, opened again
// with what it is now, as picking it again does (plugin/plugin_watch.h). Its stat()s outside `lock`. The live rack
// only: a print host's rack plays a copy of the project, once.
void PluginRack::watch_files() {
    if (!stage_tag.empty()) return;
    const uint32_t now = rack_ms();
    if (now - watch_last < watch_every_ms) return;
    watch_last = now;
    struct Look { unsigned entry; uint32_t generation; std::string path; FileStamp stamp; };
    std::vector<Look> looks;
    {
        std::lock_guard<std::mutex> held(lock);
        for (unsigned e = 0; e < max_plugins; ++e) {
            const auto& entry = entries[e];
            const bool ready = entry.live && entry.status == PluginStatus::Ready;
            if (!entry.watch.watching || !(ready || entry.status == PluginStatus::Failed) || entry.reload) continue;
            looks.push_back({e, entry.generation, entry.file.library.empty() ? entry.file.path : entry.file.library, {}});
        }
    }
    if (looks.empty()) return;
    for (auto& l : looks) l.stamp = stamp_of(l.path);
    std::lock_guard<std::mutex> held(lock);
    std::vector<unsigned> moved;
    for (const auto& l : looks) {
        auto& entry = entries[l.entry];
        if (entry.generation != l.generation) continue; // replaced or opened again meanwhile
        if (watch_look(entry.watch, l.stamp, now)) moved.push_back(l.entry);
    }
    const auto until = std::chrono::steady_clock::now() + state_wait; // their states by one time, each its share
    for (size_t n = 0; n < moved.size(); ++n) {
        auto& entry = entries[moved[n]];
        if (keep_state(entry, share_of(until, moved.size() - n))) entry.reload = true; // the next sync() opens it again (else once its state is read whole)
        const std::string& said = entry.file.name; // (once for tracks that share it)
        if (std::find(reload_notices.begin(), reload_notices.end(), said) == reload_notices.end())
            reload_notices.push_back(said);
        std::fprintf(stderr, "plugins: %s changed on the card, opened again\n", entry.file.path.c_str());
    }
}

std::vector<uint8_t> PluginRack::state(unsigned entry) const {
    if (entry >= max_plugins) return {};
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.readable()) return e.state;
    std::vector<uint8_t> out;
    read_state(*e.live->instance, out, std::chrono::steady_clock::now() + state_wait);
    return out;
}

bool PluginRack::holds(unsigned entry) const {
    if (entry >= max_plugins) return false;
    std::lock_guard<std::mutex> held(lock);
    return !entries[entry].path.empty();
}

void PluginRack::restore(unsigned entry, std::vector<uint8_t> state) {
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    entries[entry].state = std::move(state);
    entries[entry].reload = true; // plan_plugin keeps this state for whichever plug-in loads
}

PluginStatus PluginRack::status(unsigned entry) const {
    if (entry >= max_plugins) return PluginStatus::None;
    std::lock_guard<std::mutex> held(lock);
    return entries[entry].status;
}

int PluginRack::instrument(unsigned entry) const {
    if (entry >= max_plugins) return -1;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (e.live) return e.live->instrument ? 1 : 0;
    return e.file.instrument;
}

void PluginRack::drum_voices(unsigned entry, DrumVoices& out) const {
    out = {};
    if (entry >= max_plugins) return;
    out.entry = uint8_t(entry);
    std::lock_guard<std::mutex> held(lock);
    for (const auto& v : entries[entry].file.drums) {
        unsigned k = unsigned(v.key) - DrumVoices::first;
        if (v.key < DrumVoices::first || k >= DrumVoices::keys) continue;
        put(out.names[k].data(), out.names[k].size(), v.name);
    }
}

void PluginRack::panel(unsigned entry, unsigned row, PluginPanel& out) const {
    out = {};
    out.entry = uint8_t(entry);
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    out.status = e.status;
    put(out.name, sizeof(out.name), e.file.name.empty() ? fs::path(e.path).stem().string() : e.file.name);
    put(out.format, sizeof(out.format), e.path.empty() ? "" : format_tag(e.file.format));
    put(out.error, sizeof(out.error), e.error);
    out.instrument = e.file.instrument == 1;
    auto* h = e.live;
    if (!h || e.status != PluginStatus::Ready) return;
    if (auto* bridged = dynamic_cast<Vst2BridgeInstance*>(h->instance.get()); bridged && bridged->bridgeDied()) {
        out.status = PluginStatus::Crashed;
        return;
    }
    out.instrument = h->instrument;
    out.qlinks = h->qlinks;
    const auto& layout = h->layout;
    out.side = h->has_side();
    const unsigned own_rows = unsigned(layout.rows());
    out.rows = uint16_t(own_rows + (out.side ? 1u : 0u));
    out.row = uint16_t(out.rows ? std::min<unsigned>(row, out.rows - 1u) : 0);
    out.pages = uint16_t(layout.pages());
    if (out.side && out.row == own_rows) { // its SIDECHAIN row: a page of its own after the plug-in's, nothing of its own on it
        out.key_row = true;
        out.page = out.pages;
        out.pages = uint16_t(out.pages + 1u);
        out.page_row = 0;
        out.page_rows = 1;
        out.prev_page = uint16_t(layout.pages() ? layout.first_rows[layout.pages() - 1u] : 0u);
        out.next_page = out.row;
        put(out.page_name, sizeof(out.page_name), "SIDECHAIN");
        out.has_screen = h->screen_offered();
        for (const auto& other : handles) other->watched.store(other.get() == h, std::memory_order_relaxed);
        out.measured = true;
        uint32_t head = h->scope_head.load(std::memory_order_acquire);
        for (size_t n = 0; n < out.scope.size(); ++n) out.scope[n] = h->scope[(head + n) % h->scope.size()].load(std::memory_order_relaxed);
        out.level_in = uint16_t(std::clamp(h->level_in.load(std::memory_order_relaxed), 0.0f, 1.0f) * 1000);
        out.level_out = uint16_t(std::clamp(h->level_out.load(std::memory_order_relaxed), 0.0f, 1.0f) * 1000);
        out.programs = uint16_t(std::min<size_t>(h->programs.size(), 0xffff));
        return;
    }
    if (out.side) { // on its last page (or its one list): Plus goes on to the SIDECHAIN row
        out.pages = uint16_t(out.pages + (out.pages ? 1u : 0u));
        out.next_page = uint16_t(own_rows);
    }
    if (layout.pages()) {
        out.page = uint16_t(layout.page_of(out.row));
        out.page_row = uint16_t(out.row - layout.first_rows[out.page]);
        out.page_rows = uint16_t(layout.rows_of(out.page));
        out.prev_page = layout.first_rows[out.page > 0 ? out.page - 1u : out.page];
        out.next_page = out.page + 1u < layout.pages() ? layout.first_rows[out.page + 1u]
                      : out.side ? uint16_t(own_rows) : layout.first_rows[out.page];
        put(out.page_name, sizeof(out.page_name), layout.names[out.page]);
    }
    for (const auto& other : handles) other->watched.store(other.get() == h, std::memory_order_relaxed);
    out.measured = true;
    uint32_t head = h->scope_head.load(std::memory_order_acquire);
    for (size_t n = 0; n < out.scope.size(); ++n) out.scope[n] = h->scope[(head + n) % h->scope.size()].load(std::memory_order_relaxed);
    out.level_in = uint16_t(std::clamp(h->level_in.load(std::memory_order_relaxed), 0.0f, 1.0f) * 1000);
    out.level_out = uint16_t(std::clamp(h->level_out.load(std::memory_order_relaxed), 0.0f, 1.0f) * 1000);
    out.load = uint16_t(std::clamp(h->load.load(std::memory_order_relaxed) * 1000.0f, 0.0f, 9999.0f));
    out.programs = uint16_t(std::min<size_t>(h->programs.size(), 0xffff));
    const auto& params = h->instance->getParameters();
    auto read_param = [&](int index, const std::string& label, PluginPanelParam& card) {
        if (index < 0 || index >= params.size()) return; // a page's last row, not full
        auto* p = params[index];
        card.used = true;
        std::string name = label.empty() ? p->getName(int(sizeof(card.name) - 1)).trim().toStdString() : label;
        put(card.name, sizeof(card.name), name);
        float v = p->getValue();
        put(card.text, sizeof(card.text), tidy(p->getText(v, 64).trim().toStdString()));
        card.value = int16_t(std::lround(std::clamp(v, 0.0f, 1.0f) * plugin_param_max));
        card.initial = int16_t(std::lround(std::clamp(p->getDefaultValue(), 0.0f, 1.0f) * plugin_param_max));
        int steps = p->getNumSteps();
        card.steps = uint16_t(steps > 1 && steps < plugin_param_max ? steps : 0);
    };
    auto read = [&](size_t at, PluginPanelParam& card) { read_param(layout.at(at), at < layout.labels.size() ? layout.labels[at] : std::string(), card); };
    for (unsigned k = 0; k < 3; ++k) {
        size_t at = size_t(out.row) * 3 + k;
        if (at >= layout.slots.size()) break;
        read(at, out.params[k]);
    }
    // Two rows of the page in hand: its own and the next, or on the page's last row the one before.
    unsigned first = out.row;
    out.window_rows = uint8_t(out.page_rows >= 2 ? 2 : out.rows ? 1 : 0);
    if (out.page_rows >= 2 && out.page_row + 1u >= out.page_rows) first = out.row - 1u;
    out.window_first = uint16_t(first * 3u);
    for (unsigned k = 0; k < out.window_rows * 3u; ++k) {
        size_t at = size_t(out.window_first) + k;
        if (at >= layout.slots.size()) break;
        read(at, out.window[k]);
    }
    // Its own screen in view, once it has drawn: K1-K3 are the three it names (PluginPanel::screen).
    out.has_screen = h->has_screen;
    bool in_view = false;
    {
        std::lock_guard<std::mutex> seen(screen_lock);
        in_view = screen_now.entry == entry;
    }
    if (h->has_screen && h->screen_drawn && in_view) {
        out.screen = true;
        out.screen_keys = uint8_t(h->screen_source ? h->screen_source->screenKeys() : 0u);
        if (h->screen_source && !h->screen_source->screenKnobs(out.screen_set)) out.screen_set = {}; // its knobs a set at a time
        if (h->screen_source) { // its page's own lights and words (a Schwung module's), for the device's lights and voice
            ScreenLights lights;
            if (h->screen_source->screenLights(lights)) {
                out.page_lit = true;
                out.page_pads = lights.pads;
                out.page_knobs = lights.knobs;
            }
            std::string said;
            out.said_serial = h->screen_source->screenSaid(said);
            std::snprintf(out.said, sizeof out.said, "%s", said.c_str());
        }
        for (unsigned k = 0; k < 3; ++k) {
            out.params[k] = {};
            out.screen_params[k] = h->screen_controls[k];
            read_param(h->screen_controls[k], {}, out.params[k]);
        }
    }
    // The skin's page for this one (by its name), an effect's strip: its controls' parameters and where they are.
    if (h->skin && out.pages) {
        const PluginSkin::Page* page = nullptr;
        if (!out.instrument && h->skin->has_strip) { page = &h->skin->strip; out.skin_page = -2; }
        for (size_t n = 0; !page && n < h->skin->pages.size(); ++n)
            if (h->skin->pages[n].first == layout.names[out.page]) { page = &h->skin->pages[n].second; out.skin_page = int16_t(n); }
        if (page) {
            auto from = layout.slots.begin() + long(layout.first_rows[out.page]) * 3, to = from + long(layout.rows_of(out.page)) * 3;
            size_t at = 0;
            for (const auto& c : page->controls) {
                if (c.param < 0) continue;
                if (at >= out.skin_params.size()) break;
                read_param(c.param, {}, out.skin_params[at]);
                auto it = std::find(from, to, c.param);
                out.skin_slots[at++] = it != to ? int16_t(it - layout.slots.begin()) : int16_t(-1);
            }
        }
    }
    if (auto picture = picture_for(layout, out.page, out.row); picture.kind != PagePicture::None) {
        out.picture = uint8_t(picture.kind);
        for (unsigned n = 0; n < PagePictureSlots::most; ++n) {
            out.picture_slots[n] = int16_t(picture.slots[n]);
            if (picture.slots[n] >= 0) read(size_t(picture.slots[n]), out.picture_params[n]); // its card's label
            else read_param(picture.params[n], {}, out.picture_params[n]);                  // not on the page
        }
    }
}

std::shared_ptr<const PluginSkin> PluginRack::skin(unsigned entry) const {
    if (entry >= max_plugins) return nullptr;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    return e.live && e.status == PluginStatus::Ready ? e.live->skin : nullptr;
}

void PluginRack::set_param(unsigned entry, unsigned shown_index, int value) {
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    auto* h = entries[entry].live;
    if (!h) return;
    int index = h->layout.at(shown_index);
    if (index < 0 || index >= h->instance->getParameters().size()) return;
    auto* p = h->instance->getParameters()[index];
    float v = std::clamp(value, 0, plugin_param_max) / float(plugin_param_max);
    p->setValue(v);
}

void PluginRack::set_screen_param(unsigned entry, unsigned k, int value) {
    if (entry >= max_plugins || k >= 3) return;
    std::lock_guard<std::mutex> held(lock);
    auto* h = entries[entry].live;
    if (!h || !h->has_screen) return;
    int index = h->screen_controls[k];
    const auto& params = h->instance->getParameters();
    if (index < 0 || index >= params.size()) return;
    params[index]->setValue(std::clamp(value, 0, plugin_param_max) / float(plugin_param_max));
    if (h->companion) h->poked.store(true, std::memory_order_release); // a companion's draws what it plays
}

void PluginRack::set_param_index(unsigned entry, uint32_t generation, int index, int value) {
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    auto* h = e.live;
    if (!h || e.status != PluginStatus::Ready || h->generation != generation) return; // replaced since it was asked
    const auto& params = h->instance->getParameters();
    if (index < 0 || index >= params.size()) return;
    params[index]->setValue(std::clamp(value, 0, plugin_param_max) / float(plugin_param_max));
    h->poked.store(true, std::memory_order_release);
}

bool PluginRack::param_values(unsigned entry, std::vector<float>& out) const {
    out.clear();
    if (entry >= max_plugins) return false;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.live || e.status != PluginStatus::Ready) return false;
    for (auto* p : e.live->instance->getParameters()) out.push_back(p->getValue());
    return true;
}

std::string PluginRack::param_text(unsigned entry, int index) const {
    if (entry >= max_plugins) return {};
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.live || e.status != PluginStatus::Ready) return {};
    const auto& params = e.live->instance->getParameters();
    if (index < 0 || index >= params.size()) return {};
    return params[index]->getText(params[index]->getValue(), 64).trim().toStdString();
}

uint32_t PluginRack::live_generation(unsigned entry) const {
    if (entry >= max_plugins) return 0;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    return e.live && e.status == PluginStatus::Ready ? e.live->generation : 0;
}

void PluginRack::take_screen_requests(std::vector<ScreenRequest>& out) {
    std::vector<CompanionRequest> asked;
    std::lock_guard<std::mutex> held(lock);
    for (unsigned n = 0; n < max_plugins; ++n) {
        const auto& e = entries[n];
        if (!e.live || !e.live->companion || e.status != PluginStatus::Ready) continue;
        asked.clear();
        e.live->companion->take(asked);
        for (const auto& a : asked) out.push_back({uint8_t(n), e.live->generation, a.program, a.index, a.value});
    }
}

std::string PluginRack::screen_notice() {
    std::lock_guard<std::mutex> held(lock);
    if (screen_notices.empty()) return {};
    std::string first = screen_notices.front();
    screen_notices.erase(screen_notices.begin());
    return first;
}

std::string PluginRack::screens() const {
    std::string out;
    std::lock_guard<std::mutex> held(lock);
    for (unsigned n = 0; n < max_plugins; ++n) {
        const auto& e = entries[n];
        if (!e.live || !e.live->companion) continue;
        const auto& c = *e.live->companion;
        std::string folder = c.package().folder;
        for (char& ch : folder) if (ch == ',' || ch == ':' || ch == ' ') ch = '_';
        if (!out.empty()) out += ',';
        out += std::to_string(n) + ":" + folder + ":" + (c.hasScreen() ? "on" : "stopped");
    }
    return out.empty() ? "none" : out;
}

PluginPrograms PluginRack::programs(unsigned entry) const {
    PluginPrograms out;
    out.entry = uint8_t(entry);
    if (entry >= max_plugins) return out;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.live || e.status != PluginStatus::Ready) return out;
    out.list = e.live->programs;
    out.current = e.live->program;
    out.loading = e.live->switching;
    out.finding = e.live->finding;
    return out;
}

void PluginRack::select_program(unsigned entry, int program) {
    if (entry >= max_plugins) return;
    Job job {Job::Kind::Program, entry, 0, {}, 0, program};
    bool waiting = false;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (!e.live || e.status != PluginStatus::Ready) return;
        e.live->program = program;
        e.live->switching = true;
        for (const auto& p : e.live->programs) if (p.index == program) { e.preset = program_key(p); break; }
        job.generation = e.generation;
        waiting = replace_waiting_program(jobs, job); // plugin/program_jobs.h: the last asked, once
    }
    if (!waiting) push(std::move(job));
    changed();
}

// Rack thread. A VST3 plug-in hears a program as its program parameter's
// value, and a JUCE plug-in ignores the value it already holds, so the one it
// is on (a freshly opened TONE3000 sits on 0 with nothing loaded) only loads
// after another has gone through first: the controller takes the change from
// JUCE's message thread (60 times a second) and the processor at its next
// block, hence the wait.
void PluginRack::switch_program(unsigned entry, uint32_t generation, int program) {
    juce::AudioPluginInstance* instance = nullptr;
    std::string preset_file; // an MPC plug-in's .xpl
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation != generation || !e.live) return; // changed since: the plug-in it was for is gone
        instance = e.live->instance.get(); // freed only on this thread, so it outlives the switch
        if (program >= xpl_first && size_t(program - xpl_first) < e.live->preset_files.size())
            preset_file = e.live->preset_files[size_t(program - xpl_first)];
    }
    if (!preset_file.empty()) { // its state, as the plug-in's VST2 host saves one (picked again: loaded again)
        auto preset = xpl_preset_in(text_of(preset_file, xpl_most));
        if (!preset.state.empty()) instance->setStateInformation(preset.state.data(), int(preset.state.size()));
    } else if (program >= 0 && program < instance->getNumPrograms()) {
        if (instance->getCurrentProgram() == program && instance->getNumPrograms() > 1 && !dynamic_cast<ClapInstance*>(instance)) {
            instance->setCurrentProgram(program == 0 ? 1 : 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        instance->setCurrentProgram(program);
    }
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation == generation && e.live && e.live->instance.get() == instance) // done, unless a later one waits
            e.live->switching = std::any_of(jobs.begin(), jobs.end(), [&](const Job& j) { return j.kind == Job::Kind::Program && j.entry == entry; });
    }
    changed();
}

// Rack thread, before a plug-in's library opens: $HOME on the card, made if
// missing. Set only when it moves, as other threads may
// read the environment.
std::string PluginRack::use_plugin_home() {
    std::string top;
    {
        std::lock_guard<std::mutex> held(lock);
        top = card_top;
    }
    fs::path home = plugin_home(top);
    if (home.empty()) return {};
    std::error_code e;
    fs::create_directories(home, e);
    if (!fs::is_directory(home, e)) return {};
    const char* now = std::getenv("HOME");
    if (!now || home != fs::path(now)) setenv("HOME", home.c_str(), 1);
    return home.string();
}

void PluginRack::set_card(const std::string& top) {
    std::string wanted_root = plugin_folder(top);
    {
        std::lock_guard<std::mutex> held(lock);
        if (top == card_top) return;
        card_top = top;
        root = wanted_root;
        index_due = true;
        listed_root.clear(); listed_top.clear();
        // Entries named from the card's top (Melodee/Plugins/...) that could not open try again on this card at the next sync().
        for (auto& entry : entries)
            if (!entry.path.empty() && fs::path(entry.path).is_relative() && entry.status == PluginStatus::Failed) entry.reload = true;
    }
    browse("");
}

uint32_t PluginRack::browse(const std::string& where, const std::string& row, int32_t row_id) {
    return ask_list({Job::Kind::Browse, 0, 0, where, 0, row_id, row}, where);
}

uint32_t PluginRack::ask_list(Job job, std::string at) {
    const bool note_fx = job.kind == Job::Kind::NoteFxList;
    uint32_t asked = 0;
    {
        std::lock_guard<std::mutex> held(lock);
        asked = job.generation = ++listing;
        if (at.empty()) at = listed_root.empty() ? root : listed_root;
        if (shown.root != root || shown.note_fx != note_fx || (!note_fx && shown.folder != at)) {
            View v;
            v.root = root;
            v.note_fx = note_fx;
            v.folder = note_fx && !shown.folder.empty() ? shown.folder : at;
            v.top = note_fx || at == card_top || at == listed_top;
            v.home = !note_fx && (at == root || at == listed_root);
            v.looking = !root.empty();
            shown = std::move(v);
        }
        shown.came_from = -1; // the row asked for is the new listing's to say, not the last one's
        jobs.push_back(std::move(job));
    }
    wake.notify_one();
    changed();
    return asked;
}

void PluginRack::card_changed() {
    std::vector<Known> had;
    {
        std::lock_guard<std::mutex> held(lock);
        had = known;
    }
    std::vector<std::string> gone; // looked at without the lock: the card may be slow
    for (const auto& k : had) {
        std::error_code e;
        auto time = fs::last_write_time(k.path, e);
        if (e || (k.checked && time != k.time)) gone.push_back(k.path);
    }
    {
        std::lock_guard<std::mutex> held(lock);
        known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) {
            return std::find(gone.begin(), gone.end(), k.path) != gone.end();
        }), known.end());
    }
    card_count.fetch_add(1, std::memory_order_acq_rel);
}

void PluginRack::picker_shown(bool on) {
    if (picker_open.exchange(on, std::memory_order_acq_rel) == on || !on) return;
    Job job;
    job.kind = Job::Kind::Probe;
    push(std::move(job));
}

void PluginRack::browse_up() {
    std::string out_of, up;
    {
        std::lock_guard<std::mutex> held(lock);
        if (shown.top) return;
        out_of = shown.folder;
        up = shown.up;
    }
    browse(up.empty() ? fs::path(out_of).parent_path().string() : up, out_of);
}

void PluginRack::browse_note_fx(bool from_all) {
    Job job;
    job.kind = Job::Kind::NoteFxList;
    if (from_all) {
        std::lock_guard<std::mutex> held(lock);
        job.row = root; // ALL PLUG-INS
    }
    ask_list(std::move(job), {});
}

void PluginRack::relist(const std::string& row, int32_t row_id) {
    const View v = view();
    ask_list({v.note_fx ? Job::Kind::NoteFxList : Job::Kind::Browse, 0, 0, v.note_fx ? std::string() : v.folder, 0, row_id, row}, v.folder);
}

void PluginRack::mark_note_fx(const PluginFile& file, bool on) {
    Job job {Job::Kind::NoteFxMark, 0, 0, file.path, 0, file.id};
    job.note_fx = on;
    push(std::move(job));
}

PluginRack::View PluginRack::view() const {
    std::lock_guard<std::mutex> held(lock);
    return shown;
}

void PluginRack::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> held(lock);
            wake.wait_for(held, std::chrono::milliseconds(50), [&] { return stopping || !jobs.empty(); });
            if (stopping) return;
            if (jobs.empty()) {
                held.unlock();
                free_retired();
                clear_stopped();
                idle_plugins();
                watch_files();
                retry_put_off();
                continue;
            }
            job = std::move(jobs.front());
            jobs.pop_front();
        }
        clear_stopped();
        switch (job.kind) {
        case Job::Kind::Load: load(job); break;
        case Job::Kind::Unload: unload(job.entry, job.generation); break;
        case Job::Kind::Sleep: // by the time its sync() gave them, or a few blocks where that has gone by
            sleep(job.entry, job.generation, std::max(job.until, std::chrono::steady_clock::now() + retry_answer), true);
            break;
        case Job::Kind::Browse:
        case Job::Kind::NoteFxList: {
            std::string at;
            {
                std::lock_guard<std::mutex> held(lock);
                if (job.generation != listing) break; // another one was asked for since
                at = job.path.empty() ? root : job.path;
            }
            listing_job = job.generation;
            if (job.kind == Job::Kind::Browse) list(at, job.row, job.id);
            else list_note_fx(job.row, job.id);
            probe_listed();
            break;
        }
        case Job::Kind::Probe: probe_listed(); break;
        case Job::Kind::NoteFxMark: {
            PluginFile file;
            file.path = job.path; file.id = job.id;
            write_note_fx_mark(file, job.note_fx);
            break;
        }
        case Job::Kind::Program: switch_program(job.entry, job.generation, job.id); break;
        case Job::Kind::Presets: find_presets(job.entry, job.generation); break;
        }
        flush_opening(); // the looks are over, or stop for other work
        free_retired();
    }
}

void PluginRack::list(const std::string& at, const std::string& row, int32_t row_id) {
    std::string top, card;
    {
        std::lock_guard<std::mutex> held(lock);
        top = root;
        card = card_top;
    }
    load_index();
    const bool with_store = offers_store.load(std::memory_order_acquire);
    View v;
    v.root = top;
    std::string found_root, found_top;
    if (!top.empty()) {
        // Anywhere on the card; a folder off it lists the Plugins folder.
        std::error_code e;
        auto canonical_card = fs::weakly_canonical(card, e), canonical_top = fs::weakly_canonical(top, e),
             canonical_at = fs::weakly_canonical(at.empty() ? top : at, e);
        bool there = fs::exists(canonical_at, e); // deleted from the web page while it was listed
        bool device_folder = false;                // in a device's own plug-in folder (plugin/plugin_kinds.h)
        const auto tops = device_folders();
        for (const auto& [path, name] : tops) {
            device_folder = device_folder || under(fs::weakly_canonical(path, e), canonical_at);
            there = there || fs::weakly_canonical(path, e) == canonical_at; // one not made yet: its Get more row
        }
        v.folder = (there && (under(canonical_card, canonical_at) || device_folder) ? canonical_at : canonical_top).string();
        v.top = v.folder == canonical_card.string();
        v.home = v.folder == canonical_top.string();
        v.up = fs::path(v.folder).parent_path().string();
        std::string device_top; // the device's folder at the top of Plugins listed now, as it gave it
        for (const auto& [path, name] : tops)
            if (fs::weakly_canonical(path, e).string() == v.folder) { device_top = path; v.name = name; v.up = canonical_top.string(); }
        if (device_top.empty()) // a folder in one of them: as that one lists it
            for (const auto& [path, name] : tops)
                for (const auto& [inner, inner_name] : device_folders(path))
                    if (fs::weakly_canonical(inner, e).string() == v.folder) v.name = inner_name;
        found_root = canonical_top.string(); found_top = canonical_card.string();
        auto here = describe_plugin(v.folder);
        if (!device_top.empty()) { // Schwung's: a folder for each kind of module there is one of, then Get more
            for (const auto& [path, name] : device_folders(device_top)) {
                PluginFile f;
                f.path = path; f.name = name; f.folder = true;
                v.files.push_back(f);
            }
            if (has_more(device_top)) v.files.push_back(more_row(device_top));
        } else if (!here.folder && here.loadable()) { // a bundle of several, opened: a row for each plug-in in it
            check_known({here});
            Known found;
            {
                std::lock_guard<std::mutex> held(lock);
                for (const auto& k : known) if (k.path == here.path) found = k;
            }
            if (found.path.empty()) { // not opened yet: once now, to see what it holds
                found = look(here);
            }
            for (const auto& cl : found.classes) {
                PluginFile f = here;
                f.name = cl.name; f.instrument = cl.instrument; f.note_fx = cl.note_fx; f.id = cl.id; f.plugins = unsigned(found.classes.size());
                v.files.push_back(f);
            }
            std::sort(v.files.begin(), v.files.end(), [](const PluginFile& a, const PluginFile& b) {
                return juce::String(a.name).compareNatural(juce::String(b.name)) < 0;
            });
        } else {
            // A release zip copied as it came into the Plugins folder: its plug-in folder takes its place. A zip
            // elsewhere on the card is someone's own, left as it is and not listed.
            bool plugins_here = under(canonical_top, v.folder);
            if (plugins_here) unzip_plugins(v.folder);
            v.files = list_plugins(v.folder, plugins_here);
            if (v.home) // a device's own plug-in folders (Schwung's modules on the Move), first
                for (const auto& [path, name] : device_folders()) {
                    PluginFile f;
                    f.path = path; f.name = name; f.folder = true;
                    v.files.insert(v.files.begin(), f);
                }
            check_known(v.files);
            if (v.top) // what starts the app and the base's own files: no plug-ins, and libraries not to open
                v.files.erase(std::remove_if(v.files.begin(), v.files.end(), [](const PluginFile& f) {
                    auto name = fs::path(f.path).filename().string();
                    return name == "autorun" || name == "sample-base";
                }), v.files.end());
            if (v.home && with_store) v.files.push_back(store_row(top));
        }
    } else { // no card: one Get more row alone, for every catalog there is, saying it needs one
        for (const auto& kind : plugin_kinds())
            if (kind_has_more(kind) && v.files.empty()) v.files.push_back(more_row("", "Needs a card"));
        if (with_store && v.files.empty()) v.files.push_back(store_row("", "Needs a card"));
    }
    if (!row.empty())
        for (size_t n = 0; n < v.files.size(); ++n)
            if (v.files[n].path == row && v.files[n].id == row_id) v.came_from = int(n);
    {
        std::lock_guard<std::mutex> held(lock);
        if (listing_job != listing) return;
        listed_root = found_root; listed_top = found_top;
        for (auto& f : v.files)
            if (f.id == 0)
                for (const auto& k : known)
                    if (k.path == f.path) {
                        f.stopped = k.stopped;
                        if (f.instrument < 0 || (named_inside(f.format) && !k.stopped)) f.instrument = k.instrument; // else its own folder's word
                        f.note_fx = k.note_fx; f.plugins = unsigned(k.classes.size());
                        if (!k.name.empty() && f.plugins <= 1) f.name = k.name;
                    }
        v.listing = listing_job;
        shown = std::move(v);
    }
    changed();
}

std::string PluginRack::canonical_card() const {
    std::string top;
    {
        std::lock_guard<std::mutex> held(lock);
        top = card_top;
    }
    std::error_code e;
    return top.empty() ? top : fs::weakly_canonical(top, e).string();
}

// A plug-in still named in plug-in-opening.txt stopped the app: kept as that in the index, then the name goes.
void PluginRack::load_index() {
    if (!keeps_index.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> held(lock);
        if (!index_due) return;
        index_due = false;
    }
    const std::string top = canonical_card();
    std::vector<Known> found;
    std::string text, line;
    if (!top.empty() && read_card_text(plugin_index_file(top), text))
        for (auto& k : plugin_index_in(text, top)) { Known one; static_cast<PluginKnown&>(one) = std::move(k); one.checked = false; found.push_back(std::move(one)); }
    if (!top.empty() && read_card_text(plugin_opening_file(top), line)) line = folder_path_in(line);
    if (!line.empty()) {
        Known k;
        k.path = (fs::path(top) / line).string();
        const auto file = describe_plugin(k.path);
        k.stamp = stamp_of(file.library.empty() ? file.path : file.library);
        k.stopped = true; k.checked = false;
        k.instrument = k.note_fx = -1;
        found.erase(std::remove_if(found.begin(), found.end(), [&](const Known& one) { return one.path == k.path; }), found.end());
        opening_held = k.path;
        if (k.stamp.there()) found.push_back(std::move(k));
    } else opening_held.clear();
    {
        std::lock_guard<std::mutex> held(lock);
        known = std::move(found);
    }
    if (!line.empty() && write_index(top, true)) end_opening(top);
}

void PluginRack::end_opening(const std::string& top) {
    std::error_code e;
    opening_gone |= fs::remove(plugin_opening_file(top), e);
    opening_held.clear();
}

void PluginRack::flush_opening() {
    if (!opening_gone) return;
    opening_gone = false;
    reach_card(fs::path(plugin_opening_file(canonical_card())).parent_path().string());
}

bool PluginRack::write_index(const std::string& top, bool through) {
    if (!keeps_index.load(std::memory_order_acquire)) return false;
    std::vector<PluginKnown> keep;
    {
        std::lock_guard<std::mutex> held(lock);
        for (const auto& k : known) if (k.opened) keep.push_back(k);
    }
    const std::string text = plugin_index_text(keep, top);
    return write_whole(plugin_index_file(top), text.data(), text.size(), through);
}

void PluginRack::check_known(const std::vector<PluginFile>& files) {
    for (const auto& f : files) {
        auto same = [&](const Known& k) { return !k.checked && k.path == f.path; };
        Known had;
        {
            std::lock_guard<std::mutex> held(lock);
            const auto k = std::find_if(known.begin(), known.end(), same);
            if (k == known.end()) continue;
            had = *k;
        }
        std::error_code e;
        const bool good = stamp_of(f.library.empty() ? f.path : f.library) == had.stamp; // without the lock: the card may be slow
        const auto time = fs::last_write_time(f.path, e);
        std::lock_guard<std::mutex> held(lock);
        const auto k = std::find_if(known.begin(), known.end(), same);
        if (k == known.end()) continue;
        if (good) { k->checked = true; k->time = time; }
        else known.erase(k);
    }
}

// The name is on the card itself before the plug-in runs: one that stops the device whole is known at the next start
// too. A card that cannot be written: opened without it, and the name of one that stopped the app is left there.
PluginRack::Known PluginRack::look(const PluginFile& file) {
    const std::string top = keeps_index.load(std::memory_order_acquire) ? canonical_card() : std::string(), opening = plugin_opening_file(top);
    std::string line = top.empty() ? std::string() : card_line_path(file.path, top);
    std::error_code e;
    if (!opening_held.empty() && !line.empty()) {
        if (write_index(top, true)) end_opening(top);
        else line.clear();
    }
    if (!line.empty()) {
        fs::create_directories(fs::path(opening).parent_path(), e);
        write_whole(opening, line.data(), line.size(), true);
    }
    Known found = probe(file);
    {
        std::lock_guard<std::mutex> held(lock);
        known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) { return k.path == file.path; }), known.end());
        known.push_back(found);
    }
    if (!line.empty()) {
        if (found.opened) write_index(top, false);
        end_opening(top);
    } else if (opening_held == file.path) end_opening(top); // it stopped the app once, changed since, and did not now
    return found;
}

void PluginRack::opened_well(const std::string& path) {
    if (!keeps_index.load(std::memory_order_acquire)) return;
    load_index();
    std::error_code e;
    const std::string at = fs::weakly_canonical(path, e).string();
    {
        std::lock_guard<std::mutex> held(lock);
        const auto k = std::find_if(known.begin(), known.end(), [&](const Known& one) { return one.stopped && one.path == at; });
        if (k == known.end()) return;
        known.erase(k); // the next list looks at it as at any other
    }
    const std::string top = canonical_card();
    write_index(top, false);
    if (opening_held == at) { end_opening(top); flush_opening(); }
}

bool PluginRack::read_note_fx_marks(const std::string& top) {
    std::string text;
    const bool read = read_card_text(note_fx_marks_file(top), text);
    note_fx_marks = read ? note_fx_marks_in(text, top) : std::vector<NoteFxMark>();
    return read;
}

void PluginRack::write_note_fx_mark(const PluginFile& file, bool on) {
    const std::string top = canonical_card();
    if (top.empty()) return;
    if (!read_note_fx_marks(top)) { mark_failed = true; return; } // written now, the marks in it would be lost
    if (!melodee::mark_note_fx(note_fx_marks, file, on)) return;
    const std::string text = note_fx_marks_text(note_fx_marks, top), path = note_fx_marks_file(top);
    std::error_code e;
    fs::create_directories(fs::path(path).parent_path(), e);
    if (!write_whole(path, text.data(), text.size(), true)) mark_failed = true;
}

// Every plug-in in the Plugins folder and the folders in it, and a device's own MIDI FX (in its folders at the top of
// Plugins: Schwung's MIDI effects), each of which says it is one.
void PluginRack::list_note_fx(const std::string& row, int32_t row_id) {
    load_index();
    std::string plugins;
    {
        std::lock_guard<std::mutex> held(lock);
        plugins = root;
    }
    note_fx_found.clear();
    if (!plugins.empty()) {
        std::error_code e;
        read_note_fx_marks(canonical_card());
        constexpr unsigned deepest = 8;
        const std::function<void(const std::string&, unsigned)> walk = [&](const std::string& folder, unsigned depth) {
            unzip_plugins(folder); // a release zip copied as it came, as list() does
            for (auto& f : list_plugins(folder, false)) {
                if (!f.folder) { if (note_fx_why(f).empty()) note_fx_found.push_back(std::move(f)); }
                else if (depth < deepest) walk(f.path, depth + 1);
            }
        };
        walk(fs::weakly_canonical(plugins, e).string(), 0);
        for (const auto& top : device_folders())
            for (const auto& kind : device_folders(top.first))
                for (auto& f : list_plugins(kind.first, false))
                    if (!f.folder && f.note_fx == 1 && note_fx_why(f).empty()) note_fx_found.push_back(std::move(f));
        check_known(note_fx_found);
    }
    show_note_fx(row, row_id);
}

void PluginRack::show_note_fx(const std::string& row, int32_t row_id) {
    {
        std::lock_guard<std::mutex> held(lock);
        if (listing_job != listing) return;
        std::vector<PluginFile> files;
        for (PluginFile f : note_fx_found) {
            const auto k = std::find_if(known.begin(), known.end(), [&](const Known& one) { return one.path == f.path; });
            if (k != known.end() && k->classes.size() > 1) {
                for (const auto& cl : k->classes) {
                    f.name = cl.name; f.instrument = cl.instrument; f.note_fx = cl.note_fx; f.id = cl.id; f.plugins = unsigned(k->classes.size());
                    files.push_back(f);
                }
                continue;
            }
            if (k != known.end()) { f.note_fx = k->note_fx; f.stopped = k->stopped; if (!k->name.empty()) f.name = k->name; }
            files.push_back(std::move(f));
        }
        std::stable_sort(files.begin(), files.end(), [](const PluginFile& a, const PluginFile& b) {
            return juce::String(a.name).compareNatural(juce::String(b.name)) < 0;
        });
        View v;
        v.root = root;
        v.folder = shown.folder.empty() ? root : shown.folder;
        v.home = false;
        v.note_fx = true;
        if (!root.empty()) v.files = note_fx_rows(files, note_fx_marks, root);
        if (!row.empty())
            for (size_t n = 0; n < v.files.size(); ++n)
                if (v.files[n].path == row && v.files[n].id == row_id) v.came_from = int(n);
        v.listing = listing_job;
        shown = std::move(v);
    }
    changed();
}

PluginRack::Known PluginRack::probe(const PluginFile& file) {
    Known found;
    found.path = file.path;
    std::error_code when;
    found.time = fs::last_write_time(file.path, when);
    found.stamp = stamp_of(file.library.empty() ? file.path : file.library);
    int8_t kind = -1;
    std::string error;
    fs::path stage = stage_root() / (stage_tag + "probe-" + std::to_string(++stage_count));
    use_plugin_home();
    if (ensure_plugin_support() && stage_copy(file, stage, error)) {
        std::string library = staged_library(file, stage);
        juce::String why;
        juce::PluginDescription d;
        bool described = false;
        if (juce_hosted(file.format)) {
            juce::OwnedArray<juce::PluginDescription> types;
            auto host = juce_types(file.format, staged_path(file, stage), types);
            free_juce_host(host);
            for (auto* t : types) found.classes.push_back({t->uniqueId, t->name.toStdString(), int8_t(described_instrument(*t) ? 1 : 0)});
            // An LV2 bundle of one whose .ttl says lv2:InstrumentPlugin (plugin_files.cpp): an instrument whatever its ports.
            if (file.format == PluginFormat::Lv2 && file.instrument == 1 && types.size() == 1) { types[0]->isInstrument = true; found.classes[0].instrument = 1; }
            if (!types.isEmpty()) { d = *types[0]; described = true; }
        } else if (file.format == PluginFormat::Clap) {
            auto list = ClapInstance::list(juce::File(library), why);
            for (const auto& c : list) found.classes.push_back({clap_id_hash(c.id), c.name, int8_t(c.instrument ? 1 : 0), int8_t(c.noteEffect ? 1 : 0)});
            if (!list.empty()) { found.note_fx = list[0].noteEffect; d.name = list[0].name; d.isInstrument = list[0].instrument; described = true; }
        } else if (file.format == PluginFormat::Vst2) {
            if (auto p = Vst2Instance::load(juce::File(library), 44100, 128, why)) {
                p->fillInPluginDescription(d);
                found.note_fx = p->producesMidi() && !d.isInstrument; // it sends MIDI and is no synth
                described = true;
            }
        } else if (auto p = Vst2BridgeInstance::load(juce::File(library), juce::File(plugin_support_folder() + "/bridge32"), 44100, 128, why)) {
            p->fillInPluginDescription(d);
            described = true;
        }
        if (described) { kind = described_instrument(d) ? 1 : 0; if (named_inside(file.format)) found.name = d.name.toStdString(); }
    }
    std::error_code e;
    fs::remove_all(stage, e);
    found.opened = kind >= 0;
    found.instrument = kind < 0 ? int8_t(0) : kind; // one that will not open lists as an effect
    return found;
}

// Opens each listed plug-in whose kind is not known yet just long enough to ask, one at a time, so the picker can
// say INSTRUMENT or EFFECT, or how many plug-ins a bundle holds. Stops when PLUG-INS is left, or other work comes in
// (it is picked up again with the next listing). The MIDI FX list is made of what this finds, so there it comes back
// once that is done. Not one that stopped the app: it is in `known` as that.
void PluginRack::probe_listed() {
    for (;;) {
        PluginFile file;
        {
            std::lock_guard<std::mutex> held(lock);
            if (stopping || !picker_open.load(std::memory_order_acquire)) return;
            if (!jobs.empty()) {
                if (shown.note_fx && std::none_of(jobs.begin(), jobs.end(), [](const Job& j) { return j.kind == Job::Kind::Probe; })) {
                    Job again;
                    again.kind = Job::Kind::Probe;
                    jobs.push_back(std::move(again));
                }
                return;
            }
            const auto& files = shown.note_fx ? note_fx_found : shown.files;
            auto it = std::find_if(files.begin(), files.end(), [&](const PluginFile& f) {
                // A VST3 bundle or a CLAP is opened once even when its kind is known: it may hold several.
                if (shown.note_fx ? !note_fx_unknown(f) : !f.loadable() || f.id != 0 || (f.instrument >= 0 && !named_inside(f.format))) return false;
                return std::none_of(known.begin(), known.end(), [&](const Known& k) { return k.path == f.path; });
            });
            if (it == files.end()) return;
            file = *it;
        }
        const Known found = look(file);
        {
            std::lock_guard<std::mutex> held(lock);
            if (!shown.note_fx) for (auto& f : shown.files)
                if (f.path == file.path && f.id == 0) {
                    f.instrument = found.instrument; f.note_fx = found.note_fx; f.plugins = unsigned(found.classes.size());
                    if (!found.name.empty() && f.plugins <= 1) f.name = found.name;
                }
        }
        if (view().note_fx) show_note_fx();
        else changed();
    }
}

void PluginRack::load(const Job& job) {
    std::string top;
    {
        std::lock_guard<std::mutex> held(lock);
        top = card_top;
    }
    // A path relative to the card's top (a track Melodee's own synth was), or one in the card's old top-level
    // Plugins folder: on the card in now, in Melodee/Plugins.
    std::string path = card_plugin_path(top, job.path);
    auto file = describe_plugin(path);
    const FileStamp stamp = stamp_of(file.library.empty() ? file.path : file.library); // what is copied below
    std::vector<uint8_t> state;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& entry = entries[job.entry];
        if (entry.generation != job.generation) return; // changed again since
        entry.file = file;
        entry.watch = {stamp, {}, 0, true};
        state = entry.state;
    }
    auto fail = [&](const std::string& why) {
        {
            std::lock_guard<std::mutex> held(lock);
            auto& entry = entries[job.entry];
            if (entry.generation != job.generation) return;
            entry.status = PluginStatus::Failed;
            entry.error = why;
        }
        changed();
    };
    std::error_code missing;
    if (!fs::exists(path, missing)) { fail(plugin_not_on_card); return; }
    if (!file.loadable()) { fail(file.folder ? "Not a plug-in" : file.why); return; }
    if (!job.note_fx && !insert_why(file).empty()) { fail(insert_why(file)); return; } // a device's MIDI FX, in a chain
    // And the other way: a device's synth or audio effect (its kind says it is no MIDI FX), in a MIDI FX slot. One whose
    // kind says neither opens, and its notes go past it (PluginHandle::sends_notes).
    if (job.note_fx && file.format == PluginFormat::Device && file.note_fx == 0) { fail(note_fx_why(file)); return; }
    double device_rate = job.rate > 0 ? job.rate : 44100.0;
    // What the plug-in itself runs at: in a MIDI FX slot the device's, as its notes' frames are the block's.
    double rate = file.fixed_rate && !job.note_fx ? double(file.fixed_rate) : device_rate;
    std::unique_ptr<juce::AudioPluginInstance> device_made; // a device's own kind (plugin/plugin_kinds.h): opened where it is
    if (file.format == PluginFormat::Device) {
        const PluginKind* kind = plugin_kind(file.kind);
        std::string why;
        if (kind && kind->open) device_made = kind->open(file, rate, int(EngineHost::block), why);
        if (!device_made) { fail(why.empty() ? "Could not open it" : why); return; }
    }
    if (!device_made && !ensure_plugin_support()) { fail("Plug-in support missing"); return; }
    std::string home = use_plugin_home();
    fs::path stage = stage_root() / (stage_tag + "e" + std::to_string(job.entry) + "-" + std::to_string(++stage_count));
    std::string error;
    if (!device_made && !stage_copy(file, stage, error)) { std::error_code e; fs::remove_all(stage, e); fail(error); return; }
    std::string library = device_made ? file.library : staged_library(file, stage);

    std::unique_ptr<juce::AudioPluginInstance> instance;
    juce::String why;
    int block = int(EngineHost::block);
    bool nam = false;      // Neural Amp Modeler: its folders made (plugin/nam.h); its pages are the library's (page_library.h)
    if (device_made) {
        instance = std::move(device_made);
    } else if (juce_hosted(file.format)) {
        juce::OwnedArray<juce::PluginDescription> types;
        auto host = juce_types(file.format, staged_path(file, stage), types);
        const juce::PluginDescription* chosen = types.isEmpty() ? nullptr : types[0];
        if (job.id != 0) { // one of a bundle's several, by its id
            chosen = nullptr;
            for (auto* t : types) if (t->uniqueId == job.id) chosen = t;
        }
        if (!chosen) why = types.isEmpty() ? "No plug-in in the bundle" : "No longer in its bundle";
        else {
            nam = is_nam(chosen->name.toStdString());
            if (nam) nam_folders(home); // before it lists them
            auto make = [&] { instance = host->createInstanceFromDescription(*chosen, rate, block, why); };
            if (file.format == PluginFormat::Lv2) message_thread().run(make); // where its lilv world was made
            else make();
        }
        free_juce_host(host);
    } else if (file.format == PluginFormat::Clap) {
        instance = ClapInstance::load(juce::File(library), job.id, rate, block, why);
    } else if (file.format == PluginFormat::Vst2) {
        auto vst2 = Vst2Instance::load(juce::File(library), rate, block, why);
        if (vst2 && stock_knob_fx()) vst2->useFxbState(true); // Purist: its state as the stock app's files keep it
        instance = std::move(vst2);
    } else {
        auto bridged = Vst2BridgeInstance::load(juce::File(library), juce::File(plugin_support_folder() + "/bridge32"), rate, block, why);
        if (bridged) bridged->setProcessTimeout(bridge_block_ms);
        instance = std::move(bridged);
    }
    if (!instance) { std::error_code e; fs::remove_all(stage, e); fail(why.isEmpty() ? "Could not open it" : why.toStdString()); return; }

    instance->enableAllBuses();
    // The main buses, and with Melodee's own CLAP and VST2 hosts an effect's sidechain (its second input, which hears
    // what keys its slot): the plug-in sees the same ports either way. A VST3's or LV2's stays off, as turning it on
    // may make one listen to it for its key. Extra inputs and outputs stay off.
    const bool own_host = dynamic_cast<ClapInstance*>(instance.get()) || dynamic_cast<Vst2Instance*>(instance.get())
                       || dynamic_cast<Vst2BridgeInstance*>(instance.get());
    for (bool input : {true, false})
        for (int b = input && own_host ? 2 : 1; b < instance->getBusCount(input); ++b) instance->getBus(input, b)->enable(false);
    instance->setNonRealtime(false);
    instance->prepareToPlay(rate, block);
    if (!state.empty()) instance->setStateInformation(state.data(), int(state.size()));
    juce::PluginDescription description;
    instance->fillInPluginDescription(description);
    bool is_instrument = described_instrument(description) || (instance->getTotalNumInputChannels() == 0 && instance->getTotalNumOutputChannels() > 0);

    auto handle = std::make_unique<PluginHandle>(std::move(instance), is_instrument, device_rate, rate, job.note_fx);
    handle->stage = stage.string();
    handle->format = file.format;
    handle->programs = named_programs(*handle->instance);
    // A CLAP plug-in's presets, or an MPC plug-in folder's .xpl files: looked for once it plays (find_presets()).
    handle->finding = file.format == PluginFormat::Clap || has_mpc_presets(file);
    handle->folder = file.path;
    handle->file_pages = file_pages(*handle->instance, handle->clap, file, top, handle->shown, page_problems, handle->skin);
    write_page_problems(top);
    auto pages = plugin_pages(*handle->instance, handle->clap, file.format, file.path, handle->shown, handle->file_pages);
    handle->qlinks = handle->file_pages.empty() && (file.format == PluginFormat::Vst2 || file.format == PluginFormat::Vst2Arm32)
                     && !pages.empty() && !pages[0].name.empty();
    handle->layout = layout_of(*handle->instance, pages);
    handle->generation = job.generation;
    if (!handle->has_screen) find_companion(*handle, file, top, stage.string()); // a screen of its own comes first
    handle->warm_up(); // before the audio thread first runs it

    PluginHandle* raw = handle.get();
    bool stale = false;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& entry = entries[job.entry];
        if (entry.generation != job.generation) stale = true;
        else {
            handles.push_back(std::move(handle));
            if (entry.live) retiring.push_back(entry.live);
            raw->transport.store(entry.transport, std::memory_order_relaxed); // before the audio thread first runs it
            raw->unheard.store(entry.unheard, std::memory_order_relaxed);
            raw->program = program_keyed(raw->programs, entry.preset); // its state already plays it: the name only
            entry.live = raw;
            entry.status = PluginStatus::Ready;
            entry.ready_at = rack_ms();
            entry.file.instrument = is_instrument ? 1 : 0;
            if (description.name.isNotEmpty() && named_inside(file.format)) entry.file.name = description.name.toStdString();
        }
    }
    if (stale) { destroy(handle.release()); return; }
    if (!offer(job.entry, raw)) {
        std::lock_guard<std::mutex> held(lock);
        unoffered.emplace_back(job.entry, raw);
    }
    opened_well(path);
    changed();
    if (file.format == PluginFormat::Clap || has_mpc_presets(file)) push({Job::Kind::Presets, job.entry, job.generation, {}, 0, 0});
}

// Rack thread: a CLAP plug-in's presets, looked for once it plays (the first time, Surge XT's on the card take a
// while: thousands of files), then PRESETS' programs.
void PluginRack::find_presets(unsigned entry, uint32_t generation) {
    juce::AudioPluginInstance* instance = nullptr;
    ClapInstance* clap = nullptr;
    PluginProgramList own;
    std::string folder;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation != generation || !e.live) return; // changed since: the plug-in it was for is gone
        instance = e.live->instance.get(); // freed only on this thread, so it outlives this
        clap = dynamic_cast<ClapInstance*>(instance);
        own = e.live->programs;
        folder = e.live->folder;
    }
    std::vector<PluginProgram> list;
    std::vector<std::string> files;
    if (clap) {
        auto found = clap->findPresets(clap_preset_cache(use_plugin_home(), clap->clapId()));
        list.reserve(found.size());
        for (size_t n = 0; n < found.size(); ++n) list.push_back({int(n), found[n].name, found[n].folder});
        clap->setPresets(std::move(found));
    } else { // an MPC plug-in folder: its own programs, then its .xpl files
        juce::PluginDescription description;
        instance->fillInPluginDescription(description);
        list.assign(own.begin(), own.end());
        auto found = mpc_presets(folder, own, description.uniqueId, files);
        list.insert(list.end(), found.begin(), found.end());
    }
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation == generation && e.live && e.live->instance.get() == instance) {
            e.live->programs = PluginProgramList(std::move(list));
            e.live->preset_files = std::move(files);
            e.live->finding = false;
            if (e.live->program < 0) e.live->program = program_keyed(e.live->programs, e.preset); // as at opening

        }
    }
    changed();
}

void PluginRack::unload(unsigned entry, uint32_t generation) {
    PluginHandle* old = nullptr;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation != generation) return;
        old = e.live;
        e.live = nullptr;
        e.file = {};
        e.watch = {};                            // (nothing to watch until something opens there again)
        if (old) retiring.push_back(old);
    }
    if (old && !offer(entry, nullptr)) {
        std::lock_guard<std::mutex> held(lock);
        unoffered.emplace_back(entry, nullptr);
    }
    changed();
}

// Freeze plan F2d: the plug-in's state as it is now kept for when it wakes (one still opening keeps the state it was
// to open with; an entry given a state since, by a project opened or an undo, that one), then let go. A working one
// whose state cannot be read whole (another thread holds it, or a Schwung module's own state not answered in time)
// plays on, its sleep put off and asked again later (retry_put_off()): it never sleeps with an older state. The audio
// thread hands it back and free_retired() frees it here, never on the MIDI or audio thread.
void PluginRack::sleep(unsigned entry, uint32_t generation, std::chrono::steady_clock::time_point until, bool wait) {
    PluginHandle* old = nullptr;
    {
        std::lock_guard<std::mutex> held(lock);
        auto& e = entries[entry];
        if (e.generation != generation || !e.asleep) return;
        if (e.live && !e.reload) {
            std::vector<uint8_t> now;
            const auto read = read_state(*e.live->instance, now, until, wait);
            if (read != StateRead::Whole && (e.sleeping || read == StateRead::Held)) {
                e.put_off(true, std::chrono::steady_clock::now());
                return;
            }
            e.state = std::move(now);
        }
        old = e.live;
        e.live = nullptr;
        e.sleeping = e.sleep_put_off = false;
        if (old) retiring.push_back(old);
    }
    if (old && !offer(entry, nullptr)) {
        std::lock_guard<std::mutex> held(lock);
        unoffered.emplace_back(entry, nullptr);
    }
    changed();
}

bool PluginRack::offer(unsigned entry, PluginHandle* handle) { return host.offer_plugin(entry, handle); }

void PluginRack::free_retired() {
    std::vector<std::pair<unsigned, PluginHandle*>> again;
    {
        std::lock_guard<std::mutex> held(lock);
        again.swap(unoffered);
    }
    for (auto& [entry, handle] : again)
        if (!offer(entry, handle)) {
            std::lock_guard<std::mutex> held(lock);
            unoffered.emplace_back(entry, handle);
        }
    PluginRunner* runner = nullptr;
    while (host.take_retired_plugin(runner)) {
        auto* handle = static_cast<PluginHandle*>(runner);
        {
            std::lock_guard<std::mutex> held(lock);
            auto it = std::find(retiring.begin(), retiring.end(), handle);
            if (it == retiring.end()) continue; // not one of ours to free (should not happen)
            retiring.erase(it);
        }
        destroy(handle);
    }
}

void PluginRack::destroy(PluginHandle* handle) {
    std::unique_ptr<PluginHandle> owned;
    {
        std::lock_guard<std::mutex> held(lock);
        auto it = std::find_if(handles.begin(), handles.end(), [&](const auto& h) { return h.get() == handle; });
        if (it != handles.end()) { owned = std::move(*it); handles.erase(it); }
        else owned.reset(handle); // never made it into the list (a stale load)
    }
    std::string stage = owned->stage;
    {
        std::lock_guard<std::mutex> calls(screen_calls); // the screen thread is not inside it
        if (owned->companion) owned->companion->close();
        if (juce_hosted(owned->format)) message_thread().run([&] { owned.reset(); });
        else owned.reset();
    }
    std::error_code e;
    if (!stage.empty()) fs::remove_all(stage, e);
    give_back_memory();
}

// What CLAP plug-ins asked of their main thread (plugin/clap_instance.h), done on this one. Handles are freed only on
// this thread, so they outlive the calls.
// The page files' problems (plugin/page_file.h) in the card's Melodee/Plugin Pages/problems.txt, a line each, when
// that folder is there; rewritten only when they changed, removed when there are none. Rack's thread.
void PluginRack::write_page_problems(const std::string& top) {
    if (top.empty()) return;
    std::string text;
    for (const auto& [source, lines] : page_problems)
        for (const auto& line : lines) text += source + ": " + line + "\n";
    if (text == page_problems_written) return;
    std::error_code e;
    fs::path folder = fs::path(top) / "Melodee" / "Plugin Pages";
    if (!fs::is_directory(folder, e)) return;
    if (text.empty()) fs::remove(folder / "problems.txt", e);
    else std::ofstream(folder / "problems.txt", std::ios::binary | std::ios::trunc) << text;
    page_problems_written = text;
}

// The same for companion screens, in Melodee/Plugin Screens/problems.txt. Rack's thread.
void PluginRack::write_screen_problems(const std::string& top) {
    if (top.empty()) return;
    std::string text;
    for (const auto& [source, lines] : screen_problems)
        for (const auto& line : lines) text += source + ": " + line + "\n";
    if (text == screen_problems_written) return;
    std::error_code e;
    fs::path folder = fs::path(top) / "Melodee" / "Plugin Screens";
    if (!fs::is_directory(folder, e)) return;
    if (text.empty()) fs::remove(folder / "problems.txt", e);
    else std::ofstream(folder / "problems.txt", std::ios::binary | std::ios::trunc) << text;
    screen_problems_written = text;
}

// A companion screen for a plug-in just opened that has no screen of its own (sdk/sample-plugin-sdk/include/sample_companion.h):
// each folder in the card's Melodee/Plugin Screens with a screen.json, checked against the plug-in. The one that fits
// (not one that stopped earlier this run) gets a copy of its library in the plug-in's RAM stage (the card is mounted
// noexec) and becomes its screen; several that fit: none, and problems.txt says which. Rack's thread.
void PluginRack::find_companion(PluginHandle& handle, const PluginFile& file, const std::string& top, const std::string& stage) {
    if (top.empty()) return;
    std::error_code e;
    const fs::path root = fs::path(top) / "Melodee" / "Plugin Screens";
    if (!fs::is_directory(root, e)) return;
    CompanionTarget target;
    target.who = identity_of(*handle.instance, handle.clap, file);
    target.vst2 = file.format == PluginFormat::Vst2 || file.format == PluginFormat::Vst2Arm32;
    for (auto* p : handle.instance->getParameters()) target.names.push_back(p->getName(64).trim().toStdString());
    struct Found { std::string folder; CompanionManifest manifest; CompanionFit fit; };
    std::vector<Found> found;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(root, e), end; !e && it != end; it.increment(e))
        if (it->is_directory(e) && it->path().filename().string().rfind('.', 0) != 0) folders.push_back(it->path());
    std::sort(folders.begin(), folders.end());
    std::set<std::string> stopped;
    {
        std::lock_guard<std::mutex> held(lock);
        stopped = companion_stopped;
    }
    for (const auto& folder : folders) {
        const std::string name = folder.filename().string();
        const std::string json = text_of(folder / "screen.json", companion_manifest_most);
        if (json.empty()) continue; // not a screen's folder (yet)
        Found f {name, {}, CompanionFit::Other};
        std::string why;
        if (!read_companion_manifest(json, f.manifest, why)) { screen_problems[name] = {why}; continue; }
        f.fit = companion_fit(f.manifest, target, why);
        if (f.fit == CompanionFit::Other) continue;
        if (f.fit == CompanionFit::Wrong) { screen_problems[name] = {"not for this " + target.who.name + ": " + why}; continue; }
        if (stopped.count(name)) { screen_problems[name] = {"stopped earlier; used again once Melodee restarts"}; continue; }
        if (!fs::is_regular_file(folder / f.manifest.library, e)) { screen_problems[name] = {"no " + f.manifest.library}; continue; }
        found.push_back(std::move(f));
    }
    std::vector<CompanionFit> fits;
    for (const auto& f : found) fits.push_back(f.fit);
    const auto pick = pick_companion(fits);
    if (pick.ambiguous) {
        std::string names;
        for (const auto& f : found) names += (names.empty() ? "" : ", ") + f.folder;
        for (const auto& f : found) screen_problems[f.folder] = {"several screens fit " + target.who.name + " (" + names + "); none is used"};
    }
    if (pick.package >= 0) {
        auto& f = found[size_t(pick.package)];
        CompanionPackage package;
        package.folder = f.folder;
        package.manifest = std::move(f.manifest);
        const fs::path from = root / package.folder / package.manifest.library, to = fs::path(stage) / "companion" / package.manifest.library;
        const auto size = fs::file_size(from, e);
        if (e || size > (32u << 20)) screen_problems[package.folder] = {"its library is too large or unreadable"};
        else if (fs::create_directories(to.parent_path(), e), !fs::copy_file(from, to, fs::copy_options::overwrite_existing, e))
            screen_problems[package.folder] = {"its library could not be copied: " + e.message()};
        else {
            screen_problems.erase(package.folder);
            package.library = to.string();
            handle.use_companion(std::make_unique<CompanionScreen>(*handle.instance, *companions, std::move(package), ++companion_sessions));
        }
    }
    write_screen_problems(top);
}

void PluginRack::idle_plugins() {
    std::vector<PluginHandle*> clap; // freed only on this thread, so still there after the lock
    {
        std::lock_guard<std::mutex> held(lock);
        for (const auto& h : handles)
            if (h->format == PluginFormat::Clap && h->clap) clap.push_back(h.get());
    }
    bool moved = false;
    for (auto* h : clap) {
        h->clap->idle();
        if (h->clap->takeRestart()) restart(h);
        if (!h->clap->remotePagesChanged()) continue; // its pages (a preset's own, say): read again
        auto layout = layout_of(*h->instance, plugin_pages(*h->instance, h->clap, h->format, h->folder, h->shown, h->file_pages));
        std::lock_guard<std::mutex> held(lock);
        h->layout = std::move(layout);
        moved = true;
    }
    if (moved) changed();
}

// A CLAP plug-in's request_restart(): the entry it plays in opened again with its state, as when its file changes,
// once it has played a little (restart_allowed()); a print host's rack lets it go (it plays a copy, once).
void PluginRack::restart(PluginHandle* handle) {
    std::lock_guard<std::mutex> held(lock);
    for (unsigned e = 0; e < max_plugins; ++e) {
        auto& entry = entries[e];
        if (entry.live != handle || entry.status != PluginStatus::Ready || entry.reload) continue;
        if (!stage_tag.empty() || !restart_allowed(entry.ready_at, rack_ms())) {
            std::fprintf(stderr, "plugins: %s asked to restart as it opened, left as it is\n", entry.file.name.c_str());
            return;
        }
        if (keep_state(entry, std::chrono::steady_clock::now() + state_wait)) entry.reload = true; // the next sync() opens it again (else once its state is read whole)
        const std::string& said = entry.file.name;
        if (std::find(reload_notices.begin(), reload_notices.end(), said) == reload_notices.end())
            reload_notices.push_back(said);
        std::fprintf(stderr, "plugins: %s asked to restart, opened again\n", entry.file.name.c_str());
        return;
    }
}

// --- A plug-in's own screen (plugin/plugin_screen.h, sdk/sample-plugin-sdk/include/sample_screen.h) ---

void PluginRack::screen_view(const ScreenView& view) {
    bool poke = false;
    {
        std::lock_guard<std::mutex> held(screen_lock);
        if (screen_stop) return;
        if (view.entry != no_plugin && !screen_thread.joinable()) screen_thread = std::thread([this] { screen_run(); });
        poke = view != screen_now;
        if (view.entry != screen_now.entry || view.area != screen_now.area || view.rows != screen_now.rows) ++screen_page;
        screen_now = view;
        screen_poked = screen_poked || poke;
    }
    if (poke) screen_wake.notify_one();
}

uint8_t PluginRack::screen_keys(unsigned entry) const {
    if (entry >= max_plugins) return 0;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.live || e.status != PluginStatus::Ready || !e.live->has_screen || !e.live->screen_source) return 0;
    return uint8_t(e.live->screen_source->screenKeys() & (screen_key_mute | screen_key_erase | screen_key_back | screen_key_knobs | screen_key_pads | screen_key_up | screen_key_sets));
}

void PluginRack::stop_tails() {
    std::lock_guard<std::mutex> held(lock);
    for (const auto& h : handles) h->stop_tail();
}

// The effects stop_tails() stopped, once the audio thread has faded them out. The rack's thread, which alone frees them.
void PluginRack::clear_stopped() {
    std::vector<PluginHandle*> waiting;
    {
        std::lock_guard<std::mutex> held(lock);
        for (const auto& h : handles) if (h->to_clear()) waiting.push_back(h.get());
    }
    for (auto* h : waiting) {
        if (juce_hosted(h->format)) message_thread().run([&] { h->clear(); });
        else h->clear();
    }
}

void PluginRack::set_unheard(unsigned entry, bool on) {
    if (entry >= max_plugins) return;
    std::lock_guard<std::mutex> held(lock);
    entries[entry].unheard = on;
    if (entries[entry].live) entries[entry].live->unheard.store(on, std::memory_order_relaxed);
    changed();
}

bool PluginRack::unheard(unsigned entry) const {
    if (entry >= max_plugins) return false;
    std::lock_guard<std::mutex> held(lock);
    return entries[entry].unheard;
}

uint32_t PluginRack::take_screens_left() {
    std::lock_guard<std::mutex> held(screen_lock);
    return std::exchange(screen_left, 0u);
}

void PluginRack::take_screen_actions(std::vector<std::pair<unsigned, ScreenAction>>& out) {
    std::lock_guard<std::mutex> held(screen_lock);
    for (auto& a : screen_actions) out.push_back(std::move(a));
    screen_actions.clear();
}

bool PluginRack::screen_pads(unsigned entry, std::array<uint32_t, 16>& out) const {
    if (entry >= max_plugins) return false;
    std::lock_guard<std::mutex> held(lock);
    const auto& e = entries[entry];
    if (!e.live || e.status != PluginStatus::Ready || !e.live->waker) return false;
    return e.live->waker->screenPads(out); // the plug-in's own (a companion screen sets none)
}

bool PluginRack::screen_input(unsigned entry, const ScreenInput& input) {
    {
        std::lock_guard<std::mutex> held(screen_lock);
        // Not the page in view; a flood (64 on their way, held for a frame or not yet handed on): not taken.
        if (entry >= max_plugins || entry != screen_now.entry || screen_sent - screen_done.load(std::memory_order_acquire) >= 64) return false;
        screen_inputs.push_back({screen_page, entry, input});
        ++screen_sent;
    }
    screen_wake.notify_one();
    return true;
}

void PluginRack::screen_text(unsigned entry, const std::string& text, bool cancelled) {
    {
        std::lock_guard<std::mutex> held(screen_lock);
        if (screen_texts.size() >= 4) { screen_texts.pop_front(); screen_done.fetch_add(1, std::memory_order_acq_rel); }
        screen_texts.push_back({entry, text, cancelled});
        ++screen_sent;
    }
    screen_wake.notify_one();
}

bool PluginRack::screen_settled() const {
    std::lock_guard<std::mutex> held(screen_lock);
    return screen_done.load(std::memory_order_acquire) == screen_sent;
}

ScreenPicturePtr PluginRack::screen_picture() const {
    std::lock_guard<std::mutex> held(screen_lock);
    if (!screen_latest || screen_latest->entry != screen_now.entry || screen_latest->area != screen_now.area) return nullptr;
    return screen_latest;
}

// The screen thread. It owns the frame the plug-in draws into, which keeps that plug-in's last picture between draws;
// another plug-in in view, or the same one's other area, starts with a whole picture. It draws when the plug-in asks
// (redraw), after an input and when what the page tells it changes, at most every `gap`. A call the plug-in's other
// calls keep waiting is tried again a tick later, so a preset load on the rack's thread never holds this one up.
void PluginRack::screen_run() {
    using Clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    constexpr milliseconds gap {16}, tick {16}, missing {100}, rest {500};
    const auto start = Clock::now();
    std::vector<uint32_t> canvas(size_t(picture_width) * picture_rows_most, 0);
    std::array<std::shared_ptr<ScreenPicture>, 3> pool {};
    std::deque<QueuedInput> inputs;
    std::deque<ScreenText> texts;
    const PluginHandle* drawn = nullptr;
    uint32_t drawn_generation = 0;
    unsigned drawn_entry = no_plugin;
    uint8_t drawn_area = 0;
    uint16_t drawn_rows = 0;
    uint32_t page = 0, drawn_page = 0;
    // Inputs and names handed to the plug-in since its last frame: done once a frame is drawn after them. Dropped
    // ones are done at once.
    uint64_t handed = 0;
    auto done_with = [&](uint64_t n) { if (n) screen_done.fetch_add(n, std::memory_order_acq_rel); };
    uint32_t serial = 0;
    bool whole = true, owed = false, ask_controls = false;
    Clock::time_point last = start - std::chrono::seconds(1);
    milliseconds wait = rest;
    // The companions' process, let go once no companion screen has been in view for a while (it costs memory).
    Clock::time_point companion_seen = start;
    auto companions_idle = [&] {
        if (Clock::now() - companion_seen < std::chrono::seconds(30)) return;
        std::lock_guard<std::mutex> calls(screen_calls);
        if (companions->running()) companions->stop();
    };
    for (;;) {
        ScreenView view;
        {
            std::unique_lock<std::mutex> held(screen_lock);
            screen_wake.wait_for(held, wait, [&] { return screen_stop || screen_poked || !screen_inputs.empty() || !screen_texts.empty(); });
            if (screen_stop) return;
            owed = owed || screen_poked;
            screen_poked = false;
            view = screen_now;
            page = screen_page;
            for (auto& in : screen_inputs) inputs.push_back(in);
            screen_inputs.clear();
            for (auto& t : screen_texts) texts.push_back(std::move(t));
            screen_texts.clear();
        }
        // An input made on another page than the one in view now (left before it was drawn, or gone): dropped, never
        // handed to this one; names likewise, by their entry.
        const size_t queued = inputs.size() + texts.size();
        inputs.erase(std::remove_if(inputs.begin(), inputs.end(), [&](const auto& in) { return in.page != page || in.entry != view.entry; }), inputs.end());
        texts.erase(std::remove_if(texts.begin(), texts.end(), [&](const auto& t) { return t.entry != view.entry; }), texts.end());
        done_with(queued - inputs.size() - texts.size());
        if (view.entry >= max_plugins) { wait = rest; drawn = nullptr; done_with(std::exchange(handed, 0)); companions_idle(); continue; }
        wait = tick;
        PluginHandle* h = nullptr;
        bool companion = false;
        {
            std::lock_guard<std::mutex> held(lock);
            const auto& e = entries[view.entry];
            if (e.live && e.status == PluginStatus::Ready && e.live->has_screen) h = e.live;
            companion = h && h->companion;
        }
        if (companion) companion_seen = Clock::now();
        else companions_idle();
        std::lock_guard<std::mutex> calls(screen_calls); // destroy() frees no plug-in meanwhile
        if (h) { // still there, now that destroy() is kept out
            std::lock_guard<std::mutex> held(lock);
            const auto& e = entries[view.entry];
            if (e.live != h || !h->has_screen) h = nullptr;
        }
        auto drop_all = [&] { done_with(inputs.size() + texts.size() + std::exchange(handed, 0)); inputs.clear(); texts.clear(); };
        // The entry loading, emptied, or with nothing to draw: what was held for its page is dropped, never handed to
        // whatever opens there next.
        if (!h || !h->screen_source) { wait = missing; drop_all(); continue; }
        auto* source = h->screen_source;
        // A companion that crashed, hung or misbehaved (plugin/companion_screen.h): its plug-in's pages again, the
        // shell says whose once, the log why.
        auto stopped = [&] {
            if (!h->companion || h->companion->hasScreen()) return false;
            const auto& package = h->companion->package();
            std::string why = h->companion->stop_reason();
            std::lock_guard<std::mutex> held(lock);
            if (h->has_screen) {
                h->has_screen = h->screen_drawn = false;
                companion_stopped.insert(package.folder);
                screen_notices.push_back(package.manifest.name);
                std::fprintf(stderr, "plugins: %s screen stopped: %s\n", package.manifest.name.c_str(), why.c_str());
                changed();
            }
            return true;
        };
        if (stopped()) { drawn = nullptr; wait = missing; drop_all(); continue; }
        const bool other = h != drawn || h->generation != drawn_generation;
        if (other || view.entry != drawn_entry || view.area != drawn_area || view.rows != drawn_rows || page != drawn_page) {
            // Another plug-in in the entry, under the same page (replaced, opened again between two looks): what was
            // held was for the one last drawn.
            if (other && drawn && view.entry == drawn_entry && page == drawn_page) drop_all();
            drawn = h; drawn_generation = h->generation;
            drawn_entry = view.entry; drawn_area = view.area; drawn_rows = view.rows; drawn_page = page;
            whole = owed = ask_controls = true;
        }
        if (source->takeRedraw()) owed = true;
        // Inputs and names wait for the page's first whole frame: drawing it may start the page over (a Schwung
        // module's pages do), which would undo what they did.
        while (!whole && !texts.empty() && source->screenText(texts.front().text, texts.front().cancelled)) { // a name it asked for
            texts.pop_front();
            ++handed;
            owed = ask_controls = true;
        }
        while (!whole && !inputs.empty()) {
            const auto& in = inputs.front().input;
            static_assert(uint32_t(ScreenKey::Mute) == SAMPLE_SCREEN_MUTE && uint32_t(ScreenKey::Erase) == SAMPLE_SCREEN_ERASE
                          && screen_key_mute == SAMPLE_SCREEN_KEY_MUTE && screen_key_erase == SAMPLE_SCREEN_KEY_ERASE);
            bool used = false;
            if (!source->screenEvent(in, used)) break; // busy: the next tick
            if ((in.key == ScreenKey::Back && !used) || source->screenLeft()) { // at its top: the shell leaves the page
                std::lock_guard<std::mutex> held(screen_lock);
                screen_left |= 1u << view.entry;
            }
            inputs.pop_front();
            ++handed;
            owed = ask_controls = true;
        }
        auto take_actions = [&] { // what the page asked of the host: the shell's to do (take_screen_actions())
            ScreenAction action;
            while (source->screenAction(action)) {
                std::lock_guard<std::mutex> held(screen_lock);
                if (screen_actions.size() < 16) screen_actions.emplace_back(view.entry, std::move(action));
                action = {};
            }
        };
        take_actions();
        if (stopped()) { drawn = nullptr; wait = missing; drop_all(); continue; }
        const auto now = Clock::now();
        if (owed && now - last < gap) {
            wait = std::chrono::duration_cast<milliseconds>(gap - (now - last)) + milliseconds(1);
        } else if (owed) {
            uint32_t width = picture_width, height = std::clamp<unsigned>(view.rows, 1, picture_rows_most);
            source->screenSize(view.area, width, height); // its own size (a Schwung module's), within the most there is
            width = std::clamp<uint32_t>(width, 1, picture_width);
            height = std::clamp<uint32_t>(height, 1, picture_rows_most);
            if (whole) std::fill(canvas.begin(), canvas.end(), 0u);
            sample_screen_frame_t frame {};
            frame.pixels = canvas.data();
            frame.width = width;
            frame.height = height;
            frame.stride = width;
            frame.area = view.area;
            frame.redraw_all = whole ? 1u : 0u;
            frame.colour = view.colour & 0xffffffu;
            frame.time_ms = uint64_t(std::chrono::duration_cast<milliseconds>(now - start).count());
            frame.playing = view.playing ? 1 : 0;
            frame.shift = view.shift ? 1 : 0;
            frame.bank = view.bank;
            for (unsigned k = 0; k < 3; ++k) { frame.pots[k] = view.pots[k]; frame.pots_live[k] = view.live[k]; }
            bool changed = false;
            const bool done = source->screenDraw(frame, changed);
            if (stopped()) { drawn = nullptr; wait = missing; drop_all(); continue; }
            if (done && source->screenLeft()) { // out by itself (Back at its top, seen on this frame)
                std::lock_guard<std::mutex> held(screen_lock);
                screen_left |= 1u << view.entry;
            }
            if (done) take_actions();
            if (done) {
                screen_frames_drawn.fetch_add(1, std::memory_order_acq_rel);
                last = now;
                owed = false;
                ask_controls = true;
                if (changed || whole) {
                    std::shared_ptr<ScreenPicture> picture;
                    for (auto& p : pool) // one no snapshot holds any more, nor screen_latest
                        if (!p || p.use_count() == 1) { if (!p) p = std::make_shared<ScreenPicture>(); picture = p; break; }
                    if (!picture) picture = std::make_shared<ScreenPicture>();
                    picture->entry = uint8_t(view.entry);
                    picture->area = view.area;
                    picture->serial = ++serial;
                    picture->width = uint16_t(width);
                    picture->height = uint16_t(height);
                    const size_t count = size_t(width) * height;
                    picture->pixels.resize(count);
                    for (size_t n = 0; n < count; ++n) picture->pixels[n] = canvas[n] | 0xff000000u; // opaque
                    {
                        std::lock_guard<std::mutex> held(screen_lock);
                        screen_latest = picture;
                    }
                    std::lock_guard<std::mutex> held(lock);
                    h->screen_drawn = true;
                }
                whole = false;
                done_with(std::exchange(handed, 0)); // what was handed on before it, shown
                if (!inputs.empty() || !texts.empty()) wait = milliseconds(1); // held for this frame: on now
            }
        }
        if (ask_controls) {
            std::array<int, 3> controls {-1, -1, -1};
            if (source->screenControls(controls)) {
                ask_controls = false;
                std::lock_guard<std::mutex> held(lock);
                h->screen_controls = controls;
            }
        }
    }
}

// Freeze plan F2d: what a plug-in freed goes back to the system (glibc keeps freed heap for the process otherwise,
// so a deep freeze would save no RAM). The rack's thread: the audio thread never allocates, so it never waits here.
void start_plugin_messages() { message_thread().start(); }

void give_back_memory() {
#if defined(__GLIBC__)
    malloc_trim(0);
#endif
}

} // namespace melodee
