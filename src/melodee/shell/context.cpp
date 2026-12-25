// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/ask.h"
#include "melodee/shell/selected_track.h"
#include "melodee/shell/note_jobs.h"
#include "melodee/shell/stems.h"
#include "melodee/shell/stock_seq.h"
#include "melodee/shell/stock_song.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/packs.h"
#include "melodee/shell/motion_points.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/shell/mod_jobs.h"
#include "melodee/shell/midi_track_jobs.h"
#include "melodee/shell/context.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/project_samples.h"
#include "melodee/shell/motion_cursor.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/free_length.h"
#include "melodee/shell/follow_tempo.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/model/pad_params.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/step_lane.h"
#include "melodee/shell/step_sounds.h"
#include "melodee/engine/engine_host.h"
#include "melodee/engine/engine_info.h"
#include "melodee/engine/midi_engine.h"
#include "melodee/engine/sampler.h"
#include <cmath>
#include "melodee/engine/take_recorder.h"
#include "melodee/model/chords.h"
#include "melodee/shell/progression_jobs.h"
#include "melodee/model/scales.h"
#include "melodee/model/project_file.h"
#include "melodee/model/scene_links.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/record_place.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/sound_list.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/stock_chop.h"
#include "melodee/shell/pad_gap.h"
#include "melodee/shell/track_copy.h"
#include "melodee/shell/slices_to_pads.h"
#include "melodee/shell/zoom_view.h"
#include "melodee/shell/browse_trim.h"
#include "melodee/shell/name_suggest.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/page_stack.h"
#include "melodee/shell/sequences.h"
#include "melodee/shell/pad_colour.h"
#include "melodee/shell/mpc_wav_slices.h"
#include "melodee/shell/update.h"
#include "melodee/shell/pattern_name.h"
#include <ctime>
#include <filesystem>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <algorithm>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace melodee {
using Type = Command::Type;

void Context::send(const Command& command) {
    ++sent;
    // Anything but playing changes the project (the metronome is Melodee's setting, not the project's).
    switch (command.type) {
    case Type::NoteOn: case Type::NoteOff: case Type::AllNotesOff: case Type::Wheel: case Type::Bend: case Type::Pressure:
    case Type::Control: case Type::Audition: case Type::PadNote: case Type::Play: case Type::Stop: case Type::Reload:
    case Type::RecordArm: case Type::RecordNow: case Type::RecordStop: case Type::RecordAutoEnd: case Type::Locate: case Type::Recorded:
    case Type::Click: case Type::MuteMode: case Type::AuditionLevel: break;
    // Nor what only tells the engine how things stand or passes a gesture on: the input's route and level (Input
    // Config is a setting), a MIDI track's audio input (sent again every second), a keygroup's found root, MIDI
    // clock and MTC in, a Note Repeat or arp key, a Pad FX pressed or let go. A project left alone is not saved
    // again for them. PunchDepth still counts: K1's depth is the project's. The Pad FX bank and target mark the
    // project themselves (shell/pad_fx.cpp).
    case Type::MidiAudio: case Type::Monitor: case Type::LoopMonitor: case Type::InputTaken: case Type::RecordGain:
    case Type::RecordSource: case Type::RecallMix: case Type::KeyedRoot: case Type::ExtSync: case Type::MtcIn: case Type::RepeatKey: case Type::ArpKey:
    case Type::PunchOn: case Type::PunchOff: break;
    default: dirty = true; ++heavy_serial;
    }
    // A note played by hand or by MIDI in plays at the frame it came in, a block late, not at the next block's start.
    switch (command.type) {
    case Type::NoteOn: case Type::NoteOff: case Type::PadNote: case Type::ArpKey: case Type::RepeatKey: case Type::Pressure: case Type::Control: case Type::Audition:
        host.send_at(command, hit_ns);
        break;
    default: host.send(command);
    }
}

uint32_t Context::save_project_to(const std::string& path, bool replace) {
    if (!store || path.empty()) return 0;
    // A REVERT waiting for the save on its way (shell/ask.h leave_saved()): nothing more is written until it is asked,
    // so its yes brings back that save's file, not the changes it is to drop.
    if (held_leave.kind == UiState::Ask::RevertProject) { notice(ui::Icon::Ban, "Still saving"); return 0; }
    const bool changed = dirty; // refused, changed again only if it was (fix round 1)
    if (!file_save_out()) // what is surely on the card, as this save is asked for (task 8F): back to it if it is refused
        save_anchor = {project_path, project.name, audio_sent_path, import_unsaved, ui.overview_new, changed};
    else save_anchor.changed = save_anchor.changed || changed;
    const int new_pad = project_path.empty() ? ui.overview_new : -1; // the Set Overview's empty pad, at its first save
    if (project_path.empty()) ui.overview_new = -1;
    auto name = std::filesystem::path(path).stem().string();
    std::snprintf(project.name, sizeof(project.name), "%s", name.c_str());
    save_loop_files(*this, path); // the loops' lengths into the project, their audio beside it (docs/LOOPER.md)
    keep_chop();                  // Chop's slices into their WAV files (and older projects' chops)
    free_unused_samples();        // and no slot nothing uses (roadmap P3)
    PluginStates states;
    uint32_t late = 0;
    if (plugins) states = plugins->states(&late); // each plug-in's state as it is now, beside the project
    // Save As: its prints copied (F2d); an imported project's first save: its takes copied in (F3)
    const std::string from = project_path.empty() ? audio_staging_from : project_path;
    auto bytes = melodee::save_project(project, patterns, &states, &prints);
    write_jams(bytes, jams); // jam capture: the jams kept (a JAMS section)
    write_selected_track(bytes, ui.track, in_seq_mode(ui)); // issues 187, 201: it opens on this track and mode again
    uint32_t number = 0;
    if (app_profile().stock_projects) number = store->save(path, bytes, from);
    else { // issue 90: the file names the project's own copies of its samples (shell/project_samples.h), made first
        auto plan = plan_collect(project, path, [this](unsigned slot) {
            for (const auto& f : pending_files) if (f.slot == int(slot)) return true; // still being written: the next save
            return false;
        });
        auto played = samples_in_use(project, History {}); // what plays, not what only an undo could bring back (issue 185)
        if (ui.chop_sample < sample_slots) played[ui.chop_sample] = true;
        for (const auto& f : pending_files) if (f.slot >= 0) played[size_t(f.slot) % sample_slots] = true;
        leave_unplayed(plan, played);
        std::vector<std::pair<std::string, SampleChop>> chops;
        for (const auto& [slot, chop] : chops_due)
            for (const auto& c : plan) if (c.slot == slot && c.from != c.to) chops.emplace_back(c.to, chop);
        chops_due.clear();
        name_copies(project, plan);
        const auto left = take_unplayed(project, played);
        auto collected = melodee::save_project(project, patterns, &states, &prints);
        give_back(project, left);
        name_copies(project, plan, true); // the open project plays on from the files it has
        write_jams(collected, jams);
        write_selected_track(collected, ui.track, in_seq_mode(ui));
        number = store->save_collected(path, std::move(collected), std::move(bytes), std::move(plan), std::move(chops), from, replace);
    }
    if (new_pad >= 0) store->claim_pad(path, new_pad); // once the file is there (refused: claimed at the next first save)
    if (project_path.empty() && !audio_staging_from.empty()) audio_sent_path = path; // its takes play on from where they are
    project_path = path;
    plugins_late = late != 0;
    dirty = plugins_late; // a plug-in not read whole: still changed, until a save reads it
    import_unsaved = false;
    // Counted saved as the header shows it while it writes; refused, save_ends() makes it changed again if it was. An
    // edit made meanwhile sets `dirty` again and stays a change whichever way it ends.
    saves_out.push_back({number, path, project.name, audio_sent_path, false, false, false, changed});
    last_save = number;
    return number;
}

unsigned Context::save_ends() {
    if (!store) return 0;
    unsigned out = 0;
    for (const auto& end : store->take_save_ends()) {
        saves_ended.push_back(end);
        if (saves_ended.size() > 32) saves_ended.erase(saves_ended.begin());
        auto it = std::find_if(saves_out.begin(), saves_out.end(), [&](const SaveOut& s) { return s.number == end.number; });
        if (it == saves_out.end()) continue;
        const SaveOut s = std::move(*it);
        saves_out.erase(it);
        if (s.other) continue; // a project no longer open
        const bool written = end.refused == SaveRefusal::None;
        if (s.temp) { // the stock app's temp project: the project's own file and `dirty` are not its
            if (!written && end.number == last_temp) { out |= TempRefused; say_refused(end.refused, true); }
            continue;
        }
        if (written) {
            if (!s.gone) { // the card's file now; what saves still on their way carry is not in it
                bool after = false;
                for (const auto& o : saves_out) after = after || (!o.other && !o.temp && o.changed);
                save_anchor = {s.path, s.name, s.audio_sent, false, -1, after};
            }
            if (end.number == last_save) save_refused = false;
            continue;
        }
        if (end.number != last_save) continue; // a later save carries the same changes: its end says
        save_refused = true;
        dirty = dirty || save_anchor.changed; // as before it: changed (UNSAVED, the background save tries again, leaving asks), or clean
        project_path = save_anchor.path; // a first save refused: never saved, no file, no pad
        std::snprintf(project.name, sizeof(project.name), "%s", save_anchor.name.c_str());
        audio_sent_path = save_anchor.audio_sent;
        import_unsaved = save_anchor.import_unsaved;
        if (project_path.empty()) ui.overview_new = save_anchor.overview_new;
        say_refused(end.refused, dirty);
        out |= FileRefused;
    }
    return out;
}

Context::SaveState Context::save_state(uint32_t number) const {
    if (!number) return SaveState::Written;
    for (const auto& s : saves_out) if (s.number == number) return SaveState::Out;
    for (const auto& e : saves_ended) if (e.number == number) return e.refused == SaveRefusal::None ? SaveState::Written : SaveState::Refused;
    return SaveState::Written;
}

bool Context::file_save_out() const {
    for (const auto& s : saves_out) if (!s.other && !s.temp) return true;
    return false;
}

uint32_t Context::latest_save_out() const {
    uint32_t latest = 0;
    for (const auto& s : saves_out) if (!s.other) latest = std::max(latest, s.number);
    return latest;
}

void Context::say_refused(SaveRefusal why, bool unsaved) {
    if (!unsaved) { // nothing changed (the header says SAVED): only that this save failed, and why
        switch (why) {
        case SaveRefusal::Full: notice(ui::Icon::Save, "Failed \xc2\xb7 card full"); break;
        case SaveRefusal::NoCard: notice(ui::Icon::Save, "Failed \xc2\xb7 no card"); break;
        case SaveRefusal::ReadOnly: notice(ui::Icon::Save, "Failed \xc2\xb7 read only"); break;
        default: notice(ui::Icon::Warn, "Could not save"); break;
        }
        return;
    }
    switch (why) { // the Project page says it in full ("Could not save: card full")
    case SaveRefusal::Full: notice(ui::Icon::Warn, "Unsaved \xc2\xb7 card full"); break;
    case SaveRefusal::NoCard: notice(ui::Icon::Card, "Unsaved \xc2\xb7 no card"); break;
    case SaveRefusal::ReadOnly: notice(ui::Icon::Warn, "Unsaved \xc2\xb7 read only"); break;
    default: notice(ui::Icon::Warn, "Could not save"); break;
    }
}

void Context::file_gone() {
    if (project_path == save_anchor.path) save_anchor.path.clear();
    for (auto& s : saves_out) if (s.path == project_path) s.gone = true;
    project_path.clear(); // still open, but no longer on the card
}

// Roadmap P3: a sample slot no pad's layer plays, no undo or redo could bring back onto one, no file being made
// holds and Chop is not on is freed as the project is saved, its chop with it, and let go of by the library: the file
// keeps only what plays. Nothing is deleted from the card.
unsigned Context::free_unused_samples() {
    auto used = samples_in_use(project, edits);
    for (const auto& f : pending_files) if (f.slot >= 0) used[size_t(f.slot) % sample_slots] = true;
    if (ui.chop_sample < sample_slots) used[ui.chop_sample] = true;
    if (ui.browse.up()) used[unsigned(ui.browse.slot) % sample_slots] = true; // Samples' trim sheet (shell/browse_trim.h)
    unsigned freed = 0;
    for (unsigned n = 0; n < sample_slots; ++n) {
        if (!project.samples[n].used() || used[n]) continue;
        project.samples.edit(n) = SampleRef {};
        if (project.chops[n].used()) project.chops.edit(n) = SampleChop {};
        if (library) library->load(n, ""); // its audio let go (a full queue: replaced when the slot is next used)
        ++freed;
    }
    return freed;
}

uint32_t Context::save_project() { return save_project_to(project_path.empty() && store ? store->free_path("") : project_path); }

void Context::save_and_say() {
    if (!save_project()) return; // none asked for (no card, or a REVERT waiting: said)
    if (plugins_late) notice(ui::Icon::Warn, "Plug-in was busy"); // saved, one not as it is now: SAVE again
    else notice(ui::Icon::Save, project.name[0] ? notice_name(project.name) : std::string("Saved"));
}

// Background save (shell/autosave.h): into its own file; with none yet, a new one named after the project
// (an imported project keeps its name), else Project N. False when there is no card to save to.
bool Context::autosave() {
    if (!store) return false;
    std::string path = project_path;
    if (path.empty()) {
        const std::string name = project.name;
        path = name.empty() || name == "Untitled" ? store->free_path("") : store->named_path(name);
    }
    if (path.empty()) return false;
    save_project_to(path);
    return true;
}

// stock_projects (shell/app_profile.h): the background save goes into the stock app's temp project, as the stock
// app keeps one; the project's own file is written only by SAVE.
uint32_t Context::autosave_temp() {
    if (!store) return 0;
    keep_chop(); // the stock app writes Chop's slices into the temp project's copy of the sample as it goes
    PluginStates states;
    uint32_t late = 0;
    if (plugins) states = plugins->states(&late);
    plugins_late = late != 0;
    const uint32_t number = store->save_temp(melodee::save_project(project, patterns, &states, &prints), temp_serial);
    SaveOut out;
    out.number = number;
    out.temp = true;
    saves_out.push_back(out);
    last_temp = number;
    return number;
}

void Context::new_project(bool kit) {
    auto fresh = std::make_unique<Project>();
    auto bank = std::make_unique<PatternBank>();
    starting_project(*fresh, *bank);
    if (kit) melodee::load_sound(fresh->tracks[0], EngineKind::Sampler, 0); // an empty kit on track 1, for a kit on its way
    switch_to(*fresh, *bank, {});
}

void Context::switch_to(const Project& next, const PatternBank& bank, const std::string& path,
                        const std::array<std::vector<uint8_t>, max_plugins>* plugin_states, const PrintTable* next_prints) {
    send({Type::AllNotesOff, 255});
    if (printer) printer->leave_project();
    import_unsaved = false; // an MPC project's load sets it again once this is done (Shell::lights)
    prints = next_prints ? *next_prints : PrintTable {}; // a print still under way for the last project is dropped (print_tick)
    freeze_waiting = 0; // freeze plan F2b: its frozen tracks play live until their prints are checked and mapped again
    deep_hold = thawing = 0; // freeze plan F2d: its deep-frozen tracks' plug-ins are never loaded (plugins_asleep())
    deep_sent.fill(0);
    added_prints.fill({});
    for (unsigned t = 0; t < track_count; ++t) { ++freeze_serial[t]; if (frozen(t)) freeze_waiting |= 1u << t; }
    audio_stale = 0xffff; // freeze plan F3: its audio tracks' regions mapped again (the audio thread lets the last go)
    audio_peaks.reset();  // and their takes' overviews read again (another folder's)
    audio_prune = true;   // and its takes no pattern plays removed (nothing in its history can bring them back)
    audio_staging_from.clear(); // an import's own are set by its loader
    jams = JamList {}; jam.bars.clear(); jam_running = false; jam_scene = -1; // jam capture: the loader gives its own
    if (jam_auditioning) end_audition();
    ui.jam_sheet = false;
    publish_jams();
    for (auto& serial : audio_serial) ++serial;
    if (plugins) plugins->set_states(plugin_states ? *plugin_states : PluginStates {});
    project = next;
    patterns = bank;
    ++heavy_serial;
    auto keep = ui.pots;
    auto settings = ui.settings; // Melodee's own: they belong to no project
    auto pads_down = ui.held_pads; // the hand on the pads stays where it is
    // The browser's rows, cursor and drive: the library's folder in view, which a project does not change. The shell
    // copies them in only when the listing changes, so a new UiState would show an empty folder until then.
    const auto files_cursor = ui.files_cursor, files_count = ui.files_count;
    const auto files_drive = ui.files_drive;
    const auto project_cursor = ui.project_cursor, project_rows = ui.project_rows; // the Project list's, as it was left
    // The Set Overview's Play (shell/set_overview.h): the project it opened comes in under the Overview, the pad still
    // picked, and is played once it is in (overview_tick). Left meanwhile: as any load.
    const bool overview_waits = overview_load > load_ended && ui.page == PageId::Overview;
    const auto overview_page = ui.overview_page;
    const auto overview_pick = ui.overview_pick;
    const bool usb_port_user_set = ui.usb_port_user_set;
    const bool usb_host_boot_user_cleared = ui.usb_host_boot_user_cleared;
    const uint64_t usb_boot_clear_mount_id = ui.usb_boot_clear_mount_id;
    const uint32_t usb_role_rev = ui.usb_role_rev;
    ui = UiState {};
    if (overview_waits) { ui.page = PageId::Overview; ui.overview_page = overview_page; ui.overview_pick = overview_pick; }
    ui.pots = keep;
    ui.held_pads = pads_down;
    ui.settings = settings;
    ui.usb_port_user_set = usb_port_user_set;
    ui.usb_host_boot_user_cleared = usb_host_boot_user_cleared;
    ui.usb_boot_clear_mount_id = usb_boot_clear_mount_id;
    ui.usb_role_rev = usb_role_rev;
    ui.files_cursor = files_cursor; ui.files_count = files_count; ui.files_drive = files_drive;
    ui.project_cursor = project_cursor; ui.project_rows = project_rows;
    if (!path.empty()) project_list_opened = false; // it opens next on the project loaded (issue 178)
    for (auto& pot : ui.pots) pot.bound = 0; // pick the new values up again
    edits.clear();                            // its edits were made to another project
    chain_lead = -1;                          // and its chain of sequences
    take_edit.reset(); take_track = -1;
    free_take = {}; // a Free pattern growing in the project before
    if (host_recording() && host.recorder().slot() == TakeRecorder::note_slot) send({Type::RecordStop});
    note_take_drop(); // a take's notes would go into the project before
    audio_free_edit.reset(); loop_take = {}; // and an audio take or a loop's commit on its way to it (D13)
    for (auto& h : held_notes) h.key = -1;
    ui.lead_pattern = project.tracks[0].pattern; // as the audio thread starts it
    free_retired();
    send_reload(new ProjectPack(project, patterns), false);
    ui.loading = true; // the Loading sheet until it is built and its samples are in (reload_tick)
    ui.loading_since = loading_moved = now;
    loading_instruments.reset();
    for (unsigned n = 0; n < sample_slots; ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || ref.path[0] != '/') continue;
        if (SampleLibrary::instrument_path(ref.path)) { loading_instruments.set(n); ++ui.loading_instruments; ++ui.loading_files; }
        else ++ui.loading_samples;
    }
    ui.loading_total = ui.loading_left = uint16_t(ui.loading_samples + ui.loading_files);
    send_click(); // the metronome is Melodee's, and no take is running now
    send_repeat_velocity();
    if (stock_sequencer()) { // the stock app's Rec Quant is the project's (data.quantiser), and its Note Repeat swings with Time Correct
        if (project.stock_seq.on) ui.settings.rec_quantize = project.stock_seq.rec_quantize;
        stock_seq_send(*this);
    }
    send_mute_kind();
    send_slice_fade();
    project_path = path;
    if (store) store->opened(path); // a file of its own: the one the next start resumes
    dirty = false;
    for (auto& s : saves_out) s.other = true; // the last project's saves end as they end, nothing here hangs on them
    save_anchor = {path, project.name, {}, false, -1};
    last_save = last_temp = 0;
    save_refused = false;
    held_leave = {}; // a way out waiting for the last project's save: this one is open now
    samples_to_load = 0; // every sample slot again, a few each tick
    slots_waiting.clear();
    load_loop_files(*this, path); // its loops, from beside its file (docs/LOOPER.md)
    midi_audio_sent.fill(0);      // roadmap P4 (M5): the MIDI tracks' inputs told again
    sysex_on_load(*this);         // and their SysEx sent where ON LOAD says (M4)
}

bool Context::reformat() {
    send({Type::AllNotesOff, 255});
    free_retired();
    return send_reload(new ProjectPack(project, patterns), true); // the same project: its loops stay
}

bool Context::send_reload(ProjectPack* pack, bool keep_loops) {
    if (reloading.pack) { // the audio thread is still on its way to park: this pack instead of the one waiting
        delete reloading.pack;
        reloading.pack = pack;
        reloading.keep_loops = reloading.keep_loops && keep_loops; // a new project's loops win over keeping the last
        return true;
    }
    if (host.parking())
        if (uint32_t serial = host.park()) {
            reloading = {pack, keep_loops, serial, now, host.blocks_rendered()};
            return true;
        }
    Command c {Type::Reload};
    c.pack = pack;
    c.value = keep_loops;
    note_key_sent.reset(); // the pack's key is this moment's: told again as it is after it
    if (host.send(c)) return true;
    delete pack;
    return false;
}

void Context::reload_tick() {
    if (reloading.pack) {
        if (host.parked(reloading.serial)) {
            // The audio thread is still: the project is built here, the time it takes costing no block its deadline.
            auto t0 = std::chrono::steady_clock::now();
            host.reload(*reloading.pack, reloading.keep_loops);
            host.resume(reloading.serial); // and it plays on, faded in from silence
            load_us = uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            delete reloading.pack; // the last project's patterns go with it
            reloading = {};
            note_key_sent.reset(); // the project came with its own key: told again as it is now
            free_retired();
        } else {
            // Not parked yet. The audio thread not running (no block since the park was asked for: the device closing
            // or reopening), or not parking in time: the park called off and a Reload sent, built where it always was.
            uint32_t waited = now - reloading.since;
            bool stalled = waited >= park_stalled_ms && host.blocks_rendered() == reloading.blocks;
            if (!stalled && waited < park_patience_ms) return;
            host.resume(reloading.serial);
            Command c {Type::Reload};
            c.pack = reloading.pack;
            c.value = reloading.keep_loops;
            if (!host.send(c)) delete reloading.pack;
            reloading = {};
            note_key_sent.reset();
        }
    }
    if (!ui.loading) return;
    // Built: the Loading sheet stays until every sample slot has been asked for again and read, its instruments'
    // files landed with them (or nothing has come in for 20 s). What is in is counted for its rows and its bar.
    // (No library, no samples to wait for: the host tests' and the monkey's shells.)
    unsigned waiting = library ? library->loads_waiting() : 0;
    unsigned asked = library ? std::min<unsigned>(samples_to_load, sample_slots) : sample_slots;
    unsigned unasked = sample_slots - asked;
    unsigned samples_in = 0, files = 0, files_in = 0;
    for (unsigned n = 0, span = unsigned(project.samples.span()); n < span; ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || ref.path[0] != '/') continue;
        const SampleLibrary::SlotLoad load = library && n < asked ? library->slot_load(n) : SampleLibrary::SlotLoad {};
        if (!loading_instruments.test(n)) { samples_in += load.settled; continue; }
        if (load.parts) { files += load.parts; files_in += load.parts_in; } // its own file read: its files counted
        else { files += 1; files_in += load.settled; }                      // not read yet, or it could not be
    }
    if (!library) { samples_in = ui.loading_samples; files_in = files; }
    if (samples_in != ui.loading_samples_in || files_in != ui.loading_files_in || files != ui.loading_files) loading_moved = now;
    ui.loading_samples_in = uint16_t(samples_in);
    ui.loading_files = uint16_t(files);
    ui.loading_files_in = uint16_t(files_in);
    ui.loading_total = uint16_t(ui.loading_samples + files);
    ui.loading_left = uint16_t(ui.loading_total - std::min<unsigned>(samples_in + files_in, ui.loading_total));
    if (ui.loading_total) ui.loading_bar = std::max<uint16_t>(ui.loading_bar, uint16_t(1000u * (ui.loading_total - ui.loading_left) / ui.loading_total));
    ui.loading_slot = library ? int16_t(library->loading_now()) : int16_t(-1);
    bool in = !reloading.pack && !unasked && slots_waiting.empty() && !waiting;
    if (!in && now - loading_moved < loading_most_ms) return;
    ui.loading = false;
    ui.loading_left = 0;
#if defined(__GLIBC__)
    malloc_trim(0); // what the last project's samples and patterns held, given back to the system
#endif
}

