// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/sample_mode.h"
#include "melodee/shell/pad_tuner.h"
#include "melodee/shell/features.h"
#include "melodee/shell/progression_jobs.h"
#include "melodee/engine/sampler.h"
#include "melodee/model/scales.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/stock_chop.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace melodee {
namespace {

// The last pad, when the track is a kit and the pad holds a sample; else says why.
PadSound* kit_pad(Context& c) {
    if (c.track().engine != EngineKind::Sampler || !c.pad().used()) { c.notice(ui::Icon::Ban, "No sample"); return nullptr; }
    return &c.pad();
}

// A 16 Levels type's glyph, for its notice ("16 Levels · Scale").
ui::Icon levels_glyph(LevelsKind kind) {
    switch (kind) {
    case LevelsKind::Velocity: return ui::Icon::Velocity;
    case LevelsKind::Scale: return ui::Icon::Scale;
    case LevelsKind::Tune: return ui::Icon::Chromatic;
    case LevelsKind::Filter: return ui::Icon::Tone;
    case LevelsKind::Chords: return ui::Icon::Chord;
    case LevelsKind::Zones: return ui::Icon::Keyboard;
    default: return ui::Icon::Pads;
    }
}

// 16 Levels on with its type: "16 Levels · Scale", the stock app's words "16 Levels: Scale" (Purist's pop-up).
void levels_notice(Context& c, LevelsKind kind) {
    const char* name = levels_kind_name(kind);
    c.notice(levels_glyph(kind), std::string("16 Levels \xc2\xb7 ") + name, std::string("16 Levels: ") + name);
}

// Sample alone: Stage, the selected track's sound, from any page; on Stage, home (B1's first page; hubs plan R-a).
void open_sample_page(Context& c) {
    auto& ui = c.ui;
    if (ui.page == PageId::Stage) { if (c.track().used()) stage_go(ui, 0, 0); return; }
    c.open(PageId::Stage);
}
} // namespace

void sample_button(Context& c, bool pressed) {
    auto& ui = c.ui;
    if (pressed) {
        if (ui.shift) { // Input Config, as printed; again closes it (T-a). Melodee's is on Record (R8-A)
            ui.shift_used = true; ui.sample_held = false;
            const PageId input = stock_record() ? PageId::InputConfig : PageId::Record;
            if (ui.page == input) { if (!stock_record()) c.back(); } // the stock app's stays
            else c.open(input);
            return;
        }
        ui.sample_held = true; ui.sample_used = false; ui.sample_down = c.now;
        return;
    }
    // A tap opens; a hold that showed its sheet and did nothing is only a look.
    if (ui.sample_held && !ui.sample_used && c.now - ui.sample_down < sample_sheet_ms) open_sample_page(c);
    ui.sample_held = false;
    prog_store_back(c); // a chord stored on Keys and no pad picked for it: none
}

bool sample_key(Context& c, unsigned key) {
    auto& ui = c.ui;
    if (!ui.sample_held || ui.shift) return false;
    ui.sample_used = true; // its release opens nothing more
    if (ui.prog_storing) { if (key == 0) prog_store_back(c); return true; } // Keys storing a chord: B1 BACK
    if (key == 1 && prog_can_store(c)) { prog_store_begin(c); return true; } // pads held on Keys: B2 STORE
    const auto& t = c.track();
    if (!t.used()) { c.open(PageId::Stage); return true; } // an empty track: what it becomes
    if (stage_opens_edit(t, key)) { c.open(PageId::Edit); return true; } // a MIDI track's B3 EDIT
    if (!stage_has(stage_table(t.engine), key)) return true;
    if (ui.page != PageId::Stage) {
        c.open(PageId::Stage);
        if (stage_at(ui, t, stage_skip(c.project, ui, t)).group != key % 3) stage_go(ui, key % 3, 0); // the section's first page; its own, kept, when it was the one open
        return true;
    }
    stage_press(ui, t, key, stage_skip(c.project, ui, t));
    return true;
}

