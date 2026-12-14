// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/context.h"
#include "melodee/engine/engine_host.h"
#include "melodee/engine/print_player.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_sleep.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/sample_library.h"
#include <filesystem>

// Freeze plan F2a: prints asked for (for now by `melodee-print`, before any page has them) and their records kept.
namespace melodee {

void Context::print(const PrintAsk& ask) {
    if (ask.mode == PrintAsk::Freeze) { freeze(ask); return; } // freeze plan F2b, `melodee-freeze` and `melodee-unfreeze`
    if (ask.mode == PrintAsk::Unfreeze) { unfreeze(ask.track); return; }
    if (ask.mode == PrintAsk::AutoSample) {
        if (ask.check) { if (!autosample_check(ask.track, ask.sampling)) notice(ui::Icon::Ban, "Print busy"); }
        else autosample(ask.track, ask.sampling, ask.probe_first);
        return;
    }
    if (!printer) return;
    if (project_path.empty()) { printer->note("save the project first: its prints go beside its file"); return; }
    const unsigned t = ask.track % track_count;
    PrintJob job;
    job.project_path = project_path;
    job.track = t;
    job.tap = ask.tap;
    job.tail = ask.tail;
    const ClipSet printable = clips_to_print(project, patterns, t);
    for (unsigned p = 0; p < pattern_count; ++p)
        if (has_clip(ask.all ? printable : ask.patterns, p)) job.patterns.push_back(uint8_t(p));
    bool none = !ask.all;
    for (auto bits : ask.patterns) none &= bits == 0;
    if (none) job.patterns.push_back(project.tracks[t].pattern); // the one it plays
    if (job.patterns.empty()) { printer->note("track " + std::to_string(t + 1) + " has no clip with notes"); return; }
    job.project = std::make_unique<Project>(project);
    if (ui.chop_sample < sample_slots && ui.slices.count) job.project->chops.edit(ui.chop_sample).slices = ui.slices; // slice hits as Chop has them (issue 24)
    job.bank = std::make_unique<PatternBank>(patterns);
    if (plugins) job.states = plugins->states();
    if (library) job.card_top = library->card();
    job.known = prints;
    if (!printer->start(std::move(job))) printer->note("busy: a print is under way");
}

void Context::freeze(const PrintAsk& ask) {
    if (!printer) return;
    const unsigned t = ask.track % track_count;
    const auto& tr = project.tracks[t];
    if (project_path.empty()) { printer->note("save the project first: its prints go beside its file"); return; }
    if (!tr.used() || tr.engine == EngineKind::Midi) { printer->note("track " + std::to_string(t + 1) + " has no sound to freeze"); return; }
    if (tr.engine == EngineKind::Sampler) // a print holds the kit, not pads sent to submixes
        for (const auto& pad : tr.pads)
            if (pad.used() && pad.out) { printer->note("track " + std::to_string(t + 1) + " has pads sent to submixes: set them to KIT to freeze it"); return; }
    TrackFreeze f;
    f.state = ask.deep ? FreezeState::Deep : FreezeState::Frozen;
    f.tap = ask.deep ? PrintTap::PostFx : ask.tap; // freeze plan F2d: the chain's plug-ins go too, so the print holds them
    f.tail = ask.tail;
    bool none = !ask.all;
    for (auto bits : ask.patterns) none &= bits == 0;
    const ClipSet printable = clips_to_print(project, patterns, t);
    for (unsigned p = 0; p < pattern_count; ++p) // a deep freeze: the whole track, as nothing of it plays live
        if (has_clip(printable, p) && (none || ask.all || ask.deep || has_clip(ask.patterns, p))) f.set(p, true);
    bool any = false;
    for (auto bits : f.patterns) any |= bits != 0;
    if (!any) { printer->note("track " + std::to_string(t + 1) + " has no clip with notes to freeze"); return; }
    const uint32_t bit = 1u << t;
    if (ask.deep && !deep(t)) { deep_hold |= bit; deep_sent[t] = 0; } // its plug-ins stay until the print plays
    thawing &= ~bit;
    prints.freeze[t] = f;
    added_prints[t] = {};
    dirty = true;
    refreeze(t);
}

uint32_t Context::plugins_asleep() const {
    uint32_t out = 0;
    for (unsigned t = 0; t < track_count; ++t)
        if (deep(t) && !((deep_hold >> t) & 1) && !((thawing >> t) & 1)) out |= 1u << t;
    return out;
}

void Context::refreeze(unsigned track) {
    const unsigned t = track % track_count;
    if (!frozen(t)) return;
    ++freeze_serial[t];        // what an earlier ask is still making is dropped
    added_prints[t].adding = {}; // asked for again after, so that what is to play now does not wait for them
    freeze_waiting |= 1u << t; // started from print_tick() once the print engine is free
}

void Context::unfreeze(unsigned track) {
    const unsigned t = track % track_count;
    const uint32_t bit = 1u << t;
    // Freeze plan F2d: a deep freeze thaws first. Its plug-ins load again beside the prints, which play on until
    // every one is open (thaw_tick()); one held still (its print not yet playing) goes live at once.
    if (deep(t) && !(deep_hold & bit)) {
        if (!(thawing & bit)) { thawing |= bit; thaw_since[t] = now ? now : 1; thaw_ready[t] = 0; }
        return;
    }
    go_live(t);
}

void Context::go_live(unsigned track) {
    const unsigned t = track % track_count;
    const uint32_t bit = 1u << t;
    deep_hold &= ~bit;
    thawing &= ~bit;
    deep_sent[t] = 0;
    ++freeze_serial[t];
    freeze_waiting &= ~(1u << t);
    bool was = frozen(t);
    prints.freeze[t] = TrackFreeze {};
    added_prints[t] = {};
    Command c {Command::Type::Freeze, uint8_t(t)}; // none: live again at once
    host.send(c);
    if (was) dirty = true;
}

void Context::print_tick() {
    audio_tick(); // freeze plan F3: audio tracks' regions and takes (shell/audio_jobs.cpp)
    if (!printer) return;
    printer->set_loading(ui.loading);
    autosample_tick();
    flatten_tick(); // a kit pad's flatten made: its file read onto it (shell/flatten_jobs.cpp)
    // Freeze plan F2b: packs the audio thread is done with, freed on the print thread; prints ready to play, sent to
    // switch on the next bar; and the next track waiting for its prints, started once the print engine is free.
    FreezePack* done = nullptr;
    while (host.take_done_freeze(done)) printer->discard(done);
    FreezeReady ready;
    while (printer->take_ready(ready)) {
        const unsigned t = ready.track % track_count;
        const PrintEnd end = print_end(ready.serial == freeze_serial[t] && frozen(t), ready.project_path == project_path, ready.pack != nullptr);
        const bool wanted = end == PrintEnd::Ready || end == PrintEnd::Failed;
        // Freeze plan F2c: the PRINT sheet waiting for this freeze closes once it is sent (or says why not).
        auto& sheet = ui.print_sheet;
        bool sheet_waits = wanted && sheet.printing && sheet.track == t && sheet.serial == ready.serial;
        if (sheet_waits) {
            sheet.printing = false;
            if (ui.page == PageId::Print) back();
        }
        if (end != PrintEnd::Ready) {
            printer->discard(ready.pack);
            print_lost(end, added_prints[t], freeze_waiting, t, ready.added);
            if (end == PrintEnd::Failed && ready.added == ClipSet {}) // new clips: the prints before play on, no notice
                notice(ui::Icon::Warn, "T" + std::to_string(t + 1) + " not frozen"); // ready.error: in the print log
            continue;
        }
        print_peaks[t] = std::move(ready.peaks); // freeze plan F2c: Stage's picture of each print
        Command c {Command::Type::Freeze, uint8_t(t), 0, 0, 1}; // on the next bar while playing
        c.freeze = ready.pack;
        const bool deep_pack = ready.pack->deep;
        if (!host.send(c)) {
            printer->discard(ready.pack);
            print_lost(PrintEnd::NotSent, added_prints[t], freeze_waiting, t, ready.added);
        } else {
            if (prints_landed(prints.freeze[t], added_prints[t], ready.added, ready.in_pack)) dirty = true;
            if (deep_pack) deep_sent[t] = now ? now : 1; // freeze plan F2d: its plug-ins go once the engine sleeps
            const ui::Icon glyph = deep_pack ? ui::Icon::DeepSnow : ui::Icon::Snow;
            if (sheet_waits) notice(glyph, "Track " + std::to_string(t + 1) + " frozen");
        }
    }
    // Freeze plan F2d: a deep freeze's plug-ins let go once its print plays and the engine has gone to sleep (a
    // second below the floor), or 8 s after its pack went; a thaw goes live once its plug-ins are open.
    for (unsigned t = 0; t < track_count; ++t) {
        const uint32_t bit = 1u << t;
        if (!(deep_hold & bit)) continue;
        if (!deep(t)) { deep_hold &= ~bit; continue; }
        if (!deep_sent[t]) continue;
        uint32_t since = now - deep_sent[t];
        bool sleeps = (host.sleeping_tracks() & bit) && (host.frozen_tracks() & bit);
        if ((sleeps && since >= 200) || since >= 8000) deep_hold &= ~bit;
    }
    thaw_tick();
    uint32_t deep_bits = 0;
    for (unsigned t = 0; t < track_count; ++t) deep_bits |= uint32_t(deep(t)) << t;
    deep_now.store(deep_bits, std::memory_order_relaxed);
    thawing_now.store(thawing, std::memory_order_relaxed);
    thaw_took_now.store(thaw_took, std::memory_order_relaxed);
    // A clip without notes a deep-frozen track has come to play since (launched, put in the song, kept in a scene), under a
    // plug-in that plays by itself: printed too, the prints it has playing on meanwhile. The serial stays: prints ready
    // and not taken yet still land.
    for (unsigned t = 0; t < track_count; ++t) {
        const uint32_t bit = 1u << t;
        const bool asked = ui.print_sheet.printing && ui.print_sheet.track == t; // its sheet waits for the prints under way
        auto& more = added_prints[t];
        if (!deep(t) || asked || ((freeze_waiting | thawing) & bit) || project_path.empty() || printer->busy() || more.adding != ClipSet {}) continue;
        more.adding = clips_to_add(project, patterns, t, prints.freeze[t], more);
        if (more.adding != ClipSet {}) freeze_waiting |= bit;
    }
    if (freeze_waiting && card_hold == CardHold::None && !printer->busy() && !project_path.empty()) {
        const unsigned t = unsigned(next_to_print(freeze_waiting, added_prints));
        const auto& f = prints.freeze[t];
        PrintJob job;
        job.project_path = project_path;
        job.track = t;
        job.tap = f.tap;
        job.tail = f.tail;
        job.freeze = true;
        job.deep = f.state == FreezeState::Deep; // freeze plan F2d
        job.serial = freeze_serial[t];
        job.opening = ui.loading;
        job.added = added_prints[t].adding;
        job.patterns = clips_in_job(project, patterns, t, f, job.added);
        job.project = std::make_unique<Project>(project);
        if (ui.chop_sample < sample_slots && ui.slices.count) job.project->chops.edit(ui.chop_sample).slices = ui.slices; // slice hits as Chop has them (issue 24)
        job.bank = std::make_unique<PatternBank>(patterns);
        if (plugins) job.states = plugins->states();
        if (library) job.card_top = library->card();
        job.known = prints;
        bool empty = job.patterns.empty();
        if (empty || printer->start(std::move(job))) freeze_waiting &= ~(1u << t);
        if (empty) {
            unfreeze(t); // none of its patterns has anything to print
            if (ui.print_sheet.printing && ui.print_sheet.track == t) { ui.print_sheet.printing = false; if (ui.page == PageId::Print) back(); }
        }
    }
    PrintResult r;
    while (printer->take(r)) {
        if (r.project_path != project_path || !r.error.empty()) continue; // another project's, or not made
        const auto* known = prints.find(r.record.track, r.record.pattern);
        if (known && *known == r.record) continue;
        prints.put(r.record);
        const auto& more = added_prints[r.record.track % track_count];
        if (has_clip(more.adding, r.record.pattern) || has_clip(more.failed, r.record.pattern)) continue; // not the freeze's yet, or no pack came
        if (!r.made) continue; // the same print, its samples in another place: nothing to save
        dirty = true; // its record goes with the project
    }
}

// Freeze plan F2d: each thawing track goes live once every plug-in it uses (its own, its chain's, its MIDI FX's) has been open
// for 1.5 s (the audio thread has taken it, and work a plug-in does in the background after loading its state, such
// as TONE3000 preparing its models, is done before it plays: done while it played, it cost xruns on the MPC); one
// that fails to open, or 30 s without, goes live anyway and says so.
void Context::thaw_tick() {
    for (unsigned t = 0; t < track_count; ++t) {
        const uint32_t bit = 1u << t;
        if (!(thawing & bit)) continue;
        if (!deep(t)) { thawing &= ~bit; continue; }
        bool ready = true, failed = false;
        if (plugins) {
            auto check = [&](unsigned entry) {
                if (entry >= max_plugins || !project.plugins[entry].used()) return;
                auto st = plugins->status(entry);
                if (st == PluginStatus::Failed || st == PluginStatus::Crashed) failed = true;
                else if (st != PluginStatus::Ready || plugins->asleep(entry)) ready = false;
            };
            const uint32_t entries = track_plugins(project, t);
            for (unsigned e = 0; e < max_plugins; ++e) if ((entries >> e) & 1) check(e);
        }
        const std::string name = "Track " + std::to_string(t + 1);
        if (failed || now - thaw_since[t] > 30000) {
            go_live(t);
            notice(ui::Icon::PlugBroken, name + " live"); // live, with a plug-in that did not open
            continue;
        }
        if (!ready) { thaw_ready[t] = 0; continue; }
        if (!thaw_ready[t]) { thaw_ready[t] = now ? now : 1; continue; }
        if (now - thaw_ready[t] < 1500) continue;
        thaw_took = now - thaw_since[t];
        go_live(t);
        notice(ui::Icon::Check, name + " live");
    }
}

} // namespace melodee
