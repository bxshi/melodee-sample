// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/ui_state.h"
#include <cstdint>
#include <string>
#include <vector>

class SurfaceLights;

// An app built from Melodee's code in its own repository (sample-purist's Purist) sets this once in its main(),
// before the app is made. Melodee leaves it as it is: Settings decides Basic or Full, every page opens, every page is
// Melodee's own. Read only after that, from any thread.
namespace melodee {

struct PageSpec;
struct StageGroups;
enum class EngineKind : uint8_t;
class Context;

struct AppProfile {
    bool basic_only = false;                        // Basic whatever Settings says (shell/features.h)
    bool (*page_hidden)(PageId) = nullptr;          // pages Context::open leaves shut
    const PageSpec* (*page_spec)(PageId) = nullptr; // the app's own spec for a page (pages/pages.cpp); null: Melodee's
    // The MPC's own projects (.xpj) open as themselves, not as a copy: SAVE writes what changed back into the file
    // (shell/project_store.cpp, core shell/mpc_project_save.h), and no background save writes into one.
    bool stock_projects = false;
    // The MPC's blank project (an .xpj's bytes) that NEW, and a start with nothing to reopen (and no factory_temp),
    // open under stock_projects: a project made here is the MPC's own from the start.
    std::vector<uint8_t> (*blank_project)() = nullptr;
    // The stock app's own temp project (a folder with Temp-Project.xpj and Temp-Project_[ProjectData]): a start under
    // stock_projects with no temp project copies it into the temp project's place and opens it, untitled, as the stock
    // app does. Read only. Null, or not there: the blank project.
    const char* factory_temp = nullptr;
    // The stock app's project layout (the gzip of core shell/xpj_upgrade.h's schema): an .xpj older than it opens as
    // the stock app opens one, brought up to its version, so SAVE and the temp project write what the stock app writes.
    std::vector<uint8_t> (*upgrade_schema)() = nullptr;
    // Melodee's release zips on the card (or sent from the web page) offered and installed (shell/update.h). Off for
    // an app without releases of its own yet: a Melodee zip would install Melodee in its place.
    bool card_updates = true;
    // The app's own releases for card updates: its folder under the card's autorun/ (sd-update.sh's PACKAGE), its --app
    // name, and the Ed25519 public key (PEM) its releases are signed with. Null key: Melodee's (shell/update.h).
    const char* update_package = "melodee";
    const char* update_app = "melodee";
    const char* release_key = nullptr;
    // Melodee's web page (web/web_app.h) on port 80, in place of the stock web server, and melodee.local. Off: no web
    // page is started and the stock web server keeps running.
    bool web_page = true;
    // Melodee's boot animation (ui/boot.h) over the first frames. Off: the app's first frame at once.
    bool boot_animation = true;
    // The wheel on Trim's Start, End and loop point as the stock app turns it (shell/zoom_view.h stock_trim_step): a
    // hundredth of the view a detent, no faster for a quick spin. Off: Melodee's 1024th of the view, spins going further.
    bool stock_trim_wheel = false;
    // The app's own folder at the card's top: its crash reports (Crashes), usage logs (Usage), decoded samples (Cache)
    // and STARRED and RECENT lists (Starred.txt, Recent.txt), so two apps on one card keep theirs apart. Melodee's
    // projects, samples and plug-ins stay in Melodee/ whatever this says.
    const char* card_folder = "Melodee";
    // The stock app's button map (sample-purist docs/PLAN.md, phase 2). Pad Bank held: pads 1-8 pick banks A-H, no
    // track pick, move or copy, the wheel and Minus / Plus keep the page's jobs. Seq a press to the Sequences page, no
    // hold layer, and it leaves mute mode; Shift + Seq Step Edit and Shift + Knob FX Knob FX's list, again staying
    // there; Knob FX on or off without a page. Note Repeat's three rates on B1-B3 whenever it is on, no fourth on a
    // second press, no arp notes. Mute's pads the kit's pads on every page, Shift + pad the printed job, not a solo.
    // Shift + Sample Select Save Sample on the browser too; Shift + pad on the browser the printed job; Shift + Pad 8
    // MIDI Config. Shift + Minus held no undo list, the encoder held no MENU, Shift + Push on Stage the card before.
    // MIDI notes play the selected track by MIDI Config's channel alone (no track channels).
    bool stock_controls = false;
    // The app's own button, bank, pad and fader lights, set over Melodee's (shell/lights.cpp) each time they are.
    void (*lights)(Context&, SurfaceLights&, uint32_t now) = nullptr;
    // The app's own Stage pages for an engine (B1-B3 and the pages under each, engine/engine_info.h); null, or a null
    // answer: Melodee's (shell/stage_map.h stage_table).
    const StageGroups* (*stage_groups)(EngineKind) = nullptr;
    // A kit's Stage pages as the stock app's Sample mode (sample-purist docs/PLAN.md, phase 3). Shift + B1-B3 on every
    // kit page Loop Lock, Normalize and Flatten (Resample Pad: a question with the tail, Ask::Flatten), not on Trim
    // alone with STEMS; a pot with no Shift job keeps its own under Shift; Mix's K2 nothing, Shift + K2 the kit's
    // volume; Play's Shift + K3 Offset; Release under Shift on the envelopes of a Note On pad. Chop's B1-B3 open the
    // Sample mode groups (B1 Mix, B2 Tune, B3 Filter), with no CANCEL, PREVIEW or TO PADS.
    bool stock_sample_mode = false;
    // Sample mode's values at the stock app's steps (core model/sampler.h StockValue; sample-purist docs/PLAN.md, phase
    // 3): Attack, Decay, Release, Vel Sens, Cutoff, Reso and Depth in 128 steps, Volume and Kit Volume in hundredths
    // (dB = 40 log10 v + 6), Fine Tune in tens of cents to 90; an .xpj read with them (and Classic wide open kept), SAVE
    // writing the numbers the stock app writes. Their cards are Binding::Kind::PadStep, PadFineStep and KitStep.
    bool stock_steps = false;
    // Flex Beat as the stock app's (core engine/flex_shapes.h, EngineHost::use_stock_flex; sample-purist docs/PLAN.md,
    // phase 3): its fifteen shapes on pads 2-16 in place of Melodee's, read at the song's place in the bar; a pad picked
    // with Quantize on takes over at the next bar, One Shot plays one bar. No "press Play first" notice. The project
    // keeps the pad picked last (FlexSettings::pad) for the .xpj's Flex Beat Player.
    bool stock_flex_beat = false;
    // 16 Levels as the stock app's (core model/scales.h stock_scales(), Track::levels_scale; sample-purist docs/PLAN.md,
    // phase 3): Velocity, Filter and Tune, Shift stepping them in that order; Tune over the settings' scale from the
    // origin pad (pad 4); held, the scale on the wheel and Minus / Plus (the type becomes Tune, and it comes on); a tap
    // on or off; Seq ends it. No held cards or keys.
    bool stock_levels = false;
    // A kit's pads as the stock app plays them (core engine/stock_pad.h, EngineHost::use_stock_pads; sample-purist
    // docs/PLAN.md, "a pad's sound"): its pad filters (Classic wide open heard, type 6's one-pole high pass), its
    // envelopes worked out every 64 frames, pan as a balance, the kit's volume a straight gain, the pitch in single
    // precision, a pad's End frame played and its filter ringing out, Note On notes held for their whole length, and
    // its Knob FX insert (the LP Filter every stock project has) on the pads that pass it; prints too.
    bool stock_pad_sound = false;
    // Sample Record, Recall and Input Config as the stock app's (sample-purist docs/PLAN.md, phase 4): K1 the eight
    // sources (no track), K2 Free or Seq, K3 the threshold, no Shift cards, no B2 or B3; a pad waiting tapped again stops
    // waiting, the pad in hand tapped again ends the take and an earlier one is cut to again; STOP opens the take's pad
    // in Sample mode; no auto end. A take or a Recall is "Sample NNN.wav" in the temp project's folder (mono from the
    // mic), its pads keep their values (the cut ones in mute group 1), and a Seq take made while playing writes a note
    // for its pad at the sequence's start. Recall: the last 25 s, whole, onto the first empty pad. The settings file's
    // AudioRecordingProperties entries are shared (shell/stock_settings.h).
    bool stock_record = false;
    // Sample Select as the stock app's browser (sample-purist docs/PLAN.md, phase 4): the card's side opens at
    // MPC-Sample/Samples and goes up to the card's top, folders and WAV files only, no STARRED or RECENT; no K1-K3 (no
    // jump, no trim sheet), Shift + K3 the preview volume (0-100 hundredths of the stock app's 0..1, dB = 40 log10 v + 6,
    // kept until the app stops).
    bool stock_browser = false;
    // The sequencer as the stock app's (sample-purist docs/PLAN.md, phase 5; shell/stock_seq.h): Sequence mode's K1
    // 1-128 bars by powers of two (Shift: any), K2 its six Q for every pattern (Shift: its thirteen time signatures),
    // K3 RT Swing (the pattern's feel at 1/16 and 75 %; Shift: the metronome's level); B1 held the tempo on the wheel,
    // B2 SEQ / GBL, B3 Rec Quant; the wheel the place by a beat (Shift: 10 ticks); a pad the sequence, Erase + pad
    // erases it (armed: the pad's notes, asked). Step Edit the notes nearest the step, the fader placing the one in hand
    // inside it, B1 tapped Preview. Time Correct's pads, All, Q, Shift and Swing as the stock app's, and Note Repeat
    // swung and shifted by them. The project's Rec Quant and Time Correct swing kept in Project::stock_seq.
    bool stock_sequencer = false;
    // Song as the stock app's (sample-purist docs/PLAN.md, phase 6; shell/stock_song.h): the Song page a list of steps
    // (Project::stock_song), each a sequence played once at its own tempo, which Melodee's Song plays; Export as a
    // mixdown (24-bit, Samples/User/Export/<name>.wav inside or on the card, the song and 3 s) or as a new sequence (the
    // steps' notes end to end with a tempo change at each step).
    bool stock_song = false;
    // The Compressor as the stock app's (sample-purist docs/PLAN.md, phase 7; core engine/stock_comp.h,
    // EngineHost::use_stock_comp): its "Color Compressor" with the .xpj's six values (Project::stock_comp), K1-K3 Attack,
    // Release and Amount, Shift + K3 In Boost, B1 Color, B3 Bypass, no Sidechain; SAVE writes the values into its insert.
    bool stock_comp = false;
    // Pad FX's values as the stock app's (sample-purist docs/PLAN.md, phase 7; core engine/pad_fx_info.h): K1-K3 of
    // the MPC bank's sixteen on its knobs' 0..127, kept in Project::stock_pad_fx (the .xpj's Trigger FX), Melodee's
    // values from them.
    bool stock_pad_fx = false;
    // Knob FX as the stock app's (sample-purist docs/PLAN.md, phase 7; core engine/stock_knob_fx.h): its list of 28,
    // kept as the project's insert on the drum track's submix (Project::stock_knob) and heard on the kit's pads that go
    // through it whether the mode is on or not; K1-K3 and Shift + K1-K3 its parameters on its knobs' 0..127 (on the list
    // page always, elsewhere while the mode is on); its pads the kit's routes through the submix (PadSound::stock_direct,
    // all 128: with all on, a pad leaves that pad alone on; B2 all on), B3 the insert off. Phase 9: the card's VST2
    // effects after the 28 (core shell/stock_vst2.h), each played by the plug-in rack's entry Project::stock_knob names,
    // a VST2 plug-in's state kept as JUCE's fxb (plugin/vst2_instance.h useFxbState) as the stock app's files keep it.
    bool stock_knob_fx = false;
    // The fader as the stock app's (sample-purist docs/PLAN.md, phase 8; shell/stock_fader.h): one target for the app,
    // Settings::stock_fader_target (the settings file's AC50FaderProperties.TargetMapping) on the selected pad, on or off
    // by Settings::stock_fader_on (.Enabled), on every page but Step Edit; no page jobs, no learning from the pots, no
    // lock or pin; its takeover and light the stock app's.
    bool stock_fader = false;
    // MIDI Config as the stock app's (sample-purist docs/PLAN.md, phase 8): the app draws it and takes its wheel, Push
    // and keys (UiState::midi_editing, usage_open); no K1 card.
    bool stock_midi_config = false;
    // The rows a plug-in's own screen gets (sdk/sample-plugin-sdk, sample_screen.h): its page under B1-B3 and an
    // effect's strip under the chain's slots, both down to the screen's bottom. An app whose top row or chain row is
    // another height sets its own, within the SDK's limits (sample_host::screen_size_ok); skin pages drawn for
    // another size are not shown.
    uint16_t plugin_page_rows = 218;
    uint16_t plugin_strip_rows = 144;
    // Stage's MIDI FX page (shell/note_fx_view.h), after CHORD on B2. Off on Ableton Move (fit_profile(),
    // shell/device_places.h) and for an app without it: passed over, and nothing of it drawn. A project's MIDI FX play
    // all the same.
    bool midi_fx = true;
    // Sample Record on a plug-in, keygroup or MIDI track records the input and makes a clip of the notes heard in it
    // (shell/note_take.cpp). Off on Ableton Move (fit_profile()) and for the stock app's Record (stock_record): PRINT.
    bool record_notes = true;
};



inline AppProfile& app_profile() {
    static AppProfile profile;
    return profile;
}

inline bool stock_controls() { return app_profile().stock_controls; }
inline bool stock_sample_mode() { return app_profile().stock_sample_mode; }
inline bool stock_steps() { return app_profile().stock_steps; }
inline bool stock_flex_beat() { return app_profile().stock_flex_beat; }
inline bool stock_levels() { return app_profile().stock_levels; }
inline bool stock_pad_sound() { return app_profile().stock_pad_sound; }
inline bool stock_record() { return app_profile().stock_record; }
inline bool stock_browser() { return app_profile().stock_browser; }
inline bool stock_sequencer() { return app_profile().stock_sequencer; }
inline bool stock_song() { return app_profile().stock_song; }
inline bool stock_comp() { return app_profile().stock_comp; }
inline bool stock_pad_fx() { return app_profile().stock_pad_fx; }
inline bool stock_knob_fx() { return app_profile().stock_knob_fx; }
inline bool stock_fader() { return app_profile().stock_fader; }
inline bool stock_midi_config() { return app_profile().stock_midi_config; }
// Notices in the stock app's words (shell/notice.h): the app's pages show them as the stock app's pop-ups, and read
// some of them ("16 Levels: ", "Saved as ", "Count-In on"). Melodee's own are a glyph and one to three words.
inline bool stock_notices() { return stock_controls() || stock_sequencer() || stock_sample_mode() || stock_levels() || stock_browser() || stock_song(); }
// A pad's and the kit's level worded as the stock app prints them, VOLUME; Melodee's cards say LEVEL as the mixer,
// zones, layers and clips do ((b) step 7, shell/controls_rules.h).
inline bool stock_volume_word() { return stock_sample_mode() || stock_controls(); }

// An .xpj open as itself under stock_projects: SAVE writes into it, nothing else does.
inline bool stock_project_path(const std::string& path) {
    return app_profile().stock_projects && path.size() > 4 && path.compare(path.size() - 4, 4, ".xpj") == 0;
}

// Saved by hand only, never in the background or on the way out: Settings' Autosave Off (issue 18), or an .xpj open
// as itself, which only SAVE writes into.
inline bool saves_by_hand(bool autosave, const std::string& path) { return !autosave || stock_project_path(path) || app_profile().stock_projects; }

// NEW, or LOAD of another project: the open project is saved to its file first, unless it saves by hand or has no
// file yet.
inline bool saves_before_leaving(bool autosave, bool dirty, const std::string& path) { return dirty && !path.empty() && !saves_by_hand(autosave, path); }
// NEW, or LOAD of another project: the open project's changes are lost (it saves by hand, or it has no file yet). LOAD
// says CHANGES LOST and asks once more.
inline bool leaving_loses_changes(bool autosave, bool dirty, const std::string& path) { return dirty && (path.empty() || saves_by_hand(autosave, path)); }

// D1-A, one confirmation rule: Melodee asks only before a loss undo can't bring back (a file, a project's changes,
// Looper audio, settings); an erase or change undo restores acts at once, its notice showing the undo keys. The stock
// profile asks before them as the stock app does.
inline bool asks_before_undoable() { return app_profile().stock_controls || app_profile().stock_sequencer; }

inline bool page_hidden(PageId page) {
    const auto hidden = app_profile().page_hidden;
    return hidden && hidden(page);
}

} // namespace melodee
