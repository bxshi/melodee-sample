// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/delete_jobs.h"
#include "melodee/model/card_folders.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/context.h"
#include "melodee/shell/device_places.h"
#include "melodee/shell/project_samples.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/sample_lists.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace melodee {
namespace fs = std::filesystem;

namespace {
// The data folder that is an MPC 3 track's, program's or project's own; empty for any other file.
std::string owned_folder(const std::string& path) {
    const fs::path file(path);
    std::string kind = file.extension().string();
    for (auto& c : kind) c = char(std::tolower(static_cast<unsigned char>(c)));
    const char* tail = kind == ".xty" || kind == ".xtd" ? "_[TrackData]" : kind == ".xpm" ? "_[ProgramData]" : kind == ".xpj" ? "_[ProjectData]" : nullptr;
    return tail ? (file.parent_path() / (file.stem().string() + tail)).string() : std::string();
}

// A sample slot of the open project plays one of these paths, or something in one.
bool slot_plays(const Context& c, const std::vector<std::string>& paths) {
    for (const auto& ref : c.project.samples) {
        if (!ref.used()) continue;
        std::string file = ref.path;
        part_of_file(ref.path, &file); // "<file>#<pad>": a pad of a program (shell/sample_lists.h)
        for (const auto& path : paths) if (!path.empty() && within_on_card(file, path)) return true;
    }
    return false;
}
bool sample_in_use(const Context& c, const std::string& path) { return slot_plays(c, {path, owned_folder(path)}); }

bool plugin_in_use(const Context& c, const std::string& path) {
    for (const auto& ref : c.project.plugins)
        if (ref.used() && path_within(ref.path, path)) return true;
    return false;
}

void ask_delete(Context& c, const std::string& path, const std::string& name, DeleteWhat what) {
    c.delete_path = path;
    std::snprintf(c.ui.ask_name.data(), c.ui.ask_name.size(), "%s", name.c_str());
    ask(c, UiState::Ask::DeleteFile, int(what));
}
} // namespace

bool project_in_use(const Context& c, const std::string& path) {
    std::vector<std::string> folders;
    for (const char* tail : project_tails) folders.push_back(project_folder_of(path, tail).string());
    return slot_plays(c, folders);
}

bool samples_erase(Context& c) {
    if (!c.library) return false;
    const auto files = c.library->files();
    if (files.empty()) return false;
    const auto& file = files[std::min<size_t>(c.ui.files_cursor, files.size() - 1)]; // as the page draws the cursor
    if (file.list) return false; // STARRED and RECENT themselves stay
    if (list_folder(c.library->folder())) { c.library->unlist(file.path); return true; } // in a list: off it, the file kept
    const std::string card = c.library->card(), samples = samples_folder(card); // <card>/Melodee/Samples
    const std::string name = fs::path(file.path).filename().string();
    if (part_of_file(file.path)) { c.notice(ui::Icon::Ban, "Part of file"); return true; }
    const DevicePlace* place = path_within(file.path, card) ? nullptr : place_of(file.path); // off the card, in one of the device's
    if (place && (!place->writable || file.path == place->path)) { c.notice(ui::Icon::Ban, "Read only"); return true; }
    if (card.empty() || (!place && !path_within(file.path, card)) || file.path == card) { c.notice(ui::Icon::Ban, "Card files only"); return true; }
    if (fs::path(file.path).parent_path().string() == card) { c.notice(ui::Icon::Ban, "Card top folder"); return true; }
    // In Melodee's folder only what is in its Samples folder: the samples are the user's, the rest Melodee's.
    if (path_within(file.path, (fs::path(card) / "Melodee").string()) && (!path_within(file.path, samples) || file.path == samples)) {
        c.notice(ui::Icon::Ban, "Melodee folder");
        return true;
    }
    if (sample_in_use(c, file.path)) { c.notice(ui::Icon::Ban, "In use"); return true; }
    const bool program = !file.folder && !owned_folder(file.path).empty();
    ask_delete(c, file.path, name, file.folder && !file.presets ? DeleteWhat::Folder : program ? DeleteWhat::Program : DeleteWhat::File);
    return true;
}

bool plugins_erase(Context& c) {
    if (!c.plugins) return false;
    const auto view = c.plugins->view();
    if (view.looking) return true; // its rows are not there yet
    if (view.files.empty()) return false;
    const int row = c.plugin_row_seen(view.files, view.note_fx);
    if (row < 0) return true; // that row is gone
    const auto& file = view.files[size_t(row)];
    if (view.note_fx && file.marked) { // in the MIDI FX list by hand: off it, the file kept (as STARRED's)
        c.plugins->mark_note_fx(file, false);
        c.plugins->relist();
        c.notice(ui::Icon::Minus, "Off the list");
        return true;
    }
    if (!c.library) return false;
    if (view.root.empty() || !path_within(file.path, view.root) || file.path == view.root) { c.notice(ui::Icon::Ban, "Card plug-ins only"); return true; }
    if (file.path == view.folder || (view.note_fx && file.id)) { c.notice(ui::Icon::Ban, "Part of bundle"); return true; } // a bundle's plug-ins, listed
    if (plugin_in_use(c, file.path)) { c.notice(ui::Icon::Ban, "In use"); return true; }
    ask_delete(c, file.path, file.name.empty() ? fs::path(file.path).filename().string() : file.name,
               file.folder ? DeleteWhat::PluginFolder : DeleteWhat::Plugin);
    return true;
}

void delete_asked(Context& c) {
    if (!c.library || c.delete_path.empty()) return;
    const auto what = DeleteWhat(c.ui.ask_target);
    const bool plugin = what == DeleteWhat::Plugin || what == DeleteWhat::PluginFolder;
    // Asked again here: the project may have taken it up since the question.
    if (plugin ? plugin_in_use(c, c.delete_path) : sample_in_use(c, c.delete_path)) { c.notice(ui::Icon::Ban, "In use"); c.delete_path.clear(); return; }
    if (!plugin) { c.stop_preview(); c.library->preview({}); } // what was heard of it stops
    c.library->remove(c.delete_path);
    c.delete_path.clear();
}

void delete_tick(Context& c) {
    if (!c.library || !c.plugins) return;
    const unsigned done = c.library->removals();
    if (done == c.removals_seen) return;
    c.removals_seen = done;
    if (c.ui.page == PageId::Plugins) c.plugins->relist(); // its rows, without what went
}

} // namespace melodee
