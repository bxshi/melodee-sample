// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Flatten (engine/pad_flatten.h), the MPC's Flatten Pad: Shift + B1 on the
// pad EFFECTS page (or FLATTEN PAD in its MENU) renders the kit pad in hand
// once on the print engine, hit at velocity 127 with nothing else playing,
// into Samples/Flattened/<sample> FLAT.wav. Once the file is read it plays on
// that pad: its layers, tune, warp, envelopes, filter, Cloud and chain are in
// the file and back as a new pad has them, its chain empty; its level, pan,
// sends, output, velocity, offset, mute group, mono, Pad Link and colour stay
// as they were. A loop goes on from its second turn. The Motion lanes of what
// it baked go (their values would move the new sample again). One undo puts
// the pad, its chain and its lanes back; the old sample stays in the project.
// Shift + B1 again while it renders calls it off.
// Save Sample (Shift + Sample Select on a kit, issue 203) is the same render into Samples/<the name typed>.wav: the pad
// stays as it is, the file is in the browser for any project.
#include "melodee/engine/pad_flatten.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/context.h"
#include "melodee/shell/pad_tuner.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/stock_edit_name.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace melodee {
namespace fs = std::filesystem;
namespace {
constexpr uint8_t flatten_land = 7; // pending_files' land for a flatten's file (stems take 3 to 6)

// A name as a file's, `most` characters at most, no character a card's file system refuses.
std::string file_base(const std::string& name, size_t most) {
    std::string base;
    for (char c : name) base += std::strchr("/\\:\"*?<>|", c) ? '-' : c;
    base = base.substr(0, most);
    while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
    return base.empty() ? std::string("SAMPLE") : base;
}

// The sample's name with room after it for " FLAT" (and a number), as the file's and the slot's name.
std::string flatten_base(const SampleRef& ref) { return file_base(ref.name[0] ? ref.name : "SAMPLE", sizeof(ref.name) - 1 - 8); } // " 99 FLAT"

// A sample's name as the stock app's project lists it: its file's name less the extension (the library's own name is
// set in capitals and cut short), else its name here.
std::string stock_name(const SampleRef& ref) {
    const std::string stem = ref.path[0] ? fs::path(ref.path).stem().string() : std::string();
    return stem.empty() ? std::string(ref.name) : stem;
}

// The file of an edit's new sample as the stock app writes it (shell/stock_edit_name.h), in the temp project's folder;
// a name is taken by a file there in any case. Empty: no free name.
std::string stock_edit_path(const std::string& name, const std::string& suffix) {
    const fs::path folder(stock_temp_data());
    std::vector<std::string> files; // lower case
    std::error_code e;
    for (const auto& item : fs::directory_iterator(folder, e)) {
        std::string have = item.path().filename().string();
        for (auto& c : have) c = char(std::tolower(static_cast<unsigned char>(c)));
        files.push_back(have);
    }
    const std::string stem = stock_edit_name(name, suffix, [&](const std::string& n) {
        std::string want = n + ".wav";
        for (auto& c : want) c = char(std::tolower(static_cast<unsigned char>(c)));
        return std::find(files.begin(), files.end(), want) != files.end();
    }, sizeof(SampleRef::name) - 1);
    return stem.empty() ? std::string() : (folder / (stem + ".wav")).string();
}

// The file of an Extract's slice as the stock app names it, in the temp project's folder: "Chop 3 - PT Hits", and while
// a file of that name is there a number after it, "Chop 3 - PT Hits1", then 2 (1.4.0.8, the same slice extracted
// twice). Empty: no free name.
std::string stock_extract_path(const std::string& base) {
    const fs::path folder(stock_temp_data());
    std::vector<std::string> files; // lower case
    std::error_code e;
    for (const auto& item : fs::directory_iterator(folder, e)) {
        std::string have = item.path().filename().string();
        for (auto& c : have) c = char(std::tolower(static_cast<unsigned char>(c)));
        files.push_back(have);
    }
    std::string name;
    for (char c : base) name += c && std::strchr("/\\:\"*?<>|", c) ? '-' : c;
    name = name.substr(0, sizeof(SampleRef::name) - 1 - 3);
    for (unsigned n = 0; n < 1000; ++n) {
        const std::string stem = n ? name + std::to_string(n) : name;
        std::string want = stem + ".wav";
        for (auto& c : want) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (std::find(files.begin(), files.end(), want) == files.end()) return (folder / (stem + ".wav")).string();
    }
    return {};
}

bool same_bytes(const PadSound& a, const PadSound& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; } // model copies, as undo compares them
// By its values: a copy need not have the byte after them.
bool same_effects(const Chain& a, const Chain& b) {
    return a.size == b.size && std::equal(a.slots.begin(), a.slots.end(), b.slots.begin(), [](const EffectSlot& x, const EffectSlot& y) {
        return x.kind == y.kind && x.bypass == y.bypass && x.params == y.params && x.key == y.key;
    });
}
} // namespace

