// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/console/actions.h"
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/button_jobs.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/shell/menu.h"
#include "melodee/shell/note_repeat.h"
#include "melodee/shell/shift_pad_jobs.h"
#include "surface/controls.h"
#include <cctype>
#include <cstdio>

namespace melodee::console {

ActionList actions_for(const Project& project, const UiState& ui, const std::array<std::array<char, 24>, 3>& soft) {
    ActionList out;
    auto add = [&](ActionItem::Kind kind, unsigned index, const char* name, const char* key, bool danger = false, bool shift = false,
                   unsigned with = 0) {
        if (out.count >= ActionList::max || !name[0]) return;
        auto& item = out.items[out.count++];
        item.kind = kind; item.index = uint8_t(index); item.with = uint8_t(with); item.shift = shift; item.key = key; item.danger = danger;
        std::snprintf(item.name.data(), item.name.size(), "%s", name);
        for (auto& ch : item.name) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    };
    using B = SurfaceButton;
    using Kind = ActionItem::Kind;
    const auto& t = project.tracks[ui.track % track_count];
    const bool sheet = ui.ask != UiState::Ask::None || ui.name.open() || ui.exit_open || ui.history || ui.colour_sheet || ui.menu;
    // As Shell::kit_pads() and key_pads() decide: the pads play the kit, or a synth's keys, here.
    const bool kit_pads = t.engine == EngineKind::Sampler && !t.levels && pad_job(ui) == play_pad;
    const bool key_pads = t.engine != EngineKind::Sampler && t.used() && !t.levels && t.layout != PadLayout::Levels && pad_job(ui) == play_pad;
    // The soft keys as drawn, then the Shift jobs no label shows (Step Edit, Patterns).
    for (unsigned k = 0; k < 3; ++k) add(Kind::Soft, k, soft[k].data(), "");
    if (ui.page == PageId::StepEdit && ui.sounds_step < 0 && !sheet) {
        add(Kind::Soft, 0, ui.step_pads() ? "PADS: PLAY TO WRITE" : "PADS: THE STEPS", "", false, true);
        add(Kind::Soft, 1, "TIE", "", false, true);
        add(Kind::Soft, 2, "INSERT STEP", "", false, true);
    }
    if (ui.page == PageId::Song && !ui.song_export && !ui.jam_sheet && !sheet) { // its printed buttons' jobs here, by name
        add(Kind::Button, unsigned(B::Chop), "SPLIT THE CLIP", "");
        add(Kind::Button, unsigned(B::NoteRepeat), "REPEAT TO THE MARKER", "");
        add(Kind::Button, unsigned(B::Loop), "LOOP RANGE IN, OUT", "");
        add(Kind::Button, unsigned(B::Erase), "ERASE", "SELECT + B", true);
        add(Kind::Button, unsigned(B::PadBank), "ALL LANES, ONE", "");
    }
    if (ui.page == PageId::Samples && !ui.sheet_open && !sheet) { // the browser's file jobs (Erase deletes it: ERASE below)
        add(Kind::Soft, 2, "STAR", "", false, true);
        if (t.engine == EngineKind::Sampler) add(Kind::ShiftPad, 0, "ONTO NEXT EMPTY PAD", "", false, true);
    }
    if (ui.page == PageId::Project && ui.project_list && !ui.sheet_open && !ui.move_open && !sheet) add(Kind::Soft, 2, "STAR", "", false, true);
    if (ui.page == PageId::Patterns && !ui.sheet_open && !sheet) {
        add(Kind::Soft, 0, "SCENE", "", false, true);
        add(Kind::Soft, 1, "FOLLOW", "", false, true);
        add(Kind::Soft, 2, "VARY", "", false, true);
    }
    // HERE: the page's own jobs (shell/menu.h), their MPC shortcuts left out: the controller has none of them.
    std::array<MenuItem, menu_here_max> here {};
    const unsigned n = menu_here(project, ui, here);
    for (unsigned k = 0; k < n; ++k) add(Kind::Here, k, here[k].name, "", here[k].danger);
    if (!sheet) {
        // The page's chords: a button held round another (shell/shell.cpp's), named by what they do.
        auto chord = [&](B with, B press, const char* name, const char* key = "", bool danger = false) {
            add(Kind::Chord, unsigned(press), name, key, danger, false, unsigned(with));
        };
        if (t.used()) {
            chord(B::Seq, B::Stop, t.off ? "TRACK ON IN SCENE" : "TRACK OFF IN SCENE");
            chord(B::Seq, B::SeqRecord, "NEW TAKE");
        }
        if (kit_pads) chord(B::Erase, B::SeqRecord, "ERASE THE PAD'S NOTES", "", true);
        if (ui.page == PageId::Chop) chord(B::Erase, B::Chop, "CLEAR ALL CUTS", "", true);
        if (t.used() && ui.page != PageId::Song && ui.page != PageId::Looper) {
            static const char* const rates[] {"REPEAT 1/8", "REPEAT 1/16", "REPEAT 1/32"};
            for (unsigned k = 0; k < 3; ++k) chord(B::NoteRepeat, B(unsigned(B::TopLeft) + k), rates[k]);
        }
        if (t.used() && !t.is_audio()) {
            const auto keys = levels_keys(t);
            for (unsigned k = 0; k < 3; ++k) {
                const char* name = keys.key[k] == LevelsKey::Scale ? "16 LEVELS: SCALE" : keys.key[k] == LevelsKey::Chords ? "16 LEVELS: CHORDS"
                                 : keys.key[k] == LevelsKey::File ? "CHORDS: FILE" : keys.key[k] == LevelsKey::Set ? "CHORDS: SET" : "";
                if (name[0]) chord(B::SixteenLevels, B(unsigned(B::TopLeft) + k), name);
            }
            chord(B::SixteenLevels, B::Minus, "16 LEVELS: DOWN");
            chord(B::SixteenLevels, B::Plus, "16 LEVELS: UP");
        }
        chord(B::PadBank, B::TopLeft, "TRACKS ON THE MIXER");
        chord(B::PadBank, B::TopMiddle, "MOVE A TRACK", "L2 HELD, X");
        chord(B::PadBank, B::TopRight, "COPY A TRACK", "L2 HELD, Y");
        chord(B::PadBank, B::Minus, "BANK BEFORE", "L2 HELD, L1");
        chord(B::PadBank, B::Plus, "BANK AFTER", "L2 HELD, R1");
    }
    // The printed buttons, in the MPC's own order, left to right, then the transport and Push.
    struct Printed { B button; const char* name; const char* key; };
    static constexpr Printed printed[] {
        {B::Sample, "SAMPLE", "MENU, STAGE"}, {B::Seq, "SEQ", "MENU, SCENES"}, {B::PadFx, "PAD FX", ""},
        {B::KnobFx, "KNOB FX", ""}, {B::NoteRepeat, "NOTE REPEAT", "LIVE, R1"}, {B::SixteenLevels, "16 LEVELS", ""},
        {B::Mute, "MUTE", "LIVE, R2"}, {B::Loop, "LOOP", ""}, {B::Chop, "CHOP", "MENU, CHOP"},
        {B::SampleSelect, "SAMPLE SELECT", "MENU, BROWSER"}, {B::TapTempo, "TAP TEMPO", ""},
        {B::PadBank, "PAD BANK", "LIVE, L2"}, {B::Erase, "ERASE", "SELECT + B"}, {B::Minus, "MINUS", "SELECT + DOWN"},
        {B::Plus, "PLUS", "SELECT + UP"}, {B::Play, "PLAY", "F1"}, {B::Stop, "STOP", "F1"},
        {B::SeqRecord, "SEQ RECORD", "F2"}, {B::SampleRecord, "SAMPLE RECORD", "SELECT + F2"}, {B::WheelPush, "PUSH", "A"},
    };
    for (const auto& p : printed) add(Kind::Button, unsigned(p.button), p.name, p.key);
    // The printed Shift jobs, named, where the page has them (shell/button_jobs.h, the lights' own).
    if (!sheet) {
        struct Shifted { B button; const char* name; const char* key; };
        const Shifted shifted[] {
            {B::Sample, "INPUT CONFIG", ""}, {B::Seq, "STEP EDIT", ""}, {B::PadFx, "FLEX BEAT", ""}, {B::KnobFx, "FX CHAINS", ""},
            {B::SixteenLevels, "16 LEVELS TYPE", ""}, {B::Mute, "UNMUTE ALL", ""}, {B::Loop, "REVERSE", ""}, {B::Chop, "NOTE ON", ""},
            {B::SampleSelect, "SAVE, STAR", ""}, {B::TapTempo, "METRONOME", ""}, {B::PadBank, "BANK BACK", "LIVE, SELECT + L2"},
            {B::Erase, "COPY", "SELECT + A"}, {B::Minus, "UNDO", "SELECT + LEFT"}, {B::Plus, "REDO", "SELECT + RIGHT"},
            {B::Play, "CONTINUE", "SELECT + F1"}, {B::Stop, "ALL NOTES OFF", ""}, {B::SeqRecord, "CAPTURE", ""},
            {B::SampleRecord, "AUDIO RECALL", ""}, {B::WheelPush, ui.page == PageId::Song ? "MARKER" : ui.page == PageId::Mixer ? "NAME THE TRACK" : "BACK",
                                                     ui.page == PageId::Song || ui.page == PageId::Mixer ? "" : "B"},
        };
        for (const auto& s : shifted)
            if (button_has_shift_job(project, ui, s.button, kit_pads, key_pads)) add(Kind::Button, unsigned(s.button), s.name, s.key, false, true);
        // Shift + pad: the printed jobs under the pads (the browser's own Shift + pad loads there instead).
        if (ui.page != PageId::Samples)
            for (unsigned pad = 0; pad < 16; ++pad) add(Kind::ShiftPad, pad, shift_pad_job(pad).name, "LIVE, SELECT + PAD", false, true);
    }
    return out;
}

} // namespace melodee::console