// The sample browser's place for a kind of track: 0 a kit, 1 a keygroup, 2 an audio track, 3 anything else.
unsigned Context::browse_kind() const {
    switch (project.tracks[ui.track % track_count].engine) {
    case EngineKind::Sampler: return 0;
    case EngineKind::Keygroup: return 1;
    case EngineKind::Audio: return 2;
    default: return 3;
    }
}

// Samples opened for the selected track: opened last for the same kind of track, as it was left; for another, that
// one's place kept and this kind's taken up, where it was left, else the card's top.
void Context::browse_for_track() {
    if (!library) return;
    const unsigned kind = browse_kind();
    // A KEYGROUP track's browser lists keygroups first, and the expansions holding them (shell/packs.h).
    const bool resort = packs::keygroups_first() != (kind == 1) || packs::shelf_sort() != ui.settings.shelf_order % 3;
    packs::prefer_keygroups(kind == 1);
    packs::set_shelf_sort(ui.settings.shelf_order); // Settings' Expansions row (issue 105)
    if (resort) library->rescan();
    if (files_kind == int(kind)) return;
    if (files_kind >= 0) {
        files_places[unsigned(files_kind)][ui.files_drive % 2] = {library->folder(), ui.files_cursor, true};
        files_drives[unsigned(files_kind)] = uint8_t(ui.files_drive % 2);
    }
    files_kind = int(kind);
    const uint8_t drive = uint8_t(files_drives[kind] % 2);
    const auto& back = files_places[kind][drive];
    files_row_wanted = back.set ? back.row : -1;
    ui.files_drive = drive;
    library->browse(Drive(drive), back.set ? back.folder : std::string());
}

void Context::open(PageId page) {
    if (page_hidden(page)) return; // an app built from Melodee's code without this page (shell/app_profile.h)
    if (page == PageId::Scenes && !sequences_on(ui)) page = PageId::Patterns; // Settings > SEQ > Sequences Off: no Sequences page (Back, a lesson, a remembered page)
    if (stock_sequencer() && page != ui.page) stock_seq_opening(*this, page); // the stock app's Step Edit and Time Correct
    if (page != PageId::Roll) ui.roll_select = false; // SELECT lasts while Roll is open
    if (page != PageId::Scenes) ui.scene_capture = false; // CAPTURE waits for a pad on Scenes only
    ui.sounds_step = -1; // Step Edit's sounds on the pads close with any page opened (shell/step_sounds.h)
    if (page != ui.page) ui.midi_editing = ui.usage_open = false; // the stock app's MIDI Config opens on its list, no row taken
    if (page == PageId::Samples) browse_for_track();
    // A PLUGIN track's sounds are the plug-ins on the card (Sample Select, or Sounds from anywhere).
    if (page == PageId::Sounds && track().engine == EngineKind::Plugin && plugins) { open_plugin_picker(UiState::PluginTarget::Instrument); return; }
    if (page == PageId::Edit && track().engine == EngineKind::Plugin) { // a plug-in's parameters live on Stage's B1 EDIT
        stage_go(ui, EngineKind::Plugin, StageKind::PluginEdit);
        page = PageId::Stage;
    }
    if (page == PageId::Trim) { // Trim lives on Stage now: a kit's B1 TRIM (the sampler pages' B1 and Chop come here)
        if (track().engine == EngineKind::Sampler) stage_go(ui, 0, 0);
        page = PageId::Stage;
    }
    if (page != ui.page) punch_release(); // a pad held over a page change would never let go
    if (page != ui.page && ui.page == PageId::Chop) for (unsigned n = 0; n < 16; ++n) slice_release(n); // and a slice hit held (issue 24)
    if (page == PageId::Chop && ui.page != PageId::Chop) // a visit to Chop: what B1 CANCEL puts back (D14-A)
        chop_visit = {true, false, chop_of(ui), ui.chop_sample < sample_slots ? project.chops[ui.chop_sample] : SampleChop {}};
    if (page != PageId::Stage && page != PageId::Chop) ui.chop_held = false; // the stock app's Chop mode ends with Sample mode
    if (page == PageId::Tracks || page == PageId::Sends) page = PageId::Mixer; // gone with the mixer (docs/MIXER_PLAN.md step 6)
    if (page != PageId::Stage && page != PageId::Plugins && page != PageId::Modules && page != PageId::Samples && page != PageId::Record)
        ui.new_for = -1; // an empty track's Stage left: no going back to where it was picked
    if (page != PageId::Samples) ui.new_kit = -1;
    ui.sheet_open = false;
    ui.move_open = false;
    ui.map_open = false;
    ui.loop_sheet = false;
    ui.layer_load = -1; // Layers' LOAD sets it after opening Samples
    // FX Select on a loop track is set by its caller after this, and on a submix (Shift + Knob FX on the mixer). The
    // chain's own side pages (the plug-in picker, a plug-in's presets) keep it, so coming back lands on that chain.
    auto chain_side = [](PageId p) { return p == PageId::Rack || p == PageId::Plugins || p == PageId::Modules || p == PageId::PluginPresets; };
    if (!(chain_side(page) && chain_side(ui.page))) { ui.fx_loop = -1; ui.fx_sub = -1; ui.picker_door = UiState::PickerDoor::None; }
    ui.picker_open = false;
    ui.fx_panel = ui.fx_panel_device = false; // an effect's full page closes with the page
    ui.note_fx_panel = false;                 // and a MIDI FX's
    ui.song_export = false;
    if (ui.jam_sheet) open_jams(false); // JAMS closes (what it plays stops)
    if (ui.page == PageId::Sounds && page != PageId::Sounds) audition(-1);
    if (page != ui.page) {
        if (ui.copying == UiState::Copying::Bars) ui.stop_copying(); // Song left, by any key or pad: what was in hand there is put down (issue 129)
        push_back_stack(ui, page);
        ui.page = page;
        if (page == PageId::Roll) ui.roll_arm_told = false;
    }
    remember_editor(ui, page); // Seq on Patterns comes back to it (shell/page_stack.h)
    if (page == PageId::Roll) { // a kit's Roll opens on its pads' rows: the bank in view, the last pad's row
        const auto& t = track();
        if (t.engine == EngineKind::Sampler && !t.levels) {
            unsigned low = sampler_first_note + t.bank % sampler_banks * 16;
            if (ui.roll_key < low || ui.roll_key >= low + 16) ui.roll_key = uint8_t(sampler_first_note + t.last_pad % sampler_pads);
        } else {
            roll_open(pattern(), ui, roll_lane(t)); // a line whose notes lie outside the rows in view (16 Levels: its pitches): the view onto them
        }
    }
    if (page == PageId::Sounds) {
        // The cursor starts on the loaded sound, under STARRED and RECENT.
        ui.sounds_filter = 0;
        ui.sounds_cursor = uint16_t(sound_lead_rows + track().preset);
    }
}

void Context::back() {
    if (ui.sheet_open || ui.map_open || ui.picker_open || ui.move_open || ui.fx_panel || ui.note_fx_panel) { // a sheet, map, picker or an effect's page first
        ui.sheet_open = ui.map_open = ui.picker_open = ui.move_open = ui.fx_panel = ui.note_fx_panel = false;
        return;
    }
    open(back_target(ui)); // open() finds it on the stack and drops it and what came after
}

void Context::select_track(unsigned t) {
    if (ui.page == PageId::Sounds) audition(-1);
    stage_tick(UINT32_MAX); // a sound still waiting to load lands on the track it was turned on
    if (t % track_count != ui.track) ui.note_knobs = 0; // Record's knobs are the input's again
    if (t % track_count != ui.track) close_note_fx(ui); // a MIDI FX's full page, sheet or picker is its track's
    ui.track = uint8_t(t % track_count);
    ui.held_step = -1;
    ui.held_trig = false;
    ui.held_step_button = false;
    if (ui.page == PageId::Sounds) ui.sounds_cursor = uint16_t(sound_lead(ui) + track().preset);
    if (ui.page == PageId::Edit && track().engine == EngineKind::Plugin) open(PageId::Edit); // to Stage's B1 EDIT
}

void Context::note(unsigned t, int key, int velocity) {
    int top = project.tracks[t % track_count].engine == EngineKind::Sampler ? int(sampler_last_key) : 127; // kit pads in banks F-H
    if (key < 0 || (key & 0xff) > top) return;
    bool quiet = from_midi && !((midi_echo >> (t % track_count)) & 1); // a MIDI track echoes what came in (roadmap P4, M3)
    Command c {velocity ? Type::NoteOn : Type::NoteOff, uint8_t(t), uint8_t(quiet ? 1 : 0), uint16_t(key), int16_t(velocity)};
    send(c);
    if (velocity && t % track_count == ui.track && project.tracks[ui.track].engine == EngineKind::Sampler && (key & 0xff) >= int(sampler_first_note))
        follow_zone(unsigned((key & 0xff) - int(sampler_first_note)), int8_t(uint8_t(key >> 8)), velocity);
}

void Context::follow_zone(unsigned kit, int semitones, int velocity) {
    const auto& sound = track().pads[kit % sampler_pads];
    if (!library || !sound.used() || !project.samples[sound.sample % sample_slots].instrument()) return;
    int zone = library->zone_at(sound.sample, std::clamp(60 + int(sound.pitch) + semitones, 0, 127), velocity);
    if (zone >= 0) ui.zone = uint16_t(zone);
}

// One key of a pad press: to Note Repeat when it is on, else to the arp when
// that is on, else straight to the engine; every press also goes into the ring
// Capture reads (roadmap P5).
void Context::key(int k, int velocity, bool down, int cutoff) {
    auto& t = track();
    if (t.repeat) {
        Command c {Type::RepeatKey, ui.track, 0, uint16_t(k), int16_t(down ? velocity : 0)};
        c.position = uint32_t(cutoff + 1); // a 16 Levels Filter pad's cutoff, kept on its repeats
        send(c);
    } else if (t.arp) {
        Command c {Type::ArpKey, ui.track, 0, uint16_t(k), int16_t(down ? velocity : 0)};
        c.position = uint32_t(cutoff + 1); // a 16 Levels Filter pad's cutoff, kept on its repeats
        if (down || !t.arp_latch) send(c);
    } else {
        note(ui.track, k, down ? velocity : 0);
    }
    if (!down) record_release(k);
    if (down && !t.repeat && !t.arp) record(k, velocity); // repeated or arpeggiated, the press is not heard: its notes are written as they play (take_arp_notes)
    keep_played(ui.track, k, velocity, down); // roadmap P5: always, for Capture
}

// Let go of whatever this pad started, on the track it played (as record_key() plays its source track).
// A latched arp plays on, without the pad's pressure.
void Context::release_pad(unsigned pad) {
    pad %= surface_pads;
    auto& keys = pad_keys[pad];
    if (std::none_of(keys.begin(), keys.end(), [](int32_t k) { return k >= 0; })) return;
    uint8_t selected = ui.track;
    ui.track = uint8_t(pad_track[pad] % track_count);
    auto& t = track();
    for (auto& k : keys)
        if (k >= 0) {
            if (!t.repeat && t.arp && t.arp_latch && t.engine != EngineKind::Sampler) send({Type::Pressure, ui.track, 0, uint16_t(k), 0});
            key(k, 0, false); k = -1;
        }
    ui.track = selected;
}

namespace {
// 16 Pitches (UiState::pitches, a device with 32 pads): pitch pad n (0-15) of the kit's pad `pad`, in semitones
// from its sample, up the key from the key's root, the sample its own note (as 16 Levels' Scale, kit_root_shift()).
int pitch_pad_semitones(const Project& project, const Track& track, unsigned pad, unsigned n, int octave) {
    const auto& sound = track.pads[pad % sampler_pads];
    const int own = root_shift(project, sound);
    int root = ((int(project.root) + track.transpose - own) % 12 + 12) % 12;
    if (root > 6) root -= 12;
    return root + level_scale_step(project, n % 16) + 12 * octave;
}
} // namespace

void Context::play_pad(unsigned pad, uint8_t velocity, bool down) {
    pad %= surface_pads;
    release_pad(pad);
    if (!down) return;
    pad_track[pad] = ui.track;
    auto& t = track();
    if (!t.repeat && t.arp && t.arp_latch && !held_pads()) { // a fresh latch: the old keys go
        send({Type::Arp, ui.track, 0, 0, 0}); send({Type::Arp, ui.track, 0, 0, 1});
    }
    if (t.engine == EngineKind::Sampler) { // the pads are the kit's, in the bank in view
        if (t.levels) { // 16 Levels: one kit pad, soft to loud, its filter swept, or in pitch
            auto level = levels_of(project, t, pad);
            ui.levels_hit = int8_t(pad); ui.levels_value = int16_t(level.shown);
            if (level.none) return; // Zones: a pad past the instrument's last key; Chords: a pad with no chord
            if (LevelsKind(t.levels_kind % unsigned(LevelsKind::Count)) == LevelsKind::Chords && !drum_pads(t)) {
                // Chords: the pad's sample at each note of the progression's chord, as so many notes of the pad
                std::array<int, notes_per_step> chord {};
                unsigned count = levels_chord(t, pad, chord);
                for (unsigned n = 0; n < count; ++n) {
                    pad_keys[pad][n] = pad_note(int(sampler_first_note + t.levels_pad), levels_chord_semitones(chord[n], levels_root_shift(project, t)));
                    key(pad_keys[pad][n], velocity, true); // played, recorded and kept as any pad's note
                }
                follow_zone(t.levels_pad, level.semitones, velocity);
                return;
            }
            pad_keys[pad][0] = pad_note(int(sampler_first_note + t.levels_pad), level.semitones); // what it plays, so Seq Record keeps it
            int v = level.velocity ? level.velocity : velocity;
            if (t.repeat || t.arp) { // Note Repeat or the arp: the level repeats, its release lets go of it (a Note On pad too)
                key(pad_keys[pad][0], v, true, level.cutoff);
                follow_zone(t.levels_pad, level.semitones, v);
                return;
            }
            keep_played(ui.track, pad_keys[pad][0], v, true); // roadmap P5: Capture keeps it (its release goes through key())
            Command c {Type::PadNote, ui.track, uint8_t(level.semitones + 64), t.levels_pad, int16_t(v)};
            c.position = uint32_t(level.cutoff + 1);
            send(c);
            follow_zone(t.levels_pad, level.semitones, v);
            const bool tuned = t.levels_scale != Track::no_stock_scale && LevelsKind(t.levels_kind % unsigned(LevelsKind::Count)) == LevelsKind::Tune;
            record(pad_keys[pad][0], v, level.cutoff, tuned ? step_tuned : 0); // with its cutoff (roadmap P3), the stock app's Tune marked
            return;
        }
        if (ui.pitches && pad >= 16) { // 16 Pitches: the last pad up the key (a 32-pad device's right 16)
            const int semitones = std::clamp(pitch_pad_semitones(project, t, t.last_pad, pad - 16, ui.pitches_octave), -64, 63);
            pad_keys[pad][0] = pad_note(int(sampler_first_note + t.last_pad % sampler_pads), semitones);
            key(pad_keys[pad][0], velocity, true);
            return;
        }
        unsigned kit = view_kit_pad(t, ui, pad); // past 15: the next bank (the Move's right 16), its rows moved (shell/pads_in_view.h)
        t.last_pad = uint8_t(kit);
        if (ui.page == PageId::Motion) motion_pad_take(project, ui, pattern(), kit); // Motion: the pad's first lane in hand (pick Q3 a)
        pad_keys[pad][0] = int16_t(sampler_first_note + kit);
        key(pad_keys[pad][0], velocity, true);
        return;
    }
    if (!t.used()) return;
    if (ui.prog_storing) prog_store_pad(*this, pad); // Keys storing a chord: it goes on this pad, then the pad plays it
    if (t.levels) { // 16 Levels on a synth: the last note on all sixteen, soft to loud or in pitch; Scale the key's notes
        auto level = levels_of(project, t, pad);
        ui.levels_hit = int8_t(pad); ui.levels_value = int16_t(level.shown);
        if (level.none) return; // Chords: a pad with no chord
        if (LevelsKind(t.levels_kind % unsigned(LevelsKind::Count)) == LevelsKind::Chords && !drum_pads(t)) { // the progression's chord
            std::array<int, notes_per_step> chord {};
            unsigned count = levels_chord(t, pad, chord);
            for (unsigned n = 0; n < count; ++n) {
                pad_keys[pad][n] = int16_t(std::clamp(chord[n], 0, 127));
                key(pad_keys[pad][n], velocity, true);
            }
            return;
        }
        pad_keys[pad][0] = int16_t(level.key >= 0 ? level.key : std::clamp(int(t.last_note) + level.semitones, 0, 127));
        key(pad_keys[pad][0], level.velocity ? level.velocity : velocity, true);
        return;
    }
    int v = t.layout == PadLayout::Levels ? level_velocity(pad) : velocity;
    if (ui.page == PageId::Sounds) v = ui.audition_velocity;
    std::array<int, notes_per_step> keys {};
    unsigned count = 1;
    keys[0] = shifted_pad_note(project, t, pad, ui.pad_shift).key;
    if (drum_pads(t) && t.engine == EngineKind::Midi) t.last_pad = uint8_t(16 * drum_bank(t) + pad % 16); // the drum PADS' K2 maps (roadmap P4)
    if ((t.chord || t.layout == PadLayout::Prog) && t.layout != PadLayout::Levels) count = chord_notes(project, t, pad, keys); // Prog: the pad's chord
    if (!count) return; // a Prog pad with no chord on it
    if (t.layout != PadLayout::Levels) t.last_note = uint8_t(std::clamp(keys[0], 0, 127));
    for (unsigned n = 0; n < count; ++n) {
        pad_keys[pad][n] = int16_t(std::clamp(keys[n], 0, 127));
        key(pad_keys[pad][n], v, true);
    }
    ui.chord_pad = int8_t(pad);
}

// Seq Record while playing: the note lands where it was heard (its pad's or MIDI
// message's stamp less the output latency, on the nearest tick: by the time the
// MIDI thread sees it the playhead has moved on), or with Rec Quantize on
// (Shift + Pad 10) on the nearest step of the pattern's Q. A note moved ahead of the playhead is skipped
// once by the audio thread, as it was heard live.
void Context::record(int key, int velocity, int cutoff, uint8_t flags) {
    if (!ui.recording || !host.playing()) return;
    // The count-in's last sixteenth: a hit meant for the first beat, a little early (or seen before the count-in's
    // end reached this thread), goes on the take's first tick, and is not played again there.
    const bool early = host.count_in() != 0;
    if (early && (host.song_playing() || host.count_in_ticks() > sixteenth_ticks)) return;
    if (frozen(ui.track)) return; // freeze plan F2b: a frozen track takes no recording (for now)
    auto& p = pattern();
    int position = 0;
    uint32_t ticks = 0;
    if (early) { // no tick played yet: where the pattern starts
        Speed sp = speed_of(track().speed);
        position = int(uint64_t(host.count_in_from() % std::max<uint32_t>(p.length, 1)) * sp.num / sp.den);
        ticks = host.count_in_from() + 1; // as ticks() reads just after the first tick played (place_at)
    } else if (!host.heard_place(ui.track, hit_ns, position, ticks)) { position = host.position_of(ui.track); ticks = host.ticks(); }
    int playhead = early ? position : host.position_of(ui.track);
    if (playhead < 0) return;
    uint32_t pass = early ? 0 : host.pass_of(ui.track);
    // A launch waits (a new take, or Launch): the pattern written is the launched one, which starts from its top on
    // that bar; the hit lands before its top, in its last bars, and the playhead counts the same way.
    if (!early && launch_waits(ticks, position)) {
        pass = 0;
        if (!launch_waits(host.ticks(), playhead)) playhead = 0; // it took over meanwhile: at its top
    }
    // A kit lane of its own length: the hit lands where its lane was, as the lane plays (shell/record_place.h).
    const uint32_t loop = p.lane_length(uint8_t(key));
    const bool lane = loop < p.length;
    uint32_t at = lane_tick(position, pass, p.length, loop);
    bool ahead = early;
    if (ui.settings.rec_quantize) {
        uint32_t snapped = quantise_tick(p, at); // past the last step: the first, next time round
        if (snapped >= loop) snapped = 0;              // its lane's last step too
        ahead = early || still_ahead(at, snapped, lane ? int(lane_tick(playhead, pass, p.length, loop)) : int(wrap_tick(playhead, p.length)),
                                     lane ? loop : p.length);
        at = snapped;
    }
    Event e;
    e.tick = at; e.length = note_ticks(p.q()); e.key = uint8_t(key); e.pitch = int8_t(key >> 8); e.velocity = uint8_t(std::clamp(velocity, 1, 127));
    if (cutoff >= 0 && track().engine == EngineKind::Sampler) e.cutoff = uint8_t(std::min(cutoff, stock_level_cutoff_base + 15) + 1); // roadmap P3 (the stock app's levels past 100)
    e.flags = flags; // the stock app's 16 Levels Tune (step_tuned)
    if (note_slice(key) >= 0 && track().engine == EngineKind::Sampler) e.slice = uint8_t(note_slice(key) + 1); // issue 24: a slice hit
    if (!p.add(e)) { notice(ui::Icon::Pattern, "Clip full"); return; }
    sync_pattern(ui.track, track().pattern);
    if (ahead) { Command c {Type::Recorded, ui.track, track().pattern, uint16_t(key)}; c.position = at; send(c); }
    for (auto& h : held_notes)
        if (h.key < 0) { h = {key, ui.track, track().pattern, at, ticks}; break; }
}

// A recorded note let go: it is as long as it was held (from its press to its release, both as heard). A key whose
// pressure was taken goes back to none on its lane, so the next pass's note does not start pressed.
void Context::record_release(int key) {
    if (key >= 0 && key < 128 && pressure_taken[ui.track % track_count].test(size_t(key))) {
        pressure_taken[ui.track % track_count].reset(size_t(key));
        record_motion(motion_lane(motion_pressure, unsigned(key)), 0);
    }
    for (auto& h : held_notes) {
        if (h.key != key || h.track % track_count != ui.track % track_count) continue; // the same key on another track is its own
        h.key = -1;
        auto& p = patterns.at[h.track % track_count][h.pattern % pattern_count];
        int position = 0;
        uint32_t ticks = 0;
        if (!host.heard_place(h.track, hit_ns, position, ticks)) ticks = host.ticks();
        int32_t held = int32_t(ticks - h.since); // let go before the first tick (an early hit): the shortest
        for (size_t n = p.lower(h.tick); n < p.events.size() && p.events[n].tick == h.tick; ++n)
            if (p.events[n].key == uint8_t(key) && p.events[n].pitch == int8_t(key >> 8) && p.events[n].slice == uint8_t(note_slice(key) + 1)) {
                p.events[n].length = note_ticks(uint64_t(std::max<int32_t>(held, 1)));
                sync_pattern(h.track, h.pattern);
                break;
            }
        return;
    }
}

namespace {
// The Motion lane a stock step's value (app_profile stock_steps) lands on, in Melodee's units.
PadParam stock_lane(StockValue k) {
    switch (k) {
    case StockValue::Volume: return PadParam::Level;
    case StockValue::Attack: return PadParam::Attack;
    case StockValue::Decay: return PadParam::Decay;
    case StockValue::Release: return PadParam::Release;
    case StockValue::VelSense: return PadParam::VelocitySense;
    case StockValue::Cutoff: return PadParam::FilterCutoff;
    case StockValue::Resonance: return PadParam::FilterResonance;
    case StockValue::FAttack: return PadParam::FilterAttack;
    case StockValue::FDecay: return PadParam::FilterDecay;
    case StockValue::FRelease: return PadParam::FilterRelease;
    default: return PadParam::FilterAmount;
    }
}
} // namespace

void Context::set_param(unsigned t, int id, int value) {
    auto& tr = project.tracks[t % track_count];
    if (id < 0 || unsigned(id) >= max_params) return;
    tr.params[size_t(id)] = int16_t(value);
    send({Type::Param, uint8_t(t), 0, uint16_t(id), int16_t(value)});
}

void Context::load_sound(unsigned t, EngineKind kind, unsigned sound) {
    auto& tr = project.tracks[t % track_count];
    const NoteFxChain note_fx = tr.note_fx;
    bool engine_changed = tr.engine != kind;
    const auto& info = engine_info(kind);
    const UserSound* own = sound >= info.sound_count ? user_sound(kind, sound - info.sound_count) : nullptr;
    if (own) { // a sound of one's own: its values and routes, as saved
        tr.engine = kind; tr.preset = uint16_t(sound); tr.params = own->params; tr.mods = own->mods; tr.name_from(own->name);
        if (engine_changed) send({Type::Engine, uint8_t(t), 0, uint16_t(kind), 0});
        for (unsigned p = 0; p < info.param_count; ++p) send({Type::Param, uint8_t(t), 0, uint16_t(p), tr.params[p]});
        for (unsigned r = 0; r < mod_routes; ++r) { Command c {Type::Mod, uint8_t(t), 0, uint16_t(r)}; c.route = tr.mods[r]; send(c); }
    } else {
        melodee::load_sound(tr, kind, sound);
        if (engine_changed) send({Type::Engine, uint8_t(t), 0, uint16_t(kind), 0});
        send({Type::Sound, uint8_t(t), 0, uint16_t(tr.preset), 0});
    }
    if (const NoteFxChain next = tr.note_fx; !same_note_fx(note_fx, next)) { // made a kit: without its MIDI FX, told to the audio thread
        tr.note_fx = note_fx;
        restore_note_fx(t, next);
    }
    if (t == ui.track) {
        // Keep it at the top of the recent list.
        unsigned w = 1;
        std::array<uint16_t, 8> recent {};
        recent[0] = tr.preset;
        for (unsigned r = 0; r < ui.recent_count && w < recent.size(); ++r) if (ui.recent[r] != tr.preset) recent[w++] = ui.recent[r];
        ui.recent = recent; ui.recent_count = uint8_t(w);
        ui.auditioning = -1;
    }
}

