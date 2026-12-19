// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// PROJECT (Shift + Pad 16): the open project's three jobs as tiles under
// the keys: B1 SAVE AS (the Name sheet, then a file of its own; the project
// saves itself in the background, shell/autosave.h; Autosave off: B1 SAVE,
// Shift + B1 SAVE AS), B2 OPEN (the list), B3
// NEW (asks first, as the MPC does). The wheel moves the highlight across
// the three, Push presses it (SAVE AS first). Settings and About are Shift + Pad 8's.
// The list behind OPEN: projects are files on the SD card, as many as it
// holds, in folders; SD card access at the top lends the card to a computer
// (pages/card_access_page.cpp). Each row a glyph first and its facts last.
// The wheel moves; Push or B3 opens: a folder goes in (B1 or Shift + Push
// comes back out; at the top up into the card's own folders, read only, and
// at the card's top back to the tiles), a project's sheet opens
// its jobs as cards, the likely one first and lit (Save on the open one, Load
// on another; the wheel moves, Push does it, B1 back): on the open one Save, Save as new, Rename, Duplicate,
// Move to folder, New folder here, Open at start, Delete; on another Load,
// Load kit (its pads and samples onto the selected track, no patterns) and
// the same. Delete asks once more. Save as new and Rename open the Name
// sheet; Move to folder opens a picker of every folder (the wheel picks,
// Push or B3 moves, B1 backs out). K1 jumps, K2 sorts. Shift + B3 stars a project; STARRED and RECENT lead the
// projects' own folder and the card's top (issue 182). B2 picks the drive:
// the card, or the internal one (the stock app's projects, its Autosave and
// the factory Demos and Kits, read only: Load and Load kit).
#include "melodee/shell/app_profile.h"
#include "melodee/pages/common.h"
#include "melodee/pages/project_sheet.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/shell/device_places.h"
#include "melodee/shell/key_pick.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/widgets.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace melodee {
namespace {
using namespace ui;
constexpr unsigned visible = list_rows;
const juce::Colour& amber = colour::amber; // the palette in use, set each frame (a copy keeps the first palette's)

enum Action { Load, Save, SaveAsNew, Rename, Duplicate, MoveTo, NewFolder, OpenAtStart, Delete, LoadKit, Revert };

// The sheet's rows for an entry: the open project's, or another's with Load first. REVERT (issue 18) on the open
// one while it has a file and changes since it was saved: the file opened again, the changes left behind.
// In STARRED and RECENT (`listed`) there is no folder to make a new one in.
unsigned actions(bool open, std::array<Action, 9>& out, bool mpc, bool revert, bool listed) {
    if (mpc) { out[0] = Load; out[1] = LoadKit; return 2; } // the MPC's own file is only ever read
    unsigned n = 8;
    if (open && revert) { out = {Save, Revert, SaveAsNew, Rename, Duplicate, MoveTo, NewFolder, OpenAtStart, Delete}; n = 9; }
    else if (open) out = {Save, SaveAsNew, Rename, Duplicate, MoveTo, NewFolder, OpenAtStart, Delete};
    else out = {Load, LoadKit, Duplicate, Rename, MoveTo, NewFolder, OpenAtStart, Delete};
    return listed ? unsigned(std::remove(out.begin(), out.begin() + n, NewFolder) - out.begin()) : n;
}
// Whether the open project can go back to its file (REVERT on its sheet).
bool can_revert(bool dirty, const std::string& path) { return dirty && !path.empty(); }

// The card itself: Melodee/Projects' grandparent.
std::string card_dir(const ProjectStore::View& v) { return v.root.empty() ? std::string() : std::filesystem::path(v.root).parent_path().parent_path().string(); }

// The list's rows: SD card access at the top of every folder, then the folder's entries.
constexpr unsigned first_entry = 1;
unsigned first_row(const std::string& folder) { return first_entry + (has_project_lists(folder) ? 2 : 0); } // under STARRED and RECENT (issue 182)
const ProjectEntry* entry_at(const ProjectStore::View& v, unsigned row) {
    return row >= first_entry && row - first_entry < v.entries.size() ? &v.entries[row - first_entry] : nullptr;
}
// SD card access (parity phase 10b), at the top, as the MPC's Project menu ends with it.
bool on_card(unsigned row) { return row == 0; }

// Move to folder: where a project can go (the top, then every folder by
// name), all but the folder it is in.
std::vector<std::string> destinations(const ProjectStore::View& v, const std::string& path) {
    std::string here = std::filesystem::path(path).parent_path().string(), top = v.root;
    std::string rel = here.size() > top.size() ? here.substr(top.size() + 1) : std::string();
    std::vector<std::string> out;
    if (!rel.empty()) out.push_back("");
    for (const auto& f : v.folders) if (f != rel) out.push_back(f);
    return out;
}

juce::String free_text(uint64_t bytes) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f GB", bytes / 1e9);
    return text;
}

