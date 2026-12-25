// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/project_store.h"
#include "melodee/model/card_folders.h"
#include "drivers/platform.h"
#include "melodee/crash_log.h"
#include "melodee/engine/engine_info.h"
#include "melodee/model/project_file.h"
#include "melodee/shell/card_paths.h"
#include "melodee/shell/track_colours.h"
#include "melodee/shell/mpc_program.h"
#include "melodee/shell/mpc_project.h"
#include "melodee/shell/mpc_project_save.h"
#include "melodee/shell/mpc_wav_slices.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/xpj_document.h"
#include "melodee/engine/sample_data.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/shell/settings.h"
#include "melodee/shell/stock_settings.h"
#include "melodee/shell/stock_vst2.h"
#include "melodee/shell/live_export.h"
#include "melodee/shell/mpc3_export.h"
#include "melodee/shell/notice.h"
#include "melodee/shell/usb_host_boot.h"
#include "melodee/shell/whole_file.h"
#include "melodee/ui/shades.h"
#include "runtime/app.h"
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sys/statvfs.h>
#include <map>
#include <functional>
#include <iterator>
#include <map>

namespace melodee {
namespace fs = std::filesystem;
namespace {
constexpr const char* extension = ".mldp";
// The row at the top folder that shows the stock app's own folder on the card. Nothing is ever written there.
constexpr const char* stock_folder = "MPC Sample";

std::string stock_projects(const std::string& root) { return (fs::path(root).parent_path().parent_path() / "MPC-Sample" / "Projects").string(); }
// The internal drive's folders: the stock app's projects ($MELODEE_INTERNAL_PROJECTS on a host), with its autosave and
// the factory projects as folders at the top.
struct InternalFolder { const char* name; const char* path; };
constexpr InternalFolder internal_extras[] {{"Autosave", "/data/TempProjects"}, {"Demos", "/content/Projects/Demos"}, {"Kits", "/content/Projects/Kits"}};
std::string internal_projects() {
    const char* forced = std::getenv("MELODEE_INTERNAL_PROJECTS");
    return forced ? forced : "/data/UserContent/Projects/User";
}
bool in_stock(const std::string& folder) { return folder == stock_folder || folder.rfind(std::string(stock_folder) + "/", 0) == 0; }
std::string card_of(const std::string& root) { return fs::path(root).parent_path().parent_path().string(); }
// Folders at the card's top that hold nothing to open: the system's own, and dot folders.
bool skip_on_card(const fs::path& dir) {
    auto name = dir.filename().string();
    return name.empty() || name[0] == '.' || name == "System Volume Information" || name == "LOST.DIR" || name == "$RECYCLE.BIN";
}
// The directory a folder in view lists: on the card, in the stock app's card folder, or on the internal drive.
std::string folder_dir(const std::string& root, const std::string& folder) {
    if (on_card_top(folder)) return root.empty() ? std::string() : card_of(root) + folder.substr(std::strlen(card_folder));
    if (on_internal(folder)) {
        std::string rest = folder.substr(std::strlen(internal_folder)); // "" or "/<folder>..."
        if (rest.empty()) return internal_projects();
        auto cut = rest.find('/', 1);
        std::string first = rest.substr(1, cut == std::string::npos ? std::string::npos : cut - 1), tail = cut == std::string::npos ? "" : rest.substr(cut);
        for (const auto& extra : internal_extras) if (first == extra.name) return extra.path + tail;
        return internal_projects() + rest;
    }
    if (root.empty() || project_list_folder(folder)) return {};
    if (in_stock(folder)) return stock_projects(root) + folder.substr(std::strlen(stock_folder));
    return root + (folder.empty() ? "" : "/" + folder);
}
// The card's MPC-Sample/Projects, where the stock app saves projects on the card: Purist's (stock_projects) too.
std::string stock_dir(const std::string& root) { return root.empty() ? std::string() : card_of(root) + "/MPC-Sample/Projects"; }

// The stock app's temp project: what its background save writes and what it opens at start, and the file it stands
// for (its name, CRLF, its path, no line end after; none while the project has no file of its own).
constexpr const char* temp_file = "/data/TempProjects/Temp-Project.xpj";
constexpr const char* temp_data = "/data/TempProjects/Temp-Project_[ProjectData]";
constexpr const char* temp_link = "/data/TempProjects/original_project_data.txt";

std::string data_folder_of(const std::string& project) {
    const fs::path p(project);
    return (p.parent_path() / (p.stem().string() + "_[ProjectData]")).string();
}

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A sample file copied into a project's data folder as `name`, mode 0644 as the stock app's (the app's umask would
// make 0600). False when it could not be.
bool copy_sample(const fs::path& from, const fs::path& to) {
    std::error_code error;
    if (!fs::copy_file(from, to, fs::copy_options::overwrite_existing, error)) return false;
    fs::permissions(to, fs::perms(0644), error);
    return true;
}

// `name` in `folder`, as it is there or in another case ("x.WAV" for "x.wav"); "" when none.
fs::path file_in(const std::string& folder, const std::string& name) {
    std::error_code error;
    if (folder.empty()) return {};
    const fs::path exact = fs::path(folder) / name;
    if (fs::is_regular_file(exact, error)) return exact;
    for (const auto& item : fs::directory_iterator(folder, error))
        if (lower(item.path().filename().string()) == lower(name) && item.is_regular_file(error)) return item.path();
    return {};
}

// The stock app's start with no temp project (none yet, or New Project and a power cut before its first background
// save): its own (app_profile().factory_temp) copied into the temp project's place, each file with its mode, and no
// link: an untitled project. Folders made new get 0755 as the stock app's, not the app's umask. The project file goes
// in last, so a copy cut short is made again at the next start.
void copy_factory_temp() {
    const char* from = app_profile().factory_temp;
    std::error_code error;
    if (!from || !fs::is_regular_file(fs::path(from) / "Temp-Project.xpj", error)) return;
    for (const fs::path& dir : {fs::path(temp_data).parent_path(), fs::path(temp_data)})
        if (!fs::is_directory(dir, error) && std::filesystem::create_directories(dir, error)) fs::permissions(dir, fs::perms(0755), error);
    auto copy = [&](const fs::path& source, const fs::path& target) {
        const auto mode = fs::status(source, error).permissions();
        if (fs::copy_file(source, target, fs::copy_options::overwrite_existing, error)) fs::permissions(target, mode, error);
        error.clear();
    };
    for (const auto& item : fs::directory_iterator(fs::path(from) / "Temp-Project_[ProjectData]", error))
        if (item.is_regular_file(error)) copy(item.path(), fs::path(temp_data) / item.path().filename());
    const std::string part = std::string(temp_file) + ".new";
    copy(fs::path(from) / "Temp-Project.xpj", part);
    fs::rename(part, temp_file, error);
}

std::vector<uint8_t> read_file(const std::string& path);

// The stock app's settings file's entries that Settings has (shell/stock_settings.h), as Settings' own text.
std::string stock_settings_text() {
    const auto bytes = read_file(stock_settings::file_path);
    Settings s;
    if (!bytes.empty()) stock_settings::read(std::string(bytes.begin(), bytes.end()), s);
    return s.text();
}

// Settings' text written into the stock app's settings file: the entries both have, in place; nothing added.
bool write_stock_settings(const std::string& text) {
    const auto bytes = read_file(stock_settings::file_path);
    if (bytes.empty()) return false;
    std::string xml(bytes.begin(), bytes.end());
    Settings s;
    s.read(text);
    if (stock_settings::write(xml, s)) return write_whole(stock_settings::file_path, xml.data(), xml.size(), true);
    return true;
}

std::string known_settings_with_boot(const std::string& body, bool boot) {
    if (!boot) return body;
    if (!body.empty() && body.back() != '\n') return body + "\nusb_host_boot=1\n";
    return body + "usb_host_boot=1\n";
}

// The stock app's MIDI settings put into a project it is about to write, as it writes them into every project
// (stock_settings.h project_midi); left as they are without its settings file.
void stock_midi_into(xpj::Document& document) {
    const auto bytes = read_file(stock_settings::file_path);
    if (xpj::Value* data = document.root.find("data"); data && !bytes.empty())
        xpj::apply_stock_midi(*data, stock_settings::project_midi(std::string(bytes.begin(), bytes.end())));
}

// What the stock app's New Project takes from its settings file's Project Defaults, put into a blank project's `data`
// (stock_settings.h new_project_defaults); the factory's without the file. True when anything changed.
bool stock_defaults_into(xpj::Value& data) {
    const auto bytes = read_file(stock_settings::file_path);
    return xpj::apply_new_project_defaults(data, bytes.empty() ? xpj::NewProjectDefaults {}
                                                               : stock_settings::new_project_defaults(std::string(bytes.begin(), bytes.end())));
}

// The values of the project's empty pads (StockEmptyPads), their envelopes' Attack and Decay at the settings' Project
// Defaults, as the stock app sets them on a pad a sample is loaded onto (1.4.0.8: a WAV loaded onto an empty pad kept
// its instrument's volume, pan, filter, tune and the rest, its envelopes went to defaultEnvAttack and defaultEnvDecay).
std::shared_ptr<const StockEmptyPads> stock_empty_pads(const MpcProjectMap& map) {
    const auto bytes = read_file(stock_settings::file_path);
    const auto defaults = bytes.empty() ? xpj::NewProjectDefaults {} : stock_settings::new_project_defaults(std::string(bytes.begin(), bytes.end()));
    auto table = std::make_shared<StockEmptyPads>();
    for (unsigned t = 0; t < track_count; ++t)
        for (unsigned n = 0; n < std::min<unsigned>(MpcProjectMap::pads, sampler_pads); ++n) {
            const auto& pad = map.tracks[t].pad[n];
            if (!pad.has_empty) continue;
            PadSound sound = pad.empty;
            set_stock_step(sound, StockValue::Attack, int(std::lround(defaults.env_attack)));
            set_stock_step(sound, StockValue::Decay, int(std::lround(defaults.env_decay)));
            set_stock_step(sound, StockValue::FAttack, int(std::lround(defaults.env_attack)));
            set_stock_step(sound, StockValue::FDecay, int(std::lround(defaults.env_decay)));
            table->pad[t][n] = sound;
            table->known[t][n] = true;
        }
    return table;
}

// A WAV file's length in seconds (a new samples entry's loadImpl); 0 when it cannot be read.
double wav_seconds(const std::string& path) {
    WavReader reader;
    return reader.open(path, 6 * 3600).empty() && reader.rate() ? double(reader.frames()) / double(reader.rate()) : 0;
}

// Each samples entry's loadImpl as the stock app works it out from the WAV file when it loads a project: 1 for one
// longer than 2.0 s (streamed from the card), else 0 (all 127 samples of its own temp project). An entry whose file is
// not in `folder` keeps its own. True when any changed.
bool stock_load_impls(xpj::Value& data, const std::string& folder) {
    if (folder.empty()) return false;
    bool changed = false;
    auto in_list = [&](xpj::Value* list) {
        if (!list || !list->is_array()) return;
        for (auto& entry : list->items) {
            const xpj::Value* path = entry.find("path");
            xpj::Value* impl = entry.find("loadImpl");
            if (!path || !path->is_string() || path->text.empty() || !impl) continue;
            const double seconds = wav_seconds((fs::path(folder) / path->text).string());
            if (seconds <= 0) continue;
            const int64_t now = seconds > 2.0 ? 1 : 0;
            if (impl->integer() != now) { impl->set_integer(now); changed = true; }
        }
    };
    in_list(data.find("samples"));
    if (xpj::Value* tracks = data.find("tracks"); tracks && tracks->is_array())
        for (auto& track : tracks->items)
            if (xpj::Value* program = track.find("program")) in_list(program->find("samples"));
    return changed;
}

// A sequence not made yet as the stock app shows it (app_profile stock_sequencer): the settings' Project Defaults'
// length (defaultSequenceLengthBars), and in a project with no sequence at all their time signature (Melodee's model
// has one a project). The factory's (2 bars, 4/4) without the file.
void stock_sequence_defaults(Project& project, PatternBank& patterns, const MpcProjectMap& map) {
    Settings defaults;
    const auto bytes = read_file(stock_settings::file_path);
    if (!bytes.empty()) stock_settings::read(std::string(bytes.begin(), bytes.end()), defaults);
    bool made = false;
    for (unsigned n = 0; n < pattern_count; ++n) made = made || map.sequence[n] >= 0;
    if (!made)
        for (unsigned n = 0; n < time_signature_count; ++n)
            if (time_signatures[n].beats == defaults.stock_signature_beats && time_signatures[n].unit == defaults.stock_signature_unit) project.signature = uint8_t(n);
    const uint32_t length = std::min<uint32_t>(std::max<unsigned>(defaults.stock_sequence_bars, 1) * project.bar_ticks(), project.max_length());
    for (unsigned t = 0; t < track_count; ++t) {
        if (!project.tracks[t].used()) continue;
        for (unsigned n = 0; n < pattern_count; ++n) {
            auto& p = patterns.at[t][n];
            if (map.sequence[n] >= 0 || !p.empty()) continue;
            p.length = length;
            p.free = false;
        }
    }
}

// The tempo the stock app gives a sequence it makes, from its settings file (stock_settings.h); 0 without one.
double stock_new_sequence_bpm() {
    const auto bytes = read_file(stock_settings::file_path);
    return bytes.empty() ? 0 : stock_settings::new_sequence_bpm(std::string(bytes.begin(), bytes.end()));
}

// Where a project or folder made while `folder` is in view goes: nothing is written to the stock app's folders.
std::string write_dir(const std::string& root, const std::string& folder) {
    return folder.empty() || in_stock(folder) || on_internal(folder) || on_card_top(folder) || project_list_folder(folder) ? root : root + "/" + folder;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), {});
}
} // namespace

