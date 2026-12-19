// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/app_profile.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/context.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/shell/lesson_jobs.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/module_list.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/set_overview.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/stock_song.h"
#include "melodee/shell/track_copy.h"
#include "melodee/shell/update.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>

namespace melodee {

namespace {
// INSTALL on the update question: stops playback and saves the project if it has unsaved changes.
// Shell::update_tick() starts the install once that save is written (its number in `after_save`; a save already on
// its way, the same); refused, it asks again as after a late save (task 8F).
// `save` false: INSTALL again after a late or refused save, the project left as last saved (the stock profile's temp
// project not written again either: refused, it would only ask again).
void begin_update(Context& c, bool save) {
    c.send({Command::Type::Stop});
    c.send({Command::Type::AllNotesOff, 255});
    auto& u = c.ui.update;
    u.phase = uint8_t(UpdatePhase::Saving);
    u.error = 0;
    u.after_save = 0;
    ProjectStore::View v;
    if (c.store) c.store->view(v);
    if (save && c.dirty && !v.root.empty() && app_profile().stock_projects) u.after_save = int32_t(c.autosave_temp()); // the stock app's temp project
    else if (save && c.dirty && !v.root.empty() && !stock_project_path(c.project_path)) { // an .xpj: only SAVE writes it
        u.after_save = int32_t(c.save_project());
        if (!u.after_save) u.after_save = int32_t(c.latest_save_out()); // none started now (REVERT waits): after the one on its way
        if (c.plugins_late) { // a plug-in busy: asked again, as with changes that would go; INSTALL then goes as it is
            u.phase = 0;
            u.after_save = 0;
            ask(c, UiState::Ask::InstallUpdate, 1);
        }
    } else u.after_save = int32_t(c.latest_save_out()); // SAVE or the background save on its way: after it
}

// The question a way out asks where its changes would go: its project, name and Set Overview way with it.
void ask_leave(Context& c, const HeldLeave& leave, int target) {
    c.load_asked = leave.path;
    std::snprintf(c.ui.ask_name.data(), c.ui.ask_name.size(), "%s", leave.name.c_str());
    ask(c, leave.kind, target);
    c.ui.overview_way = leave.way; // after ask(), which clears it: the Set Overview's yes goes its way
    c.ui.overview_way_pad = leave.pad;
    c.ui.overview_way_track = leave.track;
}

// Task 8F, fix round 1: the one place a way out of the open project is decided, and only with no save of its file on
// its way (leave_saved() holds it until then), so no question opens, and nothing is opened, ahead of a save that may
// yet be refused. True: it goes on now. False: asked (with what is so now), saved first and held for that save, or
// not going (said why). `ended`: a save it was held for has just ended.
bool leave_now(Context& c, HeldLeave leave, bool ended) {
    const auto& settings = c.ui.settings;
    const bool revert = leave.kind == UiState::Ask::RevertProject; // REVERT: one question, whatever is so
    if (revert) { // back to the project's own file as it is now (a SAVE AS refused: the one before it); none: not asked
        leave.path = c.project_path;
        leave.name = c.project.name;
        if (leave.path.empty()) return false; // never saved: nothing to go back to (the refusal said why)
    }
    const int target = revert ? 0 : c.project_path.empty() ? 2 : 3; // never saved; or left as it was last saved
    if (ended && c.save_refused && c.dirty) { // the card refused it (said why): leave without it, or stay; a lesson does not start
        if (!leave.lesson) ask_leave(c, leave, target);
        return false;
    } // refused with nothing changed: nothing to lose, as if written
    if (leave.asks == HeldLeave::Asks::Always) { // NEW: nothing unsaved (0), saved first (1), or its changes lost; REVERT
        ask_leave(c, leave, revert || !c.dirty ? 0 : target == 3 && !saves_by_hand(settings.autosave, c.project_path) ? 1 : target);
        return false;
    }
    if (!c.dirty) return true; // on the card as it is
    const bool late = ended && c.plugins_late; // its save came late (a plug-in busy): saved again, late again
    if (leave.lesson) { // saved whatever Autosave says (its end opens that file); a plug-in busy: as it is
        if (late) return true;
        if (leave.again || !c.autosave()) { c.notice(ui::Icon::Warn, "Not saved"); return false; }
        if (ended) leave.again = 1; // a change made while it was saved: saved again, once
        c.held_leave = std::move(leave);
        return false;
    }
    if (leaving_loses_changes(settings.autosave, c.dirty, c.project_path)) { // Autosave Off, an .xpj, or no file yet
        if (leave.asks == HeldLeave::Asks::No && !ended) return true; // its yes: they go
        ask_leave(c, leave, target);
        return false;
    }
    if (leave.again || late) { ask_leave(c, leave, target); return false; } // still changed once saved: as a late save asks
    c.save_project();
    if (ended) leave.again = 1;
    c.held_leave = std::move(leave);
    return false;
}

// A way out held for its save, its save written: its question's yes, as if asked and answered (nothing saved again).
void leave_go(Context& c, const HeldLeave& leave) {
    if (leave.lesson) { lesson_start(c, leave.lesson - 1u, true); return; }
    auto& ui = c.ui;
    c.load_asked = leave.path;
    std::snprintf(ui.ask_name.data(), ui.ask_name.size(), "%s", leave.name.c_str());
    ui.overview_way = leave.way;
    ui.overview_way_pad = leave.pad;
    ui.overview_way_track = leave.track;
    ui.ask_target = 3; // saved: left as saved
    if (overview_yes(c, leave.kind, leave.kit)) return; // the Set Overview's (shell/set_overview.h)
    if (leave.kind == UiState::Ask::NewProject) c.start_new_project(leave.kit, false);
    else if (leave.kind == UiState::Ask::LoadLoses) project_ask_yes(c, leave.kind); // the Project list's LOAD
}
// B3 on a question, or what undo restores done at once (D1-A): the job asked about.
void do_asked(Context& c, UiState::Ask kind) {
    auto& ui = c.ui;
    if (overview_yes(c, kind)) return; // the Set Overview's way out, asked first (shell/set_overview.h)
    if (kind == UiState::Ask::EraseKeyEvents) erase_key_events(c, int(ui.ask_target));
    else if (kind == UiState::Ask::EraseLane) c.clear_lane(int(ui.ask_target));
    else if (kind == UiState::Ask::ResetSettings) c.reset_settings();
    else if (kind == UiState::Ask::NewProject) c.start_new_project(false, ui.ask_target != 3); // 3: left as last saved
    else if (kind == UiState::Ask::ClearLoop) { looper_do(c, looper::Do::Clear, unsigned(ui.ask_target)); c.notice(ui::Icon::Trash, "L" + std::to_string(ui.ask_target + 1) + " cleared"); }
    else if (kind == UiState::Ask::LooperOff) set_looper(c, false);
    else if (kind == UiState::Ask::ClearPattern) { // Seq held + Erase + pad: that pattern of the selected track
        unsigned n = unsigned(ui.ask_target) % pattern_count;
        c.edit_pattern(ui.track, n, "Clear clip", [&] { c.clear_pattern(ui.track, n); });
        c.notice(ui::Icon::Trash, pattern_name(n) + " cleared");
    } else if (kind == UiState::Ask::ErasePunches) c.erase_punches(); // Erase + KEEP on Pad FX (pad-fx C)
    else if (kind == UiState::Ask::ClearTrack) clear_track(c, unsigned(ui.ask_target)); // Pad Bank held + Erase + pad
    else if (kind == UiState::Ask::DeleteFile) delete_asked(c);    // shell/delete_jobs.h: Erase in a browser
    else if (kind == UiState::Ask::RemoveModule) c.module_remove_asked(); // GET MORE's REMOVE (shell/module_jobs.cpp)
    else if (kind == UiState::Ask::ReplacePlugin && c.plugins) { // the plug-in asked about, wherever its row is by now
        const auto view = c.plugins->view();
        const auto file = std::find_if(view.files.begin(), view.files.end(), [&](const PluginFile& f) { return f.path == c.plugin_asked && f.id == c.plugin_asked_id; });
        ui.plugin_replace = true;
        if (file != view.files.end()) c.choose_plugin(*file);
        else c.notice(ui::Icon::PlugBroken, "Not found"); // gone from the card meanwhile
        ui.plugin_replace = false;
    }
    else if (kind == UiState::Ask::InstallUpdate) begin_update(c, ui.ask_target == 0); // shell/update.h
    else if (kind == UiState::Ask::MissingSamples && c.store) c.store->settle_missing(true); // RESOLVE: opened without them
    else if (kind == UiState::Ask::OverwriteMixdown) { c.mixdown_overwrite = true; c.mixdown(ui.ask_name.data()); } // Yes: written over
    else if (kind == UiState::Ask::LoadProject && c.store && !c.load_asked.empty()) { // Yes: opened, then Sample mode, as the stock app
        c.store->load(c.load_asked);
        c.load_asked.clear();
        ui.project_list = false;
        c.open(PageId::Stage);
    }
    else if (kind == UiState::Ask::Flatten) { // the stock app's Resample Pad, with the tail asked (offered again next time)
        ui.flatten_tail = std::clamp<int32_t>(ui.ask_target, 0, flatten_tail_max);
        c.flatten_pad();
    }
    else if (kind == UiState::Ask::Rechop) { // issue 24 (3b): the change asked about, and no more asking this visit
        ui.chop_rechop_ok = true;
        auto change = std::move(c.chop_pending);
        c.chop_pending = nullptr;
        if (change) change();
    }
    else if (kind == UiState::Ask::DeleteProject || kind == UiState::Ask::RevertProject || kind == UiState::Ask::LoadLoses)
        project_ask_yes(c, kind); // the Project list's DELETE, REVERT, LOAD (pages/project_page.cpp)
    else if (kind == UiState::Ask::ReplaceProject) c.save_named(Context::NamedSave(c.save_asked), Context::NameTaken::Replace); // issue 183
    else if (kind == UiState::Ask::Unfreeze) { // freeze plan F2c: live again at once; its prints stay for the next freeze
        unsigned t = unsigned(ui.ask_target) % track_count;
        bool thaw = c.deep(t) && !((c.deep_hold >> t) & 1); // freeze plan F2d: its plug-ins load first
        c.unfreeze(t);
        // A thaw: the header's job pill shows it while it runs (Context::job_tick)
        if (!thaw) c.notice(ui::Icon::Check, "Track " + std::to_string(t + 1) + " live");
    }
}

// Done at once (D1-A): what goes, said before it goes ("A01 · 2 notes"); empty: the job's own notice stays.
std::string gone_text(Context& c, UiState::Ask kind, int target) {
    const auto& t = c.track();
    auto count = [](unsigned n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
    switch (kind) {
    case UiState::Ask::EraseKeyEvents: {
        unsigned n = 0;
        for (const auto& e : c.pattern().events) n += e.key == target;
        return key_label(t, target) + " \xc2\xb7 " + count(n, "note", "notes");
    }
    case UiState::Ask::EraseLane:
        return notice_name(lane_name(t, target, &c.project)) + " \xc2\xb7 " + count(c.pattern().lane_points(lane_param(target), lane_pad(target)), "move", "moves");
    case UiState::Ask::ClearPattern: return pattern_name(unsigned(target)) + " cleared";
    case UiState::Ask::ErasePunches: return count(unsigned(c.pattern().punches.size()), "punch", "punches");
    case UiState::Ask::ClearTrack: return "Track " + std::to_string(unsigned(target) % track_count + 1) + " cleared";
    default: return {};
    }
}
} // namespace

bool leave_saved(Context& c, const HeldLeave& leave) {
    if (c.held_leave.held()) { c.notice(ui::Icon::Ban, "Still saving"); return false; } // one way out at a time
    if (c.file_save_out()) { c.held_leave = leave; return false; } // SAVE or the background save first: decided once it has ended
    return leave_now(c, leave, false);
}

void leave_tick(Context& c) {
    auto& held = c.held_leave;
    if (!held.held() || c.file_save_out()) return;                     // its save on its way
    if (c.ui.ask != UiState::Ask::None || c.ui.exit_open) return;       // another question, or the Exit sheet, first
    HeldLeave leave = std::move(held);
    held = {};
    if (leave_now(c, leave, true)) leave_go(c, leave);
}

void ask(Context& c, UiState::Ask kind, int target) {
    if (acts_at_once(kind, asks_before_undoable())) { // D1-A: done, and undo brings it back
        const auto open = c.ui.ask; // a question open under it stays as it is: its own target and name
        const auto open_target = c.ui.ask_target;
        const auto open_name = c.ui.ask_name;
        c.ui.ask_target = target;
        const std::string gone = gone_text(c, kind, target);
        const unsigned pushes = c.edits.pushes;
        do_asked(c, kind);
        if (c.edits.pushes != pushes && !gone.empty()) c.undo_notice(ui::Icon::Trash, gone); // something went: what, with the undo keys
        if (open != UiState::Ask::None && c.ui.ask == open) { c.ui.ask_target = open_target; c.ui.ask_name = open_name; }
        return;
    }
    c.ui.overview_way = -1; // the question replaced: the Set Overview's, if this is one, says so after (shell/set_overview.h)
    c.ui.ask = kind;
    c.ui.ask_target = target;
    c.ui.ask_pick = 0; // the wheel starts on CANCEL
}

bool ask_button(Context& c, SurfaceButton button) {
    using B = SurfaceButton;
    auto& ui = c.ui;
    if (ui.ask == UiState::Ask::None) return false;
    if (button == B::Play || button == B::Stop) return false; // the transport still answers
    if (ui.ask == UiState::Ask::Flatten && (button == B::Minus || button == B::Plus)) { // the tail, a second a press
        ui.ask_target = std::clamp<int32_t>(ui.ask_target + (button == B::Plus ? 1 : -1), 0, flatten_tail_max);
        return true;
    }
    if (ui.ask == UiState::Ask::Flatten && button == B::WheelPush) return true; // the wheel sets the tail: no key under it
    if (button == B::WheelPush) button = ui.ask_pick == 2 ? B::TopRight : B::TopLeft; // the key the wheel highlights
    if (button == B::TopLeft) { // Cancel (LATER on the update question: asked again when the card is returned)
        ui.overview_way = -1;    // the Set Overview's way out not taken: it stays as it was
        if (ui.ask == UiState::Ask::InstallUpdate && c.updates) c.updates->decline();
        if (ui.ask == UiState::Ask::Rechop) c.chop_pending = nullptr; // the slices stay as they are
        if (ui.ask == UiState::Ask::MissingSamples && c.store) { // ABORT: the open project stays, that load given up
            c.store->settle_missing(false);
            c.kit_from.clear();
            c.load_ends(c.load_held, false);
        }
        if (ui.ask == UiState::Ask::OverwriteMixdown) { // No: the name sheet again, as the stock app's
            ui.ask = UiState::Ask::None;
            stock_song_rename(c, ui.ask_name.data());
            return true;
        }
        if (ui.ask == UiState::Ask::ReplaceProject) ui.name.target = c.save_asked.sheet; // the name as typed, to change
        ui.ask = UiState::Ask::None;
        return true;
    }
    if (button == B::TopMiddle && ui.ask == UiState::Ask::ReplaceProject) { // KEEP BOTH: a number after the name
        ui.ask = UiState::Ask::None;
        c.save_named(Context::NamedSave(c.save_asked), Context::NameTaken::KeepBoth);
        return true;
    }
    if (button == B::TopMiddle && ui.ask == UiState::Ask::NewProject && !app_profile().stock_projects) { // KIT: a new project with the factory kit on track 1 (the stock app has No and Yes only)
        ui.ask = UiState::Ask::None;
        if (!overview_yes(c, UiState::Ask::NewProject, true)) c.start_new_project(true, ui.ask_target != 3);
        return true;
    }
    if (button != B::TopRight) return true;                                  // the rest wait
    auto kind = ui.ask;
    ui.ask = UiState::Ask::None;                                              // Do it
    do_asked(c, kind);
    return true;
}

std::string ask_title(const Project& project, const UiState& ui) {
    const auto& t = project.tracks[ui.track % track_count];
    switch (ui.ask) {
    case UiState::Ask::EraseKeyEvents: return "Erase " + key_label(t, int(ui.ask_target)) + " events?";
    case UiState::Ask::EraseLane: return "Erase " + lane_name(t, int(ui.ask_target), &project) + " motion?";
    case UiState::Ask::ResetSettings: return "Reset factory settings?";
    case UiState::Ask::NewProject: return "New project?";
    case UiState::Ask::TakeCardBack: return "Eject anyway?";
    case UiState::Ask::ClearLoop: return "Clear L" + std::to_string(ui.ask_target + 1) + "?";
    case UiState::Ask::LooperOff: return "Turn the Looper off?";
    case UiState::Ask::ClearPattern: return "Clear " + pattern_name(ui.ask_target) + " of track " + std::to_string(ui.track % track_count + 1) + "?";
    case UiState::Ask::ErasePunches: return "Erase kept punches?";
    case UiState::Ask::ClearTrack: return "Clear track " + std::to_string(ui.ask_target % track_count + 1) + "?";
    case UiState::Ask::InstallUpdate: return std::string("Update to ") + ui.update.version + "?";
    case UiState::Ask::OverwriteMixdown: return "Sample Already Exists";
    case UiState::Ask::LoadProject: return "Load project";
    case UiState::Ask::Flatten: return "Flatten pad " + key_label(t, int(t.last_pad % sampler_pads)) + "?";
    case UiState::Ask::Unfreeze: return "Unfreeze track " + std::to_string(ui.ask_target % track_count + 1) + "?";
    case UiState::Ask::DeleteFile: return std::string("Delete ") + ui.ask_name.data() + "?";
    case UiState::Ask::RemoveModule: return std::string("Remove ") + ui.ask_name.data() + " from the card?";
    case UiState::Ask::ReplacePlugin: return std::string("Replace ") + ui.ask_name.data() + "?";
    case UiState::Ask::DeleteProject: return std::string("Delete ") + ui.ask_name.data() + "?";
    case UiState::Ask::RevertProject: return std::string("Revert ") + ui.ask_name.data() + "?";
    case UiState::Ask::LoadLoses: return std::string("Load ") + ui.ask_name.data() + "?";
    case UiState::Ask::ReplaceProject: return std::string(ui.ask_target ? "Save over " : "Replace ") + ui.ask_name.data() + "?";
    case UiState::Ask::Rechop: return std::string("Rechop ") + (ui.chop_sample < sample_slots ? project.samples[ui.chop_sample].name : "") + "?";
    case UiState::Ask::MissingSamples: return ui.ask_target == 1 ? "Sample not found" : std::to_string(ui.ask_target) + " samples not found.";
    default: return {};
    }
}

std::string ask_detail(const Project& project, const UiState& ui, const Pattern& pattern) {
    const auto& t = project.tracks[ui.track % track_count];
    std::string where = " in " + pattern_name(t.pattern);
    unsigned count = 0;
    if (ui.ask == UiState::Ask::EraseKeyEvents) {
        for (const auto& e : pattern.events) count += e.key == ui.ask_target;
        return std::to_string(count) + (count == 1 ? " event" : " events") + where + " go.";
    }
    if (ui.ask == UiState::Ask::EraseLane) {
        count = pattern.lane_points(lane_param(int(ui.ask_target)), lane_pad(int(ui.ask_target)));
        return std::to_string(count) + (count == 1 ? " move" : " moves") + where + " go.";
    }
    if (ui.ask == UiState::Ask::ErasePunches) {
        count = unsigned(pattern.punches.size());
        return std::to_string(count) + (count == 1 ? " punch" : " punches") + where + " go.";
    }
    if (ui.ask == UiState::Ask::ResetSettings) return "Every setting as Melodee comes; projects stay.";
    if (ui.ask == UiState::Ask::TakeCardBack) return "What the computer was writing may be lost.";
    if (ui.ask == UiState::Ask::ClearLoop) return "Its audio and its undo go.";
    if (ui.ask == UiState::Ask::LooperOff) return "Every loop goes, and L1-L4 with them.";
    if (ui.ask == UiState::Ask::ClearPattern) return "Its notes, audio and motion go; Shift + Minus brings them back.";
    if (ui.ask == UiState::Ask::ClearTrack) return "Its sound and clips go; Shift + Minus brings them back.";
    if (ui.ask == UiState::Ask::InstallUpdate)
        return ui.ask_target == 1 ? "This project stays as last saved. Its changes are lost." : "The project is saved first, then Melodee restarts.";
    if (ui.ask == UiState::Ask::Unfreeze) return "Its sound plays live again; prints stay until what made them changes.";
    if (ui.ask == UiState::Ask::DeleteFile) return "It goes from the card. Undo can't bring it back.";
    if (ui.ask == UiState::Ask::RemoveModule) { const auto lines = module_remove_lines(RemoveAsks(ui.ask_target)); return lines[0] + " " + lines[1]; }
    if (ui.ask == UiState::Ask::DeleteProject) return std::string(ui.ask_target == 1 ? "It is open. Its takes go too." : "Its samples and takes go too.") + " Undo can't bring it back.";
    if (ui.ask == UiState::Ask::RevertProject) return "Changes since the last save go. Undo can't bring them back.";
    if (ui.ask == UiState::Ask::LoadLoses) return ui.ask_target == 2 ? "This project was never saved. Its changes are lost." : "This project stays as last saved. Its changes are lost.";
    if (ui.ask == UiState::Ask::ReplaceProject) return ui.ask_target ? "It is the open project." : "The project with that name goes. Undo can't bring it back.";
    if (ui.ask == UiState::Ask::ReplacePlugin) return "Its sound and settings go. Undo brings them back.";
    if (ui.ask == UiState::Ask::Rechop)
        return std::to_string(ui.ask_target) + (ui.ask_target == 1 ? " slice hit changes" : " slice hits change") + " sound. Undo brings them back.";
    if (ui.ask == UiState::Ask::MissingSamples) // the stock app's words
        return ui.ask_target == 1 ? std::string(ui.ask_name.data()) : "Resolving the issue will remove them from your project.";
    if (ui.ask == UiState::Ask::LoadProject) return "This will replace everything in memory. Do you want to continue?"; // the stock app's words
    if (ui.ask == UiState::Ask::NewProject)
        return ui.ask_target == 1 ? "Changes are saved first." : ui.ask_target == 2 || ui.ask_target == 3 ? "Unsaved changes are lost." : "The open project closes.";
    return {};
}

} // namespace melodee