void Context::audition(int sound) {
    auto& t = track();
    if (sound == ui.auditioning) return;
    if (sound < 0 || sound == t.preset) {
        // Back to the sound the track holds, edits included.
        const auto& info = engine_info(t.engine);
        for (unsigned p = 0; p < info.param_count; ++p) send({Type::Param, ui.track, 0, uint16_t(p), t.params[p]});
        ui.auditioning = -1;
        return;
    }
    const auto& info = engine_info(t.engine);
    if (unsigned(sound) >= info.sound_count) { // one's own: its values
        const UserSound* own = user_sound(t.engine, unsigned(sound) - info.sound_count);
        if (!own) return;
        for (unsigned p = 0; p < info.param_count; ++p) send({Type::Param, ui.track, 0, uint16_t(p), own->params[p]});
    } else {
        send({Type::Sound, ui.track, 0, uint16_t(sound), 0});
    }
    ui.auditioning = int16_t(sound);
}

bool Context::show_drawn(Binding& b) {
    const auto* m = motion_point_for(*this, b);
    if (m) b.value = std::clamp<int>(m->value, b.min, b.max);
    return m != nullptr;
}

void Context::apply(const Binding& b, int value) {
    using Kind = Binding::Kind;
    value = std::clamp(value, b.min, b.max);
    if (motion_point_take(*this, b, value)) return; // drawing on Motion: the point under the cursor (shell/motion_points.h)
    if (b.kind == Kind::NoteFxValue) { // a MIDI FX: the job asks on a frozen track and keeps the turn's undo step itself
        const unsigned slot = note_fx_binding_slot(b.id);
        if (slot < note_fx_slots && track().note_fx.slots[slot].kind == note_fx_binding_kind(b.id)) set_note_fx(slot, note_fx_binding_param(b.id), value);
        return;
    }
    if (b.kind == Kind::MotionLane) { // Motion's card: the lane's own card turns (a kit pad's lane: that pad selected first)
        auto& t = track();
        const int lane = int(b.id);
        if (t.engine == EngineKind::Sampler && is_pad_lane(lane_param(lane)) && lane_param(lane) != motion_pad_mute)
            t.last_pad = uint8_t(lane_pad(lane) % sampler_pads);
        Binding own = lane_binding(t, ui.track % track_count, lane, &project, true);
        if (own.bound()) apply(own, value); // none: the lane's parameter is gone (or a CC): nothing to turn
        return;
    }
    if ((b.kind == Kind::Root || b.kind == Kind::Scale) && frozen_key_edit(b.kind == Kind::Root, value)) return;
    if (frozen_edit(freeze_scope(project, ui, b))) return; // freeze plan F2c: what a frozen track's prints hold asks "Unfreeze track N?" first
    touch_gesture(b); // one undo step per control's turns (shell/undo_scope.cpp)
    learn_lane(*this, b); // roadmap P4: what ADD on the MOD page takes
    if (mod_binding(*this, b, value)) return;
    if (midi_binding(*this, b, value)) return; // roadmap P4: a MIDI track's device and SysEx file
    auto& t = track();
    switch (b.kind) {
    case Kind::Param:
        set_param(ui.track, b.id, value);
        if (t.engine != EngineKind::Midi || midi_track::is_cc(b.id) || b.id == midi_track::Bend) record_motion(b.id, value); // of a MIDI track's own, its slots and bend are lanes
        if (t.engine == EngineKind::Sampler && b.id == sampler::Follow && value) follow_tempos();
        break;
    case Kind::Level: t.mix.level = uint8_t(value); send({Type::Level, ui.track, 0, 0, int16_t(value)}); record_motion(int(motion_level), value); break;
    case Kind::Pan: t.mix.pan = int8_t(value); send({Type::Pan, ui.track, 0, 0, int16_t(value)}); record_motion(int(motion_pan), value); break;
    case Kind::Send: { // a track's send into bus b.id (round 2: one into each bus)
        unsigned bus = unsigned(b.id) % bus_count;
        t.mix.sends[bus] = uint8_t(std::clamp(value, 0, 100));
        send({Type::Send, ui.track, 0, uint16_t(bus), int16_t(t.mix.sends[bus])});
        record_motion(int(motion_send(bus)), t.mix.sends[bus]); // roadmap P4: the mix's lanes
        break;
    }
    case Kind::Strip: { // the mixer (docs/MIXER_PLAN.md): one value of a strip; a track's on its Motion lane too
        const unsigned n = unsigned(b.id) >> 8;
        const auto part = StripPart(b.id & 0xff);
        if (n >= strip_channels) break;
        Strip& strip = project.strip(n);
        strip_set(strip, part, value);
        const int now = strip_get(strip, part);
        send({Type::StripValue, uint8_t(n), 0, uint16_t(part), int16_t(now)});
        if (n == ui.track % track_count) { const int lane = motion_strip(part); if (lane >= 0) record_motion(lane, now); }
        break;
    }
    case Kind::TrackOut: { // the mixer: where a track plays (0 the master, out_sub(s))
        const unsigned at = unsigned(b.id) % track_count;
        project.tracks[at].mix.out = uint8_t(value <= int(sub_count) ? value : 0);
        send({Type::TrackOut, uint8_t(at), 0, 0, int16_t(project.tracks[at].mix.out)});
        break;
    }
    case Kind::SubMix: { // the mixer: a submix's level, pan or send (no Motion lanes: decision 7)
        const unsigned sub = (unsigned(b.id) >> 8) % sub_count, part = unsigned(b.id) & 0xff;
        auto& mix = project.subs[sub].mix;
        if (part == Command::SubLevel) mix.level = uint8_t(std::clamp(value, 0, 127));
        else if (part == Command::SubPan) mix.pan = int8_t(std::clamp(value, -50, 50));
        else if (part >= Command::SubSend0 && part < Command::SubSend0 + bus_count) mix.sends[part - Command::SubSend0] = uint8_t(std::clamp(value, 0, 100));
        else break;
        send({Type::SubMix, uint8_t(sub), 0, uint16_t(part), int16_t(value)});
        break;
    }
    case Kind::InputMonitor: ui.settings.input.monitor = Monitor(std::clamp(value, 0, int(Monitor::Count) - 1)); input_changed(); break;
    case Kind::InputWet: project.input_wet = value != 0; send({Type::InputWet, 0, 0, 0, int16_t(project.input_wet)}); break;
    case Kind::Root: project.root = uint8_t(value); break;
    case Kind::Scale: project.scale = uint8_t(value); break;
    case Kind::Layout:
        if (PadLayout(value) == PadLayout::Drums) use_drum_pads(t);
        else t.layout = PadLayout(value);
        ui.prog_storing = false;
        if (t.layout == PadLayout::Prog) prog_layout_on(*this);
        break;
    case Kind::ProgKey: t.prog_shift = int8_t(((value - int(t.prog.root)) % 12 + 12 + 6) % 12 - 6); break; // the nearest way: -6..5
    case Kind::ProgVoicing: t.prog_voicing = uint8_t(value % int(ProgVoicing::Count)); break;
    case Kind::BuildRoot: levels_chord_card(*this, 0, value); break; // 16 Levels' SET (shell/levels_keys.h)
    case Kind::BuildChord: levels_chord_card(*this, 1, value); break;
    case Kind::BuildInvert: levels_chord_card(*this, 2, value); break;
    case Kind::Transpose: t.transpose = int8_t(std::clamp(value, -12, 12)); break;
    case Kind::Engine: {
        std::array<EngineKind, size_t(EngineKind::Count)> engines {};
        unsigned count = available_engines(engines);
        if (unsigned(value) < count && engines[size_t(value)] != t.engine) {
            // PLUGIN: which plug-in first; the track changes only when one is picked (choose_plugin)
            if (engines[size_t(value)] == EngineKind::Plugin) open_plugin_picker(UiState::PluginTarget::Instrument);
            else load_sound(ui.track, engines[size_t(value)], 0);
        }
        break;
    }
    case Kind::Jump: ui.sounds_cursor = uint16_t(value); break;
    case Kind::Audition: ui.audition_velocity = uint8_t(value); break;
    case Kind::StepLength:
    case Kind::StepVelocity:
    case Kind::StepChance:
    case Kind::StepRatchet:
    case Kind::StepRamp:
    case Kind::StepPitchRamp:
    case Kind::StepCondition: { // the step in hand's notes, on a kit its lane's (the last pad's)
        auto& p = pattern();
        if (b.id == 1) { // step entry: the note a pad wrote last, its own (issue 125)
            const int n = written_note(p, ui, ui.track, t.pattern);
            if (n < 0) break;
            auto& e = p.events[size_t(n)];
            if (b.kind == Kind::StepLength) e.length = note_ticks(uint64_t(std::clamp(value, 1, 16)) * p.q());
            else if (b.kind == Kind::StepVelocity) e.velocity = uint8_t(std::clamp(value, 1, 127));
            else if (b.kind == Kind::StepChance) e.chance = uint8_t(std::clamp(value, 0, 100));
            sync_pattern(ui.track, t.pattern);
            break;
        }
        unsigned at = unsigned(std::max<int>(ui.step_cursor, 0)) % p.steps();
        uint32_t q = p.q();
        bool any = edit_lane(p, at, steps_lane(t), [&](Event& e) {
            switch (b.kind) {
            case Kind::StepLength: e.length = note_ticks(uint64_t(std::max(value, 1)) * q); break;
            case Kind::StepVelocity: e.velocity = uint8_t(std::clamp(value, 1, 127)); break;
            case Kind::StepChance: e.chance = uint8_t(std::clamp(value, 0, 100)); break;
            case Kind::StepRatchet: e.ratchet = uint8_t(std::clamp<int>(value, 1, int(max_ratchet))); break;
            case Kind::StepPitchRamp: e.pitch_ramp = int8_t(std::clamp(value, -max_pitch_ramp, max_pitch_ramp)); break;
            case Kind::StepCondition: e.condition = uint8_t(std::clamp(value, 0, int(trig_count) - 1)); break;
            default: e.ramp = int8_t(std::clamp(value, -100, 100)); break;
            }
        });
        if (!any) break;
        sync_pattern(ui.track, t.pattern);
        ui.held_edited = true;
        break;
    }
    case Kind::StepSound:
    case Kind::StepSlice:
    case Kind::StepPlay: { // Step Edit's SOUND row: the held step's (else the caret's) notes, on a kit its lane's
        auto& p = pattern();
        const unsigned at = sound_step(ui, p);
        const auto choices = b.kind == Kind::StepSound ? step_sound_choices(project) : std::vector<StepSoundChoice> {};
        bool any = edit_lane(p, at, steps_lane(t), [&](Event& e) {
            if (b.kind == Kind::StepSound) {
                const uint16_t was = e.sample;
                e.sample = value > 0 && size_t(value) <= choices.size() ? uint16_t(choices[size_t(value - 1)].slot + 1) : 0;
                if (e.sample != was && e.slice != slice_random && e.slice > step_sound_slices(project, t, e.key, e.sample)) e.slice = 0; // past its chop
            } else if (b.kind == Kind::StepSlice) {
                const unsigned slices = step_sound_slices(project, t, e.key, e.sample);
                e.slice = !slices || value <= 0 ? 0 : unsigned(value) > slices ? slice_random : uint8_t(value);
            } else {
                e.flags = with_play(e.flags, StepPlay(std::clamp(value, 0, int(StepPlay::Count) - 1)));
            }
        });
        if (!any) break;
        if (b.kind == Kind::StepSlice) p.sort(); // a note's slice is part of where it sorts
        sync_pattern(ui.track, t.pattern);
        ui.held_edited = true;
        break;
    }
    case Kind::ModSource:
    case Kind::ModDest:
    case Kind::ModAmount: {
        auto route = t.mods[size_t(b.id) % mod_routes];
        if (b.kind == Kind::ModSource) route.source = uint8_t(value);
        else if (b.kind == Kind::ModDest) { // past the destinations this engine has none of, the way it turned
            const auto& info = engine_info(t.engine);
            int way = value < route.destination ? -1 : 1, last = int(ModDest::Count) - 1;
            while (value >= 1 && value <= last && !mod_dest_label(info, ModDest(value))) value += way;
            if (value < 1 || value > last) break;
            route.destination = uint8_t(value);
        }
        else route.amount = int8_t(value);
        set_route(unsigned(b.id), route);
        break;
    }
    case Kind::PatternSteps: set_length(uint32_t(value) * sixteenth_ticks); break; // issue 27: 5/16, 7/16 ..
    case Kind::PatternLength: // below 1 bar: Free (shell/free_length.h)
        if (value < 0) set_free();
        else set_length(pattern_lengths[unsigned(value) % pattern_length_count] * project.bar_ticks(track().pattern));
        break;
    case Kind::TimeSignature: set_signature(unsigned(value)); break;
    case Kind::TcShift:
        ui.tc_shift = int16_t(value);
        if (stock_sequencer()) stock_seq_send(*this); // the stock app's Note Repeat takes it
        break;
    case Kind::TcSwing:
        ui.tc_swing = uint8_t(value);
        if (stock_sequencer()) { // the stock app's: the project's, kept in its file (Project::stock_seq), and Note Repeat's
            project.stock_seq.on = true;
            project.stock_seq.swing = uint8_t(std::clamp(value, 50, 75));
            dirty = true;
            stock_seq_send(*this);
        }
        break;
    case Kind::StockLength: case Kind::StockBars: case Kind::StockDivision: case Kind::StockSignature: case Kind::RtSwing:
        stock_seq_apply(*this, b, value);
        break;
    case Kind::Division: set_division(Division(value)); break;
    case Kind::Swing:
        project.swing = uint8_t(value);
        send({Type::Swing, 0, 0, 0, int16_t(value)});
        break;
    case Kind::SongZoom: ui.song_zoom = uint8_t(value); break;
    case Kind::RollZoom: { // Roll's Shift + K3: the view's width, then the view onto the cursor again
        const auto stops = roll_zoom_stops(pattern(), project.bar_ticks(track().pattern), project.beat_ticks(track().pattern));
        ui.roll_span[ui.track % track_count] = stops[size_t(std::clamp(value, 0, int(stops.size()) - 1))];
        roll_follow(pattern(), ui, roll_lane(t));
        break;
    }
    case Kind::JamFrom: // JAMS: TO moves on with FROM past it, and FROM back with TO before it
        ui.jam_from = uint16_t(std::clamp(value - 1, 0, std::max(int(ui.jam_pick_bars) - 1, 0)));
        ui.jam_to = std::max<uint16_t>(ui.jam_to, uint16_t(ui.jam_from + 1));
        break;
    case Kind::JamTo:
        ui.jam_to = uint16_t(std::clamp(value, 1, std::max(int(ui.jam_pick_bars), 1)));
        ui.jam_from = std::min<uint16_t>(ui.jam_from, uint16_t(ui.jam_to - 1));
        break;
    case Kind::RegionGain: case Kind::RegionStart: case Kind::RegionEnd: case Kind::RegionFadeIn: case Kind::RegionFadeOut:
    case Kind::RegionReverse: case Kind::RegionWarp: case Kind::RegionBpm: case Kind::RegionSemi: case Kind::RegionFine:
        set_region_value(b, value); // freeze plan F3 (shell/audio_jobs.cpp)
        break;
    case Kind::SongPattern:
        if (b.kind == Kind::SongPattern) { // issue 60: K2 walks the list: its place to the pattern
            const unsigned now = b.id >= 0 ? project.song.clips[size_t(b.id)].pattern : ui.song_pattern;
            const auto list = song_pattern_list(ui.song_used, now);
            value = list[size_t(std::clamp(value, 0, int(list.size()) - 1))];
        }
        [[fallthrough]];
    case Kind::SongLength:
        if (b.id >= 0) { // the clip under the cursor
            auto& clip = project.song.clips[size_t(b.id)];
            if (b.kind == Kind::SongPattern) clip.pattern = uint8_t(value);
            else { Clip changed = clip; changed.bars = uint16_t(value); project.song.erase(unsigned(b.id)); project.song.place(changed); }
            sync_song();
        } else if (b.kind == Kind::SongPattern) ui.song_pattern = uint8_t(value);
        else ui.song_length = uint8_t(value);
        break;
    case Kind::FxParam: {
        unsigned chain = unsigned(b.id) / 64, slot = (unsigned(b.id) / 8) % 8, q = unsigned(b.id) % 8;
        set_effect_param(chain, slot, q, value);
        if (chain == ui.track) record_motion(int(motion_fx_param(slot, q)), value); // the track's own effects land in Motion
        else if (chain == master_chain) record_motion(int(motion_master_fx(slot, q)), value); // and the master's (roadmap P4)
        break;
    }
    case Kind::FxKey: set_effect_key(unsigned(b.id) / 64, (unsigned(b.id) / 8) % 8, unsigned(value)); break; // roadmap P4
    case Kind::MidiDrumNote: t.midi.drum_note[unsigned(b.id) % sampler_pads] = uint8_t(std::clamp(value, 0, 127)); dirty = true; break; // roadmap P4 (M3)
    case Kind::ModPick: case Kind::ModKind: case Kind::ModShape: case Kind::ModSync: case Kind::ModRate: case Kind::ModInput:
    case Kind::ModAttack: case Kind::ModRelease: case Kind::ModDepth: case Kind::MacroPick: case Kind::MacroValue: case Kind::MacroLow:
    case Kind::MacroHigh: case Kind::MidiPort: case Kind::MidiSysexFile: break; // roadmap P4: mod_binding() and midi_binding() took them, above
    case Kind::PluginParam: set_plugin_param(b.id, value); break;
    case Kind::PluginTurn: break; // turned by detents, never set (Shell::pot)
    case Kind::SendBus: ui.sends_bus = uint8_t(unsigned(value) % bus_count); break; // the bus in view on Sends
    case Kind::BusReturn: set_return(unsigned(b.id), value); record_motion(int(motion_return(unsigned(b.id))), value); break; // roadmap P4
    case Kind::PadPitch: pad().pitch = int8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Pitch, value); break;
    case Kind::PadLevel: pad().level = uint8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Level, value); break;
    case Kind::PadPan: pad().pan = int8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Pan, value); break;
    case Kind::PadSend: {
        unsigned bus = unsigned(b.id) % bus_count;
        pad().sends[bus] = uint8_t(std::clamp(value, 0, 100));
        send_pad(ui.track, t.last_pad);
        record_pad_motion(PadParam(unsigned(PadParam::SendA) + bus), pad().sends[bus]); // its lane on the pad
        break;
    }
    case Kind::PadOut: // the pad into the kit, or into a submix (MPC 3's pad output)
        pad().out = uint8_t(std::clamp(value, 0, int(sub_count)));
        send_pad(ui.track, t.last_pad);
        break;
    case Kind::PadCloud: { // the pad's cloud: on or off, or a value Motion records as a lane of the pad
        if (!b.id) { pad().cloud = value != 0; send_pad(ui.track, t.last_pad); break; }
        auto which = PadParam(int(PadParam::CloudPosition) + std::clamp(b.id, 1, 5) - 1);
        set_pad_param(pad(), which, value);
        send_pad(ui.track, t.last_pad);
        record_pad_motion(which, pad_param_value(pad(), which));
        break;
    }
    case Kind::PadStart: { // Trim's handles, in frames
        auto was = trim_view(project, ui);
        pad().start = uint32_t(value);
        if (!stock_sample_mode()) pad().part_moved();
        send_pad(ui.track, t.last_pad);
        trim_moved(was);
        break;
    }
    case Kind::PadEnd: {
        auto was = trim_view(project, ui);
        uint32_t frames = project.samples[pad().sample % sample_slots].frames, at = uint32_t(value);
        pad().end = at >= frames ? 0 : at; // the sample's end is kept as 0, so it follows a longer reload
        if (!stock_sample_mode()) pad().part_moved();
        send_pad(ui.track, t.last_pad);
        trim_moved(was);
        break;
    }
    case Kind::TrimZoom: ui.trim_zoom = uint8_t(value); ui.trim_focus = uint8_t(b.id % 3); ui.trim_view = {}; break;
    case Kind::PadLoopPoint: { // turning it lets go of Loop Lock, as the point moves off the start
        auto was = trim_view(project, ui);
        if (pad().loop_lock && stock_sample_mode()) pad().start = uint32_t(value); // the stock app's: Loop and Start move together, still locked
        else {
            pad().loop_start = uint32_t(value);
            if (pad().loop_lock) { pad().loop_lock = false; notice(ui::Icon::Lock, "Loop Lock off", "Loop Lock off"); }
        }
        send_pad(ui.track, t.last_pad);
        trim_moved(was);
        break;
    }
    case Kind::PadLoop:
        if (b.id == 1) { // every way it loops; On from Off, Loop Lock on, as the LOOP key
            const LoopWay was = pad().loop_way(), way = LoopWay(std::clamp(value, 0, int(LoopWay::Quantum)));
            if (was == LoopWay::Off && way != was) pad().loop_lock = true;
            pad().set_loop(way);
        } else if (pad().loop != (value != 0)) pad().set_loop(value ? LoopWay::On : LoopWay::Off);
        send_pad(ui.track, t.last_pad);
        break;
    case Kind::PadMono: pad().mono = value != 0; send_pad(ui.track, t.last_pad); break;
    case Kind::PadLink: pad().link = uint8_t(value); send_pad(ui.track, t.last_pad); break;
    case Kind::PadDecayFrom: pad().decay_from_start = value == 0; send_pad(ui.track, t.last_pad); break;
    case Kind::PadFilterType: pad().filter = PadFilter(value); send_pad(ui.track, t.last_pad); break;
    case Kind::PadWarp:
        pad().warp = warp_of_card(value);
        if (pad().warp == warp_seq && !pad().beats && !pad().own_tempo) follow_tempos(); // Seq needs the pad's own tempo
        send_pad(ui.track, t.last_pad);
        break;
    case Kind::PadBeats: pad().beats = uint8_t(value); send_pad(ui.track, t.last_pad); break;
    case Kind::PadLoopXfade: pad().loop_xfade = uint8_t(std::clamp(value, 0, int(max_loop_xfade))); send_pad(ui.track, t.last_pad); break;
    case Kind::PadColour: pick_colour(pad(), value); break; // lights and screens only: the engine plays on
    case Kind::LayerPick: ui.pad_layer = uint8_t(unsigned(value) % pad_layers); break;
    case Kind::ZonePick: ui.zone = uint16_t(std::max(value, 0)); break;
    case Kind::ZoneTune: case Kind::ZoneLevel: { // round 3 "instrument C": the zone in hand's trim on the last pad
        const unsigned kit = t.last_pad % sampler_pads, zone = unsigned(std::max(b.id, 0)), slot = pad().sample;
        t.drop_stale_trims();
        const ZoneTrim* now = find_trim(t.zone_trims, kit, zone, slot);
        int tune = now ? now->tune : 0, level = now ? now->level : 0;
        (b.kind == Kind::ZoneTune ? tune : level) = value;
        if (!set_trim(t.zone_trims, kit, zone, slot, tune, level)) { notice(ui::Icon::Keyboard, "Zone trims full"); break; }
        ZoneTrim sent;
        sent.pad = uint8_t(kit); sent.zone = uint16_t(zone); sent.slot = uint16_t(slot);
        if (const ZoneTrim* kept = find_trim(t.zone_trims, kit, zone, slot)) sent = *kept;
        else { sent.tune = 0; sent.level = 0; } // none left: the engine lets it go
        send(zone_trim_command(ui.track, sent));
        dirty = true;
        break;
    }
    case Kind::LayerLow: case Kind::LayerHigh: { // a layer's velocities: the other end moves along rather than cross
        unsigned n = unsigned(b.id) % pad_layers;
        uint8_t& low = n ? pad().layers[n - 1].low : pad().low_velocity;
        uint8_t& high = n ? pad().layers[n - 1].high : pad().high_velocity;
        uint8_t v = uint8_t(std::clamp(value, 1, 127));
        if (b.kind == Kind::LayerLow) { low = v; high = std::max(high, v); }
        else { high = v; low = std::min(low, v); }
        send_pad(ui.track, t.last_pad);
        break;
    }
    case Kind::LayerPitch: if (b.id > 0) pad().layers[size_t(b.id - 1) % (pad_layers - 1)].pitch = int8_t(value); send_pad(ui.track, t.last_pad); break;
    case Kind::LayerGain: if (b.id > 0) pad().layers[size_t(b.id - 1) % (pad_layers - 1)].gain = int16_t(value * 10); send_pad(ui.track, t.last_pad); break;
    case Kind::LayerPlayMode: set_layer_play_choice(pad(), value); send_pad(ui.track, t.last_pad); break; // issue 66: CC n past RANDOM HOLD
    case Kind::PadOffset: case Kind::PadVelSense: case Kind::PadCutoff: case Kind::PadResonance:
    case Kind::PadFAttack: case Kind::PadFDecay: case Kind::PadFSustain: case Kind::PadFRelease: case Kind::PadFAmount: {
        // values Motion records as lanes of the pad
        PadParam which = b.kind == Kind::PadOffset ? PadParam::Offset : b.kind == Kind::PadVelSense ? PadParam::VelocitySense
                       : b.kind == Kind::PadCutoff ? PadParam::FilterCutoff : b.kind == Kind::PadResonance ? PadParam::FilterResonance
                       : b.kind == Kind::PadFAttack ? PadParam::FilterAttack : b.kind == Kind::PadFDecay ? PadParam::FilterDecay
                       : b.kind == Kind::PadFSustain ? PadParam::FilterSustain : b.kind == Kind::PadFRelease ? PadParam::FilterRelease
                       : PadParam::FilterAmount;
        set_pad_param(pad(), which, value);
        send_pad(ui.track, t.last_pad);
        record_pad_motion(which, value);
        break;
    }
    case Kind::ChopMode: // the same type again (a pot's noise): nothing, the cuts as they are
        if (b.id == 1) { // the stock app's five (shell/stock_chop.h): a type, and Regions' count with it
            const unsigned type = unsigned(std::clamp(value, 0, int(stock_chop_types) - 1));
            if (type == stock_chop_type(ui.chop_mode, ui.chop_amount[size_t(ChopMode::Regions)])) break;
            chop_change(0, [this, type] {
                ui.chop_mode = stock_chop_mode(type);
                if (ui.chop_mode == ChopMode::Regions) ui.chop_amount[size_t(ChopMode::Regions)] = stock_chop_regions(type);
                ui.chop_hand.clear(); // the stock app's types cut afresh: no cut by hand kept
                rechop();
                ui.settings.chop_mode = uint8_t(ui.chop_mode); // the next sample with no chop of its own opens on it
                settings_save_at = std::max<uint32_t>(now, 1) + 1000;
            });
            break;
        }
        if (ChopMode(value) == ui.chop_mode) break;
        chop_change(0, [this, value] { // slice hits on any slice: said or asked first (issue 24, chop_change)
            ui.chop_mode = ChopMode(value); rechop();
            ui.settings.chop_mode = uint8_t(value); // the next sample with no chop of its own opens on it
            settings_save_at = std::max<uint32_t>(now, 1) + 1000; // K3 turns in steps: the card gets the last
        });
        break;
    case Kind::ChopAmount:
        if (ui.chop_amount[size_t(ui.chop_mode) % ui.chop_amount.size()] == value) break;
        chop_change(0, [this, value] { ui.chop_amount[size_t(ui.chop_mode) % ui.chop_amount.size()] = value; rechop(); });
        break;
    case Kind::ChopStart: case Kind::ChopEnd: { // a cut moved by hand: it stays through a new chop by type or amount (in frames)
        if (stock_sample_mode()) ui.chop_mode = ChopMode::Manual; // the stock app's: a slice edited makes the type Manual
        auto was = chop_view(project, ui);
        uint32_t frames = chop_frames(project, ui), at = std::min(uint32_t(value), frames);
        if (!exact_cut) at = zero_cut(at); // onto a zero crossing near where the pot is
        auto& sl = ui.slices;
        const unsigned n = unsigned(b.id);
        const bool start = b.kind == Kind::ChopStart;
        // A cut inside the region (not its first start or its last end, which the pad's region sets).
        const bool inside = n < sl.count && (start ? n > 0 : n + 1 < sl.count);
        const uint32_t before = !inside ? 0 : start ? sl.start[n] : sl.end(n, frames);
        if (start) sl.move_start(n, at, frames);
        else sl.move_end(n, at, frames);
        if (inside) ui.chop_hand.move(before, start ? sl.start[n] : sl.end(n, frames));
        chop_moved(was);
        ui.chop_heard_at = std::max<uint32_t>(1, now + chop_heard_ms); // heard once the cut is still (chop_tick)
        break;
    }
    case Kind::ChopZoom: ui.chop_zoom = uint8_t(value); ui.chop_zoom_auto = false; ui.chop_focus = uint8_t(b.id % 2); ui.chop_view = {}; break;
    case Kind::FileJump: ui.files_cursor = uint16_t(std::clamp(value, 0, std::max(int(ui.files_count) - 1, 0))); break; // a one-row list's range is 0..1 (issue 147)
    case Kind::BrowseStart: case Kind::BrowseEnd: // Samples' trim sheet (shell/browse_trim.h): heard once it is still
        if (b.id == 0 && browse_set(ui.browse, project, b.kind, value)) ui.browse.heard_at = std::max<uint32_t>(1, now + chop_heard_ms);
        break;
    case Kind::BrowseZoom:
        ui.browse.zoom = uint8_t(value); ui.browse.own_zoom = true; ui.browse.focus = uint8_t(b.id % 2); ui.browse.view = {};
        break;
    case Kind::PluginJump: ui.plugins_cursor = uint16_t(std::clamp(value, 0, std::max(int(ui.plugins_count) - 1, 0))); break;
    case Kind::ProjectJump: ui.project_cursor = uint16_t(std::clamp(value, 0, std::max(int(ui.project_rows) - 1, 0))); break;
    case Kind::ProjectSort: // Melodee's own, as the browser's PREVIEW: a project load keeps it, and the settings file (issue 152)
        if (ui.settings.project_sort == value) break;
        ui.settings.project_sort = uint8_t(std::clamp(value, 0, 1));
        settings_save_at = std::max<uint32_t>(now, 1) + 1000;
        break;
    case Kind::StemsMake: // kept in the settings file, as BEST is
        if (ui.settings.stems_make == value) break;
        ui.settings.stems_make = uint8_t(std::clamp(value, 0, int(StemsMake::Count) - 1));
        settings_save_at = std::max<uint32_t>(now, 1) + 1000;
        break;
    case Kind::PadFine: pad().fine = int8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Fine, value); break;
    case Kind::PadPlayMode: pad().play = PadPlay(value); send_pad(ui.track, t.last_pad); break;
    case Kind::PadGroup: pad().group = uint8_t(value); send_pad(ui.track, t.last_pad); break; // 0 none, 1..16
    case Kind::PadReverse: pad().reverse = value != 0; send_pad(ui.track, t.last_pad); break;
    case Kind::PadAttack: pad().attack = uint8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Attack, value); break;
    case Kind::PadDecay: pad().decay = uint8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Decay, value); break;
    case Kind::PadRelease: pad().release = uint8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Release, value); break;
    case Kind::PadSustain: pad().sustain = uint8_t(value); send_pad(ui.track, t.last_pad); record_pad_motion(PadParam::Sustain, value); break;
    case Kind::PadStep: { // the stock app's step of a Sample mode value (app_profile stock_steps), Melodee's the nearest
        const auto k = StockValue(std::clamp(b.id, 0, int(stock_values) - 1));
        set_stock_step(pad(), k, value);
        send_pad(ui.track, t.last_pad);
        record_pad_motion(stock_lane(k), melodee_value(pad(), k));
        break;
    }
    case Kind::PadFineStep: // the stock app's Fine Tune, tens of cents
        pad().fine = int8_t(std::clamp(value, -9, 9) * 10);
        send_pad(ui.track, t.last_pad);
        record_pad_motion(PadParam::Fine, pad().fine);
        break;
    case Kind::KitStep: // the stock app's Kit Volume, hundredths: the kit's Level the nearest
        set_param(ui.track, sampler::Level, melodee_of_step(StockValue::Volume, std::clamp(value, 0, 100)));
        t.kit_step = uint8_t(std::clamp(value, 0, 100));
        record_motion(sampler::Level, t.params[sampler::Level]);
        break;
    case Kind::ModWheel: // the fader's mod wheel, recorded as its own lane
        t.wheel = uint8_t(value);
        send({Type::Wheel, ui.track, 0, 0, int16_t(value * 1000 / 127)});
        record_motion(motion_wheel, value);
        break;
    case Kind::PitchBend: // a plug-in track's pitch bend from the fader, its own lane too (a MIDI track's is its BEND)
        t.bend = int8_t(std::clamp(value, -64, 63));
        send({Type::Bend, ui.track, 0, 0, int16_t(t.bend * 128)});
        record_motion(motion_bend, t.bend);
        break;
    case Kind::Tempo: set_tempo(value * 10); break;
    case Kind::NameSuggest: {
        if (ui.name.choices) { if (value != ui.name.reading) typer.choose(ui.name, unsigned(value)); break; } // the open word's readings
        std::array<const char*, max_suggestions> names {};
        unsigned count = name_suggestions(ui.name, names);
        if (unsigned(value) < count) { ui.name.suggestion = uint8_t(value); ui.name.set(names[value]); }
        break;
    }
    case Kind::NameChar: ui.name.set_char(unsigned(value)); break;
    case Kind::NameFolder: ui.name.folder = uint16_t(std::clamp(value, 0, int(ui.name.folder_count()) - 1)); break;
    case Kind::NamePlace: ui.name.internal = value == 0; break;
    case Kind::PunchDepth:
        project.punch_depth = uint8_t(value);
        for (unsigned n = 0; n < ui.engaged_count; ++n) ui.engaged[n].depth = uint8_t(value);
        if (ui.engaged_count) send({Type::PunchDepth, 254, 0, 0, int16_t(value)}); // every live slot
        break;
    case Kind::PunchSnap: project.punch_snap = uint8_t(value); break;
    case Kind::PunchTail: project.punch_tail = uint8_t(value); break;
    case Kind::Features: // Settings' K1: Basic or Full; nothing in the project changes
        if (ui.settings.full_features == (value != 0)) break;
        ui.settings.full_features = value != 0;
        notice(ui::Icon::Gear, value ? "Full features" : "Basic features");
        settings_save_at = std::max<uint32_t>(now, 1) + 1000;
        break;
    case Kind::UsageLog: // Settings' K2 on the doors: the usage log on or off (shell/usage_log.h)
        if (ui.settings.usage_log == (value != 0)) break;
        ui.settings.usage_log = value != 0;
        if (value) usage.start(now, (long long)std::time(nullptr), melodee_version(), ui.settings.full_features);
        else { flush_usage(); usage.stop(); }
        notice(ui::Icon::File, value ? "Usage log on" : "Usage log off"); // written in Melodee/Usage
        settings_save_at = std::max<uint32_t>(now, 1) + 1000;
        break;
    case Kind::SettingRow: set_setting(unsigned(b.id), unsigned(value)); break;
    case Kind::MidiRow: set_midi(unsigned(b.id), unsigned(value)); break;
    case Kind::ClickLevel:
        ui.settings.click_level = uint8_t(value);
        send_click();
        settings_save_at = std::max<uint32_t>(now, 1) + 1000; // pots move in many steps: the card gets the last
        break;
    case Kind::PreviewLevel: // the fader on Samples: the preview sounding now glides there, the next starts there
        if (stock_browser() && ui.page == PageId::Samples && b.max == 100) { // the stock app's Preview Vol, hundredths of its 0..1, kept until the app stops
            ui.preview_volume = int8_t(std::clamp(value, 0, 100));
            if (previewing >= 0) send({Type::AuditionLevel, uint8_t(previewing), 0, 0, int16_t(stock_preview_level())});
            break;
        }
        ui.settings.preview_level = uint8_t(value);
        if (previewing >= 0) send({Type::AuditionLevel, uint8_t(previewing), 0, 0, int16_t(value)});
        settings_save_at = std::max<uint32_t>(now, 1) + 1000; // the fader moves in many steps: the file gets the last
        break;
    case Kind::MotionLane: break; // turned above, through the lane's own card
    case Kind::NoteFxValue: break; // above too
    case Kind::ArpMode: t.arp_mode = uint8_t(value); send({Type::Arp, ui.track, 0, 1, int16_t(value)}); break;
    case Kind::ArpRate: t.arp_rate = uint8_t(value); send({Type::Arp, ui.track, 0, 2, int16_t(value)}); break;
    case Kind::ArpOctaves: t.arp_octaves = uint8_t(value); send({Type::Arp, ui.track, 0, 3, int16_t(value)}); break;
    case Kind::ChordType: t.chord_type = uint8_t(value); break;
    case Kind::ChordVoicing: t.chord_voicing = uint8_t(value); break;
    case Kind::ChordInvert: t.chord_invert = uint8_t(value); break;
    case Kind::RecSource: {
        unsigned code = input_choices(project, ui.track, ui.settings.input).code_at(value);
        if (code >= input_track_code) set_input_source(InputSource::Track, code - input_track_code);
        else set_input_source(InputSource(code), ui.settings.input.track);
        break;
    }
    case Kind::RecTap: set_input_tap(value != 0); break;
    case Kind::NoteSound: case Kind::NotePlay: case Kind::NoteBends: case Kind::NoteRange: case Kind::NoteSensitivity: note_set(b.kind, value); break;
    case Kind::AudioSource: t.audio.source = audio_sources[unsigned(value) % audio_source_count]; dirty = true; break; // freeze plan F3
    case Kind::AudioMonitorMode: t.audio.monitor = TrackMonitor(unsigned(value) % unsigned(TrackMonitor::Count)); dirty = true; break;
    case Kind::KnobParam: knob_fx_param(unsigned(b.id), value); break;
    case Kind::PadFxParam: set_pad_fx_param(unsigned(b.id) / 4, unsigned(b.id) % 4, value); break;
    case Kind::FlexMode: set_flex(1, value); break;
    case Kind::FlexMix: set_flex(2, value); break;
    case Kind::CompAttack: set_compressor(2, value); break;
    case Kind::CompRelease: set_compressor(3, value); break;
    case Kind::CompAmount: set_compressor(4, value); break;
    case Kind::CompBoost: set_compressor(5, value); break;
    case Kind::RecThreshold: ui.settings.input.threshold = int8_t(value); input_changed(); break;
    case Kind::RecLength: ui.settings.input.length = uint8_t(value); input_changed(); break;
    case Kind::RecGain: ui.settings.input.gain = int8_t(value); input_changed(); break;
    case Kind::EventVelocity: set_event_velocity(*this, value); break;
    case Kind::EventLength: set_event_length(*this, value); break;
    case Kind::EventChance: set_event_chance(*this, value); break;
    case Kind::EventRatchet: set_event_ratchet(*this, value); break;
    case Kind::EventRamp: set_event_ramp(*this, value); break;
    case Kind::EventPitchRamp: set_event_pitch_ramp(*this, value); break;
    case Kind::EventCondition: set_event_condition(*this, value); break;
    case Kind::EntryLength: ui.entry_length = uint8_t(std::clamp(value, 1, 16)); break;     // step entry: what a pad writes
    case Kind::EntryVelocity: ui.entry_velocity = uint8_t(std::clamp(value, 0, 127)); break;
    case Kind::EntryChance: ui.entry_chance = uint8_t(std::clamp(value, 0, 100)); break;
    case Kind::EventNudge: set_event_nudge(*this, value); break;
    case Kind::MarksVelocity: // Roll's K2, marked notes: their velocities moved together
        if (ui.page == PageId::Roll && roll_selected(ui, t.pattern) && roll_marks_velocity(pattern(), ui, value)) sync_pattern(ui.track, t.pattern);
        break;
    case Kind::MarksRamp: roll_marks_ramp(*this, value); break;                              // Roll's Shift + K2, marked notes                             // Roll's Shift + K1
    case Kind::EuclidHits: case Kind::EuclidSteps: case Kind::EuclidRotate: set_euclid(b.kind, value); break;
    case Kind::TrackSpeed: set_speed(unsigned(b.id), value); break;
    case Kind::VaryAmount: ui.vary_amount = uint8_t(std::clamp(value, 0, 100)); break;
    case Kind::FollowAction: case Kind::FollowOther: case Kind::FollowAfter: case Kind::FollowChance: set_follow(b.kind, value); break; // roadmap P5
    case Kind::SceneTempo: set_scene_tempo(unsigned(b.id), value * 10); break; // Patterns' SCENE: below 30, none of its own
    case Kind::SceneColour: set_scene_colour(unsigned(b.id), value); break;
    case Kind::TrackMute: set_mute(ui.track, value != 0); break; // issue 179: Motion's card, likewise
    case Kind::PadMute: set_pad_mute(*this, ui.track, unsigned(b.id), value != 0); break; // issue 32: Motion's card, kept while Seq Record runs
    case Kind::AutoLow: case Kind::AutoHigh: case Kind::AutoStep: case Kind::AutoLayers: case Kind::AutoHold: case Kind::AutoTail:
    case Kind::AutoTap: case Kind::AutoLoop: case Kind::AutoLevel: auto_sheet_set(b.kind, value); break; // shell/auto_sample.cpp
    case Kind::PrintTapPick: ui.print_sheet.tap = value ? PrintTap::PreFx : PrintTap::PostFx; break; // freeze plan F2c
    case Kind::PrintTailPick: ui.print_sheet.tail = PrintTail(std::clamp(value, 0, 2)); break;
    case Kind::PatternProgram:
        if (pattern().program != std::clamp(value, 0, 128)) { pattern().program = uint8_t(std::clamp(value, 0, 128)); sync_pattern(ui.track, track().pattern); }
        break;
    case Kind::SongTempo: set_song_tempo(ui.song_cursor, value < 30 ? 0 : value * 10); break; // roadmap P5: under 30 BPM, none
    case Kind::SongTempoShape: set_song_tempo_shape(ui.song_cursor, value != 0); break;
    case Kind::FeelStrength: case Kind::FeelSwing: case Kind::FeelHumanize: case Kind::FeelVelocity: case Kind::GrooveFrom:
    case Kind::GrooveAmount:
        set_feel(b.kind, value);
        break;
    case Kind::LaneLength: { // Steps on a kit: the last pad's lane loops over so many steps of Q (all of them: with the pattern)
        auto& p = pattern();
        uint32_t ticks = uint32_t(std::clamp(value, 1, int(p.steps()))) * p.q();
        if (p.lane_length(unsigned(b.id)) == std::min(ticks, p.length)) break;
        p.set_lane_length(unsigned(b.id), ticks);
        sync_pattern(ui.track, t.pattern);
        break;
    }
    case Kind::Lock: { // a step or a note held: the lane locked there (roadmap P1)
        uint32_t tick = 0, hold = 0;
        if (!lock_place(project, ui, pattern(), tick, hold)) break;
        write_lock(int(b.id), tick, hold, value);
        ui.held_edited = true; // Steps: letting the step go keeps it
        break;
    }
    case Kind::StageSound: preset_turn(value); break;
    case Kind::SoundList: ui.sounds_filter = uint8_t(value); ui.preset_due = 0; break;
    case Kind::ArpGate: t.arp_gate = uint8_t(value); send({Type::Arp, ui.track, 0, 4, int16_t(value)}); break;
    case Kind::ArpHold: // Hold, as Arp's B3: let go of it and the held keys go
        t.arp_latch = value != 0;
        if (!t.arp_latch) { send({Type::Arp, ui.track, 0, 0, 0}); if (t.arp) send({Type::Arp, ui.track, 0, 0, 1}); }
        break;
    case Kind::ArpOn: set_arp(value != 0); break; // Shift + K2 on Stage's ARP
    case Kind::ChordOn: t.chord = value != 0; break; // Shift + K1 on Stage's CHORD
    case Kind::LevelsType: { // K1 on 16 Levels: Scale, Tune, Velocity (and Filter on a kit, Zones on an instrument's pad)
        std::array<LevelsKind, 6> types {};
        unsigned count = levels_types(project, t, types);
        t.levels_kind = uint8_t(types[unsigned(std::clamp(value, 0, int(count) - 1))]);
        ui.levels_hit = -1;
        break;
    }
    case Kind::LevelsLow: case Kind::LevelsHigh: { // K2 / K3: pad 1's end, pad 16's
        auto kind = LevelsKind(t.levels_kind % unsigned(LevelsKind::Count));
        if (unsigned(kind) >= 4) break;
        auto range = levels_range(kind);
        t.levels_ends[unsigned(kind)][b.kind == Kind::LevelsHigh ? 1 : 0] = int8_t(std::clamp(value, range.low, range.high));
        break;
    }
    case Kind::NewEngine: ui.new_engine = uint8_t(value); ui.new_sound = 0; break;
    case Kind::NewSound: ui.new_sound = uint8_t(value); break;
    case Kind::NewSource: ui.new_source = uint8_t(value); break;
    case Kind::NewPort: ui.new_port = uint8_t(value); break;
    case Kind::NewChannel: ui.new_channel = uint8_t(value); break;
    case Kind::TrackPick: select_track(unsigned(value)); break;
    case Kind::TrackPattern: pick(ui.track, unsigned(value)); break;
    // The Looper (docs/LOOPER.md, shell/looper_jobs.cpp).
    case Kind::LoopPick: ui.loop = uint8_t(value % loop_tracks); break;
    case Kind::LoopLength: looper_do(*this, looper::Do::Length, ui.loop, looper::lengths[size_t(value) % looper::lengths.size()]); break;
    case Kind::LoopFeedback: looper_do(*this, looper::Do::Feedback, ui.loop, value); break;
    case Kind::LoopQuantize: looper_do(*this, looper::Do::Quantize, ui.loop, value); break;
    case Kind::LoopThen: looper_do(*this, looper::Do::Then, ui.loop, value); break;
    case Kind::LoopSource: { // the loop's sheet, K1: one of the sources it can take (shell/loop_sheet.h)
        std::array<uint8_t, looper::source_count> sources {};
        unsigned at = 0, count = loop_sources(project, ui.loop, sources, at);
        if (value >= 0 && unsigned(value) < count && unsigned(value) != at) looper_do(*this, looper::Do::Source, ui.loop, sources[size_t(value)]);
        break;
    }
    case Kind::LoopLevel: case Kind::LoopPan: case Kind::LoopSend: case Kind::LoopBus: set_loop_mix(*this, ui.loop, b.kind, value); break;
    case Kind::None: break;
    }
}

