// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include "drivers/screen_mirror.h"
#include "melodee/engine/click_sounds.h"
#include "melodee/model/input_config.h"
#include "melodee/model/midi_config.h"
#include "melodee/ui/faces.h"
#include "melodee/ui/palettes.h"
#include "melodee/shell/screensaver.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>

// Melodee's own settings, not the project's: how the pads respond and
// light, whether their pressure is used, how the knobs, Knob FX and the fader take over a value, the screen and where its
// place bar sits, the audio
// device's rate and buffer, whether USB-C's main mix follows the main volume knob, and the MPC's recording toggles
// (Shift + Pad 4 Count-In, Shift + Pad 10 Rec Quantize), what Double Seq puts in the new half and Input Config (Shift + Sample), and Screen Mirror
// (the screen as a USB webcam, or a network stream on firmware 1.4, drivers/screen_mirror.h, and its size), File sharing (the card as a network drive,
// drivers/file_share.h), and whether the USB-C port is a USB host (never kept: Off at every start). Kept as key=value lines in the
// `settings` file next to the projects (with the project to open at start).
namespace melodee {

// How a knob or the fader takes over a value it does not sit at (the MPC's
// MIDI Config): Pickup waits until it reaches the value, Scaled moves the
// value the way the control goes, scaled so the two meet at the end of its
// travel, Instant jumps to the control (parity phase 8; shell/takeover.h).
enum class Takeover : uint8_t { Pickup, Scaled, Instant, Count };
inline const char* takeover_name(Takeover t) {
    static const char* const names[] {"Pickup", "Scaled", "Instant"};
    return names[unsigned(t) % unsigned(Takeover::Count)];
}

struct Settings {
    enum Row : uint8_t { Palette, PadResponse, PadPressure, PadLights, KnobTakeover, KnobFxTakeover, FaderTakeover, DoubleSeq, CaptureBars, CaptureQuantize,
                         Screen, PlaceBarRow, SampleRate,
                         AudioBuffer, RecallGrabRow, RecallGap, RecallTrimEnd, TakeAutoEnd, AutoEndAfter, SilenceBelow, Mirror, MirrorSize, MirrorRate, PadFade, TapLight, RepeatVelocity, SeqFollow, Font, RecQuantize, UsbVolume, UsbDirect, DirectLevel, Autosave, NotePreview, MuteKind, PluginSkins, UsbOut, FileSharingRow, ScreensaverRow, SeqPads, MuteQuantize, FaderLock, RecallLength, ScreensaverArt, Launch, Sequences, ShelfOrder, UsbPort, UsbDevOut, UsbDevLevel, UsbDevGain, SliceFade, StickGesture, KeyRepeat, HintBar, MetronomeSound, PadColours, Rows };
    // FEATURES (shell/features.h; Settings' K1): Full shows every page, Basic the stock app's pages plus tracks,
    // plug-ins, the mixer and Song. Full unless the file says Basic: a first install, and a file without the row
    // (from before it, or never saved with a setting changed), start on Full (read()).
    bool full_features = true;
    uint8_t lessons_done = 0; // a bit a lesson finished (shell/lesson.h): its check on LEARN
    bool usage_log = false;   // Settings' doors, K2 USAGE LOG: what the hands do, kept in Melodee/Usage (shell/usage_log.h)
    uint8_t pad_response = 1; // 0 soft, 1 medium, 2 hard, 3 full level (127, Shift + Pad 1), 4 light; light is the list's first (choice())
    uint8_t response_before = 1; // what Shift + Pad 1 goes back to
    bool count_in = false;    // a bar before Seq Record records (phase 2)
    bool rec_quantize = true; // recorded notes onto the pattern's Q, as the MPC (Shift + Pad 10, or SEQ's Rec quantize row)
    bool zero_snap = true;    // Chop's cuts onto zero crossings, always (shell/chop.h; the file's row kept for older builds)
    uint8_t slice_play = 0;   // Chop's TO PADS: the last playback picked, 0 Poly, 1 Mono, 2 Thru, 3 Kit (shell/chop.h SlicePlay)
    bool slice_pattern = true; // and whether it writes a pattern of the slices too (Live's Slice to New MIDI Track)
    uint8_t chop_mode = 0;    // Chop's K3: the type picked last, which a sample with no chop of its own opens on (model/chop_slices.h ChopMode)
    bool chop_preview = true; // Chop's B2 PREVIEW: a cut moved by the wheel or K1 / K2 plays its slice once it is still (Context::chop_tick)
    bool stems_best = true;   // STEMS' B2 BEST: up to 16 kHz in two passes, about three times as long (shell/stems.h)
    uint8_t stems_make = 0;   // STEMS' K1 MAKE: which stems land, and which of them mixed (shell/stems.h StemsMake; issue 144)
    bool preview = false;     // the sample browser's B3 PREVIEW: each file plays as the cursor lands on it
    std::array<char, 512> name_words {}; // the words of names typed and kept, the last one last, spaces between: first on the Name sheet's keys (shell/t9.h)
    bool name_abc = false;    // the Name sheet's pad 8 as last used: T9 off (kept with the next name saved)
    uint8_t project_sort = 0; // the Project list's K2 SORT: 0 newest first, 1 by name; kept through loads and restarts (issue 152)
    uint8_t preview_level = 100; // and how loud: the fader while Samples is in view, 0..127, 100 as the file is (+6 dB at 127)
    // The main volume's place, 0..127 (surface/controls.h's square taper; 106 about the 0.7 a first start has): kept
    // for a knob with no place of its own (the Move's endless one turns from it), so a start is as loud as the last
    // stop. An MPC's pot sets it where it sits as it reports (Shell::main_volume_to()).
    uint8_t main_volume = 106;
    bool double_copies = true; // Double Seq (Shift + Pad 3): the new half plays the notes again (the MPC's way), or starts empty
    // Capture (Shift + Seq Record; round 2, capture C): how many of the last bars played it keeps (roadmap P5: 0 Auto,
    // the phrase as long as it is), and how it puts them on the grid: 0 as played, 1 onto sixteenths, 2 onto eighths.
    static constexpr std::array<uint8_t, 7> capture_lengths {{0, 1, 2, 4, 8, 16, 32}};
    uint8_t capture_bars = 0, capture_quantise = 1;
    uint8_t click = 0;        // the metronome: 0 off, 1 on, 2 only while Seq Record (Shift + Tap Tempo)
    uint8_t click_level = 40;
    uint8_t click_sound = 0;  // and what it plays, a ClickSound (core engine/click_sounds.h): Beep unless the file says
    // The stock app's Project Defaults an app with app_profile stock_sequencer reads from its settings file (never
    // written, not in Melodee's file): a sequence not made yet's length in bars and time signature.
    uint8_t stock_sequence_bars = 2, stock_signature_beats = 4, stock_signature_unit = 4;
    uint16_t stock_sequence_tempo = 1280; // and its tempo (tenths: ProjectDefaults.defaultTempo)
    bool full_level() const { return pad_response == 3; }
    // Shift + Pad 1: full level on, or back to the curve it came from.
    void toggle_full_level() {
        if (full_level()) pad_response = response_before == 3 ? 1 : response_before;
        else { response_before = pad_response; pad_response = 3; }
    }
    bool pressure = true;     // off: the pads send no pressure (synths, Pad FX depth)
    // Note Repeat's velocity: Strike, every repeat as hard as the pad was struck; Pressure, each as hard as the pad is
    // held then. Full Level plays them all at 127 either way.
    bool repeat_pressure = false;
    bool repeats_by_pressure() const { return repeat_pressure && pressure && !full_level(); }
    uint8_t pad_lights = 0;   // 0 track colours, 1 white, 2 off
    bool pad_vivid = false;   // Pad colours: the sixteen without their white (issue 145; shell/pad_light.h vivid)
    // How fast a pad's light fades when its sound stops or it is let go (shell/pad_lights.cpp): ms, one of fades.
    static constexpr std::array<uint16_t, 4> fades {{60, 100, 150, 250}};
    uint8_t pad_fade = 1;
    uint32_t fade_ms() const { return fades[pad_fade % fades.size()]; }
    // Issue 82: how long a one shot's slice or trimmed region fades in and out where it is cut inside its file
    // (core engine/sampler.h edge_frames), ms, one of slice_fades. 2 ms as before the row; longer for cuts that still
    // click (bass, DC, noise).
    static constexpr std::array<uint8_t, 4> slice_fades {{2, 5, 10, 20}};
    uint8_t slice_fade = 0;
    unsigned slice_fade_ms() const { return slice_fades[slice_fade % slice_fades.size()]; }
    bool tap_light = true;    // Tap Tempo flashes on the beat while playing
    // Background save (shell/autosave.h, issue 18): On, the project saves itself a moment after the controls rest; Off,
    // only SAVE writes it, and what was not saved can be put back with REVERT or left behind (New, Load, Exit).
    bool autosave = true;
    // Step Edit and Roll while the pattern plays (shell/step_edit.cpp seq_follow): 0 Off, they stay where they are;
    // 1 Page, the caret goes to the same step of the bar that plays when a new bar starts; 2 Step, the caret on the
    // step that plays.
    uint8_t seq_follow = 0;
    // Plug-in screens: a plug-in's own screen (shell/screen_view.h) and page files' skins (docs/PLUGIN_PAGES.md, Skins);
    // off, Melodee's own pages for every plug-in. Kept as plugin_skins, its first name.
    bool plugin_skins = true;
    // Note preview (shell/note_preview.h): a note written or moved on Step Edit or Roll without a pad playing it is
    // heard once (a step set in STEPS, a held step's or the marked notes' pitch, a paste).
    bool note_preview = true;
    // Mute (issue 27): Audio, a muted track or kit pad is silent at once, as on the MPC; Notes, it starts no new notes
    // and what it plays rings on (a MIDI track's notes end on their own), as on Elektron machines.
    bool note_mutes = false;
    // Mute quantize (issue 40): On, while the transport runs a track's mute or solo and a kit pad's mute wait for the
    // next step of the pattern's Q (Context::mute_grid()); Off, at once. Before the row mutes followed Rec quantize,
    // so a file without it takes Rec quantize's value (read()).
    bool mute_quantize = true;
    // A game controller in place of the surface (melodee/console/, Settings' CONTROLLER door where one drives it):
    // the right stick circled or pushed and held (D4), how fast a held key repeats (slow, normal, fast), the hint bar.
    uint8_t stick_gesture = 0, key_repeat = 1;
    bool hint_bar = true;
    // Seq + pad (issue 50): Patterns, Seq held's pads launch the selected track's patterns and Shift + pad a sequence;
    // Sequences, the other way round, for live play (shell/sequences.h). Patterns' own pads stay patterns.
    bool seq_pads_sequences = false;
    // Launch (shell/launch_at.cpp): Pattern end, while playing a pattern launched by hand takes over as the pattern
    // playing on its track ends and a sequence as the longest playing ends, on the first bar line at or after that
    // pass's end (the stock app's); Next bar, on the next bar. A file without the row: Pattern end.
    bool launch_at_end = true;
    // Sequences: Off (the default), patterns only: no sequence is in hand, a pattern picked or a mute set by hand is
    // kept in none, the SEQ hub has no Sequences page and nothing launches a sequence; each track stays on the
    // pattern it was put on (Track::pattern, in the project). On: sequences as roadmap P5 has them
    // (shell/sequences.h sequences_on). What a project's sequences keep stays in its file either way.
    bool sequences = false;
    // The MPC's defaults: Scaled for the knobs and Knob FX, Pickup for the fader. Before parity
    // phase 8 one row, "Knob pickup" (key pickup): off reads as Instant for all three.
    Takeover knob_takeover = Takeover::Scaled, knob_fx_takeover = Takeover::Scaled, fader_takeover = Takeover::Pickup;
    // Fader lock (KNOBS, or B1 LOCK on the Fader page): the fader moves the volume of the selected track's last pad hit
    // on every page but the mixer, which keeps the level of the channel in hand; a track with no pads, its level.
    // Pots turned and the track's fader target do not change it (shell/fader_job.h). Off by default.
    bool fader_lock = false;
    uint8_t screen = 100;     // brightness, 20..100 %
    uint8_t palette = 0;      // the screen's colours: ui/palettes.h (0 NIGHT)
    uint8_t font = 0;         // the screen's typeface: ui/font_data.h (0 Rubik)
    bool place_bottom = false; // the place bar (shell/place_bar.h): under the knob cards, else between the soft keys and the header
    // The audio device (App::audio_format()): its rate, and the 128-frame periods queued ahead of the jacks. More
    // periods ride out a slow block (no crackle) and are heard later; a higher rate costs more CPU a second.
    static constexpr std::array<unsigned, 3> rates {{44100, 48000, 96000}};
    static constexpr std::array<uint8_t, 5> buffers {{2, 3, 4, 6, 8}}; // periods: 256, 384, 512, 768, 1024 frames
    uint32_t audio_rate = 44100;
    uint8_t audio_periods = 3;
    // USB volume: what a computer records over USB-C (channels 1 and 2) at full main volume, the knob left out
    // (Full), or as the jacks play it (Knob).
    bool usb_full = true;
    // USB-C in: Direct, heard straight at the jacks a few milliseconds after it comes, dry, at the direct level
    // (drivers/direct_monitor.h), wherever Melodee would play it (a MIDI track's AUDIO input with MONITOR on, Input
    // Config's Monitor, a loop on it); Tracks, through those, with their effects, about 8 ms later.
    bool usb_direct = true;
    // USB OUT: what a computer records over USB-C after the mix (channels 1 and 2): Tracks, tracks 1-16 one mono
    // channel each (3-18); Submixes, submixes 1-8 in stereo (3-4 the first, up to 17-18), each as it joins the master.
    // Both are 18 channels, so a change needs no new connection.
    bool usb_submixes = false;
    static constexpr std::array<int8_t, 9> direct_levels {{-24, -18, -12, -9, -6, -3, 0, 3, 6}}; // dB
    uint8_t direct_level = 6; // 0 dB
    float direct_gain() const { return std::pow(10.0f, float(direct_levels[direct_level % direct_levels.size()]) / 20.0f); }
    // USB-C port role: 0 off = gadget (peripheral, as the stock app) and 1 on = host. Changed in Settings'
    // SYSTEM door: and the new role is applied at once (shell/usb_host.cpp).
    uint8_t usb_port = 0;
    // Opt-in persistence for USB host mode at boot (off by default; card-local usb_host_boot=1 in Melodee/settings,
    // intentionally NOT emitted by Settings::text() so it never transfers across swapped SD cards).
    bool usb_host_boot = false;
    // The USB DEVICE page (SYSTEM, DEVICES, Push): the audio device in use on the port while it is a USB host, and its
    // three cards: where the main mix plays (0 the jacks, 1 the device, 2 both), the device's out level after MAIN
    // VOLUME (-24..+6 dB) and the gain on what it sends in (-24..+24 dB). Kept per device name (usb_dev_kept, the
    // last eight), so the same device plugged in again finds its levels.
    static constexpr int usb_level_min = -24, usb_level_max = 6, usb_gain_min = -24, usb_gain_max = 24;
    struct UsbDevKeep { std::array<char, 40> name {}; uint8_t out = 2; int8_t level = 0, gain = 0; };
    std::array<char, 40> usb_dev_name {}; // "" while none is in use
    uint8_t usb_dev_out = 2;
    int8_t usb_dev_level = 0, usb_dev_gain = 0;
    std::array<UsbDevKeep, 8> usb_dev_kept {};
    std::string usb_dev() const { return std::string(usb_dev_name.data()); }
    float usb_dev_level_gain() const { return std::pow(10.0f, float(usb_dev_level) / 20.0f); }
    float usb_dev_in_gain() const { return std::pow(10.0f, float(usb_dev_gain) / 20.0f); }
    // A device in use (its card's name; "" none): its kept cards, else Both, 0 dB, 0 dB.
    void use_usb_device(const std::string& name) {
        if (name == usb_dev()) return;
        std::snprintf(usb_dev_name.data(), usb_dev_name.size(), "%s", name.c_str());
        usb_dev_out = 2; usb_dev_level = 0; usb_dev_gain = 0;
        for (const auto& k : usb_dev_kept)
            if (k.name[0] && name == k.name.data()) { usb_dev_out = k.out % 3; usb_dev_level = k.level; usb_dev_gain = k.gain; }
    }
    // The device's cards changed: kept under its name (first in the list; the oldest goes past eight).
    void keep_usb_device() {
        if (!usb_dev_name[0]) return;
        UsbDevKeep now {usb_dev_name, usb_dev_out, usb_dev_level, usb_dev_gain};
        unsigned at = unsigned(usb_dev_kept.size()) - 1;
        for (unsigned i = 0; i < usb_dev_kept.size(); ++i)
            if (!std::string(usb_dev_kept[i].name.data()).compare(usb_dev_name.data())) { at = i; break; }
        for (unsigned i = at; i > 0; --i) usb_dev_kept[i] = usb_dev_kept[i - 1];
        usb_dev_kept[0] = now;
    }
    // Screen Mirror: the screen offered to a computer over USB-C as a webcam, at one of ScreenMirror's sizes, the
    // screen times a whole number (0 320 x 240, 1 640 x 480, 2 1280 x 720, 3 1280 x 960), 30 or 60 fps. Off until
    // asked for: on or off, another size or rate rebinds the USB gadget (about a second without USB audio and MIDI).
    // Firmware 1.4 has no webcam: the same rows serve an MJPEG stream over the USB-C network instead
    // (base drivers/mirror_stream.h), shown at melodee.local/mirror (web/web_app.h); no rebind.
    bool mirror = false;
    // File sharing: the card as a network drive (SMB) for the computer on USB-C, at smb://melodee.local, while it is
    // the MPC's (base drivers/file_share.h). Off until turned on: a guest may write the whole card; off closes the
    // computer's connection. Kept as file_sharing_on: the file_sharing line before 1.0.0 was written whether or not
    // anyone chose it, so it is not read and sharing starts off once.
    bool file_sharing = false;
    // Screensaver (shell/screensaver.h): the minutes the controls rest before the logo bounces over the screen, one
    // of screensaver::minutes; 0 Off.
    uint8_t screensaver = 0;
    // Screensaver art: what bounces, the Melodee logo or the selected track's cover (ui/covers.h: its kit's or
    // keygroup's expansion picture); a track without one shows the logo.
    bool saver_cover = false;
    // The Expansions folder's order (and any folder listed as it, shell/packs.h): 0 Track type (packs holding the
    // track's kind first, then by name; by name until every pack was read once), 1 Name, 2 Maker (Expansion.xml's
    // <manufacturer>, then name; packs not read yet by name after them). Issue 105.
    uint8_t shelf_order = 0;
    uint8_t mirror_size = 3;  // 1280 x 960: the sharpest (1280 x 720 is stretched soft in a Retina window)
    uint8_t mirror_fps = 30;  // 30 or 60
    ScreenMirrorMode mirror_mode() const {
        unsigned n = mirror_size % ScreenMirror::size_count;
        return {mirror, ScreenMirror::widths[n], ScreenMirror::heights[n], mirror_fps == 60 ? 60u : 30u};
    }
    InputConfig input;        // Input Config: what Sample Record and Audio Recall hear (parity phase 6)
    SamplingPrefs sampling;   // how Audio Recall cuts the ring, and when a Free take ends on its own
    MidiConfig midi;          // MIDI Config (Shift + Pad 8, parity phase 9)
    bool scale_keys = false;  // MIDI Config's Scale on white keys: MIDI in's white keys play the scale (shell/scale_keys.h)
    // The stock app's 16 Levels (app_profile stock_levels): its scale (core model/scales.h stock_scales(), 0 Chromatic)
    // and the pad of the sample's own pitch (0-15, pad 4), its settings file's SixteenLevelsScale and
    // SixteenLevelsOriginalPad. Written into Settings' text only when not these, so Melodee's file has neither.
    uint8_t stock_levels_scale = 0, stock_levels_origin = 3;
    // The stock app's fader (app_profile stock_fader, shell/stock_fader.h): on, and its target 0-6, its settings file's
    // AC50FaderProperties.Enabled and .TargetMapping. Written into Settings' text only when not these.
    bool stock_fader_on = true;
    uint8_t stock_fader_target = 0;
    // Starred factory sounds, by engine (EngineKind's order), for the Sounds page's FAVOURITES.
    static constexpr unsigned engines = 11, sounds = 256; // a row per EngineKind (MIDI the eighth, PLUGIN the ninth, KEYGROUP the tenth, AUDIO the eleventh)
    std::array<std::bitset<sounds>, engines> favourites {};
    bool favourite(unsigned engine, unsigned sound) const { return engine < engines && sound < sounds && favourites[engine][sound]; }
    void toggle_favourite(unsigned engine, unsigned sound) { if (engine < engines && sound < sounds) favourites[engine].flip(sound); }