std::string card_folder_of(const std::string& card, const std::string& root, const std::string& dir) {
    auto under = [&](const std::string& top) { return dir == top || dir.rfind(top + "/", 0) == 0; };
    if (!root.empty() && under(root)) return dir.size() > root.size() ? dir.substr(root.size() + 1) : std::string();
    const std::string stock = (fs::path(card) / "MPC-Sample" / "Projects").string();
    if (under(stock)) return stock_folder + dir.substr(stock.size());
    if (!card.empty() && under(card)) return card_folder + dir.substr(card.size());
    return {};
}

struct ProjectStore::StockOpen {
    std::string path;
    std::string source_data; // the data folder its samples were read from (its own, or the stock app's temp project's)
    xpj::Document document;
    MpcProjectMap map;
    std::vector<uint8_t> baseline; // the project as last read or saved (save_project's bytes)
    uint32_t serial = 0;           // LoadedProject::serial
    std::map<std::string, std::string> names; // a WAV file put on a pad: the name it was given in the project
};

ProjectStore::ProjectStore() = default;
ProjectStore::~ProjectStore() {
    if (exporter.joinable()) exporter.join();
    relink_stop.store(true);
    if (relinker.joinable()) relinker.join();
    StoreNote* n;
    while (notes.pop(n)) delete n;
    Request* r;
    while (requests.pop(r)) delete r;
    LoadedProject* l;
    while (loaded.pop(l)) delete l;
}

bool ProjectStore::push(Request* request) {
    request->moves_seen = moves_seen;
    if (request->kind == Request::Kind::Save) request->makes = request->path;
    const std::string makes = request->makes;
    if (!makes.empty()) { std::lock_guard<std::mutex> guard(lock); making.push_back(makes); } // before the service thread can have it
    if (requests.push(request)) return true;
    const uint32_t number = request->number;
    delete request;
    if (!makes.empty()) { std::lock_guard<std::mutex> guard(lock); making.erase(std::find(making.begin(), making.end(), makes)); }
    if (number) end_save(number, SaveRefusal::Unknown); // never asked of the card: as refused
    return false;
}

void ProjectStore::end_save(uint32_t number, SaveRefusal refused) {
    std::lock_guard<std::mutex> guard(lock);
    save_ends.push_back({number, refused});
}

std::vector<SaveEnd> ProjectStore::take_save_ends() {
    std::vector<SaveEnd> out;
    std::lock_guard<std::mutex> guard(lock);
    out.swap(save_ends);
    return out;
}

// Task 8F: why a write to `path` (of about `bytes`) failed, as the folder it went to says now: no card (no root, or its
// folder gone), the card locked or mounted read only, too little room, else not known (a folder that may not be
// written, a card error). Nothing is written to find out.
SaveRefusal ProjectStore::refusal_of(const std::string& path, size_t bytes) const {
    std::error_code error;
    if (root.empty() || !fs::is_directory(root, error)) return SaveRefusal::NoCard;
    fs::path at = fs::path(path).parent_path();
    while (!at.empty() && at != at.root_path() && !fs::is_directory(at, error)) at = at.parent_path();
    struct statvfs space {};
    if (at.empty() || ::statvfs(at.c_str(), &space) != 0) return SaveRefusal::NoCard;
    if (space.f_flag & ST_RDONLY) return SaveRefusal::ReadOnly;
    if (uint64_t(space.f_bavail) * space.f_frsize < uint64_t(bytes) + (uint64_t(64) << 10)) return SaveRefusal::Full;
    return SaveRefusal::Unknown;
}

SaveRefusal ProjectStore::refuse_save(const Request& r, size_t bytes) {
    const SaveRefusal why = refusal_of(r.path.empty() ? temp_file : r.path, bytes);
    publish_message(why == SaveRefusal::Full ? "Could not save: card full" : why == SaveRefusal::NoCard ? "Could not save: no card"
                    : why == SaveRefusal::ReadOnly ? "Could not save: card read only" : "Could not save");
    return why;
}

bool ProjectStore::taken(const std::string& path) const {
    std::error_code error;
    if (fs::exists(path, error)) return true;
    const std::string name = lower(path); // a card's names are the same in capitals
    std::lock_guard<std::mutex> guard(lock);
    for (const auto& p : making) if (lower(p) == name) return true;
    for (const auto& m : moves) if (lower(m.from) == name) return true; // the open project may still go by it
    return false;
}

void ProjectStore::moved(const std::string& from, const std::string& to) {
    moves_made.push_back({++move_count, {from, to}});
    std::lock_guard<std::mutex> guard(lock);
    moves.push_back({from, to});
}

std::vector<ProjectStore::Moved> ProjectStore::take_moves() {
    std::vector<Moved> out;
    std::lock_guard<std::mutex> guard(lock);
    out.swap(moves);
    moves_seen += unsigned(out.size());
    return out;
}

std::function<std::string()> ProjectStore::where(const std::string& path) const {
    return [this, path, seen = moves_seen] {
        std::string now = path;
        for (const auto& [number, m] : moves_made) if (number > seen && now == m.from) now = m.to;
        return now;
    };
}

// A save asked for between a rename (or a move) and the shell hearing of it names the old path: it goes to the file
// where it is now, its samples folder with it, so the old name is not made again beside it.
void ProjectStore::follow_moves(Request& r) {
    if (r.kind != Request::Kind::Save && r.kind != Request::Kind::Opened) return;
    for (const auto& [number, m] : moves_made) {
        if (number <= r.moves_seen) continue;
        const fs::path before(project_samples_folder(m.from)), after(project_samples_folder(m.to));
        auto follow = [&](std::string& file) {
            if (fs::path(file).parent_path() == before) file = (after / fs::path(file).filename()).string();
        };
        if (r.path == m.from) r.path = m.to;
        if (r.from == m.from) r.from = m.to;
        for (auto& c : r.collect) { follow(c.from); follow(c.to); }
        for (auto& chop : r.chops) follow(chop.first);
    }
}
void ProjectStore::list(const std::string& f) { push(new Request {Request::Kind::List, f, {}}); }
uint32_t ProjectStore::save(const std::string& path, std::vector<uint8_t> bytes, const std::string& from) {
    auto* r = new Request {Request::Kind::Save, path, std::move(bytes), from};
    const uint32_t number = r->number = ++save_number;
    push(r);
    return number;
}
void ProjectStore::save_copy(const std::string& path, std::vector<uint8_t> bytes) {
    push(new Request {Request::Kind::SaveCopy, path, std::move(bytes)});
}
uint32_t ProjectStore::save_collected(const std::string& path, std::vector<uint8_t> bytes, std::vector<uint8_t> linked, std::vector<CollectedSample> collect,
                                      std::vector<std::pair<std::string, SampleChop>> chops, const std::string& from, bool replace) {
    auto* r = new Request {Request::Kind::Save, path, std::move(bytes), from};
    r->linked = std::move(linked);
    r->collect = std::move(collect);
    r->chops = std::move(chops);
    r->replace = replace;
    const uint32_t number = r->number = ++save_number;
    push(r);
    return number;
}
uint32_t ProjectStore::load(const std::string& path) {
    const uint32_t number = load_count.fetch_add(1, std::memory_order_release) + 1; // before the request: the app sees it no later than service() does
    auto* request = new Request {Request::Kind::Load, path, {}};
    request->serial = number;
    push(request);
    return number;
}
void ProjectStore::export_mpc3(const std::string& path, std::vector<uint8_t> bytes, const std::string& name) {
    push(new Request {Request::Kind::ExportMpc3, name, std::move(bytes), path});
}
void ProjectStore::export_live(const std::string& path, std::vector<uint8_t> bytes, const std::string& name) {
    push(new Request {Request::Kind::ExportLive, name, std::move(bytes), path});
}
void ProjectStore::relink(const std::string& project, std::vector<std::string> missing) {
    auto* r = new Request {Request::Kind::Relink, project, {}};
    r->missing = std::move(missing);
    push(r);
}
std::unique_ptr<ProjectStore::Relinked> ProjectStore::take_relinked() {
    std::lock_guard<std::mutex> guard(relink_lock);
    return std::move(relinked);
}
// Issue 90: the card walked on a thread of its own (a card of many files takes a while); one still walking for an
// earlier project ends first.
void ProjectStore::start_relink(Request& r) {
    relink_stop.store(true);
    if (relinker.joinable()) relinker.join();
    relink_stop.store(false);
    if (root.empty() || r.missing.empty()) return;
    relinker = std::thread([this, top = card_of(root), project = r.path, missing = std::move(r.missing)] {
        auto answer = std::make_unique<Relinked>();
        answer->project = project;
        answer->missing = unsigned(missing.size());
        answer->found = find_moved_samples(top, missing, &relink_stop);
        if (relink_stop.load()) return;
        std::lock_guard<std::mutex> guard(relink_lock);
        relinked = std::move(answer);
    });
}
std::unique_ptr<StoreNote> ProjectStore::take_note() {
    StoreNote* n = nullptr;
    return std::unique_ptr<StoreNote>(notes.pop(n) ? n : nullptr);
}