void Context::flatten_pad(const std::string& save_as) {
    const bool saves = !save_as.empty();
    if (saves) { // one render at a time, and a flatten's file still being read has flatten_from
        bool busy = ui.flatten_track >= 0;
        for (const auto& p : pending_files) busy |= p.slot >= 0 && p.land == flatten_land;
        if (busy) { notice(ui::Icon::Ban, "Print busy"); return; }
    }
    if (ui.flatten_track >= 0) { // the one under way: called off (what comes of it, "stopped", says so)
        if (printer) printer->cancel();
        return;
    }
    const auto& t = track();
    const unsigned k = t.last_pad % sampler_pads;
    const auto& sound = t.pads[k];
    if (t.engine != EngineKind::Sampler || !sound.used()) { notice(ui::Icon::Ban, "No sample"); return; }
    if (refuse_instrument()) return;
    if (!printer || !library) return;
    if (!saves && frozen_edit(ui.track)) return; // a frozen kit asks to be unfrozen first
    if (printer->busy()) { notice(ui::Icon::Ban, "Print busy"); return; }
    for (unsigned n = 0; n < pad_layers; ++n) {
        const PadLayer layer = sound.layer(n);
        if (layer.used() && !project.samples[layer.sample % sample_slots].frames) { notice(ui::Icon::Ban, "Still loading"); return; }
    }
    const auto& ref = project.samples[sound.sample % sample_slots];
    if (saves && region_frames(sound, ref.frames) > flatten_most_frames) { save_sample_as(save_as); return; } // too long to render: its region as it is
    if (region_frames(sound, ref.frames) > flatten_most_frames) { notice(ui::Icon::Wav, "2 minutes max"); return; }
    const bool stock = stock_sample_mode() && !saves; // the stock app's Resample Pad: "<name>-Flattened" in the temp project's folder
    std::string path;
    if (stock) {
        path = stock_edit_path(stock_name(ref), "-Flattened");
    } else {
        const std::string root = library->root();
        if (root.empty()) { notice(ui::Icon::Card, "No card"); return; }
        // Samples/Flattened/<name> FLAT.wav, a number before FLAT when that is taken.
        // Save Sample: Samples/<the name typed>.wav, the number at its end.
        const fs::path folder = saves ? fs::path(root) : fs::path(root) / "Flattened";
        const std::string base = saves ? file_base(save_as, sizeof(ref.name) - 1) : flatten_base(ref);
        std::error_code e;
        for (unsigned n = 1; n < 100 && path.empty(); ++n) {
            const fs::path at = folder / (base + (n > 1 ? " " + std::to_string(n) : std::string()) + (saves ? ".wav" : " FLAT.wav"));
            if (!fs::exists(at, e)) path = at.string();
        }
    }
    if (path.empty()) { notice(ui::Icon::Ban, "No free name"); return; }
    PrintJob job;
    job.project_path = project_path;
    job.track = ui.track;
    job.flatten = true;
    job.pad = uint8_t(k);
    job.flatten_path = path;
    if (stock) job.stock_tail = std::clamp<int32_t>(ui.flatten_tail, 0, flatten_tail_max);
    job.project = std::make_unique<Project>(project);
    job.bank = std::make_unique<PatternBank>(patterns);
    if (plugins) job.states = plugins->states();
    job.card_top = library->card();
    if (!printer->start(std::move(job))) { notice(ui::Icon::Ban, "Print busy"); return; }
    flatten_from = FlattenFrom {};
    flatten_from.track = uint8_t(ui.track); flatten_from.pad = uint8_t(k);
    flatten_from.sound = sound; flatten_from.chain = t.pad_fx.at[k];
    flatten_from.tempo = project.tempo_of(t.pattern % pattern_count);
    flatten_from.stock = stock;
    flatten_from.saves = ui.flatten_saves = saves;
    ui.flatten_track = int8_t(ui.track);
    ui.flatten_pad = uint8_t(k);
    // the header's job pill shows it while it runs (Context::job_tick)
}

