// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Project page's jobs from the MPC's project page (parity phase 10):
// New project asks first (B3 DO IT, B1 CANCEL), and Load Kit takes another
// project's kit (pads, samples, their effects; no patterns) onto the
// selected track as one undo; a bank file loads into one bank of it. Push on an MPC kit in the browser
// asks first (the LOAD KIT sheet): which of its filled banks go into which of the track's banks, or all of it;
// so does a bank file of several banks.
#include "melodee/shell/app_profile.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/audio_tracks.h"
#include "melodee/shell/card_access.h"
#include "melodee/model/kit_effects.h"
#include "melodee/shell/context.h"
#include "melodee/shell/lesson.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/project_kits.h"
#include "melodee/shell/project_samples.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/track_copy.h"
#include <cstdio>
#include <filesystem>
#include <memory>

namespace melodee {

void Context::ask_new_project() {
    // Asked once no save of the open project is on its way (shell/ask.h leave_saved(), fix round 1), the target as
    // things are then: 0 nothing unsaved, 1 saved first, 2 never saved, 3 left as last saved (Autosave Off, issue 18:
    // a project with a file is not saved first either).
    HeldLeave leave;
    leave.kind = UiState::Ask::NewProject;
    leave.asks = HeldLeave::Asks::Always;
    leave_saved(*this, leave);
}

bool Context::start_new_project(bool kit, bool save) {
    if (save) { // saved first: the new project once the file is written (task 8F); late or refused, asked again
        HeldLeave leave;
        leave.kind = UiState::Ask::NewProject;
        leave.kit = kit;
        if (!leave_saved(*this, leave)) return false;
    }
    if (app_profile().stock_projects && app_profile().blank_project && store) { // the MPC's blank project, unsaved (app_profile.h)
        store->new_stock();
        notice(ui::Icon::Check, "New project");
        return true;
    }
    // KIT: the MPC's factory kit on track 1 (shell/lesson.h), onto an empty kit while it loads. Not there (another
    // firmware): no tracks, as NEW.
    const bool factory = kit && store && std::filesystem::exists(factory_kit_path);
    new_project(factory);
    notice(ui::Icon::Check, "New project");
    if (factory) { open(PageId::Stage); load_kit_file(factory_kit_path, factory_kit_name); return true; }
    offer_new_track(*this); // no tracks: the track types on track 1 at once
    return true;
}

// The name is not used: load_kit() names the kit by its file. The header's job pill shows the load while it runs
// (Context::job_tick).
void Context::load_kit_file(const std::string& path, const std::string&, bool ask) {
    if (!store) return;
    kit_from = path;
    kit_ask = ask;
    kit_held.reset();
    store->load(path); // lands in load_kit() instead of switching (shell/lights.cpp)
}

namespace {
// A kit with no pad filled: LOAD KIT has nothing there to replace, so its sheet opens on WHOLE KIT, and not at all for a
// kit of one filled bank (D10-B; issue 181).
bool kit_empty(const Track& t) {
    for (auto n : kit_bank_pads(t)) if (n) return false;
    return true;
}
unsigned filled_banks(const Track& t) {
    unsigned count = 0;
    for (auto n : kit_bank_pads(t)) count += n > 0;
    return count;
}
constexpr uint8_t whole_kit_card = 1; // LOAD KIT's cards: LOAD, WHOLE KIT, then the banks (pages/samples_page.cpp)
// Every pad of the kit on `track`.
KitEffects whole_kit_effects(const Project& from, unsigned track) { return kit_effects(from, track, KitPads {}.set()); }
KitPads bank_mask(unsigned bank) {
    KitPads pads;
    for (unsigned k = 0; k < bank_pads; ++k) pads.set((bank % sampler_banks) * bank_pads + k);
    return pads;
}

// Issue 109: the buses and submixes a kit's pads use, placed in the project as part of the edit that loads it
// (model/kit_effects.h). Made once the pads are in `into`, numbered as where they come from.
class KitEffectsLoad {
public:
    KitEffectsLoad(Context& c, Track& into, const KitPads& loaded) : c(c), into(into), loaded(loaded), waiting(loaded) {
        was.buses = c.project.buses; was.subs = c.project.subs;
    }
    void put(const KitEffects& from, const KitPads& pads) {
        const KitPads now = pads & loaded;
        auto placed = place_kit_effects(from, c.project, c.patterns, c.ui.track, into, now, waiting);
        waiting &= ~now;
        dry += placed.dry; lost += from.lost; changed |= placed.changed;
    }
    // Kept in `edit` and told to the audio thread; before the track is, so that its pads find them there.
    void finish(Edit& edit) {
        if (!changed) return;
        edit.effects_after = std::make_unique<MixEffects>(MixEffects {c.project.buses, c.project.subs});
        edit.effects_before = std::make_unique<MixEffects>(was);
        c.project.buses = was.buses; c.project.subs = was.subs; // restore_effects() sends what differs
        c.restore_effects(*edit.effects_after);
    }
    // The notice of a load that left something out: false when it left nothing.
    bool said() const {
        if (dry) c.notice(ui::Icon::Ban, std::to_string(dry) + (dry == 1 ? " pad dry" : " pads dry")); // no free bus or submix
        else if (lost) c.notice(ui::Icon::PlugBroken, "Plug-ins left out");
        return dry || lost;
    }
private:
    Context& c;
    Track& into;
    KitPads loaded, waiting;
    MixEffects was;
    unsigned dry = 0, lost = 0;
    bool changed = false;
};
} // namespace

// A kit or a bank file names its samples where they were when it was saved, often in another project's samples folder,
// which is renamed, moved and deleted with that project. Every missing file of the project is asked for, not the kit's
// alone: a new search ends the one still running (ProjectStore::start_relink()). Not under stock_projects, as on opening.
void Context::find_kit_samples() {
    if (!store || app_profile().stock_projects) return;
    if (auto missing = missing_samples(project); !missing.empty()) store->relink(project_path, std::move(missing));
}

void Context::load_kit(const Project& from, const std::string& name, bool effects) {
    int k = kit_track(from);
    if (k < 0) { notice(ui::Icon::Ban, "No kit \xc2\xb7 " + notice_name(name)); return; }
    if (ui.recording) { notice(ui::Icon::Ban, "Not in take"); return; }
    if (kit_ask && track().engine == EngineKind::Sampler && kit_empty(track()) && filled_banks(from.tracks[unsigned(k)]) < 2) kit_ask = false; // one bank onto an empty kit: as WHOLE KIT
    if (kit_ask && track().engine == EngineKind::Sampler) { // the LOAD KIT sheet: its filled banks, the bank in view gets the first
        kit_ask = false;
        kit_held = std::make_unique<Project>(from);
        banks_held.reset();
        auto& sheet = ui.kit_sheet;
        sheet = UiState::KitSheet {};
        std::snprintf(sheet.name, sizeof(sheet.name), "%s", name.c_str());
        sheet.pads = kit_bank_pads(from.tracks[unsigned(k)]);
        for (unsigned b = 0; b < sampler_banks; ++b)
            if (sheet.pads[b]) { sheet.into[track().bank % sampler_banks] = int8_t(b); break; }
        sheet.carries = whole_kit_effects(from, unsigned(k)).any();
        ui.sheet_open = true;
        ui.sheet_row = kit_empty(track()) ? whole_kit_card : 0; // else LOAD
        return;
    }
    kit_ask = false;
    std::string what = "Load kit " + notice_name(name); // the History's row and Undo's notice: the name one word
    Edit edit = begin_edit(what.c_str(), ui.track, -1, false);
    edit.motion_before.reset(); // the kit brings no motion
    edit.track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    auto next = std::make_unique<TrackState>(*edit.track_before);
    bool gone = false; // a file of its is not where it names it
    auto result = import_kit(from, unsigned(k), next->track, [&](const SampleRef& ref) { gone |= sample_missing(ref); return sample_slot(ref.path, ref.name); });
    KitEffectsLoad fx(*this, next->track, result.loaded);
    if (effects) fx.put(whole_kit_effects(from, unsigned(k)), result.loaded);
    fx.finish(edit);
    restore_track(*this, ui.track, *next);
    edit.track_after = std::move(next);
    edits.push(std::move(edit));
    if (result.missing) notice(ui::Icon::Wav, std::to_string(result.missing) + " pads skipped"); // no sample slot for them
    else if (!fx.said()) notice(ui::Icon::Folder, notice_name(name));
    if (gone) find_kit_samples();
    if (ui.page == PageId::Project) open(PageId::Stage); // the kit's sound (Sample held shows its pads)
}

// LOAD on the LOAD KIT sheet: each bank of the track given one of the kit's gets that bank's filled pads, as one undo;
// a bank file's banks replace theirs whole, as Load Bank does. `whole`: WHOLE KIT of a bank file, each of its banks
// into the bank it was saved from and the track's other banks emptied.
void Context::load_kit_banks(bool whole) {
    ui.sheet_open = false;
    std::unique_ptr<Project> from = std::move(kit_held);
    std::unique_ptr<BankSet> set = std::move(banks_held);
    auto into = ui.kit_sheet.into;
    if (whole) for (unsigned b = 0; b < sampler_banks; ++b) into[b] = ui.kit_sheet.pads[b] ? int8_t(b) : int8_t(-1);
    const std::string name = ui.kit_sheet.name;
    int k = from ? kit_track(*from) : -1;
    if (k < 0 && !set) return;
    if (track().engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (ui.recording) { notice(ui::Icon::Ban, "Not in take"); return; }
    unsigned banks = 0, last = 0;
    for (unsigned b = 0; b < sampler_banks; ++b) if (into[b] >= 0) { ++banks; last = b; }
    if (!banks) return;
    const std::string loaded = banks == 1 ? std::string("Bank ") + char('A' + last) : std::to_string(banks) + " banks";
    const std::string what = "Load " + loaded; // the History's row and Undo's notice, as Load Bank names its own
    Edit edit = begin_edit(what.c_str(), ui.track, -1, false);
    edit.motion_before.reset(); // a kit brings no motion
    edit.track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    auto next = std::make_unique<TrackState>(*edit.track_before);
    KitImport result;
    bool gone = false; // a file of its is not where it names it
    auto slot_for = [&](const SampleRef& ref) { gone |= sample_missing(ref); return sample_slot(ref.path, ref.name); };
    if (set) result = import_banks(*set, into, whole, next->track, slot_for);
    else for (unsigned b = 0; b < sampler_banks; ++b) {
        if (into[b] < 0) continue;
        auto r = import_kit_bank(*from, unsigned(k), unsigned(into[b]), b, next->track, slot_for);
        result.pads += r.pads; result.missing += r.missing; result.loaded |= r.loaded;
    }
    KitEffectsLoad fx(*this, next->track, result.loaded);
    if (ui.kit_sheet.effects) for (unsigned b = 0; b < sampler_banks; ++b) { // each bank what its own pads use
        if (into[b] < 0) continue;
        if (set) for (const auto& e : set->banks) { if (e.from == into[b]) { fx.put(e.bank.effects, bank_mask(b)); break; } }
        else fx.put(kit_effects(*from, unsigned(k), bank_mask(unsigned(into[b]))), bank_mask(b));
    }
    fx.finish(edit);
    next->track.bank = uint8_t(last); // the pads play the bank loaded last
    restore_track(*this, ui.track, *next);
    edit.track_after = std::move(next);
    edits.push(std::move(edit));
    dirty = true;
    if (result.missing) notice(ui::Icon::Wav, std::to_string(result.missing) + " pads skipped"); // no sample slot for them
    else if (!fx.said()) notice(ui::Icon::Folder, loaded + " \xc2\xb7 " + notice_name(name));
    if (gone) find_kit_samples();
}

// A bank's card on the LOAD KIT sheet: the kit's next filled bank into it, after the last one none.
void Context::kit_sheet_step(unsigned bank) {
    auto& sheet = ui.kit_sheet;
    bank %= sampler_banks;
    for (int b = sheet.into[bank] + 1; b < int(sampler_banks); ++b)
        if (sheet.pads[unsigned(b)]) { sheet.into[bank] = int8_t(b); return; }
    sheet.into[bank] = -1;
}

// A kit bank file (Push on one in the Samples browser): read on the service
// thread, then into the bank in view of the selected kit (files_landed()).
// The name is not used: files_landed() names the bank by its file. The header's job pill shows the read while it runs
// (Context::job_tick).
void Context::load_bank_file(const std::string& path, const std::string&) {
    if (!library) return;
    if (track().engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    bank_from = path;
    library->read_bank(path);
}

// A bank file of several banks (Save Bank's SAVE with banks picked): the LOAD KIT sheet, each of its banks going into
// the bank it was saved from, as WHOLE KIT would put them. On an empty kit it opens on WHOLE KIT (issue 181).
void Context::load_bank_set(std::unique_ptr<BankSet> set, const std::string& name) {
    if (track().engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (ui.recording) { notice(ui::Icon::Ban, "Not in take"); return; }
    kit_held.reset();
    auto& sheet = ui.kit_sheet;
    sheet = UiState::KitSheet {};
    std::snprintf(sheet.name, sizeof(sheet.name), "%s", name.c_str());
    sheet.pads = bank_set_pads(*set);
    for (unsigned b = 0; b < sampler_banks; ++b) if (sheet.pads[b]) sheet.into[b] = int8_t(b);
    for (const auto& e : set->banks) sheet.carries |= e.bank.effects.any();
    banks_held = std::move(set);
    ui.sheet_open = true;
    ui.sheet_row = kit_empty(track()) ? whole_kit_card : 0; // else LOAD
}

void Context::load_bank(const BankFile& bank, const std::string& name, unsigned into, unsigned missing) {
    auto& t = track();
    if (t.engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (ui.recording) { notice(ui::Icon::Ban, "Not in take"); return; }
    into %= sampler_banks;
    std::string bank_name = std::string("Bank ") + char('A' + into), what = "Load " + bank_name; // the History's row and Undo's notice
    Edit edit = begin_edit(what.c_str(), ui.track, -1, false);
    edit.motion_before.reset(); // a bank brings no motion
    edit.track_before = std::make_unique<TrackState>(track_state(*this, ui.track));
    auto next = std::make_unique<TrackState>(*edit.track_before);
    bool gone = false; // a file of its is not where it names it
    auto result = import_bank(bank, into, next->track, [&](const SampleRef& ref) { gone |= sample_missing(ref); return sample_slot(ref.path, ref.name); });
    result.missing += missing;
    KitEffectsLoad fx(*this, next->track, result.loaded);
    fx.put(bank.effects, result.loaded);
    fx.finish(edit);
    restore_track(*this, ui.track, *next);
    edit.track_after = std::move(next);
    edits.push(std::move(edit));
    dirty = true;
    if (result.missing) notice(ui::Icon::Wav, std::to_string(result.missing) + " pads skipped"); // no sample slot for them, or no file
    else if (!fx.said()) notice(ui::Icon::Folder, bank_name + " \xc2\xb7 " + notice_name(name));
    if (gone) find_kit_samples();
}

// SD card access (parity phase 10b): the service thread lends the card; the
// page shows how it goes and owns the controls until it is back.
void Context::card_access() {
    if (!card || card_away(ui.card)) return;
    ui.sheet_open = false; ui.move_open = false;
    if (card_hold != CardHold::None) { open(PageId::CardAccess); return; } // asked already
    if (audio_take_track >= 0 || (audio_tracks && audio_tracks->writing()) || (printer && printer->busy()) || latest_save_out()) {
        notice(ui::Icon::Ban, "Still writing"); // a take, a print or the project on its way to the card
        return;
    }
    card_hold = CardHold::PuttingDown;
    card_hold_since = now;
    card_unsent_takes = card_unsent_prints = 0;
    for (unsigned t = 0; t < track_count; ++t) {
        ++audio_serial[t]; // a pack still being made is dropped as it comes
        if (!audio_sent[t].empty()) card_unsent_takes |= 1u << t;
        if (frozen(t)) { card_unsent_prints |= 1u << t; refreeze(t); } // made again from print_tick(), once the card is back
    }
    open(PageId::CardAccess);
    card_tick();
}

void Context::card_tick() {
    if (card_hold == CardHold::None || !card) return;
    if (card_hold == CardHold::Asked) {
        if (card->answers.load() != card_answers) card_take_up();
        return;
    }
    if (ui.page != PageId::CardAccess) { card_take_up(); return; } // B1 before it was asked for: called off
    auto put_down = [&](uint32_t& tracks, Command::Type type) {
        for (unsigned t = 0; t < track_count; ++t) {
            Command c {type, uint8_t(t)}; // none: what it plays fades out and comes back to be freed
            if (type == Command::Type::AudioRegions) c.audio = nullptr;
            else c.freeze = nullptr;
            if (((tracks >> t) & 1) && host.send(c)) tracks &= ~(1u << t);
        }
    };
    put_down(card_unsent_takes, Command::Type::AudioRegions);
    put_down(card_unsent_prints, Command::Type::Freeze);
    const bool holding = card_unsent_takes || card_unsent_prints || (audio_tracks && audio_tracks->holding()) || (printer && printer->holding());
    if (holding && now - card_hold_since < 3000) return; // past that the unmount itself says whether the card is in use
    card_answers = card->answers.load();
    card_hold = CardHold::Asked;
    card->request.store(uint8_t(CardRequest::Lend));
}

void Context::card_take_up() {
    card_hold = CardHold::None;
    audio_stale = 0xffff; // sync_audio() and print_tick() make them, as for a project just opened
}

} // namespace melodee