// The export on a thread of its own, the request's bytes moved to it: read back as the project, written beside the
// projects as Melodee/MPC 3/<name>.xpj and its data folder, or Melodee/Ableton/<name> Project/. One at a time.
void ProjectStore::start_export(Request& r) {
    const bool live = r.kind == Request::Kind::ExportLive;
    const std::string said = live ? "Live Set" : "MPC 3";
    auto note = [this](ui::Icon glyph, std::string words) { auto* n = new StoreNote {glyph, std::move(words)}; if (!notes.push(n)) delete n; };
    if (export_busy.load(std::memory_order_acquire)) { note(ui::Icon::Ban, "Export busy"); return; }
    if (root.empty()) { note(ui::Icon::Card, "No card"); return; }
    if (exporter.joinable()) exporter.join();
    std::string clean;
    for (char ch : r.path) clean += std::string("/\\:\"*?<>|").find(ch) != std::string::npos ? '-' : ch;
    if (clean.empty()) clean = "Project";
    const fs::path folder = fs::path(root).parent_path() / (live ? "Ableton" : "MPC 3");
    std::error_code error;
    std::string name = clean;
    auto taken = [&](const std::string& n) { return fs::exists(folder / (live ? n + " Project" : n + ".xpj"), error); };
    for (unsigned n = 2; n < 1000 && taken(name); ++n) name = clean + " " + std::to_string(n);
    export_busy.store(true, std::memory_order_release);
    exporter = std::thread([this, bytes = std::move(r.bytes), from = r.from, folder, name, note, live, said] {
        auto project = std::make_unique<Project>();
        auto bank = std::make_unique<PatternBank>();
        auto prints = std::make_unique<PrintTable>();
        // The outcome as a notice: failed (why: in the log), else the first thing it left out, else written, with its name.
        auto failed = [&](const std::string& why) {
            std::fprintf(stderr, "melodee: %s export: %s\n", said.c_str(), why.c_str());
            note(ui::Icon::Warn, "Export failed");
        };
        auto count = [](unsigned n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
        std::string why = load_project(bytes, *project, *bank, nullptr, nullptr, prints.get());
        if (!why.empty()) {
            failed(why);
        } else if (live) {
            LiveExport report;
            const LiveColours colours = live_track_colours(*project); // each track in its colour on the MPC (issue 69: picked or its place's)
            why = export_live_set(*project, *bank, folder.string(), name, report, prints.get(), prints_folder(from), audio_folder(from), &colours);
            if (!why.empty()) failed(why);
            else if (report.missing) note(ui::Icon::Warn, count(report.missing, "file missing", "files missing"));
            else if (report.skipped) note(ui::Icon::Warn, count(report.skipped, "sound skipped", "sounds skipped"));
            else if (report.mixer) note(ui::Icon::Warn, "Mixer left out"); // strips, submixes, bus mutes
            else note(ui::Icon::Save, "Live Set \xc2\xb7 " + notice_name(name)); // Melodee/Ableton/<name> Project
        } else {
            Mpc3Export report;
            why = export_mpc3_project(*project, *bank, folder.string(), name, report, prints.get(), prints_folder(from), audio_folder(from));
            if (!why.empty()) failed(why);
            else if (report.skipped_tracks) note(ui::Icon::Warn, count(report.skipped_tracks, "track skipped", "tracks skipped"));
            else if (report.missing) note(ui::Icon::Warn, count(report.missing, "file missing", "files missing"));
            else if (report.skipped_pads) note(ui::Icon::Warn, count(report.skipped_pads, "sound skipped", "sounds skipped"));
            else if (report.mixer) note(ui::Icon::Warn, "Mixer left out"); // strips, submixes, bus mutes
            else note(ui::Icon::Save, "MPC 3 \xc2\xb7 " + notice_name(name)); // Melodee/MPC 3/<name>.xpj
        }
        export_busy.store(false, std::memory_order_release);
    });
}
void ProjectStore::duplicate(const std::string& path, int pad) {
    if (pad >= 0) use_overview();
    push(new Request {Request::Kind::Duplicate, path, {}, {}, pad});
}
void ProjectStore::star(const std::string& path) { push(new Request {Request::Kind::Star, path, {}}); }
void ProjectStore::unlist(const std::string& list, const std::string& path) { push(new Request {Request::Kind::Unlist, path, {}, list}); }
void ProjectStore::claim_pad(const std::string& path, int pad) {
    use_overview();
    push(new Request {Request::Kind::Pad, path, {}, {}, pad});
}
void ProjectStore::remove(const std::string& path) { push(new Request {Request::Kind::Remove, path, {}}); }
void ProjectStore::new_folder() { push(new Request {Request::Kind::NewFolder, {}, {}}); }
void ProjectStore::open_at_start(const std::string& path) { push(new Request {Request::Kind::OpenAtStart, path, {}}); }
void ProjectStore::opened(const std::string& path) { if (!path.empty()) push(new Request {Request::Kind::Opened, path, {}}); }
void ProjectStore::save_settings(const std::string& text, uint64_t target_mount_id) {
    auto* r = new Request {Request::Kind::Settings, text, {}};
    r->mount_id = target_mount_id;
    if (!push(r)) {
        const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
        std::lock_guard<std::mutex> guard(lock);
        known.settings_write_errors = errs;
    }
}
void ProjectStore::clear_usb_host_boot(uint64_t target_mount_id) {
    auto* r = new Request {Request::Kind::ClearUsbHostBoot, {}, {}};
    r->mount_id = target_mount_id;
    if (!push(r)) {
        const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
        std::lock_guard<std::mutex> guard(lock);
        known.settings_write_errors = errs;
    }
}
void ProjectStore::rename(const std::string& path, const std::string& name) {
    auto* r = new Request {Request::Kind::Rename, path, std::vector<uint8_t>(name.begin(), name.end())};
    r->makes = (fs::path(path).parent_path() / (name + extension)).string();
    push(r);
}
void ProjectStore::move(const std::string& path, const std::string& folder) {
    auto* r = new Request {Request::Kind::Move, path, std::vector<uint8_t>(folder.begin(), folder.end())};
    { std::lock_guard<std::mutex> guard(lock); r->makes = (fs::path(known.root) / folder / fs::path(path).filename()).string(); }
    push(r);
}
void ProjectStore::save_sound(const std::string& name, std::vector<uint8_t> bytes) { push(new Request {Request::Kind::SaveSound, name, std::move(bytes)}); }
void ProjectStore::append_usage(const std::string& file, const std::string& text) {
    push(new Request {Request::Kind::Usage, file, std::vector<uint8_t>(text.begin(), text.end())});
}

std::string ProjectStore::kit_path(const std::string& name) const {
    std::string dir;
    { std::lock_guard<std::mutex> guard(lock); dir = known.root.empty() ? std::string() : known.root + "/Kits"; }
    if (dir.empty() || name.empty()) return {};
    std::error_code error;
    for (unsigned n = 1; n < 1000; ++n) {
        auto path = dir + "/" + name + (n == 1 ? std::string() : " " + std::to_string(n)) + extension;
        if (!fs::exists(path, error)) return path;
    }
    return {};
}

std::string ProjectStore::path_in(const std::string& folder, const std::string& name) const {
    std::string dir;
    { std::lock_guard<std::mutex> guard(lock); dir = known.root; }
    if (dir.empty() || name.empty()) return {};
    if (!folder.empty()) dir += "/" + folder;
    for (unsigned n = 1; n < 1000; ++n) {
        const auto path = dir + "/" + name + (n == 1 ? std::string() : " " + std::to_string(n)) + extension;
        if (!taken(path)) return path;
    }
    return {};
}

void ProjectStore::find(bool internal) {
    auto* request = new Request {Request::Kind::Find, {}, {}};
    request->serial = internal;
    push(request);
}

bool ProjectStore::take_found(std::vector<ProjectFound>& out) {
    std::lock_guard<std::mutex> guard(lock);
    if (!found_ready) return false;
    out = std::move(found);
    found.clear();
    found_ready = false;
    return true;
}

std::string ProjectStore::named_path(const std::string& name) const {
    std::string dir;
    { std::lock_guard<std::mutex> guard(lock); dir = known.root.empty() ? std::string() : write_dir(known.root, known.folder); }
    const bool stock = app_profile().stock_projects; // the MPC's own folder and file (shell/app_profile.h)
    if (stock) { std::lock_guard<std::mutex> guard(lock); dir = stock_dir(known.root); }
    if (dir.empty() || name.empty()) return {};
    std::error_code error;
    for (unsigned n = 1; n < 1000; ++n) {
        const auto base = dir + "/" + name + (n == 1 ? std::string() : " " + std::to_string(n));
        if (!taken(base + (stock ? ".xpj" : extension)) && !(stock && fs::exists(base + "_[ProjectData]", error)))
            return base + (stock ? ".xpj" : extension);
    }
    return {};
}

std::string ProjectStore::stock_path(const std::string& name, bool internal) const {
    if (name.empty()) return {};
    if (internal) return internal_projects() + "/" + name + ".xpj";
    std::lock_guard<std::mutex> guard(lock);
    const std::string dir = stock_dir(known.root);
    return dir.empty() ? std::string() : dir + "/" + name + ".xpj";
}

bool ProjectStore::internal_path(const std::string& path) { return fs::path(path).parent_path() == fs::path(internal_projects()); }

void ProjectStore::settle_missing(bool resolve) {
    auto* request = new Request {Request::Kind::Settle, {}, {}};
    request->serial = resolve;
    push(request);
}

// Sounds of one's own, read whole: they are a few hundred bytes each.
void ProjectStore::scan_sounds() {
    std::vector<UserSound> sounds;
    std::error_code error;
    if (!root.empty())
        for (const auto& item : fs::directory_iterator(fs::path(root).parent_path() / "Sounds", error)) {
            if (item.path().extension() != ".mlds") continue;
            UserSound s;
            unsigned version = 0;
            if (!load_sound_file(read_file(item.path().string()), s, &version)) continue;
            upgrade_params(s.engine, version, s.params); // older sounds: pad expression at its defaults
            sounds.push_back(s);
        }
    std::sort(sounds.begin(), sounds.end(), [](const UserSound& a, const UserSound& b) { return std::strcmp(a.name, b.name) < 0; });
    std::lock_guard<std::mutex> guard(lock);
    known.sounds = std::move(sounds);
    changes.fetch_add(1, std::memory_order_release);
}

std::unique_ptr<LoadedProject> ProjectStore::take_loaded() {
    LoadedProject* l = nullptr;
    if (!loaded.pop(l)) return nullptr;
    start_waiting.store(false, std::memory_order_release);
    return std::unique_ptr<LoadedProject>(l);
}

void ProjectStore::view(View& out) const { std::lock_guard<std::mutex> guard(lock); out = known; }

std::string ProjectStore::free_path(const std::string& base) const {
    std::string dir;
    { std::lock_guard<std::mutex> guard(lock); dir = known.root.empty() ? std::string() : write_dir(known.root, known.folder); }
    const bool stock = app_profile().stock_projects;
    if (stock) { std::lock_guard<std::mutex> guard(lock); dir = stock_dir(known.root); }
    if (dir.empty()) return {};
    std::error_code error;
    for (unsigned n = 1; n < 1000; ++n) {
        std::string name = base.empty() ? "Project " + std::to_string(n) : (n == 1 ? base + " copy" : base + " copy " + std::to_string(n));
        auto path = dir + "/" + name + (stock ? ".xpj" : extension);
        if (!taken(path) && !(stock && fs::exists(dir + "/" + name + "_[ProjectData]", error))) return path;
    }
    return {};
}

void ProjectStore::new_stock() { push(new Request {Request::Kind::NewStock, {}, {}}); }

void ProjectStore::publish_message(const std::string& message) {
    std::lock_guard<std::mutex> guard(lock);
    known.message = message;
    changes.fetch_add(1, std::memory_order_release);
}

namespace {
// The first card among the mounts, or null.
const StorageSpace* first_card(const std::vector<StorageSpace>& storage) {
    for (const auto& space : storage)
        if (card_mount(space.path)) return &space;
    return nullptr;
}
} // namespace

std::string ProjectStore::projects_root(const std::vector<StorageSpace>& storage) {
    if (const char* forced = std::getenv("MELODEE_PROJECTS")) return forced;
    const StorageSpace* card = first_card(storage);
    return card ? card->path + "/Melodee/Projects" : std::string();
}

std::string ProjectStore::own_root(const std::vector<StorageSpace>& storage) {
    if (const char* forced = std::getenv("MELODEE_PROJECTS")) return fs::path(forced).parent_path().string();
    const StorageSpace* card = first_card(storage);
    return card ? card->path + "/" + app_profile().card_folder : std::string();
}

ProjectStore::SettingsFile ProjectStore::read_settings_file(const std::string& root) {
    SettingsFile out;
    read_card_settings_file(root, out.start, out.last, out.settings, out.usb_host_boot);
    return out;
}

void sort_projects(ProjectStore::View& v, bool by_name) {
    if (v.folder == recent_projects) return;
    std::stable_sort(v.entries.begin(), v.entries.end(), [&](const ProjectEntry& a, const ProjectEntry& b) {
        if (a.list || b.list) return a.list && (!b.list || a.list < b.list);
        if (a.kind != b.kind) return a.kind == ProjectEntry::Kind::Folder;
        if (by_name || a.kind == ProjectEntry::Kind::Folder) return a.name < b.name;
        return a.modified > b.modified;
    });
}

void ProjectStore::service(Hardware& hardware) { service(hardware.platform); }

void ProjectStore::service(const Platform& platform) {
    // The root: $MELODEE_PROJECTS, else Melodee/Projects on the first card, looked for every few seconds.
    if (++ticks % 600 == 1) {
        auto storage = platform.storage();
        std::string found = projects_root(storage);
        const StorageSpace* card = first_card(storage);
        uint64_t free_bytes = card ? card->free_bytes : 0;
        if (card && stock_knob_fx()) stock_vst2_scan(card->path); // the card's VST2 effects, before a project names one
        if (found != root) {
            root = found;
            has_pending_settings_ = false;
            pending_settings_.clear();
            card_usb_host_boot_ = false;
            mount_id_ = root.empty() ? 0 : ++next_mount_id_;
            own = own_root(storage);
            crash_log::set_folder(own.empty() ? own : own + "/Crashes"); // melodee/crash_log.h
            folder.clear();
            std::error_code error;
            // Nothing is created on the card until something is saved there.
            // What to open at start lives next to the projects: the one set to, else the last one open.
            auto file = read_settings_file(root);
            start = on_card_now(file.start, card_of(root)); // a settings file copied from another card: this card's
            last = on_card_now(file.last, card_of(root));
            strip_usb_host_boot_lines(file.settings, settings, file.usb_host_boot);
            card_usb_host_boot_ = !root.empty() && !app_profile().stock_projects && file.usb_host_boot;
            if (app_profile().stock_projects) { // the stock app's settings file, not Melodee's (shell/stock_settings.h)
                start.clear();
                last.clear();
                settings = stock_settings_text();
            }
            {
                const uint64_t sgen = settings_gen_.fetch_add(1, std::memory_order_release) + 1;
                std::lock_guard<std::mutex> guard(lock);
                known.mount_checked = true;
                known.mount_id = mount_id_;
                known.settings_gen = sgen;
                known.usb_host_boot = card_usb_host_boot_;
                known.settings = known_settings_with_boot(settings, card_usb_host_boot_);
                known.settings_read = !root.empty();
            }
            scan_sounds();
            lists_read();
            scan();
            const auto& resume = !start.empty() && fs::exists(start, error) ? start : last;
            bool handed = false; // a start project waits in `loaded` for take_loaded()
            if (!started && app_profile().stock_projects && !fs::exists(temp_file, error)) copy_factory_temp(); // none: the stock app's own
            if (!started && app_profile().stock_projects && fs::exists(temp_file, error)) { // the stock app's temp project, as it opens it
                std::string link;
                std::ifstream in(temp_link);
                std::getline(in, link);
                std::getline(in, link);
                if (!link.empty() && link.back() == '\r') link.pop_back();
                if (!in || !fs::exists(link, error)) link.clear(); // no file of its own (yet, or any more)
                auto* l = new LoadedProject {link, {}, read_file(temp_file), false, {}, {}, card_of(root)};
                if (!l->bytes.empty()) load_stock(*l, temp_file);
                if (l->bytes.empty() || !(handed = loaded.push(l))) delete l;
            } else if (!started && !resume.empty() && fs::exists(resume, error)) {
                auto* l = new LoadedProject {resume, {}, read_file(resume), false, {}, {}, card_of(root)};
                if (!l->bytes.empty() && stock_project_path(resume)) load_stock(*l); // an .xpj as itself (app_profile.h)
                if (l->bytes.empty() || !(handed = loaded.push(l))) delete l;
            } else if (!started && app_profile().stock_projects && app_profile().blank_project) { // nothing to reopen: the MPC's blank
                auto* l = new LoadedProject {{}, {}, app_profile().blank_project(), false, {}, {}, card_of(root)};
                if (!l->bytes.empty()) load_stock(*l, {}, true);
                if (l->bytes.empty() || !(handed = loaded.push(l))) delete l;
            }
            if (!started && !handed) start_waiting.store(false, std::memory_order_release); // nothing to open at start
            started = true;
        }
        std::lock_guard<std::mutex> guard(lock);
        known.mount_checked = true;
        if (known.free_bytes != free_bytes) { known.free_bytes = free_bytes; changes.fetch_add(1, std::memory_order_release); }
    }
    Request* request = nullptr;
    if (requests.pop(request)) {
        std::unique_ptr<Request> owned(request);
        follow_moves(*owned);
        const bool is_settings_req = owned->kind == Request::Kind::Settings || owned->kind == Request::Kind::ClearUsbHostBoot;
        if (is_settings_req && !root.empty() && projects_root(platform.storage()) != root) {
            // Card swapped or removed since the last mount check: re-scan instead of writing to a stale mount.
            ticks = 0;
            const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
            std::lock_guard<std::mutex> guard(lock);
            known.settings_write_errors = errs;
        } else if (!root.empty()) run(*owned);
        else {
            publish_message("No card for projects");
            if (is_settings_req && (owned->mount_id != 0 || owned->kind == Request::Kind::ClearUsbHostBoot)) {
                const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
                std::lock_guard<std::mutex> guard(lock);
                known.settings_write_errors = errs;
            }
            if (owned->number) end_save(owned->number, SaveRefusal::NoCard); // a save: refused
        }
        if (!owned->makes.empty()) { // made, or refused
            std::lock_guard<std::mutex> guard(lock);
            making.erase(std::find(making.begin(), making.end(), owned->makes));
        }
    }
}

// A project's loops (docs/LOOPER.md) sit beside it in "<name> Loops", its prints (freeze plan F2a, model/print.h)
// in "<name> Prints", its audio tracks' takes (freeze plan F3, model/audio_track.h) in "<name> Audio" and its samples
// (issue 90, shell/project_samples.h) in "<name> Samples"; those
// folders belong to the project, are not listed, and go wherever the project goes.
namespace {
constexpr const char* project_folders[] {" Loops", " Prints", " Audio", " Samples"}; // and its samples (issue 90)
fs::path folder_of(const fs::path& project, const char* tail) { return project.parent_path() / (project.stem().string() + tail); }
bool is_loops_folder(const fs::path& dir, const char* extension) {
    auto name = dir.filename().string();
    std::error_code error;
    for (std::string tail : project_folders)
        if (name.size() > tail.size() && !name.compare(name.size() - tail.size(), tail.size(), tail) &&
            fs::exists(dir.parent_path() / (name.substr(0, name.size() - tail.size()) + extension), error))
            return true;
    return false;
}
// A dot file or folder (.Trashes, a Mac's ._ copies): never listed.
bool dot_name(const fs::path& path) { auto name = path.filename().string(); return name.empty() || name[0] == '.'; }

// The Set Overview's pads (shell/set_overview.h): a folder's `.move-pads`, a line a file, "pad<TAB>file" (as
// melodee-move's own app kept them, so a Move's pads carry over), written whole or not at all.
constexpr const char* pads_file = ".move-pads";
std::map<std::string, int> read_pads(const fs::path& dir) {
    std::map<std::string, int> out;
    std::ifstream file(dir / pads_file);
    std::string line;
    while (std::getline(file, line)) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        const int pad = std::atoi(line.substr(0, tab).c_str());
        if (pad >= 0 && pad < 100000) out[line.substr(tab + 1)] = pad;
    }
    return out;
}
void write_pads(const fs::path& dir, const std::map<std::string, int>& pads) {
    std::error_code error;
    const auto path = dir / pads_file, temporary = dir / (std::string(pads_file) + ".new");
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        for (const auto& [name, pad] : pads) file << pad << '\t' << name << '\n';
        if (!file) { fs::remove(temporary, error); return; }
    }
    fs::rename(temporary, path, error);
}
int free_pad_of(const std::map<std::string, int>& pads) {
    std::set<int> taken;
    for (const auto& kept : pads) taken.insert(kept.second);
    int pad = 0;
    while (taken.count(pad)) ++pad;
    return pad;
}
// A file's pad changed in its folder's file: `pad` -1 lets it go; a pad another file holds is not taken.
void keep_pad(const fs::path& file, int pad, bool any_free = false) {
    const auto dir = file.parent_path();
    auto pads = read_pads(dir);
    const auto name = file.filename().string();
    if (pad < 0 && !any_free) { if (pads.erase(name)) write_pads(dir, pads); return; }
    pads.erase(name);
    bool held = false;
    for (const auto& kept : pads) held |= kept.second == pad;
    pads[name] = pad < 0 || held ? free_pad_of(pads) : pad;
    write_pads(dir, pads);
}
// An MPC project's samples, beside its .xpj: not a folder of projects.
bool is_hidden_folder(const fs::path& dir, const char* extension) {
    const std::string tail = "_[ProjectData]", name = dir.filename().string();
    return is_loops_folder(dir, extension) || (name.size() > tail.size() && !name.compare(name.size() - tail.size(), tail.size(), tail));
}
unsigned projects_in(const fs::path& dir, const char* extension) {
    unsigned count = 0;
    std::error_code error;
    for (const auto& inner : fs::directory_iterator(dir, error))
        count += !dot_name(inner.path()) && (inner.path().extension() == extension || is_mpc_project(inner.path().string()));
    return count;
}
// Freeze plan F3: the hidden folders an import's takes wait in until its project is first saved, all of them gone
// before the next import fills its own.
constexpr const char* import_prefix = ".Import ";
void clear_import_takes(const fs::path& root) {
    std::error_code error;
    std::vector<fs::path> going;
    for (const auto& entry : fs::directory_iterator(root, error)) {
        const auto name = entry.path().filename().string();
        if (!name.rfind(import_prefix, 0) && entry.is_directory(error)) going.push_back(entry.path());
    }
    for (const auto& path : going) { std::error_code e; fs::remove_all(path, e); }
}