juce::String count_text(unsigned n, const char* one, const char* many) { return juce::String(n) + " " + (n == 1 ? one : many); }

// The three jobs as tiles under the keys.
void draw_tiles(Paint& p, const Snapshot& s, const ProjectStore::View& v) {
    Header h = header_of(s);
    if (v.root.empty()) h.left.push_back(pill(Icon::Card, "NO CARD", amber));
    else if (s.dirty) h.left.push_back(pill(Icon::Rec, "UNSAVED", amber)); // until the background save a moment later (shell/autosave.h)
    else if (!s.project_path.empty()) h.left.push_back(pill(Icon::Check, "SAVED", colour::play));
    h.right.push_back(label(s.project.name));
    unsigned pick = s.ui.project_pick % 3; // the wheel's tile, raised; Push presses its key
    // B1 saves the project to its file (SAVE AS while it has none), Shift + B1 SAVE AS, with Autosave on or off (D5-A;
    // issue 63). Shift + B2: Autosave on or off, here beside the saves (step 8; Settings keeps the value).
    const bool saved = !s.project_path.empty(), by_hand = saved && !s.ui.shift;
    const bool autosave = s.ui.shift; // Shift held: B2 is Autosave's
    SoftKeys keys {{saved ? "SAVE" : "SAVE AS", "OPEN", "NEW"}, -1, colour::text};
    keys.glyphs = {Icon::Save, Icon::Folder, Icon::Plus};
    SoftKeys shift {{"SAVE AS", "AUTOSAVE", "NEW"}, -1, colour::text};
    keys.bright = shift.bright = uint8_t(1u << pick);
    shift.glyphs = {Icon::Save, own_marks() ? Icon::None : Icon::Check, Icon::Plus};
    if (own_marks()) { shift.toggles = 2; shift.lit = s.ui.settings.autosave ? 2 : 0; }
    frame(p, s, key_rows(s, std::move(keys), std::move(shift)), h);
    unsigned projects = 0;
    for (const auto& e : v.entries) projects += e.kind == ProjectEntry::Kind::Project;
    juce::String fresh = !s.dirty ? juce::String() : s.project_path.empty() ? juce::String("CHANGES LOST")
                       : saves_by_hand(s.ui.settings.autosave, s.project_path) ? juce::String("DISCARDS") : juce::String("SAVES FIRST");
    key_tiles(p, {by_hand ? word_sub_tile(Icon::Save, "SAVE", s.dirty ? "UNSAVED" : "SAVED", pick == 0)
                          : word_sub_tile(Icon::Save, "SAVE AS", "NEW NAME", pick == 0),
                  autosave ? word_sub_tile(Icon::Check, "AUTOSAVE", s.ui.settings.autosave ? "ON" : "OFF", pick == 1)
                           : word_sub_tile(Icon::Folder, "OPEN", v.root.empty() ? juce::String("NO CARD") : count_text(projects, "PROJECT", "PROJECTS"), pick == 1),
                  word_sub_tile(Icon::Plus, "NEW", fresh, pick == 2)});
}

