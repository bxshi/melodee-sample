// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/shift_pads.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/shift_pad_jobs.h"

namespace melodee {
namespace {
// A toggle changed: say so (the stock app's words too: "Count-In on"), and keep it on the card with Melodee's settings.
void toggled(Context& c, ui::Icon glyph, const char* name, bool on) {
    const std::string said = std::string(name) + (on ? " on" : " off");
    c.notice(glyph, said, said);
    if (c.store) c.store->save_settings(c.ui.settings.text());
}
} // namespace

void shift_pad(Context& c, unsigned pad) {
    auto& settings = c.ui.settings;
    const auto& job = shift_pad_job(pad);
    // A tool's opener again closes it, back where it was opened (docs/HUBS_PLAN.md T-a).
    auto open_tool = [&](PageId page) { if (c.ui.page == page) c.back(); else c.open(page); };
    switch (pad % 16) {
    case 0: // Full Level: every hit at 127, or back to the pad response it came from
        settings.toggle_full_level();
        toggled(c, ui::Icon::Velocity, job.name, settings.full_level());
        c.send_repeat_velocity(); // Note Repeat's velocity: 127 with Full Level
        return;
    case 1: // Half Seq: the first half of the pattern
        c.half_length();
        return;
    case 2: // Double Seq: the pattern twice as long, played twice (or the new half empty: Settings)
        c.double_length();
        return;
    case 5: // Half Speed: every note twice as far apart
        c.half_speed();
        return;
    case 6: // Double Speed: every note half as far apart
        c.double_speed();
        return;
    case 12: // Trim Sample: the last pad's region as a file of its own (one undo); then Stage's TRIM, as the MPC lands on Trim
        c.trim_sample();
        if (c.track().engine == EngineKind::Sampler) c.open(PageId::Trim);
        return;
    case 13: // Time Correct: the chosen pads' notes onto Q
        open_tool(PageId::TimeCorrect);
        return;
    case 3: // Count-In: a bar of the metronome before Play starts a take
        settings.count_in = !settings.count_in;
        toggled(c, ui::Icon::Metro, job.name, settings.count_in);
        return;
    case 9: // Rec Quantize: on or off in one press, as the MPC; recorded notes land on the pattern's Q
        settings.rec_quantize = !settings.rec_quantize;
        toggled(c, ui::Icon::Magnet, job.name, settings.rec_quantize);
        if (stock_sequencer()) { c.project.stock_seq.on = true; c.project.stock_seq.rec_quantize = settings.rec_quantize; c.dirty = true; } // the project's in the stock app
        return;
    case 14: // Warp: Time stretch or Pitch for the kit (its Follow how)
        c.toggle_warp_mode();
        return;
    case 10: // Resample: then a pad, which gets the pattern rendered
        c.resample();
        return;
    case 4: // Compressor: the master's (parity phase 7)
        open_tool(PageId::Compressor);
        break;
    case 7: // Settings, as doors (MIDI Config one of them; Kerem's choice over the printed MIDI Config)
        if (stock_controls()) { open_tool(PageId::MidiConfig); return; } // the stock app: MIDI Config, as printed
        if (c.ui.page == PageId::SettingsPage || c.ui.page == PageId::MidiConfig || c.ui.page == PageId::System || c.ui.page == PageId::UsbDevice
            || c.ui.page == PageId::Network) { c.back(); return; }
        c.ui.settings_in = false; c.ui.settings_look = false;
        c.open(PageId::SettingsPage);
        return;
    case 8: // Fader: what the selected track's fader follows, PIN, on / off (parity phase 8; round 2 fader C)
        open_tool(PageId::FaderPage);
        return;
    case 11: // Song, as printed (scenes live on Patterns: Seq); again, it closes
        open_tool(PageId::Song);
        return;
    case 15: // Project: SAVE, OPEN and NEW, the projects on the card behind OPEN
        if (c.ui.page == PageId::Project) { c.back(); return; }
        c.ui.project_list = false; c.ui.sheet_open = false; c.ui.move_open = false; c.ui.project_pick = 0;
        c.open(PageId::Project);
        if (c.store) c.store->list(c.project_folder);
        c.ui.project_rows = 64; // until the list arrives
        return;
    default: // printed, not built yet
        c.notice(ui::Icon::Ban, "Not built yet");
        return;
    }
}

} // namespace melodee