// An MPC project read and turned into a Melodee project's bytes (on the service thread: it takes a moment).
void import_mpc(LoadedProject& l, const std::string& root) {
    auto project = std::make_unique<Project>();
    auto patterns = std::make_unique<PatternBank>();
    MpcImport report;
    const bool program = is_mpc_program(l.path); // a drum program (.xpm, .xty): a kit
    l.error = program ? import_mpc_program(l.bytes, l.path, *project, report) : import_mpc_project(l.bytes, l.path, *project, *patterns, report);
    l.bytes.clear();
    if (!l.error.empty()) { // why: in the log
        std::fprintf(stderr, "melodee: %s: %s\n", l.path.c_str(), l.error.c_str());
        l.note = "Not read"; l.note_glyph = ui::Icon::Warn;
        return;
    }
    layers_from_programs(*project); // roadmap P3: pads of two to eight layers take them as their own where slots allow
    if (!root.empty()) clear_import_takes(root);
    if (!report.takes.empty() && !root.empty()) { // its Audio tracks' files, as takes, where the project will find them
        const std::string stem = std::string(import_prefix) + fs::path(l.path).stem().string();
        const fs::path from = fs::path(root) / (stem + ".mldp");
        const fs::path folder = audio_folder(from.string());
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        for (const auto& [take, file] : report.takes) {
            std::error_code e;
            if (!fs::copy_file(file, folder / audio_take_name(take), fs::copy_options::overwrite_existing, e)) ++report.missing;
        }
        l.audio_from = from.string();
    }
    l.bytes = save_project(*project, *patterns);
    l.imported = true;
    l.note = "Copy of " + notice_name(fs::path(l.path).stem().string()); l.note_glyph = ui::Icon::Folder; // the MPC project's file stays as it is
    if (report.missing) { l.note = std::to_string(report.missing) + " samples missing"; l.note_glyph = ui::Icon::Wav; }
    else if (report.over_limit || report.regions_left_out || report.steps_left_out || report.songs_left_out) { l.note = "Some left out"; l.note_glyph = ui::Icon::Warn; }
}
void carry_loops(const fs::path& from, const fs::path& to, bool copy) {
    for (const char* tail : project_folders) {
        std::error_code error;
        auto source = folder_of(from, tail);
        if (!fs::is_directory(source, error)) continue;
        auto target = folder_of(to, tail);
        if (!std::strcmp(tail, " Samples") && fs::exists(target, error) && !samples_folder_made(target.string())) continue; // made by hand: left alone
        fs::remove_all(target, error);
        if (copy) fs::copy(source, target, fs::copy_options::recursive, error);
        else fs::rename(source, target, error);
    }
}
// Freeze plan F2d: Save As takes the prints along, so a frozen track plays them under the new name without printing
// again, and (F3) the audio tracks' takes, which cannot be made again (a file still being written, a .part, stays behind).
void copy_prints(const fs::path& from, const fs::path& to) {
    for (const char* tail : {" Prints", " Audio"}) {
        std::error_code error;
        auto source = folder_of(from, tail);
        if (!fs::is_directory(source, error)) continue;
        auto target = folder_of(to, tail);
        std::filesystem::create_directories(target, error);
        for (const auto& entry : fs::directory_iterator(source, error)) {
            std::error_code e;
            if (!entry.is_regular_file(e) || entry.path().extension() == ".part") continue;
            fs::copy_file(entry.path(), target / entry.path().filename(), fs::copy_options::overwrite_existing, e);
        }
    }
}
} // namespace

