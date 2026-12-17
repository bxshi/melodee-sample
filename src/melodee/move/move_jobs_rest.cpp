// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Move layer's jobs, third part (melodee/move/move_layer.h): the mixer's pages and halves, the sixteen tracks,
// the pads in view moved, Chop's 32 slices and its sixteen parts, PRINT's banks of 32, a Song clip copied, Recall
// cleared, a held step's TRIG and a card's fine view, on melodee-sample's shell as docs/MOVE_CONTROLS.md says them.
#include "melodee/move/move_layer.h"
#include "melodee/model/slice_banks.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/context.h"
#include "melodee/shell/device_view.h"
#include "melodee/shell/set_overview.h"
#include "melodee/shell/input_rows.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/track_copy.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/zoom_view.h"
#include "runtime/app.h"
#include <algorithm>
#include <string>

namespace melodee::move {

using namespace bindings;
using B = SurfaceButton;
using J = Job;

// Chop: the 32 slices in view (two banks of sixteen side by side, as a kit's pads), 1-32, 33-64 ... as Plus and Minus
// page them. A pad of the right bank puts the slice in hand into its sixteen first, so the page's own pad (the MPC's
// sixteen) plays it; past the last slice the right bank plays nothing.
bool MoveLayer::chop_pad(const Use& u, uint8_t velocity, uint32_t now) {
    if (u.gesture != Gesture::Press) return true; // its let-go: input() ended it
    const unsigned pad = kit_pad(uint8_t(u.index));
    bool plays = true;
    look(now, [&](Context& c) {
        auto& ui = c.ui;
        const unsigned slice = ui.chop_slice / slice_page_pads * slice_page_pads + pad;
        if (slice >= ui.slices.count) { plays = pad < 16; return; } // the left bank: Manual's taps and the red pad
        if (slice_bank(slice) != slice_bank(ui.chop_slice)) ui.chop_slice = uint8_t(slice_bank(slice) * 16);
    });
    if (!plays) return true;
    mpc_pad(pad % 16, true, velocity, now);
    sounding[size_t(u.index)] = int8_t(pad % 16 + 1);
    return true;
}

// The track options' COPY or MOVE (shell/options_sheet.cpp) waits for its track: this one, one undo step.
bool MoveLayer::track_picked(unsigned to, uint32_t now) {
    int from = -1;
    bool move = false;
    look(now, [&](Context& c) {
        auto& ui = c.ui;
        if (ui.tracks_shown != UiState::TracksShown::Latched) return;
        from = ui.track_pick_from;
        move = ui.track_pick_move;
        if (from < 0) return;
        ui.track_pick_from = -1;
        ui.tracks_shown = UiState::TracksShown::None;
    });
    if (from < 0) return false;
    if (unsigned(from) != to) edit(now, [&](Context& c) { if (move) move_track(c, unsigned(from), to); else copy_track(c, unsigned(from), to); });
    return true;
}

bool MoveLayer::rest_job(Job job, const Use& u, const Where& w, uint32_t now) {
    const int way = u.control == Control::Minus || u.control == Control::Left ? -1 : 1;
    switch (job) {
    // ------------------------------------------------ the mixer
    case J::MixerPage: wheel(u.delta, now); return true; // the MPC mixer's channel, the wheel's
    case J::MixerHalf: // Left / Right: tracks 1-8, 9-16, then the second row (submixes, buses, the input, the master)
        look(now, [&](Context& c) {
            auto& ui = c.ui;
            const int half = ui.mixer_bank ? 2 : int(ui.track % track_count) / 8, to = std::clamp(half + way, 0, 2);
            if (to == half) return;
            if (to == 2) { ui.mixer_bank = 1; return; }
            ui.mixer_bank = 0;
            c.select_track(unsigned(to) * 8 + ui.track % 8);
        });
        return true;

    // ------------------------------------------------ the sixteen tracks
    case J::PeekTrack: // a track button held: the tracks while it is (input() lets them go)
        look(now, [](Context& c) { if (c.ui.tracks_shown == UiState::TracksShown::None) c.ui.tracks_shown = UiState::TracksShown::Held; });
        return true;
    case J::TracksOverview: // Shift + Note/Session: latched, again (or Back) away
        look(now, [](Context& c) {
            auto& shown = c.ui.tracks_shown;
            c.ui.track_pick_from = -1; // a COPY or MOVE left waiting: called off
            shown = shown == UiState::TracksShown::Latched ? UiState::TracksShown::None : UiState::TracksShown::Latched;
        });
        return true;

    // ------------------------------------------------ the pads in view
    case J::ScaleStep: // Shift + Plus / Minus
        look(now, [&](Context& c) {
            auto& t = c.track();
            auto& ui = c.ui;
            if (t.engine == EngineKind::Sampler) {
                if (ui.pitches) { step_bank(c, way); c.notice(ui::Icon::Pads, std::string("Bank ") + char('A' + t.bank % sampler_banks)); return; } // the left 16 a bank
                constexpr int rows = int(sampler_banks) * 4; // four pads a row, round the kit
                const int at = ((int(t.bank % sampler_banks) * 4 + ui.kit_rows % 4 + way) % rows + rows) % rows;
                t.bank = uint8_t(at / 4);
                ui.kit_rows = uint8_t(at % 4);
                c.notice(ui::Icon::Pads, std::string("Pads from ") + char('A' + t.bank) + std::to_string(ui.kit_rows * 4 + 1));
                return;
            }
            if (!t.used()) return;
            ui.pad_shift = int8_t(std::clamp(ui.pad_shift + way, -48, 48));
            c.notice(ui::Icon::Pads, std::string("Pads from ") + note_name(shifted_pad_note(c.project, t, 0, ui.pad_shift).key));
        });
        return true;

    // ------------------------------------------------ Chop
    case J::SlicePage: look(now, [&](Context& c) { step_slice_page(c, way); }); return true;
    case J::PlayFromPart: look(now, [&](Context& c) { c.chop_play_part(unsigned(u.index) % 16); }); return true;
    case J::SplitSlice: // Shift + a pad: that slice (of the 32 in view) selected and split in two, quiet
        edit(now, [&](Context& c) {
            auto& ui = c.ui;
            const unsigned slice = ui.chop_slice / slice_page_pads * slice_page_pads + kit_pad(uint8_t(u.index));
            if (slice >= ui.slices.count) return;
            ui.chop_slice = uint8_t(slice);
            chop_split(c);
        });
        return true;

    // ------------------------------------------------ PRINT: the patterns' banks of 32 (two of the MPC's sixteen)
    case J::PrintBank:
        look(now, [&](Context& c) {
            const int banks = int(pattern_banks / 2), bank = std::clamp(int(c.ui.pattern_bank / 2) + way, 0, banks - 1);
            c.ui.pattern_bank = uint8_t(bank * 2);
            c.notice(ui::Icon::Pattern, "Clips " + std::to_string(bank * 32 + 1) + "-" + std::to_string(bank * 32 + 32));
        });
        return true;

    // ------------------------------------------------ Song: Copy held, a clip then where its copy goes
    case J::SongCopyClip: {
        const unsigned lane = track_bank * 4 + row_from_top(u.index), bar = song_page * 8 + column_of(u.index);
        if (copy_from < 0) {
            bool there = false;
            look(now, [&](Context& c) {
                there = c.project.song.clip_at(lane % track_count, bar) >= 0;
                if (!there) c.notice(ui::Icon::Ban, "No clip there");
            });
            if (there) copy_from = u.index;
            return true;
        }
        const unsigned from_lane = track_bank * 4 + row_from_top(copy_from), from_bar = song_page * 8 + column_of(copy_from);
        copy_from = -1;
        edit(now, [&](Context& c) { song_copy_clip(c, from_lane, from_bar, lane, bar); });
        return true;
    }

    // ------------------------------------------------ the options sheets, the typing strip, Record's rows
    case J::BrowserOptions: look(now, [](Context& c) { options_open(c, UiState::Options::Browser); }); return true;
    case J::PunchOptions: look(now, [](Context& c) { options_open(c, UiState::Options::Punch); }); return true;
    case J::SliceOptions: look(now, [](Context& c) { options_open(c, UiState::Options::Slice); }); return true;
    case J::SampleOptions: case J::DeviceOptions: look(now, [](Context& c) { options_open_here(c); }); return true;
    case J::KnobFxOptions: look(now, [](Context& c) { options_open(c, UiState::Options::KnobFx); }); return true;
    case J::SongOptions: look(now, [](Context& c) { options_open(c, UiState::Options::Song); }); return true;
    case J::TrackOptions: // Shift + the push on the Mixer and the sixteen tracks: the one selected (a track button's: track_job())
        look(now, [](Context& c) { if (!(c.ui.page == PageId::Mixer && c.ui.mixer_bank)) options_open_track(c, c.ui.track); });
        return true;
    case J::TypeTurn: look(now, [&](Context& c) { c.ui.name.strip_turn(u.delta); }); return true;
    case J::InputTurn: look(now, [&](Context& c) { input_row_turn(c, u.delta); }); return true;
    case J::InputPush: look(now, [](Context& c) { input_row_push(c); }); return true;

    // ------------------------------------------------ the Set Overview
    case J::SelectProject: if (u.gesture == Gesture::Press) look(now, [&](Context& c) { overview_pick(c, unsigned(u.index)); }); return true;
    case J::ProjectOptions:
        look(now, [&](Context& c) {
            if (u.control == Control::Pad) overview_pick(c, unsigned(u.index)); // Shift + a pad: its own options
            overview_confirm(c);                                              // the push: or Delete's question, yes
        });
        return true;
    case J::PickProject: look(now, [&](Context& c) { overview_wheel(c, u.delta); }); return true;
    case J::ProjectPage: look(now, [&](Context& c) { overview_page_step(c, way); }); return true;
    case J::ProjectVolume: edit(now, [&](Context& c) { overview_volume(c, u.delta); }); return true;
    case J::CopyProject: // Copy held: the first pad the project, the next where its copy goes
        if (copy_from < 0) { copy_from = u.index; return true; }
        look(now, [&](Context& c) { overview_copy(c, unsigned(copy_from), unsigned(u.index)); });
        copy_from = -1;
        return true;
    case J::DeleteProject: look(now, [&](Context& c) { overview_delete(c, unsigned(u.index)); }); return true;
    case J::DeleteSelection:
        look(now, [](Context& c) {
            if (c.ui.overview_pick < 0) return;
            c.ui.overview_page = uint16_t(unsigned(c.ui.overview_pick) / overview_pads);
            overview_delete(c, unsigned(c.ui.overview_pick) % overview_pads);
        });
        return true;
    case J::PreviewProject: look(now, [](Context& c) { overview_preview(c); }); return true;

    // ------------------------------------------------ the Device View
    case J::Focus: look(now, [&](Context& c) { device_focus(c, u.delta); }); return true;
    case J::Page: // Shift + the wheel: Stage's pages; on the Looper, LOOPS and MIX; on a SEQ editor, the next editor
        look(now, [&](Context& c) {
            static const PageId editors[] {PageId::StepEdit, PageId::Roll, PageId::Motion, PageId::ModPage};
            int at = -1;
            for (int n = 0; n < 4; ++n) if (c.ui.page == editors[n]) at = n;
            if (w.screen == Screen::Looper) c.ui.looper_view = u.delta > 0 ? 1 : 0;
            else if (at >= 0) {
                const int to = std::clamp(at + (u.delta > 0 ? 1 : u.delta < 0 ? -1 : 0), 0, 3);
                if (to != at) c.open(editors[to]);
            }
            else device_page(c, u.delta);
        });
        return true;
    case J::RemoveEffect: edit(now, [](Context& c) { device_remove(c); }); return true;

    // ------------------------------------------------ a module's own pages (the Canvas)
    // Schwung's jog, click and Back as its shim hands them to its pages; Shift (held or locked) goes with them, as
    // the MPC's Shift the layer keeps down.
    case J::CanvasTurn: look(now, [&](Context& c) { c.plugin_screen_input(ScreenKey::Wheel, u.delta); }); return true;
    case J::CanvasPush: look(now, [](Context& c) { c.plugin_screen_input(ScreenKey::Push, 1); }); return true;
    case J::CanvasBack: // up a layer at a time, then out to the Device View
        look(now, [](Context& c) { if (!c.plugin_screen_back()) c.back(); });
        return true;
    case J::CopyEffect: edit(now, [](Context& c) { device_copy(c); }); return true;

    // ------------------------------------------------ the rest
    case J::ClearRecall: look(now, [](Context& c) { c.capture_clear(); }); return true;
    case J::StepTrig: // a step held + the wheel's push: its cards TRIG, again its locks
        look(now, [](Context& c) { if (c.ui.held_step >= 0) c.ui.held_trig = !c.ui.held_trig; });
        return true;
    case J::SecondParameter: { // Shift + a knob touched: its card in full, its handle closed in on
        if (!deliver) return true;
        bool own = false;
        shell.console_knob(unsigned(u.index), own);
        if (own) { look(now, [&](Context& c) { c.ui.knob_turned = int8_t(u.index); c.ui.knob_turned_at = now; }); return true; }
        if (u.index >= 6) return true; // knobs 7 and 8: the fader's and none
        const melodee::Binding b = shell.console_card(unsigned(u.index % 3), u.index >= 3);
        look(now, [&](Context& c) {
            c.ui.card_fine = int8_t(u.index);
            c.ui.turning = int8_t(u.index % 3);
            c.ui.turned_at = now;
            if (b.bound()) focus_handle(c.ui, b);
        });
        return true;
    }
    default: return false;
    }
    (void)w;
}

} // namespace melodee::move