void Context::set_route(unsigned r, const ModRoute& value) {
    if (r >= mod_routes) return;
    track().mods[r] = value;
    Command c {Type::Mod, ui.track, 0, uint16_t(r)};
    c.route = value;
    send(c);
}

void Context::change_setting(unsigned row, int way) {
    ui.settings.step(row, way);
    if (row == Settings::RepeatVelocity || row == Settings::PadResponse || row == Settings::PadPressure) send_repeat_velocity();
    if (row == Settings::MuteKind) send_mute_kind();
    if (row == Settings::SliceFade) send_slice_fade();
    if (row == Settings::MetronomeSound) send_click(true); // heard as it is picked
    uint64_t cur_mount = 0;
    bool card_boot = false;
    bool mount_checked = !store;
    if (store) {
        ProjectStore::View v;
        store->view(v);
        cur_mount = v.mount_id;
        card_boot = v.usb_host_boot;
        mount_checked = v.mount_checked;
    }
    if (row == Settings::UsbPort) {
        ui.usb_port_user_set = true;
        ++ui.usb_role_rev;
        if (ui.settings.usb_port % ui.settings.choices(Settings::UsbPort) == 0) {
            const bool had_boot = ui.settings.usb_host_boot;
            ui.settings.usb_host_boot = false;
            if (cur_mount != 0 && (card_boot || had_boot)) {
                ui.usb_host_boot_user_cleared = true;
                ui.usb_boot_clear_mount_id = cur_mount;
                store->clear_usb_host_boot(cur_mount);
            } else if (store && !mount_checked) {
                ui.usb_host_boot_user_cleared = true;
                ui.usb_boot_clear_mount_id = 0;
            } else {
                ui.usb_host_boot_user_cleared = false;
                ui.usb_boot_clear_mount_id = 0;
            }
        } else {
            ui.usb_host_boot_user_cleared = false;
            ui.usb_boot_clear_mount_id = 0;
        }
        apply_usb_port();
    }
    if (row == Settings::UsbDevOut || row == Settings::UsbDevLevel || row == Settings::UsbDevGain) ui.settings.keep_usb_device();
    if (store) store->save_settings(ui.settings.text(), cur_mount);
}

// Settings' SYSTEM page, USB HOST row: the row shows the role asked for at once; the service thread switches the port
// once the presses rest (MelodeeApp::service) and usb_host_answer() puts the row right if it did not take.
void Context::apply_usb_port() {
    usb_host.want(ui.settings.usb_port % ui.settings.choices(Settings::UsbPort) == 1);
}