// The stock app's project layout (app_profile.h upgrade_schema), read on first use; null without one.
const xpj::UpgradeSchema* ProjectStore::stock_layout() {
    if (!upgrade_schema_read) {
        upgrade_schema_read = true;
        if (app_profile().upgrade_schema) {
            auto layout = std::make_unique<xpj::UpgradeSchema>();
            const auto error = xpj::read_schema(mpc_file_text(app_profile().upgrade_schema()), *layout);
            if (error.empty()) upgrade_schema = std::move(layout);
            else std::fprintf(stderr, "melodee: upgrade schema: %s\n", error.c_str());
        }
    }
    return upgrade_schema.get();
}

// The MPC's own project as itself: read with where each part came from, its text kept for SAVE.
void ProjectStore::load_stock(LoadedProject& l, const std::string& read_from, bool blank) {
    auto open = std::make_unique<StockOpen>();
    open->path = l.path;
    const std::string source = read_from.empty() ? l.path : read_from; // the stock app's temp project stands for l.path
    open->source_data = source.empty() ? std::string() : data_folder_of(source);
    const std::string error = xpj::parse(mpc_file_text(l.bytes), open->document);
    if (!error.empty()) {
        l.error = "Not an MPC project: " + error;
        std::fprintf(stderr, "melodee: %s: %s\n", l.path.c_str(), l.error.c_str());
        l.note = "Not read"; l.note_glyph = ui::Icon::Warn;
        l.bytes.clear();
        return;
    }
    const auto* layout = stock_layout();
    const bool upgraded = layout && xpj::upgrade(open->document, *layout); // an older project, as the stock app opens one
    // Any project as the stock app loads it: its sequences named by their place and in its order. Written with the
    // next change, as the stock app writes it.
    xpj::Value* data = open->document.root.find("data");
    const bool impls = data && stock_load_impls(*data, open->source_data); // read again from the WAV files, as the stock app does
    const bool loaded = data && xpj::stock_load(*data);
    const bool defaults = blank && data && stock_defaults_into(*data); // a new project: the settings' Project Defaults
    if (upgraded || loaded || defaults || impls) l.bytes = mpc_file_bytes(xpj::write(open->document));
    auto project = std::make_unique<Project>();
    auto patterns = std::make_unique<PatternBank>();
    MpcImport report;
    l.error = import_mpc_project(l.bytes, source, *project, *patterns, report, &open->map, stock_steps());
    l.bytes.clear();
    if (!l.error.empty()) { // why: in the log
        std::fprintf(stderr, "melodee: %s: %s\n", l.path.c_str(), l.error.c_str());
        l.note = "Not read"; l.note_glyph = ui::Icon::Warn;
        return;
    }
    if (stock_sequencer()) stock_sequence_defaults(*project, *patterns, open->map); // a sequence not made yet, as the stock app shows it
    if (source != l.path) // read from the temp project: named after the project it stands for, untitled when none
        std::snprintf(project->name, sizeof(project->name), "%s", fs::path(l.path).stem().string().c_str());
    std::array<std::vector<uint8_t>, max_plugins> states; // a card VST2 effect's state, for its plug-in to open with
    for (auto& [entry, state] : report.plugin_states) if (entry < max_plugins) states[entry] = std::move(state);
    l.bytes = save_project(*project, *patterns, &states);
    open->baseline = l.bytes;
    l.empty_pads = stock_empty_pads(open->map);
    l.stock = true;
    l.serial = open->serial = ++stock_serial;
    if (report.missing) { l.note = std::to_string(report.missing) + " samples missing"; l.note_glyph = ui::Icon::Wav; }
    stock_open = std::move(open);
}

// The name a WAV file put on a pad takes in the open MPC project, as the stock app names one it loads onto a pad (core
// mpc_sample_name; reference/session-1/FINDINGS.md in sample-purist): its own name, numbered when the temp project's
// data folder, where the stock app copies it, has a file of that name. Kept for the file while the project is open, so
// each background save and SAVE name it alike. A file of the project's own (in its data folder or the temp project's)
// keeps its name.
std::string ProjectStore::stock_sample_name(const std::string& path) {
    const fs::path file(path);
    const std::string stem = file.stem().string(), folder = file.parent_path().string();
    if (!stock_open) return stem;
    if (folder == temp_data || folder == stock_open->source_data) return stem;
    if (auto found = stock_open->names.find(path); found != stock_open->names.end()) return found->second;
    std::vector<std::string> taken; // lower case, without ".wav": files there, and names given since
    std::error_code error;
    for (const std::string& dir : {std::string(temp_data), stock_open->source_data})
        if (!dir.empty())
            for (const auto& item : fs::directory_iterator(dir, error))
                if (lower(item.path().extension().string()) == ".wav") taken.push_back(lower(item.path().stem().string()));
    for (const auto& [from, name] : stock_open->names) taken.push_back(lower(name));
    std::string name = mpc_sample_name(stem, [&](const std::string& n) { return std::find(taken.begin(), taken.end(), lower(n)) != taken.end(); });
    if (name.empty()) name = stem;
    stock_open->names[path] = name;
    return name;
}

// Issue 90: each sample copied into the project's folder, unless its copy there is as new as it; a chop written this
// save into its copy once made. A file there no slot names is taken out by prune_samples(), as the stock app's Save
// leaves its data folder, but only once the project's file is written (task 8F: the file as it was may still name it).
bool ProjectStore::collect_samples(const Request& r) {
    const fs::path folder(project_samples_folder(r.path));
    std::error_code error;
    const bool made = !fs::exists(folder, error);
    std::filesystem::create_directories(folder, error);
    if (error) { publish_message("Could not copy the samples"); return false; }
    if (made) std::ofstream(folder / samples_folder_mark); // Melodee's own: files no slot names may go
    unsigned failed = 0;
    const bool ours = samples_folder_made(folder.string());
    for (const auto& c : r.collect) {
        if (c.from == c.to) continue;
        std::error_code e;
        bool there = fs::exists(c.to, e);
        if (there && r.replace) { // the replaced project's, whatever its time: never played as this one's
            if (!ours) { ++failed; continue; } // in a folder made by hand: left alone
            if (!fs::exists(c.from, e)) { fs::remove(c.to, e); there = false; }
        } else if (there) { // its copy is as new as it: stays
            std::error_code a, b;
            const auto source = fs::last_write_time(c.from, a), copy = fs::last_write_time(c.to, b);
            if (!a && !b && source <= copy) continue;
        }
        if (!fs::exists(c.from, e)) { if (!there) ++failed; continue; } // gone: an older copy still plays
        const auto part = c.to + ".part";
        if (!copy_sample(c.from, part)) { fs::remove(part, e); ++failed; continue; }
        fs::rename(part, c.to, e);
        if (e) { fs::remove(part, e); ++failed; continue; }
        for (const auto& [to, chop] : r.chops)
            if (to == c.to) write_mpc_slices(to, chop);
    }
    for (const auto& [to, chop] : r.chops) { // a chop changed on a sample whose copy stayed: into the copy too
        bool copied = false;
        for (const auto& c : r.collect) copied |= c.to == to && c.from != c.to;
        if (!copied) write_mpc_slices(to, chop);
    }
    if (failed) { publish_message(std::to_string(failed) + (failed == 1 ? " sample" : " samples") + " not copied"); return false; }
    return true;
}

