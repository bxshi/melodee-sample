// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Sample files (parity phase 5), on the MIDI thread: what the MPC makes
// from a pad's audio and what its browser loads.
//
// - Trim Sample (Shift + Pad 13): the last pad's region becomes a file of
//   its own ("NAME-Trimmed"); the pad then plays all of it. One undo, which
//   puts the pad back on the old file and region.
// - Extract (Shift + B1 on Chop): the slice in hand as a file ("NAME-Slice
//   n"), onto the next empty pad. One undo.
// - Save Sample (Shift + Sample Select on a kit): the region as
//   Samples/<NAME>.wav, named after the pad's sample (" 2" when taken); the
//   pad is left as it is.
// - Loading a file from the browser onto the last pad keeps the pad's
//   settings (volume, tune, envelopes, filter ...; its region, loop point,
//   Normalize and # Beats start again, as they belong to the old file);
//   onto an empty pad (Shift + pad: the next one) it starts at the defaults.
//   One undo.
//
// The service thread writes the files (SampleLibrary::write()) into a slot
// held for them; files_landed() puts them on their pads once they are in.
// Melodee writes only to the card: Trim and Extract go to Samples/Edits;
// without a card they stay in memory for the session.
#include "melodee/engine/engine_host.h"
#include "melodee/engine/sampler.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/card_paths.h"
#include "melodee/shell/context.h"
#include "melodee/shell/pad_tuner.h"
#include "melodee/shell/empty_pad.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/shell/browse_trim.h"
#include "melodee/shell/history.h"
#include "melodee/shell/project_store.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <cstring>
#include <algorithm>

