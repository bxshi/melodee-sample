// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/engine/looper.h"
#include "melodee/model/project.h"
#include "melodee/shell/note_picture.h"
#include "melodee/shell/comp_trail.h"
#include "melodee/shell/spectrum_view.h"
#include "melodee/shell/context.h"
#include "melodee/shell/history_list.h"
#include "melodee/shell/playheads.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/sample_library.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/schwung/manager_state.h"
#include "melodee/shell/ui_state.h"
#include <array>
#include <cstdint>

// Everything a page needs to draw one frame, copied under a short lock so
// drawing itself never holds up the MIDI thread.
namespace melodee {

// A pattern in small, for the Patterns grid and the Song's clips: its length
// in ticks and the first note of each of its first 64 sixteenths (0: none).
struct PatternSketch {
    uint32_t length = 16 * sixteenth_ticks;
    bool notes = false;
    uint16_t count = 0; // its notes, for the question before it is cleared
    uint16_t moves = 0; // its Motion points (roadmap P1: the pattern's own), the same
    bool follows = false; // it has a follow action (roadmap P5)
    uint8_t program = 0;  // a MIDI track's own program for it (Pattern::program)
    std::array<uint8_t, 64> keys {};
    AudioRegion audio; // freeze plan F3: an audio track's pattern's take (Pattern::audio)
};

struct Snapshot {
    // Shell::snapshot()'s own, kept from frame to frame: what the kits and pattern sketches below were last copied
    // at, so a frame in which neither can have changed leaves them as they are. A new Snapshot is always filled
    // whole. `whole`: this frame was.
    uint64_t heavy_serial = 0;
    uint32_t sent_seen = 0, whole_at = 0;
    bool whole = true;
    std::shared_ptr<const TakePeaks> audio_peaks; // freeze plan F3: the takes' overviews (Context::audio_peaks)
    std::shared_ptr<const NotePicture> note_picture; // Record to notes: the take's clip, on Record after one
    std::shared_ptr<const JamList> jams;         // jam capture: the jams kept (Context::jam_view), for JAMS
    UiState ui;
    std::vector<FindRow> find_rows; // FIND's rows in view (Context::find_rows), while it is open
    std::vector<std::string> name_choices; // the Name sheet: the open word's readings (NameTyper::choices), in its letters' case
    SaveFolders save_folders;       // SAVE AS: the folders on K3, while its sheet is open
    Project project;
    Pattern pattern;                         // the selected track's pattern playing
    std::array<bool, track_count> has_notes {}; // the playing pattern of each track holds notes
    bool playing = false;
    uint32_t position = 0;                   // where the selected track is in its pattern, ticks
    uint32_t pass = 0;                       // and its pattern's passes since it began (a kit lane's place, roadmap P1)
    // Issue 179: the tracks whose mute Motion moved, and those it muted, a bit each; the rest are as set (track_muted()).
    uint16_t mutes_moved = 0, mutes_on = 0;
    bool track_muted(unsigned t) const { t %= track_count; return mutes_moved >> t & 1 ? (mutes_on >> t & 1) != 0 : project.tracks[t].mix.mute; }
    std::array<int, track_count> positions {}; // each track's, -1 none
    unsigned count_in = 0;                   // the Count-In's beat, 0 none
    unsigned tempo = 1200;                   // tenths of a BPM, as it plays (BPM per pattern or global, or MIDI clock in's)
    bool following = false;                  // MIDI clock in leads the transport (parity phase 9)
    bool following_mtc = false;              // and MTC in (parity phase 9b)
    std::array<uint8_t, track_count> playing_patterns {};
    uint32_t launches_waiting = 0; // EngineHost::launches_waiting()
    uint32_t ticks = 0;                      // ticks_per_quarter a quarter since Play
    bool song_playing = false;
    unsigned song_bar = 0;
    std::array<float, track_count> meters {};
    // The voices of the track in view as the engine left them (engine/voice_tap.h), output frames from their stamp
    // to the frame heard now, and each voice's head where it is heard, newest first (shell/playheads.h).
    TrackTaps taps;
    double tap_frames = 0;
    std::array<PlayHead, HeadTrail::size> heads {};
    std::array<GrainPlace, GrainTrail::size> grains {}; // a cloud's grains heard now, and the marks of those just gone
    float compression = 0;                   // dB the master compressor takes off now (parity phase 7)
    float main_volume = 0;                   // the main volume's gain now (Shell::volume()), after the master strip
    std::array<CompColumn, comp_columns> comp_trail {}; // what it heard and took off, a column every comp_column_ms, oldest first
    // The mixer (docs/MIXER_PLAN.md): each strip's meter by strip number (each side's peak after its level, pan and
    // mute; its compressor's gain reduction, dB), and the selected track's strip's level and reduction over time.
    struct StripShown { float left = 0, right = 0, reduction = 0; };
    std::array<StripShown, strip_channels> strips {};
    std::array<CompColumn, comp_columns> strip_trail {};
    std::array<float, spectrum_bands> spectrum {}; // the mixer's EQ picture: the channel in hand's bands, dB (shell/spectrum_view.h)
    std::array<CompBarColumn, comp_bar_columns> comp_bar {}, comp_ghost {}; // compressor B: this bar, and the one before
    int comp_bar_at = -1;                                                   // the column the transport is at; -1 stopped
    unsigned flex_playing = 0;               // Flex Beat's pad playing, 0 Empty (parity phase 7b)
    // The stock app's Compressor (AppProfile::stock_comp): its input's and output's peaks (left, right), then the gain
    // it takes (1: none). EngineHost::stock_comp_meter().
    std::array<float, 5> stock_comp_meter {0, 0, 0, 0, 1};
    std::array<std::array<PatternSketch, pattern_count>, track_count> sketches {};
    LoadedSample sample;               // the sample in hand: the last pad's, or Chop's
    Overview detail {};                // Trim and Chop zoomed in: the frames detail_from..detail_to as peaks (detail_to 0: none)
    std::array<Overview, 2> detail_sides {}; // the same, left and right apart
    uint32_t detail_from = 0, detail_to = 0;
    std::string zone_file;             // an instrument's zone in hand (UiState::zone): its file, as its regions name it
    // Pads (round 2, pads B): each pad of the bank in view drawn as its own waveform, start to end; a bit a pad that has one.
    std::array<std::array<uint8_t, 32>, 16> pad_waves {};
    uint16_t pad_waves_shown = 0;
    // Step Edit's SOUND panel: the whole sample the step in hand plays (its own, else its pad's).
    std::array<uint8_t, 96> step_wave {};
    bool step_wave_shown = false;
    struct Take {
        uint8_t state = 0;             // TakeRecorder::State
        uint32_t frames = 0, length = 0;
        float level = 0, left = 0, right = 0; // the input's peak, and each side's
        std::array<uint8_t, 128> peaks {};
    } take;
    // Parity phase 6: a render (Bounce::State, frames so far), what Audio Recall holds,
    // whether the source is heard, the speaker quieted by the monitored mic, USB-C input.
    uint8_t render_state = 0;
    uint32_t render_frames = 0;
    uint32_t recall_frames = 0;
    bool monitoring = false, speaker_quieted = false;
    uint8_t usb_state = 0;             // UsbStreamState
    std::vector<HistoryRow> history;   // the undo list's rows, top down, while it is open (shell/history_list.h)
    uint16_t history_redos = 0;        // how many of them are undone: the row of the state in hand
    std::vector<SampleFile> files;     // Samples: the folder listed
    std::string sample_root;           // the card's Samples folder, Melodee/Samples; empty: no card
    std::string files_folder;          // the folder listed (empty: the internal drive's categories)
    bool files_top = true;             // nothing above it (B1 has no job)
    PluginRack::View plugins;          // the PLUG-INS picker: the folder listed
    std::shared_ptr<const schwung::ManagerState> modules; // GET MORE: the catalog it shows (Context::catalog_view()), null none
    PluginPrograms presets;            // PRESETS: the plug-in's programs
    std::vector<std::string> own_sounds; // SOUNDS: the names of the track's engine's sounds of one's own (sound_name())
    std::shared_ptr<const PluginSkin> plugin_skin; // the plug-in in the panel's skin (plugin/plugin_skin.h), null none
    ScreenPicturePtr plugin_picture; // its own screen's newest picture (plugin/plugin_screen.h), null none
    ProjectStore::View projects;       // Project page and Exit
    std::string project_path, project_folder;
    bool dirty = false;
    std::array<int16_t, 16> held_keys {};         // Arp: the first key of each pad held
    uint32_t now = 0;                        // ms, for transient highlights
    // The Looper (docs/LOOPER.md): each loop as the engine shows it, its waveform and its track's meter; the
    // engine on and its clock (ticks), for bar.beat.
    struct LoopShown {
        Looper::View view;
        std::array<uint8_t, looper::peak_columns> peaks {};
        float meter = 0;
    };
    std::array<LoopShown, loop_tracks> loops {};
    bool looper_on = false;
    double loop_tick = 0;
    // The audio device as it runs now (the app fills these from the runtime's session): Settings shows them.
    unsigned audio_rate = 44100, audio_periods = 3, audio_xruns = 0;
    // Screen Mirror as it goes (the runtime's session().mirror): a MirrorState, the size offered, whether a larger
    // size fell back to 640 x 480 (no encoder), whether it goes over the USB-C network (firmware 1.4: no webcam).
    // Settings' SCREEN shows it under its rows.
    uint8_t mirror_state = 0;
    unsigned mirror_width = 0, mirror_height = 0;
    bool mirror_fallback = false;
    bool mirror_held = false;    // a change asked for waits: a computer shows the camera
    bool mirror_network = false; // the stream at melodee.local/mirror (web/web_app.h) instead of a webcam
    // System (round 2, about C): how the machine is doing, filled by the app (melodee_app.cpp).
    struct Machine {
        std::array<uint8_t, 8> core_load {}; // each core busy, percent, over the last half second
        uint8_t cores = 0;                   // 0: not read yet
        float render_load = 0;               // the audio blocks' share of their time (the recent peak)
        bool card = false;                   // a card is in and Melodee's
        uint64_t card_free = 0, card_total = 0;
        unsigned stream_late = 0;            // times the card could not stream a sample in time (an SFZ's)
        uint8_t plugins = 0;                 // plug-ins loaded
        float plugins_load = 0;              // their share of the audio time
        std::array<float, track_count> track_load {}; // each track's share of a block (roadmap P2), as render_load
        unsigned pdc_frames = 0;             // roadmap P4: what plug-in delay compensation holds everything back by
        unsigned usb_devices = 0;            // number of connected USB devices
        std::string usb_device;              // the first one's name (its product string, or vendor:product)
        std::vector<std::string> usb_cards;  // the USB DEVICE page: the USB audio devices' names
        unsigned usb_card_rate = 0;          // the one in use: its stream's rate (0 not streaming)
        bool usb_card_in = false, usb_card_out = false; // it records, it plays
        std::string network;                 // SYSTEM, NETWORK: how the USB Ethernet adapter or the iPhone is doing (net/adapter.h network_words())
        bool network_online = false;         // it is online: `network` is its address
        std::string network_pin;             // what the web page asks a device on that network for (net/page_access.h)
        float usb_in_peak = 0, usb_out_peak = 0; // since the last frame: what it sent (after IN GAIN), what it was sent
    } machine;
    std::array<float, modulator_count> mod_values {}; // roadmap P4: each modulator's value now (EngineHost::modulator_value)
    // Freeze plan F2c: each track's freeze (FRZN) and prints kept (PRNT records), the print engine's job as far as it
    // has gone, each track's share of a block when it was frozen (0: not known), and the tracks the audio thread
    // plays prints for now (a bit each).
    std::array<TrackFreeze, track_count> freeze {};
    std::array<uint16_t, track_count> prints_kept {};
    PrintProgress print {};
    StemsProgress stems {}; // the STEMS sheet's job (shell/stems.h)
    std::array<float, track_count> live_load {};
    uint32_t printing_tracks = 0;
    uint32_t thawing = 0; // freeze plan F2d: deep-frozen tracks whose plug-ins load again (a bit each)
    std::array<uint8_t, 96> print_peaks {}; // the selected track's pattern playing, its print in small (PrintPeaks)
    bool print_peaks_known = false;
    const Track& track() const { return project.tracks[ui.track % track_count]; }
};

} // namespace melodee