// The stock app's Normalize (Shift + B2 on Sample mode, app_profile stock_sample_mode): a new file in the temp
// project's folder, "<name>-Normalized", the pad's region of the sample brought up so its loudest is 0 dB and the rest
// as it was (32-bit float), made on the print engine; once read, every pad of the kit on that sample plays it. One undo.
void Context::stock_normalize() {
    const auto& t = track();
    const unsigned k = t.last_pad % sampler_pads;
    const auto& sound = t.pads[k];
    if (t.engine != EngineKind::Sampler || !sound.used()) { notice(ui::Icon::Ban, "No sample"); return; }
    if (refuse_instrument()) return;
    if (!printer || !library) return;
    if (ui.flatten_track >= 0 || printer->busy()) { notice(ui::Icon::Ban, "Print busy"); return; }
    const auto& ref = project.samples[sound.sample % sample_slots];
    if (!ref.frames || ref.path[0] != '/') { notice(ui::Icon::Ban, "Still loading"); return; }
    const std::string path = stock_edit_path(stock_name(ref), "-Normalized");
    if (path.empty()) { notice(ui::Icon::Ban, "No free name"); return; }
    PrintJob job;
    job.project_path = project_path;
    job.track = ui.track;
    job.pad = uint8_t(k);
    job.normalize = true;
    job.normalize_from = ref.path;
    job.normalize_start = sound.start;
    job.normalize_end = sound.end;
    job.flatten_path = path;
    if (!printer->start(std::move(job))) { notice(ui::Icon::Ban, "Print busy"); return; }
    flatten_from = FlattenFrom {};
    flatten_from.track = uint8_t(ui.track); flatten_from.pad = uint8_t(k);
    flatten_from.sound = sound; flatten_from.chain = t.pad_fx.at[k];
    flatten_from.stock = true; flatten_from.normalize = true;
    ui.flatten_track = int8_t(ui.track);
    ui.flatten_pad = uint8_t(k);
}

// The stock app's Extract (Shift + B1 on Chop, stock_sample_mode; sample-purist reference/session-1/FINDINGS.md): the
// slice in hand as a new sample in the temp project's folder, "Chop N - <name>", 32-bit float, its frames exactly (no
// fades), made on the print engine; once read, onto the next empty pad after the one chopped, with that pad's values
// (1.4.0.8: its volume on the new pad), the whole new file. One undo.
void Context::stock_extract() {
    const auto& t = track();
    const auto& sl = ui.slices;
    const unsigned k = t.last_pad % sampler_pads;
    const uint32_t frames = ui.chop_sample < sample_slots ? project.samples[ui.chop_sample].frames : 0;
    if (t.engine != EngineKind::Sampler || !frames || ui.chop_slice >= sl.count) { notice(ui::Icon::Ban, "No slice"); return; }
    if (!printer || !library) return;
    if (ui.flatten_track >= 0 || printer->busy()) { notice(ui::Icon::Ban, "Print busy"); return; }
    const auto& ref = project.samples[ui.chop_sample];
    if (ref.path[0] != '/') { notice(ui::Icon::Ban, "Still loading"); return; }
    const uint32_t from = sl.start[ui.chop_slice], to = sl.end(ui.chop_slice, frames);
    if (to <= from) { notice(ui::Icon::Ban, "No slice"); return; }
    const std::string path = stock_extract_path("Chop " + std::to_string(ui.chop_slice + 1) + " - " + stock_name(ref));
    if (path.empty()) { notice(ui::Icon::Ban, "No free name"); return; }
    PrintJob job;
    job.project_path = project_path;
    job.track = ui.track;
    job.pad = uint8_t(k);
    job.normalize = job.extract = true;
    job.normalize_from = ref.path;
    job.normalize_start = from;
    job.normalize_end = to - 1; // its last frame
    job.flatten_path = path;
    if (!printer->start(std::move(job))) { notice(ui::Icon::Ban, "Print busy"); return; }
    flatten_from = FlattenFrom {};
    flatten_from.track = uint8_t(ui.track); flatten_from.pad = uint8_t(k);
    flatten_from.sound = t.pads[k]; flatten_from.chain = t.pad_fx.at[k];
    flatten_from.stock = flatten_from.normalize = flatten_from.extract = true;
    ui.flatten_track = int8_t(ui.track);
    ui.flatten_pad = uint8_t(k);
}

