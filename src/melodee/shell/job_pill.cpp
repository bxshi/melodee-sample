// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/context.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager_state.h"
#include "melodee/shell/audio_tracks.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/pattern_name.h"
#include <cstdio>
#include <string>

// N9-A: a job that runs is a pill in the header (pages/common.cpp header_of) for as long as it runs, not a notice at
// its start. Worked out afresh each tick from the state the job keeps while it runs, so a job that ends any way (done,
// failed, called off, a project switch) takes its pill with it. One job at a time, the first in this order.
namespace melodee {
namespace {
std::string track_word(unsigned t) { return "T" + std::to_string(t % track_count + 1); }
std::string pad_word(int pad) {
    if (pad < 0) return {};
    char label[4];
    pad_label(unsigned(pad) % sampler_pads, label);
    return label;
}
int first_bit(uint32_t bits) {
    for (unsigned t = 0; t < 32; ++t) if ((bits >> t) & 1) return int(t);
    return -1;
}
} // namespace

void Context::job_tick() {
    std::string words;
    PageId own = PageId(255); // the page that draws this job itself: no pill there
    const PrintProgress print = printer ? printer->progress() : PrintProgress {};
    const auto pending = [&](auto&& which) -> const PendingFile* {
        for (const auto& f : pending_files) if (f.slot >= 0 && which(f)) return &f;
        return nullptr;
    };
    const auto pending_name = [&](const PendingFile& f) {
        return std::string(project.samples[unsigned(f.slot) % sample_slots].name);
    };
    // A Schwung module or a plug-in of Ellic Studio's list installed or removed (GET MORE, the web page): on its way
    // wherever the musician goes. Both at once: Schwung's first, but over GET MORE the one it does not show.
    const auto changing = [](const std::shared_ptr<const schwung::ManagerState>& s) {
        return s && s->working && s->job.kind != "refresh" && s->job.kind != "setting" ? &s->job : nullptr;
    };
    const auto *of_modules = changing(modules_view), *of_store = changing(plugin_store_view);
    const bool store_page = ui.modules_source == UiState::modules_store;
    const auto* got = of_store && (!of_modules || (ui.page == PageId::Modules && !store_page)) ? of_store : of_modules;
    if (ui.rendering) { // Resample and the song's mixdown as they play; header_of adds the time
        words = ui.rendering == 2 ? (stem_passes > 1 ? "Stems " + std::to_string(stem_pass) + "/" + std::to_string(stem_passes) : "Mixdown")
                                  : "Resample";
    } else if (const int t = first_bit(thawing); t >= 0) {
        words = "Thawing " + track_word(unsigned(t));
        if (unsigned(t) == ui.track) own = PageId::Stage; // its Stage says THAWING
    } else if (print.busy && print.freeze) {
        words = ((deep_hold >> print.track) & 1 ? "Deep freezing " : "Printing ") + track_word(print.track);
        own = PageId::Print;
    } else if (const int t = first_bit(freeze_waiting); t >= 0) {
        words = "Printing " + track_word(unsigned(t));
        own = PageId::Print;
    } else if (autosample_track >= 0) {
        words = print.autosample && print.count ? "Sampling " + std::to_string(print.through) + "/" + std::to_string(print.count) : "Sampling";
        own = PageId::AutoSample;
    } else if (export_waiting || export_pending || (store && store->exporting())) {
        words = export_printing >= 0 ? "Exporting " + track_word(unsigned(export_printing)) : "Exporting";
    } else if (ui.flatten_track >= 0 || pending([](const PendingFile& f) { return f.land == 7; })) {
        words = (flatten_from.normalize ? "Normalizing " : flatten_from.extract ? "Extracting " : flatten_from.saves ? "Saving " : "Flattening ") + pad_word(flatten_from.pad);
    } else if (ui.chop_cleaning) {
        words = "Cleaning";
        own = PageId::Chop;
    } else if (ui.stems_sheet.running || pending([](const PendingFile& f) { return f.land >= 3 && f.land <= 6; })) {
        const auto stems = library ? library->stems_progress() : StemsProgress {};
        words = stems.busy ? "Stems " + std::to_string(unsigned(stems.fraction * 100 + 0.5f)) + "%" : "Stems";
        own = PageId::Stems;
    } else if (const auto* f = pending([](const PendingFile& f) { return f.land == 0; })) {
        words = (f->trim ? "Trimming " : "Extracting ") + pad_word(f->pad);
    } else if (const auto* f = pending([](const PendingFile& f) { return f.land == 1; })) {
        const std::string name = pending_name(*f);
        words = (name == "RESAMPLE" ? "Resample " : name == "RECALL" ? "Recall " : "Commit ") + pad_word(f->pad);
    } else if (pending([](const PendingFile& f) { return f.land == 2; }) || loop_take.track >= 0
               || (audio_tracks && audio_tracks->writing() && host.audio_take_track() < 0)) {
        words = "Writing take";
        own = PageId::Record;
    } else if (ui.note_state == 2 || (ui.note_state == 3 && note_job.busy())) {
        words = "Finding notes " + std::to_string(unsigned(note_job.progress() * 100 + 0.5f)) + "%";
    } else if (!kit_from.empty()) {
        words = "Loading kit";
    } else if (!bank_from.empty()) {
        words = "Loading bank";
    } else if (got) {
        words = got->kind == "remove" ? "Removing" : got->kind == "update_all" ? "Updating" : "Installing";
        if (got->step == "download" && got->total) words += " " + std::to_string(unsigned(100.0 * double(got->done) / double(got->total) + 0.5)) + "%";
        if ((got == of_store) == store_page) own = PageId::Modules; // its row says it
    } else {
        unsigned sysex = 0;
        for (auto percent : ui.sysex_percent) sysex = std::max<unsigned>(sysex, percent);
        bool opening = false;
        if (plugins)
            for (unsigned e = 0; e < max_plugins && !opening; ++e)
                opening = project.plugins[e].used() && plugins->status(e) == PluginStatus::Loading;
        if (opening) words = "Opening plug-in";
        else if (sysex) words = "SysEx " + std::to_string(sysex) + "%";
    }
    std::snprintf(ui.job, sizeof(ui.job), "%s", words.c_str());
    ui.job_icon = words.empty() ? ui::Icon::None : ui::Icon::Progress;
    ui.job_page = uint8_t(own);
}

} // namespace melodee