// One row of the list: a glyph, the name, its facts at the right edge.
void draw_row(Paint& p, const Snapshot& s, const ProjectStore::View& v, unsigned n, float y, bool current) {
    float x = zone::pad, w = zone::width - 2 * zone::pad, cy = y + list_row_h / 2, right = x + w - 8;
    if (current) { p.fill(x, y, w, list_row_h, colour::raised, 3); p.fill(x, y, 2.5f, list_row_h, colour::text, 1); }
    auto glyph_c = current ? colour::text : colour::mid;
    auto facts = plain(colour::mid, type::small, Weight::SemiBold);
    float tx = x + 28;
    if (on_card(n)) { // the card, to a computer over USB-C
        icon(p, Icon::Card, x + 10, cy - 6, 12, glyph_c, 1.4f);
        float fw = p.width("USB-C", caps_text(colour::mid));
        p.text("USB-C", right - fw, y, fw + 1, list_row_h, caps_text(colour::mid));
        icon(p, Icon::Usb, right - fw - 14, cy - 5, 10, colour::mid, 1.5f);
        p.text("SD card access", tx, y, right - fw - 20 - tx, list_row_h, plain(current ? colour::text : colour::sec, type::list, Weight::Regular));
        return;
    }
    const auto* e = entry_at(v, n);
    if (!e) return;
    bool open = e->kind == ProjectEntry::Kind::Project && e->path == s.project_path;
    if (e->kind == ProjectEntry::Kind::Folder) {
        icon(p, e->list == 1 ? Icon::Star : e->list == 2 ? Icon::Clock : Icon::Folder, x + 10, cy - 6, 12, glyph_c, 1.4f);
        icon(p, Icon::ChevronRight, right - 10, cy - 5, 10, colour::dim, 1.6f);
        juce::String count(e->projects);
        float cw = p.width(count, facts);
        p.text(count, right - 14 - cw, y, cw + 1, list_row_h, facts);
        right -= 20 + cw;
    } else {
        icon(p, Icon::File, x + 10, cy - 6, 12, glyph_c, 1.4f);
        if (open) { // the one open: OPEN, after a dot while it has changes the card has not
            auto chip_style = caps_text(colour::bg);
            float cw = p.width("OPEN", chip_style) + 8;
            right -= cw;
            p.fill(right, cy - 7.5f, cw, 15, colour::text, 3);
            p.text("OPEN", right, cy - 7.5f, cw, 15, chip_style, juce::Justification::centred);
            if (s.dirty) { right -= 9; p.circle(right + 2, cy, 2.5f, amber); }
            right -= 6;
        } else {
            const bool listed = project_list_folder(v.folder); // there: the folder it is in, when not the projects' own
            const std::string in = listed && std::filesystem::path(e->path).parent_path() != std::filesystem::path(v.root) ? list_where(e->path) : std::string();
            juce::String meta = !in.empty() ? juce::String::fromUTF8(in.c_str()) : e->mpc() ? juce::String("MPC")
                              : count_text(e->tracks, "track", "tracks") + juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(e->tempo / 10) + " BPM";
            float mw = p.width(meta, facts);
            p.text(meta, right - mw, y, mw + 1, list_row_h, facts);
            right -= mw + 8;
        }
        if (e->starred && v.folder != starred_projects) { star(p, right - 5.5f, cy, 5.5f, current ? colour::text : colour::mid); right -= 19; } // on STARRED every row is
    }
    auto name = plain(current || open ? colour::text : colour::sec, type::list, current ? Weight::Medium : Weight::Regular);
    p.text(e->name, tx, y, right - tx, list_row_h, p.fit(e->name, name, right - tx, type::floor));
}