// MIDI thread: the USB audio devices on the port changed (MelodeeApp::read_machine, every 5 s and at a switch). The
// one in hand stays when it is still there (by name), else the first; its kept cards come with it.
void Context::usb_cards(const std::vector<std::string>& names) {
    std::string now = ui.settings.usb_dev();
    unsigned at = 0;
    for (unsigned i = 0; i < names.size(); ++i) if (names[i] == now) at = i;
    usb_card_names = names;
    set_usb_card(at);
}

void Context::set_usb_card(unsigned at) {
    if (usb_card_names.empty()) { ui.usb_card = 0; ui.settings.use_usb_device({}); usb_card_wanted.store(0); return; }
    at = std::min<unsigned>(at, unsigned(usb_card_names.size()) - 1);
    ui.usb_card = uint8_t(at);
    ui.settings.use_usb_device(usb_card_names[at]);
    usb_card_wanted.store(uint8_t(at));
}

void Context::usb_host_answer(UsbHost::Answer answer) {
    if (usb_host.waiting()) return; // the row was pressed again since: that press's answer comes
    bool on = answer == UsbHost::HostOn || answer == UsbHost::FailedOn;
    ui.settings.usb_port = on ? 1 : 0;
    if (answer == UsbHost::FailedOn || answer == UsbHost::FailedOff) notice(ui::Icon::Warn, "USB host failed"); // the port did not switch
    else notice(ui::Icon::Usb, on ? "USB host on" : "USB host off");
}

// K1 on a Settings row. A row that reopens the audio device or the USB camera keeps the value until the knob rests,
// so a turn past 48 kHz to 96 kHz opens the device once (record_tick).
void Context::set_setting(unsigned row, unsigned value) {
    if (Settings::reopens(row)) {
        ui.settings_wait_row = int8_t(row);
        ui.settings_wait_value = uint8_t(value);
        settings_wait_at = std::max<uint32_t>(now, 1);
        return;
    }
    if (ui.settings.choice(row) == value) return;
    ui.settings.set_choice(row, value);
    if (row == Settings::RepeatVelocity || row == Settings::PadResponse || row == Settings::PadPressure) send_repeat_velocity();
    if (row == Settings::MuteKind) send_mute_kind();
    if (row == Settings::SliceFade) send_slice_fade();
    if (row == Settings::MetronomeSound) send_click(true); // heard as it is picked
    uint64_t cur_mount = 0;
    bool card_boot = false;
    bool mount_checked = !store;
    if (store) {
        ProjectStore::View v;
        store->view(v);
        cur_mount = v.mount_id;
        card_boot = v.usb_host_boot;
        mount_checked = v.mount_checked;
    }
    if (row == Settings::UsbPort) {
        ui.usb_port_user_set = true;
        ++ui.usb_role_rev;
        if (ui.settings.usb_port % ui.settings.choices(Settings::UsbPort) == 0) {
            const bool had_boot = ui.settings.usb_host_boot;
            ui.settings.usb_host_boot = false;
            if (cur_mount != 0 && (card_boot || had_boot)) {
                ui.usb_host_boot_user_cleared = true;
                ui.usb_boot_clear_mount_id = cur_mount;
                store->clear_usb_host_boot(cur_mount);
            } else if (store && !mount_checked) {
                ui.usb_host_boot_user_cleared = true;
                ui.usb_boot_clear_mount_id = 0;
            } else {
                ui.usb_host_boot_user_cleared = false;
                ui.usb_boot_clear_mount_id = 0;
            }
        } else {
            ui.usb_host_boot_user_cleared = false;
            ui.usb_boot_clear_mount_id = 0;
        }
        apply_usb_port();
    }
    if (row == Settings::UsbDevOut || row == Settings::UsbDevLevel || row == Settings::UsbDevGain) ui.settings.keep_usb_device();
    settings_save_mount_id = cur_mount;
    settings_save_at = std::max<uint32_t>(now, 1) + 1000; // pots move in many steps: the card gets the last
}

void Context::set_look(unsigned row, unsigned value) {
    if (row == Settings::Palette) ui.settings.palette = uint8_t(value % ui::palettes.size());
    else if (row == Settings::Font) ui.settings.font = uint8_t(value % ui::face_choices);
    else return;
    if (store) store->save_settings(ui.settings.text());
}

const UserSound* Context::user_sound(EngineKind engine, unsigned k) const {
    for (const auto& s : user_sounds) if (s.engine == engine && k-- == 0) return &s;
    return nullptr;
}
unsigned Context::user_sound_count(EngineKind engine) const {
    unsigned n = 0;
    for (const auto& s : user_sounds) n += s.engine == engine;
    return n;
}

void Context::open_name(NameTarget target, const std::string& initial, unsigned limit, bool capitals) {
    ui.name.start(target, initial.c_str(), limit, capitals);
    typer.choices.clear();
    name_words();
    ui.sheet_open = false;
}

void Context::name_project(bool as_new) {
    if (!store) return;
    if (app_profile().stock_projects) { // the stock app's Save sheet: the project's name (else "project") at the sheet's own last place
        const bool own = !project_path.empty();
        open_name(as_new ? NameTarget::ProjectSaveAs : NameTarget::ProjectSave, own ? std::filesystem::path(project_path).stem().string() : "project",
                  sizeof(project.name) - 1, false);
        ui.name.place = true;
        ui.name.internal = save_internal; // Internal after a start, whatever the open project's place (sample-purist session 3)
        return;
    }
    std::string suggestion = as_new ? std::string(project.name) : std::filesystem::path(store->free_path("")).stem().string();
    open_name(as_new ? NameTarget::ProjectSaveAs : NameTarget::ProjectSave, suggestion, sizeof(project.name) - 1, false);
    // Issue 168: K3 the folder it goes into. At first the one in the list; until the list has been opened, the open project's.
    ProjectStore::View v;
    store->view(v);
    if (v.root.empty()) return;
    std::string here = project_list_opened && !project_list_folder(project_folder) ? project_folder : std::string();
    if (!project_list_opened && project_path.rfind(v.root + "/", 0) == 0) {
        const std::string dir = std::filesystem::path(project_path).parent_path().string();
        if (dir.size() > v.root.size()) here = dir.substr(v.root.size() + 1);
    }
    save_folders.offer(ui.name, v.folders, here);
}

// A project saved under a typed name in `folder` of the projects' ("" their own), which the list then shows, on it.
void Context::save_named(const NamedSave& to, NameTaken answer) {
    if (!store) return;
    namespace fs = std::filesystem;
    std::string path = to.in_folder ? store->path_in(to.folder, to.name) : store->named_path(to.name); // numbered when taken
    const std::string typed = path.empty() ? std::string() : (fs::path(path).parent_path() / (to.name + fs::path(path).extension().string())).string();
    std::error_code error;
    bool replace = false;
    if (answer != NameTaken::KeepBoth && path != typed && fs::exists(typed, error)) { // a project has it (not one only on its way there)
        const bool own = !project_path.empty() && fs::equivalent(typed, project_path, error);
        if (answer == NameTaken::Ask) {
            save_asked = to;
            std::snprintf(ui.ask_name.data(), ui.ask_name.size(), "%s", to.name.c_str());
            ask(*this, UiState::Ask::ReplaceProject, own);
            return;
        }
        path = own ? project_path : typed;
        replace = !own;
    }
    save_project_to(path, replace);
    if (to.in_folder) {
        project_folder = to.folder;
        project_row_path = project_path;
        project_list_opened = true;
    }
    store->list(project_folder);
}

void Context::rename_project(const std::string& path, const std::string& name) {
    name_path = path;
    open_name(NameTarget::ProjectRename, name, sizeof(project.name) - 1, false);
}

// The open project's file was renamed or moved on the card: its path, name and samples folder (issue 90) go with it.
void Context::file_moved(const std::string& path) {
    samples_follow_project(project, project_path, path);
    const std::string name = std::filesystem::path(path).stem().string();
    for (auto& s : saves_out) if (!s.other && s.path == project_path) { s.path = path; s.name = name; } // the store follows it too
    if (save_anchor.path == project_path) { save_anchor.path = path; save_anchor.name = name; }
    project_path = path;
    std::snprintf(project.name, sizeof(project.name), "%s", name.c_str());
}

void Context::name_marker(unsigned bar) {
    int at = project.song.marker_at(bar);
    if (at < 0) return;
    name_bar = bar;
    open_name(NameTarget::Marker, project.song.markers[size_t(at)].name, sizeof(Marker::name) - 1, true);
}

void Context::save_sound() {
    auto& t = track();
    if (t.engine == EngineKind::None || t.sampled() || !store) return; // a kit's or keygroup's sounds are files
    open_name(NameTarget::Sound, t.name, name_length - 1, true);
}

// Jobs that cut or read one region of one file have nothing to do on an instrument. The notice leaves the job's
// name out: the key just pressed names it.
bool Context::refuse_instrument() {
    const auto& sound = pad();
    if (track().engine != EngineKind::Sampler || !sound.used() || !project.samples[sound.sample % sample_slots].instrument()) return false;
    notice(ui::Icon::Ban, "Not on instrument");
    return true;
}


// Shift + Sample Select on a sampler track (issue 203): the last pad as a new
// WAV file under the card's Samples, its settings and effects in it, named on
// the Name sheet (its sample's name ready; " 2" when taken); finish_name()
// renders it (flatten_pad()). The stock app's saves the region as it is.
void Context::save_sample() {
    auto& t = track();
    const auto& sound = pad();
    if (t.engine != EngineKind::Sampler || !sound.used()) { notice(ui::Icon::Ban, "No sample"); return; }
    if (refuse_instrument()) return;
    const auto& ref = project.samples[sound.sample % sample_slots];
    if (stock_record()) { // the stock app's: its file's name, the cursor on its first character, the place kept from the last
        const std::string path(ref.path, strnlen(ref.path, sizeof(ref.path)));
        open_name(NameTarget::Sample, path.empty() ? std::string(ref.name) : std::filesystem::path(path).stem().string(), sizeof(project.name) - 1, false);
        ui.name.place = true;
        ui.name.internal = save_sample_internal;
        ui.name.cursor = 0;
        return;
    }
    if (!library || library->root().empty()) { notice(ui::Icon::Card, "No card"); return; }
    if (printer && printer->busy()) { notice(ui::Icon::Ban, "Print busy"); return; } // before a name is typed for nothing
    open_name(NameTarget::SampleAs, ref.name[0] ? std::string(ref.name) : std::string("SAMPLE"), sizeof(ref.name) - 1, false);
}

// Shift + Sample Select on the Samples browser: the SAVE BANK sheet, the
// kit's filled banks to pick for one bank file (the bank in view picked, or
// the first filled one), named on the Name sheet (finish_name()). A kit with
// one bank filled goes to the Name sheet at once.
void Context::save_bank() {
    auto& t = track();
    if (t.engine != EngineKind::Sampler || !library) return;
    kit_held.reset(); banks_held.reset();
    auto& sheet = ui.kit_sheet;
    sheet = UiState::KitSheet {};
    sheet.save = true;
    std::snprintf(sheet.name, sizeof(sheet.name), "%s", t.name);
    unsigned filled = 0;
    for (unsigned b = 0; b < sampler_banks; ++b) {
        sheet.pads[b] = uint8_t(bank_of(project, ui.track, b, "").used()); // what Save Bank would write
        filled += sheet.pads[b] > 0;
    }
    if (!filled) { notice(ui::Icon::Ban, "Kit empty"); return; }
    unsigned first = t.bank % sampler_banks;
    for (unsigned b = 0; !sheet.pads[first] && b < sampler_banks; ++b) if (sheet.pads[b]) first = b;
    sheet.into[first] = int8_t(first);
    if (filled == 1) { save_bank_name(false); return; }
    ui.sheet_open = true;
    ui.sheet_row = 0; // SAVE
}

// A bank's card on the SAVE BANK sheet: picked or not; an empty bank has nothing to save.
void Context::save_bank_pick(unsigned bank) {
    auto& sheet = ui.kit_sheet;
    bank %= sampler_banks;
    if (sheet.pads[bank]) sheet.into[bank] = sheet.into[bank] >= 0 ? int8_t(-1) : int8_t(bank);
}

// SAVE (the banks picked) or WHOLE KIT (every filled bank): the Name sheet, the track's name and the banks' letters.
void Context::save_bank_name(bool whole) {
    auto& sheet = ui.kit_sheet;
    if (whole) for (unsigned b = 0; b < sampler_banks; ++b) sheet.into[b] = sheet.pads[b] ? int8_t(b) : int8_t(-1);
    const uint8_t picked = sheet.picked();
    if (!picked) return;
    std::string letters;
    for (unsigned b = 0; b < sampler_banks; ++b) if (picked >> b & 1) letters += char('A' + b);
    const auto& t = track();
    std::string name = t.name[0] ? std::string(t.name) + " " + letters : (letters.size() == 1 ? "BANK " : "BANKS ") + letters;
    open_name(NameTarget::Bank, name, name_length - 1, true);
}

// The selected kit, every bank, as a project of its own in the projects' Kits folder (Load Kit takes it from there),
// named on the Name sheet (finish_name()).
void Context::save_kit() {
    auto& t = track();
    if (t.engine != EngineKind::Sampler || !store) { notice(ui::Icon::Ban, "Not a kit"); return; }
    bool any = false;
    for (const auto& pad : t.pads) any |= pad.used();
    if (!any) { notice(ui::Icon::Ban, "Empty kit"); return; }
    open_name(NameTarget::Kit, t.name[0] ? t.name : "KIT", name_length - 1, true);
}

void Context::cancel_name() {
    if (ui.name.target == NameTarget::Plugin && plugins && name_plugin_entry != no_plugin) // its page told: cancelled
        plugins->screen_text(name_plugin_entry, {}, true);
    ui.name.target = NameTarget::None;
    name_plugin_entry = no_plugin;
}

void Context::finish_name() {
    auto& e = ui.name;
    if (e.target == NameTarget::ProjectFind) { if (find_go()) cancel_name(); return; } // nothing found: the sheet stays
    if (e.target == NameTarget::Plugin) { // its page has the name as typed, empty or not
        e.target = NameTarget::None;
        if (plugins && name_plugin_entry != no_plugin) plugins->screen_text(name_plugin_entry, std::string(e.text, e.length), false);
        name_plugin_entry = no_plugin;
        return;
    }
    std::string text(e.text, e.length);
    while (!text.empty() && text.back() == ' ') text.pop_back();
    while (!text.empty() && text.front() == ' ') text.erase(text.begin());
    NameTarget target = e.target;
    e.target = NameTarget::None;
    if (text.empty()) return; // an empty name changes nothing
    if (text != e.first_suggestion) keep_name_words(text);
    switch (target) {
    case NameTarget::ProjectSave: case NameTarget::ProjectSaveAs:
        if (store && e.place) { // stock_projects: where the stock app's Save puts it, the place kept for the next
            save_internal = e.internal;
            const std::string path = store->stock_path(text, e.internal);
            std::error_code error;
            // Another project of that name: the stock app writes over it (its name red on the sheet); not until
            // Purist's sheet shows that.
            if (path != project_path && std::filesystem::exists(path, error)) { notice(ui::Icon::Ban, "Name taken"); break; } // a project has that name
            save_project_to(path);
            store->list(project_folder);
            if (ui.page == PageId::Project) back(); // from Project: the page before it, as the stock app's Save Project
        } else if (store && e.new_folder()) { // its folder's name next; CANCEL there saves nothing
            name_project_text = text;
            const auto& names = save_folders.names;
            std::string ready;
            for (unsigned n = 1; ready.empty() && n < 1000; ++n)
                if (std::find(names.begin(), names.end(), "Folder " + std::to_string(n)) == names.end()) ready = "Folder " + std::to_string(n);
            open_name(NameTarget::ProjectFolder, ready, NameEntry::capacity - 1, false);
        } else if (store && e.picks_folder()) save_named({save_folders.picked(e), text, true, target});
        else if (store) save_named({{}, text, false, target});
        break;
    case NameTarget::ProjectFolder: {
        const std::string folder = folder_name(text);
        if (folder.empty()) { notice(ui::Icon::Ban, "No name"); break; }
        save_named({folder, name_project_text, true, target});
        break;
    }
    case NameTarget::ProjectFind: case NameTarget::Plugin: break; // above
    case NameTarget::ProjectRename:
        if (name_path.empty()) std::snprintf(project.name, sizeof(project.name), "%s", text.c_str());
        else if (store) {
            store->rename(name_path, text); // the open project takes the name once its file has it (file_moved)
            store->list(project_folder);
        }
        break;
    case NameTarget::Marker: {
        int at = project.song.marker_at(name_bar);
        if (at >= 0) {
            auto& m = project.song.markers[size_t(at)];
            std::memset(m.name, 0, sizeof(m.name));
            std::strncpy(m.name, text.c_str(), sizeof(m.name) - 1);
            dirty = true;
        }
        break;
    }
    case NameTarget::Sound: {
        auto& t = track();
        if (!store || t.engine == EngineKind::None || t.sampled()) break;
        t.name_from(text.c_str());
        store->save_sound(text, melodee::save_sound(sound_of(t, text.c_str())));
        break;
    }
    case NameTarget::Sample:
        if (stock_record()) save_sample_internal = e.internal; // the stock app's Save Sample: the place kept for the next
        save_sample_as(text);
        break;
    case NameTarget::SampleAs: flatten_pad(text); break;
    case NameTarget::Bank: { // one bank as a build from before writes it; several in one file (model/project_file.h)
        auto& t = track();
        if (!library || t.engine != EngineKind::Sampler) break;
        const uint8_t picked = ui.kit_sheet.save ? ui.kit_sheet.picked() : uint8_t(1u << t.bank % sampler_banks);
        auto set = banks_of(project, ui.track, picked, text.c_str());
        if (set.banks.empty()) { notice(ui::Icon::Ban, "Banks empty"); break; }
        library->write_bank(text, set.banks.size() == 1 ? melodee::save_bank(set.banks[0].bank) : save_banks(set));
        break;
    }
    case NameTarget::Kit: { // the kit alone: the other tracks, the song and every pattern left out
        if (!store || track().engine != EngineKind::Sampler) break;
        auto kit = std::make_unique<Project>(project);
        for (unsigned n = 0; n < track_count; ++n) if (n != ui.track) kit->tracks[n] = Track {};
        kit->song = Song {};
        std::snprintf(kit->name, sizeof(kit->name), "%s", text.c_str());
        auto none = std::make_unique<PatternBank>();
        const std::string path = store->kit_path(text);
        if (path.empty()) { notice(ui::Icon::Card, "No card"); break; }
        store->save_copy(path, melodee::save_project(*kit, *none));
        notice(ui::Icon::Save, notice_name(text) + " saved");
        break;
    }
    case NameTarget::Mixdown:
        if (stock_song()) mixdown_internal = e.internal; // the stock app's: the place kept for the next
        mixdown(text);
        break;
    case NameTarget::Scene: project.scenes[name_scene_at % pattern_count].set_name(text.c_str()); dirty = true; break; // roadmap P5
    case NameTarget::Track: { // one undo step: the name alone, nothing sent to the engine
        auto& tr = project.tracks[name_track_at % track_count];
        if (!tr.used()) break;
        auto name_of = [&] { auto n = std::make_unique<TrackName>(); std::copy(tr.name, tr.name + name_length, n->text); n->named = tr.named; return n; };
        Edit edit = begin_edit(("Name track " + std::to_string(name_track_at % track_count + 1)).c_str(), name_track_at, -1, false);
        edit.name_before = name_of();
        tr.set_name(text.c_str());
        tr.named = true;
        edit.name_after = name_of();
        edits.push(std::move(edit));
        dirty = true;
        break;
    }
    case NameTarget::None: break;
    }
}

void Context::toggle_favourite() {
    auto& t = track();
    if (t.sampled() || t.engine == EngineKind::None) return;
    unsigned sound = t.preset;
    if (ui.page == PageId::Sounds) { // the sound on the cursor's row; STARRED and RECENT have none
        const int at = sound_at_cursor(t, ui);
        if (at < 0) return;
        sound = unsigned(at);
    }
    ui.settings.toggle_favourite(unsigned(t.engine), sound);
    if (store) store->save_settings(ui.settings.text());
}

void Context::pressure(unsigned pad, uint8_t value) {
    if (pad >= surface_pads || !ui.settings.pressure) return; // Settings: Pad pressure off
    if (pad < 16 && punch_pressure(pad, value)) return;          // Pad FX: a held punch's depth
    // Every note of a chord, on the track the pad played (a Record take's source track presses that track's notes).
    unsigned to = pad_track[pad] % track_count;
    for (auto k : pad_keys[pad])
        if (k >= 0) {
            send({Type::Pressure, uint8_t(to), 0, uint16_t(k & 0xff), int16_t(value)});
            if (!record_key_held(pad)) record_pressure(to, k & 0xff, value); // a Record take's pad: never into a pattern
        }
}

uint32_t Context::mute_grid(unsigned t) const {
    t %= track_count;
    if (!ui.settings.mute_quantize || !host.playing()) return 0;
    const auto& p = patterns.at[t][host.pattern_of(t) % pattern_count];
    return uint32_t(std::max<uint64_t>(played_ticks(p.q(), project.tracks[t].speed), 1));
}
bool Context::track_muted(unsigned t) const { return track_muted_now(project, host, t); }
void Context::set_mute(unsigned t, bool on) {
    project.tracks[t % track_count].mix.mute = on;
    Command c {Type::Mute, uint8_t(t), 0, 0, int16_t(on)};
    c.position = mute_grid(t); // issue 40: on the next step of Q while Mute quantize is on
    send(c);
    keep_mute(t, on); // kept in the sequence in hand (model/scene_links.h)
    record_mute(t % track_count, on, c.position ? patterns.at[t % track_count][host.pattern_of(t) % pattern_count].q() : 0);
}

// Issue 179: Seq Record on, a track's mute is a point of the clip that track plays, whichever track is selected. The
// take's undo takes it back too: a clip that is not the take's own is kept there as it was before its first mute.
void Context::record_mute(unsigned t, bool on, uint32_t snap) {
    const int position = host.position_of(t);
    if (!ui.recording || !host.playing() || host.count_in() || position < 0 || !project.tracks[t].used() || frozen(t)) return;
    const unsigned n = host.pattern_of(t) % pattern_count;
    auto& p = patterns.at[t][n];
    if (p.empty() && t != ui.track % track_count) return; // nothing plays there to mute
    if (!in_take(t, n)) {
        if (!take_edit) { take_edit = std::make_unique<Edit>(begin_edit("Take", t, -1, false)); take_track = -1; } // an audio track's take
        auto& kept = take_edit->patterns_before;
        if (std::none_of(kept.begin(), kept.end(), [&](const Edit::PatternAt& k) { return k.track == t && k.pattern == n; }))
            kept.push_back({uint8_t(t), uint8_t(n), p});
    }
    write_moved(t, n, uint32_t(position), motion_lane(motion_track_mute), on, snap);
}
void Context::set_solo(unsigned t, bool on) {
    project.tracks[t % track_count].mix.solo = on;
    Command c {Type::Solo, uint8_t(t), 0, 0, int16_t(on)};
    c.position = mute_grid(t);
    send(c);
}

void Context::set_channel_mute(unsigned n, bool on) {
    switch (channel_kind(n)) {
    case ChannelKind::Track: set_mute(n, on); break;
    case ChannelKind::Submix: project.subs[channel_sub(n)].mix.mute = on; send({Type::SubMix, uint8_t(channel_sub(n)), 0, Command::SubMute, int16_t(on)}); break;
    case ChannelKind::Bus: project.buses[channel_bus(n)].mute = on; send({Type::BusMute, 0, 0, uint16_t(channel_bus(n)), int16_t(on)}); break;
    default: break;
    }
}
void Context::set_channel_solo(unsigned n, bool on) {
    switch (channel_kind(n)) {
    case ChannelKind::Track: set_solo(n, on); break;
    case ChannelKind::Submix: project.subs[channel_sub(n)].mix.solo = on; send({Type::SubMix, uint8_t(channel_sub(n)), 0, Command::SubSolo, int16_t(on)}); break;
    default: break;
    }
}

void Context::open_input_chain(bool from_record) {
    open(PageId::Rack);
    ui.fx_sub = UiState::fx_sub_input;
    ui.fx_from_record = from_record;
    // Back goes to Record as B1 does, also where a track's chain was open under Record (open() went back to that one).
    if (from_record && back_target(ui) != PageId::Record && ui.back_depth < UiState::back_capacity) ui.back_stack[ui.back_depth++] = PageId::Record;
}

void Context::open_mixer_chain(bool picker) {
    const unsigned n = mixer_strip(ui);
    switch (channel_kind(n)) {
    case ChannelKind::Submix: open(PageId::Rack); ui.fx_sub = int8_t(channel_sub(n)); break;
    case ChannelKind::Bus: open(PageId::Bus); ui.sends_bus = uint8_t(channel_bus(n)); break;
    case ChannelKind::Master: open(PageId::Master); break;
    case ChannelKind::Input:
        if (stock_record()) { open(PageId::InputConfig); return; } // the stock app's: no chain
        open_input_chain(false); break;
    default: open(PageId::Rack); break;
    }
    if (picker) door_picker(unsigned(channel_chain(n)), UiState::PickerDoor::Mixer);
}