// The files a save's project no longer names taken out of its samples folder, once its file is written (task 8F: a
// save the card refuses leaves the file as it was, which may still name them).
void ProjectStore::prune_samples(const Request& r) {
    const fs::path folder(project_samples_folder(r.path));
    std::error_code error;
    if (!samples_folder_made(folder.string())) return; // a folder of that name made by hand: nothing taken out
    std::vector<fs::path> going;
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        std::error_code e;
        if (!entry.is_regular_file(e) || entry.path().extension() == ".part" || entry.path().filename() == samples_folder_mark) continue;
        bool kept = false;
        for (const auto& c : r.collect) kept |= fs::path(c.to) == entry.path();
        if (!kept) going.push_back(entry.path());
    }
    for (const auto& path : going) { std::error_code e; fs::remove(path, e); }
}

// SAVE on the MPC project open as itself: what changed since it was read (or last saved) written into its text,
// beside it, then put in place, and its data folder as the stock app leaves it after a Save: exactly the samples the
// project lists, each as "<name>.wav" (a file no sample is listed for goes). False (and a message) when it could not be.
bool ProjectStore::save_stock(const Request& r) {
    if (!stock_open) { publish_message("Could not save: no MPC project open"); return false; }
    std::error_code error;
    const fs::path to(r.path), data = to.parent_path() / (to.stem().string() + "_[ProjectData]");
    // Another project of that name: the stock app writes over it (its name red on the Save sheet); not until
    // Purist's sheet shows that.
    if (stock_open->path != r.path && fs::exists(to, error)) { publish_message("A project has that name"); return false; }
    auto before = std::make_unique<Project>();
    auto before_patterns = std::make_unique<PatternBank>();
    auto after = std::make_unique<Project>();
    auto after_patterns = std::make_unique<PatternBank>();
    std::array<std::vector<uint8_t>, max_plugins> states; // the plug-ins' states now (a card VST2 effect's for its insert)
    if (!load_project(stock_open->baseline, *before, *before_patterns).empty() || !load_project(r.bytes, *after, *after_patterns, nullptr, &states).empty()) {
        publish_message("Could not save");
        return false;
    }
    xpj::Document document = stock_open->document;
    MpcProjectMap map = stock_open->map;
    MpcSave report;
    auto frames = [](const std::string& path) {
        WavReader reader;
        return reader.open(path, 6 * 3600).empty() ? reader.frames() : 0u;
    };
    save_into_mpc_project(document, map, *before, *before_patterns, *after, *after_patterns, report, frames,
                          [this](const std::string& path) { return stock_sample_name(path); }, stock_new_sequence_bpm(), wav_seconds, &states);
    if (!fs::is_directory(data, error) && std::filesystem::create_directories(data, error)) fs::permissions(data, fs::perms(0755), error);
    error.clear();
    // Every sample the project lists, in its data folder under the name the list gives it: a WAV file put on a pad
    // from where it was, else the project's own copy (its data folder before, or the temp project's).
    std::vector<std::string> listed;
    if (const auto* list = document.root.find("data") ? document.root.find("data")->find("samples") : nullptr)
        for (const auto& entry : list->items)
            if (const auto* name = entry.find("path"); name && name->is_string() && !name->text.empty()) listed.push_back(name->text);
    for (const auto& name : listed) {
        if (fs::is_regular_file(data / name, error)) continue;
        fs::path source;
        for (const auto& c : report.copy) if (lower(c.name) == lower(name) && fs::is_regular_file(c.from, error)) source = c.from;
        if (source.empty()) source = file_in(stock_open->source_data, name);
        if (source.empty()) source = file_in(temp_data, name);
        if (source.empty()) continue; // not found anywhere: listed, as it was
        if (!copy_sample(source, data / name)) publish_message("Could not copy " + name);
    }
    stock_midi_into(document);
    const auto bytes = mpc_file_bytes(xpj::write(document));
    if (!write_whole(r.path, bytes.data(), bytes.size(), true)) { stock_refusal = refuse_save(r, bytes.size()); return false; }
    // What the project no longer lists leaves its folder, as the stock app's Save leaves it: files only, and never one
    // a layer names, nor any when the file has no samples list.
    stock_open->document = std::move(document);
    std::vector<std::string> keep = mpc_layer_files(stock_open->document);
    keep.insert(keep.end(), listed.begin(), listed.end());
    for (auto& name : keep) name = lower(fs::path(name).filename().string());
    std::vector<fs::path> going;
    const auto* data_value = stock_open->document.root.find("data");
    if (data_value && data_value->find("samples") && data_value->find("samples")->is_array())
        for (const auto& item : fs::directory_iterator(data, error)) {
            const std::string name = lower(item.path().filename().string());
            if (item.is_regular_file(error) && std::find(keep.begin(), keep.end(), name) == keep.end()) going.push_back(item.path());
        }
    for (const auto& path : going) fs::remove(path, error);
    error.clear();
    stock_open->map = std::move(map);
    stock_open->baseline = r.bytes;
    stock_open->path = r.path;
    stock_open->source_data = data.string();
    // The temp project is the project as saved, standing for its file, with each of its samples.
    std::vector<MpcSave::Copy> into_temp;
    for (const auto& name : listed)
        if (fs::is_regular_file(data / name, error)) into_temp.push_back({(data / name).string(), name});
    write_temp(stock_open->document, {}, into_temp);
    if (report.left_out) publish_message("Saved; " + std::to_string(report.left_out) + " changes have no place in an MPC project yet");
    return true;
}

// An .xpj loaded: opened as itself and the temp project made from it, as the stock app's Load (its data folder copied
// in); held instead, under stock_projects, while samples its layers name are not in its data folder, until the app
// answers as the stock app asks ("Sample not found", ABORT or RESOLVE: settle_missing()).
void ProjectStore::open_stock(LoadedProject* l, bool ask) {
    if (app_profile().stock_projects && ask) {
        xpj::Document document;
        if (xpj::parse(mpc_file_text(l->bytes), document).empty()) {
            std::error_code error;
            const std::string folder = data_folder_of(l->path);
            for (const auto& file : mpc_layer_files(document))
                if (!fs::is_regular_file(fs::path(folder) / fs::path(file).filename(), error)) l->missing.push_back(file);
        }
        if (!l->missing.empty()) {
            held = {l->path, std::move(l->bytes), l->missing, l->load};
            l->bytes.clear();
            l->stock = true;
            if (!loaded.push(l)) { delete l; held = {}; }
            return;
        }
    }
    load_stock(*l);
    if (l->stock && stock_open) write_temp(stock_open->document, data_folder_of(l->path), {}); // as the stock app does on Load
    if (!loaded.push(l)) delete l;
}

