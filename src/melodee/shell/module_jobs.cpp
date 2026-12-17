// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// GET MORE (pages/modules_page.cpp): Schwung's modules got from its catalog on the device, for the slot the picker
// was opened for, through the manager the web page's Modules tab uses (schwung/manager.h), only ever as that page uses
// it: install(), remove(), refresh(), and its state. Nothing here waits for the network or the card: the manager's own
// thread does the work, and its state is looked at a few times a second while the page is open or a job is under way.
// A module installed is loaded only on B3 LOAD, never by itself: its folder listed by the rack (whose thread reads the
// card), then picked as the picker picks it (choose_plugin()).
#include "melodee/shell/context.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/notice.h"
#include <algorithm>
#include <cstdio>

namespace melodee {
namespace {
constexpr uint32_t look_every = 250;     // ms between looks at the manager's state
constexpr uint32_t loading_most = 5000;  // ms LOAD waits for the rack's list of the module's folder
std::string last_part(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
} // namespace

void Context::open_modules() {
    if (!modules) { notice(ui::Icon::Ban, "No catalog"); return; } // a device whose own manager installs (the Move): no row
    ui.modules_kind = uint8_t(module_kind_of(ui.plugin_target));
    ui.modules_cursor = 0;
    ui.modules_open = ui.modules_offline = false;
    ui.modules_scroll = 0;
    ui.modules_trying = 0;
    module_loading.clear();
    if (!modules_view || (!modules_view->working && modules_view->queue.empty())) modules_said = ~0ull; // what ended unseen is old by now
    open(PageId::Modules);
    look_at_modules(); // the state now, and a fetch of the catalog where it is due
    modules_looked = now;
}

void Context::close_modules() {
    module_loading.clear();
    open(PageId::Plugins);
    if (!plugins) return;
    const auto view = plugins->view(); // the Schwung folder it came from, listed again (a module may be in it now)
    std::string row;
    for (const auto& f : view.files)
        if (f.more) row = f.path;
    plugin_came_back = false; // the cursor lands on Get more
    plugins->relist(row, 0);
}

void Context::look_at_modules() {
    if (!modules) return;
    auto next = std::make_shared<const schwung::ManagerState>(modules->state());
    const auto& s = *next;
    if (modules_said == ~0ull) modules_said = s.lasts; // the first look: what ended before is not said
    else if (s.lasts != modules_said) { // a job ended since: said once, wherever the musician is
        modules_said = s.lasts;
        const auto& last = s.last;
        const std::string name = notice_name(module_name(s, last.id));
        if (last.kind == "install" || last.kind == "install_file")
            last.ok ? notice(ui::Icon::Check, "Installed " + name) : notice(ui::Icon::Warn, "Not installed");
        else if (last.kind == "remove")
            last.ok ? notice(ui::Icon::Trash, "Removed " + name) : notice(ui::Icon::Warn, "Not removed");
        else if (last.kind == "update_all")
            last.ok ? notice(ui::Icon::Check, "Modules updated") : notice(ui::Icon::Warn, "Not all updated");
    }
    if (ui.modules_trying == 1 && !s.refreshing()) ui.modules_trying = modules_offline(s) ? 2 : 0; // TRY AGAIN's answer
    if (ui.modules_offline && s.live) { ui.modules_offline = false; ui.modules_trying = 0; } // online again: the list
    if (ui.page == PageId::Modules) {
        const auto* held = module_in_hand(); // as the last look had it (modules_view still)
        const auto rows = module_rows(s, ui.modules_kind);
        ui.modules_count = uint16_t(rows.size());
        if (held && (ui.modules_cursor >= rows.size() || s.modules[rows[ui.modules_cursor]].id != held->id))
            for (size_t n = 0; n < rows.size(); ++n)
                if (s.modules[rows[n]].id == held->id) ui.modules_cursor = uint16_t(n);
        if (ui.modules_cursor >= ui.modules_count) ui.modules_cursor = uint16_t(ui.modules_count ? ui.modules_count - 1 : 0);
    }
    modules_view = std::move(next);
}

const schwung::ModuleState* Context::module_in_hand() const {
    if (!modules_view) return nullptr;
    const auto rows = module_rows(*modules_view, ui.modules_kind);
    return ui.modules_cursor < rows.size() ? &modules_view->modules[rows[ui.modules_cursor]] : nullptr;
}

void Context::modules_tick(uint32_t at) {
    if (!modules) return;
    const bool busy = modules_view && (modules_view->working || !modules_view->queue.empty());
    if ((ui.page == PageId::Modules || busy || !module_loading.empty()) && at - modules_looked >= look_every) {
        modules_looked = at;
        look_at_modules();
    }
    if (module_loading.empty() || !plugins) return;
    if (ui.page != PageId::Modules) { module_loading.clear(); return; } // left meanwhile: nothing loads by itself
    if (ui.track != module_loading_track) { // another track in hand meanwhile: not its sound that was asked for
        module_loading.clear();
        notice(ui::Icon::PlugBroken, "Not loaded");
        return;
    }
    if (plugins->changes() != module_loading_seen) { // the module's folder as the rack lists it: its row picked
        const auto view = plugins->view();
        if (!view.looking && last_part(view.folder) == last_part(module_loading_in))
            for (size_t n = 0; n < view.files.size(); ++n) {
                const auto& f = view.files[n];
                if (f.folder || last_part(f.path) != module_loading) continue;
                module_loading.clear();
                ui.plugins_cursor = uint16_t(n); // as if picked on the picker: a question about it asks about this row
                ui.plugins_count = uint16_t(view.files.size());
                see_plugin_rows(view.files, view.note_fx);
                const PluginFile file = f;
                choose_plugin(file);
                return;
            }
    }
    if (at - module_loading_at > loading_most) { module_loading.clear(); notice(ui::Icon::PlugBroken, "Not found"); }
}

void Context::module_try_again() {
    if (!modules) return;
    modules->refresh();
    ui.modules_trying = 1;
    look_at_modules();
}

void Context::module_b3() {
    if (!modules || !modules_view) return;
    const auto& s = *modules_view;
    const auto* m = module_in_hand();
    if (ui.modules_offline || (!m && !s.live && !s.catalog_at && !s.refreshing())) { module_try_again(); return; } // TRY AGAIN
    if (!m) return;
    const ModuleKey key = module_key(s, *m);
    if (key == ModuleKey::None) return;
    if (key == ModuleKey::Load) {
        if (!plugins) return;
        if (!plugin_place_there(project, ui)) { close_plugin_picker(); return; }
        module_loading = last_part(m->folder);
        module_loading_track = ui.track;
        module_loading_in = m->folder.substr(0, m->folder.find_last_of('/'));
        module_loading_at = now;
        module_loading_seen = plugins->changes();
        plugins->browse(module_loading_in, m->folder);
        return;
    }
    if (s.card.empty()) { notice(ui::Icon::Card, "Needs a card"); return; }
    if (modules_offline(s)) { ui.modules_offline = true; ui.modules_trying = 0; return; } // says how to go online first
    const bool queued = modules->install(m->id);
    look_at_modules();
    if (!queued) notice(ui::Icon::Ban, "Not now"); // in place of the look's own words for a job refused
}

void Context::module_remove() {
    if (!modules || !modules_view || ui.modules_offline) return;
    const auto& s = *modules_view;
    const auto* m = module_in_hand();
    if (!m || !module_removable(s, *m)) return;
    if (s.card.empty()) { notice(ui::Icon::Card, "Needs a card"); return; }
    if (!m->needed_by.empty()) { notice(ui::Icon::Ban, "Needed by " + notice_name(module_needers(s, *m))); return; } // as the page: remove those first
    module_loading.clear(); // LOAD just pressed: not loaded behind the question
    module_asked = m->id;
    std::snprintf(ui.ask_name.data(), ui.ask_name.size(), "%s", (m->name.empty() ? m->id : m->name).c_str());
    ask(*this, UiState::Ask::RemoveModule, 0);
}

void Context::module_remove_asked() {
    if (!modules || module_asked.empty()) return;
    if (!modules->remove(module_asked)) notice(ui::Icon::Ban, "Not now");
    module_asked.clear();
    look_at_modules();
}

} // namespace melodee