// Stage's FX ((b) step 6), as the mixer's FX block: an effect to edit on its FX page (a kit's pad chain on PadFx), the
// plus the picker on that chain, back on Stage once one is in.
void Context::open_stage_chain(bool picker) {
    const auto& t = track();
    const unsigned chain = stage_fx_chain(t, ui.track);
    open(t.engine == EngineKind::Sampler ? PageId::PadFx : PageId::Rack);
    if (picker) door_picker(chain, UiState::PickerDoor::Stage);
}

// The picker on chain `chain`'s open slot (the plus), opened through `door`; none on a full chain.
void Context::door_picker(unsigned chain, UiState::PickerDoor door) {
    if (project.chain(chain).count() >= project.chain(chain).size) return;
    ui.fx_cursor[UiState::cursor_of(chain)] = uint8_t(project.chain(chain).count()); // the plus
    ui.picker_open = true; ui.picker_items = false; ui.picker_replaces = false;
    ui.picker_door = door;
}

void Context::picker_done() {
    const auto door = ui.picker_door;
    ui.picker_door = UiState::PickerDoor::None;
    if (door == UiState::PickerDoor::Mixer) open(PageId::Mixer); // the channel and its FX block, as they were
    else if (door == UiState::PickerDoor::Stage) open(PageId::Stage); // its FX page, the new effect in hand
}

void Context::set_step(unsigned t, unsigned at, const Step& value) {
    auto& tr = project.tracks[t % track_count];
    auto& p = patterns.at[t % track_count][tr.pattern];
    if (at >= p.steps()) return;
    p.set_step(at, value);
    sync_pattern(t, tr.pattern);
}

void Context::free_retired() {
    Pattern* old = nullptr;
    while (host.take_retired_pattern(old)) delete old;
    const Slices* chop = nullptr; // a sample's chop a newer one replaced (issue 24)
    while (host.take_retired_chop(chop)) delete chop;
}

void Context::sync_pattern(unsigned t, unsigned p) {
    free_retired();
    Command c {Type::PatternData, uint8_t(t % track_count), uint8_t(p % pattern_count)};
    c.data = new Pattern(played_pattern(patterns.at[t % track_count][p % pattern_count], project.tracks[t % track_count].speed)); // as it plays: its feel, its track's speed (roadmap P1)
    if (!host.send(c)) delete c.data;
    dirty = true;
    ++heavy_serial;
}

// Seq Record + a pot: a point of the playing pattern's Motion at the tick playing (roadmap P1: tick resolution).
void Context::record_motion(int lane, int value, uint32_t snap) {
    if (!ui.recording || !host.playing() || host.count_in() || lane < 0) return;
    if (frozen(ui.track)) return; // freeze plan F2b
    auto& t = track();
    auto& p = pattern();
    uint32_t at = uint32_t(std::max(host.position_of(ui.track), 0));
    if (int before = 0; launch_waits(host.ticks(), before)) at = wrap_tick(before, p.length); // the launched pattern's last bars
    write_moved(ui.track % track_count, t.pattern % pattern_count, at, lane, value, snap);
}

// A control moved at tick `at` of a track's pattern: its point there.
void Context::write_moved(unsigned t, unsigned pattern, uint32_t at, int lane, int value, uint32_t snap) {
    auto& p = patterns.at[t][pattern];
    MotionPoint m;
    if (snap) at = (at / snap + 1) * snap; // where it is heard (issue 40: a quantized mute)
    m.tick = at % std::max<uint32_t>(p.length, 1);
    m.param = uint8_t(lane_param(lane)); m.pad = uint8_t(lane_pad(lane) % sampler_pads); m.value = int16_t(value);
    // A point a 96th of a quarter at most on a lane, as recording kept them before the clock went to 960: a move
    // inside that replaces the one before, so a pot turned fast fills the pattern's Motion no faster than it did.
    constexpr uint32_t thin = ticks_per_quarter / 96;
    for (size_t n = p.motion_lower(m.tick); n-- > 0 && p.motion[n].tick + thin > m.tick;)
        if (p.motion[n].on(m.param, m.pad) && !p.motion[n].lock()) { p.motion.erase(p.motion.begin() + long(n)); break; }
    if (!snap) motion_sweep.pass(p, int(t << 8 | pattern), lane, m.param, m.pad, m.tick, now); // issue 123
    if (!p.write_motion(m)) return; // full: the move still sounds, it is just not kept
    sync_motion(t, pattern);
}

// Seq Record: a held key's pressure, from a pad or MIDI in, as that key's PRESSURE lane on the selected track, when
// the track's sound takes pressure (a PLUGIN track's plug-in, a MIDI track's PRESSURE when on). Note Repeat and the
// arp play notes the press did not: there it is not kept (the repeats keep it in their velocities).
void Context::record_pressure(unsigned t, int key, int value) {
    if (t % track_count != ui.track % track_count || key < 0 || key > 127) return;
    const auto& tr = track();
    const bool takes = tr.engine == EngineKind::Plugin ||
                       (tr.engine == EngineKind::Midi && tr.params[midi_track::PressureOut] != midi_track::PressureOff);
    if (!takes || tr.repeat || tr.arp || !ui.recording || !host.playing() || host.count_in()) return;
    record_motion(motion_lane(motion_pressure, unsigned(key)), value);
    pressure_taken[ui.track % track_count].set(size_t(key), value > 0);
}

void Context::write_lock(int lane, uint32_t tick, uint32_t hold, int value) {
    if (lane < 0) return;
    auto& t = track();
    auto& p = pattern();
    MotionPoint m;
    m.tick = tick % std::max<uint32_t>(p.length, 1); m.hold = note_ticks(hold);
    m.param = uint8_t(lane_param(lane)); m.pad = uint8_t(lane_pad(lane) % sampler_pads); m.value = int16_t(value);
    if (!p.write_motion(m)) { notice(ui::Icon::Motion, "Motion full"); return; }
    sync_motion(ui.track, t.pattern);
}

bool Context::clear_lock(const Binding& b, bool say_none) {
    uint32_t tick = 0, hold = 0;
    if (b.kind != Binding::Kind::Lock || b.id < 0 || !lock_place(project, ui, pattern(), tick, hold)) return false;
    const int lane = int(b.id);
    const unsigned param = lane_param(lane), pad = lane_pad(lane) % sampler_pads;
    tick %= std::max<uint32_t>(pattern().length, 1);
    const std::string name = lane_name(track(), lane, &project);
    if (!pattern().lock_at(tick, param, pad)) {
        if (say_none) notice(ui::Icon::Ban, "No " + notice_name(name) + " lock");
        return false;
    }
    if (frozen_edit(freeze_scope(project, ui, b))) return false; // a frozen track's prints hold it: "Unfreeze track N?" first
    touch_gesture(b); // as a turn of the card: a held step's undo step takes it in
    remove_lock(pattern(), tick, param, pad);
    sync_motion(ui.track, track().pattern);
    ui.held_edited = true; // Steps: letting the step go keeps it
    notice(ui::Icon::Trash, notice_name(name) + " lock", "Erase " + notice_name(name) + " lock"); // the stock profile's Step Edit shows its own
    return true;
}

void Context::sync_motion(unsigned t, unsigned p) {
    int which = int((t % track_count) << 8 | (p % pattern_count));
    if (motion_waiting >= 0 && motion_waiting != which) sync_pattern(unsigned(motion_waiting) >> 8, unsigned(motion_waiting) & 0xff);
    motion_waiting = which;
    dirty = true;
    ++heavy_serial; // at the write: the pattern goes to the audio thread a little later (flush_motion())
    flush_motion();
}

// Seq Record with the arp on (Note Repeat): each note it played goes into the pattern it fell in, where it fell, as
// long as the arp held it (roadmap P1); one pattern copy for the audio thread for all that came.
void Context::take_arp_notes() {
    EngineHost::ArpWritten w;
    int synced = -1;
    while (host.take_arp_written(w)) {
        if (!ui.recording) continue;
        auto& p = patterns.at[w.track % track_count][w.pattern % pattern_count];
        Event e;
        e.tick = w.tick % std::max<uint32_t>(p.length, 1); e.length = note_ticks(w.length);
        e.key = uint8_t(w.key & 0xff); e.pitch = int8_t(w.key >> 8); e.velocity = uint8_t(std::clamp<int>(w.velocity, 1, 127));
        e.cutoff = w.cutoff; // a 16 Levels Filter repeat's cutoff + 1 (roadmap P3)
        if (!p.add(e)) { notice(ui::Icon::Pattern, "Clip full"); continue; }
        int which = int(w.track % track_count) << 8 | int(w.pattern % pattern_count);
        if (synced >= 0 && synced != which) sync_pattern(unsigned(synced) >> 8, unsigned(synced) & 0xff);
        synced = which;
    }
    if (synced >= 0) sync_pattern(unsigned(synced) >> 8, unsigned(synced) & 0xff);
}

void Context::flush_motion() {
    if (motion_waiting < 0 || now - motion_synced < motion_sync_ms) return;
    sync_pattern(unsigned(motion_waiting) >> 8, unsigned(motion_waiting) & 0xff);
    motion_waiting = -1;
    motion_synced = now;
}

// A kit pad's own value turned while recording: a lane of that pad (the last hit).
void Context::record_pad_motion(PadParam which, int value) {
    if (!track().sampled()) return;
    record_motion(motion_lane(motion_pad_param(which), track().last_pad % sampler_pads), value);
}

void Context::clear_lane(int lane) {
    if (lane < 0) return;
    auto& t = track();
    const std::string name = lane_name(t, lane, &project);
    edit_pattern(ui.track, t.pattern, ("Erase " + name + " motion").c_str(), [&] { // one undo (the pattern holds its motion), or part of a take
        if (pattern().clear_lane(lane_param(lane), lane_pad(lane) % sampler_pads)) sync_pattern(ui.track, t.pattern);
    });
    notice(ui::Icon::Trash, notice_name(name) + " motion", "Erase " + notice_name(name) + " motion");
}

void Context::launch(unsigned t, unsigned p, LaunchAt at) {
    auto& tr = project.tracks[t % track_count];
    launch_from[t % track_count] = host.playing() && !host.song_playing() ? launch_tick(at, t) : 0; // before lead_pattern moves
    if (!chaining) { // a pattern launched by hand: the chain ends
        tr.chain_count = 0; chain_queued[t % track_count] = false;
        if (chain_lead == int(t % track_count)) chain_lead = -1;
    }
    tr.pattern = uint8_t(p % pattern_count);
    tr.off = false; // a launch ends off (sequence links)
    ui.lead_pattern = tr.pattern; // BPM per pattern: the one launched last leads
    send({Type::Pattern, uint8_t(t), uint8_t(at), 0, int16_t(tr.pattern)});
    if (ui.recording && host.song_playing()) record_launch(t % track_count, tr.pattern, at);
}

unsigned Context::song_sixteenth() const { return host.song_bar() * 16 + (host.ticks() % project.bar_ticks()) / sixteenth_ticks; }

// Seq Record into the song: a launch is written as a clip from the bar it takes over on (Launch: the next, or as the
// pass of the clip playing ends); one for a later bar waits, the clip being written growing on till then (song_tick()).
void Context::record_launch(unsigned t, unsigned p, LaunchAt at) {
    const unsigned bar = song_launch_bar(at, t);
    record_wait_bar[t] = 0;
    if (bar >= song_bars) return;
    if (bar > host.song_bar() + 1) { record_wait_bar[t] = uint16_t(bar); record_wait_pattern[t] = uint8_t(p); return; }
    place_launch(t, p, bar);
    seen_song_bar = host.song_bar();
}

void Context::place_launch(unsigned t, unsigned p, unsigned bar) {
    if (bar >= song_bars) return;
    project.song.place({uint8_t(t), uint8_t(p), uint16_t(bar), 1, false});
    recording_from[t] = uint16_t(bar);
    recording_tracks |= uint16_t(1u << t);
    sync_song();
}

// Each bar the clips being written grow by one, so the song always holds the
// bar after the one playing; past 128 bars (max_bars) a new clip carries on.
void Context::song_tick() {
    if (stock_song()) stock_song_follow(*this);
    bool on = ui.recording && host.song_playing();
    if (!on) {
        if (recording_tracks) finish_launches();
        if (recording_punch >= 0) end_punch();
        seen_song_bar = ~0u;
        return;
    }
    unsigned bar = host.song_bar();
    if (bar == seen_song_bar) return;
    if (seen_song_bar != ~0u && bar < seen_song_bar) { finish_launches(); seen_song_bar = bar; return; } // the loop came round
    seen_song_bar = bar;
    for (unsigned t = 0; t < track_count; ++t) // a launch waiting for its bar (record_launch()): its clip from the next
        if (record_wait_bar[t] && record_wait_bar[t] <= bar + 1) { place_launch(t, record_wait_pattern[t], bar + 1); record_wait_bar[t] = 0; }
    if (!recording_tracks) return;
    auto& song = project.song;
    for (unsigned t = 0; t < track_count; ++t) {
        if (!(recording_tracks & (1u << t))) continue;
        int index = -1;
        for (unsigned n = 0; n < song.count; ++n) if (song.clips[n].track == t && song.clips[n].bar == recording_from[t]) index = int(n);
        if (index < 0) { recording_tracks &= uint16_t(~(1u << t)); continue; }
        Clip clip = song.clips[size_t(index)];
        if (clip.end() != bar + 1 || bar + 1 >= song_bars) continue;
        if (clip.bars >= max_bars) { // a new clip carries on
            song.place({clip.track, clip.pattern, uint16_t(bar + 1), 1, false});
            recording_from[t] = uint16_t(bar + 1);
            continue;
        }
        song.cut(t, bar + 1, bar + 2); // what was written after it gives way
        for (unsigned n = 0; n < song.count; ++n)
            if (song.clips[n].track == t && song.clips[n].bar == recording_from[t]) { ++song.clips[n].bars; break; }
    }
    sync_song();
}

// Seq Record off or the song stopped: each clip ends with the bar that was playing (`tracks`: a bit each; a track
// going off, its own).
void Context::finish_launches(uint16_t tracks) {
    auto& song = project.song;
    unsigned bar = seen_song_bar == ~0u ? 0 : seen_song_bar;
    for (unsigned t = 0; t < track_count; ++t) {
        if (!(recording_tracks & tracks & (1u << t))) continue;
        for (unsigned n = 0; n < song.count; ++n) {
            auto& c = song.clips[n];
            if (c.track != t || c.bar != recording_from[t]) continue;
            unsigned end = std::max<unsigned>(bar + 1, c.bar + 1u);
            if (c.end() > end) c.bars = uint16_t(end - c.bar);
            break;
        }
    }
    recording_tracks = uint16_t(recording_tracks & ~tracks);
    for (unsigned t = 0; t < track_count; ++t) if (tracks >> t & 1) record_wait_bar[t] = 0; // a launch waiting goes too
    sync_song();
}

void Context::begin_punch(unsigned kind, uint8_t target, uint8_t depth) {
    if (recording_punch >= 0) end_punch();
    if (!(ui.recording && host.song_playing())) return;
    unsigned at = song_sixteenth();
    punch_take = SongPunch {uint16_t(at / 16), uint8_t(at % 16), 1, uint8_t(kind), target, depth};
    recording_punch = int(at);
}

void Context::end_punch() {
    if (recording_punch < 0) return;
    unsigned now = host.song_playing() ? song_sixteenth() : unsigned(recording_punch) + 1;
    int length = int(now) - recording_punch;
    punch_take.length = uint8_t(std::clamp(length, 1, 255));
    recording_punch = -1;
    if (project.song.add_punch(punch_take)) sync_punches();
}

void Context::sync_punches() {
    const auto& song = project.song;
    for (unsigned n = 0; n < song.punch_count; ++n) {
        Command c {Type::SongPunchSet, 0, 0, uint16_t(n)};
        c.song_punch = song.punches[n];
        send(c);
    }
    send({Type::SongPunchCount, 0, 0, 0, int16_t(song.punch_count)});
}

void Context::clear_pattern(unsigned t, unsigned p) {
    auto& pattern = patterns.at[t % track_count][p % pattern_count];
    bool cleared = pattern.clear_notes_and_motion(); // its Motion too, as the question says
    if (pattern.audio.used()) { pattern.audio = {}; cleared = true; } // an audio track's take (issue 135); its file stays for Undo
    if (!cleared) return;
    sync_pattern(t, p);
}

void Context::copy_pattern(unsigned t, unsigned from, unsigned to, int from_track) {
    unsigned source_track = from_track < 0 ? t % track_count : unsigned(from_track) % track_count;
    if (from == to && source_track == t % track_count) return;
    patterns.at[t % track_count][to % pattern_count] = patterns.at[source_track][from % pattern_count];
    sync_pattern(t, to);
}

// Undo and redo. ----------------------------------------------------------

void Context::notice(ui::Icon glyph, const std::string& words) { put_notice(ui, glyph, words, now); }

void Context::notice(ui::Icon glyph, const std::string& words, const std::string& stock) {
    put_notice(ui, glyph, stock_notices() ? stock : words, now);
}


void Context::undo_notice(ui::Icon glyph, const std::string& words, UiState::NoticeUndo kind) {
    notice(glyph, words);
    ui.notice_undo = kind;
}

void Context::restore_pattern(unsigned t, unsigned p, const Pattern& value) {
    t %= track_count; p %= pattern_count;
    if (patterns.at[t][p] == value) return;
    patterns.at[t][p] = value;
    sync_pattern(t, p);
}

void Context::restore_pad(unsigned t, unsigned kit, const PadState& value) {
    t %= track_count; kit %= sampler_pads;
    set_pad_state(project.tracks[t], kit, value);
    send_pad(t, kit);
    send_trims(t, kit);
    sync_chain(pad_chain(t, kit));
}

// Round 3 "instrument C": kit pad `kit`'s zone trims to the audio thread, afresh (the pad's first let go).
void Context::send_trims(unsigned t, unsigned kit) {
    t %= track_count; kit %= sampler_pads;
    Command clear {Type::ZoneTrim, uint8_t(t), 0, uint16_t(kit)};
    clear.position = UINT32_MAX;
    send(clear);
    for (const auto& z : project.tracks[t].zone_trims)
        if (z.used() && z.pad == kit) send(zone_trim_command(t, z));
}

void Context::delete_pad(unsigned kit) {
    kit %= sampler_pads;
    auto& t = track();
    if (!t.pads[kit].used()) { close_pad_gap(kit); return; } // an empty pad: the pads after it move down one (shell/pad_gap.h)
    Edit edit;
    edit.what = pad_text("Delete", kit); edit.track = ui.track; edit.pad = int16_t(kit);
    edit.pad_before = pad_state(t, kit);
    edit.pad_after = PadState {};
    edit.pad_after.chain.size = pad_slots;
    restore_pad(ui.track, kit, edit.pad_after);
    // What went, with the undo keys (D1-A); pads after it to move down: say that Erase + this pad again does it.
    char label[4]; pad_label(kit, label);
    if (asks_before_undoable()) notice(ui::Icon::Trash, label, gap_closes(t, kit) ? pad_text("Deleted", kit) + " \xc2\xb7 again closes gap" : edit.what); // the stock profile's words
    else undo_notice(ui::Icon::Trash, label); // the bin and the undo keys: Erase + the empty pad again closes the gap
    edits.push(std::move(edit));
}

// Erase + an empty kit pad, stopped (shell/pad_gap.h): the gap closed, as one undo.
void Context::close_pad_gap(unsigned kit) {
    kit %= sampler_pads;
    if (!gap_closes(track(), kit)) { char empty[4]; pad_label(kit, empty); notice(ui::Icon::Ban, std::string(empty) + " empty"); return; }
    unsigned last = kit + 1; // the last pad with a sample that moves
    for (unsigned n = kit + 1; n < gap_end(kit); ++n) if (track().pads[n].used()) last = n;
    char first_label[4], last_label[4];
    pad_label(kit + 1, first_label); pad_label(last, last_label);
    std::string what = last == kit + 1 ? std::string(first_label) + " down one" : std::string(first_label) + "-" + last_label + " down one";
    Edit edit = begin_edit(what.c_str(), ui.track, -1, false);
    edit.track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    edit.master_before = std::make_unique<MasterState>(master_of(project));
    auto next = std::make_unique<TrackState>(*edit.track_before);
    melodee::close_pad_gap(next->track, next->patterns, kit);
    restore_track(*this, ui.track, *next);
    close_pad_gap_names(project, ui.track, kit);
    edit.master_after = std::make_unique<MasterState>(master_of(project));
    if (*edit.master_after == *edit.master_before) { edit.master_before.reset(); edit.master_after.reset(); }
    else restore_master(*edit.master_after);
    edit.track_after = std::move(next);
    edits.push(std::move(edit));
    dirty = true;
    undo_notice(ui::Icon::ArrowDown, what, UiState::NoticeUndo::Changed);
}

void Context::erase_pad_notes(unsigned kit) {
    kit %= sampler_pads;
    const int key = int(sampler_first_note + kit);
    std::string what = pad_text("Erase", kit) + " notes"; // the undo step's name, and the stock profile's words
    bool found = false;
    auto erase = [&] {
        auto& p = pattern();
        auto before = p.events.size();
        p.events.erase(std::remove_if(p.events.begin(), p.events.end(), [&](const Event& e) { return e.key == key; }), p.events.end());
        if (p.events.size() == before) return;
        sync_pattern(ui.track, track().pattern);
        found = true;
    };
    edit_pattern(ui.track, track().pattern, what.c_str(), erase); // inside a take, part of it
    char label[4]; pad_label(kit, label);
    if (found) notice(ui::Icon::Trash, std::string(label) + " notes", what);
    else notice(ui::Icon::Ban, std::string(label) + " \xc2\xb7 no notes");
}

void Context::copy_pad(unsigned from_track, unsigned from, unsigned to) {
    from_track %= track_count; from %= sampler_pads; to %= sampler_pads;
    bool here = from_track == ui.track % track_count;
    if (here && from == to) return;
    const auto& source = project.tracks[from_track]; // another kit's (issue 48: the pad was read off the selected track)
    char a[4], b[4]; pad_label(from, a); pad_label(to, b);
    if (source.engine != EngineKind::Sampler || !source.pads[from].used()) { notice(ui::Icon::Ban, std::string(a) + " empty"); return; }
    auto& t = track();
    Edit edit;
    edit.what = std::string("Copy to ") + b; // the History's row and Undo's notice: three words at most
    edit.track = ui.track; edit.pad = int16_t(to);
    edit.pad_before = pad_state(t, to);
    edit.pad_after = pad_state(source, from);
    restore_pad(ui.track, to, edit.pad_after);
    notice(ui::Icon::Copy, (here ? std::string() : "T" + std::to_string(from_track + 1) + " ") + a + " \xe2\x86\x92 " + b); // "T2 A01 → B01"
    edits.push(std::move(edit));
}

Edit Context::begin_edit(const char* what, unsigned t, int p, bool song) {
    close_gesture(); // kept before this edit, as it came first
    Edit edit;
    edit.what = what; edit.track = uint8_t(t % track_count);
    if (p >= 0) { edit.pattern = int16_t(unsigned(p) % pattern_count); edit.pattern_before = std::make_unique<Pattern>(patterns.at[edit.track][edit.pattern]); }
    if (song) edit.song_before = std::make_unique<Song>(project.song);
    return edit;
}

// Keeps what changed since begin_edit(); an edit that changed nothing is dropped.
bool Context::commit_edit(Edit&& edit) {
    bool changed = false;
    if (edit.pattern_before) {
        const auto& now = patterns.at[edit.track][unsigned(edit.pattern)];
        bool differs = now != *edit.pattern_before;
        if (differs) edit.pattern_after = std::make_unique<Pattern>(now);
        else { edit.pattern_before.reset(); edit.pattern = -1; }
        changed |= differs;
    }
    // Byte compares: a stray difference only keeps a part that did not change.
    if (edit.song_before) {
        if (std::memcmp(edit.song_before.get(), &project.song, sizeof(Song)) != 0) { edit.song_after = std::make_unique<Song>(project.song); changed = true; }
        else edit.song_before.reset();
    }
    if (edit.motion_before) {
        auto now_motion = track_motion(edit.motion_before->track);
        if (!(now_motion == *edit.motion_before)) { edit.motion_after = std::make_unique<TrackMotion>(std::move(now_motion)); changed = true; }
        else edit.motion_before.reset();
    }
    if (edit.patterns_after.empty() && !edit.patterns_before.empty()) { // other tracks' clips a take muted (issue 179)
        auto& was = edit.patterns_before;
        was.erase(std::remove_if(was.begin(), was.end(), [&](const Edit::PatternAt& k) { return patterns.at[k.track][k.pattern] == k.value; }), was.end());
        for (const auto& k : was) edit.patterns_after.push_back({k.track, k.pattern, patterns.at[k.track][k.pattern]});
        changed |= !was.empty();
    }
    return !changed || edits.push(std::move(edit));
}

void Context::restore_song(const Song& value) {
    project.song = value;
    sync_song();
    sync_punches();
}

