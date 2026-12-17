// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Set Overview (shell/set_overview.h).
#include "melodee/shell/set_overview.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/context.h"
#include "melodee/shell/new_track.h"
#include <algorithm>
#include <cstdio>

namespace melodee {

namespace {
ProjectStore::View view_of(const Context& c) {
    ProjectStore::View v;
    if (c.store) c.store->view(v);
    return v;
}
int picked(const Context& c) { return c.ui.overview_pick; }
unsigned page_first(const Context& c) { return unsigned(c.ui.overview_page) * overview_pads; }
std::string folder_of(const std::string& relative, const std::string& name) { return relative.empty() ? name : relative + "/" + name; }

// The ways out of the Overview that leave the open project (UiState::overview_way).
enum class Way : int8_t { Open, Play, New };

// The track button's track, in the project now open (Stage's new-track sheet where it is empty).
void select(Context& c, int track) {
    if (track < 0) return;
    c.select_track(unsigned(track) % track_count);
    if (!c.track().used()) offer_new_track(c);
}

// The way out, gone on with: the open project saved first, or asked about (its yes). `path` and `name` the project to
// open (Open, Play); `pad` the one picked, which a new project takes at its first save. A project loaded comes on the
// track it was saved on, so the track button selects only in a new one.
void go(Context& c, Way way, const std::string& path, const std::string& name, int pad, int track, bool kit = false) {
    if (way == Way::New) {
        c.start_new_project(kit, false); // saved first already, or left as it was saved (asked)
        c.ui.overview_new = int16_t(pad);
        c.open(PageId::Stage);
        select(c, track);
        return;
    }
    if (c.store) {
        if (path.size() > 4 && !path.compare(path.size() - 4, 4, ".xpj")) c.notice(ui::Icon::Folder, "Opening " + notice_name(name)); // the MPC's own
        c.store->load(path);
    }
    if (way == Way::Play) { c.ui.overview_pick = int16_t(pad); c.ui.overview_play = true; return; } // the Overview stays
    c.open(PageId::Stage);
}

// Every way out that leaves the open project for another (`e`) or a new one (Back, a track button, Play), as the Project
// list's LOAD and NEW: saved first where autosave is on; its question first where the changes would go (Autosave Off, no
// file yet) or the save came late (a plug-in busy), the Overview staying under it until it is answered.
void leave(Context& c, Way way, const ProjectEntry* e, int track) {
    const int pad = c.ui.overview_pick;
    const bool loses = leaving_loses_changes(c.ui.settings.autosave, c.dirty, c.project_path);
    if (!loses && c.save_before_leaving()) { go(c, way, e ? e->path : std::string(), e ? e->name : std::string(), pad, track); return; }
    const int target = loses && c.project_path.empty() ? 2 : 3; // never saved; or left as it was last saved
    if (way == Way::New) ask(c, UiState::Ask::NewProject, target);
    else {
        c.load_asked = e->path;
        std::snprintf(c.ui.ask_name.data(), c.ui.ask_name.size(), "%s", e->name.c_str());
        ask(c, UiState::Ask::LoadLoses, target);
    }
    c.ui.overview_way = int8_t(way);
    c.ui.overview_way_pad = int16_t(pad);
    c.ui.overview_way_track = int8_t(track);
}
} // namespace

const ProjectEntry* overview_entry(const ProjectStore::View& v, int pad) {
    if (pad < 0) return nullptr;
    for (const auto& e : v.entries) if (e.pad == pad) return &e;
    return nullptr;
}

void overview_open(Context& c) {
    if (project_list_folder(c.project_folder)) c.project_folder.clear(); // STARRED and RECENT have no pads
    if (c.store) { c.store->use_overview(); c.store->list(c.project_folder); } // its pads kept from now on
    const auto v = view_of(c);
    c.ui.overview_asks = -1;
    c.ui.overview_pick = -1;
    c.ui.overview_play = false; // a Play whose project never came in plays nothing now
    for (const auto& e : v.entries) // a folder just gone into is listed later: the last one's pads are not its own
        if (v.folder == c.project_folder && e.kind == ProjectEntry::Kind::Project && e.path == c.project_path) c.ui.overview_pick = int16_t(e.pad);
    if (c.ui.overview_pick >= 0) c.ui.overview_page = uint16_t(unsigned(c.ui.overview_pick) / overview_pads);
    if (c.ui.page != PageId::Overview) c.open(PageId::Overview);
}

void overview_pick(Context& c, unsigned pad) {
    c.ui.overview_pick = int16_t(page_first(c) + pad % overview_pads);
    c.ui.overview_asks = -1;
    c.ui.overview_play = false;
    const auto v = view_of(c);
    const auto* e = overview_entry(v, c.ui.overview_pick);
    c.notice(ui::Icon::Folder, e ? notice_name(e->name) : std::string("Empty pad"));
}

void overview_wheel(Context& c, int delta) {
    const auto v = view_of(c);
    std::vector<int> pads;
    for (const auto& e : v.entries) if (e.pad >= 0) pads.push_back(e.pad);
    if (pads.empty()) return;
    std::sort(pads.begin(), pads.end());
    const int at = picked(c);
    int next = -1;
    if (delta > 0) { for (int p : pads) if (p > at) { next = p; break; } }
    else for (auto p = pads.rbegin(); p != pads.rend(); ++p) if (*p < at || at < 0) { next = *p; break; }
    if (next < 0) next = delta > 0 ? pads.back() : pads.front();
    c.ui.overview_pick = int16_t(next);
    c.ui.overview_page = uint16_t(unsigned(next) / overview_pads);
    c.ui.overview_asks = -1;
    c.ui.overview_play = false; // another picked, as a pad picks it: Play's project, still on its way, not played
    if (const auto* e = overview_entry(v, next)) c.notice(ui::Icon::Folder, notice_name(e->name));
}

void overview_page_step(Context& c, int way) {
    const auto v = view_of(c);
    int last = 0;
    for (const auto& e : v.entries) last = std::max(last, e.pad);
    const int pages = last / int(overview_pads) + 2; // a page past the last for new ones
    c.ui.overview_page = uint16_t(std::clamp(int(c.ui.overview_page) + way, 0, pages - 1));
    c.ui.overview_asks = -1;
    c.notice(ui::Icon::Pads, "Pads " + std::to_string(page_first(c) + 1) + "-" + std::to_string(page_first(c) + overview_pads));
}

void overview_enter(Context& c, int track) {
    const auto v = view_of(c);
    const auto* e = overview_entry(v, picked(c));
    c.ui.overview_asks = -1;
    if (e && e->kind == ProjectEntry::Kind::Folder) { // in, as the Project list goes in
        c.project_folder = folder_of(v.folder, e->name);
        c.ui.overview_page = 0;
        overview_open(c);
        return;
    }
    if (e && e->path != c.project_path && c.ui.overview_play) { // Play's, on its way (yes given): opened on Play, not played
        c.ui.overview_play = false;
        c.open(PageId::Stage);
        return;
    }
    if (e && e->path != c.project_path && c.store) { leave(c, Way::Open, e, track); return; } // another project
    if (e || picked(c) < 0) { c.open(PageId::Stage); select(c, track); return; } // the open one, or nothing picked: Back
    leave(c, Way::New, nullptr, track); // an empty pad: a new project, on that pad from its first save
}

void overview_options(Context& c) {
    const auto v = view_of(c);
    const auto* e = overview_entry(v, picked(c));
    if (!e) { c.notice(ui::Icon::Ban, "Empty pad"); return; }
    if (e->kind == ProjectEntry::Kind::Folder) { overview_enter(c); return; }
    auto sorted = v; // the entry's row in the Project list's order
    sort_projects(sorted, c.ui.settings.project_sort);
    const auto& rows = sorted.entries;
    unsigned index = 0;
    while (index < rows.size() && rows[index].path != e->path) ++index;
    c.open(PageId::Project);
    c.ui.project_list = true;
    c.ui.project_cursor = uint16_t(1 + index); // row 0 is SD card access
    c.ui.sheet_open = true;
    c.ui.sheet_row = 0;
}

void overview_copy(Context& c, unsigned from, unsigned to) {
    const auto v = view_of(c);
    const int a = int(page_first(c) + from % overview_pads), b = int(page_first(c) + to % overview_pads);
    const auto* e = overview_entry(v, a);
    if (!e || e->kind != ProjectEntry::Kind::Project || !c.store) { c.notice(ui::Icon::Ban, "No project"); return; }
    if (overview_entry(v, b)) { c.notice(ui::Icon::Ban, "Pad taken"); return; }
    c.store->duplicate(e->path, b);
    c.store->list(c.project_folder);
    c.notice(ui::Icon::Copy, "Copied " + notice_name(e->name));
}

void overview_delete(Context& c, unsigned pad) {
    const auto v = view_of(c);
    const int at = int(page_first(c) + pad % overview_pads);
    const auto* e = overview_entry(v, at);
    if (!e || e->kind != ProjectEntry::Kind::Project) { c.notice(ui::Icon::Ban, "No project"); return; }
    if (c.ui.overview_asks != at) { c.ui.overview_asks = int16_t(at); c.notice(ui::Icon::Trash, "Delete " + notice_name(e->name) + "? Again"); return; }
    if (!c.store) return;
    c.store->remove(e->path);
    if (e->path == c.project_path) c.project_path.clear(); // still open, but no longer on the card
    c.ui.overview_asks = -1;
    c.store->list(c.project_folder);
    c.notice(ui::Icon::Trash, "Deleted " + notice_name(e->name));
}

void overview_confirm(Context& c) {
    if (c.ui.overview_asks < 0) { overview_options(c); return; }
    const int at = c.ui.overview_asks;
    c.ui.overview_page = uint16_t(unsigned(at) / overview_pads);
    overview_delete(c, unsigned(at) % overview_pads);
}

void overview_volume(Context& c, int delta) {
    for (unsigned t = 0; t < track_count; ++t) {
        auto& track = c.project.tracks[t];
        if (!track.used()) continue;
        track.mix.level = uint8_t(std::clamp(int(track.mix.level) + delta, 0, 127));
        c.send(Command {Command::Type::Level, uint8_t(t), 0, 0, int16_t(track.mix.level)});
    }
    c.dirty = true;
}

void overview_preview(Context& c) {
    const auto v = view_of(c);
    const auto* e = overview_entry(v, picked(c));
    if (!e || e->kind != ProjectEntry::Kind::Project || e->path == c.project_path || !c.store) { // the open one: Play, Stop
        if (c.host.playing()) c.stop(); else c.play();
        return;
    }
    if (c.ui.overview_play) return; // on its way already (yes given): played once it is in, not asked about again
    leave(c, Way::Play, e, -1);
}

void overview_tick(Context& c) {
    auto& ui = c.ui;
    if (ui.overview_way == int8_t(Way::Play) && ui.page != PageId::Overview && ui.ask == UiState::Ask::LoadLoses) {
        ui.overview_way = -1; // Play's question, the Overview closed: its yes could not play there, so No
        ui.ask = UiState::Ask::None;
        c.load_asked.clear();
    }
    if (!c.ui.overview_play || c.ui.loading) return;
    const auto v = view_of(c);
    const auto* e = overview_entry(v, picked(c));
    if (!e || e->path != c.project_path) return; // still on its way
    c.ui.overview_play = false;
    if (!c.host.playing()) c.play();
}

bool overview_yes(Context& c, UiState::Ask kind, bool kit) {
    auto& ui = c.ui;
    const int way = ui.overview_way;
    if (way < 0 || kind != (Way(way) == Way::New ? UiState::Ask::NewProject : UiState::Ask::LoadLoses)) return false; // not its question
    ui.overview_way = -1;
    const std::string path = std::move(c.load_asked);
    c.load_asked.clear();
    if (Way(way) == Way::Play && ui.page != PageId::Overview) return true; // the Overview closed: it cannot play there, No
    go(c, Way(way), path, ui.ask_name.data(), ui.overview_way_pad, ui.overview_way_track, kit);
    return true;
}

} // namespace melodee