void Context::flatten_tick() {
    if (!printer) return;
    FlattenResult r;
    while (printer->take_flattened(r)) {
        const bool ours = ui.flatten_track == int8_t(r.track) && ui.flatten_pad == r.pad;
        ui.flatten_track = -1;
        const char* job = r.extract ? "Extract" : r.normalize ? "Normalize" : flatten_from.saves ? "Save" : "Flatten";
        if (r.error == "stopped") { notice(ui::Icon::Stop, std::string(job) + " called off"); continue; }
        if (!r.error.empty()) { notice(ui::Icon::Warn, std::string(job) + " failed"); continue; } // r.error's words left out: three at most (N9-A)
        if (flatten_from.saves) { // Save Sample: the file is all there is to it
            notice(ui::Icon::Save, notice_name(fs::path(r.path).stem().string()));
            if (library) library->rescan(); // it shows in the browser
            continue;
        }
        if (!ours || r.project_path != project_path) { // another project's: its file is in Samples/Flattened
            if (!flatten_from.stock) notice(ui::Icon::Save, notice_name(fs::path(r.path).stem().string()));
            continue;
        }
        unsigned held = 0;
        while (held < pending_files.size() && pending_files[held].slot >= 0) ++held;
        const int slot = held < pending_files.size() ? sample_slot(r.path, fs::path(r.path).stem().string()) : -1;
        if (slot < 0) {
            if (held < pending_files.size()) notice(ui::Icon::Wav, "Samples full");
            else notice(ui::Icon::Ban, std::string(job) + " busy");
            continue;
        }
        flatten_from.loop = r.loop;
        flatten_from.loop_start = r.loop_start;
        pending_files[held] = {int16_t(slot), r.track, int16_t(r.pad), false, flatten_from.sound, flatten_land};
    }
}