namespace melodee {
namespace {
constexpr const char* writing = "(writing)"; // a slot's path while its file is made

const char* edits_folder = "Edits";

// A free sample slot held for a file being made, -1 when every slot is in use.
int hold_slot(Project& project, const std::string& name) {
    for (unsigned n = 0; n < sample_slots; ++n) {
        if (project.samples[n].used()) continue;
        auto& ref = project.samples.edit(n);
        std::snprintf(ref.path, sizeof(ref.path), "%s", writing);
        std::snprintf(ref.name, sizeof(ref.name), "%s", name.c_str());
        ref.frames = 0;
        if (project.chops[n].used()) project.chops.edit(n) = SampleChop {}; // roadmap P3: no chop of what the slot held before
        return int(n);
    }
    return -1;
}

SampleJob job(SampleJob::Kind kind, unsigned source, int target, uint32_t from, uint32_t to, const std::string& name, const char* folder) {
    SampleJob j;
    j.kind = kind; j.source = uint16_t(source); j.target = uint16_t(std::max(target, 0));
    j.from = from; j.to = to;
    std::snprintf(j.name, sizeof(j.name), "%s", name.c_str());
    std::snprintf(j.folder, sizeof(j.folder), "%s", folder);
    return j;
}

// The pad's name with a word after it, fitting a slot's name.
std::string derived(const SampleRef& ref, const std::string& tail) {
    std::string base = ref.name[0] ? ref.name : "SAMPLE";
    size_t room = sizeof(ref.name) - 1 > tail.size() ? sizeof(ref.name) - 1 - tail.size() : 0;
    return base.substr(0, room) + tail;
}

// No slot held for a file to be made (hold_slot): every sample slot in use (`slots_full`), else every file being made
// (pending_files) still on its way.
void no_slot(Context& c, bool slots_full) {
    if (slots_full) c.notice(ui::Icon::Wav, "Samples full");
    else c.notice(ui::Icon::Ban, "Busy");
}

// A library's done text (SampleLibrary::finish: shell/sample_library.cpp, sample_capture.cpp, looper_files.cpp) as a
// notice, its glyph by its words as those files write them: a saved or deleted file's name alone after the glyph, the
// library's text kept as the stock app's words ("Saved as <name>", "Deleted <name>"; its "Mixdown ..." come as they are
// under the stock profile).
void done_notice(Context& c, const std::string& text) {
    auto starts = [&](const char* words) { return text.rfind(words, 0) == 0; };
    auto ends = [&](const std::string& words) { return text.size() >= words.size() && text.compare(text.size() - words.size(), words.size(), words) == 0; };
    for (const char* saved : {"Saved as ", "Saved "})
        if (starts(saved)) { c.notice(ui::Icon::Save, notice_name(text.substr(std::strlen(saved))), text); return; }
    if (starts("Deleted ")) { c.notice(ui::Icon::Trash, notice_name(text.substr(8)), text); return; }
    if (ends(" stopped")) { c.notice(ui::Icon::Stop, text); return; }
    if (starts("Mixdown ") || starts("Stems ")) { c.notice(ui::Icon::Save, text); return; }
    if (starts("Installed ")) { c.notice(ui::Icon::Check, text); return; }
    if (starts("Installing ")) { c.notice(ui::Icon::Progress, text); return; }
    if (text == "No card" || text == "Not on card" || text == "Card too slow") { c.notice(ui::Icon::Card, text); return; }
    for (const char* refused : {"Busy", "No free name", "Too short", "Still loading", "Nothing to recall", "Only silence", "Loop empty"})
        if (text == refused) { c.notice(ui::Icon::Ban, text); return; }
    if (ends(" busy")) { c.notice(ui::Icon::Ban, text); return; }
    c.notice(ui::Icon::Warn, text); // "Write failed", "Memory full", "Not read" ...
}
} // namespace

int Context::hold_file(const std::string& name, unsigned t, int pad, uint8_t land) {
    unsigned free = 0;
    while (free < pending_files.size() && pending_files[free].slot >= 0) ++free;
    int slot = free < pending_files.size() ? hold_slot(project, name) : -1;
    if (slot < 0) return -1;
    pending_files[free] = {int16_t(slot), uint8_t(t % track_count), int16_t(pad), false, PadSound {}, land};
    return slot;
}

void Context::drop_file(int slot) {
    if (slot < 0 || slot >= int(sample_slots)) return;
    project.samples.edit(size_t(slot)) = SampleRef {};
    for (auto& p : pending_files) if (p.slot == slot) p = PendingFile {};
}

PadSound Context::empty_pad(unsigned t, unsigned pad) const {
    t %= track_count; pad %= sampler_pads;
    if (stock_empty && stock_empty->known[t][pad] && !project.tracks[t].pads[pad].used()) return stock_empty->pad[t][pad];
    return PadSound {};
}

int Context::next_empty_pad(unsigned after) const { return melodee::next_empty_pad(project.tracks[ui.track % track_count], after); }

void Context::trim_sample() {
    auto& t = track();
    unsigned kit = t.last_pad % sampler_pads;
    const auto& pad = t.pads[kit];
    if (t.engine != EngineKind::Sampler || !pad.used()) { notice(ui::Icon::Ban, "No sample"); return; }
    if (refuse_instrument()) return;
    if (!library) return;
    const auto& ref = project.samples[pad.sample % sample_slots];
    uint32_t frames = ref.frames, end = pad.end && pad.end < frames ? pad.end : frames;
    if (!frames) { notice(ui::Icon::Ban, "Still loading"); return; }
    if (pad.start == 0 && end >= frames) { notice(ui::Icon::Ban, "Nothing to cut"); return; }
    unsigned free = 0;
    while (free < pending_files.size() && pending_files[free].slot >= 0) ++free;
    std::string name = derived(ref, "-Trimmed");
    int slot = free < pending_files.size() ? hold_slot(project, name) : -1;
    if (slot < 0) { no_slot(*this, free < pending_files.size()); return; }
    if (!library->write(job(SampleJob::Kind::Derive, pad.sample, slot, pad.start, end, name, edits_folder))) {
        project.samples.edit(size_t(slot)) = SampleRef {};
        notice(ui::Icon::Ban, "Busy");
        return;
    }
    pending_files[free] = {int16_t(slot), ui.track, int16_t(kit), true, pad};
    // the header's job pill shows it while it runs (Context::job_tick)
}

void Context::extract_slice() {
    if (stock_sample_mode()) { stock_extract(); return; } // into the temp project's folder, as the stock app's
    auto& t = track();
    const auto& sl = ui.slices;
    uint32_t frames = ui.chop_sample < sample_slots ? project.samples[ui.chop_sample].frames : 0;
    if (t.engine != EngineKind::Sampler || !frames || ui.chop_slice >= sl.count) { notice(ui::Icon::Ban, "No slice"); return; }
    if (!library) return;
    unsigned free = 0;
    while (free < pending_files.size() && pending_files[free].slot >= 0) ++free;
    const auto& ref = project.samples[ui.chop_sample];
    std::string name = derived(ref, "-Slice " + std::to_string(ui.chop_slice + 1));
    int slot = free < pending_files.size() ? hold_slot(project, name) : -1;
    if (slot < 0) { no_slot(*this, free < pending_files.size()); return; }
    SampleJob slice = job(SampleJob::Kind::Derive, ui.chop_sample, slot, sl.start[ui.chop_slice], sl.end(ui.chop_slice, frames), name, edits_folder);
    slice.edges = true; // faded where it was cut, as the pads play it
    if (!library->write(slice)) {
        project.samples.edit(size_t(slot)) = SampleRef {};
        notice(ui::Icon::Ban, "Busy");
        return;
    }
    pending_files[free] = {int16_t(slot), ui.track, int16_t(t.last_pad % sampler_pads), false, PadSound {}};
    // the header's job pill shows it while it runs (Context::job_tick)
}

void Context::save_sample_as(const std::string& name) {
    const auto& t = track();
    const auto& pad = t.pads[t.last_pad % sampler_pads];
    if (t.engine != EngineKind::Sampler || !pad.used() || !library) { notice(ui::Icon::Ban, "No sample"); return; }
    if (stock_record()) { // the stock app's: <place>/Samples/User (SampleLibrary::make), the page under it as it was
        if (!save_sample_internal && library->root().empty()) { notice(ui::Icon::Card, "No card"); return; }
        if (!library->write(job(SampleJob::Kind::Save, pad.sample, -1, pad.start, pad.end, name, save_sample_internal ? "I" : "E"))) notice(ui::Icon::Ban, "Busy");
        return;
    }
    if (library->root().empty()) { notice(ui::Icon::Card, "No card"); return; }
    if (!library->write(job(SampleJob::Kind::Save, pad.sample, -1, pad.start, pad.end, name, ""))) { notice(ui::Icon::Ban, "Busy"); return; }
    // the header's job pill shows it while it runs (Context::job_tick)
}

// A file onto layer ui.layer_load (2-8) of the last pad (roadmap P3): its sample and region new, its tune, level
// and velocities kept when the layer had a sample; one undo; then back to the page LOAD came from.
void Context::load_layer(const std::string& path, const std::string& name, uint32_t start, uint32_t end) {
    auto& t = track();
    unsigned kit = t.last_pad % sampler_pads, n = unsigned(std::max<int>(ui.layer_load, 1)) % pad_layers;
    if (!n) n = 1;
    ui.layer_load = -1;
    SampleRef asked;
    std::snprintf(asked.path, sizeof(asked.path), "%s", path.c_str());
    if (asked.instrument()) { notice(ui::Icon::Ban, "Samples only"); return; }
    if (!t.pads[kit].used()) { notice(ui::Icon::Ban, "Layer 1 first"); return; }
    int slot = sample_slot(path, name);
    if (slot < 0) { notice(ui::Icon::Wav, "Samples full"); return; }
    Edit edit;
    edit.track = ui.track; edit.pad = int16_t(kit);
    edit.pad_before = pad_state(t, kit);
    edit.pad_after = edit.pad_before;
    auto& layer = edit.pad_after.sound.layers[n - 1];
    if (!layer.used()) layer = PadLayer {};
    layer.sample = uint16_t(slot); layer.start = start; layer.end = end; // the trim sheet's, else the whole file
    char label[4]; pad_label(kit, label);
    edit.what = "Load " + std::string(label) + " L" + std::to_string(n + 1);
    restore_pad(ui.track, kit, edit.pad_after);
    edits.push(std::move(edit));
    dirty = true;
    notice(ui::Icon::Folder, std::string(label) + " \xc2\xb7 Layer " + std::to_string(n + 1), "Loaded " + std::string(label) + " layer " + std::to_string(n + 1));
    back();
}

void Context::load_file(const std::string& path, const std::string& name, bool next_empty, uint32_t start, uint32_t end) {
    auto& t = track();
    if (!t.sampled()) return;
    const bool keyed = t.engine == EngineKind::Keygroup; // one sound, pad 1: no layers of its own, no next pad
    if (library) { stop_preview(); library->preview(""); } // the pad plays the file now, not its preview too
    if (keyed && ui.layer_load > 0) { ui.layer_load = -1; notice(ui::Icon::Ban, "No layers"); return; }
    if (ui.layer_load > 0 && !next_empty) { load_layer(path, name, start, end); return; }
    int kit = keyed ? 0 : next_empty ? next_empty_pad(t.last_pad) : int(t.last_pad % sampler_pads);
    if (kit < 0) { notice(ui::Icon::Pads, "No empty pad"); return; }
    int slot = sample_slot(path, name);
    if (slot < 0) { notice(ui::Icon::Wav, "Samples full"); return; }
    Edit edit;
    edit.track = ui.track; edit.pad = int16_t(kit);
    edit.pad_before = pad_state(t, unsigned(kit));
    edit.pad_after = edit.pad_before;
    auto& sound = edit.pad_after.sound;
    bool keep = sound.used() && !next_empty;
    if (keep) { // the pad's settings stay; what belonged to the old file starts again
        sound.start = sound.end = sound.loop_start = 0;
        sound.loop_lock = true;
        sound.tail = {};
        sound.gain = 0; sound.own_tempo = 0; sound.beats = 0;
    } else sound = empty_pad(ui.track, unsigned(kit)); // Melodee's new pad; an MPC project's: what its instrument holds
    if (sound.sample != uint16_t(slot)) edit.pad_after.trims.clear(); // round 3: another file's zones are not these
    sound.sample = uint16_t(slot);
    if (start || end) { sound.start = start; sound.end = end; sound.loop_start = start; sound.part_moved(); } // the trim sheet's (shell/browse_trim.h)
    if (project.samples[size_t(slot)].instrument()) { // played on keys: held while held, no region of its own
        sound.play = PadPlay::Gate; sound.decay = 100; sound.sustain = 100;
        if (!keep) sound.mono = false; // a fresh instrument pad is Poly (chords on Keys); a kept pad keeps its Mono
        sound.loop = false; sound.warp = warp_off; sound.beats = 0;
        const PadSound fresh; // its zones are its layers: the pad's own layers go
        sound.layers = fresh.layers; sound.low_velocity = fresh.low_velocity; sound.high_velocity = fresh.high_velocity;
        sound.layer_play = fresh.layer_play; sound.layer_cc = fresh.layer_cc;
        landing_pads.push_back({ui.track, uint8_t(kit), uint16_t(slot)});
    }
    if (keyed && !keep) { sound.mono = false; sound.play = PadPlay::Gate; } // a keygroup's WAV across the keys: held, chords
    edit.what = keyed ? "Load " + notice_name(name) : pad_text("Load", unsigned(kit));
    restore_pad(ui.track, unsigned(kit), edit.pad_after);
    t.last_pad = uint8_t(kit);
    edits.push(std::move(edit));
    dirty = true;
    const std::string loaded = keyed ? "Loaded " + name : pad_text("Loaded", unsigned(kit)); // the stock app's words
    char label[4];
    pad_label(unsigned(kit), label);
    const std::string where = keyed ? notice_name(name) : std::string(label);
    notice(ui::Icon::Folder, keep ? where + " \xc2\xb7 settings kept" : where, keep ? loaded + ", settings kept" : loaded);
    new_track_landed(*this); // a track SAMPLES made: back to the page it was picked on
}

// An instrument read: the envelope most of its regions have goes on its pad,
// with its velocity tracking and an open filter, once, as part of the Load.
void Context::land_instruments() {
    if (!library || landing_pads.empty()) return;
    for (size_t n = 0; n < landing_pads.size();) {
        const auto l = landing_pads[n];
        auto& tr = project.tracks[l.track % track_count];
        auto& pad = tr.pads[l.pad % sampler_pads];
        const auto& ref = project.samples[l.slot % sample_slots];
        if (pad.sample != l.slot || !ref.instrument()) { landing_pads.erase(landing_pads.begin() + long(n)); continue; }
        const auto loaded = library->slot(l.slot);
        if (loaded.path != ref.path || (!loaded.ready && loaded.error.empty())) { ++n; continue; } // not read yet
        landing_pads.erase(landing_pads.begin() + long(n));
        if (!loaded.ready) { // loaded.error's words left out: three at most (N9-A)
            char label[4];
            pad_label(l.pad, label);
            notice(ui::Icon::Warn, std::string(label) + " not read");
            continue;
        }
        auto apply = [&](PadSound& sound) {
            if (loaded.stages[0] >= 0) sound.attack = uint8_t(loaded.stages[0]);
            if (loaded.stages[1] >= 0) sound.decay = uint8_t(loaded.stages[1]);
            if (loaded.stages[2] >= 0) sound.sustain = uint8_t(loaded.stages[2]);
            if (loaded.stages[3] >= 0) sound.release = uint8_t(loaded.stages[3]);
            sound.velocity_sense = uint8_t(loaded.velocity);
            sound.filter = PadFilter::Off; sound.cutoff = 100;
        };
        apply(pad);
        send_pad(l.track, l.pad);
        if (auto* edit = edits.latest())
            if (edit->track == l.track && edit->pad == int16_t(l.pad) && edit->pad_after.sound.sample == l.slot) apply(edit->pad_after.sound);
    }
}

// Made files that have arrived go onto their pads; what the library has to
// say about a file (saved, failed) shows over the header (done_notice).
void Context::files_landed() {
    if (!library) return;
    land_instruments();
    SampleLibrary::Done done;
    while (library->done(done)) {
        done_notice(*this, done.text);
        for (auto& p : pending_files) // a file that could not be made: its slot is free again
            if (done.failed >= 0 && p.slot == done.failed) {
                if (p.land == 2) { ui.rec_slot = ui.rec_pad = -1; ui.rec_chops = 0; } // the take is gone
                project.samples.edit(size_t(p.slot)) = SampleRef {}; p = PendingFile {};
            }
    }
    SampleLibrary::BankBytes bank_bytes;
    while (library->take_bank(bank_bytes)) { // Load Bank: the file asked for last, onto the bank in view; several banks: LOAD KIT
        if (bank_bytes.path != bank_from) continue;
        bank_from.clear();
        auto name = std::filesystem::path(bank_bytes.path).stem().string();
        auto set = std::make_unique<BankSet>();
        if (!bank_bytes.error.empty()) notice(ui::Icon::Warn, "Not read");
        else if (!melodee::load_banks(bank_bytes.bytes, *set)) notice(ui::Icon::Warn, "Not a bank");
        else {
            for (auto& e : set->banks) samples_on_card_now(e.bank, library->card()); // saved on another card: this one's files
            if (bank_bytes.rack) load_bank(set->banks[0].bank, name, track().last_pad / bank_pads, bank_bytes.missing); // the bank of the pad it loads onto
            else if (set->banks.size() == 1) load_bank(set->banks[0].bank, name, track().bank);
            else load_bank_set(std::move(set), name);
        }
    }
    stems_landed(); // a sample's stems together (shell/stems_jobs.cpp)
    flatten_landed(); // a flattened pad's file (shell/flatten_jobs.cpp)
    for (auto& p : pending_files) {
        if (p.slot < 0 || p.land >= 3) continue; // 3 and up: stems and Flatten, landed above
        auto loaded = library->slot(unsigned(p.slot));
        if (!loaded.ready) continue; // still being made
        if (p.land == 2 && loaded.streamed && !loaded.shaped) continue; // a long take's cuts land on its hits, once found
        auto& ref = project.samples.edit(size_t(p.slot));
        PendingFile was = p;
        p = PendingFile {};
        std::snprintf(ref.path, sizeof(ref.path), "%s", loaded.path.empty() ? ("(memory) " + loaded.name).c_str() : loaded.path.c_str());
        std::snprintf(ref.name, sizeof(ref.name), "%s", loaded.name.c_str());
        ref.frames = loaded.frames;
        keep_note(ref, loaded.root, loaded.cents);
        dirty = true;
        auto& t = project.tracks[was.track % track_count];
        if (was.land == 2) { take_landed(was.track, unsigned(was.pad) % sampler_pads, unsigned(was.slot), loaded); continue; }
        Edit edit;
        edit.track = was.track;
        ui::Icon glyph = ui::Icon::Scissors;
        std::string said; // the notice's words (edit.what is the undo's name)
        if (was.land == 1) { // Audio Recall, Resample: onto the pad chosen, at the defaults
            unsigned kit = unsigned(was.pad) % sampler_pads;
            edit.pad = int16_t(kit);
            edit.pad_before = pad_state(t, kit);
            edit.pad_after = edit.pad_before;
            // The stock app's Recall: the empty pad's instrument values kept (stock_record).
            const bool recall = stock_record() && loaded.name.rfind("RESAMPLE", 0) != 0 && loaded.name.find(" Loop") == std::string::npos;
            edit.pad_after.sound = recall && !t.pads[kit].used() ? empty_pad(was.track, kit) : PadSound {};
            edit.pad_after.sound.sample = uint16_t(was.slot);
            const bool resample = loaded.name.rfind("RESAMPLE", 0) == 0, commit = !resample && loaded.name.find(" Loop") != std::string::npos;
            edit.what = pad_text(resample ? "Resample to" : commit ? "Commit to" : "Recall to", kit);
            glyph = ui::Icon::Check;
            said = pad_text(resample ? "Resample to" : commit ? "Commit to" : "Recall to", kit);
            t.last_pad = uint8_t(kit);
        } else if (was.trim) { // the pad, if it still plays what was trimmed, onto the whole new file
            unsigned kit = unsigned(was.pad) % sampler_pads;
            const auto& now_sound = t.pads[kit];
            if (now_sound.sample != was.sound.sample || now_sound.start != was.sound.start || now_sound.end != was.sound.end) {
                char label[4];
                pad_label(kit, label);
                notice(ui::Icon::Ban, std::string(label) + " changed"); // the trimmed file stays in the project, off the pad
                continue;
            }
            edit.pad = int16_t(kit);
            edit.pad_before = pad_state(t, kit);
            edit.pad_after = edit.pad_before;
            auto& s = edit.pad_after.sound;
            uint32_t cut = s.start;
            s.sample = uint16_t(was.slot);
            s.loop_start = s.loop_start > cut ? std::min(s.loop_start - cut, loaded.frames - 1) : 0;
            s.start = 0; s.end = 0;
            edit.what = pad_text("Trim Sample", kit);
            said = pad_text("Trimmed", kit);
        } else { // Extract: onto the next empty pad after the one chopped
            int kit = next_empty_pad(unsigned(was.pad));
            if (was.track != ui.track || kit < 0) { notice(ui::Icon::Pads, "No empty pad"); continue; }
            edit.pad = int16_t(kit);
            edit.pad_before = pad_state(t, unsigned(kit));
            edit.pad_after = edit.pad_before;
            edit.pad_after.sound = PadSound {};
            edit.pad_after.sound.sample = uint16_t(was.slot);
            edit.what = pad_text("Extract to", unsigned(kit));
            said = edit.what;
        }
        // Resample (or Recall, a commit) onto a pad that had a sound: its settings go to the defaults, and say so (Undo
        // brings them back), as the browser's Push says it kept them.
        const bool replaced = was.land == 1 && !stock_record() && edit.pad_before.sound.used();
        restore_pad(was.track, unsigned(edit.pad), edit.pad_after);
        char landed[4];
        pad_label(unsigned(edit.pad), landed);
        if (replaced) undo_notice(ui::Icon::Check, std::string(landed) + " \xc2\xb7 pad reset", UiState::NoticeUndo::Changed);
        else if (!(stock_record() && edit.what.rfind("Recall to", 0) == 0)) // the stock app's Recall said so as it began
            notice(glyph, said);
        if (was.land == 1) send_pad(was.track, unsigned(edit.pad));
        edits.push(std::move(edit));
    }
}

// Sample Record's take: onto its pad, and the pads cut during it each from
// their cut (pulled onto the strongest hit up to 50 ms before the tap, then
// with Zero Snap onto a zero crossing) to the next. One undo, which puts every pad it filled back as it was.
void Context::take_landed(unsigned t, unsigned kit, unsigned slot, const LoadedSample& loaded) {
    close_gesture(); // a pot's turns came before the take
    auto& track = project.tracks[t % track_count];
    std::array<uint32_t, UiState::rec_chop_capacity> at {};
    unsigned cuts = ui.rec_track == t ? ui.rec_chops : 0;
    for (unsigned n = 0; n < cuts; ++n) {
        at[n] = std::min(snap_to_hit(ui.rec_chop_at[n], loaded.hits, loaded.hit_count), loaded.frames ? loaded.frames - 1 : 0);
        if (ui.settings.zero_snap && library) at[n] = library->zero_crossing(slot, at[n]); // Chop's Zero Snap
    }
    Edit edit;
    edit.track = uint8_t(t % track_count);
    edit.what = pad_text("Take on", kit);
    bool replaced = false; // a pad that had a sound, its settings now the defaults: said
    auto place = [&](unsigned pad, uint32_t start, uint32_t end) {
        pad %= sampler_pads;
        edit.pads_before.emplace_back(uint8_t(pad), pad_state(track, pad));
        auto& sound = track.pads[pad];
        if (sound.used()) replaced = true;
        if (stock_record()) { // the stock app's take keeps the pad's values (an empty pad its instrument's); a cut take's pads in mute group 1
            PadSound kept = sound.used() ? sound : empty_pad(t, pad);
            kept.sample = uint16_t(slot); kept.start = start; kept.end = end; kept.loop_start = start;
            if (cuts) kept.group = 1;
            sound = kept;
        } else {
            sound = PadSound {};
            sound.sample = uint16_t(slot); sound.start = start; sound.end = end;
            sound.part_moved();
        }
        send_pad(t, pad);
        edit.pads_after.emplace_back(uint8_t(pad), pad_state(track, pad));
    };
    // Cuts in the order they fall; a cut pulled onto an earlier one's place is dropped.
    std::array<unsigned, UiState::rec_chop_capacity> order {};
    for (unsigned n = 0; n < cuts; ++n) order[n] = n;
    std::sort(order.begin(), order.begin() + cuts, [&](unsigned a, unsigned b) { return at[a] < at[b]; });
    uint32_t first_cut = cuts ? at[order[0]] : 0;
    place(kit, 0, first_cut > 0 ? first_cut : 0);
    unsigned placed = 0;
    for (unsigned k = 0; k < cuts; ++k) {
        unsigned n = order[k];
        uint32_t end = k + 1 < cuts ? at[order[k + 1]] : 0;
        if (at[n] == 0 || (end && end <= at[n])) continue;
        place(ui.rec_chop_pad[n], at[n], end);
        ++placed;
    }
    track.last_pad = uint8_t(kit);
    if (ui.rec_slot == int(slot)) { ui.rec_slot = ui.rec_pad = -1; ui.rec_chops = 0; }
    edits.push(std::move(edit));
    dirty = true;
    // The stock app's Seq take made while playing: a note for its pad at the sequence's start (velocity 127, 4 ticks),
    // so it plays from the next time round; here it plays at once too, as the stock app's take is heard as it ends.
    if (stock_record() && ui.rec_cued) {
        ui.rec_cued = false;
        auto& p = patterns.at[t % track_count][track.pattern % pattern_count];
        Event e;
        e.tick = 0; e.length = 4; e.key = uint8_t(sampler_first_note + kit % sampler_pads); e.velocity = 127;
        if (p.add(e)) sync_pattern(t % track_count, track.pattern % pattern_count);
        // Heard from where the pattern is now (the take landed a moment after the loop came round): the pad's sound
        // from that far into it, through the audition voice at the pad's own values.
        const int at = host.playing() ? host.position_of(t % track_count) : -1;
        const auto& pad = track.pads[kit % sampler_pads];
        if (at >= 0 && host.tempo_now()) {
            const double frames = double(at) * double(dsp::model_rate) * 60.0 / (host.tempo_now() / 10.0) / ticks_per_quarter;
            const uint32_t end = pad.end ? pad.end : loaded.frames;
            const uint32_t from = pad.start + uint32_t(frames);
            if (from < end) {
                Command a {Command::Type::Audition, uint8_t(t % track_count), 0, uint16_t(kit % sampler_pads + 1), 127};
                a.pad.sample = uint16_t(slot); a.pad.start = from; a.pad.end = pad.end; a.pad.level = 100;
                send(a);
            }
        }
        return;
    }
    if (stock_record()) return; // the stock app shows nothing
    char label[4];
    pad_label(kit, label);
    if (replaced) undo_notice(ui::Icon::Check, std::string(label) + " \xc2\xb7 pad reset", UiState::NoticeUndo::Changed); // Undo brings them back
    else notice(ui::Icon::Check, std::string(label) + (placed ? " \xc2\xb7 " + std::to_string(placed) + (placed == 1 ? " cut" : " cuts") : std::string()));
}

void Context::preview_cursor() {
    if (!library) return;
    auto files = library->files();
    const SampleFile* file = ui.files_cursor < files.size() ? &files[ui.files_cursor] : nullptr;
    std::string path = ui.settings.preview && file &&!file->folder && (!file->bank || file->kit) && !file->midi ? file->path : std::string(); // a MIDI file has no sound to preview
    stop_preview(); // what played stops as the cursor moves on
    library->preview(path);
}

void Context::stop_preview() {
    if (previewing < 0) return;
    Command stop {Command::Type::Audition, uint8_t(previewing)};
    stop.pad.sample = no_sample;
    send(stop);
    previewing = -1;
}

namespace {
// What the trim sheet takes: a file of audio of its own, not a folder, a list, a kit, a bank, an instrument, an
// expansion, a MIDI file or a preset inside an .sf2.
bool trimmable(const SampleFile& f) {
    return !f.folder && !f.list && !f.bank && !f.kit && !f.instrument && !f.expansion && !f.midi && !f.presets && !part_of_file(f.path);
}
} // namespace

bool Context::browse_open(unsigned focus) {
    if (!library || ui.browse.up() || ui.page != PageId::Samples || ui.sheet_open || !track().sampled()) return false;
    const auto files = library->files();
    if (ui.files_cursor >= files.size() || !trimmable(files[ui.files_cursor])) return false;
    const auto& file = files[ui.files_cursor];
    bool had = false; // already in the project: its slot is kept when the sheet goes down
    for (const auto& ref : project.samples) had |= ref.used() && file.path == ref.path;
    const int slot = sample_slot(file.path, file.name);
    if (slot < 0) { notice(ui::Icon::Wav, "Samples full"); return false; }
    if (project.samples[size_t(slot)].instrument()) return false;
    ui.browse = BrowseTrim {};
    ui.browse.slot = int16_t(slot); ui.browse.fresh = !had; ui.browse.focus = uint8_t(focus % 2);
    ui.browse.opened_at = now ? now : 1;
    browse_path = file.path;
    browse_cursor = ui.files_cursor; browse_generation = library->generation();
    return true;
}

void Context::browse_close() {
    if (!ui.browse.up()) return;
    const unsigned slot = unsigned(ui.browse.slot) % sample_slots;
    const bool fresh = ui.browse.fresh;
    ui.browse = BrowseTrim {};
    browse_path.clear();
    stop_preview(); // what the sheet played
    if (!fresh) return;
    auto used = samples_in_use(project, edits); // the file went onto a pad, or an undo could bring it back: kept
    for (const auto& f : pending_files) if (f.slot >= 0) used[size_t(f.slot) % sample_slots] = true;
    if (ui.chop_sample < sample_slots) used[ui.chop_sample] = true;
    if (used[slot] || !project.samples[slot].used()) return;
    project.samples.edit(slot) = SampleRef {};
    if (project.chops[slot].used()) project.chops.edit(slot) = SampleChop {};
    if (library) library->load(slot, "");
}

// A kit pad while the sheet is up (issue 150): the pad is selected, as any tap selects it, so Push loads onto it (onto the
// layer in hand when Layers' LOAD opened Samples), and it plays the sheet's START to END instead of its own sound.
// Recording, 16 Levels, Note Repeat or the arp: the pad plays as always.
bool Context::browse_pad(unsigned pad, uint8_t velocity) {
    auto& t = track();
    if (!ui.browse.up() || ui.page != PageId::Samples || ui.sheet_open || t.engine != EngineKind::Sampler
        || t.levels || t.repeat || t.arp || host_recording())
        return false;
    const auto h = browse_handles(project, ui.browse);
    if (!h.frames) return false;
    t.last_pad = uint8_t(t.bank % sampler_banks * 16 + pad % 16);
    Command a {Command::Type::Audition, ui.track, 0, 0, int16_t(velocity)};
    a.pad.sample = uint16_t(ui.browse.slot); a.pad.start = h.start; a.pad.end = h.end;
    a.pad.level = stock_browser() ? stock_preview_level() : ui.settings.preview_level; // as the sheet's own audition
    send(a);
    previewing = ui.track;
    ui.browse.heard_at = 0; // a moved end due to be heard is heard here
    return true;
}

void Context::browse_erase(int handle) {
    auto& b = ui.browse;
    if (!b.up()) return;
    const FrameView was = browse_view(project, b);
    if (handle != 1) b.start = 0;
    if (handle != 0) b.end = 0;
    if (handle >= 0) b.focus = uint8_t(handle);
    browse_moved(b, project, was);
    b.heard_at = std::max<uint32_t>(1, now + chop_heard_ms);
}

// MIDI thread, from the lights' pass. The sheet goes down once its file is no longer under the cursor (the wheel,
// Minus / Plus, K1, another folder or drive), the page or the track was left, or LOAD KIT opened over it.
void Context::browse_tick(uint32_t ms) {
    auto& b = ui.browse;
    if (!b.up()) return;
    bool here = library && ui.page == PageId::Samples && track().sampled() && !ui.sheet_open;
    if (here && (ui.files_cursor != browse_cursor || library->generation() != browse_generation)) {
        const auto files = library->files();
        here = ui.files_cursor < files.size() && files[ui.files_cursor].path == browse_path;
        browse_cursor = ui.files_cursor; browse_generation = library->generation();
    }
    if (!here) { browse_close(); return; }
    if (!b.heard_at || int32_t(ms - b.heard_at) < 0) return;
    b.heard_at = 0;
    const auto h = browse_handles(project, b);
    if (!ui.settings.preview || !h.frames) return; // B3 off: nothing heard
    const auto [from, to] = browse_heard(h, b.focus);
    Command a {Command::Type::Audition, ui.track, 0, 0, int16_t(stock_browser() ? 127 : ui.audition_velocity)};
    a.pad.sample = uint16_t(b.slot); a.pad.start = from; a.pad.end = to;
    a.pad.level = stock_browser() ? stock_preview_level() : ui.settings.preview_level; // the fader's, on Samples
    send(a);
    previewing = ui.track;
}

uint8_t Context::stock_preview_level() const {
    const double v = ui.preview_volume < 0 ? 0.7079457843841379 : ui.preview_volume / 100.0;
    const double kit = kit_fraction(project.tracks[ui.track % track_count]);
    return level_of_volume(std::min(1.0, kit > 0 ? v / std::sqrt(kit) : v)); // the kit's straight gain taken back out
}

void Context::browser_tick() {
    if (!library) return;
    bool here = ui.page == PageId::Samples && track().sampled(); // a kit's browser or a keygroup's
    auto folder = library->folder();
    if (folder != files_folder_seen) { // a new folder: the cursor on the one it came out of, else the top
        files_folder_seen = folder;
        ui.files_cursor = uint16_t(files_row_wanted >= 0 ? files_row_wanted : std::max(library->came_from(), 0)); // B2's drive: its row
        files_row_wanted = -1;
        ui.files_drive = uint8_t(library->drive());
        if (here && ui.settings.preview) preview_cursor();
    }
    if (here && (ui.files_cursor != audio_cursor || library->generation() != audio_generation)) { // the trim sheet's cards
        audio_cursor = ui.files_cursor; audio_generation = library->generation();
        const auto files = library->files();
        ui.files_audio = ui.files_cursor < files.size() && trimmable(files[ui.files_cursor]);
    }
    if (!here && previewing >= 0) { // away from the browser: what it played stops (B3 stays as it was)
        stop_preview();
        library->preview("");
    }
    unsigned arrived = library->previews();
    if (arrived == previews_seen) return;
    previews_seen = arrived;
    auto files = library->files();
    if (!here || !ui.settings.preview || ui.files_cursor >= files.size() || files[ui.files_cursor].path != library->previewed()) return;
    Command a {Command::Type::Audition, ui.track, 0, 0, int16_t(stock_browser() ? 127 : ui.audition_velocity)};
    a.pad.sample = uint16_t(preview_slot); a.pad.start = 0; a.pad.end = 0;
    a.pad.level = stock_browser() ? stock_preview_level() : ui.settings.preview_level; // the fader's, on Samples
    send(a);
    previewing = ui.track;
}

} // namespace melodee