bool sample_pad(Context& c, unsigned pad) {
    auto& t = c.track();
    if (!c.ui.sample_held || t.engine != EngineKind::Sampler || t.levels) return false;
    unsigned kit = t.bank % sampler_banks * 16 + pad % 16;
    t.last_pad = uint8_t(kit);
    c.ui.sample_used = true;
    c.notice(ui::Icon::Pads, pad_text("Picked", kit));
    return true;
}

void loop_button(Context& c) {
    if (c.track().engine != EngineKind::Sampler) { c.notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (c.ui.shift) c.toggle_reverse();
    else c.toggle_loop();
}

// Chop: the last pad's region cut into slices (between its start and end, as
// the MPC chops); the slices stay while the same region comes back. Chop again
// goes back to Trim, as on the MPC.
// The stock app's Chop opening on a pad of an MPC project (stock_sample_mode; PadSound::stock_chop, its chopProperties):
// slices in the sample's file are shown as they are, the type the pad gives (Regions with its count, Threshold with its
// threshold, Manual); with none, it cuts by the pad's type, Manual (the blank's) and none as Threshold at its threshold
// (1.4.0.8, the stock run of sample-purist's reference/session-1/FINDINGS.md). A pad with no chopProperties read: as
// Melodee has it.
static void stock_chop_of_pad(Context& c, bool sliced) {
    if (!stock_sample_mode()) return;
    const auto& pad = c.pad();
    if (pad.stock_chop == PadSound::no_stock_chop) return;
    auto& ui = c.ui;
    const unsigned mode = pad.stock_chop;
    if (mode == 2) { ui.chop_mode = ChopMode::Regions; ui.chop_amount[size_t(ChopMode::Regions)] = pad.stock_regions; }
    else if (mode == 1 || !sliced) { ui.chop_mode = ChopMode::Threshold; ui.chop_amount[size_t(ChopMode::Threshold)] = pad.stock_threshold; }
    else ui.chop_mode = ChopMode::Manual;
}

void chop_button(Context& c) {
    auto& ui = c.ui;
    if (ui.shift) { c.toggle_note_on(); return; } // Note On, as printed
    if (ui.page == PageId::Chop) { // Erase + Chop: every cut out (one undo step); else back to Trim
        if (ui.erase && ui.slices.count > 1) c.chop_change(0, [&c] { c.chop_clear(); }); // slice hits on any slice: said or asked first (issue 24, chop_change)
        else { ui.chop_held = false; c.open(PageId::Trim); }
        return;
    }
    // The stock app's Chop mode (stock_sample_mode), on another Sample mode page: Chop ends it, the page stays.
    if (ui.chop_held && ui.page == PageId::Stage) { ui.chop_held = false; return; }
    if (!kit_pad(c)) return; // a pad with no sample, or a track that is not a kit: "No sample"
    if (c.refuse_instrument()) return;
    const auto& pad = c.pad();
    bool fresh = c.chop_dropped == pad.sample; // CANCEL left the chop Chop made on opening: still not the file's
    if (ui.chop_sample != pad.sample || ui.chop_from != pad.start || ui.chop_to != pad.end) {
        c.keep_chop(); // the slices left into their sample's WAV file, if they changed (not a chop CANCEL left out)
        ui.chop_sample = pad.sample; ui.chop_from = pad.start; ui.chop_to = pad.end;
        ui.chop_slice = 0; ui.chop_zoom = 0; ui.chop_zoom_auto = false; ui.chop_focus = 0; ui.chop_fine = false; ui.chop_view = {}; ui.chop_heard_at = 0;
        ui.chop_hand.clear(); ui.slices.reverse = {}; // another region: none of the last one's hand cuts or reversed slices
        fresh = !c.restore_chop();
        if (fresh) { // as it was left, else cut afresh by the type picked last
            ui.chop_mode = ChopMode(ui.settings.chop_mode % unsigned(ChopMode::Count));
            if (stock_sample_mode()) ui.chop_mode = stock_chop_mode(stock_chop_type(ui.chop_mode, ui.chop_amount[size_t(ChopMode::Regions)]));
            stock_chop_of_pad(c, false);
            c.rechop();
        } else stock_chop_of_pad(c, true);
    }
    c.chop_dropped = no_sample; // from here on, kept as any chop
    ui.chop_rechop_ok = false; // a new visit: a change under slice hits asks again (issue 24)
    ui.chop_held = stock_sample_mode(); // the stock app's Chop mode: on until Chop again or another mode
    c.open(PageId::Chop);
    c.chop_visit.fresh = fresh; // B1 CANCEL: a chop made here goes into no file
}

// The stock app's 16 Levels on the kit (app_profile stock_levels): its type, the settings' scale and origin pad.
void stock_levels_apply(Context& c) {
    auto& t = c.track();
    t.levels_kind = c.ui.stock_levels_kind;
    t.levels_scale = uint8_t(c.ui.settings.stock_levels_scale % stock_scales().size());
    t.levels_origin = uint8_t(c.ui.settings.stock_levels_origin % 16);
}

namespace {
// "Velocity", "Filter", "Tune: Major": what the stock app's pop-up says of the type.
std::string stock_levels_name(const Context& c) {
    const auto kind = LevelsKind(c.ui.stock_levels_kind);
    if (kind != LevelsKind::Tune) return levels_kind_name(kind);
    return std::string("Tune: ") + stock_scales()[c.ui.settings.stock_levels_scale % stock_scales().size()].name;
}

void stock_levels_button(Context& c) {
    auto& t = c.track();
    auto& ui = c.ui;
    if (t.engine != EngineKind::Sampler) return;
    if (ui.shift) { // the type: Velocity, Filter, Tune, round again; 16 Levels stays on or off
        const auto kind = LevelsKind(ui.stock_levels_kind);
        ui.stock_levels_kind = uint8_t(kind == LevelsKind::Velocity ? LevelsKind::Filter : kind == LevelsKind::Filter ? LevelsKind::Tune : LevelsKind::Velocity);
        if (t.levels) stock_levels_apply(c);
        ui.levels_hit = -1;
        c.notice(levels_glyph(LevelsKind(ui.stock_levels_kind)), std::string("16 Levels \xc2\xb7 ") + levels_kind_name(LevelsKind(ui.stock_levels_kind)),
                 "16 Levels: " + stock_levels_name(c)); // the stock app's pop-up
        return;
    }
    ui.levels_hit = -1;
    if (t.levels) { t.levels = false; return; } // a tap: off, the page as it is, no pop-up
    t.levels = true;
    t.levels_pad = t.last_pad;
    stock_levels_apply(c);
}
} // namespace

void stock_levels_held_end(Context& c) {
    auto& t = c.track();
    if (t.engine != EngineKind::Sampler) return;
    c.ui.stock_levels_kind = uint8_t(LevelsKind::Tune); // held: the scale's, so Tune
    if (!t.levels) { t.levels = true; t.levels_pad = t.last_pad; }
    stock_levels_apply(c);
}

void stock_levels_scale_step(Context& c, int way) {
    auto& s = c.ui.settings;
    const int count = int(stock_scales().size());
    s.stock_levels_scale = uint8_t(((int(s.stock_levels_scale) + (way < 0 ? -1 : 1)) % count + count) % count);
    c.settings_save_at = std::max<uint32_t>(c.now, 1) + 1000; // into the stock app's settings file, in place
    c.ui.stock_levels_kind = uint8_t(LevelsKind::Tune);
    if (c.track().levels) stock_levels_apply(c);
}

void levels_button(Context& c) {
    if (stock_levels()) { stock_levels_button(c); return; }
    auto& t = c.track();
    auto& ui = c.ui;
    bool kit = t.engine == EngineKind::Sampler;
    if (!t.used() && !ui.shift) { c.notice(ui::Icon::Ban, "Empty track", "16 Levels: an empty track"); return; }
    if (ui.shift) { // the type: Melodee's Scale first (the most played), Tune, Zones (an instrument's pad), Velocity, Filter (kit pads), Chords
        static const LevelsKind kit_order[] {LevelsKind::Scale, LevelsKind::Tune, LevelsKind::Velocity, LevelsKind::Filter, LevelsKind::Chords};
        static const LevelsKind instrument_order[] {LevelsKind::Scale, LevelsKind::Tune, LevelsKind::Zones, LevelsKind::Velocity, LevelsKind::Filter, LevelsKind::Chords};
        static const LevelsKind synth_order[] {LevelsKind::Scale, LevelsKind::Tune, LevelsKind::Velocity, LevelsKind::Chords};
        static const LevelsKind empty_order[] {LevelsKind::Scale};
        static const LevelsKind drum_order[] {LevelsKind::Velocity}; // Drums pads: another pitch is another drum
        bool drums = drum_pads(t);
        if (kit && !t.levels) t.levels_pad = t.last_pad; // the pad 16 Levels opens on decides Zones
        bool instrument = kit && levels_instrument(c.project, t);
        const LevelsKind* order = !t.used() ? empty_order : instrument ? instrument_order : kit ? kit_order : drums ? drum_order : synth_order;
        unsigned count = !t.used() ? 1 : instrument ? 6 : kit ? 5 : drums ? 1 : 4, at = 0;
        for (unsigned n = 0; n < count; ++n) if (unsigned(order[n]) == t.levels_kind) at = n;
        t.levels_kind = uint8_t(order[(at + 1) % count]);
        ui.levels_hit = -1;
        levels_notice(c, LevelsKind(t.levels_kind));
        return;
    }
    ui.levels_hit = -1;
    if (t.levels) { t.levels = false; c.notice(ui::Icon::Power, "16 Levels off", "16 Levels off"); return; } // the page stays as it is
    // A kit: its last pad on all sixteen; a synth: its last note.
    if (!kit && t.levels_kind == unsigned(LevelsKind::Filter)) t.levels_kind = uint8_t(LevelsKind::Velocity);
    if (drum_pads(t)) t.levels_kind = uint8_t(LevelsKind::Velocity);
    t.levels = true;
    if (kit) t.levels_pad = t.last_pad;
    if (kit) t.levels_kind = uint8_t(levels_opening(c.project, t)); // a drum instrument's pad in Zones, a plain one's not
    if (t.levels_kind == unsigned(LevelsKind::Chords) && t.prog.empty()) c.notice(ui::Icon::Ban, "No progression"); // held + the encoder picks one
    levels_notice(c, LevelsKind(t.levels_kind));
}

// − / + with 16 Levels held: Zones the next sixteen of the instrument's keys; Scale (a synth's octave, and a kit's)
// and a kit's Tune the pads an octave down or up.
void levels_nudge(Context& c, int way) {
    auto& t = c.track();
    const auto kind = LevelsKind(t.levels_kind % unsigned(LevelsKind::Count));
    const bool kit = t.engine == EngineKind::Sampler;
    const auto* instrument = kit ? levels_instrument(c.project, t) : nullptr;
    if (kind == LevelsKind::Zones && instrument) {
        const unsigned pages = zone_pages(*instrument);
        const int page = std::clamp(int(zone_page(t, pages)) + way, 0, int(pages) - 1);
        t.octave = int8_t(kit_level_octave + page);
        int last = -1;
        for (unsigned n = 0; n < 16; ++n) if (!levels_of(c.project, t, n).none) last = levels_of(c.project, t, n).shown;
        std::string keys = last >= 0 ? note_name(levels_of(c.project, t, 0).shown) + "\xe2\x80\x93" + note_name(last) : std::string("none");
        c.notice(ui::Icon::Keyboard, std::string("Pads ") + keys + (pages > 1 ? " \xc2\xb7 " + std::to_string(page + 1) + "/" + std::to_string(pages) : std::string()));
        return;
    }
    if (kind == LevelsKind::Chords) { // the chords an octave down or up (a kit's sample, a synth's notes)
        t.octave = int8_t(std::clamp(t.octave + way, kit ? kit_lowest_octave : 0, 7));
        const int octave = t.octave - 2; // 2: the progression as its file has it
        c.notice(ui::Icon::Keyboard, std::string("Octave ") + (octave > 0 ? "+" : "") + std::to_string(octave));
        return;
    }
    if (!kit && kind == LevelsKind::Scale) { // a synth: the track's octave, and the notes the pads now play
        t.octave = int8_t(std::clamp(t.octave + way, 0, 7));
        c.notice(ui::Icon::Keyboard, std::string("Pads ") + note_name(levels_of(c.project, t, 0).key) + "\xe2\x80\x93" + note_name(levels_of(c.project, t, 15).key));
        return;
    }
    if (!kit || (kind != LevelsKind::Tune && kind != LevelsKind::Scale && kind != LevelsKind::Zones)) {
        c.notice(ui::Icon::Ban, "No octave");
        return;
    }
    t.octave = int8_t(std::clamp(t.octave + way, kit_lowest_octave, kit_highest_octave));
    const int octave = t.octave - kit_level_octave;
    c.notice(ui::Icon::Keyboard, std::string("Octave ") + (octave > 0 ? "+" : "") + std::to_string(octave));
}

// Loop, for the last pad: off, on, ping-pong, Quantum and off again. On, it plays on from its loop point after its end,
// Loop Lock starting on (the loop point on the start), as on the MPC; ping-pong goes back and forth between the two;
// on Quantum its tail is held instead (shell/pad_tails.cpp). The stock app's Sample mode has off and on.
void Context::toggle_loop() {
    auto* pad = kit_pad(*this);
    if (!pad) return;
    const LoopWay was = pad->loop_way();
    const LoopWay next = was == LoopWay::Off ? LoopWay::On : stock_sample_mode() || was == LoopWay::Quantum ? LoopWay::Off
                       : was == LoopWay::On ? LoopWay::PingPong : LoopWay::Quantum;
    pad->set_loop(next);
    if (next == LoopWay::On) pad->loop_lock = true;
    send_pad(ui.track, track().last_pad);
    dirty = true;
    if (next == LoopWay::PingPong) notice(ui::Icon::Swap, "Ping-pong loop", "Ping-pong loop");
    else if (next == LoopWay::Quantum) notice(ui::Icon::Endless, "Quantum loop", "Quantum loop");
    else notice(ui::Icon::Loop, pad->loop ? "Loop on" : "Loop off", pad->loop ? "Loop on" : "Loop off");
}

void Context::toggle_note_on() {
    auto* pad = kit_pad(*this);
    if (!pad) return;
    pad->play = pad->play == PadPlay::Gate ? PadPlay::OneShot : PadPlay::Gate;
    send_pad(ui.track, track().last_pad);
    dirty = true;
    if (pad->play == PadPlay::Gate) notice(ui::Icon::Note, "Note On", "Note On");
    else notice(ui::Icon::OneShot, "One shot", "One shot");
}

void Context::toggle_loop_lock() {
    auto* pad = kit_pad(*this);
    if (!pad) return;
    if (pad->loop && pad->quantum) { notice(ui::Icon::Loop, "Loop is Quantum"); return; } // its loop point is found, not set
    if (pad->loop_lock) pad->loop_start = pad->start; // free, from where it was
    pad->loop_lock = !pad->loop_lock;
    send_pad(ui.track, track().last_pad);
    dirty = true;
    notice(ui::Icon::Lock, pad->loop_lock ? "Loop Lock on" : "Loop Lock off", pad->loop_lock ? "Loop Lock on" : "Loop Lock off");
}

// Tune, Shift + B1 TUNE: Fine set so the note a hit plays sits on 0 cents, as a turn of K2 to there (one undo step).
void Context::tune_pad() {
    // A kit pad or a keygroup's one sample (issue 127); an instrument has no one note to tune.
    if (!track().sampled() || !pad().used() || project.samples[pad().sample % sample_slots].instrument()) {
        notice(ui::Icon::Ban, "No sample");
        return;
    }
    auto* pad = &this->pad();
    const auto& ref = project.samples[pad->sample % sample_slots];
    if (pad->warped() && track().params[sampler::FollowHow] == 2) { notice(ui::Icon::Ban, "Warp by pitch"); return; }
    if (!pad_tuning(ref, *pad).known) { notice(ui::Icon::Ban, "No note found"); return; }
    const int fine = tuned_fine(pad_note_of(ref, *pad).cents, pad->fine);
    if (fine != pad->fine) {
        close_gesture();
        apply(Binding {Binding::Kind::PadFine, 0, -pad_fine_most, pad_fine_most, pad->fine}, fine);
        close_gesture();
    }
    pad->note.keyed = true; // tuned by it: it is the pad's note
    const auto now = pad_tuning(ref, *pad);
    notice(ui::Icon::Check, std::string(note_letter(unsigned(now.pitch_class))) + " \xc2\xb7 Fine " + (fine > 0 ? "+" : "") + std::to_string(fine)); // in tune, Fine in cents
}

// Layers (roadmap P3), Shift + B1: the browser, whose Push then loads onto the layer in hand
// (layer 1: the pad itself, as Sample Select's Push does).
void Context::layer_load() {
    if (track().engine != EngineKind::Sampler) return;
    unsigned n = ui.pad_layer % pad_layers;
    if (n && !pad().used()) { notice(ui::Icon::Ban, "Layer 1 first"); return; }
    if (n && project.samples[pad().sample % sample_slots].instrument()) { notice(ui::Icon::Ban, "Not on instrument"); return; } // its own layers
    open(PageId::Samples);
    ui.layer_load = n ? int8_t(n) : int8_t(-1);
}

// Shift + B2: the layer in hand off the pad (layer 1 is the pad's own sample).
void Context::layer_clear() {
    auto* pad = kit_pad(*this);
    if (!pad) return;
    unsigned n = ui.pad_layer % pad_layers;
    if (!n) { notice(ui::Icon::Ban, "Layer 1 stays"); return; } // the pad's own sample
    if (!pad->layers[n - 1].used()) { notice(ui::Icon::Ban, "Layer " + std::to_string(n + 1) + " empty"); return; }
    pad->layers[n - 1] = PadLayer {};
    send_pad(ui.track, track().last_pad);
    dirty = true;
    notice(ui::Icon::Trash, "Layer " + std::to_string(n + 1) + " cleared");
}

// The region's loudest sample to 0 dB: a gain on the pad (the file is not
// touched), one undo.
void Context::normalize() {
    if (stock_sample_mode()) { stock_normalize(); return; } // the stock app's: a new file, "<name>-Normalized" (shell/flatten_jobs.cpp)
    auto* pad = kit_pad(*this);
    if (!pad || refuse_instrument()) return;
    float peak = library ? library->peak(pad->sample, pad->start, pad->end) : -1.0f;
    if (peak < 0) { notice(ui::Icon::Ban, "Still loading"); return; }
    if (peak < 1e-5f) { notice(ui::Icon::Ban, "Silent"); return; }
    unsigned kit = track().last_pad % sampler_pads;
    Edit edit;
    edit.what = pad_text("Normalize", kit); edit.track = ui.track; edit.pad = int16_t(kit);
    edit.pad_before = pad_state(track(), kit);
    edit.pad_after = edit.pad_before;
    edit.pad_after.sound.gain = int16_t(std::clamp(std::lround(-2000.0 * std::log10(peak)), -2000L, 6000L));
    if (edit.pad_after.sound.gain == edit.pad_before.sound.gain) { notice(ui::Icon::Check, "Normalized already"); return; }
    restore_pad(ui.track, kit, edit.pad_after);
    char label[4], text[32];
    pad_label(kit, label);
    std::snprintf(text, sizeof(text), "%s \xc2\xb7 %+.1f dB", label, edit.pad_after.sound.gain / 100.0); // "A01 · +3.2 dB"
    notice(ui::Icon::Check, text);
    edits.push(std::move(edit));
    dirty = true;
}

// Warp's mode for the kit: Pitch moves speed and pitch together (Follow by
// Tape); Time stretch keeps the pitch (Follow by Beats or Tones, the one used last).
void Context::toggle_warp_mode() {
    if (track().engine != EngineKind::Sampler) { notice(ui::Icon::Ban, "Kit tracks only"); return; }
    if (refuse_instrument()) return;
    int how = track().params[sampler::FollowHow];
    if (how == 2) set_param(ui.track, sampler::FollowHow, ui.warp_stretch % 2);
    else { ui.warp_stretch = uint8_t(how); set_param(ui.track, sampler::FollowHow, 2); }
    dirty = true;
    notice(ui::Icon::Metro, how == 2 ? "Warp \xc2\xb7 Time stretch" : "Warp \xc2\xb7 Pitch");
}

} // namespace melodee
