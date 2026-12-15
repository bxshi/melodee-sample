// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The browsers and the lists on the Move, after melodee-move's LOAD screens (its docs/ui/rail.png): the rail says what
// is loaded where, the list fills the subject, the row the wheel is on inverted. Samples, Sounds, the plug-ins and a
// plug-in's presets, the projects and their file sheet, Settings, Workflow.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/pages.h"
#include "melodee/engine/engine_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/project_sheet.h"
#include "melodee/pages/settings_rows.h"
#include "melodee/plugin/preset_rows.h"
#include "melodee/shell/settings.h"
#include "melodee/shell/sound_list.h"
#include "melodee/shell/workflow.h"
#include <algorithm>

namespace melodee::move_screens {

namespace {
constexpr int full_h = 63; // a list down the whole subject: seven rows
}

// Samples: the folder's files and folders; the rail the pad they load onto.
void draw_samples(Screen& s, const Snapshot& snap) {
    const auto& t = snap.track();
    rail(s, "LOAD", t.engine == EngineKind::Sampler ? pad_label(t.last_pad) : number(snap.ui.track % track_count + 1), "SMP");
    if (knob_view(s, snap, "SMP")) return;
    std::vector<Row> rows;
    for (const auto& f : snap.files) {
        Row r;
        r.text = f.list ? f.name : name_case(f.name).toStdString();
        r.folder = f.folder || f.presets;
        r.mark = f.starred;
        if (f.list) r.right = f.where;
        else if (f.kit) r.right = "KIT";
        else if (f.instrument) r.right = "INST";
        else if (f.midi) r.right = "MIDI";
        rows.push_back(r);
    }
    if (rows.empty()) {
        title(s, snap.files_folder.empty() ? (snap.sample_root.empty() ? "No card" : "Samples") : snap.files_folder);
        s.label(body_x, 28, body_w, "NOTHING HERE", Align::Centre);
        return;
    }
    list(s, body_x, 0, body_w, full_h, rows, std::min<int>(snap.ui.files_cursor, int(rows.size()) - 1));
}

// Sounds: the track's engine's sounds (all, favourites, recent), the one loaded marked.
void draw_sounds(Screen& s, const Snapshot& snap) {
    const auto& t = snap.track();
    const auto& info = engine_info(t.engine);
    static const char* const filters[] {"ALL", "FAV", "NEW"};
    rail(s, "SND", number(snap.ui.track % track_count + 1), filters[snap.ui.sounds_filter % 3]);
    if (knob_view(s, snap, "SND")) return;
    std::array<uint16_t, max_listed> listed {};
    const unsigned count = sound_list(t, snap.ui, listed);
    if (!count) { title(s, info.name); s.label(body_x, 28, body_w, "NONE YET", Align::Centre); return; }
    std::vector<Row> rows;
    for (unsigned n = 0; n < count; ++n) {
        const unsigned sound = listed[n];
        const char* name = sound_name(info, sound, snap.own_sounds);
        Row r;
        r.text = name ? name_case(name).toStdString() : "Own sound " + number(int(sound - info.sound_count) + 1);
        r.mark = sound == t.preset;
        if (snap.ui.settings.favourite(unsigned(t.engine), sound)) r.right = "*";
        rows.push_back(r);
    }
    list(s, body_x, 0, body_w, full_h, rows, std::min<int>(snap.ui.sounds_cursor, int(count) - 1));
}

// The plug-ins on the card (the PLUG-INS picker): folders, then each plug-in with its format.
void draw_plugins(Screen& s, const Snapshot& snap) {
    const bool effect = snap.ui.plugin_target != UiState::PluginTarget::Instrument;
    rail(s, "LOAD", number(snap.ui.track % track_count + 1), effect ? "FX" : "SYN");
    if (knob_view(s, snap, "PLUG")) return;
    std::vector<Row> rows;
    for (const auto& f : snap.plugins.files) {
        Row r;
        r.text = f.name;
        r.folder = f.folder;
        r.dim = !f.folder && !f.why.empty();
        if (!f.folder) r.right = f.instrument == 1 ? "SYN" : f.instrument == 0 ? "FX" : "";
        rows.push_back(r);
    }
    if (rows.empty()) {
        title(s, "Plug-ins");
        s.label(body_x, 28, body_w, snap.plugins.looking ? "LOOKING" : snap.plugins.root.empty() ? "NO CARD" : "NONE ON THE CARD", Align::Centre);
        return;
    }
    list(s, body_x, 0, body_w, full_h, rows, std::min<int>(snap.ui.plugins_cursor, int(rows.size()) - 1));
}

// A plug-in's presets: the folder in view (its folders first), the one playing marked.
void draw_plugin_presets(Screen& s, const Snapshot& snap) {
    const auto& v = snap.presets;
    const std::string inside(snap.ui.presets_folder.data());
    const auto rows_in = preset_rows(v.list, inside, v.current);
    rail(s, "PRST", number(snap.ui.track % track_count + 1), number(int(v.list.size())));
    if (knob_view(s, snap, "PRST")) return;
    if (v.finding || (v.list.empty() && !v.loading)) {
        title(s, plugin_name(snap, snap.track().plugin).toStdString());
        s.label(body_x, 28, body_w, v.finding ? "LOOKING" : "NO PRESETS", Align::Centre);
        return;
    }
    std::vector<Row> rows;
    for (const auto& p : rows_in) {
        Row r;
        r.text = p.name;
        r.folder = p.folder;
        r.mark = p.current && !p.folder;
        if (p.folder) r.right = number(int(p.count));
        rows.push_back(r);
    }
    title(s, inside.empty() ? plugin_name(snap, snap.track().plugin).toStdString() : inside);
    list(s, body_x, 10, body_w, 45, rows, std::min<int>(snap.ui.presets_cursor, std::max(0, int(rows.size()) - 1)));
}

// Projects: SD card access, then the folder's projects (the open one marked); the file sheet over them, or Move to
// folder's places.
void draw_projects(Screen& s, const Snapshot& snap) {
    const auto v = sorted_projects(snap);
    rail(s, "PROJ", {}, snap.dirty ? "EDIT" : "");
    if (snap.ui.move_open) { // Move to folder: where it can go
        const auto places = project_destinations(snap);
        title(s, "Move to");
        std::vector<Row> rows;
        for (const auto& p : places) rows.push_back({p.empty() ? "Projects" : p, {}, true, false, false});
        if (rows.empty()) s.label(body_x, 28, body_w, "NOWHERE ELSE", Align::Centre);
        else list(s, body_x, 10, body_w, 45, rows, std::min<int>(snap.ui.move_cursor, int(rows.size()) - 1));
        return;
    }
    ui::CardSheet sheet;
    if (project_sheet(snap, sheet)) { // the file sheet: its jobs, each its state after it
        rail(s, "OPT", {}, "PROJ");
        title(s, sheet.title.toStdString());
        std::vector<Row> rows;
        for (unsigned n = 0; n < sheet.count; ++n)
            rows.push_back({sheet.items[n].word.toStdString(), sheet.items[n].sub.toStdString(), false, false, sheet.items[n].off});
        list(s, body_x, 10, body_w, 45, rows, int(sheet.current));
        return;
    }
    std::vector<Row> rows {{"SD card access", "USB", false, false, false}};
    for (const auto& e : v.entries) {
        Row r;
        r.text = e.name;
        r.folder = e.kind == ProjectEntry::Kind::Folder;
        r.mark = e.kind == ProjectEntry::Kind::Project && e.path == snap.project_path;
        if (e.kind == ProjectEntry::Kind::Folder) r.right = number(int(e.projects));
        else if (e.mpc()) r.right = "MPC";
        rows.push_back(r);
    }
    title(s, v.folder.empty() ? "Projects" : v.folder == starred_projects ? "Starred" : v.folder == recent_projects ? "Recent" : v.folder);
    list(s, body_x, 10, body_w, 45, rows, std::min<int>(snap.ui.project_cursor, int(rows.size()) - 1));
}

// Settings: the doors, then a door's rows with their values.
void draw_settings(Screen& s, const Snapshot& snap) {
    const auto& ui = snap.ui;
    const unsigned door = ui.settings_door % settings_doors();
    rail(s, "SETP", {}, ui.settings_in ? fit_label(settings_door_name(ui, door), rail_w) : "");
    if (knob_view(s, snap, "SETP")) return;
    std::vector<Row> rows;
    if (!ui.settings_in) {
        for (unsigned n = 0; n < settings_doors(); ++n) rows.push_back({name_case(settings_door_name(ui, n)).toStdString(), {}, true, false, false});
        list(s, body_x, 0, body_w, full_h, rows, int(door));
        return;
    }
    const auto ids = settings_door_rows(ui, door);
    int cursor = 0;
    for (size_t n = 0; n < ids.size(); ++n) {
        Settings shown = ui.settings;
        if (ui.settings_wait_row == int(ids[n])) shown.set_choice(ids[n], ui.settings_wait_value);
        rows.push_back({name_case(Settings::row_name(ids[n])).toStdString(), upper(shown.value_text(ids[n])), false, false, false});
        if (ids[n] == ui.settings_cursor) cursor = int(n);
    }
    list(s, body_x, 0, body_w, full_h, rows, cursor);
}

// Workflow (shell/workflow.h): its rows with their values.
void draw_workflow(Screen& s, const Snapshot& snap) {
    rail(s, "WORK", number(snap.ui.track % track_count + 1), "SEQ");
    if (knob_view(s, snap, "WORK")) return;
    std::vector<Row> rows;
    for (unsigned n = 0; n < workflow_rows; ++n) {
        Row r;
        r.text = name_case(workflow_row_name(n)).toStdString();
        const Binding b = workflow_card(snap.project, snap.ui, snap.pattern, n);
        if (b.bound()) {
            ui::KnobCard card;
            describe_card(snap, b, card);
            r.right = upper(card_value(card));
        } else {
            r.right = upper(workflow_switch(snap.ui, n));
        }
        rows.push_back(r);
    }
    list(s, body_x, 0, body_w, full_h, rows, int(snap.ui.workflow_row));
}

} // namespace melodee::move_screens