// The flattened file, once read: onto its pad, if the pad is still as it was when the render started.
void Context::flatten_landed() {
    if (!library) return;
    for (auto& p : pending_files) {
        if (p.slot < 0 || p.land != flatten_land) continue;
        const auto loaded = library->slot(unsigned(p.slot));
        if (!loaded.ready && loaded.error.empty()) continue; // still being read
        const PendingFile was = p;
        p = PendingFile {};
        auto& ref = project.samples.edit(size_t(was.slot));
        const bool normalized = flatten_from.normalize;
        if (!loaded.ready) { ref = SampleRef {}; notice(ui::Icon::Warn, "File not read"); continue; }
        const unsigned t = was.track % track_count, k = unsigned(was.pad) % sampler_pads;
        auto& track = project.tracks[t];
        if (flatten_from.extract) { // onto the next empty pad after the one chopped, with that pad's values as they were
            int target = -1;
            for (unsigned n = 1; n <= sampler_pads && target < 0; ++n)
                if (!track.pads[(k + n) % sampler_pads].used()) target = int((k + n) % sampler_pads);
            if (target < 0) { ref = SampleRef {}; notice(ui::Icon::Pads, "No empty pad"); continue; }
            std::snprintf(ref.path, sizeof(ref.path), "%s", loaded.path.c_str());
            std::snprintf(ref.name, sizeof(ref.name), "%s", fs::path(loaded.path).stem().string().c_str());
            ref.frames = loaded.frames;
            keep_note(ref, loaded.root, loaded.cents);
            close_gesture();
            Edit edit;
            edit.track = uint8_t(t);
            edit.pad = int16_t(target);
            edit.pad_before = pad_state(track, unsigned(target));
            edit.pad_after = edit.pad_before;
            PadSound sound = flatten_from.sound;
            sound.sample = uint16_t(was.slot);
            sound.start = sound.end = sound.loop_start = 0;
            sound.gain = 0; sound.beats = 0; sound.own_tempo = 0;
            sound.layers = PadSound {}.layers;
            edit.pad_after.sound = sound;
            edit.pad_after.trims.clear();
            edit.what = pad_text("Extract to", unsigned(target));
            restore_pad(t, unsigned(target), edit.pad_after);
            edits.push(std::move(edit));
            dirty = true;
            continue;
        }
        if (!same_bytes(track.pads[k], flatten_from.sound) || !same_effects(track.pad_fx.at[k], flatten_from.chain)) {
            ref = SampleRef {};
            char label[4];
            pad_label(k, label);
            notice(ui::Icon::Ban, std::string(label) + " changed"); // not normalized or flattened: the pad is not as it was
            continue;
        }
        std::snprintf(ref.path, sizeof(ref.path), "%s", loaded.path.c_str());
        std::snprintf(ref.name, sizeof(ref.name), "%s", flatten_from.stock ? fs::path(loaded.path).stem().string().c_str() : loaded.name.c_str()); // the stock app's: the file's name as it is
        ref.frames = loaded.frames;
        keep_note(ref, loaded.root, loaded.cents);
        close_gesture(); // a pot's turns came before it
        if (normalized) { // the stock app's Normalize: every pad of the kit on the old sample plays the new one, as it was
            const uint16_t old_slot = flatten_from.sound.sample;
            Edit edit = begin_edit("Normalize", t, -1, false);
            edit.what = pad_text("Normalize", k);
            for (unsigned n = 0; n < sampler_pads; ++n) {
                if (!track.pads[n].used() || track.pads[n].sample != old_slot) continue;
                edit.pads_before.emplace_back(uint8_t(n), pad_state(track, n));
                track.pads[n].sample = uint16_t(was.slot);
                track.pads[n].gain = 0; // the file is the louder one now
                send_pad(t, n);
                edit.pads_after.emplace_back(uint8_t(n), pad_state(track, n));
            }
            edits.push(std::move(edit));
            dirty = true;
            continue;
        }
        Edit edit;
        edit.what = pad_text("Flatten", k);
        edit.track = uint8_t(t);
        edit.pad = int16_t(k);
        edit.pad_before = pad_state(track, k);
        PadState now = edit.pad_before;
        now.sound = flatten_from.stock ? stock_flattened_pad(flatten_from.sound, uint16_t(was.slot))
                                       : flattened_pad(track, flatten_from.sound, uint16_t(was.slot), flatten_from.loop, flatten_from.loop_start, flatten_from.tempo);
        if (flatten_from.stock && flatten_from.loop) { now.sound.loop = true; now.sound.loop_lock = !flatten_from.loop_start; now.sound.loop_start = flatten_from.loop_start; }
        now.chain = Chain {};
        now.chain.size = pad_slots;
        now.trims.clear();
        restore_pad(t, k, now);
        edit.pad_after = now;
        // Its baked lanes: gone from every pattern of the track, in the same undo.
        auto before = std::make_unique<TrackMotion>(track_motion(t));
        const unsigned gone = drop_flattened_lanes(patterns.at[t], k, flatten_from.sound);
        if (gone) {
            for (unsigned q = 0; q < pattern_count; ++q)
                if (patterns.at[t][q].motion != before->lanes[q]) sync_pattern(t, q);
            edit.motion_before = std::move(before);
            edit.motion_after = std::make_unique<TrackMotion>(track_motion(t));
        }
        char label[4];
        pad_label(k, label);
        notice(ui::Icon::Check, std::string(label) + (gone ? " \xc2\xb7 Motion cleared" : " flattened")); // gone: its baked lanes too
        edits.push(std::move(edit));
        dirty = true;
    }
}

} // namespace melodee