    // MIDI Config's Reset Factory Settings: every setting back to how Melodee comes, the starred sounds,
    // FEATURES and USAGE LOG kept.
    void reset_factory() {
        auto kept = favourites;
        bool full = full_features;
        uint8_t lessons = lessons_done;
        bool usage = usage_log;
        *this = Settings {};
        favourites = kept;
        full_features = full;
        lessons_done = lessons;
        usage_log = usage;
    }

    static const char* row_name(unsigned row) {
        static const char* names[] {"Palette", "Pad response", "Pad pressure", "Pad lights", "Knob takeover", "Knob FX takeover",
                                    "Fader takeover", "Double Seq", "Capture bars", "Capture quantize", "Brightness", "Place bar", "Sample rate", "Audio buffer", "Recall grab", "Recall gap",
                                    "Recall trim end", "Take auto end", "Auto end after", "Silence below", "Screen mirror", "Resolution", "Frame rate",
                                    "Pad fade", "Tap Tempo light", "Repeat velocity", "Follow", "Font", "Rec quantize", "USB volume",
                                    "USB-C in", "Direct level", "Autosave", "Note preview", "Mute", "Plug-in screens", "USB out", "File sharing", "Screensaver", "Seq + pad", "Mute quantize", "Fader lock", "Recall length", "Screensaver art", "Launch", "Scenes", "Expansions", "USB host", "Out to", "Out level", "In gain", "Slice fade",
                                    "Right stick", "Key repeat", "Hint bar", "Metronome", "Pad colours"};
        return names[row % Rows];
    }
    std::string value_text(unsigned row) const {
        static const char* responses[] {"Light", "Soft", "Medium", "Hard", "Full level"};
        static const char* lights[] {"Track colours", "White", "Off"};
        switch (row) {
        case Palette: return ui::palettes[palette % ui::palettes.size()].name;
        case Font: { // a palette with a face of its own (LCD) shows that one
            int own = ui::palettes[palette % ui::palettes.size()].face;
            return ui::faces[own >= 0 ? unsigned(own) : font % ui::face_choices].name;
        }
        case PadResponse: return responses[choice(PadResponse)];
        case PadPressure: return pressure ? "On" : "Off";
        case PadLights: return lights[pad_lights % 3];
        case PadColours: return pad_vivid ? "Vivid" : "Normal";
        case KnobTakeover: return takeover_name(knob_takeover);
        case KnobFxTakeover: return takeover_name(knob_fx_takeover);
        case FaderTakeover: return takeover_name(fader_takeover);
        case DoubleSeq: return double_copies ? "Copy notes" : "Empty";
        case CaptureBars: return !capture_bars ? std::string("Auto") : std::to_string(capture_bars) + (capture_bars == 1 ? " bar" : " bars");
        case CaptureQuantize: return capture_quantise == 0 ? "As played" : capture_quantise == 1 ? "1/16" : "1/8";
        case PlaceBarRow: return place_bottom ? "Bottom" : "Top";
        case SampleRate: return audio_rate == 44100 ? "44.1 kHz" : std::to_string(audio_rate / 1000) + " kHz";
        case AudioBuffer: { // the frames queued, and how late that is heard at the rate chosen
            unsigned frames = 128u * audio_periods;
            char text[32];
            std::snprintf(text, sizeof(text), "%u  %.1f ms", frames, 1000.0 * frames / audio_rate);
            return text;
        }
        case RecallLength: { uint32_t at = sampling.recall_seconds(); return at < 60 ? std::to_string(at) + " s" : std::to_string(at / 60) + " min"; }
        case RecallGrabRow: return recall_grab_name(sampling.grab);
        case RecallGap: return seconds_text(SamplingPrefs::gap_seconds[sampling.gap % SamplingPrefs::gap_count]);
        case RecallTrimEnd: return sampling.trim_end ? "On" : "Off";
        case TakeAutoEnd: return auto_end_name(sampling.auto_end);
        case AutoEndAfter: return seconds_text(SamplingPrefs::end_seconds[sampling.end_after % SamplingPrefs::end_count]);
        case SilenceBelow: return std::to_string(sampling.silence_db()) + " dB";
        case Mirror: return mirror ? "On" : "Off";
        case MirrorSize: { auto m = mirror_mode(); return std::to_string(m.width) + " x " + std::to_string(m.height); }
        case MirrorRate: return std::to_string(mirror_mode().fps) + " fps";
        case PadFade: return std::to_string(fade_ms()) + " ms";
        case SliceFade: return std::to_string(slice_fade_ms()) + " ms";
        case TapLight: return tap_light ? "On" : "Off";
        case Autosave: return autosave ? "On" : "Off";
        case NotePreview: return note_preview ? "On" : "Off";
        case MuteKind: return note_mutes ? "Notes" : "Audio";
        case MuteQuantize: return mute_quantize ? "On" : "Off";
        case Launch: return launch_at_end ? "Clip end" : "Next bar";
        case Sequences: return sequences ? "On" : "Off";
        case ShelfOrder: { static const char* orders[] {"Track type", "Name", "Maker"}; return orders[shelf_order % 3]; }
        case FaderLock: return fader_lock ? "On" : "Off";
        case StickGesture: return stick_gesture ? "Push, hold" : "Circle";
        case KeyRepeat: return key_repeat == 0 ? "Slow" : key_repeat == 2 ? "Fast" : "Normal";
        case HintBar: return hint_bar ? "On" : "Off";
        case MetronomeSound: return click_sound_name(click_sound);
        case SeqPads: return seq_pads_sequences ? "Scenes" : "Clips";
        case PluginSkins: return plugin_skins ? "On" : "Off";
        case RepeatVelocity: return repeat_pressure ? "Pressure" : "Strike";
        case SeqFollow: return seq_follow == 1 ? "Page" : seq_follow == 2 ? "Step" : "Off";
        case RecQuantize: return rec_quantize ? "On" : "Off";
        case UsbVolume: return usb_full ? "Full" : "Knob";
        case UsbDirect: return usb_direct ? "Direct" : "Tracks";
        case UsbOut: return usb_submixes ? "Submixes" : "Tracks";
        case FileSharingRow: return file_sharing ? "On" : "Off";
        case ScreensaverArt: return saver_cover ? "Cover" : "Logo";
        case ScreensaverRow: {
            unsigned wait = screensaver::minutes[screensaver % screensaver::minutes.size()];
            return wait ? std::to_string(wait) + " min" : std::string("Off");
        }
        case DirectLevel: { int db = direct_levels[direct_level % direct_levels.size()]; return (db > 0 ? "+" : "") + std::to_string(db) + " dB"; }
        case UsbPort: return usb_port == 1 ? "On" : "Off";
        case UsbDevOut: return usb_dev_out % 3 == 0 ? std::string("Jacks") : usb_dev_out % 3 == 2 ? std::string("Both") : usb_dev_name[0] ? usb_dev() : std::string("Device");
        case UsbDevLevel: return (usb_dev_level > 0 ? "+" : "") + std::to_string(usb_dev_level) + " dB";
        case UsbDevGain: return (usb_dev_gain > 0 ? "+" : "") + std::to_string(usb_dev_gain) + " dB";
        default: return std::to_string(screen) + " %";
        }
    }
    // One step along a row.
    void step(unsigned row, int way) {
        switch (row) {
        case Palette: palette = uint8_t(step_in(palette % ui::palettes.size(), unsigned(ui::palettes.size()), way)); break;
        case Font: font = uint8_t(step_in(font % ui::face_choices, ui::face_choices, way)); break;
        case PadResponse: set_choice(row, unsigned(int(choice(row)) + 5 + way) % 5); break;
        case PadPressure: pressure = !pressure; break;
        case PadLights: pad_lights = uint8_t((pad_lights + 3 + way) % 3); break;
        case PadColours: pad_vivid = !pad_vivid; break;
        case KnobTakeover: knob_takeover = step_takeover(knob_takeover, way); break;
        case KnobFxTakeover: knob_fx_takeover = step_takeover(knob_fx_takeover, way); break;
        case FaderTakeover: fader_takeover = step_takeover(fader_takeover, way); break;
        case DoubleSeq: double_copies = !double_copies; break;
        case CaptureBars: capture_bars = capture_lengths[step_in(capture_index(), unsigned(capture_lengths.size()), way)]; break;
        case CaptureQuantize: capture_quantise = uint8_t(step_in(capture_quantise, 3, way)); break;
        case PlaceBarRow: place_bottom = !place_bottom; break;
        case Screen: screen = uint8_t(std::clamp(int(screen) + way * 10, 20, 100)); break;
        case SampleRate: audio_rate = rates[size_t(std::clamp(rate_index() + (way < 0 ? -1 : 1), 0, int(rates.size()) - 1))]; break;
        case AudioBuffer: audio_periods = buffers[size_t(std::clamp(buffer_index() + (way < 0 ? -1 : 1), 0, int(buffers.size()) - 1))]; break;
        case RecallLength: sampling.length = uint8_t(step_in(sampling.length % SamplingPrefs::length_count, SamplingPrefs::length_count, way)); break;
        case RecallGrabRow: sampling.grab = RecallGrab(step_in(unsigned(sampling.grab), unsigned(RecallGrab::Count), way)); break;
        case RecallGap: sampling.gap = uint8_t(step_in(sampling.gap, SamplingPrefs::gap_count, way)); break;
        case RecallTrimEnd: sampling.trim_end = !sampling.trim_end; break;
        case TakeAutoEnd: sampling.auto_end = AutoEnd(step_in(unsigned(sampling.auto_end), unsigned(AutoEnd::Count), way)); break;
        case AutoEndAfter: sampling.end_after = uint8_t(step_in(sampling.end_after, SamplingPrefs::end_count, way)); break;
        case SilenceBelow: sampling.silence = uint8_t(step_in(sampling.silence, SamplingPrefs::silence_count, way)); break;
        case Mirror: mirror = !mirror; break;
        case MirrorSize: mirror_size = uint8_t(step_in(mirror_size % ScreenMirror::size_count, ScreenMirror::size_count, way)); break;
        case MirrorRate: mirror_fps = way < 0 ? 30 : 60; break;
        case PadFade: pad_fade = uint8_t(step_in(pad_fade % fades.size(), unsigned(fades.size()), way)); break;
        case SliceFade: slice_fade = uint8_t(step_in(slice_fade % slice_fades.size(), unsigned(slice_fades.size()), way)); break;
        case TapLight: tap_light = !tap_light; break;
        case Autosave: autosave = !autosave; break;
        case NotePreview: note_preview = !note_preview; break;
        case MuteKind: note_mutes = !note_mutes; break;
        case MuteQuantize: mute_quantize = !mute_quantize; break;
        case Launch: launch_at_end = !launch_at_end; break;
        case Sequences: sequences = !sequences; break;
        case ShelfOrder: shelf_order = uint8_t(step_in(shelf_order % 3u, 3, way)); break;
        case FaderLock: fader_lock = !fader_lock; break;
        case StickGesture: stick_gesture = !stick_gesture; break;
        case KeyRepeat: key_repeat = uint8_t(step_in(key_repeat % 3, 3, way)); break;
        case HintBar: hint_bar = !hint_bar; break;
        case MetronomeSound: click_sound = uint8_t(step_in(click_sound % click_sound_count, click_sound_count, way)); break;
        case SeqPads: seq_pads_sequences = !seq_pads_sequences; break;
        case PluginSkins: plugin_skins = !plugin_skins; break;
        case RepeatVelocity: repeat_pressure = !repeat_pressure; break;
        case SeqFollow: seq_follow = uint8_t(step_in(seq_follow % 3, 3, way)); break;
        case RecQuantize: rec_quantize = !rec_quantize; break;
        case UsbVolume: usb_full = !usb_full; break;
        case UsbDirect: usb_direct = !usb_direct; break;
        case UsbOut: usb_submixes = !usb_submixes; break;
        case FileSharingRow: file_sharing = !file_sharing; break;
        case ScreensaverArt: saver_cover = !saver_cover; break;
        case ScreensaverRow: screensaver = uint8_t(step_in(screensaver % screensaver::minutes.size(), unsigned(screensaver::minutes.size()), way)); break;
        case DirectLevel: direct_level = uint8_t(step_in(direct_level % direct_levels.size(), unsigned(direct_levels.size()), way)); break;
        case UsbDevOut: usb_dev_out = uint8_t(step_in(usb_dev_out % 3u, 3, way)); break;
        case UsbDevLevel: usb_dev_level = int8_t(std::clamp(int(usb_dev_level) + (way < 0 ? -1 : 1), usb_level_min, usb_level_max)); break;
        case UsbDevGain: usb_dev_gain = int8_t(std::clamp(int(usb_dev_gain) + (way < 0 ? -1 : 1), usb_gain_min, usb_gain_max)); break;
        case UsbPort: {
            // Allow the new value to roll around - use choices() to find the number of options
            int n_choices = choices(row);
            usb_port = ((int(usb_port) + way) % n_choices + n_choices) % n_choices;
            break;
        }
        default: break;
        }
    }
    // A row's values as a list, for K1 (pages/settings_page.cpp): how many, which one it is at, and set to one.
    // On / Off rows are Off first; Brightness goes 20 to 100 % in tens.
    unsigned choices(unsigned row) const {
        switch (row) {
        case Palette: return unsigned(ui::palettes.size());
        case Font: return ui::face_choices;
        case PadResponse: return 5;
        case PadLights: case CaptureQuantize: case SeqFollow: case ShelfOrder: return 3;
        case KnobTakeover: case KnobFxTakeover: case FaderTakeover: return unsigned(Takeover::Count);
        case CaptureBars: return unsigned(capture_lengths.size());
        case Screen: return 9;
        case ScreensaverRow: return unsigned(screensaver::minutes.size());
        case SampleRate: return unsigned(rates.size());
        case AudioBuffer: return unsigned(buffers.size());
        case RecallLength: return SamplingPrefs::length_count;
        case RecallGrabRow: return unsigned(RecallGrab::Count);
        case RecallGap: return SamplingPrefs::gap_count;
        case TakeAutoEnd: return unsigned(AutoEnd::Count);
        case AutoEndAfter: return SamplingPrefs::end_count;
        case SilenceBelow: return SamplingPrefs::silence_count;
        case MirrorSize: return ScreenMirror::size_count;
        case PadFade: return unsigned(fades.size());
        case SliceFade: return unsigned(slice_fades.size());
        case KeyRepeat: return 3;
        case MetronomeSound: return click_sound_count;
        case DirectLevel: return unsigned(direct_levels.size());
        case UsbPort: return 2;
        case UsbDevOut: return 3;
        case UsbDevLevel: return unsigned(usb_level_max - usb_level_min + 1);
        case UsbDevGain: return unsigned(usb_gain_max - usb_gain_min + 1);
        default: return row < Rows ? 2 : 1; // On / Off, and the two-way rows
        }
    }
    unsigned choice(unsigned row) const {
        switch (row) {
        case Palette: return palette % ui::palettes.size();
        case Font: return font % ui::face_choices;
        case PadResponse: return (pad_response + 1u) % 5;
        case PadPressure: return pressure;
        case PadLights: return pad_lights % 3u;
        case PadColours: return pad_vivid;
        case KnobTakeover: return unsigned(knob_takeover);
        case KnobFxTakeover: return unsigned(knob_fx_takeover);
        case FaderTakeover: return unsigned(fader_takeover);
        case DoubleSeq: return double_copies;
        case CaptureBars: return capture_index();
        case CaptureQuantize: return capture_quantise % 3u;
        case Screen: return unsigned(std::clamp((int(screen) - 20 + 5) / 10, 0, 8));
        case PlaceBarRow: return place_bottom;
        case SampleRate: return unsigned(rate_index());
        case AudioBuffer: return unsigned(buffer_index());
        case RecallLength: return sampling.length % SamplingPrefs::length_count;
        case RecallGrabRow: return unsigned(sampling.grab);
        case RecallGap: return sampling.gap;
        case RecallTrimEnd: return sampling.trim_end;
        case TakeAutoEnd: return unsigned(sampling.auto_end);
        case AutoEndAfter: return sampling.end_after;
        case SilenceBelow: return sampling.silence;
        case Mirror: return mirror;
        case MirrorSize: return mirror_size % ScreenMirror::size_count;
        case MirrorRate: return mirror_fps == 60;
        case PadFade: return pad_fade % fades.size();
        case SliceFade: return slice_fade % slice_fades.size();
        case TapLight: return tap_light;
        case Autosave: return autosave;
        case NotePreview: return note_preview;
        case MuteKind: return note_mutes;
        case MuteQuantize: return mute_quantize;
        case Launch: return launch_at_end;
        case Sequences: return sequences;
        case ShelfOrder: return shelf_order % 3u;
        case FaderLock: return fader_lock;
        case StickGesture: return stick_gesture % 2u;
        case KeyRepeat: return key_repeat % 3u;
        case HintBar: return hint_bar;
        case MetronomeSound: return click_sound % click_sound_count;
        case SeqPads: return seq_pads_sequences;
        case PluginSkins: return plugin_skins;
        case RepeatVelocity: return repeat_pressure;
        case SeqFollow: return seq_follow % 3u;
        case RecQuantize: return rec_quantize;
        case UsbVolume: return usb_full;
        case UsbDirect: return usb_direct;
        case UsbOut: return usb_submixes;
        case FileSharingRow: return file_sharing;
        case ScreensaverArt: return saver_cover;
        case ScreensaverRow: return screensaver % screensaver::minutes.size();
        case DirectLevel: return direct_level % direct_levels.size();
        case UsbPort: return usb_port % 2u;
        case UsbDevOut: return usb_dev_out % 3u;
        case UsbDevLevel: return unsigned(usb_dev_level - usb_level_min);
        case UsbDevGain: return unsigned(usb_dev_gain - usb_gain_min);
        default: return 0;
        }
    }
    void set_choice(unsigned row, unsigned n) {
        n = std::min(n, choices(row) - 1);
        switch (row) {
        case Palette: palette = uint8_t(n); break;
        case Font: font = uint8_t(n); break;
        case PadResponse: pad_response = uint8_t((n + 4) % 5); break;
        case PadPressure: pressure = n; break;
        case PadLights: pad_lights = uint8_t(n); break;
        case PadColours: pad_vivid = n; break;
        case KnobTakeover: knob_takeover = Takeover(n); break;
        case KnobFxTakeover: knob_fx_takeover = Takeover(n); break;
        case FaderTakeover: fader_takeover = Takeover(n); break;
        case DoubleSeq: double_copies = n; break;
        case CaptureBars: capture_bars = capture_lengths[n]; break;
        case CaptureQuantize: capture_quantise = uint8_t(n); break;
        case Screen: screen = uint8_t(20 + 10 * n); break;
        case PlaceBarRow: place_bottom = n; break;
        case SampleRate: audio_rate = rates[n]; break;
        case AudioBuffer: audio_periods = buffers[n]; break;
        case RecallLength: sampling.length = uint8_t(n); break;
        case RecallGrabRow: sampling.grab = RecallGrab(n); break;
        case RecallGap: sampling.gap = uint8_t(n); break;
        case RecallTrimEnd: sampling.trim_end = n; break;
        case TakeAutoEnd: sampling.auto_end = AutoEnd(n); break;
        case AutoEndAfter: sampling.end_after = uint8_t(n); break;
        case SilenceBelow: sampling.silence = uint8_t(n); break;
        case Mirror: mirror = n; break;
        case MirrorSize: mirror_size = uint8_t(n); break;
        case MirrorRate: mirror_fps = n ? 60 : 30; break;
        case PadFade: pad_fade = uint8_t(n); break;
        case SliceFade: slice_fade = uint8_t(n % slice_fades.size()); break;
        case TapLight: tap_light = n; break;
        case Autosave: autosave = n; break;
        case NotePreview: note_preview = n; break;
        case MuteKind: note_mutes = n; break;
        case MuteQuantize: mute_quantize = n; break;
        case Launch: launch_at_end = n; break;
        case Sequences: sequences = n; break;
        case ShelfOrder: shelf_order = uint8_t(n % 3); break;
        case FaderLock: fader_lock = n; break;
        case StickGesture: stick_gesture = uint8_t(n % 2); break;
        case KeyRepeat: key_repeat = uint8_t(n % 3); break;
        case HintBar: hint_bar = n; break;
        case MetronomeSound: click_sound = uint8_t(n % click_sound_count); break;
        case SeqPads: seq_pads_sequences = n; break;
        case PluginSkins: plugin_skins = n; break;
        case RepeatVelocity: repeat_pressure = n; break;
        case SeqFollow: seq_follow = uint8_t(n); break;
        case RecQuantize: rec_quantize = n; break;
        case UsbVolume: usb_full = n; break;
        case UsbDirect: usb_direct = n; break;
        case UsbOut: usb_submixes = n; break;
        case FileSharingRow: file_sharing = n; break;
        case ScreensaverArt: saver_cover = n; break;
        case ScreensaverRow: screensaver = uint8_t(n); break;
        case DirectLevel: direct_level = uint8_t(n); break;
        case UsbPort: usb_port = uint8_t(n); break;
        case UsbDevOut: usb_dev_out = uint8_t(n % 3); break;
        case UsbDevLevel: usb_dev_level = int8_t(std::clamp(int(n) + usb_level_min, usb_level_min, usb_level_max)); break;
        case UsbDevGain: usb_dev_gain = int8_t(std::clamp(int(n) + usb_gain_min, usb_gain_min, usb_gain_max)); break;
        default: break;
        }
    }
    // The rows that reopen the audio device or the USB camera when they change: K1 sets them once it rests.
    static bool reopens(unsigned row) { return row == SampleRate || row == AudioBuffer || row == Mirror || row == MirrorSize || row == MirrorRate; }
    unsigned capture_index() const {
        for (unsigned n = 0; n < capture_lengths.size(); ++n) if (capture_lengths[n] == capture_bars) return n;
        return 0;
    }
    // A list's next or previous entry, stopping at its ends.
    static unsigned step_in(unsigned at, unsigned count, int way) { return unsigned(std::clamp(int(at) + (way < 0 ? -1 : 1), 0, int(count) - 1)); }
    static std::string seconds_text(float s) {
        char text[16];
        std::snprintf(text, sizeof(text), s == std::floor(s) ? "%.0f s" : "%.1f s", double(s));
        return text;
    }
    int rate_index() const { return int(std::find(rates.begin(), rates.end(), audio_rate) - rates.begin()) % int(rates.size()); }
    int buffer_index() const {
        auto at = std::lower_bound(buffers.begin(), buffers.end(), audio_periods);
        return at == buffers.end() ? int(buffers.size()) - 1 : int(at - buffers.begin());
    }
    static Takeover step_takeover(Takeover t, int way) {
        int count = int(Takeover::Count);
        return Takeover((int(t) + count + (way < 0 ? -1 : 1)) % count);
    }
    // A pad's velocity through the response curve.
    uint8_t velocity(uint8_t v) const { return response_velocity(pad_response, v); }
    // The same for a response given: the Move's audio thread has only that (move/direct_pads.cpp).
    static uint8_t response_velocity(uint8_t response, uint8_t v) {
        if (response == 3) return 127; // Full Level, as on the MPC
        if (response == 1 || v == 0) return v;
        const float x = v / 127.0f;
        // Light starts at 24, so the faintest tap is heard (about -12 dB on a kit pad).
        const float curved = response == 4 ? 24 + 103 * std::sqrt(x) : 127 * std::pow(x, response == 0 ? 0.6f : 1.7f);
        return uint8_t(std::clamp(int(curved + 0.5f), 1, 127));
    }

