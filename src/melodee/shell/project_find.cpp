// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// FIND in the project list (issue 94): Shift + B2 on it opens the Name sheet's pads over it, and what is typed narrows
// the projects of the drive in view, in folders too (shell/project_find.h). The wheel and Minus / Plus walk them; Push
// or B3 goes to the one in hand: its folder listed, the row on it and its sheet open, LOAD first.
#include "melodee/shell/context.h"
#include "melodee/shell/project_store.h"
#include <algorithm>

namespace melodee {
namespace {
// The rows in view, the one in hand among them.
void show_found(Context& c) {
    auto& f = c.ui.find;
    constexpr int shown = int(UiState::ProjectFind::shown);
    f.count = uint16_t(c.find_hits.size());
    f.cursor = uint16_t(std::clamp<int>(f.cursor, 0, std::max(int(f.count) - 1, 0)));
    f.first = uint16_t(std::clamp<int>(f.first, int(f.cursor) - shown + 1, f.cursor));
    f.first = uint16_t(std::clamp<int>(f.first, 0, std::max(int(f.count) - shown, 0)));
    c.find_rows.clear();
    const FindQuery want = asked(c.ui.name);
    for (unsigned n = f.first; n < f.count && n < unsigned(f.first) + shown; ++n) {
        const auto& p = c.find_all[c.find_hits[n]];
        c.find_rows.push_back({p.name, p.folder, unsigned(find_in(p.name, want).at), unsigned(want.text.size())});
    }
}
} // namespace

void Context::open_find() {
    if (!store) return;
    find_all.clear();
    find_hits.clear();
    find_rows.clear();
    find_text.clear();
    ui.find = {};
    ui.find.reading = true;
    open_name(NameTarget::ProjectFind, "", NameEntry::capacity - 1, true);
    store->find(on_internal(project_folder));
}

void Context::find_tick() {
    if (ui.name.target != NameTarget::ProjectFind || !store) return;
    const std::string text = asked_mark(ui.name);
    const bool read = store->take_found(find_all);
    if (read) ui.find.reading = false;
    if (!read && text == find_text) return;
    find_text = text;
    const FindQuery want = asked(ui.name);
    find_hits = find_projects(find_all, want);
    if (!find_hits.empty()) show_letters(ui.name, find_all[find_hits[0]].name);
    ui.find.cursor = ui.find.first = 0; // the best match in hand
    show_found(*this);
}

void Context::find_move(int by) {
    ui.find.cursor = uint16_t(std::clamp(int(ui.find.cursor) + by, 0, std::max(int(ui.find.count) - 1, 0)));
    show_found(*this);
}

bool Context::find_go() {
    find_tick(); // a letter typed just before the push counts
    if (ui.find.cursor >= find_hits.size()) return false;
    const auto& p = find_all[find_hits[ui.find.cursor]];
    project_folder = p.folder;
    project_row_path = p.path;
    project_sheet_due = true;
    project_list_opened = true;
    store->list(project_folder);
    return true;
}

} // namespace melodee