TrackMotion Context::track_motion(unsigned t) const {
    TrackMotion m;
    m.track = uint8_t(t % track_count);
    for (unsigned p = 0; p < pattern_count; ++p) m.lanes[p] = patterns.at[m.track][p].motion;
    return m;
}

void Context::restore_motion(const TrackMotion& value) {
    for (unsigned p = 0; p < pattern_count; ++p) {
        auto& pattern = patterns.at[value.track % track_count][p];
        if (pattern.motion == value.lanes[p]) continue;
        pattern.motion = value.lanes[p];
        sync_pattern(value.track, p);
    }
}

void Context::apply_edit(const Edit& e, bool after) {
    if (e.pad >= 0) restore_pad(e.track, unsigned(e.pad), after ? e.pad_after : e.pad_before);
    if (after) for (const auto& [kit, value] : e.pads_after) restore_pad(e.track, kit, value);
    else for (auto p = e.pads_before.rbegin(); p != e.pads_before.rend(); ++p) restore_pad(e.track, p->first, p->second);
    const auto& pattern = after ? e.pattern_after : e.pattern_before;
    if (e.pattern >= 0 && pattern) restore_pattern(e.track, unsigned(e.pattern), *pattern);
    const auto& song = after ? e.song_after : e.song_before;
    if (song) restore_song(*song);
    if (e.song_from >= 0 && ui.copying == UiState::Copying::Bars) ui.song_cursor = uint16_t(after ? e.song_to : e.song_from); // a placing, its part in hand: placed again from there
    const auto& motion = after ? e.motion_after : e.motion_before;
    if (motion) restore_motion(*motion);
    const auto& whole = after ? e.track_after : e.track_before;
    if (whole) restore_track(*this, e.track, *whole); // last: its pack carries the motion as restored
    if (e.swap_a >= 0) trade_tracks(*this, unsigned(e.swap_a), unsigned(e.swap_b)); // a move: the same swap again
    if (e.column >= 0)
        for (const auto& [t, value] : after ? e.column_after : e.column_before) restore_pattern(t, unsigned(e.column), value);
    for (const auto& p : after ? e.patterns_after : e.patterns_before) restore_pattern(p.track, p.pattern, p.value); // roadmap P5
    const auto& chain = after ? e.chain_after : e.chain_before;
    if (e.chain >= 0 && chain) restore_chain(unsigned(e.chain), *chain);
    if (const auto& m = after ? e.note_fx_after : e.note_fx_before) restore_note_fx(e.track, *m);
    if (const auto& m = after ? e.mix_after : e.mix_before) restore_mix(*m);
    if (const auto& m = after ? e.effects_after : e.effects_before) restore_effects(*m);
    if (const auto& m = after ? e.sound_after : e.sound_before) restore_sound(e.track, *m);
    if (const auto& m = after ? e.name_after : e.name_before) { auto& tr = project.tracks[e.track % track_count]; tr.set_name(m->text); tr.named = m->named; }
    if (e.colour_before >= 0) project.tracks[e.track % track_count].colour = uint8_t(after ? e.colour_after : e.colour_before); // issue 69
    if (const auto& m = after ? e.master_after : e.master_before) restore_master(*m);
    if (const auto& m = after ? e.chop_after : e.chop_before) restore_chop(*m);
    if (e.pattern_was >= 0 && e.pattern >= 0) // the pattern it played before, or the one the edit made it play, kept
        pick(e.track % track_count, unsigned(after ? e.pattern : e.pattern_was) % pattern_count, LaunchAt::NextBar);
    if (const auto& m = after ? e.jams_after : e.jams_before) { jams = *m; publish_jams(); } // a jam deleted (JAMS' ERASE)
    if (const auto& m = after ? e.scene_after : e.scene_before) { // a sequence kept or cleared
        project.scenes[m->index % pattern_count] = m->scene;
        for (unsigned t = 0; t < track_count; ++t) {
            project.tracks[t].in_scene[m->index % pattern_count] = m->kept[t];
            set_scene_muted(project.tracks[t], m->index, m->muted >> t & 1);
        }
    }
    if (const auto& m = after ? e.tempo_after : e.tempo_before) {
        for (unsigned n = 0; n < pattern_count; ++n)
            if (project.pattern_tempo[n] != m->patterns[n]) { project.pattern_tempo[n] = m->patterns[n]; send({Type::PatternTempo, 0, 0, uint16_t(n), int16_t(m->patterns[n])}); }
        if (project.tempo != m->tempo) { project.tempo = m->tempo; send({Type::Tempo, 0, 0, 0, int16_t(project.tempo)}); }
        if (project.seq_tempo != m->per_pattern) { project.seq_tempo = m->per_pattern; send({Type::SeqTempo, 0, 0, ui.lead_pattern, int16_t(m->per_pattern)}); }
    }
    dirty = true;
    take_track = -1;
}

void Context::flush_usage() {
    if (!store || !usage.on()) return;
    auto text = usage.take(now);
    if (!text.empty()) store->append_usage(usage.file(), text);
}

void Context::undo() {
    end_take();                             // a Chop take is the step undone, whole
    close_gesture();                        // a pot's turns just made are the step undone
    close_hold(hold.pad);                   // so is a held pad's note
    if (ui.recording) set_recording(false); // a take in progress ends, and is the edit undone
    if (const Edit* last = edits.last(); last && last->swap_a >= 0) // a track move waits for a take that hears it
        if (auto why = swap_waits(*this, unsigned(last->swap_a), unsigned(last->swap_b)); !why.empty()) { notice(ui::Icon::Ban, why); return; } // swap_waits(): a take uses the track
    if (const Edit* last = edits.last(); last && edit_covers(*last)) { ask_unfreeze(edit_track(*last)); return; } // freeze plan F2c
    Edit* e = edits.undo();
    if (!e) { notice(ui::Icon::Undo, "Nothing"); return; }
    apply_edit(*e, false);
    swap_plugin(*e, false);
    restore_let_go(*e, false); // the plug-ins it let go of, as they were heard
    usage.undo(now, false, notice_plain(e->what), ui.page); // a name in it marked (notice_name)
    notice(ui::Icon::Undo, e->what); // the edit's name (three words at most), as the History lists it
}

void Context::redo() {
    close_gesture();
    close_hold(hold.pad);
    if (ui.recording) return; // a take in progress would be lost under it
    if (const Edit* next = edits.next(); next && next->swap_a >= 0)
        if (auto why = swap_waits(*this, unsigned(next->swap_a), unsigned(next->swap_b)); !why.empty()) { notice(ui::Icon::Ban, why); return; } // swap_waits(): a take uses the track
    if (const Edit* next = edits.next(); next && edit_covers(*next)) { ask_unfreeze(edit_track(*next)); return; } // freeze plan F2c
    Edit* e = edits.redo();
    if (!e) { notice(ui::Icon::Redo, "Nothing"); return; }
    restore_let_go(*e, true); // their states as heard now, before it lets go of them again
    apply_edit(*e, true);
    swap_plugin(*e, true);
    usage.undo(now, true, notice_plain(e->what), ui.page);
    notice(ui::Icon::Redo, e->what);
}

void Context::set_length(uint32_t ticks) {
    auto& p = pattern();
    ticks = std::clamp<uint32_t>(ticks, 1, project.max_length(track().pattern));
    stop_growing(ui.track, track().pattern);
    if (p.length == ticks && !p.free) return;
    p.length = ticks;
    p.free = false;
    sync_pattern(ui.track, track().pattern);
}

// K1 turned below 1 bar: an empty pattern with no notes on another track in its sequence is Free again, a bar long
// until a take sets its length (shell/free_length.h).
void Context::set_free() {
    auto& p = pattern();
    unsigned bar = std::max(project.bar_ticks(track().pattern), 1u);
    if (!free_offered(p, column_fit(project, patterns, ui.track).length)) return;
    if (p.free && p.length == bar) return;
    p.free = true;
    p.length = bar;
    p.fit_lanes();
    sync_pattern(ui.track, track().pattern);
}

void Context::stop_growing(unsigned t, unsigned p) {
    if (free_take.track == int(t % track_count) && free_take.pattern == int(p % pattern_count)) free_take = {};
}

// Seq Record on an empty Free pattern. With notes on another track in its sequence, it takes the longest of them
// and counts with that track; else it grows a bar at a time from the bar playing (free_tick()). An audio track's take
// (D13-B) begins where its pattern comes round, a bar long until then: it grows from there, counted from its top.
void Context::start_free(unsigned t, unsigned p, bool song, bool audio) {
    free_take = {};
    t %= track_count; p %= pattern_count;
    auto& pat = patterns.at[t][p];
    if (!pat.is_free() || song) return;
    ColumnFit fit = column_fit(project, patterns, t);
    pat.free = false;
    if (fit.length) {
        pat.length = fit.length;
        pat.fit_lanes();
        sync_pattern(t, p);
        if (host.playing()) send({Type::Rebase, uint8_t(t), uint8_t(p), uint16_t(fit.track)});
        return;
    }
    pat.length = std::max(project.bar_ticks(p), 1u);
    pat.fit_lanes();
    sync_pattern(t, p);
    free_take.track = int(t); free_take.pattern = int(p);
    free_take.audio = audio; free_take.rebased = audio;
    free_tick();
    notice(ui::Icon::Pattern, pattern_name(p) + " \xc2\xb7 Free"); // Seq Record or Stop ends it
}

// The take on a Free pattern ends: at the end of the bar playing, or in a bar's first eighth at that bar line,
// with what was played since moved to the top. Nothing taken: Free again.
void Context::end_free() {
    if (free_take.track < 0) return;
    FreeTake take = free_take;
    free_take = {};
    unsigned t = unsigned(take.track) % track_count, p = unsigned(take.pattern) % pattern_count;
    auto& pat = patterns.at[t][p];
    unsigned bar = std::max(project.bar_ticks(p), 1u);
    if (pat.empty() && pat.motion.empty()) {
        pat.free = true;
        pat.length = bar;
        sync_pattern(t, p);
        return;
    }
    if (!take.full) {
        uint32_t position = take.seen;
        if (take.rebased && host.playing() && !host.count_in() && host.pattern_of(t) % pattern_count == p) {
            int at = host.position_of(t);
            if (at >= 0) position = uint32_t(at);
        }
        free_close(pat, free_end(position, bar, ticks_per_quarter / 2, project.max_length(p)));
        sync_pattern(t, p);
    }
    unsigned bars = pattern_bars(project, pat, p);
    notice(ui::Icon::Pattern, pattern_name(p) + " \xc2\xb7 " + std::to_string(bars) + (bars == 1 ? " bar" : " bars"));
}

// Often (shell/lights.cpp): the growing take keeps the bar playing and the next in its pattern; K1's card learns
// what the selected pattern's sequence holds.
void Context::free_tick() {
    unsigned selected = ui.track % track_count, shown = track().pattern % pattern_count;
    ui.column_ticks = column_fit(project, patterns, selected).length;
    ui.free_growing = free_take.track == int(selected) && free_take.pattern == int(shown);
    if (free_take.track < 0 || free_take.full) return;
    unsigned t = unsigned(free_take.track) % track_count, p = unsigned(free_take.pattern) % pattern_count;
    if (!host.playing() || host.count_in() || host.song_playing() || host.pattern_of(t) % pattern_count != p) return;
    if (free_take.audio && (host.audio_take_track() != int(t) || host.audio_take_pattern() != int(p))) return; // not begun yet
    int at = host.position_of(t);
    if (at < 0) return;
    auto& pat = patterns.at[t][p];
    uint32_t bar = std::max(project.bar_ticks(p), 1u), most = project.max_length(p), position = uint32_t(at);
    if (!free_take.rebased) { // from the top of the bar playing, then its pattern grows ahead of it
        send({Type::Rebase, uint8_t(t), uint8_t(p), uint16_t(0xffff)});
        free_take.rebased = true;
        position %= bar;
    }
    free_take.seen = position;
    uint32_t want = free_grown(position, bar, most);
    if (want > pat.length) { pat.length = want; sync_pattern(t, p); }
    if (pat.length >= most && position + bar >= most) {
        free_take.full = true;
        notice(ui::Icon::Pattern, std::to_string(max_bars) + " bars max");
    }
}

void Context::set_division(Division division) {
    if (pattern().division == division) return;
    pattern().division = division;
    sync_pattern(ui.track, track().pattern);
}

// The project's time signature, or under BPM per pattern (issue 93) the pattern in hand's own (its number on every
// track). A pattern of whole bars that changes signature keeps its bar count.
void Context::set_signature(unsigned index) {
    index %= time_signature_count;
    const unsigned n = track().pattern % pattern_count;
    if (index == project.signature_index(n)) return;
    std::array<unsigned, pattern_count> before {};
    for (unsigned p = 0; p < pattern_count; ++p) before[p] = project.bar_ticks(p);
    if (project.seq_tempo) {
        project.pattern_signature[n] = uint8_t(index + 1);
        send({Type::PatternSignature, 0, 0, uint16_t(n), int16_t(index + 1)});
    } else {
        project.signature = uint8_t(index);
        send({Type::Signature, 0, 0, uint16_t(project.beat_ticks()), int16_t(project.bar_ticks())});
    }
    for (unsigned p = 0; p < pattern_count; ++p) {
        const unsigned after = project.bar_ticks(p);
        if (after == before[p]) continue;
        for (unsigned t = 0; t < track_count; ++t) {
            auto& pattern = patterns.at[t][p];
            if (pattern.length % before[p]) continue;
            pattern.length = std::min<uint32_t>(pattern.length / before[p] * after, project.max_length(p));
            sync_pattern(t, p);
        }
    }
    auto sig = project.time_signature(n);
    const std::string fraction = std::to_string(sig.beats) + "/" + std::to_string(sig.unit);
    notice(ui::Icon::Metro, project.seq_tempo ? pattern_name(n) + " \xc2\xb7 " + fraction : fraction,
           (project.seq_tempo ? pattern_name(n) + " time signature " : std::string("Time signature ")) + fraction);
}

// A tempo change is one undo step: the wheel's and K1's turns join it until a press or two seconds still.
static void touch_tempo(Context& c) {
    auto& g = c.gesture;
    if (g.edit && g.scope.kind == UndoScope::Kind::Tempo && c.now - g.last < gesture_quiet_ms) { g.last = c.now; return; }
    c.touch_scope({UndoScope::Kind::Tempo, uint8_t(c.ui.track % track_count), 0}, uint32_t(UndoScope::Kind::Tempo) << 24);
}

void Context::set_seq_tempo(bool on) {
    touch_tempo(*this);
    project.seq_tempo = on;
    send({Type::SeqTempo, 0, 0, ui.lead_pattern, int16_t(on)});
    notice(ui::Icon::Metro, on ? "BPM per clip" : "BPM global", on ? "BPM per clip" : "BPM global");
}

// The wheel on Patterns: the playhead by a beat, or with Shift by Q. Stopped,
// it sets where Shift + Play carries on from. ui.locate is a place in the
// selected track's pattern as written; the transport's tick is that place as
// the track plays it, at its speed.
void Context::locate(int way) {
    const auto& p = pattern();
    unsigned step = ui.shift ? (stock_sequencer() ? 10u : p.q()) : project.beat_ticks(track().pattern); // the stock app's Shift: 10 ticks
    uint32_t from = host.playing() ? uint32_t(written_ticks(host.ticks(), track().speed)) : ui.locate;
    int64_t at = int64_t(from / step * step) + int64_t(way) * step;
    ui.locate = uint32_t(std::max<int64_t>(at, 0)) % std::max<uint32_t>(p.length, 1);
    if (host.playing() && !host.song_playing()) { Command c {Type::Locate}; c.position = uint32_t(played_ticks(ui.locate, track().speed)); send(c); }
}

void Context::send_pad(unsigned t, unsigned n) {
    Command c {Type::Pad, uint8_t(t), 0, uint16_t(n % sampler_pads)};
    c.pad = project.tracks[t % track_count].pads[n % sampler_pads];
    send(c);
}

int Context::sample_slot(const std::string& path, const std::string& name) {
    int free = -1;
    for (unsigned n = 0; n < sample_slots; ++n) {
        if (project.samples[n].used() && path == project.samples[n].path) { // already in the project
            // Its last read failed (the file was missing then, or the card was lent): read it again, it may be there now.
            if (library && library->slot_load(n).settled) {
                const auto loaded = library->slot(n);
                if (!loaded.ready && !loaded.error.empty() && loaded.path == path && !library->load(n, path)) slots_waiting.push_back(uint16_t(n));
            }
            return int(n);
        }
        if (free < 0 && !project.samples[n].used()) free = int(n);
    }
    if (free < 0 || !library || path.size() >= sizeof(SampleRef::path)) return -1; // a path cut short opens nothing
    auto& ref = project.samples.edit(size_t(free));
    project.chops.edit(size_t(free)) = read_mpc_slices(path); // the file's own slices (an MPC's), not the slot's last file's
    std::strncpy(ref.path, path.c_str(), sizeof(ref.path) - 1);
    std::strncpy(ref.name, name.c_str(), sizeof(ref.name) - 1);
    ref.frames = 0; // known once loaded
    if (!library->load(unsigned(free), path)) slots_waiting.push_back(uint16_t(free)); // a kit of many: the rest as the queue drains
    return free;
}

void Context::relink_samples(const std::vector<RelinkedSample>& found, unsigned asked) {
    unsigned slots = 0;
    for (const auto& r : found)
        for (unsigned n = 0; n < sample_slots; ++n) {
            if (!project.samples[n].used() || r.from != project.samples[n].path || r.to.size() >= sizeof(SampleRef::path)) continue;
            std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "%s", r.to.c_str());
            if (library && !library->load(n, r.to)) slots_waiting.push_back(uint16_t(n));
            ++slots;
        }
    if (slots) dirty = true;
    const unsigned left = asked > found.size() ? asked - unsigned(found.size()) : 0;
    if (!found.empty() && left) notice(ui::Icon::Check, std::to_string(found.size()) + "/" + std::to_string(asked) + " found"); // "3/4 found": the rest not
    else if (!found.empty()) notice(ui::Icon::Check, std::to_string(found.size()) + (found.size() == 1 ? " sample found" : " samples found"));
    else if (asked) notice(ui::Icon::Warn, std::to_string(asked) + " not found");
}

// Chop's slices of the region it holds, by its type. Manual starts as one
// slice, the whole region, armed: pad 1 plays it and the pads tapped
// meanwhile cut it (chop_tap()).
// What Chop's type and amount cut of the region now, without the hand's cuts.
Slices Context::type_chop(bool* capped) const {
    if (!library || ui.chop_sample >= sample_slots) return {};
    auto loaded = library->slot(ui.chop_sample);
    int amount = ui.chop_amount[size_t(ui.chop_mode) % ui.chop_amount.size()];
    if (ui.chop_mode == ChopMode::Beats) amount = int(division_sixteenths(unsigned(std::max(amount, 0)), project.bar_ticks() / sixteenth_ticks)); // in 16ths
    if (ui.chop_mode == ChopMode::Auto) { // engine/auto_chop.h: by what the sample is (with CLEAN, its DRUMS stem)
        const auto read = chop_cut_slot() == ui.chop_sample ? loaded : library->slot(chop_cut_slot());
        return auto_chop(read.autos, auto_slice_count(amount), ui.chop_from, ui.chop_to, loaded.frames, read.hits, read.hit_count, read.beats, capped);
    }
    if (ui.chop_mode == ChopMode::Regions && stock_sample_mode()) // the stock app's even steps, not moved onto a crossing
        return stock_regions(ui.chop_from, ui.chop_to, loaded.frames, unsigned(std::max(amount, 1)));
    return chop(ui.chop_mode, amount, ui.chop_from, ui.chop_to, loaded.frames, loaded.hits, loaded.hit_count, project.tempo, &loaded.beats, capped);
}

void Context::rechop() {
    end_take(); ui.chop_more = false; ui.chop_take_from = 0; // a take in progress is kept as it was; no red left over
    if (!library || ui.chop_sample >= sample_slots) { ui.slices = {}; return; }
    const Slices was = ui.slices; // its reversed slices stay where they start
    bool capped = false, full = false;
    const uint32_t frames = chop_frames(project, ui);
    uint32_t clear = 0; // Auto keeps an eighth note (or 150 ms) clear of a hand cut: no sliver beside one
    if (ui.chop_mode == ChopMode::Auto) { const auto read = library->slot(chop_cut_slot()); clear = auto_keep_clear(read.autos, read.beats); }
    ui.slices = with_hand(type_chop(&capped), ui.chop_hand, frames, &full, clear); // the cuts made by hand stay
    if (capped || full) notice(ui::Icon::Scissors, "128 max"); // slices: the last runs to the end
    snap_slices();
    ui.slices.keep_reverse(was, hand_reach);
    ui.chop_slice = uint8_t(std::min<unsigned>(ui.chop_slice, ui.slices.count ? ui.slices.count - 1 : 0));
    ui.chop_take_at = 0;
}

void Context::follow_tempos() {
    auto& t = track();
    for (unsigned n = 0; n < sampler_pads; ++n) {
        auto& pad = t.pads[n];
        uint32_t frames = pad.used() ? project.samples[pad.sample % sample_slots].frames : 0;
        if (!frames) continue;
        uint32_t end = pad.end ? pad.end : frames, length = end > pad.start ? end - pad.start : 0;
        if (length < 4410) continue; // a hit, not a loop: it keeps its speed
        // The sample's found tempo, in the octave nearest the project's and exact at whole bars of the region; else
        // the number of bars that puts it nearest the project's tempo (shell/follow_tempo.h).
        const auto beats = library ? library->slot(pad.sample % sample_slots).beats : BeatGrid {};
        // No steady beat found: a hit that rings on (a tom, a cymbal), not a loop. Under Follow it keeps its speed, as
        // a short hit does (issue 43: Follow stretched a kit's drums to the tempo); Seq Warp, asked on the pad, still
        // takes the length's nearest tempo, as does a pad with # Beats.
        if (!beats.found() && pad.warp != warp_seq && !pad.beats) {
            if (pad.own_tempo) { pad.own_tempo = 0; send_pad(ui.track, n); }
            continue;
        }
        pad.own_tempo = follow_tempo(length, beats.found() ? beats.tempo : 0, project.tempo);
        send_pad(ui.track, n);
    }
}

bool Context::host_recording() const { return host.recorder().state() != TakeRecorder::State::Idle; }