    std::string text() const {
        std::ostringstream out;
        // pickup= stays for the builds before parity phase 8, which know only that.
        out << "features=" << int(full_features) << "\nlessons=" << int(lessons_done) << "\nusage_log=" << int(usage_log) << "\npad_response=" << int(pad_response) << "\npad_lights=" << int(pad_lights) << "\npad_vivid=" << int(pad_vivid) << "\npad_fade=" << int(pad_fade) << "\nslice_fade=" << int(slice_fade) << "\ntap_light=" << int(tap_light) << "\nautosave=" << int(autosave)
            << "\npickup=" << int(knob_takeover != Takeover::Instant) << "\nknob_takeover=" << int(knob_takeover)
            << "\nknob_fx_takeover=" << int(knob_fx_takeover) << "\nfader_takeover=" << int(fader_takeover) << "\nfader_lock=" << int(fader_lock)
            << "\nscreen=" << int(screen) << "\npalette=" << int(palette) << "\nfont=" << int(font) << "\nplace_bar=" << int(place_bottom) << "\ncount_in=" << int(count_in) << "\nrec_quantize=" << int(rec_quantize)
            << "\nzero_snap=" << int(zero_snap) << "\nslice_play=" << int(slice_play) << "\nslice_pattern=" << int(slice_pattern) << "\nchop_mode=" << int(chop_mode) << "\nchop_preview=" << int(chop_preview) << "\nstems_best=" << int(stems_best) << "\nstems_make=" << int(stems_make) << "\npreview=" << int(preview) << "\nproject_sort=" << int(project_sort) << "\npreview_level=" << int(preview_level) << "\nmain_volume=" << int(main_volume) << "\ndouble_copies=" << int(double_copies) << "\nclick=" << int(click) << "\nclick_level=" << int(click_level) << "\nclick_sound=" << int(click_sound)
            << "\ncapture_bars=" << int(capture_bars) << "\ncapture_quantize=" << int(capture_quantise)
            << "\nresponse_before=" << int(response_before) << "\npressure=" << int(pressure) << "\nrepeat_pressure=" << int(repeat_pressure) << "\nseq_follow=" << int(seq_follow) << "\nnote_preview=" << int(note_preview) << "\nnote_mutes=" << int(note_mutes) << "\nmute_quantize=" << int(mute_quantize) << "\nlaunch_end=" << int(launch_at_end) << "\nsequences=" << int(sequences) << "\nstick_gesture=" << int(stick_gesture) << "\nkey_repeat=" << int(key_repeat) << "\nhint_bar=" << int(hint_bar) << "\nseq_pads=" << int(seq_pads_sequences) << "\nplugin_skins=" << int(plugin_skins)
            << "\ninput_source=" << int(input.source) << "\nmonitor=" << int(input.monitor) << "\nmonitor_before_mic=" << int(input.before_mic) << "\nthreshold=" << int(input.threshold)
            << "\nrec_length=" << int(input.length) << "\nrec_fx=" << int(input.fx) << "\nrec_gain=" << int(input.gain)
            << "\nnote_sound=" << int(input.notes.sound) << "\nnote_poly=" << int(input.notes.poly) << "\nnote_bends=" << int(input.notes.bends)
            << "\nnote_range=" << int(input.notes.range) << "\nnote_sensitivity=" << int(input.notes.sensitivity)
            << "\ninput_track=" << int(input.track) << "\ninput_tap=" << int(input.post)
            << "\nrecall_length=" << int(sampling.length) << "\nrecall_grab=" << int(sampling.grab) << "\nrecall_gap=" << int(sampling.gap) << "\nrecall_trim=" << int(sampling.trim_end)
            << "\nauto_end=" << int(sampling.auto_end) << "\nauto_end_after=" << int(sampling.end_after)
            << "\nsilence_db=" << sampling.silence_db()
            << "\naudio_rate=" << audio_rate << "\naudio_periods=" << int(audio_periods) << "\nusb_volume=" << int(usb_full) << "\nusb_direct=" << int(usb_direct) << "\nusb_out=" << int(usb_submixes) << "\ndirect_level=" << int(direct_level)
            << "\nscreen_mirror=" << int(mirror) << "\nmirror_size=" << int(mirror_size) << "\nmirror_fps=" << int(mirror_fps)
            << "\nfile_sharing_on=" << int(file_sharing) << "\nscreensaver=" << int(screensaver) << "\nscreensaver_art=" << int(saver_cover) << "\nshelf_order=" << int(shelf_order)
            << "\nscale_keys=" << int(scale_keys) << '\n';
        if (stock_levels_scale) out << "stock_levels_scale=" << int(stock_levels_scale) << '\n';
        if (stock_levels_origin != 3) out << "stock_levels_origin=" << int(stock_levels_origin) << '\n';
        if (!stock_fader_on) out << "stock_fader_on=0\n";
        if (stock_fader_target) out << "stock_fader_target=" << int(stock_fader_target) << '\n';
        for (const auto& k : usb_dev_kept) // usb_device=OUT,LEVEL,GAIN,NAME (the name last: it may hold commas)
            if (k.name[0]) out << "usb_device=" << int(k.out) << ',' << int(k.level) << ',' << int(k.gain) << ',' << k.name.data() << '\n';
        if (name_words[0]) out << "name_words=" << name_words.data() << '\n';
        if (name_abc) out << "name_abc=1\n";
        write_midi_config(out, midi);
        for (unsigned e = 0; e < engines; ++e) {
            if (favourites[e].none()) continue;
            out << "favourites" << e << '=';
            bool first = true;
            for (unsigned s = 0; s < sounds; ++s)
                if (favourites[e][s]) { out << (first ? "" : ",") << s; first = false; }
            out << '\n';
        }
        return out.str();
    }
    void read(const std::string& text) {
        std::istringstream in(text);
        std::string line;
        int pickup = -1;          // the old row, read only when the file has none of the new ones
        bool takeovers = false;
        bool features = false; // FEATURES: no row, Full
        bool mute_row = false;  // Mute quantize: no row, as Rec quantize (mutes followed it before the row)
        auto takeover = [&](int value) { takeovers = true; return Takeover(std::clamp(value, 0, int(Takeover::Count) - 1)); };
        while (std::getline(in, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = line.substr(0, eq);
            int value = std::atoi(line.c_str() + eq + 1);
            if (key == "features") { full_features = value != 0; features = true; }
            else if (key == "lessons") lessons_done = uint8_t(std::clamp(value, 0, 255));
            else if (key == "usage_log") usage_log = value != 0;
            else if (key == "pad_response") pad_response = uint8_t(std::clamp(value, 0, 4));
            else if (key == "pad_lights") pad_lights = uint8_t(std::clamp(value, 0, 2));
            else if (key == "pad_vivid") pad_vivid = value != 0;
            else if (key == "slice_fade") slice_fade = uint8_t(std::clamp(value, 0, int(slice_fades.size()) - 1));
            else if (key == "pad_fade") pad_fade = uint8_t(std::clamp(value, 0, int(fades.size()) - 1));
            else if (key == "tap_light") tap_light = value != 0;
            else if (key == "autosave") autosave = value != 0;
            else if (key == "pickup") pickup = value != 0;
            else if (key == "knob_takeover") knob_takeover = takeover(value);
            else if (key == "knob_fx_takeover") knob_fx_takeover = takeover(value);
            else if (key == "fader_takeover") fader_takeover = takeover(value);
            else if (key == "fader_lock") fader_lock = value != 0;
            else if (key == "pressure") pressure = value != 0;
            else if (key == "repeat_pressure") repeat_pressure = value != 0;
            else if (key == "seq_follow") seq_follow = uint8_t(std::clamp(value, 0, 2));
            else if (key == "note_preview") note_preview = value != 0;
            else if (key == "note_mutes") note_mutes = value != 0;
            else if (key == "mute_quantize") { mute_quantize = value != 0; mute_row = true; }
            else if (key == "launch_end") launch_at_end = value != 0;
            else if (key == "sequences") sequences = value != 0;
            else if (key == "stick_gesture") stick_gesture = uint8_t(value != 0);
            else if (key == "key_repeat") key_repeat = uint8_t(std::clamp(value, 0, 2));
            else if (key == "hint_bar") hint_bar = value != 0;
            else if (key == "seq_pads") seq_pads_sequences = value != 0;
            else if (key == "plugin_skins") plugin_skins = value != 0;
            else if (key == "screen") screen = uint8_t(std::clamp(value, 20, 100));
            else if (key == "palette") palette = uint8_t(std::clamp(value, 0, int(ui::palettes.size()) - 1));
            else if (key == "font") font = uint8_t(std::clamp(value, 0, int(ui::face_choices) - 1));
            else if (key == "place_bar") place_bottom = value != 0;
            else if (key == "count_in") count_in = value != 0;
            else if (key == "rec_quantize") rec_quantize = value != 0;
            else if (key == "zero_snap") zero_snap = true; // always on now (older settings files had it off)
            else if (key == "slice_play") slice_play = uint8_t(std::clamp(value, 0, 3));
            else if (key == "slice_pattern") slice_pattern = value != 0;
            else if (key == "chop_mode") chop_mode = uint8_t(std::clamp(value, 0, 4));
            else if (key == "chop_preview") chop_preview = value != 0;
            else if (key == "stems_best") stems_best = value != 0;
            else if (key == "stems_make") stems_make = uint8_t(std::clamp(value, 0, 4)); // StemsMake
            else if (key == "preview") preview = value != 0;
            else if (key == "name_words") { name_words.fill(0); line.copy(name_words.data(), name_words.size() - 1, eq + 1); }
            else if (key == "name_abc") name_abc = value != 0;
            else if (key == "project_sort") project_sort = uint8_t(std::clamp(value, 0, 1));
            else if (key == "preview_level") preview_level = uint8_t(std::clamp(value, 0, 127));
            else if (key == "main_volume") main_volume = uint8_t(std::clamp(value, 0, 127));
            else if (key == "double_copies") double_copies = value != 0;
            else if (key == "capture_bars") { capture_bars = 0; for (auto n : capture_lengths) if (n && int(n) <= value) capture_bars = n; } // the nearest below; 0 Auto
            else if (key == "capture_quantize") capture_quantise = uint8_t(std::clamp(value, 0, 2));
            else if (key == "click") click = uint8_t(std::clamp(value, 0, 2));
            else if (key == "click_sound") click_sound = uint8_t(value >= 0 && value < int(click_sound_count) ? value : 0);
            else if (key == "click_level") click_level = uint8_t(std::clamp(value, 0, 100));
            else if (key == "response_before") response_before = uint8_t(std::clamp(value, 0, 4)); // 3, never written: medium (toggle_full_level())
            else if (key == "input_source") input.source = InputSource(std::clamp(value, 0, int(InputSource::Count) - 1));
            else if (key == "monitor") input.monitor = Monitor(std::clamp(value, 0, int(Monitor::Count) - 1));
            else if (key == "monitor_before_mic") input.before_mic = int8_t(std::clamp(value, -1, int(Monitor::Count) - 1));
            else if (key == "threshold") input.threshold = int8_t(std::clamp(value, int(InputConfig::threshold_min), 0));
            else if (key == "rec_length") input.length = uint8_t(std::clamp(value, 0, int(rec_lengths) - 1));
            else if (key == "rec_fx") input.fx = value != 0;
            else if (key == "rec_gain") input.gain = int8_t(std::clamp(value, -12, 24));
            else if (key == "note_sound") input.notes.sound = NoteSound(std::clamp(value, 0, int(NoteSound::Count) - 1));
            else if (key == "note_poly") input.notes.poly = value != 0;
            else if (key == "note_bends") input.notes.bends = NoteBends(std::clamp(value, 0, int(NoteBends::Count) - 1));
            else if (key == "note_range") input.notes.range = uint8_t(std::clamp(value, 0, int(note_ranges.size()) - 1));
            else if (key == "note_sensitivity") input.notes.sensitivity = uint8_t(std::clamp(value, 0, 100));
            else if (key == "input_track") input.track = uint8_t(std::clamp(value, 0, 15));
            else if (key == "input_tap") input.post = value != 0;
            else if (key == "recall_length") sampling.length = uint8_t(std::clamp(value, 0, int(SamplingPrefs::length_count) - 1));
            else if (key == "recall_grab") sampling.grab = RecallGrab(std::clamp(value, 0, int(RecallGrab::Count) - 1));
            else if (key == "recall_gap") sampling.gap = uint8_t(std::clamp(value, 0, int(SamplingPrefs::gap_count) - 1));
            else if (key == "recall_trim") sampling.trim_end = value != 0;
            else if (key == "auto_end") sampling.auto_end = AutoEnd(std::clamp(value, 0, int(AutoEnd::Count) - 1));
            else if (key == "auto_end_after") sampling.end_after = uint8_t(std::clamp(value, 0, int(SamplingPrefs::end_count) - 1));
            else if (key == "silence_db") sampling.silence = SamplingPrefs::silence_index(value);
            else if (key == "audio_rate") { if (std::find(rates.begin(), rates.end(), unsigned(value)) != rates.end()) audio_rate = uint32_t(value); }
            else if (key == "usb_volume") usb_full = value != 0;
            else if (key == "usb_direct") usb_direct = value != 0;
            else if (key == "usb_out") usb_submixes = value != 0;
            else if (key == "direct_level") direct_level = uint8_t(std::clamp(value, 0, int(direct_levels.size()) - 1));
            else if (key == "audio_periods") { audio_periods = uint8_t(std::clamp(value, 2, 8)); audio_periods = buffers[size_t(buffer_index())]; }
            else if (key == "screen_mirror") mirror = value != 0;
            else if (key == "file_sharing_on") file_sharing = value != 0;
            else if (key == "usb_device") { // usb_device=OUT,LEVEL,GAIN,NAME, newest first
                int o = 2, l = 0, g = 0, used = 0;
                if (std::sscanf(line.c_str() + eq + 1, "%d,%d,%d,%n", &o, &l, &g, &used) < 3 || !used) continue;
                for (auto& k : usb_dev_kept) {
                    if (k.name[0]) continue;
                    std::snprintf(k.name.data(), k.name.size(), "%s", line.c_str() + eq + 1 + used);
                    k.out = uint8_t(std::clamp(o, 0, 2)); k.level = int8_t(std::clamp(l, usb_level_min, usb_level_max));
                    k.gain = int8_t(std::clamp(g, usb_gain_min, usb_gain_max));
                    break;
                }
            }
            else if (key == "screensaver_art") saver_cover = value != 0;
            else if (key == "shelf_order") shelf_order = uint8_t(std::clamp(value, 0, 2));
            else if (key == "screensaver") screensaver = uint8_t(std::clamp(value, 0, int(screensaver::minutes.size()) - 1));
            else if (key == "mirror_size") mirror_size = uint8_t(std::clamp(value, 0, int(ScreenMirror::size_count) - 1)); // 1920 x 1440 and up: 1280 x 960
            else if (key == "mirror_fps") mirror_fps = value >= 60 ? 60 : 30;
            else if (key == "scale_keys") scale_keys = value != 0;
            else if (key == "usb_host_boot") usb_host_boot = value != 0;
            else if (key == "stock_levels_scale") stock_levels_scale = uint8_t(std::clamp(value, 0, 18));
            else if (key == "stock_fader_on") stock_fader_on = value != 0;
            else if (key == "stock_fader_target") stock_fader_target = uint8_t(std::clamp(value, 0, 6));
            else if (key == "stock_levels_origin") stock_levels_origin = uint8_t(std::clamp(value, 0, 15));
            else if (read_midi_config(midi, key, value)) {}
            else if (key.rfind("favourites", 0) == 0) { // favourites3=0,4,12
                unsigned e = unsigned(std::atoi(key.c_str() + 10));
                if (e >= engines) continue;
                favourites[e].reset();
                std::istringstream list(line.substr(eq + 1));
                std::string item;
                while (std::getline(list, item, ','))
                    if (!item.empty()) { int s = std::atoi(item.c_str()); if (s >= 0 && unsigned(s) < sounds) favourites[e].set(unsigned(s)); }
            }
        }
        if (!mute_row) mute_quantize = rec_quantize;
        if (!features) full_features = true; // no row: Full (a first install, or a file with only the project to open)
        if (!takeovers && pickup == 0) knob_takeover = knob_fx_takeover = fader_takeover = Takeover::Instant; // "Knob pickup Off"
    }
};

} // namespace melodee