void ProjectStore::run(Request& r) {
    std::error_code error;
    switch (r.kind) {
    case Request::Kind::List:
        folder = r.path;
        break;
    case Request::Kind::SaveCopy: case Request::Kind::Save: {
        if (r.kind == Request::Kind::Save && stock_project_path(r.path)) {
            stock_refusal = SaveRefusal::Unknown;
            if (!save_stock(r)) { // refused: said why (a name taken, nothing open, the card)
                if (r.number) end_save(r.number, stock_refusal);
                return;
            }
            scanned.erase(r.path);
            remember(r.path);
            saved.fetch_add(1, std::memory_order_release);
            if (r.number) end_save(r.number, SaveRefusal::None);
            break;
        }
        // Write beside it, then put it in place, so a pulled card never leaves half a project.
        std::filesystem::create_directories(fs::path(r.path).parent_path(), error);
        // Issue 90: its samples copied in first; one that cannot be: the project names the files where they are.
        // One with none of its own over another project (issue 183): that one's samples go.
        const bool clears = r.replace && samples_folder_made(project_samples_folder(r.path));
        const bool collects = !r.collect.empty() || clears;
        const bool collected = !collects || collect_samples(r);
        const auto& bytes = collected || r.linked.empty() ? r.bytes : r.linked;
        if (!write_whole(r.path, bytes.data(), bytes.size(), true)) { // the file as it was
            const SaveRefusal why = refuse_save(r, bytes.size());
            if (r.number) end_save(r.number, why);
            return;
        }
        error.clear();
        if (collects && collected) prune_samples(r); // what it no longer names, now its file is there
        scanned.erase(r.path); // read again whatever its time says: a card's clock steps two seconds at a time
        if (r.kind == Request::Kind::SaveCopy) break; // not the open project: nothing to resume, no save counted
        if (!r.from.empty() && r.from != r.path) copy_prints(r.from, r.path); // Save As (freeze plan F2d)
        remember(r.path); // only the open project is saved, and before the count moves, so a leave after it keeps it
        saved.fetch_add(1, std::memory_order_release);
        if (r.number) end_save(r.number, SaveRefusal::None);
        break;
    }
    case Request::Kind::NewStock: {
        auto* l = new LoadedProject {{}, {}, app_profile().blank_project ? app_profile().blank_project() : std::vector<uint8_t> {}, false, {}, {}, card_of(root)};
        if (l->bytes.empty()) { l->error = l->note = "No blank project"; l->note_glyph = ui::Icon::Warn; }
        else load_stock(*l, {}, true); // with the stock settings' Project Defaults, as its New Project
        if (l->stock && stock_open) write_temp(stock_open->document, {}, {}, true); // as the stock app's New Project: no file
        if (!loaded.push(l)) delete l;
        return;
    }
    case Request::Kind::SaveTemp: {
        const bool written = [&] {
            if (!stock_open || r.serial != stock_open->serial) return true; // made from another project than the one open: nothing to keep
            auto before = std::make_unique<Project>();
            auto before_patterns = std::make_unique<PatternBank>();
            auto after = std::make_unique<Project>();
            auto after_patterns = std::make_unique<PatternBank>();
            std::array<std::vector<uint8_t>, max_plugins> states;
            if (!load_project(stock_open->baseline, *before, *before_patterns).empty() || !load_project(r.bytes, *after, *after_patterns, nullptr, &states).empty())
                return false;
            xpj::Document document = stock_open->document; // the project's own text and map stay for SAVE
            MpcProjectMap map = stock_open->map;
            MpcSave report;
            save_into_mpc_project(document, map, *before, *before_patterns, *after, *after_patterns, report, [](const std::string& path) {
                WavReader reader;
                return reader.open(path, 6 * 3600).empty() ? reader.frames() : 0u;
            }, [this](const std::string& path) { return stock_sample_name(path); }, stock_new_sequence_bpm(), wav_seconds, &states);
            return write_temp(document, {}, report.copy);
        }();
        saved.fetch_add(1, std::memory_order_release);
        const SaveRefusal why = written ? SaveRefusal::None : refuse_save(r, r.bytes.size()); // an exit or an update waiting on it hears so (task 8F)
        if (r.number) end_save(r.number, why);
        return;
    }
    case Request::Kind::ExportMpc3: case Request::Kind::ExportLive:
        start_export(r);
        return;
    case Request::Kind::Relink:
        start_relink(r);
        return;
    case Request::Kind::Load: {
        auto* l = new LoadedProject {r.path, {}, read_file(r.path), false, {}, {}, card_of(root)};
        l->load = r.serial;
        held = {}; // a Load still waiting on its missing samples is dropped: this one asks instead (it ends that one too)
        if (l->bytes.empty()) l->error = "Could not read";
        else if (stock_project_path(r.path)) { open_stock(l); return; }
        else if (is_mpc_project(r.path) || is_drum_program(r.path)) import_mpc(*l, root);
        if (!loaded.push(l)) delete l;
        return;
    }
    case Request::Kind::Settle: { // the answer to "Sample not found": RESOLVE opens it without them, ABORT drops it
        HeldLoad load = std::move(held);
        held = {};
        if (load.path.empty() || !r.serial) return;
        xpj::Document document;
        if (!xpj::parse(mpc_file_text(load.bytes), document).empty()) { // not opened after all: that load ends so
            auto* l = new LoadedProject {load.path, "Could not read", {}, false, {}, {}, card_of(root)};
            l->load = load.load;
            if (!loaded.push(l)) delete l;
            return;
        }
        drop_mpc_samples(document, load.missing);
        auto* l = new LoadedProject {load.path, {}, mpc_file_bytes(xpj::write(document)), false, {}, {}, card_of(root)};
        l->load = load.load;
        open_stock(l, false); // answered: opened as it is now
        return;
    }
    case Request::Kind::Duplicate: {
        auto base = fs::path(r.path).stem().string();
        auto target = free_path(base);
        if (project_list_folder(folder) && fs::path(r.path).string().rfind(root + "/", 0) == 0) { // from STARRED or RECENT: beside it
            for (unsigned n = 1; n < 1000; ++n) {
                target = (fs::path(r.path).parent_path() / (base + " copy" + (n == 1 ? std::string() : " " + std::to_string(n)) + extension)).string();
                if (!taken(target)) break;
            }
        }
        if (!target.empty()) { fs::copy_file(r.path, target, error); carry_loops(r.path, target, true); }
        if (!target.empty() && r.pad >= 0) keep_pad(target, r.pad, true); // onto the pad asked for, if free
        break;
    }
    case Request::Kind::Star:
        star_toggle(starred, r.path);
        list_write("StarredProjects.txt", starred);
        break;
    case Request::Kind::Unlist:
        if (r.from == starred_projects) { list_remove(starred, r.path); list_write("StarredProjects.txt", starred); }
        else { list_remove(recent, r.path); list_write("RecentProjects.txt", recent); }
        break;
    case Request::Kind::Pad: // a new project's pad, after its first save: not when that save was refused (no file)
        if (fs::exists(r.path, error)) keep_pad(r.path, r.pad, true);
        break;
    case Request::Kind::Remove:
        if (overview_in_use()) keep_pad(r.path, -1);
        fs::remove(r.path, error);
        for (const char* tail : project_folders) // a samples folder only when Melodee made it (shell/project_samples.h)
            if (std::strcmp(tail, " Samples") || samples_folder_made(folder_of(r.path, tail).string())) fs::remove_all(folder_of(r.path, tail), error);
        lists_moved(r.path, {});
        break;
    case Request::Kind::Find:
        find_all(r.serial != 0);
        return; // the folder in view is as it was
    case Request::Kind::NewFolder: {
        auto dir = write_dir(root, folder);
        fs::create_directories(dir, error);
        for (unsigned n = 1; n < 1000; ++n)
            if (!fs::exists(dir + "/Folder " + std::to_string(n), error)) { fs::create_directory(dir + "/Folder " + std::to_string(n), error); break; }
        break;
    }
    case Request::Kind::OpenAtStart:
        start = start == r.path ? std::string() : r.path; // again on the same project: no longer
        write_settings(error);
        break;
    case Request::Kind::Opened:
        remember(r.path);
        break;
    case Request::Kind::Settings: {
        if (r.mount_id != 0 && r.mount_id != mount_id_) return;
        std::string cleaned;
        bool ignored = false;
        strip_usb_host_boot_lines(r.path, cleaned, ignored);
        pending_settings_ = std::move(cleaned);
        has_pending_settings_ = true;
        if (write_settings_text(pending_settings_, error)) {
            settings = pending_settings_;
            has_pending_settings_ = false;
            pending_settings_.clear();
            const uint64_t ok = settings_ok_.fetch_add(1, std::memory_order_release) + 1;
            std::lock_guard<std::mutex> guard(lock);
            known.settings = known_settings_with_boot(settings, card_usb_host_boot_);
            known.settings_saves_ok = ok;
        } else {
            publish_message(error ? error.message() : "Settings not saved");
            const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
            std::lock_guard<std::mutex> guard(lock);
            known.settings_write_errors = errs;
            return;
        }
        break;
    }
    case Request::Kind::ClearUsbHostBoot: {
        if (r.mount_id != 0 && r.mount_id != mount_id_) return;
        const std::string path = (fs::path(root).parent_path() / "settings").string();
        if (!clear_usb_host_boot_file(path)) {
            publish_message("Settings not saved");
            const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
            std::lock_guard<std::mutex> guard(lock);
            known.settings_write_errors = errs;
            return;
        }
        card_usb_host_boot_ = false;
        std::string cleaned;
        bool ignored = false;
        strip_usb_host_boot_lines(settings, cleaned, ignored);
        settings = std::move(cleaned);
        if (has_pending_settings_) {
            strip_usb_host_boot_lines(pending_settings_, cleaned, ignored);
            pending_settings_ = std::move(cleaned);
        }
        const uint64_t sgen = settings_gen_.fetch_add(1, std::memory_order_release) + 1;
        const uint64_t ok = settings_ok_.fetch_add(1, std::memory_order_release) + 1;
        std::lock_guard<std::mutex> guard(lock);
        known.usb_host_boot = false;
        known.settings = known_settings_with_boot(settings, false);
        known.settings_gen = sgen;
        known.settings_saves_ok = ok;
        return;
    }
    case Request::Kind::Rename: {
        std::string name(r.bytes.begin(), r.bytes.end());
        auto target = fs::path(r.path).parent_path() / (name + extension);
        if (fs::exists(target, error)) { publish_message("A project has that name"); return; }
        fs::rename(r.path, target, error);
        if (error) { publish_message("Could not rename"); return; }
        if (const auto pads = read_pads(fs::path(r.path).parent_path()); overview_in_use() && pads.count(fs::path(r.path).filename().string())) { // its pad kept
            const int pad = pads.at(fs::path(r.path).filename().string());
            keep_pad(r.path, -1);
            keep_pad(target, pad, true);
        }
        carry_loops(r.path, target, false);
        lists_moved(r.path, target.string());
        if (start == r.path) { start = target.string(); write_settings(error); }
        if (last == r.path) remember(target.string());
        moved(r.path, target.string());
        break;
    }
    case Request::Kind::Move: {
        auto dir = fs::path(root) / std::string(r.bytes.begin(), r.bytes.end());
        auto stem = fs::path(r.path).stem().string();
        if (fs::path(r.path).parent_path() == dir) break; // already there
        fs::path target;
        for (unsigned n = 1; n < 1000; ++n) {
            target = dir / (stem + (n == 1 ? std::string() : " " + std::to_string(n)) + extension);
            if (!fs::exists(target, error)) break;
        }
        fs::rename(r.path, target, error);
        if (error) { publish_message("Could not move"); return; }
        if (overview_in_use()) keep_pad(r.path, -1); // the folder it went to gives it a pad as it is listed
        carry_loops(r.path, target, false);
        lists_moved(r.path, target.string());
        if (start == r.path) { start = target.string(); write_settings(error); }
        if (last == r.path) remember(target.string());
        moved(r.path, target.string());
        break;
    }
    case Request::Kind::Usage: { // the usage log's lines, added to its file (no card: they go)
        if (own.empty()) break;
        auto dir = fs::path(own) / "Usage";
        fs::create_directories(dir, error);
        std::ofstream file(dir / r.path, std::ios::binary | std::ios::app);
        file.write(reinterpret_cast<const char*>(r.bytes.data()), std::streamsize(r.bytes.size()));
        break;
    }
    case Request::Kind::SaveSound: {
        auto dir = fs::path(root).parent_path() / "Sounds";
        fs::create_directories(dir, error);
        auto path = (dir / (r.path + ".mlds")).string(), temporary = path + ".new";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(r.bytes.data()), std::streamsize(r.bytes.size()));
            if (!file) { publish_message("Could not save the sound"); fs::remove(temporary, error); return; }
        }
        fs::rename(temporary, path, error);
        if (error) { publish_message("Could not save the sound"); return; }
        scan_sounds();
        break;
    }
    }
    if (error) publish_message(error.message());
    scan();
}

void ProjectStore::remember(const std::string& path) {
    if (path == last) return;
    last = path;
    if (!path.empty() && !app_profile().stock_projects) { // issue 182: opened, or saved under a name of its own
        recent_add(recent, path);
        list_write("RecentProjects.txt", recent);
    }
    std::error_code error;
    write_settings(error);
}

// The stock app's temp project (stock_projects): `document` as its text, the file it stands for (the open project's
// own, none while it has no file), and its samples: every file of `copy_all_from` (a project just loaded), or an empty
// folder (`start_again`: NEW), else the samples already there and those in `copy` (put on pads since).
bool ProjectStore::write_temp(xpj::Document& document, const std::string& copy_all_from, const std::vector<MpcSave::Copy>& copy,
                              bool start_again) {
    std::error_code error;
    std::filesystem::create_directories(temp_data, error);
    error.clear();
    const bool fresh = !stock_open || stock_open->path.empty();
    if (!copy_all_from.empty() || start_again) { // another project, or a new one: the folder starts again
        for (const auto& item : fs::directory_iterator(temp_data, error)) fs::remove_all(item.path(), error);
        error.clear();
    }
    if (!copy_all_from.empty()) // as the stock app's Load copies them: 0644
        for (const auto& item : fs::directory_iterator(copy_all_from, error)) {
            if (item.is_regular_file(error)) copy_sample(item.path(), fs::path(temp_data) / item.path().filename());
            error.clear();
        }
    for (const auto& c : copy) { // as the stock app copies a sample loaded onto a pad: under its name there, 0644
        const fs::path target = fs::path(temp_data) / c.name;
        if (!fs::exists(target, error) && fs::path(c.from) != target) copy_sample(c.from, target);
        error.clear();
    }
    // Written only when its text changed: a setting, a page or an undo back to where it was leaves the files alone.
    stock_midi_into(document);
    const std::string text = xpj::write(document);
    bool written = true;
    if (mpc_file_text(read_file(temp_file)) != text) {
        const auto bytes = mpc_file_bytes(text);
        written = write_whole(temp_file, bytes.data(), bytes.size());
    }
    if (start_again) fs::permissions(temp_file, fs::perms(0755), error); // the stock app's New Project writes a new one, 0755
    error.clear();
    if (!fresh) {
        const std::string link = fs::path(stock_open->path).stem().string() + "\r\n" + stock_open->path; // as the stock app writes it
        const auto was = read_file(temp_link);
        if (std::string(was.begin(), was.end()) != link) written = write_whole(temp_link, link.data(), link.size()) && written;
    } else {
        fs::remove(temp_link, error); // the stock app's New Project leaves none
    }
    return written;
}

uint32_t ProjectStore::save_temp(std::vector<uint8_t> bytes, uint32_t serial) {
    auto* request = new Request {Request::Kind::SaveTemp, {}, std::move(bytes)};
    request->serial = serial;
    const uint32_t number = request->number = ++save_number;
    push(request);
    return number;
}