unsigned Context::chop_to_pads(SlicePlay play, bool with_pattern, unsigned bank, bool tapped) {
    auto& t = track();
    uint32_t frames = ui.chop_sample < sample_slots ? project.samples[ui.chop_sample].frames : 0;
    if (!frames || (play == SlicePlay::Kit && !library)) return 0;
    // From pad 1 of `bank` (TO PADS' sheet, PAD BANK), the filled pads skipped, up to H16; none free there: nothing
    // changes, Chop stays and says so.
    const unsigned first = slices_first_pad(t.pads, bank);
    if (first >= sampler_pads) {
        char label[4]; pad_label((bank % sampler_banks) * (sampler_pads / sampler_banks), label);
        notice(ui::Icon::Pads, std::string("Full from ") + label); // no empty pad from there to the last, as PAD BANK says it
        return 0;
    }
    // The pad chopped (the last pad, a region of the sample inside the chop's or the region itself; else the first
    // holding the region): each slice takes its values.
    auto chopped = [&](const PadSound& p) { return p.sample == ui.chop_sample && p.start == ui.chop_from && p.end == ui.chop_to; };
    PadSound parent;
    parent.sample = ui.chop_sample;
    const auto& last = t.pads[t.last_pad % sampler_pads];
    if (last.used() && last.sample == ui.chop_sample) parent = last;
    else for (const auto& p : t.pads) if (chopped(p)) { parent = p; break; }
    const uint8_t group = slice_group(parent, t.pads); // MONO and THRU: one at a time; KIT: the hats
    std::array<int, max_slices> keys; // each slice's note, for the pattern
    keys.fill(-1);
    // A Seq Record take ends first, as Undo ends it: kept open, it would go into the history after this step, with the
    // slices' pattern in it, and Undo would take the pattern back and leave the pads.
    if (ui.recording) set_recording(false);
    end_take(); // and a Chop take
    Edit edit = begin_edit("Slices to pads", ui.track, -1, false); // one undo: the pads, the pattern and which plays
    auto lay = [&](unsigned pad, const PadSound& one) {
        edit.pads_before.emplace_back(uint8_t(pad), pad_state(t, pad));
        t.pads[pad] = one;
        send_pad(ui.track, pad);
        edit.pads_after.emplace_back(uint8_t(pad), pad_state(t, pad));
    };
    unsigned pad = first, laid = 0;
    char label[4]; // the first pad laid
    pad_label(first, label);
    // TO PADS' notice (not tapped), its most useful fact: the pattern written ("B5 · 12 notes"), or none empty; else
    // the pads a kit took ("B01 · 12 sounds"), or MONO's and THRU's mute group.
    ui::Icon glyph = ui::Icon::Pads;
    std::string said;
    if (play == SlicePlay::Kit) { // one pad a sound, kicks first; the hats in one mute group
        const unsigned from = chop_cut_slot(); // with CLEAN on: the sounds and the pads from the DRUMS stem
        const auto loaded = library->slot(from);
        std::array<int, max_slices> sound_of; // each slice's sound, so the pattern plays its pad
        const auto sounds = kit_sounds(ui.slices, frames, loaded.hits, loaded.hit_count, loaded.autos, &sound_of);
        std::vector<int> note(sounds.size(), -1);
        for (size_t k = 0; k < sounds.size(); ++k) {
            while (pad < sampler_pads && t.pads[pad].used()) ++pad;
            if (pad >= sampler_pads) break;
            const auto& sound = sounds[k];
            PadSound one = slice_pad(parent, ui.slices, sound.slice, frames, SlicePlay::Poly, group);
            one.sample = uint16_t(from);
            if (sound.kind == KitKind::Hat || sound.kind == KitKind::OpenHat) one.group = group;
            lay(pad, one);
            note[k] = int(sampler_first_note + pad);
            ++laid;
        }
        for (unsigned n = 0; n < ui.slices.count && n < max_slices; ++n)
            if (sound_of[n] >= 0) keys[n] = note[size_t(sound_of[n])];
        if (laid) said = std::string(label) + " \xc2\xb7 " + std::to_string(laid) + (laid == 1 ? " sound" : " sounds");
    } else {
        for (unsigned n = 0; n < ui.slices.count && n < max_slices; ++n) {
            while (pad < sampler_pads && t.pads[pad].used()) ++pad; // from the first free pad on, the filled skipped
            if (pad >= sampler_pads) break;
            lay(pad, slice_pad(parent, ui.slices, n, frames, play, group));
            keys[n] = int(sampler_first_note + pad);
            ++laid;
        }
        if (play != SlicePlay::Poly && laid) said = "Mute group " + std::to_string(group);
    }
    // The pattern (Live's Slice to New MIDI Track): into the track's pattern when it holds nothing, else the first that
    // holds nothing, which then plays; none free, none written. The pattern's own settings (Q, feel, what follows) stay.
    int written = -1; // the pattern the notes went into
    if (with_pattern && laid) {
        auto& slots = patterns.at[ui.track % track_count];
        auto blank = [&](unsigned p) { const auto& x = slots[p]; return x.empty() && x.motion.empty() && x.punches.empty() && x.euclids.empty(); };
        unsigned target = t.pattern % pattern_count;
        if (!blank(target)) for (target = 0; target < pattern_count && !blank(target); ++target) {}
        if (target < pattern_count) {
            const uint32_t region = ui.slices.end(ui.slices.count - 1, frames) - ui.slices.start[0];
            const double per_frame = slice_ticks_per_frame(parent, t.params[sampler::Follow] != 0, region, project.tempo_of(target));
            const Pattern made = slice_pattern(ui.slices, frames, keys, per_frame, project.bar_ticks(target), project.max_length(target));
            edit.pattern = int16_t(target);
            written = int(target);
            edit.pattern_before = std::make_unique<Pattern>(slots[target]);
            slots[target].length = made.length;
            slots[target].events = made.events;
            slots[target].free = false;
            edit.pattern_after = std::make_unique<Pattern>(slots[target]);
            sync_pattern(ui.track, target);
            if (target != t.pattern % pattern_count) { edit.pattern_was = int16_t(t.pattern % pattern_count); pick(ui.track, target, LaunchAt::NextBar); }
            glyph = ui::Icon::Pattern;
            said = pattern_name(target) + " \xc2\xb7 " + std::to_string(made.events.size()) + (made.events.size() == 1 ? " note" : " notes");
        } else { glyph = ui::Icon::Ban; said = "No empty clip"; }
    }
    if (laid) edits.push(std::move(edit));
    if (tapped && laid) { // where it was laid, how many, and the way picked last, "B01 · 12 POLY", or the pattern written, "B01 · 12 · A2" (N9-A)
        const std::string how = written >= 0 ? " \xc2\xb7 " + pattern_name(unsigned(written)) : std::string(" ") + slice_play_name(play);
        undo_notice(ui::Icon::Pads, std::string(label) + " \xc2\xb7 " + std::to_string(laid) + how, UiState::NoticeUndo::Changed);
        return laid;
    }
    if (!said.empty()) notice(glyph, said);
    return laid;
}

// A track chain changed shape: motion on its effects named slots that now
// hold something else, so it goes.
void Context::clear_fx_motion(unsigned n) {
    if (n >= track_count) return;
    for (unsigned p = 0; p < pattern_count; ++p) {
        auto& motion = patterns.at[n][p].motion;
        auto before = motion.size();
        motion.erase(std::remove_if(motion.begin(), motion.end(), [](const MotionPoint& m) { // pad lanes stay
            return m.param >= motion_fx_base && m.param < motion_pad_base; }), motion.end());
        if (motion.size() != before) sync_pattern(n, p);
    }
}

void Context::set_effect(unsigned n, unsigned slot, EffectKind kind) {
    auto& chain = project.chain(n);
    if (slot >= chain.size) return;
    clear_fx_motion(n);
    auto& s = chain.slots[slot];
    if (kind == EffectKind::None) { // remove: the rest close up
        for (unsigned k = slot + 1; k < chain.size; ++k) chain.slots[k - 1] = chain.slots[k];
        chain.slots[chain.size - 1] = EffectSlot {};
        sync_chain(n);
        return;
    }
    s.kind = uint8_t(kind); s.bypass = false; s.key = 0;
    const auto& info = effect_info(kind);
    for (unsigned q = 0; q < effect_params; ++q) s.params[q] = info.params[q].label ? info.params[q].initial : 0;
    send_fx(Type::FxKind, n, slot, 0, int16_t(kind)); // the host takes the same initial values
    send_fx(Type::FxBypass, n, slot, 0, 0);
}

void Context::set_effect_param(unsigned n, unsigned slot, unsigned param, int value) {
    auto& chain = project.chain(n);
    if (slot >= chain.size || param >= effect_params) return;
    chain.slots[slot].params[param] = int16_t(value);
    send_fx(Type::FxParam, n, slot, param, int16_t(value));
}

void Context::set_effect_key(unsigned n, unsigned slot, unsigned key) {
    auto& chain = project.chain(n);
    if (n >= mix_chain_count || slot >= chain.size || !fx_keyable(chain.slots[slot].kind)) return;
    if (key >= fx_keys || (fx_key_is_track(key) && n < track_count && key - 1 == n)) key = 0; // a track keyed by itself hears itself
    chain.slots[slot].key = uint8_t(key);
    send({Type::FxKey, uint8_t(n), 0, uint16_t(slot), int16_t(key)});
}

void Context::toggle_bypass(unsigned n, unsigned slot) {
    auto& s = project.chain(n).slots[slot % max_slots];
    if (slot >= project.chain(n).size) return;
    s.bypass = !s.bypass;
    send_fx(Type::FxBypass, n, slot, 0, int16_t(s.bypass));
}

void Context::move_effect(unsigned n, unsigned slot, int way) {
    auto& chain = project.chain(n);
    int to = int(slot) + way;
    if (to < 0 || unsigned(to) >= chain.count() || slot >= chain.count()) return;
    clear_fx_motion(n);
    std::swap(chain.slots[slot], chain.slots[size_t(to)]);
    sync_chain(n);
}

// Copy (Shift + Erase on a chain page): slot `slot` again right after it, the rest one along; a full chain keeps as it is.
void Context::copy_effect(unsigned n, unsigned slot) {
    auto& chain = project.chain(n);
    unsigned count = chain.count();
    if (slot >= count || count >= chain.size) return;
    clear_fx_motion(n);
    for (unsigned k = count; k > slot + 1; --k) chain.slots[k] = chain.slots[k - 1];
    chain.slots[slot + 1] = chain.slots[slot];
    sync_chain(n);
}

void Context::sync_chain(unsigned n) {
    const auto& chain = project.chain(n);
    for (unsigned k = 0; k < chain.size; ++k) {
        const auto& s = chain.slots[k];
        send_fx(Type::FxKind, n, k, 0, int16_t(s.kind));
        for (unsigned q = 0; q < effect_params; ++q) send_fx(Type::FxParam, n, k, q, s.params[q]);
        send_fx(Type::FxBypass, n, k, 0, int16_t(s.bypass));
        if (n < mix_chain_count) send({Type::FxKey, uint8_t(n), 0, uint16_t(k), int16_t(s.key)}); // roadmap P4
    }
}

// A chain's command: a track, bus or master chain by number; a pad's chain
// as PadFx*, with the track, the pad and the slot and parameter together.
void Context::send_fx(Command::Type type, unsigned n, unsigned slot, unsigned param, int16_t value) {
    if (n < pad_chain_base) { send({type, uint8_t(n), uint8_t(param), uint16_t(slot), value}); return; }
    n -= pad_chain_base;
    Type pad = type == Type::FxKind ? Type::PadFxKind : type == Type::FxParam ? Type::PadFxParam : Type::PadFxBypass;
    send({pad, uint8_t(n / sampler_pads), uint8_t(n % sampler_pads), uint16_t(slot | param << 8), value});
}

void Context::set_return(unsigned bus, int level) {
    project.buses[bus % bus_count].level = uint8_t(std::clamp(level, 0, 100));
    send({Type::Return, 0, 0, uint16_t(bus % bus_count), int16_t(level)});
}

void Context::sync_song() { send_song(project.song); }

void Context::send_song(const Song& song) {
    for (unsigned n = 0; n < song.count; ++n) {
        Command c {Type::SongClip, 0, 0, uint16_t(n)};
        c.clip = song.clips[n];
        send(c);
    }
    send({Type::SongCount, 0, 0, 0, int16_t(song.count)});
    send({Type::SongLoop, 0, 0, song.loop_start, int16_t(song.loop_end)});
    for (unsigned n = 0; n < song.tempo.count; ++n) { // roadmap P5: its tempo lane
        const auto& p = song.tempo.points[n];
        Command c {Type::SongTempo, 0, uint8_t(p.ramp), uint16_t(n), int16_t(p.tempo)};
        c.position = p.bar;
        send(c);
    }
    send({Type::SongTempoCount, 0, 0, 0, int16_t(song.tempo.count)});
}

// On the Song page Play plays the arrangement from the cursor; elsewhere the
// patterns (open question 4: Song's controls).
void Context::set_arp(unsigned track, bool on) {
    uint8_t n = uint8_t(track % track_count);
    auto& t = project.tracks[n];
    t.arp = on;
    // Notes the pads hold on that track stop; the arp starts with what is pressed next.
    for (unsigned p = 0; p < pad_keys.size(); ++p)
        if (pad_track[p] == n) for (auto& k : pad_keys[p]) if (k >= 0) { note(n, k, 0); k = -1; }
    if (on) {
        send({Type::Arp, n, 0, 1, t.arp_mode}); send({Type::Arp, n, 0, 2, t.arp_rate});
        send({Type::Arp, n, 0, 3, int16_t(t.engine == EngineKind::Sampler ? 1 : t.arp_octaves)}); // a kit repeats its pad
        send({Type::Arp, n, 0, 4, t.arp_gate});
    }
    send({Type::Arp, n, 0, 0, int16_t(on)});
}

void Context::set_repeat(unsigned track, bool on) {
    uint8_t n = uint8_t(track % track_count);
    auto& t = project.tracks[n];
    t.repeat = on;
    // Notes the pads hold on that track stop; Note Repeat starts with what is pressed next.
    for (unsigned p = 0; p < pad_keys.size(); ++p)
        if (pad_track[p] == n) for (auto& k : pad_keys[p]) if (k >= 0) { note(n, k, 0); k = -1; }
    if (on) {
        send({Type::Repeat, n, 0, 2, t.repeat_rate});
        send({Type::Repeat, n, 0, 5, int16_t(ui.settings.repeats_by_pressure())}); // Settings > PADS: Repeat velocity
        if (stock_sequencer()) stock_seq_send(*this);
    }
    send({Type::Repeat, n, 0, 0, int16_t(on)});
}

void Context::set_click(unsigned mode) {
    ui.settings.click = uint8_t(mode % 3);
    send_click();
    if (store) store->save_settings(ui.settings.text());
}

// The audio thread only hears on or off: Rec is on while Seq Record is.
// Note Repeat's velocity on every track: the pad's strike, or its pressure (Settings > PADS: Repeat velocity).
void Context::send_repeat_velocity() {
    for (unsigned t = 0; t < track_count; ++t) send({Type::Repeat, uint8_t(t), 0, 5, int16_t(ui.settings.repeats_by_pressure())});
}

void Context::send_mute_kind() { send({Type::MuteMode, 0, 0, 0, int16_t(ui.settings.note_mutes)}); }
void Context::send_slice_fade() { send({Type::SliceFade, 0, 0, 0, int16_t(ui.settings.slice_fade_ms())}); }

void Context::send_click(bool hear) {
    const auto& set = ui.settings;
    bool on = set.click == 1 || (set.click == 2 && (ui.recording || loop_click)); // a loop recording counts (docs/LOOPER.md)
    send({Type::Click, set.click_sound, uint8_t(hear), set.click_level, int16_t(on)});
}

// Play with Seq Record armed: the take begins. Not on a frozen track, selected or frozen since it was armed: it plays, and
// "Unfreeze track N?" says why nothing is recorded.
void Context::start_armed() {
    if (!ui.rec_armed) return;
    ui.rec_armed = false;
    if (!frozen_edit(ui.track)) set_recording(true);
}

// Play: from the start (on Song, the arrangement from the cursor). Seq Record
// armed, the take begins, after a bar's count when Count-In is on.
void Context::play(bool external) {
    if (host.playing()) return;
    if (ui.jam_sheet && ui.page == PageId::Song && !external) { audition_jam(); return; } // JAMS: the picked jam
    if (stock_song() && ui.page == PageId::Song && !external && project.stock_song.count) { // the stock app's: from the first step
        played_song = true; song_started = 0; ui.span_count = 0;
        stock_song_play(*this, false, false);
        return;
    }
    played_song = ui.page == PageId::Song && !stock_song();
    if (played_song) song_started = ui.song_cursor;
    ui.span_count = 0; // the punches heard (pad-fx C) counted from this Play
    start_armed();
    // A loop armed while stopped counts in as a recording does (docs/LOOPER.md).
    bool count = (ui.recording || host.looper().armed()) && ui.settings.count_in && !external;
    if (played_song) send({Type::Play, uint8_t(count), 0, ui.song_cursor, 1});
    else send({Type::Play, uint8_t(count)});
    if (external) send({Type::ExtSync, 0, 0, 3}); // the ticks wait for the clock's pulses
}

// Play held while playing: Fill, until it is let go (trig conditions FILL and NOT FILL, model/trig.h).
void Context::fill(bool on) {
    if (on == ui.fill) return;
    ui.fill = on;
    send({Type::Fill, 0, 0, 0, int16_t(on)});
    if (on) notice(ui::Icon::Play, "Fill");
}

// Shift + Play: on from where it stopped (or where the wheel moved it on Patterns).
void Context::play_continue(bool external) {
    if (host.playing()) return;
    if (stock_song() && ui.page == PageId::Song && !external && project.stock_song.count) { // the stock app's: from the step in hand
        played_song = true; ui.span_count = 0;
        stock_song_play(*this, true, false);
        song_started = host.song_bar();
        return;
    }
    if (played_song) { // from the bar it stopped in; a song that played to its end from its first bar
        song_started = host.song_bar();
        if (song_started >= std::max(project.song.length(), 1u)) song_started = 0;
    }
    ui.span_count = 0; // the punches heard (pad-fx C) counted from this Play
    start_armed();
    bool count = (ui.recording || host.looper().armed()) && ui.settings.count_in && !external;
    if (played_song) send({Type::Play, uint8_t(count), 0, uint16_t(song_started), 1});
    else { Command c {Type::Play, uint8_t(count)}; c.position = uint32_t(played_ticks(ui.locate, track().speed)); send(c); } // as the track plays it
    if (external) send({Type::ExtSync, 0, 0, 3});
}

// Shift + Loop: the last pad plays backwards, or forwards again. On Chop, the slice in hand alone.
void Context::toggle_reverse() {
    if (ui.page == PageId::Chop && ui.slices.count) { reverse_slice(); return; }
    auto& t = track();
    if (t.engine != EngineKind::Sampler || !pad().used()) { notice(ui::Icon::Ban, "No sample"); return; }
    pad().reverse = !pad().reverse;
    send_pad(ui.track, t.last_pad);
    dirty = true;
    notice(ui::Icon::Reverse, pad().reverse ? "Reverse on" : "Reverse off", pad().reverse ? "Reverse on" : "Reverse off");
}

void Context::double_length() {
    if (pattern().length * 2 > project.max_length(track().pattern)) { notice(ui::Icon::Pattern, std::to_string(max_bars) + " bars max"); return; }
    edit_pattern(ui.track, track().pattern, "Double Seq", [&] { double_notes(); });
    notice(ui::Icon::Pattern, "Double Seq");
}

void Context::double_notes() {
    auto& p = pattern();
    bool copy = ui.settings.double_copies;
    if (!double_pattern(p, project.max_length(track().pattern), copy)) return; // its motion too (Settings' Empty: the new half bare)
    stop_growing(ui.track, track().pattern);
    p.free = false; // a length set by hand
    sync_pattern(ui.track, track().pattern);
}

void Context::half_length() {
    auto& p = pattern();
    uint32_t half = std::max<uint32_t>(p.length / 2, 1);
    if (half == p.length) return;
    edit_pattern(ui.track, track().pattern, "Half Seq", [&] {
        stop_growing(ui.track, track().pattern);
        p.free = false; // a length set by hand
        half_pattern(p); // its motion past the half goes with the notes
        sync_pattern(ui.track, track().pattern);
    });
    notice(ui::Icon::Pattern, "Half Seq");
}

void Context::half_speed(bool resize) {
    if (resize && pattern().length * 2 > project.max_length(track().pattern)) { notice(ui::Icon::Pattern, std::to_string(max_bars) + " bars max"); return; }
    edit_pattern(ui.track, track().pattern, "Half Speed", [&] { scale_notes(true, resize); });
    notice(ui::Icon::Pattern, "Half Speed");
}

void Context::double_speed(bool resize) {
    edit_pattern(ui.track, track().pattern, "Double Speed", [&] { scale_notes(false, resize); });
    notice(ui::Icon::Pattern, "Double Speed");
}

// Every note (and its motion) twice as far from the start and twice as long,
// or half; the pattern keeps its length, and what falls past its end goes.
// `resize`: the length twice (first, so nothing falls past it) or half (after).
void Context::scale_notes(bool slower, bool resize) {
    auto& p = pattern();
    if (resize) {
        stop_growing(ui.track, track().pattern);
        p.free = false; // a length set by hand
        if (slower) { p.cut(p.length); p.length *= 2; } // nothing hidden past the end comes back
    }
    scale_pattern(p, slower); // its motion with the notes
    if (resize && !slower) half_pattern(p);
    sync_pattern(ui.track, track().pattern);
}

// Time Correct's Do It: the chosen notes onto the nearest step of Q, every
// second step of a straight Q late by the swing, then moved by the shift.
void Context::time_correct() {
    const auto& t = track();
    edit_pattern(ui.track, t.pattern, "Time Correct", [&] {
        time_correct_all(pattern(), ui.tc_all ? nullptr : &ui.tc_keys, ui.tc_swing, ui.tc_shift);
        sync_pattern(ui.track, t.pattern);
    });
    notice(ui::Icon::Time, "Time Correct");
}

// Seq Record on: the take begins, with what it may change as it is now.
// Off: the clips being written end, and the take goes into the history.
void Context::set_recording(bool on) {
    if (on == ui.recording) return;
    if (ui.motion_draw) release_pots(ui); // drawing on Motion: the cards show the points' values with Seq Record off only
    if (track().is_audio() || (!on && audio_take_track >= 0)) { // freeze plan F3: an audio track's take (shell/audio_jobs.cpp)
        ui.rec_armed = false;
        if (on) {
            // With the song playing, a clip of its own from the bar it starts on (Play: where the song starts; playing:
            // the next bar). Else one pass of the pattern in hand, or an empty Free one growing (D13-B).
            const bool song = host.playing() ? host.song_playing() : played_song;
            const unsigned bar = !host.playing() || host.count_in() ? song_started : host.song_bar() + 1;
            const unsigned t = ui.track % track_count, p = track().pattern % pattern_count;
            std::unique_ptr<Edit> free_edit;
            if (!song && patterns.at[t][p].is_free()) free_edit = std::make_unique<Edit>(begin_edit("Record audio", t, int(p), false));
            if (!(song ? record_song_audio(t, bar) : record_audio(t))) return;
            if (free_edit) {
                audio_free_edit = std::move(free_edit);
                start_free(t, p, false, true);
            }
        } else {
            end_song_take(); // first: the bar the take is on, before it ends
            if (!close_audio_free()) end_audio(true); // a Free take ends where its pattern now comes round
            if (take_edit) commit_edit(std::move(*take_edit)); // the tracks muted meanwhile (issue 179)
            take_edit.reset();
        }
        ui.recording = on;
        if (ui.settings.click == 2) send_click();
        return;
    }
    ui.recording = on;
    send({Type::SongRecord, 0, 0, 0, int16_t(on)});
    if (ui.settings.click == 2) send_click(); // the Rec metronome follows Seq Record
    if (on) {
        ui.rec_armed = false;
        take_track = ui.track; take_pattern = track().pattern;
        take_edit = std::make_unique<Edit>(begin_edit("Take", ui.track, track().pattern, true));
        start_free(ui.track, track().pattern, host.playing() ? host.song_playing() : played_song); // part of the take
        return;
    }
    for (auto& h : held_notes) h.key = -1; // notes held on keep the length they were written with
    end_free(); // a Free pattern's length, in the take
    song_tick(); // finishes the clips and the punch being written
    if (take_edit) commit_edit(std::move(*take_edit));
    take_edit.reset();
}

// Seq Record, as on the MPC: stopped it arms (Play starts the take); playing
// it records at once; recording, it stops recording and playback goes on.
void Context::seq_record() {
    if (ui.recording) { set_recording(false); return; }
    if (ui.rec_armed && frozen(ui.track)) { ui.rec_armed = false; return; } // armed on another track: let go
    if (frozen_edit(ui.track)) return; // freeze plan F2c: "Unfreeze track N?" first
    const bool song_audio = track().is_audio() && (host.playing() ? host.song_playing() : ui.page == PageId::Song); // a clip of its own
    if (track().used() && track().off && !host.song_playing() && !song_audio) { // off in its sequence: a new take in its first empty pattern, kept
        int empty = -1;
        for (unsigned n = 0; n < pattern_count && empty < 0; ++n) if (patterns.at[ui.track % track_count][n].empty()) empty = int(n);
        if (empty < 0) { notice(ui::Icon::Ban, "No empty clip"); return; }
        pick(ui.track, unsigned(empty), LaunchAt::NextBar);
        notice(ui::Icon::Rec, "New take " + pattern_name(unsigned(empty))); // as SEQ + SEQ RECORD says it (shell/seq_layer.cpp)
    }
    if (host.playing()) { set_recording(true); return; }
    ui.rec_armed = !ui.rec_armed;
}

// Stop ends playback and recording together; Shift + Play carries on from here.
void Context::stop() {
    if (stock_song() && host.playing() && host.song_playing()) ui.song_stopped = true; // the Song page keeps the step it stopped in
    if (!host.playing()) send({Type::AllNotesOff, 255});
    else if (!host.song_playing()) ui.locate = uint32_t(std::max(host.position_of(ui.track), 0));
    ui.rec_armed = false;
    if (ui.recording) set_recording(false);
    send({Type::Stop});
}

// The tempo in play: the global one, or with BPM per pattern the lead pattern's own.
void Context::set_tempo(int tenths) {
    if (ui.tempo_locked) { notice(ui::Icon::Lock, "MIDI sync"); return; } // MIDI clock in plays its own (Sync In)
    tenths = std::clamp(tenths, 300, 3000);
    touch_tempo(*this);
    if (project.seq_tempo) {
        project.pattern_tempo[ui.lead_pattern % pattern_count] = uint16_t(tenths);
        send({Type::PatternTempo, 0, 0, ui.lead_pattern, int16_t(tenths)});
        return;
    }
    project.tempo = uint16_t(tenths);
    send({Type::Tempo, 0, 0, 0, int16_t(project.tempo)});
}

void Context::tap_tempo() {
    if (tap_count && now - taps[(tap_count - 1) % taps.size()] > 2000) tap_count = 0; // a pause starts over
    taps[tap_count % taps.size()] = now;
    ++tap_count;
    if (tap_count < 2) return;
    unsigned n = std::min<unsigned>(tap_count, unsigned(taps.size()));
    uint32_t first = taps[(tap_count - n) % taps.size()], last = taps[(tap_count - 1) % taps.size()];
    if (last > first) set_tempo(int(600000.0 * (n - 1) / double(last - first) + 0.5));
}

} // namespace melodee
