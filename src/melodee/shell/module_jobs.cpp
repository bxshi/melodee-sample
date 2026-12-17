// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// GET MORE (pages/modules_page.cpp): Schwung's modules got from its catalog on the device, for the slot the picker
// was opened for, through the manager the web page's Get more tab uses (schwung/manager.h), only ever as that page uses
// it: install(), remove(), refresh(), and its state. Ellic Studio's plug-ins the same way through the plug-in store
// (store/store.h), whose calls and state are the manager's. Nothing here waits for the network or the card: each has a
// thread of its own for the work, and its state is looked at a few times a second while its page is open or a job of it
// is under way. A module or plug-in installed is loaded only on B3 LOAD, never by itself: its folder listed by the rack
// (whose thread reads the card), then picked as the picker picks it (choose_plugin()).
#include "melodee/shell/context.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/notice.h"
#include "melodee/store/store.h"
#include <algorithm>
#include <cstdio>
#include <utility>

namespace melodee {
namespace {
constexpr uint32_t look_every = 250;     // ms between looks at the manager's state
constexpr uint32_t loading_most = 5000;  // ms LOAD waits for the rack's list of the module's folder
constexpr uint32_t notice_time = 1500;   // ms a notice is over the header (pages/overlays.cpp)
std::string last_part(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
// What is kept of a catalog's state, Schwung's or the plug-in store's (UiState::modules_source).
struct Look {
    std::shared_ptr<const schwung::ManagerState>& view;
    uint32_t& looked;
    uint64_t& said;
};
Look look_of(Context& c, uint8_t source) {
    if (source == UiState::modules_store) return {c.plugin_store_view, c.plugin_store_looked, c.plugin_store_said};
    return {c.modules_view, c.modules_looked, c.modules_said};
}
// `ask` of the one whose catalog it is, the manager or the store; false where this device has none.
template <class Ask> bool asked_of(const Context& c, uint8_t source, Ask&& ask) {
    if (source == UiState::modules_store) return c.plugin_store && ask(*c.plugin_store);
    return c.modules && ask(*c.modules);
}
// The store is told what the question said of files added to the plug-in's folder, and looks once more (Store::remove()).
bool remove_of(const Context& c, uint8_t source, const std::string& id, bool all_go) {
    if (source == UiState::modules_store) return c.plugin_store && c.plugin_store->remove(id, all_go);
    return c.modules && c.modules->remove(id);
}
bool has_catalog(const Context& c, uint8_t source) { return asked_of(c, source, [](auto&) { return true; }); }
unsigned rows_of(const schwung::ManagerState& s, const UiState& ui) {
    return unsigned(module_rows(s, ui.modules_kind, ui.modules_group).size() + module_folders(s, ui.modules_kind, ui.modules_group).size());
}
// The group whose folder is the row in hand, 0 none.
unsigned folder_in_hand(const schwung::ManagerState& s, const UiState& ui) {
    const auto rows = module_rows(s, ui.modules_kind, ui.modules_group);
    const auto folders = module_folders(s, ui.modules_kind, ui.modules_group);
    const size_t at = size_t(ui.modules_cursor) - rows.size();
    return ui.modules_cursor >= rows.size() && at < folders.size() ? folders[at].group : 0;
}
// Onto the row of a group's folder, at the top.
void to_folder(const schwung::ManagerState& s, UiState& ui, unsigned group) {
    const auto folders = module_folders(s, ui.modules_kind);
    for (size_t n = 0; n < folders.size(); ++n)
        if (folders[n].group == group) ui.modules_cursor = uint16_t(module_rows(s, ui.modules_kind).size() + n);
}
} // namespace

void Context::open_modules(uint8_t source) {
    if (!has_catalog(*this, source)) { notice(ui::Icon::Ban, "No catalog"); return; } // a device whose own manager installs (the Move): no row
    ui.modules_source = source;
    ui.modules_group = 0;
    ui.modules_kind = uint8_t(module_kind_of(ui.plugin_target));
    ui.modules_cursor = 0;
    ui.modules_open = ui.modules_offline = false;
    ui.modules_scroll = 0;
    ui.modules_trying = 0;
    module_loading.clear();
    const Look look = look_of(*this, source);
    if (!look.view || (!look.view->working && look.view->queue.empty())) look.said = ~0ull; // what ended unseen is old by now
    open(PageId::Modules);
    look_at_modules(source); // the state now, and a fetch of the catalog where it is due
    look.looked = now;
}

void Context::open_module_group(unsigned group) {
    const auto view = catalog_view();
    if (!view) return;
    const unsigned left = ui.modules_group;
    module_loading.clear();
    ui.modules_group = uint8_t(group);
    ui.modules_open = false;
    ui.modules_cursor = 0;
    ui.modules_count = uint16_t(rows_of(*view, ui));
    if (!group) to_folder(*view, ui, left);
}

void Context::open_folder_in_hand() {
    const auto& view = catalog_view();
    if (const unsigned group = view ? folder_in_hand(*view, ui) : 0) open_module_group(group);
}

void Context::close_modules() {
    module_loading.clear();
    open(PageId::Plugins);
    if (!plugins) return;
    const auto view = plugins->view(); // the list it came from, listed again (a module may be in it now)
    if (ui.modules_source == UiState::modules_store) { // the Plugins folder itself, whatever LOAD listed meanwhile
        plugins->browse({}, view.root);
        if (plugins->view().looking) plugin_list_asked();
        plugin_came_back = false;
        return;
    }
    std::string row;
    for (const auto& f : view.files)
        if (f.more) row = f.path;
    plugin_came_back = false; // the cursor lands on Get more
    plugins->relist(row, 0);
}

void Context::look_at_modules(uint8_t source) {
    std::shared_ptr<const schwung::ManagerState> next;
    if (!asked_of(*this, source, [&](auto& of) { next = std::make_shared<const schwung::ManagerState>(of.state()); return true; })) return;
    const Look look = look_of(*this, source);
    const auto& s = *next;
    const bool over_other = result_said_of != source && result_said_at && now - result_said_at < notice_time;
    if (look.said == ~0ull) look.said = s.lasts; // the first look: what ended before is not said
    else if (s.lasts != look.said && !over_other) { // a job ended since: said once, wherever the musician is
        look.said = s.lasts;
        result_said_of = source;
        result_said_at = now;
        const auto& last = s.last;
        const std::string name = notice_name(module_name(s, last.id));
        if (last.kind == "install" || last.kind == "install_file")
            last.ok ? notice(ui::Icon::Check, "Installed " + name) : notice(ui::Icon::Warn, "Not installed");
        else if (last.kind == "remove")
            last.ok ? notice(ui::Icon::Trash, "Removed " + name) : notice(ui::Icon::Warn, "Not removed");
        else if (last.kind == "update_all")
            last.ok ? notice(ui::Icon::Check, s.plugin_list ? "Plug-ins updated" : "Modules updated") : notice(ui::Icon::Warn, "Not all updated");
    }
    if (ui.page == PageId::Modules && ui.modules_source == source) {
        if (ui.modules_trying == 1 && !s.refreshing()) ui.modules_trying = modules_offline(s) ? 2 : 0; // TRY AGAIN's answer
        if (ui.modules_offline && s.live) { ui.modules_offline = false; ui.modules_trying = 0; } // online again: the list
        // The same group, and the same row in hand, in the list as it is now.
        const auto* held = module_in_hand(); // as the last look had it
        const unsigned folder = look.view && !held ? folder_in_hand(*look.view, ui) : 0;
        const auto groups = module_groups(s), before = look.view ? module_groups(*look.view) : groups;
        auto now_at = [&](unsigned group) {
            const auto at = group && group <= before.size() ? std::find(groups.begin(), groups.end(), before[group - 1]) : groups.end();
            return at == groups.end() ? 0u : unsigned(at - groups.begin()) + 1;
        };
        if (const unsigned group = now_at(ui.modules_group); group != ui.modules_group || (group && module_rows(s, ui.modules_kind, group).empty())) {
            ui.modules_group = uint8_t(module_rows(s, ui.modules_kind, group).empty() ? 0 : group);
            if (!ui.modules_group) ui.modules_open = false; // the group is gone: the top
        }
        const auto rows = module_rows(s, ui.modules_kind, ui.modules_group);
        ui.modules_count = uint16_t(rows_of(s, ui));
        const auto kept = held ? std::find_if(rows.begin(), rows.end(), [&](unsigned n) { return s.modules[n].id == held->id; }) : rows.end();
        if (kept != rows.end()) ui.modules_cursor = uint16_t(kept - rows.begin());
        else if (held && s.plugin_list) { // no longer in the list: not another plug-in's page in its place
            ui.modules_open = false;
            ui.modules_scroll = 0;
        }
        if (folder) to_folder(s, ui, now_at(folder));
        if (ui.modules_cursor >= ui.modules_count) ui.modules_cursor = uint16_t(ui.modules_count ? ui.modules_count - 1 : 0);
    }
    look.view = std::move(next);
}

const schwung::ModuleState* Context::module_in_hand() const {
    const auto& view = catalog_view();
    if (!view) return nullptr;
    const auto rows = module_rows(*view, ui.modules_kind, ui.modules_group);
    return ui.modules_cursor < rows.size() ? &view->modules[rows[ui.modules_cursor]] : nullptr;
}

void Context::modules_tick(uint32_t at) {
    for (const uint8_t source : {UiState::modules_schwung, UiState::modules_store}) {
        if (!has_catalog(*this, source)) continue;
        const Look look = look_of(*this, source);
        const bool busy = look.view && (look.view->working || !look.view->queue.empty());
        const bool unsaid = look.view && look.said != ~0ull && look.said != look.view->lasts; // a result waiting for the other's notice
        if (((ui.page == PageId::Modules && ui.modules_source == source) || busy || unsaid) && at - look.looked >= look_every) {
            look.looked = at;
            look_at_modules(source);
        }
    }
    if (module_loading.empty() || !plugins) return;
    if (ui.page != PageId::Modules) { module_loading.clear(); return; } // left meanwhile: nothing loads by itself
    if (ui.track != module_loading_track) { // another track in hand meanwhile: not its sound that was asked for
        module_loading.clear();
        notice(ui::Icon::PlugBroken, "Not loaded");
        return;
    }
    const auto view = plugins->view(); // the module's folder as the rack lists it: its row picked
    if (view.listing >= module_loading_list && last_part(view.folder) == last_part(module_loading_in))
        for (size_t n = 0; n < view.files.size(); ++n) {
            const auto& f = view.files[n];
            if (f.folder && !f.more && !module_loading_inside && last_part(f.path) == module_loading) { // a plain folder: what it holds
                module_loading_inside = true;
                module_loading_in = f.path;
                module_loading_at = at;
                module_loading_list = plugins->browse(module_loading_in);
                return;
            }
            if (module_loading_inside ? !f.loadable() : f.folder || last_part(f.path) != module_loading) continue;
            module_loading.clear();
            ui.plugins_cursor = uint16_t(n); // as if picked on the picker: a question about it asks about this row
            ui.plugins_count = uint16_t(view.files.size());
            see_plugin_rows(view.files, view.note_fx);
            const PluginFile file = f;
            choose_plugin(file);
            return;
        }
    if (at - module_loading_at > loading_most) { module_loading.clear(); notice(ui::Icon::PlugBroken, "Not found"); }
}

void Context::module_try_again() {
    if (!asked_of(*this, ui.modules_source, [](auto& of) { of.refresh(); return true; })) return;
    ui.modules_trying = 1;
    look_at_modules(ui.modules_source);
}

void Context::module_b3() {
    const auto view = catalog_view(); // held: a look puts another in its place
    if (!has_catalog(*this, ui.modules_source) || !view) return;
    const auto& s = *view;
    const auto* m = module_in_hand();
    if (ui.modules_offline || (!m && !s.live && !s.catalog_at && !s.refreshing())) { module_try_again(); return; } // TRY AGAIN
    if (!m) { open_folder_in_hand(); return; }
    const ModuleKey key = module_key(s, *m, ui.modules_open);
    if (key == ModuleKey::None) return;
    if (key == ModuleKey::Load) {
        if (!plugins) return;
        if (!plugin_place_there(project, ui)) { close_plugin_picker(); return; }
        module_loading = last_part(m->folder);
        module_loading_track = ui.track;
        module_loading_in = m->folder.substr(0, m->folder.find_last_of('/'));
        module_loading_inside = false;
        module_loading_at = now;
        module_loading_list = plugins->browse(module_loading_in, m->folder);
        return;
    }
    if (s.card.empty()) { notice(ui::Icon::Card, "Needs a card"); return; }
    if (modules_offline(s)) { ui.modules_offline = true; ui.modules_trying = 0; return; } // says how to go online first
    const bool queued = asked_of(*this, ui.modules_source, [&](auto& of) { return of.install(m->id); });
    look_at_modules(ui.modules_source);
    if (!queued) notice(ui::Icon::Ban, "Not now"); // in place of the look's own words for a job refused
}

void Context::module_remove() {
    const auto view = catalog_view();
    if (!has_catalog(*this, ui.modules_source) || !view || ui.modules_offline) return;
    const auto& s = *view;
    const auto* m = module_in_hand();
    if (!m || !module_removable(s, *m)) return;
    if (s.card.empty()) { notice(ui::Icon::Card, "Needs a card"); return; }
    if (!m->needed_by.empty()) { notice(ui::Icon::Ban, "Needed by " + notice_name(module_needers(s, *m))); return; } // as the page: remove those first
    module_loading.clear(); // LOAD just pressed: not loaded behind the question
    module_asked = m->id;
    module_asked_of = ui.modules_source;
    std::snprintf(ui.ask_name.data(), ui.ask_name.size(), "%s", (m->name.empty() ? m->id : m->name).c_str());
    ask(*this, UiState::Ask::RemoveModule, int(module_remove_asks(s, *m)));
}

void Context::module_remove_asked() {
    if (!has_catalog(*this, module_asked_of) || module_asked.empty()) return;
    const uint8_t source = module_asked_of;
    const std::string id = std::exchange(module_asked, {});
    const bool all_go = RemoveAsks(ui.ask_target) == RemoveAsks::PluginAndFiles; // as the question said it
    look_at_modules(source);
    const auto view = look_of(*this, source).view;
    const auto* m = view ? view->find(id) : nullptr;
    if (m && m->takes_all && !all_go) { notice(ui::Icon::Warn, "Card changed"); return; } // asked again, it says so
    if (!remove_of(*this, source, id, all_go)) notice(ui::Icon::Ban, "Not now");
    look_at_modules(source);
}

} // namespace melodee