void ProjectStore::lists_read() {
    starred.clear(); recent.clear();
    if (own.empty() || app_profile().stock_projects) return;
    auto read = [&](const char* name, size_t most) {
        const auto bytes = read_file((fs::path(own) / name).string());
        return list_read(std::string(bytes.begin(), bytes.end()), card_of(root), most);
    };
    starred = read("StarredProjects.txt", starred_max);
    recent = read("RecentProjects.txt", recent_max);
    if (recent.empty() && !last.empty()) recent.push_back(last); // a card from before the list: the project last open
}

void ProjectStore::list_write(const char* name, const std::vector<std::string>& paths) {
    if (own.empty()) return;
    std::error_code error;
    fs::create_directories(own, error);
    const std::string text = list_text(paths, card_of(root));
    if (!write_whole((fs::path(own) / name).string(), text.data(), text.size(), true)) publish_message("Could not save the list");
}

void ProjectStore::lists_moved(const std::string& from, const std::string& to) {
    for (auto* list : {&starred, &recent}) {
        if (std::find(list->begin(), list->end(), from) == list->end()) continue;
        if (to.empty()) list_remove(*list, from);
        else { list_remove(*list, to); std::replace(list->begin(), list->end(), from, to); }
        list_write(list == &starred ? "StarredProjects.txt" : "RecentProjects.txt", *list);
    }
}

bool ProjectStore::write_settings_text(const std::string& candidate, std::error_code& error) {
    if (root.empty()) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
        return false;
    }
    if (app_profile().stock_projects) return write_stock_settings(candidate);
    const fs::path dir = fs::path(root).parent_path();
    fs::create_directories(dir, error);
    if (error) return false;
    std::string text;
    if (!start.empty()) text += "start=" + start + '\n';
    if (!last.empty()) text += "last=" + last + '\n';
    text += candidate;
    if (card_usb_host_boot_) {
        if (!text.empty() && text.back() != '\n') text.push_back('\n');
        text += "usb_host_boot=1\n";
    }
    // Only when its text changed: a row that is not kept (USB HOST) saves with each press what is there already.
    const std::string path = (dir / "settings").string();
    const auto was = read_file(path);
    if (std::string(was.begin(), was.end()) != text) return write_whole(path, text.data(), text.size(), true);
    return true;
}

void ProjectStore::write_settings(std::error_code& error) {
    const std::string& candidate = has_pending_settings_ ? pending_settings_ : settings;
    if (write_settings_text(candidate, error)) {
        if (has_pending_settings_) {
            settings = pending_settings_;
            has_pending_settings_ = false;
            pending_settings_.clear();
        }
        const uint64_t ok = settings_ok_.fetch_add(1, std::memory_order_release) + 1;
        std::lock_guard<std::mutex> guard(lock);
        known.settings = known_settings_with_boot(settings, card_usb_host_boot_);
        known.settings_saves_ok = ok;
    } else {
        const uint64_t errs = settings_errs_.fetch_add(1, std::memory_order_release) + 1;
        std::lock_guard<std::mutex> guard(lock);
        known.settings_write_errors = errs;
    }
}

// FIND's list: names and dates alone, no file is opened. Folders the list hides are left out, and those deeper than
// Move to folder goes.
void ProjectStore::find_all(bool internal) {
    constexpr size_t most = 4000;
    std::vector<ProjectFound> out;
    std::function<void(const fs::path&, const std::string&, unsigned)> walk = [&](const fs::path& at, const std::string& key, unsigned depth) {
        std::error_code error;
        for (const auto& item : fs::directory_iterator(at, error)) {
            if (out.size() >= most) return;
            if (dot_name(item.path())) continue;
            const std::string path = item.path().string(), name = item.path().filename().string();
            if (item.is_directory(error)) {
                if (depth >= 5 || is_hidden_folder(item.path(), extension) || melodee_own_folder(item.path(), app_profile().card_folder)) continue;
                walk(item.path(), key.empty() ? name : key + "/" + name, depth + 1);
            } else if (item.path().extension() == extension || is_mpc_project(path)) {
                out.push_back({path, key, item.path().stem().string(), int64_t(fs::last_write_time(item.path(), error).time_since_epoch().count())});
            }
        }
    };
    if (internal) {
        walk(internal_projects(), internal_folder, 1);
        for (const auto& extra : internal_extras) walk(extra.path, std::string(internal_folder) + "/" + extra.name, 1);
    } else if (!root.empty()) {
        walk(root, "", 1);
        walk(stock_projects(root), stock_folder, 1);
    }
    std::lock_guard<std::mutex> guard(lock);
    found = std::move(out);
    found_ready = true;
}

// The folder in view: its folders first, then its projects, newest first.
void ProjectStore::scan() {
    std::vector<ProjectEntry> entries;
    std::error_code error;
    // A project's row, its file at `e.path`; false for any other file.
    auto file_entry = [&](ProjectEntry& e) {
        const fs::path file(e.path);
        e.name = file.stem().string();
        e.starred = std::find(starred.begin(), starred.end(), e.path) != starred.end();
        if (file.extension() == extension) {
            e.modified = int64_t(fs::last_write_time(file, error).time_since_epoch().count());
            // Its size in tracks and its tempo, read from the file itself: once while its time and size stand,
            // not again for every save, setting or usage line written beside it.
            const uint64_t bytes = uint64_t(fs::file_size(file, error));
            auto& known_file = scanned[e.path];
            if (!known_file.ok || known_file.modified != e.modified || known_file.bytes != bytes) {
                known_file = {e.modified, bytes, 0, 0, false};
                auto project = std::make_unique<Project>();
                auto patterns = std::make_unique<PatternBank>();
                if (load_project(read_file(e.path), *project, *patterns).empty()) {
                    known_file.tracks = project->used_tracks(); known_file.tempo = project->tempo; known_file.ok = true;
                }
            }
            if (known_file.ok) { e.tracks = known_file.tracks; e.tempo = known_file.tempo; }
            return true;
        }
        if (!is_mpc_project(e.path)) return false;
        e.modified = int64_t(fs::last_write_time(file, error).time_since_epoch().count()); // read only when opened: 10 MB of JSON
        return true;
    };
    auto dir = folder_dir(root, folder);
    if (project_list_folder(folder)) { // issue 182: the files there are of STARRED or RECENT, in its order
        for (const auto& path : folder == starred_projects ? starred : recent) {
            std::error_code e;
            if (!fs::is_regular_file(path, e)) continue;
            ProjectEntry entry;
            entry.path = path;
            if (file_entry(entry)) entries.push_back(std::move(entry));
        }
    } else if (!dir.empty() && fs::is_directory(dir, error)) {
        for (const auto& item : fs::directory_iterator(dir, error)) {
            if (dot_name(item.path())) continue;
            ProjectEntry e;
            e.path = item.path().string();
            e.name = item.path().stem().string();
            if (item.is_directory(error)) {
                if (is_hidden_folder(item.path(), extension)) continue; // a project's loops or samples
                if (on_card_top(folder) && skip_on_card(item.path())) continue;
                if (melodee_own_folder(item.path(), app_profile().card_folder)) continue; // Melodee/Cache, Melodee/Crashes
                e.kind = ProjectEntry::Kind::Folder;
                e.projects = projects_in(item.path(), extension);
            } else if (!file_entry(e)) {
                continue;
            }
            entries.push_back(std::move(e));
        }
        if (folder == internal_folder)
            for (const auto& extra : internal_extras) {
                if (!fs::is_directory(extra.path, error)) continue;
                ProjectEntry e;
                e.kind = ProjectEntry::Kind::Folder;
                e.name = extra.name;
                e.path = extra.path;
                e.projects = projects_in(e.path, extension);
                entries.push_back(std::move(e));
            }
        if (folder.empty() && fs::is_directory(stock_projects(root), error)) { // its projects may all be in folders
            ProjectEntry e;
            e.kind = ProjectEntry::Kind::Folder;
            e.name = stock_folder;
            e.path = stock_projects(root);
            e.projects = projects_in(e.path, extension);
            entries.push_back(std::move(e));
        }
        std::sort(entries.begin(), entries.end(), [](const ProjectEntry& a, const ProjectEntry& b) {
            if (a.kind != b.kind) return a.kind == ProjectEntry::Kind::Folder;
            return a.kind == ProjectEntry::Kind::Folder ? a.name < b.name : a.modified > b.modified;
        });
        // The Set Overview's pads: each entry keeps its own; one new to the folder takes the first free pad, oldest
        // first, and the file is written again (not in the stock app's folders, read only: there in memory alone; nor
        // before the Set Overview is in use, use_overview()).
        auto pads = read_pads(dir);
        bool changed = false;
        for (auto& e : entries) if (auto at = pads.find(fs::path(e.path).filename().string()); at != pads.end()) e.pad = at->second;
        for (auto at = pads.begin(); at != pads.end();) { // files gone from the folder let their pads go
            bool there = false;
            for (const auto& e : entries) there |= fs::path(e.path).filename().string() == at->first;
            if (there) ++at; else { at = pads.erase(at); changed = true; }
        }
        for (size_t n = entries.size(); n-- > 0;) {
            auto& e = entries[n];
            if (e.pad >= 0) continue;
            e.pad = free_pad_of(pads);
            pads[fs::path(e.path).filename().string()] = e.pad;
            changed = true;
        }
        if (changed && overview_in_use() && !in_stock(folder) && !on_internal(folder) && !on_card_top(folder)) write_pads(dir, pads);
    }
    if (has_project_lists(folder) && !root.empty() && !app_profile().stock_projects) { // issue 182: after the pads, which they take none of
        ProjectEntry stars, last_open;
        stars.kind = last_open.kind = ProjectEntry::Kind::Folder;
        stars.name = "STARRED"; stars.path = starred_projects; stars.list = 1; stars.projects = unsigned(starred.size());
        last_open.name = "RECENT"; last_open.path = recent_projects; last_open.list = 2; last_open.projects = unsigned(recent.size());
        entries.insert(entries.begin(), {stars, last_open});
    }
    // Every folder under the root, for Move to folder (four deep at most).
    std::vector<std::string> folders;
    if (!root.empty()) {
        std::function<void(const fs::path&, const std::string&, unsigned)> walk = [&](const fs::path& at, const std::string& rel, unsigned depth) {
            for (const auto& item : fs::directory_iterator(at, error)) {
                if (dot_name(item.path()) || !item.is_directory(error) || folders.size() >= 128 || is_hidden_folder(item.path(), extension)) continue;
                auto name = rel.empty() ? item.path().filename().string() : rel + "/" + item.path().filename().string();
                folders.push_back(name);
                if (depth < 4) walk(item.path(), name, depth + 1);
            }
        };
        walk(root, "", 1);
        std::sort(folders.begin(), folders.end());
    }
    std::lock_guard<std::mutex> guard(lock);
    known.root = root; known.folder = folder; known.start = start;
    known.entries = std::move(entries);
    known.folders = std::move(folders);
    known.saves = saved.load();
    changes.fetch_add(1, std::memory_order_release);
}

const char* stock_temp_data() { return temp_data; }
std::string mpc_data_folder(const std::string& project) { return data_folder_of(project); }

} // namespace melodee