void draw(Paint& p, const Snapshot& s) {
    auto v = s.projects;
    sort_projects(v, s.ui.settings.project_sort);
    if (!s.ui.project_list) { draw_tiles(p, s, v); return; }
    Header h = header_of(s);
    const bool inside = on_internal(s.project_folder);
    juce::String where = inside ? "INTERNAL" + juce::String(s.project_folder.substr(std::strlen(internal_folder))).replace("/", " / ")
                       : v.root.empty() ? juce::String("NO CARD")
                       : s.project_folder == starred_projects ? juce::String("STARRED") : s.project_folder == recent_projects ? juce::String("RECENT")
                       : on_card_top(s.project_folder) ? "SD" + juce::String(s.project_folder.substr(std::strlen(card_folder))).replace("/", " / ")
                       : s.project_folder.rfind("MPC Sample", 0) == 0 ? "SD / MPC PROJECTS" + juce::String(s.project_folder.substr(10)).replace("/", " / ")
                       : "SD / PROJECTS" + (s.project_folder.empty() ? juce::String() : " / " + juce::String(s.project_folder));
    h.left.push_back(pill(where));
    if (v.free_bytes) h.right.push_back(pill(Icon::Card, free_text(v.free_bytes)));
    bool sheet = s.ui.sheet_open;
    unsigned count = project_rows(v.entries.size()), cursor = std::min<unsigned>(s.ui.project_cursor, std::max(count, 1u) - 1);
    const auto* in_hand = entry_at(v, cursor);
    if (s.ui.move_open) frame(p, s, SoftKeys {{"BACK", "", "MOVE"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}}.with_bright(2), h);
    else if (sheet) frame(p, s, {{"BACK", "", ""}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}, h); // the cards
    else {
        SoftKeys keys {{"BACK", inside ? "CARD" : "INTERNAL", "OPEN"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
        keys.bright = 4;
        keys.glyphs[1] = Icon::ArrowRight; // the other drive
        const bool lists = !app_profile().stock_projects, stars = lists && in_hand && in_hand->kind == ProjectEntry::Kind::Project; // issue 182: its LED says whether it is starred
        SoftKeys shift {{"BACK", "FIND", stars ? "STAR" : lists ? "" : "OPEN"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, lists ? KeyIcon::None : KeyIcon::Check}}; // issue 94
        if (!lists) shift.bright = 4;
        if (stars) { shift.bright = 4; shift.glyphs[2] = Icon::Star; shift.toggles = 4; shift.lit = in_hand->starred ? 4 : 0; }
        frame(p, s, key_rows(s, std::move(keys), std::move(shift)), h);
    }

    unsigned first = cursor < 3 ? 0 : std::min(cursor - 3, count > visible ? count - visible : 0);
    for (unsigned row = 0; row < visible && first + row < count; ++row)
        draw_row(p, s, v, first + row, zone::picture_y + 1 + row * (list_row_h + list_row_gap), first + row == cursor);
    if (!count) { // an empty folder, or no card
        icon(p, v.root.empty() && !inside ? Icon::Card : Icon::Folder, zone::width / 2.0f - 14, zone::picture_y + 50, 28, colour::dim, 1.4f);
        return;
    }
    if (s.ui.move_open) { // the folder picker over the list
        const auto* e = in_hand;
        if (!e) return;
        auto list = destinations(v, e->path);
        p.fill(0, zone::picture_y, zone::width, zone::picture_h, colour::bg); // nothing of the list shows beside the sheet
        p.dim_zone(zone::knobs_y, zone::knobs_h);
        float px = zone::pad + 6, pw = zone::width - 2 * zone::pad - 12, py = zone::picture_y + 3, ph = zone::picture_h - 6;
        p.fill(px, py, pw, ph, colour::surf, 6);
        juce::String move = "MOVE " + juce::String(e->name) + " TO";
        p.text(move, px + 9, py + 5, pw - 18, 12, p.fit(move, caps_text(colour::mid), pw - 18, type::floor));
        if (list.empty()) {
            icon(p, Icon::Folder, px + pw / 2 - 12, py + 40, 24, colour::dim, 1.4f); // nowhere else to go (New folder here makes one)
            return;
        }
        constexpr unsigned shown = 6;
        unsigned at = std::min<unsigned>(s.ui.move_cursor, unsigned(list.size()) - 1);
        unsigned from = at < shown / 2 ? 0 : std::min<unsigned>(at - shown / 2, list.size() > shown ? unsigned(list.size()) - shown : 0);
        for (unsigned r = 0; r < shown && from + r < list.size(); ++r) {
            unsigned n = from + r;
            float ry = py + 19 + r * 20, rx = px + 5, rw = pw - 10;
            bool on = n == at;
            if (on) { p.fill(rx, ry, rw, 19, colour::raised, 3); p.fill(rx, ry, 2.5f, 19, colour::text, 1); }
            icon(p, Icon::Folder, rx + 6, ry + 4, 11, on ? colour::text : colour::mid, 1.4f);
            juce::String name = list[n].empty() ? juce::String("Projects") : juce::String(list[n]).replace("/", juce::String::fromUTF8(" \xe2\x80\xba "));
            p.text(name, rx + 24, ry, rw - 30, 19, p.fit(name, plain(on ? colour::text : colour::sec, type::small, Weight::Medium), rw - 30, type::floor));
        }
        return;
    }
    if (!v.message.empty() && !sheet)
        p.text(v.message, zone::pad, zone::picture_y + 132, zone::width - 2 * zone::pad, 12, caps_text(colour::rec), juce::Justification::centredRight);

    if (sheet) {
        CardSheet m;
        if (project_sheet(s, m)) card_sheet(p, m);
    }
}

ProjectStore::View view_of(Context& c) {
    ProjectStore::View v;
    if (c.store) c.store->view(v);
    sort_projects(v, c.ui.settings.project_sort);
    c.ui.project_rows = uint16_t(project_rows(v.entries.size()));
    return v;
}

void close_sheet(Context& c) { c.ui.sheet_open = false; }

void act(Context& c, Action action) {
    auto v = view_of(c);
    const auto* e = entry_at(v, c.ui.project_cursor);
    if (!e || e->kind != ProjectEntry::Kind::Project || !c.store) return;
    // Delete and REVERT: undo can't bring back what they take, so the Ask sheet first (D1-A, one confirm style); its B3
    // does it (project_ask_yes). REVERT opens the file again, so it is asked as LOAD is, once no save of the project is
    // on its way (shell/ask.h leave_saved()): its yes never opens a file that save may yet leave older.
    if (action == Revert) {
        HeldLeave leave;
        leave.kind = UiState::Ask::RevertProject;
        leave.asks = HeldLeave::Asks::Always;
        leave.path = c.project_path;
        leave.name = e->name;
        leave_saved(c, leave);
        return;
    }
    if (action == Delete) {
        if (project_in_use(c, e->path)) { c.notice(ui::Icon::Ban, "In use"); return; } // its folders go with it (shell/delete_jobs.h)
        c.load_asked = e->path;
        std::snprintf(c.ui.ask_name.data(), c.ui.ask_name.size(), "%s", e->name.c_str());
        ask(c, UiState::Ask::DeleteProject, same_on_card(e->path, c.project_path)); // 1: the open one
        return;
    }
    switch (action) {
    case Load: {
        // As NEW: loaded once the open project's file is written (task 8F: held, shell/ask.h leave_saved()). With changes
        // it would lose (Autosave Off, or no file yet), late (a plug-in busy) or refused by the card: asked first, as
        // Delete is, once no save of it is on its way; its yes loads without the changes.
        HeldLeave leave;
        leave.kind = UiState::Ask::LoadLoses;
        leave.asks = HeldLeave::Asks::IfLost;
        leave.path = e->path;
        leave.name = e->name;
        if (!leave_saved(c, leave)) return;
        if (e->mpc()) c.notice(ui::Icon::Folder, "Opening " + notice_name(e->name));
        c.store->load(e->path);
        break;
    }
    case LoadKit: close_sheet(c); c.load_kit_file(e->path, e->name); return;
    case Save: c.save_project_to(e->path); break;
    case SaveAsNew: close_sheet(c); c.name_project(true); return;
    case Duplicate: c.store->duplicate(e->path); break;
    case NewFolder: c.store->new_folder(); break;
    case OpenAtStart: c.store->open_at_start(e->path); break;
    case Revert: case Delete: break; // asked first, above
    case Rename: close_sheet(c); c.rename_project(e->path, e->name); return;
    case MoveTo: close_sheet(c); c.ui.move_open = true; c.ui.move_cursor = 0; return;
    }
    close_sheet(c);
    c.store->list(c.project_folder);
}

// The sheet's job: the card lit (the likely one, first, as it opens).
void act(Context& c) {
    auto v = view_of(c);
    const auto* e = entry_at(v, c.ui.project_cursor);
    if (!e) return;
    bool open = e->path == c.project_path;
    std::array<Action, 9> list {};
    unsigned n = actions(open, list, e->mpc(), can_revert(c.dirty, c.project_path), project_list_folder(v.folder));
    act(c, list[c.ui.sheet_row % n]);
}

// The picker: Push or B3 moves the project there, B1 backs out.
void move_here(Context& c) {
    auto v = view_of(c);
    const auto* e = entry_at(v, c.ui.project_cursor);
    c.ui.move_open = false;
    if (!e || !c.store) return;
    auto list = destinations(v, e->path);
    if (list.empty()) return;
    c.store->move(e->path, list[std::min<size_t>(c.ui.move_cursor, list.size() - 1)]);
    c.store->list(c.project_folder);
}

void open_list(Context& c) {
    c.ui.project_list = true;
    if (!c.project_list_opened) { // the first time: the open project's folder, on it; with none on the card, its top
        c.project_list_opened = true;
        auto v = view_of(c);
        const std::string card = card_dir(v);
        if (!card.empty() && c.project_path.rfind(card + "/", 0) == 0) { // anywhere on the card
            c.project_folder = card_folder_of(card, v.root, std::filesystem::path(c.project_path).parent_path().string());
            c.project_row_path = c.project_path;
        } else if (!card.empty()) c.project_folder = card_folder;
    }
    if (c.store) c.store->list(c.project_folder); // else where it was left, on the same row
}

void wheel(Context& c, int delta) {
    if (!c.ui.project_list) { c.ui.project_pick = key_pick_turn(c.ui.project_pick, delta); return; } // the tiles: SAVE, OPEN, NEW
    if (c.ui.move_open) {
        auto v = view_of(c);
        const auto* e = entry_at(v, c.ui.project_cursor);
        size_t n = e ? destinations(v, e->path).size() : 0;
        c.ui.move_cursor = uint16_t(std::clamp<int>(c.ui.move_cursor + delta, 0, std::max(int(n) - 1, 0)));
        return;
    }
    if (c.ui.sheet_open) {
        auto v = view_of(c);
        const auto* e = entry_at(v, c.ui.project_cursor);
        std::array<Action, 9> list {};
        unsigned n = actions(e && e->path == c.project_path, list, e && e->mpc(), can_revert(c.dirty, c.project_path), project_list_folder(v.folder));
        c.ui.sheet_row = uint8_t(std::clamp<int>(c.ui.sheet_row + delta, 0, int(n) - 1));
        return;
    }
    auto v = view_of(c);
    c.ui.project_cursor = uint16_t(std::clamp<int>(c.ui.project_cursor + delta, 0, std::max(int(project_rows(v.entries.size())) - 1, 0)));
}

void open_row(Context& c) {
    auto v = view_of(c);
    if (on_card(c.ui.project_cursor)) { c.card_access(); return; }
    const auto* e = entry_at(v, c.ui.project_cursor);
    if (!e) return;
    if (e->list) { // STARRED, RECENT (issue 182)
        c.project_list_from = c.project_folder;
        c.project_folder = e->path;
        c.ui.project_cursor = first_entry;
        if (c.store) c.store->list(c.project_folder);
        return;
    }
    if (e->kind == ProjectEntry::Kind::Folder) {
        if (on_card_top(c.project_folder)) // Melodee/Projects and MPC-Sample/Projects are the list's own folders
            c.project_folder = card_folder_of(card_dir(v), v.root, card_dir(v) + c.project_folder.substr(std::strlen(card_folder)) + "/" + e->name);
        else c.project_folder = c.project_folder.empty() ? e->name : c.project_folder + "/" + e->name;
        c.ui.project_cursor = uint16_t(first_row(c.project_folder)); // on its first entry, not SD card access: a second Push must not lend the card
        if (c.store) c.store->list(c.project_folder);
        return;
    }
    c.ui.sheet_open = true; c.ui.sheet_row = 0; // the likely job (Save or Load) is the first card
}

void soft(Context& c, int key);

void push(Context& c) {
    if (!c.ui.project_list) { soft(c, c.ui.project_pick % 3); return; } // the tiles: Push presses the one the wheel lit
    if (c.ui.move_open) { move_here(c); return; }
    if (c.ui.sheet_open) { act(c); return; }
    open_row(c);
}

void soft(Context& c, int key) {
    if (!c.ui.project_list) { // SAVE, OPEN, NEW
        if (key == 0 && !c.project_path.empty() && !c.ui.shift) c.save_and_say(); // SAVE: to its file now (D5-A)
        else if (key == 0) c.name_project(true); // SAVE AS: the Name sheet, then a file of its own
        if (key == 1 && c.ui.shift) { // AUTOSAVE: on or off, kept in the settings (Settings::Autosave)
            c.ui.shift_used = true;
            c.change_setting(Settings::Autosave, 1);
            c.notice(ui::Icon::Save, c.ui.settings.autosave ? "Autosave on" : "Autosave off");
        } else if (key == 1) open_list(c);
        if (key == 2) c.ask_new_project(); // asks first, as the MPC does; the open one is saved first if it has a file
        return;
    }
    if (c.ui.move_open) {
        if (key == 0) c.ui.move_open = false;
        if (key == 2) move_here(c);
        return;
    }
    if (c.ui.sheet_open) { // the cards: B1 BACK; the wheel and Push do the rest
        if (key == 0) close_sheet(c);
        return;
    }
    if (key == 2 && c.ui.shift && !app_profile().stock_projects) { // STAR (issue 182), as the sample browser's
        c.ui.shift_used = true;
        auto v = view_of(c);
        const auto* e = entry_at(v, c.ui.project_cursor);
        if (!e || e->kind != ProjectEntry::Kind::Project) c.notice(ui::Icon::Ban, "Projects only");
        else if (c.store) c.store->star(e->path);
        return;
    }
    if (key == 2) { open_row(c); return; }
    if (key == 1 && c.ui.shift) { c.ui.shift_used = true; c.open_find(); return; } // FIND (shell/project_find.cpp)
    if (key == 1) { // the other drive: the card, or the internal one (as Samples' B2), where it was left
        bool inside = on_internal(c.project_folder);
        c.project_places[inside ? 1 : 0] = {c.project_folder, c.ui.project_cursor, true};
        const auto& back = c.project_places[inside ? 0 : 1];
        c.project_folder = back.set ? back.folder : std::string(inside ? card_folder : internal_folder); // the card: its top
        c.ui.project_cursor = uint16_t(back.set ? back.row : first_row(c.project_folder));
        c.project_row_path.clear();
        if (c.store) c.store->list(c.project_folder);
        return;
    }
    if (key != 0) return;
    if (project_folder_up(c)) return; // BACK: up a folder, or from the card's top back to the tiles
    c.ui.project_list = false;
}
} // namespace

bool project_folder_up(Context& c) {
    auto& f = c.project_folder;
    if (f == internal_folder || f == card_folder) return false;
    auto v = view_of(c);
    if (v.root.empty() && !on_internal(f)) return false;
    std::string up, from;
    if (project_list_folder(f)) { // STARRED, RECENT: where it was opened from, on its row
        up = c.project_list_from;
        from = f;
    } else if (f.empty() || f == "MPC Sample") { // the list's top and the MPC Sample folder: up into the card's own folders
        const std::string card = card_dir(v);
        auto dir = std::filesystem::path(f.empty() ? v.root : card + "/MPC-Sample/Projects");
        up = card_folder_of(card, "", dir.parent_path().string());
        from = dir.filename().string();
    } else {
        auto cut = f.find_last_of('/');
        from = cut == std::string::npos ? f : f.substr(cut + 1);
        up = cut == std::string::npos ? std::string() : f.substr(0, cut);
    }
    c.project_row_path = from; // on the folder it came out of
    f = up;
    c.ui.project_cursor = uint16_t(first_row(up)); // until project_listed() finds the folder it came out of
    if (c.store) c.store->list(f);
    return true;
}

void project_listed(Context& c) {
    if (!c.store) return;
    auto v = view_of(c);
    if (v.folder != c.project_folder) return; // the folder asked for has not listed yet
    if (const unsigned rows = project_rows(v.entries.size()); rows > first_entry && c.ui.project_cursor >= rows) c.ui.project_cursor = uint16_t(rows - 1);
    if (c.project_row_path.empty()) return;
    for (size_t n = 0; n < v.entries.size(); ++n)
        if (v.entries[n].path == c.project_row_path || (v.entries[n].kind == ProjectEntry::Kind::Folder && v.entries[n].name == c.project_row_path)) {
            c.ui.project_cursor = uint16_t(first_entry + n);
            if (c.project_sheet_due && c.ui.project_list && !c.ui.move_open) { c.ui.sheet_open = true; c.ui.sheet_row = 0; } // found by FIND: its jobs at once
            break;
        }
    c.project_sheet_due = false;
    c.project_row_path.clear();
}

// Erase tapped on the list (shell/erase_copy.h): the project under the cursor's sheet open on DELETE, and its question
// (as Push on DELETE). False on a folder, SD card access or the MPC's own file.
bool project_erase(Context& c) {
    if (!c.ui.project_list || c.ui.move_open) return false;
    auto v = view_of(c);
    const auto* e = entry_at(v, c.ui.project_cursor);
    if (!e || e->kind != ProjectEntry::Kind::Project) return false;
    if (project_list_folder(v.folder) && !c.ui.sheet_open) { // issue 182: off the list, the file kept
        if (c.store) c.store->unlist(v.folder, e->path);
        c.notice(ui::Icon::Minus, "Off the list");
        return true;
    }
    if (e->mpc()) return false;
    std::array<Action, 9> list {};
    unsigned n = actions(e->path == c.project_path, list, e->mpc(), can_revert(c.dirty, c.project_path), project_list_folder(v.folder)), row = n;
    for (unsigned k = 0; k < n; ++k) if (list[k] == Delete) row = k;
    if (row == n) return false;
    c.ui.sheet_open = true; c.ui.sheet_row = uint8_t(row); // CANCEL comes back to it
    act(c, Delete);
    return true;
}

// B3 on the Project list's questions (shell/ask.cpp): the project deleted, reverted to its file, or another loaded
// with the open one's changes left behind.
void project_ask_yes(Context& c, UiState::Ask kind) {
    const std::string path = std::move(c.load_asked);
    c.load_asked.clear();
    if (path.empty() || !c.store) return;
    if (kind == UiState::Ask::DeleteProject) {
        if (project_in_use(c, path)) { c.notice(ui::Icon::Ban, "In use"); return; } // taken up since the question
        c.store->remove(path);
        if (same_on_card(path, c.project_path)) c.file_gone(); // still open, but no longer on the card
    } else if (kind == UiState::Ask::RevertProject) {
        c.store->load(path); // switch_to() clears dirty
        c.notice(ui::Icon::Undo, "Reverted to saved");
    } else if (kind == UiState::Ask::LoadLoses) {
        if (path.size() > 4 && !path.compare(path.size() - 4, 4, ".xpj")) c.notice(ui::Icon::Folder, "Opening " + notice_name(c.ui.ask_name.data())); // the MPC's own
        c.store->load(path);
    } else return;
    close_sheet(c);
    c.store->list(c.project_folder);
}

// Shift + Erase on the list: the project under the cursor duplicated (DUPLICATE). False where there is none.
bool project_copy(Context& c) {
    if (!c.ui.project_list || c.ui.move_open) return false;
    auto v = view_of(c);
    const auto* e = entry_at(v, c.ui.project_cursor);
    if (!e || e->kind != ProjectEntry::Kind::Project || e->mpc()) return false;
    act(c, Duplicate);
    c.notice(ui::Icon::Copy, notice_name(e->name));
    return true;
}

const PageSpec project_page {draw, play_pad, wheel, push, soft, wheel}; // Minus / Plus move the list


ProjectStore::View sorted_projects(const Snapshot& s) {
    auto v = s.projects;
    sort_projects(v, s.ui.settings.project_sort);
    return v;
}

bool project_sheet(const Snapshot& s, ui::CardSheet& m) {
    using namespace ui;
    const auto v = sorted_projects(s);
    unsigned count = project_rows(v.entries.size()), cursor = std::min<unsigned>(s.ui.project_cursor, std::max(count, 1u) - 1);
    const auto* e = entry_at(v, cursor);
    if (!s.ui.sheet_open || !e || e->kind != ProjectEntry::Kind::Project) return false;
    const bool open_one = e->path == s.project_path, mpc = e->mpc();
    std::array<Action, 9> list {};
    unsigned n = actions(open_one, list, mpc, can_revert(s.dirty, s.project_path), project_list_folder(v.folder));
    m.chip = open_one ? "OPEN" : "PROJECT"; m.title = e->name;
    if (open_one && s.dirty) { m.detail = "UNSAVED"; m.detail_colour = amber; }
    else if (mpc && !app_profile().stock_projects) { m.detail = "OPENS AS A COPY"; m.detail_colour = colour::mid; } // an .xpj as itself: no copy
    for (unsigned k = 0; k < n; ++k) {
        bool start = v.start == e->path;
        switch (list[k]) {
        case Load: // the open project's changes are saved first, as NEW saves them; Autosave Off (issue 18) or no
                   // file yet: they are left behind, so it asks first
            m.items[k] = card_item(Icon::Folder, "LOAD", leaving_loses_changes(s.ui.settings.autosave, s.dirty, s.project_path) ? "CHANGES LOST"
                                   : saves_before_leaving(s.ui.settings.autosave, s.dirty, s.project_path) ? "SAVES FIRST" : "");
            break;
        case Revert: m.items[k] = card_item(Icon::Undo, "REVERT", "TO SAVED"); break;
        case LoadKit: m.items[k] = card_item(Icon::Pads, "LOAD KIT", "NO CLIPS"); break;
        case Save: m.items[k] = card_item(Icon::Save, "SAVE"); break;
        case SaveAsNew: m.items[k] = card_item(Icon::File, "SAVE AS NEW"); break;
        case Rename: m.items[k] = card_item(Icon::Keyboard, "RENAME"); break;
        case Duplicate: m.items[k] = card_item(Icon::Copy, "DUPLICATE"); break;
        case MoveTo: m.items[k] = card_item(Icon::ArrowRight, "MOVE TO FOLDER"); break;
        case NewFolder: m.items[k] = card_item(Icon::Plus, "NEW FOLDER HERE"); break;
        case OpenAtStart: m.items[k] = card_toggle(Icon::Flag, "OPEN AT START", start); break;
        case Delete: m.items[k] = card_item(Icon::Trash, "DELETE", "", false, true); break;
        }
    }
    m.count = n; m.current = s.ui.sheet_row % n;
    return true;
}

std::vector<std::string> project_destinations(const Snapshot& s) {
    const auto v = sorted_projects(s);
    unsigned count = project_rows(v.entries.size()), cursor = std::min<unsigned>(s.ui.project_cursor, std::max(count, 1u) - 1);
    const auto* e = entry_at(v, cursor);
    return e ? destinations(v, e->path) : std::vector<std::string> {};
}

} // namespace melodee
