// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/tools.h"
#include "melodee/plugin/clap_instance.h"
#include "melodee/shell/note_pattern.h"
#include "melodee/shell/stems.h"
#include "melodee/shell/app_profile.h"
#include <sample_host/companion_host.h>
#include "melodee/plugin/companion_screen.h"
#include "melodee/plugin/vst2_instance.h"
#include "melodee/plugin/plugin_pages.h"
#include "melodee/plugin/plugin_skin.h"
#include "melodee/console/actions.h"
#include "melodee/console/console.h"
#include "melodee/console/frame.h"
#include "melodee/move/move_layer.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_kinds.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_users.h"
#include "melodee/plugin/screen_source.h"
#include "melodee/plugin/timed_state.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include "melodee/shell/zoom_view.h"
#include "melodee/shell/device_view.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/project_samples.h"
#include "melodee/shell/set_overview.h"
#include "drivers/platform.h"
#include "melodee/engine/arp.h"
#include "melodee/shell/workflow.h"
#include "melodee/shell/input_rows.h"
#include "melodee/shell/settings.h"
#include "melodee/console/words.h"
#include "melodee/engine/pad_flatten.h"
#include "melodee/shell/menu.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/track_colours.h"
#include "melodee/note_fx_screens/screens.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/sample_mode.h"
#include "melodee/shell/track_copy.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/history_list.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/shell/browse_trim.h"
#include "melodee/shell/controls_rules.h"
#include "melodee/shell/usage_log.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/audio_tracks.h"
#include "melodee/shell/button_jobs.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/pages/common.h"
#include "melodee/pages/note_fx_page.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/expansion_install.h"
#include "melodee/shell/mpc_program.h"
#include "melodee/shell/mpc_project.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/shell/device_places.h"
#include "melodee/shell/live_export.h"
#include "melodee/shell/mpc3_export.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/notice.h"
#include "melodee/model/progression.h"
#include "melodee/model/project_file.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/packs.h"
#include "melodee/shell/page_stack.h"
#include "melodee/ui/covers.h"
#include "melodee/shell/seq_layer.h"
#include "melodee/shell/step_lane.h"
#include "melodee/engine/auto_probe.h"
#include "melodee/engine/engine_host.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/midi_engine.h"
#include "melodee/engine/sampler.h"
#include "melodee/engine/take_recorder.h"
#include "melodee/model/scales.h"
#include "melodee/model/scene_links.h"
#include "melodee/model/mod_matrix.h"
#include "melodee/model/fader.h"
#include "melodee/model/pad_params.h"
#include "melodee/pages/page.h"
#include "melodee/move_screens/move_screens.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/song_take.h"
#include "melodee/shell/midi_config_rows.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/boot.h"
#include "melodee/ui/shades.h"
#include "melodee/ui/tokens.h"
#include "drivers/usb_audio.h"
#include "runtime/screen.h"
#include "runtime/util.h"
#include "melodee/plugin/screen_ids.h"
#include "surface/controls.h"
#include "melodee/shell/autosave.h"
#include "melodee/shell/lesson.h"
#include "melodee/shell/lesson_jobs.h"
#include "melodee/shell/update.h"
#include <fcntl.h>
#include <sys/fsuid.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <string>
#include <thread>
#include <vector>

namespace melodee {
namespace {

// The boards' sample content, close enough to compare page by page. Names
// and numbers are placeholders, as on the boards.
// One note on a step of a pattern's Q, in place of what the step held.
void put(Pattern& p, unsigned step, uint8_t key, uint8_t velocity, uint8_t length = 1, uint8_t flags = 0) {
    Step s;
    s.notes[0] = {key, velocity};
    s.length = length; s.flags = flags;
    p.set_step(step, s);
}

// Track `t` a PLUGIN track on Melodee's synth `synth` (0 Melodee Poly, 1 PD, 2 Chip), in plug-in entry `entry`,
// named `name`: what a synth track is since the synths became plug-ins (they need not be on a card to be drawn).
void synth_track(Project& project, unsigned t, unsigned synth, unsigned entry, const char* name) {
    static const char* const folders[] {"Ellic Studio - VST - Melodee Poly", "Ellic Studio - VST - Melodee PD",
                                        "Ellic Studio - VST - Melodee Chip"};
    static const char* const names[] {"Melodee Poly", "Melodee PD", "Melodee Chip"};
    load_sound(project.tracks[t], EngineKind::Plugin, 0);
    project.tracks[t].plugin = uint8_t(entry);
    project.tracks[t].set_name(name);
    auto& ref = project.plugins[entry];
    std::snprintf(ref.path, sizeof(ref.path), "Plugins/%s", folders[synth % 3]);
    std::snprintf(ref.name, sizeof(ref.name), "%s", names[synth % 3]);
}

// The drum kit of the starter project: pads A01-A03 kick, snare and hat, in sample slots 0-2.
constexpr const char* drum_names[] {"KICK", "SNARE", "HAT"};
void drum_kit(Project& project, unsigned t) {
    load_sound(project.tracks[t], EngineKind::Sampler, 0);
    project.tracks[t].set_name("DRUMS");
    for (unsigned n = 0; n < 3; ++n) {
        std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "/media/card/Melodee/Samples/%s.wav", drum_names[n]);
        std::snprintf(project.samples.edit(n).name, sizeof(SampleRef::name), "%s", drum_names[n]);
        project.samples.edit(n).frames = 22050;
        project.tracks[t].pads[n].sample = uint16_t(n);
        project.tracks[t].pads[n].play = PadPlay::OneShot;
    }
}

// A full band for the previews and the sound check: four synth tracks (Melodee's synths, as plug-ins), an empty
// kit and a drum kit, a bass line in D and a beat.
void starter_project(Project& project, PatternBank& patterns) {
    project = Project {};
    std::snprintf(project.name, sizeof(project.name), "Starter");
    project.tempo = 1200;
    synth_track(project, 0, 0, 0, "BASS");
    synth_track(project, 1, 0, 1, "PAD");
    synth_track(project, 2, 1, 2, "KEYS");
    synth_track(project, 3, 2, 3, "LEAD");
    load_sound(project.tracks[4], EngineKind::Sampler, 0); // an empty kit
    drum_kit(project, 5);                                   // drums, with a beat
    project.tracks[1].mix.level = 80; project.tracks[1].octave = 3;
    project.tracks[2].octave = 4; project.tracks[3].octave = 4;
    patterns.clear();
    auto note = [](Pattern& p, unsigned step, uint8_t key, uint8_t velocity, unsigned length) {
        Event e;
        e.tick = step * sixteenth_ticks; e.length = note_ticks(length * sixteenth_ticks); e.key = key; e.velocity = velocity;
        p.add(e);
    };
    struct { unsigned step; uint8_t key, length, velocity; } line[] {
        {0, 38, 2, 110}, {3, 38, 1, 70}, {4, 41, 1, 96}, {6, 36, 2, 96}, {8, 33, 3, 120},
        {11, 36, 1, 64}, {12, 38, 2, 104}, {14, 31, 2, 88},
    };
    for (auto& n : line) note(patterns.at[0][0], n.step, n.key, n.velocity, n.length);
    // The kit's pads A01-A03: kick, snare, hat.
    auto& beat = patterns.at[5][0];
    const uint8_t kick = sampler_first_note, snare = sampler_first_note + 1, hat = sampler_first_note + 2;
    for (unsigned st = 0; st < 16; st += 4) note(beat, st, kick, 120, 1);
    for (unsigned st : {4u, 12u}) note(beat, st, snare, 110, 1);
    for (unsigned st = 2; st < 16; st += 4) note(beat, st, hat, 90, 1);
}

void board_project(Shell& shell) {
    starter_project(shell.project(), shell.patterns()); // the previews show a full project, not a new one
    auto& project = shell.project();
    std::snprintf(project.name, sizeof(project.name), "Project 1");
    project.tempo = 1240;
    project.root = 2; project.scale = 2; // D Dorian
    const char* const sounds[] {"BASS 1", "BASS 2", "PLUCK", "KEYS", "HAT", "PAD",
                                "LEAD 1", "BRASS", "LEAD 2", "STRINGS"};
    for (unsigned t = 0; t < 10; ++t) synth_track(project, t, t % 3, t, sounds[t]);
    const uint8_t levels[] {98, 88, 74, 56, 104, 64, 81, 51, 70, 46};
    for (unsigned t = 0; t < 10; ++t) project.tracks[t].mix.level = levels[t];
    const int8_t pans[] {0, -12, 20, 0, 0, -20, 12, 25, -6, 0};
    for (unsigned t = 0; t < 10; ++t) project.tracks[t].mix.pan = pans[t];
    project.tracks[3].mix.mute = true;
    project.tracks[0].pattern = 1;
    for (unsigned t = 1; t < 7; ++t) {
        put(shell.patterns().at[t][0], 0, 48, 100);
    }
    // Track 1's pattern 2: the bass line of the Steps board, in each of its four bars.
    auto& line = shell.patterns().at[0][1];
    line = shell.patterns().at[0][0];
    line.length = 64 * sixteenth_ticks;
    for (unsigned s = 16; s < 64; ++s) {
        Step step = line.step(s % 16);
        for (auto& n : step.notes) if (n.velocity) n.key = uint8_t(n.key + 12); // as on the Roll board
        line.set_step(s, step);
    }
    put(line, 22, 48, 96, 2, step_accent);
    { Step played = line.step(26); for (auto& n : played.notes) if (n.velocity) n.offset = 7; line.set_step(26, played); } // played late, Rec Quantize off
    // The Patterns board: which patterns hold notes, a small tune in each.
    const char* state[] {"dpdeeeeedeeeeeee", "pdeeeeeeeeeeeeee", "pqddeeeedeeeeeee", "ddpeeeeeeeeeeeee",
                         "dpddeeeeeeeeeeee", "pdeeeeeeeeeeeeee", "pdeeeeeeeeeeeeee", "deeeeeeeeeeeeeee"};
    const int tune[] {0, 3, 7, 5, 10, 7};
    const unsigned at[] {0, 3, 6, 8, 11, 14};
    for (unsigned t = 0; t < 8; ++t)
        for (unsigned n = 0; n < 16; ++n) {
            if (state[t][n] == 'e' || (t == 0 && n == 1)) continue;
            auto& pattern = shell.patterns().at[t][n];
            for (unsigned k = 0; k < 6; ++k) put(pattern, at[k] + (n % 2), uint8_t(48 + tune[(k + n + t) % 6]), 100);
        }
    // The Song board: markers, clips and the loop.
    auto& song = project.song;
    song.markers[0] = {16, "VERSE"}; song.markers[1] = {24, "DROP"}; song.marker_count = 2;
    const Clip clips[] {{0, 0, 16, 8, false}, {0, 1, 24, 8, false}, {1, 0, 16, 4, false}, {1, 1, 24, 8, false},
                        {2, 0, 16, 8, false}, {2, 2, 24, 2, false}, {2, 2, 26, 6, false}, {3, 2, 16, 16, false},
                        {4, 0, 20, 4, false}, {4, 1, 24, 8, false}, {5, 0, 24, 8, false}, {7, 0, 28, 4, false}};
    for (const auto& clip : clips) song.place(clip);
    song.loop_start = 24; song.loop_end = 32;
    // The effects boards: track 3's chain, four buses, the master.
    auto put = [&](Chain& chain, unsigned slot, EffectKind kind) {
        chain.slots[slot].kind = uint8_t(kind);
        const auto& info = effect_info(kind);
        for (unsigned q = 0; q < effect_params; ++q) chain.slots[slot].params[q] = info.params[q].label ? info.params[q].initial : 0;
    };
    put(project.tracks[2].fx, 0, EffectKind::Chorus); put(project.tracks[2].fx, 1, EffectKind::Tape); put(project.tracks[2].fx, 2, EffectKind::Eq);
    put(project.buses[0].fx, 0, EffectKind::Room); put(project.buses[0].fx, 1, EffectKind::Echo); put(project.buses[0].fx, 2, EffectKind::Width);
    put(project.buses[1].fx, 0, EffectKind::Echo); put(project.buses[2].fx, 0, EffectKind::Crush);
    put(project.master, 0, EffectKind::Compressor); put(project.master, 1, EffectKind::Limiter);
    project.buses[0].level = 70; project.buses[1].level = 55; project.buses[2].level = 40;
    const uint8_t sends[] {8, 0, 42, 60, 4, 72, 55, 30, 24, 80};
    for (unsigned t = 0; t < 10; ++t) project.tracks[t].mix.sends[0] = sends[t];
    project.tracks[0].mix.sends[1] = 20; // the first track feeds a second bus too (Stage SENDS)
    // The sampler boards: track 4 is a kit, its first pads one-shots, then a break chopped in twelve.
    {
        auto& kit = project.tracks[3];
        load_sound(kit, EngineKind::Sampler, 0);
        kit.set_name("DRUM KIT");
        const char* names[] {"KICK", "SNARE", "HAT", "OPEN", "BREAK"};
        const uint32_t lengths[] {22050, 26460, 8820, 30870, 230087};
        for (unsigned n = 0; n < 5; ++n) {
            std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "/media/card/Melodee/Samples/%s.wav", names[n]);
            std::snprintf(project.samples.edit(n).name, sizeof(SampleRef::name), "%s", names[n]);
            project.samples.edit(n).frames = lengths[n];
        }
        const char* short_names[] {"Kick", "Snare", "Hat", "Open"};
        for (unsigned n = 0; n < 4; ++n) { kit.pads[n].sample = uint16_t(n); std::snprintf(project.samples.edit(n).name, sizeof(SampleRef::name), "%s", short_names[n]); }
        for (unsigned n = 0; n < 12; ++n) {
            kit.pads[4 + n].sample = 4; kit.pads[4 + n].start = 230087 * n / 12; kit.pads[4 + n].end = 230087 * (n + 1) / 12;
        }
        kit.last_pad = 8;
    }
    // Motion on the kit's FILTER and RESO, as drawn on the Motion board (its pattern 2; a plug-in's own values
    // take no Motion).
    const int cutoff[] {40, 44, 52, 60, 72, 80, 84, 80, 70, 62, 54, 48, 44, 50, 58, 62};
    auto point = [&](unsigned sixteenth, unsigned param, int value) {
        MotionPoint m;
        m.tick = sixteenth * sixteenth_ticks; m.param = uint8_t(param); m.value = int16_t(value);
        shell.patterns().at[3][1].write_motion(m);
    };
    shell.patterns().at[3][1].length = 64 * sixteenth_ticks;
    for (unsigned n = 0; n < 16; ++n) point(n * 4, sampler::Filter, cutoff[n]);
    const int reso[] {40, 52, 60, 52, 40, 35};
    for (unsigned n = 0; n < 6; ++n) point(24 + n * 4, sampler::Resonance, reso[n]);
}

// TUNE with a pitched sample (shell/pad_tuner.h): found on A, `fine` cents of Fine on the last pad.
void tune_note_scene(Snapshot& s, bool shift, int fine);

// A two-bar break for the sampler previews: twelve hits fading away, drawn as its overview.
LoadedSample break_sample() {
    LoadedSample s;
    s.name = "BREAK"; s.frames = 230087; s.ready = true;
    for (unsigned c = 0; c < s.overview.size(); ++c) {
        float in_hit = std::fmod(c * 12.0f / s.overview.size(), 1.0f);
        float level = (c % 86 < 40 ? 0.9f : 0.6f) * std::exp(-in_hit * 4.0f) * (0.75f + 0.25f * std::sin(c * 1.3f));
        float right = level * (0.8f + 0.2f * std::cos(c * 0.7f)); // stereo: the right side a little apart
        s.sides[0][c] = uint8_t(std::clamp(level, 0.03f, 1.0f) * 255);
        s.sides[1][c] = uint8_t(std::clamp(right, 0.03f, 1.0f) * 255);
        s.overview[c] = std::max(s.sides[0][c], s.sides[1][c]);
    }
    s.stereo = true;
    s.hit_count = 12;
    for (unsigned n = 0; n < 12; ++n) s.hits[n] = {230087u * n / 12, 200};
    return s;
}

void tune_note_scene(Snapshot& s, bool shift, int fine) {
    s.ui.page = PageId::PadPage; s.ui.track = 3; s.sample = break_sample(); s.ui.shift = shift;
    auto& pad = s.project.tracks[3].pads[s.project.tracks[3].last_pad % sampler_pads];
    pad.pitch = 0; pad.fine = int8_t(fine); pad.warp = warp_off;
    auto& ref = s.project.samples.edit(pad.sample % sample_slots);
    ref.root = 9; ref.cents = -18;
    if (fine) { s.ui.turning = 1; s.ui.turned_at = s.now; }
}

// Samples' trim sheet (shell/browse_trim.h) over the card's Samples folder: DRUM LOOP read into slot 6 as BREAK's
// waveform, START and END there (end 0: the file's), `focus` the end turned last; the closer view's own peaks.
void trim_sheet(Snapshot& s, uint32_t start, uint32_t end, unsigned focus) {
    s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.settings.preview = true; s.ui.files_cursor = 5; s.sample_root = "/media/card/Melodee/Samples";
    s.files_folder = s.sample_root; s.files_top = false;
    for (auto name : {"EDITS", "LOOPER", "RECORDED"}) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name, name, 0, true});
    for (auto name : {"BASS LOOP", "BREAK", "DRUM LOOP", "KEYS", "PERC", "VOCAL"})
        s.files.push_back({std::string("/media/card/Melodee/Samples/") + name + ".wav", name, 0, false});
    s.files[4].path = s.project.samples[4].path;
    s.ui.files_count = uint16_t(s.files.size()); s.ui.files_audio = true;
    s.sample = break_sample();
    auto& ref = s.project.samples.edit(6);
    std::snprintf(ref.path, sizeof(ref.path), "%s", s.files[5].path.c_str());
    std::snprintf(ref.name, sizeof(ref.name), "DRUM LOOP");
    ref.frames = s.sample.frames;
    auto& b = s.ui.browse;
    b.slot = 6; b.fresh = true; b.start = start; b.end = end; b.focus = uint8_t(focus); b.opened_at = s.now - 1000;
    s.ui.turning = int8_t(1 + focus); s.ui.turned_at = s.now; s.ui.last_pot = int8_t(1 + focus);
    const FrameView view = browse_view(s.project, b);
    s.detail_from = view.from; s.detail_to = view.to;
    for (unsigned c = 0; c < s.detail.size(); ++c) { // BREAK's hits a twelfth apart, each a decaying tone
        const double at = view.from + double(view.width()) * c / s.detail.size(), hit = s.sample.frames / 12.0;
        const double since = std::fmod(at, hit), level = std::exp(-since / 9000.0) * (0.4 + 0.6 * std::fabs(std::sin(since / 380.0)));
        s.detail[c] = uint8_t(std::clamp(0.03 + 0.92 * level, 0.0, 1.0) * 255);
    }
}

// Pads B: each used pad of the bank in view as a waveform of its own, a hit or a few and their decay.
void pad_waves(Snapshot& s) {
    const auto& t = s.project.tracks[s.ui.track % track_count];
    s.pad_waves_shown = 0;
    for (unsigned n = 0; n < 16; ++n) {
        if (!t.pads[t.bank % sampler_banks * 16 + n].used()) continue;
        unsigned hits = n < 4 ? 1 : 1 + n % 3;
        float decay = 2.0f + float(n % 4);
        for (unsigned k = 0; k < 32; ++k) {
            float in = std::fmod(float(k * hits) / 32, 1.0f);
            s.pad_waves[n][k] = uint8_t(std::clamp(std::exp(-in * decay) * (0.8f + 0.2f * std::sin(float(k) * 1.7f + float(n))), 0.04f, 1.0f) * 255);
        }
        s.pad_waves_shown = uint16_t(s.pad_waves_shown | 1u << n);
    }
}

// Track 3's pad `pad` holding a Logic EXS24 instrument: 22 zones over C0..C7 at
// every velocity, all its files read, Note On as a loaded instrument is.
void choir_pad(Snapshot& s, unsigned pad) {
    auto& sound = s.project.tracks[3].pads[pad % sampler_pads];
    auto& ref = s.project.samples.edit(sound.sample % sample_slots);
    std::snprintf(ref.path, sizeof(ref.path), "/media/card/Melodee/Samples/Choir/Choir.exs");
    std::snprintf(ref.name, sizeof(ref.name), "CHOIR");
    ref.frames = 0;
    sound.play = PadPlay::Gate; sound.start = sound.end = 0;
    LoadedSample m;
    m.name = ref.name; m.path = ref.path; m.instrument = true; m.ready = true;
    m.zones = 22; m.parts = 22; m.parts_ready = 22; m.low_key = 24; m.high_key = 108;
    for (unsigned key = 24; key <= 108; ++key) m.map[key] = 0xffff;
    for (unsigned n = 0; n < 22; ++n) { // a zone a file, over C1..C8 (round 3 "instrument C")
        ZoneShape z;
        z.low_key = uint8_t(24 + n * 85 / 22); z.high_key = uint8_t(24 + (n + 1) * 85 / 22 - 1);
        z.root = uint8_t(z.low_key + (z.high_key - z.low_key + 1) / 2); z.part = uint16_t(n);
        m.shapes.push_back(z);
    }
    m.part_state.assign(22, PartState::Landed);
    ref.zones = 22;
    s.sample = m;
    s.ui.zone = 9; s.zone_file = "Choir C4"; // C4's zone, A#3..C#4
}

// The same pad holding a felt piano SFZ: A0..C8 in 30 key ranges, three velocity layers, two turns of round robin.
void piano_pad(Snapshot& s, unsigned pad) {
    auto& sound = s.project.tracks[3].pads[pad % sampler_pads];
    auto& ref = s.project.samples.edit(sound.sample % sample_slots);
    std::snprintf(ref.path, sizeof(ref.path), "/media/card/Melodee/Samples/Piano/Piano.sfz");
    std::snprintf(ref.name, sizeof(ref.name), "PIANO");
    ref.frames = 0;
    sound.play = PadPlay::Gate; sound.start = sound.end = 0;
    LoadedSample m;
    m.name = ref.name; m.path = ref.path; m.instrument = true; m.ready = true;
    static const uint8_t layers[3][2] {{1, 48}, {49, 96}, {97, 127}};
    for (unsigned n = 0; n < 30; ++n)
        for (unsigned v = 0; v < 3; ++v)
            for (unsigned turn = 1; turn <= 2; ++turn) {
                ZoneShape z;
                z.low_key = uint8_t(21 + n * 88 / 30); z.high_key = uint8_t(21 + (n + 1) * 88 / 30 - 1);
                z.root = uint8_t(z.low_key + (z.high_key - z.low_key + 1) / 2);
                z.low_velocity = layers[v][0]; z.high_velocity = layers[v][1]; z.round = uint8_t(turn);
                z.part = uint16_t(m.shapes.size());
                m.shapes.push_back(z);
            }
    m.zones = m.parts = m.parts_ready = unsigned(m.shapes.size());
    m.part_state.assign(m.shapes.size(), PartState::Landed);
    m.low_key = 21; m.high_key = 108; m.layers = 3; m.rounds = 2;
    ref.zones = uint16_t(m.shapes.size());
    s.sample = m;
    s.ui.zone = uint16_t(zone_at(m.shapes, 60, 100)); s.zone_file = "Piano C4 mf rr1";
}

// A voice of the kit's pad A09 heard `into` frames into its region, its envelope `level` (shell/playheads.h, as the
// trail leaves it in the snapshot): the head and its wake.
void playing_head(Snapshot& s, double into, float level = 1) {
    const auto& pad = s.project.tracks[3].pads[8];
    PlayHead h;
    h.serial = 7; h.pad = 8; h.slot = pad.sample; h.at = pad.start + into;
    h.from = pad.start; h.to = pad.end ? pad.end : s.sample.frames; h.loop_at = h.from;
    h.step = 1; h.level = level; h.wake = 1;
    s.heads[0] = h;
}

// A voice of kit pad `pad` (track 4) `through` its region (0..1), its envelope `level`, as heads[k].
void pad_voice(Snapshot& s, unsigned k, unsigned pad, uint32_t serial, float through, float level) {
    const auto& kp = s.project.tracks[3].pads[pad];
    PlayHead h;
    h.serial = serial; h.pad = int16_t(pad); h.slot = kp.sample;
    h.from = kp.start; h.to = kp.end ? kp.end : kp.start + 20000; h.loop_at = h.from;
    h.at = h.from + (h.to - h.from) * double(through);
    h.step = 1; h.level = level; h.wake = 1;
    s.heads[k] = h;
}

// A voice of kit pad A09 (track 4) as heads[k] at frame `at` of the file, its envelope `level` (mocks 2 and 3).
PlayHead& stage_voice(Snapshot& s, unsigned k, uint32_t serial, double at, float level) {
    const auto& pad = s.project.tracks[3].pads[8];
    PlayHead& h = s.heads[k];
    h = PlayHead {};
    h.serial = serial; h.pad = 8; h.slot = pad.sample; h.at = at;
    h.from = pad.start; h.to = pad.end ? pad.end : s.sample.frames; h.loop_at = pad.loop_point();
    h.step = pad.reverse ? -1 : 1; h.level = level; h.wake = 1;
    if (pad.loop) h.flags |= tap::Loop;
    return h;
}

// Chop's audition voice (Chop's pads play through it) on frames `from`..`to` of slot 4, `through` it (0..1), as heads[0].
void chop_voice(Snapshot& s, uint32_t from, uint32_t to, float through, float level) {
    PlayHead h;
    h.serial = 60; h.pad = int16_t(sampler_pads); h.slot = 4;
    h.from = from; h.to = to; h.loop_at = from; h.at = from + double(to - from) * through;
    h.step = 1; h.level = level; h.wake = 1;
    s.heads[0] = h;
}

// Kit pad A09's cloud heard (track 4, mock 6): its voice's head at frame `centre` (where its grains come from now),
// twelve grains round it at their own points in their windows, newest last, and two just gone, their marks fading.
void cloud_heard(Snapshot& s, double centre) {
    const auto& pad = s.project.tracks[3].pads[8];
    PlayHead& h = s.heads[0];
    h = PlayHead {};
    h.serial = 30; h.pad = 8; h.slot = pad.sample; h.at = centre;
    h.from = pad.start; h.to = pad.end ? pad.end : s.sample.frames; h.loop_at = h.from;
    h.level = 0.8f; h.wake = 1; h.flags = tap::Cloud;
    const double length = 0.1 * 44100, spread = 0.05 * double(h.to - h.from);
    for (unsigned k = 0; k < 14; ++k) {
        GrainPlace& g = s.grains[k];
        g = GrainPlace {};
        g.serial = 200 + k; g.pad = 8; g.slot = pad.sample;
        g.from = centre + std::sin(k * 2.3) * spread;
        float through = k < 12 ? 1.0f - (k + 0.5f) / 12.0f : 1.0f; // the newest just born
        g.at = g.from + length * through;
        if (k < 12) g.window = std::sin(3.14159f * through);
        else g.mark = k == 12 ? 0.7f : 0.3f;
    }
}

// The Project board's card: two folders and four projects, Project 1 open with changes.
void preview_projects(Snapshot& s) {
    auto& v = s.projects;
    v.root = "/media/card/Melodee/Projects"; v.free_bytes = 21400000000ull;
    using K = ProjectEntry::Kind;
    v.entries = {{K::Folder, "Beats", v.root + "/Beats", 0, 0, 6, 0}, {K::Folder, "Songs", v.root + "/Songs", 0, 0, 14, 0},
                 {K::Project, "Project 1", v.root + "/Project 1.mldp", 10, 1240, 0, 4}, {K::Project, "Project 2", v.root + "/Project 2.mldp", 7, 920, 0, 3},
                 {K::Project, "Project 3", v.root + "/Project 3.mldp", 3, 1100, 0, 2}, {K::Project, "Project 4", v.root + "/Project 4.mldp", 12, 1400, 0, 1}};
    v.folders = {"Beats", "Beats/Drafts", "Songs", "Songs/2026"};
    s.project_path = v.root + "/Project 1.mldp";
    s.dirty = true;
    s.ui.project_rows = uint16_t(project_rows(v.entries.size())); // as the shell copies it in
}

// The same with STARRED and RECENT (issue 182).
void preview_project_lists(Snapshot& s) {
    preview_projects(s);
    auto& v = s.projects;
    v.entries[3].starred = v.entries[5].starred = true;
    ProjectEntry stars, recent;
    stars.kind = recent.kind = ProjectEntry::Kind::Folder;
    stars.name = "STARRED"; stars.path = starred_projects; stars.list = 1; stars.projects = 2;
    recent.name = "RECENT"; recent.path = recent_projects; recent.list = 2; recent.projects = 5;
    v.entries.insert(v.entries.begin(), {stars, recent});
    s.ui.project_rows = uint16_t(project_rows(v.entries.size()));
}

// Song with track 3's clip on bars 25-28 in hand (MOVE CLIP, issue 121), the cursor on `bar`.
void song_move_scene(Snapshot& s, unsigned bar) {
    auto& ui = s.ui;
    ui.page = PageId::Song; ui.track = 2; ui.song_cursor = uint16_t(bar); ui.song_view = uint16_t(bar < 24 ? 4 : 20); ui.song_zoom = 2;
    auto& song = s.project.song;
    song.cut(2, 0, 64);
    song.place({2, 1, 8, 8, false}); song.place({2, 2, 24, 4, false});
    ui.copying = UiState::Copying::Bars; ui.moving = true; ui.song_hand_bars = 4; ui.copy_track = 2; ui.copy_from = 24;
}

// Sequence links for the sequence pages (model/scene_links.h): SEQ 1 keeps P1 on every used track, SEQ 2 the same
// with track 3 on P2, SEQ 3 P3; SEQ 6 keeps every track off (a break); the rest keep nothing.
void preview_links(Snapshot& s) {
    s.ui.settings.sequences = true; // Settings > SEQ > Sequences On: these screens show the sequences
    for (unsigned t = 0; t < track_count; ++t) {
        auto& track = s.project.tracks[t];
        if (!track.used()) continue;
        track.in_scene[0] = 1;
        track.in_scene[1] = t == 2 ? 2 : 1;
        track.in_scene[2] = 3;
        track.in_scene[5] = scene_off;
    }
}

// Step Edit on the kit (track 4), step entry: the caret on step 5 of pattern 1, which holds a kick, a hat and
// a snare played a little late; the steps before it typed in, the transport stopped.
// The Patterns board in play: track 3 on P2, the others on their patterns, SEQ 2 in hand.
void patterns_scene(Snapshot& s) {
    s.ui.page = PageId::Patterns; s.ui.track = 2; s.playing = true; // the pads play track 3; B1-B3 the editors
    const uint8_t live[] {1, 0, 0, 2, 1, 0, 0, 0};
    for (unsigned t = 0; t < 8; ++t) { s.playing_patterns[t] = live[t]; s.project.tracks[t].pattern = live[t]; s.positions[t] = int((4 + t) * sixteenth_ticks); }
    s.project.tracks[2].pattern = 1;
    preview_links(s); s.project.scene = 1;
    s.project.tracks[3].in_scene[1] = 3; // track 4 on P3 in SEQ 2; track 1 moved off it (≠)
}

// A notice (N9-A): a glyph and up to three words (Context::notice).
void said(Snapshot& s, ui::Icon glyph, const std::string& text) { put_notice(s.ui, glyph, text, s.now); }

// D1-A: what an erase or change took, with the undo keys beside it (Context::undo_notice).
void undo_said(Snapshot& s, ui::Icon glyph, const std::string& text, UiState::NoticeUndo kind = UiState::NoticeUndo::Erased) {
    said(s, glyph, text);
    s.ui.notice_undo = kind;
}

// N9-A: a job that runs, as Context::job_tick puts it in the header's pill.
void job_said(Snapshot& s, const char* words) {
    std::snprintf(s.ui.job, sizeof(s.ui.job), "%s", words);
    s.ui.job_icon = ui::Icon::Progress;
}

void step_edit_kit(Shell& shell, Snapshot& s) {
    s.ui.page = PageId::StepEdit; s.ui.track = 3; s.playing = false;
    auto& pattern = shell.patterns().at[3][0];
    pattern = Pattern {};
    pattern.length = 2 * 4 * ticks_per_quarter;
    const struct { unsigned tick; uint8_t pad, velocity; uint16_t length; } hits[] {
        {0, 0, 118, 240}, {480, 2, 70, 120}, {960, 0, 112, 240}, {960, 2, 84, 120}, {1030, 1, 104, 360}, {1440, 2, 66, 120}, {1920, 1, 110, 240},
    };
    for (const auto& h : hits) {
        Event e;
        e.tick = h.tick; e.key = uint8_t(sampler_first_note + h.pad); e.velocity = h.velocity; e.length = h.length;
        pattern.add(e);
    }
    s.project.tracks[3].pattern = 0;
    s.ui.step_cursor = 4; s.ui.step_event = 1;
}

// Roll on track 1: a bass line over bars 2 and 3 (the playable prototype's), a chord at 2.2.3, an accent at 2.3.1,
// A4 over the rows and D3 under them; the cursor on `step` and `key`.
// The place bar's previews: the kit on Pads, playing pattern slot 8, 4 bars long.
void place_scene(Shell& shell, Snapshot& s) {
    s.ui.page = PageId::Pads; s.ui.track = 3;
    s.project.tracks[3].pattern = 7;
    shell.patterns().at[3][7].length = 4 * 16 * sixteenth_ticks;
}

void roll_bass(Shell& shell, Snapshot& s, unsigned step, uint8_t key) {
    s.ui.page = PageId::Roll; s.ui.track = 0;
    auto& pattern = shell.patterns().at[0][s.project.tracks[0].pattern % pattern_count];
    pattern = Pattern {};
    pattern.length = 4 * 4 * ticks_per_quarter;
    const struct { unsigned step, length; uint8_t key, velocity, flags; } notes[] {
        {16, 3, 62, 100, 0}, {18, 1, 50, 80, 0}, {19, 1, 62, 70, 0}, {20, 1, 65, 90, 0}, {22, 2, 60, 96, 0}, {22, 2, 64, 84, 0},
        {24, 4, 57, 112, step_accent}, {25, 1, 69, 88, 0}, {26, 1, 60, 60, 0}, {28, 2, 62, 100, 0}, {30, 4, 55, 90, 0},
        {34, 2, 62, 100, 0}, {38, 2, 60, 90, 0}, {40, 4, 57, 100, 0},
    };
    for (const auto& n : notes) {
        Event e;
        e.tick = n.step * sixteenth_ticks; e.length = note_ticks(n.length * sixteenth_ticks);
        e.key = n.key; e.velocity = n.velocity; e.flags = n.flags;
        pattern.add(e);
    }
    s.ui.step_cursor = int16_t(step); s.ui.roll_key = key; s.ui.roll_view = 16; s.ui.roll_top = 67;
}

// Motion on the kit: pad A09's level and tune recorded over pattern 1, and
// A01's level (listed first: every pad's lanes show, pad by pad).
void pad_motion_kit(Shell& shell, Snapshot& s) {
    s.ui.page = PageId::Motion; s.ui.track = 3; s.playing = true; s.position = 9 * sixteenth_ticks; s.ui.recording = true;
    auto& t = s.project.tracks[3];
    t.pattern = 0; t.last_pad = 8;
    auto& p = shell.patterns().at[3][0];
    p.motion.clear();
    auto point = [&](unsigned sixteenth, PadParam which, int value, unsigned pad) {
        MotionPoint m;
        m.tick = sixteenth * sixteenth_ticks; m.param = uint8_t(motion_pad_param(which)); m.value = int16_t(value); m.pad = uint8_t(pad);
        p.write_motion(m);
    };
    const int level[] {100, 84, 62, 50, 70, 96, 110, 120};
    for (unsigned n = 0; n < 8; ++n) point(n * 2, PadParam::Level, level[n], 8);
    const int tune[] {0, 0, 5, 7, -5, 0};
    for (unsigned n = 0; n < 6; ++n) point(2 + n * 2, PadParam::Pitch, tune[n], 8);
    point(4, PadParam::Level, 40, 0);
}

// Knob FX with list entry `entry` loaded, at its initial values (as Context::knob_fx_load does).
void load_knob(KnobFx& k, unsigned entry) {
    const auto& e = knob_fx_entry(entry);
    k.choice = uint8_t(entry); k.kind = uint8_t(e.kind);
    const auto& info = effect_info(e.kind);
    for (unsigned q = 0; q < effect_params; ++q) k.params[q] = info.params[q].label ? info.params[q].initial : 0;
    if (e.param >= 0) k.params[size_t(e.param)] = e.value;
    k.settle();
}

// Knob FX C: A and B of K1-K3 as fractions of each one's range, the fader at `morph`, heard there.
void knob_settings(KnobFx& k, std::array<float, 3> a, std::array<float, 3> b, uint8_t morph) {
    const auto& info = effect_info(EffectKind(k.kind));
    for (unsigned q = 0; q < 3; ++q) {
        const auto& pi = info.params[q];
        k.a[q] = int16_t(pi.min + std::lround(a[q] * (pi.max - pi.min)));
        k.b[q] = int16_t(pi.min + std::lround(b[q] * (pi.max - pi.min)));
    }
    k.morph = morph;
    for (unsigned q = 0; q < 3; ++q) k.params[q] = k.morphed(q);
}

// Stage on `track`, on button `group`'s page `sub` (shell/stage_map.h).
// The Compressor's picture: a kick on each beat (15 columns), its hit, the mix ducking and coming back.
void kick_trail(Snapshot& s) {
    for (unsigned n = 0; n < comp_columns; ++n) {
        unsigned beat = (n + 6) % 15;
        s.comp_trail[n] = {beat < 6 ? -3.0f - 6.0f * float(beat) : -90.0f, beat == 0 ? 4.0f : 8.0f * std::exp(-float(beat - 1) / 3.5f)};
    }
}
// Compressor B: a kick on each beat of a 4/4 bar, the pump after each; this bar played up to `at` (0..1).
void kick_bar(Snapshot& s, float at, float depth) {
    constexpr unsigned per_beat = comp_bar_columns / 4;
    for (unsigned n = 0; n < comp_bar_columns; ++n) {
        unsigned in = n % per_beat;
        float pump = in < 2 ? depth * float(in + 1) / 2 : depth * std::exp(-float(in - 2) / 9.0f);
        s.comp_ghost[n] = {pump * 0.92f, in == 0};
        s.comp_bar[n] = {pump, in == 0};
    }
    s.comp_bar_at = int(at * comp_bar_columns);
}

// Time Correct C: a loose hand over the first two beats, notes off the sixteenths either way.
void loose_hand(Pattern& p) {
    p = Pattern {};
    p.length = 4 * 4 * ticks_per_quarter;
    const unsigned played[] {30, 210, 520, 700, 980, 1170, 1400, 1650};
    for (unsigned n = 0; n < 8; ++n) { Event e; e.tick = played[n]; e.key = uint8_t(48 + n % 3 * 4); p.add(e); }
}

// Time Correct: track 1's pattern in hand played by hand, felt 70 % toward Q, swung 62 %, with the groove of A3 (another
// take by hand).
void time_correct_scene(Shell& shell, const Snapshot& s) {
    auto& at = shell.patterns().at[0];
    const unsigned here = s.project.tracks[0].pattern % pattern_count, from = here == 2 ? 3 : 2;
    loose_hand(at[here]);
    loose_hand(at[from]);
    auto& feel = at[here].feel;
    feel.strength = 70; feel.swing = 62; feel.groove_from = groove_source(0, from);
    groove_of(at[from], feel);
}

// midi-track A: what a MIDI track sent over the last four seconds, a bass line and a chord, two notes on their way now.
void sent_notes(Snapshot& s, unsigned track) {
    const struct { int ago, held; uint8_t key, velocity; } line[] {
        {3900, 300, 40, 100}, {3450, 250, 43, 80}, {3000, 600, 45, 110}, {2300, 250, 40, 90}, {1900, 700, 52, 70}, {1900, 700, 55, 70},
        {1900, 700, 59, 70}, {1050, 300, 47, 104}, {600, 260, 45, 96}, {260, 0, 40, 120}, {90, 0, 52, 84},
    };
    unsigned n = 0;
    for (const auto& l : line) {
        uint32_t at = s.now - uint32_t(l.ago);
        s.ui.sent_notes[n++] = {uint8_t(track), l.key, l.velocity, at, l.held ? at + uint32_t(l.held) : 0};
    }
    s.ui.sent_next = uint8_t(n);
}

// Roadmap P3: the dust kit's pad A09 with three layers (the break's slice, the snare up two, the hat), layer 2 in hand
// and sounding.
void layered_pad(Snapshot& s, LayerPlay play) {
    auto& pad = s.project.tracks[3].pads[8];
    pad.layer_play = play; pad.low_velocity = 1; pad.high_velocity = 63;
    pad.layers[0].sample = 1; pad.layers[0].low = 64; pad.layers[0].high = 110; pad.layers[0].pitch = 2; pad.layers[0].gain = -300;
    pad.layers[1].sample = 2; pad.layers[1].low = 100; pad.layers[1].high = 127;
    s.ui.pad_layer = 1;
    PlayHead& h = s.heads[0];
    h = PlayHead {};
    h.serial = 41; h.pad = 8; h.slot = 1; h.from = 0; h.to = 26460; h.at = 6000; h.level = 0.8f; h.wake = 1; h.step = 1;
}

// Freeze plan F3's previews: track 13 an audio track (VOX) on pattern A1 of two bars with take 3 in it (`take`), or
// empty and Free (a bar), the input heard at about -12 dB; on the Song, A1's clips on its lane at bars 17, 19 and 25.
void audio_scene(Snapshot& s, bool take) {
    auto& t = s.project.tracks[12];
    t = Track {};
    t.engine = EngineKind::Audio; t.set_name("VOX");
    t.audio.source = InputSource::Mic; t.audio.monitor = TrackMonitor::Auto;
    const unsigned bar = s.project.bar_ticks();
    s.pattern = Pattern {};
    s.pattern.length = take ? 2 * bar : bar; // empty: Free, a bar long until a take sets its length (D13-B)
    if (take) {
        AudioRegion r;
        r.take = 3; r.tempo = uint16_t(s.tempo);
        r.frames = r.take_frames = uint32_t(ticks_to_frames(2 * bar, s.tempo));
        s.pattern.audio = r;
    }
    auto& sketch = s.sketches[12][0];
    sketch = PatternSketch {};
    sketch.length = s.pattern.length; sketch.notes = take; sketch.audio = s.pattern.audio;
    s.has_notes[12] = take;
    s.ui.track = 12;
    s.take.left = 0.26f; s.take.right = 0.22f;
    auto& song = s.project.song;
    for (unsigned at : {16u, 18u, 24u}) { Clip c; c.track = 12; c.pattern = 0; c.bar = uint16_t(at); c.bars = 2; song.place(c); }
    auto peaks = std::make_shared<TakePeaks>(); // a sung line: phrases rising and falling, breaths between
    auto& v = (*peaks)[3];
    v.resize(800);
    for (size_t n = 0; n < v.size(); ++n) {
        double phrase = std::fmod(double(n) / 120.0, 1.0);
        double shape = phrase < 0.85 ? std::sin(phrase / 0.85 * 3.14159) : 0.03;
        double grain = 0.75 + 0.25 * std::sin(double(n) * 0.9) * std::sin(double(n) * 0.13);
        v[n] = uint8_t(std::clamp(shape * grain * 230.0, 0.0, 255.0));
    }
    s.audio_peaks = peaks;
}
// Record to notes: Record on track 1, a plug-in, its knobs `knobs` (UiState::note_knobs), waiting for a guitar on Rear L.
void note_take_scene(Snapshot& s, unsigned knobs) {
    load_sound(s.project.tracks[0], EngineKind::Plugin, 0);
    s.project.tracks[0].set_name("PLUCK");
    s.ui.page = PageId::Record; s.ui.track = 0; s.take.level = 0.02f; s.monitoring = true;
    auto& in = s.ui.settings.input;
    in.source = InputSource::RearL; in.threshold = -30; in.monitor = Monitor::Auto; in.length = 2;
    while (rec_bars(in.length) != 4) ++in.length;
    in.notes.poly = true; in.notes.bends = NoteBends::Bend; in.notes.sensitivity = 62;
    s.ui.note_knobs = uint8_t(knobs); s.ui.note_clip = 4;
}
// After a take, laid from a pitch line as the product does it (shell/note_pattern.h).
void note_bend_scene(Snapshot& s, NoteBends bends) {
    note_take_scene(s, 2);
    auto& take = s.ui.settings.input.notes;
    take.poly = false; take.bends = bends;
    HeardNotes heard;
    heard.rate = 44100; heard.line_step = 512;
    auto note = [](double from, double to, int key) { return AudioNote {uint32_t(from * 44100), uint32_t(to * 44100), uint8_t(key), 100, 2}; };
    heard.notes = {note(0, 0.45, 59), note(0.5, 0.95, 62), note(1, 2.45, 64), note(2.5, 3.5, 67), note(3.55, 3.97, 64)};
    for (double t = 0; t < 4; t += 512 / 44100.0) {
        const double up = std::clamp(std::min((t - 1.4) / 0.17, (2.2 - t) / 0.17), 0.0, 1.0);
        heard.line.push_back(float(t < 0.48 ? 59 : t < 0.98 ? 62 : t < 2.48 ? 64 + 2 * up : t < 3.52 ? 67 + (t > 2.8 ? 0.42 * std::sin((t - 2.8) * 36) : 0) : 64));
    }
    NoteLay lay;
    lay.ticks_per_frame = 1920 / 44100.0; lay.bar_ticks = 3840; lay.most = 16 * 3840; lay.bend_lane = int(motion_bend);
    auto drawn = std::make_shared<NotePicture>();
    lay_notes(heard, take, lay, drawn->clip);
    drawn->bend_lane = lay.bend_lane;
    for (unsigned c = 0; c < 128; ++c) drawn->wave[c] = uint8_t(255 * std::exp(-double(c % 16) / 9));
    s.note_picture = drawn;
    s.ui.note_state = 3;
    s.ui.turning = 2; s.ui.turned_at = s.now;
}
void on_stage(Snapshot& s, unsigned track, unsigned group, unsigned sub) {
    s.ui.page = PageId::Stage; s.ui.track = uint8_t(track);
    s.ui.stage_group[track] = uint8_t(group); s.ui.stage_sub[track] = uint8_t(sub);
}
// Freeze plan F2c's previews: track 3 (a plug-in) with patterns P1-P4, P9 and P10, P2 playing; on the PRINT sheet all
// but P10 lit. frozen_scene(): P1-P3 frozen, Post FX, Loop, its print of P2 playing.
// What the auto sampler's check hears of an electric piano: its tone opens with velocity and jumps at 104 (an
// accent), the sixteen hits as the check keeps them and the layers it places (engine/auto_probe.h).
void piano_found(AutoFindings& f, bool accent) {
    static const float tone[] {0.16f, 0.17f, 0.19f, 0.23f, 0.29f, 0.32f, 0.36f, 0.44f, 0.49f, 0.53f, 0.60f, 0.64f, 0.86f, 0.90f, 0.95f, 0.97f};
    std::vector<uint8_t> v;
    std::vector<float> db, bright;
    for (int x = 8; x <= 127; x = x == 120 ? 127 : x + 8) v.push_back(uint8_t(x));
    for (size_t i = 0; i < v.size(); ++i) {
        db.push_back(20.0f * std::log10(0.4f + 0.6f * v[i] / 127.0f) + (accent && v[i] >= 104 ? 4.0f : 0.0f));
        bright.push_back(500.0f * std::pow(2.0f, 2.5f * tone[i]));
        f.sweep_velocity[i] = v[i]; f.sweep_bright[i] = bright[i];
    }
    f.sweep_count = uint8_t(v.size());
    f.heard = true; f.velocity = 0.6f; f.speed = 2.4f; f.accent = accent ? 104 : 0;
    for (unsigned k = 1; k <= 8; ++k) {
        const auto tops = probe_layers(v, db, bright, f.velocity, f.accent, k);
        for (size_t l = 0; l < tops.size(); ++l) f.layer_tops[k - 1][l] = tops[l];
    }
    f.layers = uint8_t(std::min<size_t>(8, probe_layers(v, db, bright, f.velocity, f.accent, 0).size()));
}

void print_scene(Snapshot& s) {
    s.ui.page = PageId::Print; s.ui.track = 2; s.playing = true;
    for (unsigned n : {0u, 1u, 2u, 3u, 8u, 9u}) { s.sketches[2][n].notes = true; s.sketches[2][n].length = 16 * ticks_per_quarter; }
    s.project.tracks[2].pattern = 1; s.playing_patterns[2] = 1; s.positions[2] = int(22 * sixteenth_ticks);
    auto& sheet = s.ui.print_sheet;
    sheet.track = 2;
    for (unsigned n : {0u, 1u, 2u, 3u, 8u}) sheet.pick(n, true);
    s.machine.track_load[2] = 0.22f;
    s.audio_rate = 48000;
}
void frozen_scene(Snapshot& s) {
    print_scene(s);
    s.ui.page = PageId::Stage;
    auto& f = s.freeze[2];
    f.state = FreezeState::Frozen;
    for (unsigned n : {0u, 1u, 2u}) f.set(n, true);
    s.prints_kept[2] = 3;
    s.printing_tracks = 1u << 2;
    s.machine.track_load[2] = 0.004f; s.live_load[2] = 0.22f;
    s.print_peaks_known = true;
    for (unsigned n = 0; n < s.print_peaks.size(); ++n) { // sixteen notes with a short tail each, a loud first of four
        unsigned in_note = n % 6;
        float level = (n / 6) % 4 == 0 ? 0.9f : 0.55f;
        s.print_peaks[n] = uint8_t(255 * level * std::exp(-0.45f * float(in_note)));
    }
}
// Freeze plan F2d: track 3 deep frozen, every pattern with notes printed (P1-P4, P9, P10), its plug-ins let go.
void deep_scene(Snapshot& s) {
    frozen_scene(s);
    auto& f = s.freeze[2];
    f.state = FreezeState::Deep;
    for (unsigned n : {0u, 1u, 2u, 3u, 8u, 9u}) f.set(n, true);
    s.prints_kept[2] = 6;
    s.machine.track_load[2] = 0.002f;
}

// Stage on track 12, a MIDI track to a synth on USB-C, channel 3.
void stage_midi(Snapshot& s, unsigned group, unsigned sub) {
    auto& t = s.project.tracks[11];
    load_sound(t, EngineKind::Midi, 0);
    t.set_name("SYNTH");
    t.params[midi_track::Port] = midi_track::UsbC; t.params[midi_track::Channel] = 3;
    t.params[midi_track::Program] = 12; t.params[midi_track::Cc2] = 20; t.params[midi_track::Cc3] = 0;
    s.ui.midi_outputs = 1 | 2;
    on_stage(s, 11, group, sub); s.playing = true;
}

// The Looper's previews: L1 playing with an overdub (stretched to another tempo), L2 recording a free take,
// L3 stopped with a change waiting, L4 armed; peaks drawn as a beat would.
// The mixer's previews: the project's tracks with their levels, track 3 a bass with EQ and a compressor at work, its
// sends into buses with effects, every strip's meter playing; `block` the lit one, in the card (Plus held).
void mixer_scene(Snapshot& s, unsigned block) {
    s.ui.page = PageId::Mixer; s.ui.track = 2; s.ui.mixer_block = uint8_t(block); s.ui.mixer_card = true; s.playing = true;
    auto& bass = s.project.tracks[2];
    if (!bass.used()) bass.engine = EngineKind::Sampler;
    bass.set_name("Bass");
    bass.mix.sends = {18, 32, 6, 12};
    bass.strip.eq = {40, 60, 20, -50, -30, 0, 20, 10, -20};
    bass.strip.comp_amount = 18; bass.strip.comp_ratio = 40;
    s.project.buses[0].fx.slots[0].kind = uint8_t(EffectKind::Reverb);
    s.project.buses[1].fx.slots[0].kind = uint8_t(EffectKind::Echo);
    const float meters[][2] {{0.70f, 0.62f}, {0.30f, 0.26f}, {0.55f, 0.50f}, {0.18f, 0.21f}, {0.08f, 0.06f}, {0.4f, 0.4f}};
    for (unsigned t = 0; t < 6; ++t) {
        if (!s.project.tracks[t].used()) s.project.tracks[t].engine = EngineKind::Sampler;
        s.strips[t] = {meters[t][0], meters[t][1], t == 2 ? 5.5f : 0.0f};
    }
    for (unsigned n = 0; n < comp_columns; ++n) {
        const float r = n % 9 < 2 ? 0.5f : 2.0f + 4.0f * float((n * 7) % 11) / 10.0f;
        s.strip_trail[n] = {-12.0f + float(n % 5), r};
    }
    for (unsigned b = 0; b < spectrum_bands; ++b) { // a bass's: strong under 150 Hz, falling off above, some grit up top
        const float oct = std::log2(spectrum_band_hz(float(b) + 0.5f) / 90.0f);
        s.spectrum[b] = -14 - (oct > 0 ? 7 * oct : -9 * oct) + 3 * std::sin(float(b) * 0.9f) + 2 * std::sin(float(b) * 0.37f + 1);
    }
}

// The mixer's second row (Pad Bank): submixes, buses, the input and the master, with the bass routed to submix 2.
void mixer_other_scene(Snapshot& s, unsigned strip, unsigned block) {
    mixer_scene(s, block);
    s.ui.mixer_bank = 1; s.ui.mixer_other = uint8_t(other_place(strip));
    s.project.tracks[2].mix.out = out_sub(1);
    auto& sub = s.project.subs[1];
    std::snprintf(sub.name, sizeof(sub.name), "%s", "DRUMS");
    sub.mix.sends = {24, 0, 10, 0}; sub.mix.level = 96; sub.mix.pan = -8;
    sub.strip.eq = {30, 10, 0, -20, 0, 10, 30, 20, 0};
    s.project.buses[1].strip.eq = {-60, -30, 0, 0, 0, 0, 0, -20, -40}; s.project.buses[1].level = 64;
    s.project.subs[3].mix.mute = true;
    const float meters[][2] {{0.2f, 0.18f}, {0.62f, 0.58f}, {0.1f, 0.12f}, {0.0f, 0.0f}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
                             {0.35f, 0.3f}, {0.42f, 0.4f}, {0.05f, 0.04f}, {0, 0}, {0.15f, 0.12f}, {0.72f, 0.7f}};
    for (unsigned n = 0; n < other_count; ++n) s.strips[other_row[n]] = {meters[n][0], meters[n][1], 0.0f};
    s.project.compressor.on = true; s.project.compressor.amount = 45; s.project.input_wet = true; // the master's COMP, the input's RECORD
    for (unsigned n = 0; n < comp_columns; ++n) s.comp_trail[n] = {-10.0f, n % 7 < 2 ? 0.4f : 1.5f + 3.0f * float((n * 5) % 9) / 8.0f};
}

// The mixer on the input, with effects on its chain.
void input_chain_scene(Snapshot& s) {
    mixer_other_scene(s, strip_input, 0);
    const EffectKind kinds[] {EffectKind::Gate, EffectKind::Drive, EffectKind::Reverb};
    for (unsigned k = 0; k < 3; ++k) {
        auto& slot = s.project.input_fx.slots[k];
        slot.kind = uint8_t(kinds[k]);
        for (unsigned q = 0; q < effect_params; ++q) slot.params[q] = effect_info(kinds[k]).params[q].initial;
    }
    s.ui.fx_cursor[UiState::cursor_of(input_chain)] = 1;
}

void looper_scene(Snapshot& s) {
    s.ui.page = PageId::Looper; s.playing = true; s.ui.loop = 0;
    s.project.looper.on = true; s.looper_on = true; s.loop_tick = 3840 * 2 + 960 * 2 + 100;
    auto fill = [](Snapshot::LoopShown& l, unsigned seed) {
        for (unsigned c = 0; c < looper::peak_columns; ++c) {
            unsigned beat = c % 32;
            float env = beat < 3 ? 1.0f : std::exp(-float(beat) / (8.0f + seed));
            l.peaks[c] = uint8_t(std::min(255.0f, 40 + 200 * env * (0.6f + 0.4f * std::fabs(std::sin(c * 0.37f + seed)))));
        }
    };
    auto& a = s.loops[0].view; a.state = Looper::State::Overdub; a.length = 176400; a.position = 70000; a.span = a.length; a.ticks = 4 * 3840;
    a.tempo = 1200; a.layers = 3; a.undo = looper::Undo::Undo; a.ready = true; a.stretched = true; a.source = looper::source_input; fill(s.loops[0], 1);
    s.loops[0].meter = 0.5f;
    auto& b = s.loops[1].view; b.state = Looper::State::Recording; b.length = 0; b.position = 60000; b.span = 176400; b.ready = true; b.layers = 1;
    b.source = looper::source_track(2); fill(s.loops[1], 3);
    auto& c = s.loops[2].view; c.state = Looper::State::Stopped; c.pending = Looper::Pending::Play; c.length = 44100; c.position = 12000; c.span = c.length;
    c.ticks = 3840; c.tempo = 1200; c.layers = 1; c.ready = true; c.source = looper::source_mix; fill(s.loops[2], 5);
    auto& d = s.loops[3].view; d.state = Looper::State::Armed; d.bars = 2; d.ready = true; d.source = looper::source_loop(0);
    s.project.looper.loops[3].bars = 2; s.project.looper.loops[1].source = looper::source_track(2);
    s.project.loop_mix[0].level = 110; s.project.loop_mix[0].send = 30; s.project.loop_mix[1].pan = -20; s.project.loop_mix[2].mute = true;
    s.project.loop_mix[3].solo = true; s.project.loop_mix[3].bus = 2; s.project.loop_mix[3].send = 55;
}

// The loop's sheet (B3 MORE) on loop `l`, no change waiting, with the kit (track 4) in hand: COMMIT lands on B01.
// A synth track on the Prog layout with a 20-chord progression (plain names for the previews).
void prog_scene(Snapshot& s) {
    s.ui.page = PageId::Keys; s.playing = true;
    auto& t = s.project.tracks[0];
    t.layout = PadLayout::Prog; t.octave = 2; t.bank = 0;
    t.prog = Progression {};
    std::snprintf(t.prog.name, sizeof(t.prog.name), "Minor 9ths");
    std::snprintf(t.prog.file, sizeof(t.prog.file), "Minor 9ths");
    t.prog.root = 9;
    struct Row { const char* name; std::array<uint8_t, 6> notes; };
    static const Row rows[] {
        {"Amin9", {45, 55, 60, 64, 67, 71}}, {"Dmin9", {38, 53, 57, 60, 64, 0}}, {"GMaj9", {43, 54, 57, 59, 62, 0}}, {"CMaj7", {48, 55, 59, 64, 0, 0}},
        {"Fmaj7/A", {45, 53, 57, 60, 64, 0}}, {"Bmin7(b5)", {47, 57, 62, 65, 0, 0}}, {"E7(#9)", {40, 56, 62, 67, 0, 0}}, {"Amin7", {45, 55, 60, 64, 0, 0}},
        {"D9sus4", {38, 55, 60, 64, 0, 0}}, {"GMaj(add2)/B", {47, 55, 57, 62, 0, 0}}, {"Cmin9", {48, 58, 63, 67, 62, 0}}, {"F13", {41, 51, 57, 62, 0, 0}},
        {"Bbmaj9", {46, 57, 60, 62, 65, 0}}, {"Emin11", {40, 55, 57, 62, 66, 0}}, {"A7(#9#5)", {45, 55, 60, 61, 65, 0}}, {"Dmin9", {50, 60, 64, 65, 69, 0}},
        {"G6/9", {43, 52, 57, 59, 62, 0}}, {"C#min7", {49, 59, 64, 68, 0, 0}}, {"F#min9", {42, 57, 61, 64, 68, 0}}, {"Bsus4", {47, 59, 64, 66, 0, 0}},
    };
    unsigned n = 0;
    for (const auto& r : rows) {
        auto& c = t.prog.chords[n++];
        std::snprintf(c.name, sizeof(c.name), "%s", r.name);
        for (auto k : r.notes) if (k) c.notes[c.count++] = k;
        std::array<int, notes_per_step> keys {};
        for (unsigned k = 0; k < c.count; ++k) keys[k] = c.notes[k];
        sort_notes(keys, c.count);
        for (unsigned k = 0; k < c.count; ++k) c.notes[k] = uint8_t(keys[k]);
    }
    t.prog.chords[0].root = true;
    t.prog.count = uint8_t(n);
    s.ui.prog_count = 12; s.ui.prog_at = 4;
}

void looper_sheet(Snapshot& s, unsigned l) {
    looper_scene(s);
    s.ui.loop_sheet = true; s.ui.loop = uint8_t(l); s.ui.track = 3;
    s.loops[l].view.pending = Looper::Pending::None;
    s.project.looper.loops[2].source = looper::source_mix; s.project.looper.loops[3].source = looper::source_loop(0); // as their views say
}

// Plug-ins (docs/MELODEE.md): a Plugins folder as the picker lists it, and a PLUGIN track's panel as the rack fills it.
void plugin_listing(Snapshot& s) {
    auto& v = s.plugins;
    v.root = "/media/card/Melodee/Plugins"; v.folder = v.root; v.top = false; v.home = true; // above it: Melodee, then the card's top
    auto add = [&](const char* name, bool folder, PluginFormat format, int8_t instrument, const char* why = "") {
        PluginFile f;
        f.name = name; f.folder = folder; f.format = format; f.instrument = instrument; f.why = why;
        f.path = v.root + "/" + name;
        v.files.push_back(f);
    };
    add("Open MPC", true, PluginFormat::Vst3, -1);
    add("Reverbs", true, PluginFormat::Vst3, -1);
    add("Bass Synth", false, PluginFormat::Vst2Arm32, 1);
    add("Melodee Poly", false, PluginFormat::Vst2, 1);
    add("Drum Machine", false, PluginFormat::Vst2, 1);
    add("Plate Reverb", false, PluginFormat::Vst3, 0);
    add("Desktop Synth", false, PluginFormat::Vst3, -1, "Windows and Mac builds only");
    add("Melodee PD", false, PluginFormat::Vst2, -1);
    add("Effect Pack", false, PluginFormat::Vst3, 0);
    v.files.back().plugins = 214; // a bundle of many: a row that opens
}

// GET MORE (pages/modules_page.cpp): Schwung's catalog as the manager would have it, demo modules of each kind and in
// each state (installed, an update, files of one's own to add, Python with it and downloading, queued, Move only, not
// working, needed by another), and the picker's Schwung folder with its Get more row.
std::shared_ptr<schwung::ManagerState> modules_demo() {
    auto st = std::make_shared<schwung::ManagerState>();
    st->live = true; st->catalog_at = 1765900000; st->catalog_age = 120; st->network = "online";
    st->card = "/media/card/Melodee/Schwung";
    auto add = [&](const char* id, const char* name, const char* type, const char* latest, const char* author, const char* text) -> schwung::ModuleState& {
        schwung::ModuleState m;
        m.id = id; m.name = name; m.type = type; m.latest = latest; m.author = author; m.description = text; m.in_catalog = true;
        m.min_host = "0.3.0";
        st->modules.push_back(m);
        return st->modules.back();
    };
    auto installed = [&](schwung::ModuleState& m, const char* version) {
        m.installed = true; m.installed_version = version;
        m.folder = st->card + "/modules/" + schwung::folder_of(m.type) + "/" + m.id;
    };
    installed(add("poly-pad", "Poly Pad", "sound_generator", "1.2.0", "Demo Instruments",
                  "A warm eight-voice pad: two oscillators, a resonant filter and a slow chorus."), "1.2.0");
    installed(add("fm-keys", "FM Keys", "sound_generator", "1.1.0", "Demo Instruments",
                  "Electric pianos and bells from four operators, with a velocity-tracking tine."), "1.0.0");
    st->modules.back().update = true;
    add("sound-fonts", "Sound Fonts", "sound_generator", "0.4.2", "Demo Instruments (port: Demo Lab)",
        "Plays General MIDI sound fonts: pianos, strings, drums and more, from one .sf2 file. Each preset of the font is "
        "a program, picked on PRESETS; the pads play its drum kit where it has one.").requires =
        ".sf2 soundfont files (place in module's soundfonts/ folder)";
    auto& radio = add("web-radio", "Web Radio", "sound_generator", "0.6.0", "Demo Lab",
                      "Plays streams and tracks found on the web by name, into the track as an instrument.");
    radio.python = true; radio.python_fetch = 31652871; radio.python_card = 42959609;
    add("grain-cloud", "Grain Cloud", "sound_generator", "0.3.0", "Demo Lab", "Granular clouds from the input or a sample.");
    add("tape-echo", "Tape Echo", "audio_fx", "2.0.1", "Demo Effects", "A tape delay with wow, flutter and a spring.");
    installed(st->modules.back(), "2.0.1");
    st->modules.back().needed_by = {"echo-sync"};
    add("hall-reverb", "Hall Reverb", "audio_fx", "2.1.0", "Demo Effects", "Large halls and plates, with a shimmer.");
    add("amp-model", "Amp Model", "audio_fx", "0.9.0", "Demo Effects", "Guitar amps and pedals captured as models.").requires =
        ".nam model files (free models at tonehunt.org and tone3000.com)";
    auto& glitch = add("glitch", "Glitch", "audio_fx", "1.0.0", "Demo Lab", "Stutters, reverses and repitches slices of the sound.");
    glitch.min_host = "9.0.0"; glitch.support = schwung::Support::NotWorking;
    glitch.why_not = "needs Schwung 9.0.0 or later; Melodee carries Schwung " + std::string(schwung::host_version);
    installed(add("arpeggiator", "Arpeggiator", "midi_fx", "1.4.0", "Demo Lab", "Up, down, random and played order, over four octaves."), "1.4.0");
    installed(add("echo-sync", "Echo Sync", "midi_fx", "0.2.0", "Demo Lab", "Sends Tape Echo's time from the tempo."), "0.2.0");
    st->modules.back().needs = {"tape-echo"};
    add("chord-maker", "Chord Maker", "midi_fx", "1.0.0", "Demo Lab", "One note in, a chord of the key out.");
    auto& sampler = add("auto-sampler", "Auto Sampler", "tool", "0.1.1", "Demo Lab", "Samples a synth on the USB port, note by note, into a kit.");
    sampler.support = schwung::Support::MoveOnly; sampler.why_not = "Move only: it takes over the Move's pads, steps and screen";
    st->working = true; st->job = {"install", "web-radio", "download", 1363149, 3565158};
    st->queue = {{"install", "grain-cloud", "", 0, 0}};
    return st;
}
// The card pulled while Web Radio came: not installed, why, and nothing on a card now.
std::shared_ptr<schwung::ManagerState> modules_card_pulled() {
    auto st = modules_demo();
    st->working = false; st->queue.clear(); st->card.clear();
    for (auto& m : st->modules) { m.installed = m.update = false; m.installed_version.clear(); m.folder.clear(); m.needed_by.clear(); }
    st->have_last = true; st->last = {"install", "web-radio", "the card was taken out", false}; st->lasts = 1;
    return st;
}
// GET MORE open for `target` (track 3's instrument, its first effect slot, its first MIDI FX), the row named in hand.
void get_more_scene(Snapshot& s, UiState::PluginTarget target, const char* row, std::shared_ptr<schwung::ManagerState> st = modules_demo()) {
    s.ui.page = PageId::Modules; s.ui.track = 2; s.ui.plugin_target = target; s.ui.plugin_chain = 2; s.ui.plugin_slot = 0;
    s.ui.modules_kind = uint8_t(module_kind_of(target));
    const auto rows = module_rows(*st, s.ui.modules_kind);
    s.ui.modules_count = uint16_t(rows.size());
    for (unsigned n = 0; n < rows.size(); ++n)
        if (st->modules[rows[n]].name == row) s.ui.modules_cursor = uint16_t(n);
    s.modules = std::move(st);
}
// Ellic Studio's plug-in list in GET MORE as the store would have it, some of the real list's: some installed, one of
// them with its panel missing, an update, one downloading, one queued; GreasyCratez's effects in their group.
std::shared_ptr<schwung::ManagerState> plugins_demo() {
    auto st = std::make_shared<schwung::ManagerState>();
    st->plugin_list = true;
    st->live = true; st->catalog_at = 1765900000; st->catalog_age = 120; st->network = "online";
    st->card = "/media/card";
    auto add = [&](const char* id, const char* name, const char* type, const char* latest, const char* author, const char* text, const char* group = "") -> schwung::ModuleState& {
        schwung::ModuleState m;
        m.id = id; m.name = name; m.type = type; m.latest = latest; m.author = author; m.description = text; m.subcategory = group; m.in_catalog = true;
        st->modules.push_back(m);
        return st->modules.back();
    };
    auto installed = [&](schwung::ModuleState& m) {
        m.installed = true; m.installed_version = m.latest;
        m.folder = st->card + "/Melodee/Plugins/" + (m.subcategory.empty() ? "" : m.subcategory + "/") + m.name;
    };
    installed(add("melodee-poly", "Melodee Poly", "sound_generator", "1.0.0", "Ellic Studio", "Polysynth"));
    add("melodee-pd", "Melodee PD", "sound_generator", "1.0.0", "Ellic Studio", "Phase distortion synth");
    add("melodee-chip", "Melodee Chip", "sound_generator", "1.0.0", "Ellic Studio", "Chip synth");
    auto& modules = add("melodee-modules", "Melodee Modules", "sound_generator", "0.2.0", "Ellic Studio", "Plays Melodee synth modules (.mmod)");
    installed(modules);
    modules.installed_version.clear(); modules.update = true;
    add("mpc-plaits", "MPC Plaits", "sound_generator", "1.1.0", "poloq", "All 24 Plaits models, up to 8 voices");
    add("neural-amp-modeler", "Neural Amp Modeler", "audio_fx", "0.8.0", "Steven Atkinson", "Amp and pedal captures");
    for (const char* name : {"Backspinz", "Bathhouse", "Bipolar Feedback", "Bitbratz", "Bugz", "Choruz", "Colorful"})
        add(name, name, "audio_fx", "0.1.3", "GreasyCratez", "A bucket-brigade delay that steps the pitch of its repeats", "GreasyCratez");
    for (auto& m : st->modules)
        if (m.name == "Backspinz" || m.name == "Bathhouse") installed(m);
    for (auto& m : st->modules)
        if (m.name == "Bathhouse") m.again = "Its panel is missing";
    st->working = true; st->job = {"install", "melodee-pd", "download", 402653, 780086};
    st->queue = {{"install", "mpc-plaits", "", 0, 0}};
    return st;
}
// GET MORE on it, the row named in hand; `group` 1: in the GreasyCratez folder.
void plugin_list_scene(Snapshot& s, UiState::PluginTarget target, const char* row, unsigned group = 0, std::shared_ptr<schwung::ManagerState> st = plugins_demo()) {
    get_more_scene(s, target, "", std::move(st));
    s.ui.modules_source = UiState::modules_store; s.ui.modules_group = uint8_t(group);
    const auto& state = *s.modules;
    const auto rows = module_rows(state, s.ui.modules_kind, group);
    const auto folders = module_folders(state, s.ui.modules_kind, group);
    s.ui.modules_count = uint16_t(rows.size() + folders.size());
    for (unsigned n = 0; n < rows.size(); ++n)
        if (state.modules[rows[n]].name == row) s.ui.modules_cursor = uint16_t(n);
    for (unsigned n = 0; n < folders.size(); ++n)
        if (folders[n].name == row) s.ui.modules_cursor = uint16_t(rows.size() + n);
}
std::shared_ptr<schwung::ManagerState> plugins_offline() {
    auto st = plugins_demo();
    st->working = false; st->queue.clear(); st->live = false; st->catalog_age = 3 * 86400; st->network = "offline";
    return st;
}
void remove_asked(Snapshot& s, const char* name, RemoveAsks asks) {
    s.ui.ask = UiState::Ask::RemoveModule; s.ui.ask_target = int(asks); std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", name);
}
// The picker in the Schwung folder: its kinds' folders and Get more; `kinds` false: none installed yet, `card` false: none.
void schwung_listing(Snapshot& s, bool kinds, bool card = true) {
    s.ui.page = PageId::Plugins; s.ui.track = 2; s.ui.plugin_target = UiState::PluginTarget::Instrument;
    auto& v = s.plugins;
    const std::string modules = "/media/card/Melodee/Schwung/modules";
    v.root = card ? "/media/card/Melodee/Plugins" : ""; v.folder = card ? modules : ""; v.top = false; v.home = !card; v.name = card ? "Schwung" : "";
    auto add = [&](const std::string& path, const char* name, bool more, const char* why = "") {
        PluginFile f; f.path = path; f.name = name; f.folder = true; f.more = more; f.why = why;
        v.files.push_back(f);
    };
    if (kinds) { add(modules + "/sound_generators", "Synths", false); add(modules + "/audio_fx", "Audio FX", false); add(modules + "/midi_fx", "MIDI FX", false); }
    add(card ? modules : "", "Get more", true, card ? "" : "Needs a card");
    s.ui.plugins_count = uint16_t(v.files.size()); s.ui.plugins_cursor = uint16_t(v.files.size() - 1);
}

// The rack's panel for a plug-in (plugin/plugin_panel.h). An instrument on Melodee Poly's pages (its skin's tabs, two
// rows each): `page` 0 OSC (no picture), 1 FILTER (the filter curve), 2 AMP ENV (the envelope); its first row in hand.
// An effect on one page with no name, its sound measured.
void plugin_panel(Snapshot& s, unsigned entry, const char* name, const char* format, bool instrument, PluginStatus status, int page = 0) {
    auto& panel = s.ui.plugin_panel;
    panel = {};
    panel.entry = uint8_t(entry); panel.status = status; panel.instrument = instrument;
    std::snprintf(panel.name, sizeof(panel.name), "%s", name);
    std::snprintf(panel.format, sizeof(panel.format), "%s", format);
    if (status == PluginStatus::Failed) std::snprintf(panel.error, sizeof(panel.error), "libGL.so.1: cannot open shared object file");
    if (status != PluginStatus::Ready) return;
    panel.load = 216; panel.programs = 12;
    struct Param { const char* name; const char* text; int16_t value; uint16_t steps; };
    static const Param osc[6] {{"Osc A Freq", "+7 st", 646, 0}, {"Osc A PW", "50 %", 500, 0}, {"Osc A Saw", "On", 1000, 2},
                               {"Osc A Pulse", "Off", 0, 2}, {"Osc A Sync", "Off", 0, 2}, {"", "", 0, 0}};
    static const Param filter[6] {{"Cutoff", "62 %", 620, 0}, {"Resonance", "28 %", 280, 0}, {"Filter Env Amount", "45 %", 450, 0},
                                  {"Key Track", "Half", 500, 3}, {"Vel > Filter", "40 %", 400, 0}, {"", "", 0, 0}};
    static const Param amp[6] {{"Amp Attack", "0", 0, 0}, {"Amp Decay", "50", 500, 0}, {"Amp Sustain", "80 %", 800, 0},
                               {"Amp Release", "35", 350, 0}, {"Vel > Amp", "65 %", 650, 0}, {"", "", 0, 0}};
    static const Param effect[6] {{"Size", "62 %", 620, 0}, {"Decay", "2.4 s", 480, 0}, {"Mix", "35 %", 350, 0},
                                  {"Damping", "40 %", 400, 0}, {"Pre-delay", "12 ms", 120, 0}, {"Width", "100 %", 1000, 0}};
    static const Param output[6] {{"Volume", "-3.0 dB", 700, 0}, {"Pan", "C", 500, 0}, {"Glide", "120 ms", 240, 0},
                                  {"Voices", "8", 1000, 8}, {"Bend Range", "2", 160, 0}, {"", "", 0, 0}};
    static const Param eq[6] {{"Low Freq", "120 Hz", 320, 0}, {"Low Gain", "+3.0 dB", 580, 0}, {"Low Q", "0.70", 300, 0},
                              {"High Freq", "4.2 kHz", 740, 0}, {"High Gain", "-4.5 dB", 380, 0}, {"High Q", "1.40", 420, 0}};
    static const char* const tabs[6] {"OSC", "FILTER", "AMP ENV", "OUTPUT", "EQ", "MOD 1-4"};
    const Param* rows = !instrument ? effect : page == 1 ? filter : page == 2 ? amp : page == 3 ? output : page == 4 ? eq : osc;
    unsigned at = instrument ? unsigned(std::clamp(page, 0, 4)) : 0;
    panel.pages = instrument ? 6 : 1; panel.page = uint16_t(at);
    panel.rows = uint16_t(panel.pages * 2); panel.row = uint16_t(at * 2);
    panel.page_rows = 2; panel.page_row = 0;
    panel.prev_page = uint16_t(at > 0 ? (at - 1) * 2 : 0); panel.next_page = uint16_t(at + 1 < panel.pages ? (at + 1) * 2 : at * 2);
    if (instrument) std::snprintf(panel.page_name, sizeof(panel.page_name), "%s", tabs[at]);
    panel.window_first = uint16_t(panel.row * 3); panel.window_rows = 2;
    for (unsigned k = 0; k < 6; ++k) {
        auto& c = panel.window[k];
        if (!rows[k].name[0]) continue;
        c.used = true; c.value = rows[k].value; c.steps = rows[k].steps;
        std::snprintf(c.name, sizeof(c.name), "%s", rows[k].name);
        std::snprintf(c.text, sizeof(c.text), "%s", rows[k].text);
        if (k < 3) panel.params[k] = c;
    }
    if (instrument && at >= 1) { // the page's picture, from slots in hand (and the next row's)
        static const PagePicture kinds[5] {PagePicture::None, PagePicture::Filter, PagePicture::Envelope, PagePicture::Value, PagePicture::Eq};
        static const unsigned counts[5] {0, 2, 4, 3, 6};
        panel.picture = uint8_t(kinds[at]);
        for (unsigned n = 0; n < counts[at]; ++n) { panel.picture_params[n] = panel.window[n]; panel.picture_slots[n] = int16_t(panel.window_first + n); }
    }
    if (!instrument) { // a few bars of a beat through it, newest on the right
        panel.measured = true; panel.level_in = 520; panel.level_out = 610;
        for (size_t n = 0; n < panel.scope.size(); ++n) {
            float beat = std::pow(1.0f - float(n % 16) / 16.0f, 2.2f), a = 0.15f + 0.6f * beat, b = 0.12f + 0.55f * std::pow(1.0f - float((n + 2) % 16) / 16.0f, 2.2f);
            auto byte = [](float v) { return uint32_t(uint8_t(int8_t(std::lround(v * 127)))); };
            panel.scope[n] = byte(-a * 0.9f) | byte(a) << 8 | byte(-b * 0.9f) << 16 | byte(b) << 24;
        }
    }
    s.ui.plugin_row[entry] = panel.row;
}

// The example skin (sdk/sample-plugin-sdk/examples/page-skin, Melodee Poly) on the panel's page, bound as the rack binds it: each
// control's parameter is the window's parameter of that name. The preview runs from the repository's top.
void skin_panel(Snapshot& s) {
    auto& panel = s.ui.plugin_panel;
    std::ifstream in("sdk/sample-plugin-sdk/examples/page-skin/sample-pages.json");
    std::string text((std::istreambuf_iterator<char>(in)), {});
    PageFile file;
    std::string why;
    if (!read_page_file(text, file, why)) return;
    std::vector<std::string> names, ids;
    std::vector<int> shown;
    for (unsigned k = 0; k < panel.window.size(); ++k) { names.push_back(panel.window[k].name); ids.push_back(std::to_string(k)); if (panel.window[k].used) shown.push_back(int(k)); }
    std::vector<std::string> problems;
    s.plugin_skin = load_skin(file.skin, "sdk/sample-plugin-sdk/examples/page-skin", shown, names, ids, problems);
    if (!s.plugin_skin) return;
    for (size_t n = 0; n < s.plugin_skin->pages.size(); ++n) {
        if (s.plugin_skin->pages[n].first != panel.page_name) continue;
        panel.skin_page = int16_t(n);
        size_t at = 0;
        for (const auto& c : s.plugin_skin->pages[n].second.controls) {
            if (c.param < 0 || at >= panel.skin_params.size()) continue;
            panel.skin_params[at] = panel.window[size_t(c.param)];
            panel.skin_slots[at++] = int16_t(panel.window_first + c.param);
        }
    }
}

void plugin_track(Snapshot& s, PluginStatus status, int page = 0) { // on Stage's B1 EDIT
    auto& t = s.project.tracks[2];
    t.engine = EngineKind::Plugin; t.plugin = 0; t.set_name("BASS SYNTH");
    auto edit = stage_find(EngineKind::Plugin, StageKind::PluginEdit);
    on_stage(s, 2, edit.at.group, edit.at.sub);
    std::snprintf(s.project.plugins[0].path, plugin_path_length, "/media/card/Melodee/Plugins/Bass Synth");
    plugin_panel(s, 0, "Bass Synth", "ARMV7", true, status, page);
}

// The same by the kind of page, wherever the track's Stage keeps it (shell/stage_map.h); a PLUGIN track's plug-in
// open, as the MPC has it on every Stage page (B1 then says PRESETS).
// Track 4's kit in colours, as an MPC kit brings them (kick red, snare blue, hats green) and Stage's COLOUR picks them
// (breaks 1-4 Violet, A09 in hand Teal); breaks 6-12 stay in the track's colour.
void coloured_kit(Snapshot& s) {
    auto& pads = s.project.tracks[3].pads;
    pads[0].colour = full_colour(0x7F0000); pads[1].colour = 0x0000FF; pads[2].colour = pads[3].colour = 0x00FF00;
    for (unsigned n = 4; n < 8; ++n) pads[n].colour = ui::track_shades[7][0];
    pads[8].colour = ui::track_shades[2][0];
}
void on_stage(Snapshot& s, unsigned track, StageKind kind) {
    const auto& t = s.project.tracks[track];
    auto f = stage_find(t.engine, kind);
    on_stage(s, track, f.at.group, f.at.sub);
    if (t.engine == EngineKind::Plugin) plugin_panel(s, t.plugin, t.plugin == 0 ? "Melodee Poly" : "Plug-in", "VST3", true, PluginStatus::Ready);
}
// Stage's MIDI FX on track 3 (or on track 4, the kit): one effect in hand with values that show its picture, or none
// (None); `full` its page.
void note_fx_scene(Snapshot& s, NoteFxKind kind, bool full = false, unsigned track = 2) {
    on_stage(s, track, StageKind::NoteFx);
    s.playing = true;
    s.project.root = 0; s.project.scale = 1;
    auto& t = s.project.tracks[track];
    if (track == 2) t.set_name("PLUCK");
    t.note_fx = NoteFxChain {};
    s.ui.note_fx_cursor[track] = 0;
    s.ui.note_fx_panel = full;
    if (kind == NoteFxKind::None) return;
    auto& slot = t.note_fx.slots[0];
    slot = new_note_fx(kind);
    if (kind == NoteFxKind::Strum) slot.params = {18, 0, -40, 0, 0, 0};
    if (kind == NoteFxKind::Echo) slot.params = {6, 3, 30, 0, 80, 0};
    if (kind == NoteFxKind::Scale) { slot.params = {0, 1, 2, 0, 2, 0}; s.project.scale = chromatic_scale; } // Steps
    if (kind == NoteFxKind::Random) slot.params = {35, 80, 25, 1, 0, 0};
    auto cards = page_bindings(s.project, s.ui, s.pattern, false);
    for (unsigned k = 0; k < 3; ++k) // the pots on their values
        if (cards[k].bound()) { s.ui.pots[k].position = int16_t(std::lround(cards[k].fraction() * 127)); s.ui.pots[k].engaged = true; }
}
// Track 4 as a KEYGROUP track on Stage's `kind`: the .exs choir (or the break as one WAV across the keys) on its one
// sound, pad 1.
// Covers for the previews (ui/covers.h): made-up packs on a made-up card, each cover drawn here (rings and a word),
// so no real expansion's art is in the guide's pictures.
constexpr const char* demo_expansions = "/media/card/Samples/Expansions";
juce::Image made_cover(uint32_t ground, uint32_t ink, const char* word) {
    juce::Image image(juce::Image::ARGB, 512, 512, true);
    juce::Graphics g(image);
    g.fillAll(juce::Colour(ground));
    g.setColour(juce::Colour(ink));
    for (int r = 0; r < 7; ++r) {
        const float radius = 40.0f + float(r) * 30.0f;
        g.drawEllipse(330 - radius, 200 - radius, 2 * radius, 2 * radius, 9);
    }
    g.setColour(juce::Colour(0xfff6f2ea));
    g.setFont(juce::FontOptions(88.0f, juce::Font::bold));
    g.drawText(word, 36, 330, 450, 150, juce::Justification::bottomLeft);
    return image;
}
std::string demo_pack(const char* name) { return std::string(demo_expansions) + "/" + name; }
void demo_covers() {
    using packs::Pack;
    auto pack = [](const char* name, const char* maker, unsigned kits, unsigned keygroups, bool art) {
        Pack p;
        p.pack = true; p.title = name; p.maker = maker; p.kits = kits; p.keygroups = keygroups;
        if (art) p.art = {demo_pack(name) + "/cover.jpg", {}};
        packs::put(demo_pack(name), p);
        return p;
    };
    pack("Dust Kits", "Demo Sounds", 3, 0, true);
    pack("Field Drums", "", 2, 0, false);
    const Pack organs = pack("Velvet Organs Vol. 2", "Demo Sounds", 0, 6, true);
    pack("Tape Keys", "Demo Sounds", 1, 4, true);
    ui::put_cover(demo_pack("Dust Kits"), made_cover(0xff2b2420, 0xffe0703c, "DUST"));
    ui::put_cover(demo_pack("Velvet Organs Vol. 2"), made_cover(0xff1f2a3a, 0xff6fb3c9, "VELVET"));
    ui::put_cover(demo_pack("Tape Keys"), made_cover(0xff332a3d, 0xffd9b24a, "TAPE"));
    // An .xpn not installed yet, on the card's Samples folder.
    Pack zip = organs;
    zip.art = {"/media/card/Samples/Velvet Organs Vol 2.xpn", "cover.jpg"};
    packs::put("/media/card/Samples/Velvet Organs Vol 2.xpn", zip);
    ui::put_cover("/media/card/Samples/Velvet Organs Vol 2.xpn", made_cover(0xff1f2a3a, 0xff6fb3c9, "VELVET"));
    // Files from them (RECENT, LOAD KIT, ZONES): each takes its pack's cover.
    auto file = [](const std::string& path, const char* pack_name, uint32_t ground, uint32_t ink, const char* word) {
        Pack p;
        p.art = {demo_pack(pack_name) + "/cover.jpg", {}};
        packs::put(path, p);
        ui::put_cover(path, made_cover(ground, ink, word));
    };
    file(demo_pack("Dust Kits") + "/Kit-Dust Heavy.xpm", "Dust Kits", 0xff2b2420, 0xffe0703c, "DUST");
    file(demo_pack("Velvet Organs Vol. 2") + "/Organ-Velvet Combo.xty", "Velvet Organs Vol. 2", 0xff1f2a3a, 0xff6fb3c9, "VELVET");
    file(demo_pack("Tape Keys") + "/Keys-Tape Rhodes.xpm", "Tape Keys", 0xff332a3d, 0xffd9b24a, "TAPE");
}
// The Samples browser in the Expansions folder (mock 1C): Dust Kits, Field Drums (no art: its monogram), Velvet
// Organs, Tape Keys; the cursor on `at`.
void expansions_scene(Snapshot& s, unsigned at) {
    s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
    s.files_folder = demo_expansions; s.files_top = false;
    for (auto name : {"Dust Kits", "Field Drums", "Velvet Organs Vol. 2", "Tape Keys"}) {
        SampleFile f;
        f.path = demo_pack(name); f.name = juce::String(name).toUpperCase().toStdString(); f.folder = true;
        s.files.push_back(f);
    }
    s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = uint16_t(at);
    s.ui.turning = 0; s.ui.turned_at = s.now;
}

void keygroup_scene(Snapshot& s, StageKind kind, bool wav = false) {
    auto& t = s.project.tracks[3];
    t.engine = EngineKind::Keygroup;
    t.pads[0] = t.pads[8];
    for (unsigned n = 1; n < sampler_pads; ++n) t.pads[n] = PadSound {};
    t.last_pad = 0;
    t.set_name(wav ? "BREAK" : "CHOIR");
    if (wav) s.sample = break_sample();
    else choir_pad(s, 0);
    on_stage(s, 3, kind);
    s.playing = true;
}
// Stage B1 on track 1 (Melodee Poly, plug-in entry 0): its presets, `programs` of them (0: its face instead).
// A stand-in plug-in's own picture for the previews (plugin/plugin_screen.h), drawn here with JUCE as a plug-in would
// draw its own: its name, a wave and three knobs in its own colours, so the pages around it can be seen.
ScreenPicturePtr preview_screen(unsigned entry, uint8_t area) {
    const int w = int(picture_width), h = int(area ? app_profile().plugin_strip_rows : app_profile().plugin_page_rows);
    juce::Image image(juce::Image::ARGB, w, h, true);
    {
        juce::Graphics g(image);
        g.fillAll(juce::Colour(0xff0b1418));
        g.setColour(juce::Colour(0xff12303a));
        for (int x = 8; x < w; x += 16) g.fillRect(x, 0, 1, h);
        for (int y = 8; y < h; y += 16) g.fillRect(0, y, w, 1);
        g.setColour(juce::Colour(0xffddeff2));
        g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
        g.drawText("SCREEN EXAMPLE", 10, 2, 200, 18, juce::Justification::centredLeft);
        juce::Path wave;
        const float top = 26, wave_h = float(h) - 92;
        for (int x = 0; x <= 280; ++x) {
            float t = x / 280.0f, v = std::sin(t * 6.2832f * 2) * (0.6f + 0.4f * std::sin(t * 3.1416f));
            float px = 20.0f + x, py = top + wave_h / 2 - v * wave_h * 0.4f;
            if (x == 0) wave.startNewSubPath(px, py); else wave.lineTo(px, py);
        }
        g.setColour(juce::Colour(0xffc6f432));
        g.strokePath(wave, juce::PathStrokeType(2.0f));
        const float ky = float(h) - 40;
        const float values[3] {0.42f, 0.66f, 0.75f};
        for (int k = 0; k < 3; ++k) {
            const float cx = 58.0f + 102.0f * k;
            g.setColour(juce::Colour(0xff10242b));
            g.fillEllipse(cx - 16, ky - 16, 32, 32);
            juce::Path arc;
            arc.addCentredArc(cx, ky, 13, 13, 0, -2.356f, -2.356f + 4.712f * values[k], true);
            g.setColour(juce::Colour(0xffc6f432));
            g.strokePath(arc, juce::PathStrokeType(3.0f));
        }
    }
    auto picture = std::make_shared<ScreenPicture>();
    picture->entry = uint8_t(entry);
    picture->area = area;
    picture->serial = 1;
    picture->width = uint16_t(w);
    picture->height = uint16_t(h);
    picture->pixels.resize(size_t(w) * size_t(h));
    juce::Image::BitmapData bits(image, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) picture->pixels[size_t(y) * size_t(w) + size_t(x)] = bits.getPixelColour(x, y).getARGB() | 0xff000000u;
    return picture;
}
// A plug-in drawn for a smaller screen than the MPC's (a Schwung module's pages on Ableton Move: 128 x 64, one
// colour, plugin/screen_source.h screenSize()): a title bar, a page's eight knobs with their values, its footer.
ScreenPicturePtr module_screen(unsigned entry) {
    constexpr int w = 128, h = 64;
    juce::Image image(juce::Image::ARGB, w, h, true);
    {
        juce::Graphics g(image);
        g.fillAll(juce::Colours::black);
        g.setColour(juce::Colours::white);
        g.fillRect(0, 0, w, 9);
        for (int k = 0; k < 8; ++k) {
            const int x = 4 + (k % 4) * 31, y = 14 + (k / 4) * 22;
            g.drawRect(x, y, 26, 18);
            g.fillRect(x + 2, y + 13, 3 + (k * 37) % 21, 3);
        }
        g.drawHorizontalLine(h - 3, 0.0f, float(w));
    }
    auto picture = std::make_shared<ScreenPicture>();
    picture->entry = uint8_t(entry);
    picture->area = 0;
    picture->serial = 1;
    picture->width = uint16_t(w);
    picture->height = uint16_t(h);
    picture->pixels.resize(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) picture->pixels[size_t(y) * w + size_t(x)] = image.getPixelAt(x, y).getBrightness() > 0.5f ? 0xffffffffu : 0xff000000u;
    return picture;
}

void own_screen(Snapshot& s, unsigned entry, uint8_t area) { // the panel and picture of a plug-in drawing its own screen
    auto& panel = s.ui.plugin_panel;
    panel.has_screen = panel.screen = true;
    s.plugin_picture = preview_screen(entry, area);
}

// Stage's MIDI FX with a plug-in in the second slot, in hand.
void note_fx_plugin(Snapshot& s, PluginStatus status = PluginStatus::Ready, unsigned track = 2) {
    note_fx_scene(s, NoteFxKind::Strum, false, track);
    auto& slot = s.project.tracks[track].note_fx.slots[1];
    slot = new_note_fx(NoteFxKind::Plugin); slot.params[0] = 4;
    auto& ref = s.project.plugins[4];
    std::snprintf(ref.name, sizeof ref.name, "Arpeggio Lab");
    std::snprintf(ref.path, plugin_path_length, "/media/card/Plugins/Arpeggio Lab.clap");
    s.ui.note_fx_cursor[track] = 1;
    plugin_panel(s, 4, "Arpeggio Lab", "CLAP", false, status);
    if (status == PluginStatus::Failed) std::snprintf(s.ui.plugin_panel.error, sizeof s.ui.plugin_panel.error, "Not on the card");
}

// The plug-in picker for a MIDI FX slot: its own list, or every plug-in on the card.
void note_fx_listing(Snapshot& s, bool own) {
    note_fx_scene(s, NoteFxKind::Strum);
    s.ui.page = PageId::Plugins; s.ui.plugin_target = UiState::PluginTarget::NoteFx; s.ui.plugin_slot = 1;
    plugin_listing(s);
    auto& v = s.plugins;
    if (!own) {
        PluginFile tape; tape.name = "Tape Deck"; tape.format = PluginFormat::Vst2; tape.instrument = 0; tape.path = v.root + "/Tape Deck.so";
        v.files.insert(v.files.begin() + 5, tape); // an audio effect, which can be picked
        PluginFile cloud; cloud.name = "Cloud Arp"; cloud.format = PluginFormat::Vst2; cloud.stopped = true; cloud.path = v.root + "/Cloud Arp.so";
        v.files.insert(v.files.begin() + 4, cloud); // Melodee stopped as it opened it
        PluginFile lv2; lv2.name = "Chord Tool"; lv2.format = PluginFormat::Lv2; lv2.instrument = 0; lv2.path = v.root + "/Chord Tool.lv2";
        v.files.insert(v.files.begin() + 3, lv2);
        v.files.erase(v.files.begin(), v.files.begin() + 1);
        s.ui.plugins_cursor = 3;
        return;
    }
    PluginFile arp; arp.name = "Arpeggio Lab"; arp.format = PluginFormat::Clap; arp.note_fx = 1; arp.path = v.root + "/Arpeggio Lab.clap";
    PluginFile mine; mine.name = "Euclid"; mine.format = PluginFormat::Vst2; mine.note_fx = 0; mine.marked = true; mine.path = v.root + "/Euclid.so";
    PluginFile all; all.name = "ALL PLUG-INS"; all.folder = true; all.path = v.root;
    v.files = {arp, mine, all};
    v.note_fx = v.top = true; v.home = false;
    s.ui.plugins_cursor = 0;
}

void stage_plugin(Snapshot& s, StageKind kind, bool presets) {
    on_stage(s, 0, kind); s.playing = true;
    plugin_panel(s, 0, "Melodee Poly", "VST3", true, PluginStatus::Ready);
    if (!presets) { s.ui.plugin_panel.programs = 0; return; }
    static const char* const names[] {"Init Voice", "Funk Bass II", "Rubber Bass", "Sync Lead", "Brass Stab", "Soft Pad", "Glass Pluck",
                                      "Warm Keys", "Sub Bass", "String Machine", "Poly Sweep", "Unison Lead", "Noise Hat"};
    auto& v = s.presets;
    v.entry = 0;
    std::vector<PluginProgram> list;
    for (int i = 0; i < 13; ++i) list.push_back({i, names[i], {}});
    v.list = PluginProgramList(std::move(list));
    v.current = 2;
    s.ui.plugin_panel.programs = 13;
}

// PRESETS for Surge XT, a CLAP plug-in whose presets are files in folders (plugin/preset_rows.h): Factory Presets'
// folders as Surge XT ships them, with their counts, the first Leads by name, and Third Party Presets beside it.
void surge_presets(Snapshot& s) {
    s.ui.page = PageId::PluginPresets; s.ui.track = 0; s.ui.presets_back = PageId::Stage; s.ui.presets_entry = 0;
    auto& t = s.project.tracks[0];
    t.engine = EngineKind::Plugin; t.plugin = 0; t.set_name("SURGE XT");
    std::snprintf(s.project.plugins[0].path, plugin_path_length, "/media/card/Melodee/Plugins/Surge XT/Surge XT.clap");
    plugin_panel(s, 0, "Surge XT", "CLAP", true, PluginStatus::Ready);
    static const std::pair<const char*, int> folders[] {{"Basses", 59}, {"Brass", 11}, {"Chords", 8}, {"FX", 27}, {"Keys", 16},
        {"Leads", 131}, {"MPE", 9}, {"Pads", 65}, {"Percussion", 9}, {"Plucks", 111}, {"Polysynths", 104}, {"Sequences", 45},
        {"Splits", 5}, {"Templates", 16}, {"Tutorials", 14}, {"Vocoder", 3}, {"Winds", 8}};
    static const char* const leads[] {"Acidofil", "Agroculture", "Asymptote", "Bad Childhood", "Banjo Remains", "Banter", "Bee", "Bitten"};
    std::vector<PluginProgram> list;
    for (auto [folder, count] : folders)
        for (int n = 0; n < count; ++n) {
            bool lead = std::string(folder) == "Leads" && n < 8;
            list.push_back({int(list.size()), lead ? leads[n] : std::string(folder) + " " + std::to_string(n + 1),
                            std::string("Factory Presets/") + folder});
            if (lead && n == 4) s.presets.current = list.back().index; // Banjo Remains loaded
        }
    for (int n = 0; n < 2922; ++n) list.push_back({int(list.size()), "Patch " + std::to_string(n + 1), "Third Party Presets"});
    s.ui.plugin_panel.programs = uint16_t(list.size());
    s.presets.entry = 0;
    s.presets.list = PluginProgramList(std::move(list));
}

// The STEMS sheet (pages/stems_page.cpp) for the kit's pad in hand, its sample 13 s long.
void stems_scene(Snapshot& s) {
    on_stage(s, 3, 0, 0);
    s.ui.page = PageId::Stems;
    auto& sheet = s.ui.stems_sheet;
    sheet.track = 3;
    sheet.pad = uint8_t(s.project.tracks[3].last_pad % sampler_pads);
    sheet.sample = s.project.tracks[3].pads[sheet.pad].sample;
    sheet.frames = 13 * 44100;
}

struct Preview {
    const char* name;
    void (*set)(Shell&, Snapshot&);
};

// The browser at the card's Samples folder: STARRED and RECENT lead it (shell/sample_lists.h).
void preview_lists(Snapshot& s, unsigned starred, unsigned recent) {
    SampleFile star, last;
    star.path = starred_list; star.name = "STARRED"; star.folder = true; star.list = 1; star.where = std::to_string(starred);
    last.path = recent_list; last.name = "RECENT"; last.folder = true; last.list = 2; last.where = std::to_string(recent);
    s.files.push_back(star); s.files.push_back(last);
}

const Preview previews[] {
    {"stage", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.playing = true; }}, // track 1, a synth plug-in: B1 MIX
    // The place bar (shell/place_bar.h) on the kit's Pads, its pattern slot 8 made 4 bars long (no other preview
    // plays it): playing, at the top; recording, at the bottom; stopped, held where Shift + Play carries on.
    {"placebar", [](Shell& shell, Snapshot& s) {
         place_scene(shell, s); s.playing = true; s.position = 22 * sixteenth_ticks + 20;
     }},
    {"placebarbottom", [](Shell& shell, Snapshot& s) {
         place_scene(shell, s); s.playing = true; s.ui.recording = true; s.ui.settings.place_bottom = true; s.position = 53 * sixteenth_ticks;
     }},
    {"placebarstopped", [](Shell& shell, Snapshot& s) {
         place_scene(shell, s); s.ui.locate = 37 * sixteenth_ticks;
     }},
    // Stage, context aware: each track type's pages (pages/stage_page.cpp).
    // Sample held a moment (the SOUND hub, docs/HUBS_PLAN.md H-b): the track's pads over the page; on Steps the editor stays.
    {"sampleheldkit", [](Shell&, Snapshot& s) { // over the kit's Stage TRIM, A09 the pad in hand
         on_stage(s, 3, StageKind::Trim); s.sample = break_sample(); s.playing = true; pad_waves(s);
         s.ui.sample_held = true; s.ui.sample_down = s.now - 400;
     }},
    {"sampleheldkeys", [](Shell&, Snapshot& s) { // over a plug-in's MIX: its Keys
         on_stage(s, 0, StageKind::Mix); s.playing = true;
         s.ui.sample_held = true; s.ui.sample_down = s.now - 400;
     }},
    {"sampleheldsteps", [](Shell&, Snapshot& s) { // on Step Edit: the steps stay, the header names the held notes
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.ui.step_cursor = 6; s.playing = true; s.position = 9 * sixteenth_ticks;
         s.ui.sample_held = true; s.ui.sample_down = s.now - 400;
         s.held_keys.fill(-1); s.held_keys[0] = 48; s.held_keys[2] = 52; s.held_keys[4] = 55; s.ui.held_pads = 1u | 4u | 16u;
     }},
    {"stagepluginpresets", [](Shell&, Snapshot& s) { stage_plugin(s, StageKind::PluginSound, true); }}, // B1: Melodee Poly's presets
    {"stagepluginface", [](Shell&, Snapshot& s) { stage_plugin(s, StageKind::PluginSound, false); }}, // B1, a plug-in with none
    {"stagepluginedit", [](Shell&, Snapshot& s) { stage_plugin(s, StageKind::PluginEdit, true); }},   // B1 again: its parameters
    {"keylist", [](Shell&, Snapshot& s) { // B3 just pressed on a kit's Stage: its pages by name, FILTER open
         on_stage(s, 3, StageKind::Filter); s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Lpf4; pad.cutoff = 45; pad.resonance = 40;
         s.ui.key_list_key = 2; s.ui.key_list_at = s.now;
     }},
    {"menuhere", [](Shell&, Snapshot& s) { // the encoder held on Sequences: HERE, the page's jobs as cards
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.playing = true;
         s.ui.menu = menu_here_view; s.ui.menu_row = 0;
     }},
    {"menugo", [](Shell&, Snapshot& s) { // B3 GO: the sixteen places as the pads sit, the wheel on MIXER
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.playing = true;
         s.ui.menu = menu_go_view; s.ui.menu_tile = 8;
         s.machine.render_load = 0.31f; s.machine.track_load[2] = 0.08f; // CPU and the track's share (since the mixer)
     }},
    {"menuunsaved", [](Shell&, Snapshot& s) { // GO with changes not on the card: PROJECT's amber edge and dot (D6-B)
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.playing = true;
         s.ui.menu = menu_go_view; s.ui.menu_tile = 8; s.dirty = true;
         s.machine.render_load = 0.31f; s.machine.track_load[2] = 0.08f;
     }},
    {"menumixer", [](Shell&, Snapshot& s) { // HERE on the mixer: the track's jobs
         s.ui.page = PageId::Mixer; s.ui.track = 2; s.playing = true;
         s.ui.menu = menu_here_view; s.ui.menu_row = 0;
     }},
    {"menusong", [](Shell&, Snapshot& s) { // HERE on Song: COPY PART (issue 129)
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 24; s.ui.song_view = 16; s.ui.song_zoom = 2;
         s.ui.menu = menu_here_view; s.ui.menu_row = 0;
     }},
    {"padbankheld", [](Shell&, Snapshot& s) { on_stage(s, 0, StageKind::Arp); s.playing = true; s.ui.pad_bank = true; }}, // Pad Bank held: TRACKS / MOVE / COPY over the page
    {"stagearp", [](Shell&, Snapshot& s) { on_stage(s, 0, 1, 0); s.playing = true; s.project.tracks[0].arp_octaves = 2; }},
    {"stagearpheld", [](Shell&, Snapshot& s) { // keys held: the notes it plays from them, up and down
         on_stage(s, 0, 1, 0); s.playing = true; auto& t = s.project.tracks[0]; t.arp = true; t.arp_mode = 2;
         s.held_keys.fill(-1); s.held_keys[0] = 50; s.held_keys[4] = 53; s.held_keys[9] = 57;
     }},
    {"stagechord", [](Shell&, Snapshot& s) { on_stage(s, 0, 1, 1); s.playing = true; auto& t = s.project.tracks[0]; t.chord = true; t.chord_type = 1; s.ui.chord_pad = 1; }},
    {"stagefx", [](Shell&, Snapshot& s) { on_stage(s, 2, StageKind::Fx); s.playing = true; s.ui.fx_cursor[2] = 1; }},
    {"stagefxempty", [](Shell&, Snapshot& s) { on_stage(s, 0, StageKind::Fx); s.playing = true; }},
    {"stagenotefxempty", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::None); }}, // MIDI FX: the plus in hand
    {"stagenotefxstrum", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Strum); }},
    {"stagenotefxstrumpage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Strum, true); }},
    {"stagenotefxecho", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo); }},
    {"stagenotefxechopage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo, true); }},
    {"stagenotefxscale", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Scale); }},
    {"stagenotefxscalepage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Scale, true); }},
    {"stagenotefxconvert", [](Shell&, Snapshot& s) { // SCALE, from the project's C major
         note_fx_scene(s, NoteFxKind::Scale); s.project.scale = 0; s.project.tracks[2].note_fx.slots[0].params[0] = int16_t(ScaleMode::Convert);
     }},
    {"stagenotefxrandom", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Random); }},
    {"stagenotefxrandompage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Random, true); }},
    {"stagenotefxshift", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo); s.ui.shift = true; }}, // K1-K3's second values
    {"stagenotefxknobfx", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo); s.project.knob_fx.on = true; s.project.knob_fx.kind = uint8_t(EffectKind::Echo); }}, // Knob FX on: the effect keeps its knobs
    {"stagenotefxlevels", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo); s.ui.levels_held = true; s.ui.levels_down = s.now - levels_hold_ms; }}, // 16 Levels held: its cards over the effect
    {"stagenotefxlevelspage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo, true); s.ui.levels_held = true; s.ui.levels_down = s.now - levels_hold_ms; }},
    {"stagenotefxpicker", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::None); s.ui.picker_open = s.ui.picker_items = true; s.ui.picker_item = 1; }},
    {"stagenotefxsheet", [](Shell&, Snapshot& s) { // its cards; three effects, the one in the middle in hand
         note_fx_scene(s, NoteFxKind::Strum);
         auto& chain = s.project.tracks[2].note_fx;
         chain.slots[1] = new_note_fx(NoteFxKind::Echo); chain.slots[2] = new_note_fx(NoteFxKind::Scale);
         s.ui.note_fx_cursor[2] = 1; s.ui.sheet_open = true; s.ui.sheet_row = uint8_t(DeviceJob::Bypass) - 1; // no PRESETS on a built-in one
     }},
    {"stagenotefxfour", [](Shell&, Snapshot& s) { // a full chain, the second off
         note_fx_scene(s, NoteFxKind::Strum);
         auto& chain = s.project.tracks[2].note_fx;
         for (unsigned n = 1; n < note_fx_slots; ++n) chain.slots[n] = new_note_fx(note_fx_pick(n, false));
         chain.slots[1].bypass = true; s.ui.note_fx_cursor[2] = 1;
     }},
    {"stagenotefxpluginfrozen", [](Shell&, Snapshot& s) { frozen_scene(s); note_fx_plugin(s); own_screen(s, 4, 1); }},
    {"stagenotefxpluginshift", [](Shell&, Snapshot& s) { note_fx_plugin(s); s.ui.shift = true; }},
    {"stagenotefxpluginnamed", [](Shell&, Snapshot& s) { note_fx_plugin(s); std::snprintf(s.ui.plugin_panel.name, sizeof s.ui.plugin_panel.name, "Euclid"); own_screen(s, 4, 1); }}, // its name whole on the slot
    {"stagenotefxplugin", [](Shell&, Snapshot& s) { note_fx_plugin(s); own_screen(s, 4, 1); }}, // a plug-in in hand: its own screen under the slots
    {"stagenotefxpluginrows", [](Shell&, Snapshot& s) { note_fx_plugin(s); }}, // one without: its rows
    {"stagenotefxpluginoff", [](Shell&, Snapshot& s) { note_fx_plugin(s); s.ui.plugin_panel.screen = false; s.project.tracks[2].note_fx.slots[1].bypass = true; }},
    {"stagenotefxpluginmissing", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Failed); }},
    {"stagenotefxpluginloading", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Loading); }},
    {"stagenotefxpluginstopped", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Crashed); }},
    {"stagenotefxpluginpage", [](Shell&, Snapshot& s) { note_fx_plugin(s); own_screen(s, 4, 0); s.ui.note_fx_panel = true; }}, // its full page
    {"stagenotefxpluginpagerows", [](Shell&, Snapshot& s) { note_fx_plugin(s); s.ui.note_fx_panel = true; }},
    {"stagenotefxpluginpagemissing", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Failed); s.ui.note_fx_panel = true; }},
    {"stagenotefxpluginlevels", [](Shell&, Snapshot& s) { note_fx_plugin(s); own_screen(s, 4, 1); s.ui.levels_held = true; s.ui.levels_down = s.now - levels_hold_ms; }},
    {"stagenotefxpluginsheet", [](Shell&, Snapshot& s) { note_fx_plugin(s); own_screen(s, 4, 1); s.ui.plugin_panel.screen = false; s.ui.sheet_open = true; s.ui.sheet_row = 3; }},
    {"stagenotefxpickerplugins", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::None); s.ui.picker_open = s.ui.picker_items = true; s.ui.picker_item = note_fx_built_in(false); }},
    {"pluginsnotefx", [](Shell&, Snapshot& s) { note_fx_listing(s, true); }},     // the plug-ins that are MIDI FX, ALL PLUG-INS last
    {"pluginsnotefxnone", [](Shell&, Snapshot& s) { note_fx_listing(s, true); s.plugins.files.erase(s.plugins.files.begin(), s.plugins.files.end() - 1); s.ui.plugins_cursor = 0; }},
    {"pluginsnotefxlooking", [](Shell&, Snapshot& s) { note_fx_listing(s, true); s.plugins.files.clear(); s.plugins.looking = true; s.ui.plugins_cursor = s.ui.plugins_count = 0; }}, // asked for, not listed yet
    {"pluginsnotefxall", [](Shell&, Snapshot& s) { note_fx_listing(s, false); }}, // every plug-in, those that cannot be picked with why
    {"stagenotefxfrozen", [](Shell&, Snapshot& s) { frozen_scene(s); on_stage(s, 2, StageKind::NoteFx); s.project.tracks[2].note_fx.slots[0] = new_note_fx(NoteFxKind::Echo); }}, // its print where the strip is
    {"stagekitlayers", [](Shell&, Snapshot& s) { on_stage(s, 3, 0, 1); s.sample = break_sample(); s.playing = true; layered_pad(s, LayerPlay::Velocity); }},
    {"stagekitlayersshift", [](Shell&, Snapshot& s) { on_stage(s, 3, 0, 1); s.sample = break_sample(); layered_pad(s, LayerPlay::Random); s.ui.shift = true; }},
    {"stagekitlayershold", [](Shell&, Snapshot& s) { on_stage(s, 3, 0, 1); s.sample = break_sample(); layered_pad(s, LayerPlay::RandomHold); s.ui.shift = true; }}, // Note Repeat keeps one layer a hold
    {"stagekitmix", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::PadMix); s.sample = break_sample(); s.playing = true; s.project.tracks[3].pads[8].pan = 12; }},
    {"stagekitsends", [](Shell&, Snapshot& s) { // a kit's SENDS: the last pad's own, 30 % into bus A
         on_stage(s, 3, StageKind::Sends); s.sample = break_sample(); s.playing = true;
         s.project.tracks[3].pads[8].sends = {30, 0, 10, 0}; s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"stagekitsendsdry", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Sends); s.sample = break_sample(); s.playing = true; }}, // a dry pad
    {"stagekitsendsshift", [](Shell&, Snapshot& s) { // Shift held: the whole kit's (KIT SEND)
         on_stage(s, 3, StageKind::Sends); s.sample = break_sample(); s.playing = true;
         s.project.tracks[3].pads[8].sends = {30, 0, 0, 0}; s.project.tracks[3].mix.sends = {20, 0, 0, 0}; s.ui.shift = true;
     }},
    {"stagekitampenv", [](Shell&, Snapshot& s) {
         on_stage(s, 3, StageKind::AmpEnv); s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.attack = 20; pad.decay = 70; pad.velocity_sense = 60;
     }},
    {"stagekittune", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Tune); s.sample = break_sample(); s.playing = true; s.project.tracks[3].pads[8].pitch = -2; }},
    {"stagekitplay", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Play); s.sample = break_sample(); s.playing = true; s.project.tracks[3].pads[8].group = 2; }},
    {"stagekitcolour", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Colour); s.sample = break_sample(); s.playing = true; coloured_kit(s); }},
    {"stagekitfollow", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Follow); s.sample = break_sample(); s.playing = true; s.project.tracks[3].params[sampler::Follow] = 1; }},
    {"stagekitcloud", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Cloud); s.sample = break_sample(); s.playing = true; auto& t = s.project.tracks[3]; t.pads[t.last_pad % sampler_pads].cloud = true; }},
    {"stagekitcloudoff", [](Shell&, Snapshot& s) { on_stage(s, 3, StageKind::Cloud); s.sample = break_sample(); s.playing = true; }},
    {"stagecloudplaying", [](Shell&, Snapshot& s) { // CLOUD while A09 is held: its grains, the bars they cover lit, where they are
         on_stage(s, 3, StageKind::Cloud); s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3];
         auto& pad = t.pads[8]; pad.start = 0; pad.end = 0; pad.cloud = true; pad.cloud_position = 38; // the whole break
         uint32_t end = pad.end ? pad.end : s.sample.frames;
         cloud_heard(s, pad.start + (end - pad.start) * 0.38);
     }},
    {"stagecloudscan", [](Shell&, Snapshot& s) { // Scan moving: the cloud has travelled on from K1's line, the label with it
         on_stage(s, 3, StageKind::Cloud); s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3];
         auto& pad = t.pads[8]; pad.start = 0; pad.end = 0; pad.cloud = true; pad.cloud_position = 20; pad.cloud_scan = 75; // the whole break
         uint32_t end = pad.end ? pad.end : s.sample.frames;
         cloud_heard(s, pad.start + (end - pad.start) * 0.52);
     }},
    // MIDI FX on a kit: STRUM with a plug-in after it, ECHO without PITCH, RANDOM without OCTAVE and RANGE, no SCALE to pick.
    {"stagekitnotefx", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Ready, 3); s.ui.note_fx_cursor[3] = 0; }},
    {"stagekitnotefxplugin", [](Shell&, Snapshot& s) { note_fx_plugin(s, PluginStatus::Ready, 3); own_screen(s, 4, 1); }},
    {"stagekitnotefxecho", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo, false, 3); }},
    {"stagekitnotefxrandom", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Random, false, 3); }},
    {"stagekitnotefxrandompage", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Random, true, 3); }},
    {"stagekitnotefxshift", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::Echo, false, 3); s.ui.shift = true; }},
    {"stagekitnotefxpicker", [](Shell&, Snapshot& s) { note_fx_scene(s, NoteFxKind::None, false, 3); s.ui.picker_open = s.ui.picker_items = true; s.ui.picker_item = 2; }},
    {"stagekitfilter", [](Shell&, Snapshot& s) { // FILTER (F4-B): the pad's curve lit, the kit's dashed behind it
         on_stage(s, 3, StageKind::Filter); s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Lpf4; pad.cutoff = 45; pad.resonance = 40;
         s.project.tracks[3].params[sampler::Filter] = 70;
     }},
    {"stagekitfiltshift", [](Shell&, Snapshot& s) { // Shift held on FILTER: the kit's filter on K1-K3, its curve lit
         on_stage(s, 3, StageKind::Filter); s.sample = break_sample(); s.playing = true; s.ui.shift = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Lpf4; pad.cutoff = 45; pad.resonance = 40;
         s.project.tracks[3].params[sampler::Filter] = 70;
     }},
    {"stagekitfx", [](Shell&, Snapshot& s) { // B3 FX on a kit (F4-B): the last pad's own chain, the PadFx page's
         on_stage(s, 3, StageKind::Fx); s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3];
         t.last_pad = 8;
         auto& chain = t.pad_fx.at[8];
         const EffectKind kinds[] {EffectKind::Transient, EffectKind::Drive};
         for (unsigned k = 0; k < 2; ++k) {
             chain.slots[k].kind = uint8_t(kinds[k]);
             const auto& info = effect_info(kinds[k]);
             for (unsigned q = 0; q < effect_params; ++q) chain.slots[k].params[q] = info.params[q].label ? info.params[q].initial : 0;
         }
         chain.slots[0].params[1] = -20;
     }},
    {"stagekitfiltenv", [](Shell&, Snapshot& s) {
         on_stage(s, 3, StageKind::FiltEnv); s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Classic; pad.filter_attack = 30; pad.filter_decay = 70; pad.filter_amount = 60;
     }},
    {"stagekitempty", [](Shell&, Snapshot& s) { on_stage(s, 3, 0, 0); s.project.tracks[3].last_pad = 20; s.playing = true; }}, // B05: no sample
    {"stagemidi", [](Shell&, Snapshot& s) { stage_midi(s, 0, 0); s.ui.track_out_at[11] = s.now; sent_notes(s, 11); }},
    {"stagemidiprogram", [](Shell&, Snapshot& s) { stage_midi(s, 0, 1); s.ui.turning = 2; s.ui.turned_at = s.now; }},
    {"stagemidicc", [](Shell&, Snapshot& s) { stage_midi(s, 0, 2); }},
    {"stagemidiccshift", [](Shell&, Snapshot& s) { stage_midi(s, 0, 2); s.ui.shift = true; }},
    {"stagemidiarp", [](Shell&, Snapshot& s) { stage_midi(s, 1, 0); }},
    // An empty track (shell/new_track.h): the types in the MPC's order, then a type's sources.
    {"stageemptytypes", [](Shell&, Snapshot& s) { on_stage(s, 12, 0, 0); s.ui.new_pick = uint8_t(NewType::Drum); }},
    {"stageemptyaudio", [](Shell&, Snapshot& s) { on_stage(s, 12, 0, 0); s.ui.new_pick = uint8_t(NewType::Audio); }}, // freeze plan F3
    {"stageemptysynth", [](Shell&, Snapshot& s) { on_stage(s, 12, 0, 0); s.ui.new_pick = uint8_t(NewType::Plugin); }},
    {"stageemptykeygroup", [](Shell&, Snapshot& s) { on_stage(s, 12, 0, 0); s.ui.new_pick = uint8_t(NewType::Keygroup); }}, // Push: Samples
    {"stageemptykit", [](Shell&, Snapshot& s) { // Drum opened: where its samples come from; B1 BACK to the types
         on_stage(s, 12, 0, 0); s.ui.new_sources = true; s.ui.new_type = uint8_t(NewType::Drum); s.ui.new_pick = 0; s.ui.new_for = 12;
     }},
    {"stageemptymidi", [](Shell&, Snapshot& s) { // MIDI opened: the port
         on_stage(s, 12, 0, 0); s.ui.new_sources = true; s.ui.new_type = uint8_t(NewType::Midi); s.ui.new_pick = 1;
     }},
    {"stageemptyslide", [](Shell&, Snapshot& s) { // the wheel just moved: Keygroup on its way to the middle
         on_stage(s, 12, 0, 0); s.ui.new_pick = uint8_t(NewType::Keygroup); s.ui.new_pick_from = 0; s.now = 1000; s.ui.new_pick_at = 960;
     }},
    // The mixer (docs/MIXER_PLAN.md): track 3 in the card, its neighbours' meters; SENDS, EQ (MID in hand), COMP (what
    // it took off of late), Basic (send A alone).
    {"mixer", [](Shell&, Snapshot& s) { // as it opens: every track a strip, track 4 muted, track 6 soloed
        mixer_scene(s, 0); s.ui.mixer_card = false; s.project.tracks[3].mix.mute = true; s.project.tracks[5].mix.solo = true;
    }},
    {"mixercard", [](Shell&, Snapshot& s) { mixer_scene(s, 0); }},                        // Plus held: track 3's card
    {"mixerslide", [](Shell&, Snapshot& s) { // on the way from the strips to the card, 100 ms in: the card fading in
        mixer_scene(s, 0); s.ui.mixer_card_from = 0; s.ui.mixer_card_at = s.now - 100;
    }},
    {"mixereq", [](Shell&, Snapshot& s) { mixer_scene(s, 1); s.ui.mixer_eq_group = 1; }},
    {"mixercomp", [](Shell&, Snapshot& s) { mixer_scene(s, 2); }},
    {"mixerbasic", [](Shell&, Snapshot& s) { mixer_scene(s, 0); s.ui.settings.full_features = false; }},
    {"mixersub", [](Shell&, Snapshot& s) { mixer_other_scene(s, strip_sub(1), 0); }},
    {"mixerbus", [](Shell&, Snapshot& s) { mixer_other_scene(s, bus_chain(1), 0); }},
    {"mixermaster", [](Shell&, Snapshot& s) { mixer_other_scene(s, master_chain, 2); }},
    {"mixerinput", [](Shell&, Snapshot& s) { mixer_other_scene(s, strip_input, 0); }}, // B1 INPUT
    {"mixerrouted", [](Shell&, Snapshot& s) { mixer_scene(s, 0); s.project.tracks[2].mix.out = out_sub(1); }},
    {"mixerfx", [](Shell&, Snapshot& s) { // B1 again: FX, the bass's chain in the card, Chorus lit
        mixer_scene(s, 0); s.ui.mixer_b1 = 1;
        auto& fx = s.project.tracks[2].fx;
        const EffectKind kinds[] {EffectKind::Drive, EffectKind::Chorus, EffectKind::Echo};
        for (unsigned k = 0; k < 3; ++k) {
            fx.slots[k].kind = uint8_t(kinds[k]);
            for (unsigned q = 0; q < effect_params; ++q) fx.slots[k].params[q] = effect_info(kinds[k]).params[q].initial;
        }
        fx.slots[2].bypass = true;
        s.ui.fx_cursor[UiState::cursor_of(2)] = 1;
    }},
    {"mixerinputfx", [](Shell&, Snapshot& s) { input_chain_scene(s); s.ui.mixer_b1 = 1; }}, // B1 again on the input: its chain
    {"fxinput", [](Shell&, Snapshot& s) { input_chain_scene(s); s.ui.page = PageId::Rack; s.ui.fx_sub = UiState::fx_sub_input; }}, // Shift + Knob FX there
    {"fxinputrecord", [](Shell&, Snapshot& s) { // Record's B2 FX: B1 back to it
         input_chain_scene(s); s.ui.page = PageId::Rack; s.ui.fx_sub = UiState::fx_sub_input; s.ui.fx_from_record = true;
         s.ui.settings.input.monitor = Monitor::On; s.monitoring = true;
     }},
    {"fxinputshift", [](Shell&, Snapshot& s) { input_chain_scene(s); s.ui.page = PageId::Rack; s.ui.fx_sub = UiState::fx_sub_input; s.ui.shift = true; }},
    {"recordfx", [](Shell&, Snapshot& s) { // Record with effects on the input: B2 FX lit
         input_chain_scene(s); s.ui.page = PageId::Record; s.ui.track = 3; s.ui.settings.input.source = InputSource::Rear; s.ui.settings.input.monitor = Monitor::On;
     }},
    {"recordshift", [](Shell&, Snapshot& s) { s.ui.page = PageId::Record; s.ui.track = 3; s.ui.shift = true; }},
    {"mixerfxbus", [](Shell&, Snapshot& s) { mixer_other_scene(s, bus_chain(0), 0); }}, // a bus: B1 is FX alone
    {"mixerrow", [](Shell&, Snapshot& s) { mixer_scene(s, 0); s.ui.mixer_row = 1; }},   // + on SENDS: its second row
    {"mixerstrips2", [](Shell&, Snapshot& s) { mixer_other_scene(s, strip_sub(1), 0); s.ui.mixer_card = false; }}, // the second row's strips
    {"fxsub", [](Shell&, Snapshot& s) { // Shift + Knob FX on submix 2: its chain
        mixer_other_scene(s, strip_sub(1), 0);
        s.ui.page = PageId::Rack; s.ui.fx_sub = 1;
        auto& fx = s.project.subs[1].fx;
        fx.slots[0].kind = uint8_t(EffectKind::Compressor); fx.slots[1].kind = uint8_t(EffectKind::Reverb);
        for (unsigned q = 0; q < effect_params; ++q) { fx.slots[0].params[q] = effect_info(EffectKind::Compressor).params[q].initial; fx.slots[1].params[q] = effect_info(EffectKind::Reverb).params[q].initial; }
    }},
    // The Looper (docs/LOOPER.md): four loops in every state, the loop tracks' MIX, the loop's sheet, off, a loop's chain.
    {"looper", [](Shell&, Snapshot& s) { looper_scene(s); s.ui.turning = 1; s.ui.turned_at = s.now; }},
    {"loopermix", [](Shell&, Snapshot& s) { looper_scene(s); s.ui.looper_view = 1; s.ui.loop = 2; }},
    // B3 MORE, the loop's sheet: L3 stopped with the kit in hand (PLAY on the bar, COMMIT to B01, K1 its source);
    // Shift held (CLEAR, + NOTE, PLAY at once); L1 overdubbing with a synth in hand (STOP, COMMIT dim); L3's play
    // queued (CANCEL); an empty loop (only its cards).
    {"loopersheet", [](Shell&, Snapshot& s) { looper_sheet(s, 2); }},
    {"loopersheetshift", [](Shell&, Snapshot& s) { looper_sheet(s, 2); s.ui.shift = true; }},
    {"loopersheetaudio", [](Shell&, Snapshot& s) { // D13-A: the audio track 13 in hand, the project saved: COMMIT into A1
         looper_sheet(s, 2); audio_scene(s, false); s.ui.page = PageId::Looper; s.project_path = "/media/card/Melodee/Projects/Demo.mldp";
     }},
    {"loopersheetaudioshift", [](Shell&, Snapshot& s) { // + NOTE dim: an audio track has no notes
         looper_sheet(s, 2); audio_scene(s, false); s.ui.page = PageId::Looper; s.project_path = "/media/card/Melodee/Projects/Demo.mldp";
         s.ui.shift = true;
     }},
    {"loopersheetunsaved", [](Shell&, Snapshot& s) { looper_sheet(s, 2); audio_scene(s, false); s.ui.page = PageId::Looper; }}, // SAVE FIRST
    {"loopersheetdub", [](Shell&, Snapshot& s) { looper_sheet(s, 0); s.ui.track = 0; }},
    {"loopersheetqueued", [](Shell&, Snapshot& s) { looper_sheet(s, 2); s.loops[2].view.pending = Looper::Pending::Play; }},
    {"loopersheetempty", [](Shell&, Snapshot& s) {
         looper_sheet(s, 1);
         s.loops[1].view = Looper::View {}; s.loops[1].view.ready = true;
     }},
    {"loopershift", [](Shell&, Snapshot& s) { looper_scene(s); s.ui.shift = true; }},
    {"looperoff", [](Shell&, Snapshot& s) { s.ui.page = PageId::Looper; }},
    {"looperempty", [](Shell&, Snapshot& s) { // just turned on: one loop playing, three empty
         looper_scene(s);
         for (unsigned n = 1; n < loop_tracks; ++n) { s.loops[n].view = Looper::View {}; s.loops[n].view.ready = true; }
     }},
    {"looperfx", [](Shell&, Snapshot& s) {
         looper_scene(s); s.ui.page = PageId::Rack; s.ui.fx_loop = 1;
         s.project.loop_fx[1].slots[0].kind = uint8_t(EffectKind::Echo);
     }},
    {"keys", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Keys; s.ui.held_pads = 1u << 4 | 1u << 9; s.playing = true;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    // Prog pads (model/progression.h): bank A of a 20-chord progression, a pad held, bank B, the wheel just turned,
    // K1 KEY moved, and storing (notes held on Chromatic with STORE on B2; then the pad to take them).
    {"keysprog", [](Shell&, Snapshot& s) { prog_scene(s); }},
    {"keysprogheld", [](Shell&, Snapshot& s) { prog_scene(s); s.ui.held_pads = 1u << 4; }},
    {"keysprogbank", [](Shell&, Snapshot& s) { prog_scene(s); s.project.tracks[0].bank = 1; }},
    {"keysprogpick", [](Shell&, Snapshot& s) {
         prog_scene(s); s.ui.prog_shown_at = s.now ? s.now : 1;
         std::snprintf(s.ui.prog_prev, sizeof(s.ui.prog_prev), "Major 7ths"); std::snprintf(s.ui.prog_next, sizeof(s.ui.prog_next), "Sus Chords");
     }},
    {"keysprogkey", [](Shell&, Snapshot& s) { prog_scene(s); s.project.tracks[0].prog_shift = 3; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"keysprogstore", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Keys; s.playing = true;
         auto& t = s.project.tracks[0]; t.layout = PadLayout::Chromatic; t.octave = 2;
         s.ui.held_pads = 1u << 0 | 1u << 3 | 1u << 7 | 1u << 10;
     }},
    {"keysprogstorepad", [](Shell&, Snapshot& s) {
         prog_scene(s);
         for (unsigned n = 16; n < prog_chords; ++n) s.project.tracks[0].prog.chords[n] = ProgChord {};
         for (unsigned n = 12; n < 16; ++n) s.project.tracks[0].prog.chords[n] = ProgChord {};
         s.ui.prog_storing = true; s.ui.prog_store_count = 4;
         const uint8_t am7[] {45, 48, 52, 55};
         for (unsigned n = 0; n < 4; ++n) s.ui.prog_store_keys[n] = am7[n];
     }},
    {"keysdrums", [](Shell&, Snapshot& s) { // Keys on Drums pads: a drum plug-in's eleven voices (9W9's), Low Tom last, Snare held
         s.ui.page = PageId::Keys; s.playing = true;
         auto& t = s.project.tracks[0];
         use_drum_pads(t); t.last_note = 38;
         const char* voices[] {"Bass Drum", "Snare", "Low Tom", "Med Tom", "Hi Tom", "Rim Shot", "Hand Clap", "Closed Hat", "Open Hat", "Crash", "Ride"};
         s.ui.drum_voices.entry = t.plugin;
         for (unsigned k = 0; k < 11; ++k) std::snprintf(s.ui.drum_voices.names[k].data(), s.ui.drum_voices.names[k].size(), "%s", voices[k]);
         s.ui.held_pads = 1u << 1;
     }},
    {"transpose", [](Shell&, Snapshot& s) { // Keys, Shift + K3 turning: Transpose on the Shift card
         s.ui.page = PageId::Keys; s.ui.shift = true; s.ui.shift_used = true; s.project.tracks[0].transpose = -3; s.playing = true;
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"sounds", [](Shell&, Snapshot& s) { // under STARRED and RECENT (shell/sound_list.h), the first sound, starred
         s.ui.page = PageId::Sounds; s.ui.track = 2; s.ui.sounds_cursor = 2; s.playing = true;
         auto engine = unsigned(s.project.tracks[2].engine);
         s.ui.settings.toggle_favourite(engine, 0); s.ui.settings.toggle_favourite(engine, 1); s.ui.settings.toggle_favourite(engine, 4);
         s.ui.recent[0] = 0; s.ui.recent_count = 1;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"soundsstarred", [](Shell&, Snapshot& s) { // STARRED opened with Push: the starred sounds, B1 BACK
         s.ui.page = PageId::Sounds; s.ui.track = 2; s.ui.sounds_filter = 1; s.playing = true;
         s.ui.settings.toggle_favourite(unsigned(s.project.tracks[2].engine), 0);
     }},
    {"stepeditsteps", [](Shell&, Snapshot& s) { // Step Edit's pads on the steps (Shift + B1 PADS), step 7 held: its locks
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.ui.step_cursor = 6; s.ui.held_step = 6; s.playing = true; s.position = 9 * sixteenth_ticks;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"motion", [](Shell&, Snapshot& s) { // the kit's FILTER and RESO over its pattern 2
         s.ui.page = PageId::Motion; s.ui.track = 3; s.project.tracks[3].pattern = 1; s.playing = true;
         s.position = 40 * sixteenth_ticks; s.ui.recording = true; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"patterns", [](Shell&, Snapshot& s) { patterns_scene(s); }},
    {"rolltrigclips", [](Shell&, Snapshot& s) { patterns_scene(s); s.ui.trig_cards = true; }}, // the TRIG cards left on in Roll: B2 says TRIG
    {"patternssteps", [](Shell&, Snapshot& s) { // SHIFT held: K1 STEPS in sixteenths, K2 P2's own time signature (7/8) under BPM per pattern
         patterns_scene(s);
         s.ui.shift = true; s.ui.patterns_cards = 0; // the pattern's own cards, not FOLLOW's
         s.project.seq_tempo = true; s.project.pattern_signature[1] = 13; // index + 1: 7/8
     }},
    {"plugins", [](Shell&, Snapshot& s) { // the picker for track 3's instrument: folders, plug-ins, one for Windows only
         s.ui.page = PageId::Plugins; s.ui.track = 2; s.ui.plugin_target = UiState::PluginTarget::Instrument;
         plugin_listing(s); s.ui.plugins_cursor = 3;
     }},
    {"pluginsbundle", [](Shell&, Snapshot& s) { // a bundle opened for track 1's third slot: a row a plug-in
         s.ui.page = PageId::Plugins; s.ui.plugin_target = UiState::PluginTarget::Effect; s.ui.plugin_chain = 0; s.ui.plugin_slot = 2;
         auto& v = s.plugins;
         v.root = "/media/card/Melodee/Plugins"; v.folder = v.root + "/Effects/Effect Pack.vst3"; v.top = false; v.home = false;
         const char* names[] {"Compressor Mono", "Compressor Stereo", "Delay Stereo", "Equalizer x16 Stereo",
                              "Gate Stereo", "Limiter Stereo", "Reverb Stereo", "Trigger Stereo"};
         int32_t id = 1;
         for (const char* n : names) {
             PluginFile f; f.name = n; f.path = v.folder; f.format = PluginFormat::Vst3; f.instrument = 0; f.plugins = 214; f.id = id++;
             v.files.push_back(f);
         }
         s.ui.plugins_cursor = 2;
     }},
    {"pluginsfx", [](Shell&, Snapshot& s) { // the picker for the master's second slot
         s.ui.page = PageId::Plugins; s.ui.plugin_target = UiState::PluginTarget::Effect; s.ui.plugin_chain = uint8_t(master_chain); s.ui.plugin_slot = 1;
         plugin_listing(s); s.ui.plugins_cursor = 5;
     }},
    {"pluginsschwung", [](Shell&, Snapshot& s) { schwung_listing(s, true); }},         // the Schwung folder: its kinds, then Get more
    {"pluginsschwungempty", [](Shell&, Snapshot& s) { schwung_listing(s, false); }},   // no module yet: Get more alone
    {"pluginsschwungnocard", [](Shell&, Snapshot& s) { schwung_listing(s, false, false); }}, // no card: Get more says it needs one
    {"getmore", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Instrument, "Web Radio"); }}, // the synths: one downloading, one queued
    {"getmoreinstall", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts"); }}, // B3 INSTALL
    {"getmoreload", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Instrument, "Poly Pad"); }}, // installed: B2 REMOVE, B3 LOAD
    {"getmoreupdate", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Instrument, "FM Keys"); }}, // B3 UPDATE
    {"getmorefx", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Effect, "Hall Reverb"); }}, // the audio effects, one that can't run here
    {"getmoremidifx", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::NoteFx, "Chord Maker"); }}, // the MIDI effects
    {"getmoremodule", [](Shell&, Snapshot& s) { // Push: one module, what it needs of one's own and where it goes
         get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts"); s.ui.modules_open = true;
     }},
    {"getmoremodulescrolled", [](Shell&, Snapshot& s) { // its words turned down to their end
         get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts"); s.ui.modules_open = true; s.ui.modules_scroll = 40;
     }},
    {"getmoremoduledownloading", [](Shell&, Snapshot& s) { // one coming in: the step, the bytes, Python and its size
         get_more_scene(s, UiState::PluginTarget::Instrument, "Web Radio"); s.ui.modules_open = true;
     }},
    {"getmoremoveonly", [](Shell&, Snapshot& s) { // runs only on the Move: why, no install key
         get_more_scene(s, UiState::PluginTarget::Instrument, "Auto Sampler"); s.ui.modules_open = true;
     }},
    {"getmorenotworking", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Effect, "Glitch"); s.ui.modules_open = true; }},
    {"getmoreneeded", [](Shell&, Snapshot& s) { // needed by another installed one: REMOVE refused, as the page says
         get_more_scene(s, UiState::PluginTarget::Effect, "Tape Echo"); s.ui.modules_open = true;
     }},
    {"getmoreremove", [](Shell&, Snapshot& s) { // REMOVE asks first
         get_more_scene(s, UiState::PluginTarget::Instrument, "Poly Pad");
         s.ui.ask = UiState::Ask::RemoveModule; std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "Poly Pad");
     }},
    {"getmorefailed", [](Shell&, Snapshot& s) { get_more_scene(s, UiState::PluginTarget::Instrument, "Web Radio", modules_card_pulled()); }},
    {"getmorefailedmodule", [](Shell&, Snapshot& s) {
         get_more_scene(s, UiState::PluginTarget::Instrument, "Web Radio", modules_card_pulled()); s.ui.modules_open = true;
     }},
    {"getmoresaved", [](Shell&, Snapshot& s) { // offline: the catalog kept, browsed, saying so
         auto st = modules_demo();
         st->working = false; st->queue.clear(); st->live = false; st->catalog_age = 3 * 86400; st->network = "offline";
         get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts", st);
     }},
    {"getmoreoffline", [](Shell&, Snapshot& s) { // INSTALL offline: how the MPC goes online
         auto st = modules_demo();
         st->working = false; st->queue.clear(); st->live = false; st->catalog_age = 3 * 86400; st->network = "offline";
         get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts", st); s.ui.modules_offline = true;
     }},
    {"getmoreofflinetried", [](Shell&, Snapshot& s) { // TRY AGAIN found no answer again
         auto st = modules_demo();
         st->working = false; st->queue.clear(); st->live = false; st->catalog_age = 3 * 86400; st->network = "offline";
         get_more_scene(s, UiState::PluginTarget::Instrument, "Sound Fonts", st); s.ui.modules_offline = true; s.ui.modules_trying = 2;
     }},
    {"getmorenocatalog", [](Shell&, Snapshot& s) { // offline with no catalog ever: the same words, TRY AGAIN
         auto st = std::make_shared<schwung::ManagerState>();
         st->card = "/media/card/Melodee/Schwung"; st->network = "offline";
         st->catalog_error = "The catalog could not be fetched: no network";
         get_more_scene(s, UiState::PluginTarget::Instrument, "", st);
     }},
    {"getmorechecking", [](Shell&, Snapshot& s) { // its first catalog on its way
         auto st = std::make_shared<schwung::ManagerState>();
         st->card = "/media/card/Melodee/Schwung"; st->working = true; st->job = {"refresh", "", "catalog", 0, 0};
         get_more_scene(s, UiState::PluginTarget::Instrument, "", st);
     }},
    {"pluginsmore", [](Shell&, Snapshot& s) { // the main Plugins list's end: Get more, for Ellic Studio's list
         s.ui.page = PageId::Plugins; s.ui.track = 2; s.ui.plugin_target = UiState::PluginTarget::Instrument;
         plugin_listing(s);
         PluginFile f; f.path = s.plugins.root; f.name = "Get more"; f.folder = f.more = f.store = true;
         s.plugins.files.push_back(f);
         s.ui.plugins_count = uint16_t(s.plugins.files.size()); s.ui.plugins_cursor = uint16_t(s.plugins.files.size() - 1);
     }},
    {"getplugins", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Poly"); }}, // the instruments: B2 REMOVE, B3 LOAD
    {"getpluginsdownloading", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee PD"); }},
    {"getpluginsfx", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Effect, "GreasyCratez"); }}, // the effects, GreasyCratez's folder in hand: B3 OPEN
    {"getpluginsgroup", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Effect, "Bathhouse", 1); }}, // in it; a panel missing: B3 LOAD
    {"getpluginsopened", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Effect, "Neural Amp Modeler"); s.ui.modules_open = true; }},
    {"getpluginsopenedpanel", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Effect, "Bathhouse", 1); s.ui.modules_open = true; }}, // B3 INSTALL AGAIN
    {"getpluginsopenedupdate", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Modules"); s.ui.modules_open = true; }}, // the version there not known
    {"getpluginsopeneddownloading", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee PD"); s.ui.modules_open = true; }},
    {"getpluginsremove", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Poly"); remove_asked(s, "Melodee Poly", RemoveAsks::Plugin); }},
    {"getpluginsremovefiles", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Poly"); remove_asked(s, "Melodee Poly", RemoveAsks::PluginAndFiles); }},
    {"getpluginssaved", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Chip", 0, plugins_offline()); }},
    {"getpluginsoffline", [](Shell&, Snapshot& s) { plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Chip", 0, plugins_offline()); s.ui.modules_offline = true; }},
    {"getpluginsnolist", [](Shell&, Snapshot& s) { // none ever fetched, and no network's fault
         auto st = std::make_shared<schwung::ManagerState>();
         st->plugin_list = true; st->card = "/media/card"; st->network = "online"; st->catalog_error = "The list could not be checked";
         plugin_list_scene(s, UiState::PluginTarget::Instrument, "", 0, st);
     }},
    {"getpluginsnocard", [](Shell&, Snapshot& s) { // the card pulled while the page is open
         auto st = plugins_demo();
         st->working = false; st->queue.clear(); st->card.clear();
         for (auto& m : st->modules) { m.installed = m.update = false; m.installed_version.clear(); m.folder.clear(); m.again.clear(); }
         plugin_list_scene(s, UiState::PluginTarget::Instrument, "Melodee Chip", 0, st);
     }},
    {"pluginedit", [](Shell&, Snapshot& s) { // Stage's EDIT on a PLUGIN track: row 2 of 8 on K1-K3, K2 turning
         plugin_track(s, PluginStatus::Ready); s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"plugineditfilter", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Ready, 1); }}, // a page with a filter: its curve
    {"plugineditenv", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Ready, 2); }},    // a page with an envelope
    {"plugineditvalue", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Ready, 3); }},  // a page file's large values
    {"pluginskin", [](Shell&, Snapshot& s) { // the example skin's FILTER page (sdk/sample-plugin-sdk/examples/page-skin), K1 turning
         plugin_track(s, PluginStatus::Ready, 1); skin_panel(s); s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"pluginskinenv", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Ready, 2); skin_panel(s); }}, // its AMP ENV page
    {"plugineditq", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Ready, 4); }},      // a page file's EQ
    {"pluginopening", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Loading); }},
    {"pluginfailed", [](Shell&, Snapshot& s) { plugin_track(s, PluginStatus::Failed); }},
    {"rackplugin", [](Shell&, Snapshot& s) { // a plug-in effect on track 1's chain, after an echo
         s.ui.page = PageId::Rack; s.ui.track = 0;
         s.project.tracks[0].fx.slots[0] = {uint8_t(EffectKind::Echo), false, {60, 40, 30, 60, 0, 0}};
         s.project.tracks[0].fx.slots[1] = {plugin_effect_kind, false, {4, 0, 0, 0, 0, 0}};
         std::snprintf(s.project.plugins[4].path, plugin_path_length, "/media/card/Melodee/Plugins/Plate Reverb.vst3");
         s.ui.fx_cursor[0] = 1;
         plugin_panel(s, 4, "Plate Reverb", "VST3", false, PluginStatus::Ready);
     }},
    {"stagepluginpanel", [](Shell&, Snapshot& s) { // B1 again on a plug-in that draws its own screen: PANEL, its page
         stage_plugin(s, StageKind::PluginSound, true); own_screen(s, 0, 0); stage_go(s.ui, EngineKind::Plugin, StageKind::PluginScreen);
     }},
    {"stagemodulepanel", [](Shell&, Snapshot& s) { // PANEL of a plug-in drawn for a smaller screen (a Schwung module's): twice as large
         stage_plugin(s, StageKind::PluginSound, true); own_screen(s, 0, 0); s.plugin_picture = module_screen(0);
         stage_go(s.ui, EngineKind::Plugin, StageKind::PluginScreen);
     }},
    {"rackpluginscreen", [](Shell&, Snapshot& s) { // an effect that draws its own strip under the slots
         s.ui.page = PageId::Rack; s.ui.track = 0;
         s.project.tracks[0].fx.slots[0] = {uint8_t(EffectKind::Echo), false, {60, 40, 30, 60, 0, 0}};
         s.project.tracks[0].fx.slots[1] = {plugin_effect_kind, false, {4, 0, 0, 0, 0, 0}};
         std::snprintf(s.project.plugins[4].path, plugin_path_length, "/media/card/Melodee/Plugins/Screen Example.clap");
         s.ui.fx_cursor[0] = 1;
         plugin_panel(s, 4, "Screen Example", "CLAP", false, PluginStatus::Ready);
         own_screen(s, 4, 1);
     }},
    {"rackpluginpanel", [](Shell&, Snapshot& s) { // Push on it: its full page under the hub's keys
         s.ui.page = PageId::Rack; s.ui.track = 0;
         s.project.tracks[0].fx.slots[0] = {uint8_t(EffectKind::Echo), false, {60, 40, 30, 60, 0, 0}};
         s.project.tracks[0].fx.slots[1] = {plugin_effect_kind, false, {4, 0, 0, 0, 0, 0}};
         std::snprintf(s.project.plugins[4].path, plugin_path_length, "/media/card/Melodee/Plugins/Screen Example.clap");
         s.ui.fx_cursor[0] = 1;
         plugin_panel(s, 4, "Screen Example", "CLAP", false, PluginStatus::Ready);
         own_screen(s, 4, 0); s.ui.fx_panel = true;
     }},
    {"rackpluginsheet", [](Shell&, Snapshot& s) { // Push on that plug-in: its sheet, with Presets
         s.ui.page = PageId::Rack; s.ui.track = 0;
         s.project.tracks[0].fx.slots[0] = {uint8_t(EffectKind::Echo), false, {60, 40, 30, 60, 0, 0}};
         s.project.tracks[0].fx.slots[1] = {plugin_effect_kind, false, {4, 0, 0, 0, 0, 0}};
         std::snprintf(s.project.plugins[4].path, plugin_path_length, "/media/card/Melodee/Plugins/Amp Sim.vst3");
         s.ui.fx_cursor[0] = 1;
         plugin_panel(s, 4, "Amp Sim", "VST3", false, PluginStatus::Ready);
         s.ui.plugin_panel.programs = 8;
         s.ui.sheet_open = true; s.ui.sheet_row = 1;
     }},
    {"pluginpresets", [](Shell&, Snapshot& s) { // PRESETS for an amp sim on track 1's chain: the eight factory ones, one loaded
         s.ui.page = PageId::PluginPresets; s.ui.track = 0; s.ui.presets_back = PageId::Rack; s.ui.presets_entry = 4;
         std::snprintf(s.project.plugins[4].path, plugin_path_length, "/media/card/Melodee/Plugins/Amp Sim.vst3");
         plugin_panel(s, 4, "Amp Sim", "VST3", false, PluginStatus::Ready);
         auto& v = s.presets;
         v.entry = 4;
         const char* names[] {"Bass Drive", "Clean", "Clean Chorus", "Crunch",
                              "Crunch Verb", "Fuzz", "High Gain", "Lead"};
         std::vector<PluginProgram> list;
         for (int i = 0; i < 8; ++i) list.push_back({i, names[i], {}});
         v.list = PluginProgramList(std::move(list));
         v.current = 3; s.ui.presets_cursor = 4;
     }},
    {"pluginpresetfolders", [](Shell&, Snapshot& s) { // PRESETS for Surge XT (CLAP): its two locations as folders
         surge_presets(s);
     }},
    {"pluginpresetfolder", [](Shell&, Snapshot& s) { // inside Factory Presets/Leads, Banjo Remains loaded
         surge_presets(s);
         std::snprintf(s.ui.presets_folder.data(), s.ui.presets_folder.size(), "Factory Presets/Leads");
         s.ui.presets_cursor = 3;
     }},
    {"pickerplugins", [](Shell&, Snapshot& s) { // the effect picker on the Plug-ins family
         s.ui.page = PageId::Rack; s.ui.track = 0; s.ui.picker_open = true; s.ui.picker_family = uint8_t(Family::Plugins); s.ui.picker_items = true;
     }},
    {"seqsheet", [](Shell&, Snapshot& s) { // Seq held over Stage: track 3 plays P2, P4 waits for the bar
         s.ui.page = PageId::Stage; s.ui.track = 2; s.playing = true;
         const uint8_t live[] {1, 0, 0, 2, 1, 0, 0, 0};
         for (unsigned t = 0; t < 8; ++t) { s.playing_patterns[t] = live[t]; s.project.tracks[t].pattern = live[t]; s.positions[t] = int((4 + t) * sixteenth_ticks); }
         s.project.tracks[2].pattern = 3;
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms; // held a moment: the sheet is up
     }},
    // Freeze plan F2c: the PRINT sheet on track 3 (a plug-in), its prints being made, a MIDI track's sheet, Seq held +
    // Sample Record, Tracks and Stage with track 3 frozen, and the question an edit of it asks.
    {"print", [](Shell&, Snapshot& s) { print_scene(s); }},
    {"printing", [](Shell&, Snapshot& s) {
         print_scene(s);
         auto& sheet = s.ui.print_sheet;
         sheet.printing = true;
         auto& job = s.print;
         job.busy = true; job.freeze = true; job.track = 2; job.count = 5; job.through = 3; job.pattern = 3; job.fraction = 0.62f;
         job.times_real = 5.8f; job.seconds_left = 9;
         for (unsigned n : {0u, 1u, 2u}) job.done[0] |= uint64_t(1) << n;
     }},
    // The AUTO SAMPLE sheet on track 3 (a plug-in): its KEYS row, its SOUND row, and sampling (C2-C4 done, D#4 playing).
    {"autosample", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2;
         s.ui.auto_sheet.settings.layers = 2;
     }},
    {"autosamplesound", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.row = 2;
     }},
    // The check: type and glide heard, the accent being listened for; then a mono sheet, a drums sheet, takes.
    {"autosamplecheck", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.checking = true;
         auto& job = s.print;
         job.busy = true; job.autosample = true; job.checking = true; job.opened = true; job.track = 2; job.check_step = 2;
         job.found.kind = AutoKind::Mono; job.found.glide = 0.06f;
     }},
    {"autosampleopening", [](Shell&, Snapshot& s) { // the check waits for the track's plug-in to open
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.checking = true; s.ui.auto_sheet.check_wanted = true;
     }},
    {"autosamplecheckmoves", [](Shell&, Snapshot& s) { // the check on a sound that moves while held
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.checking = true;
         auto& job = s.print;
         job.busy = true; job.autosample = true; job.checking = true; job.opened = true; job.track = 2; job.check_step = 3;
         job.found.sustains = true; job.found.moves = true; job.found.hold = 8.0f;
     }},
    {"autosamplepad", [](Shell&, Snapshot& s) { // a pad that sustains: LOOP at Auto loops it
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.row = 1; // NOTE: HOLD at Auto, 8 s for a sound that moves
         auto& f = s.ui.auto_sheet.settings.found;
         f.heard = true; f.sustains = true; f.moves = true; f.hold = 8.0f;
     }},
    {"autosamplesplit", [](Shell&, Snapshot& s) { // a split: a mono bass under a poly lead from C4
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2;
         auto& f = s.ui.auto_sheet.settings.found;
         f.heard = true; f.kind = AutoKind::Mono; f.glide = 0.03f; f.tied = false; f.sustains = true; f.hold = 2.0f; f.takes = 3;
         f.split = 60; f.upper.sustains = true; f.upper.moves = true; f.upper.hold = 8.0f;
     }},
    {"autosamplesplitcheck", [](Shell&, Snapshot& s) { // the check, the split heard
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.checking = true;
         auto& job = s.print;
         job.busy = true; job.autosample = true; job.checking = true; job.opened = true; job.track = 2; job.check_step = 3;
         auto& f = job.found;
         f.kind = AutoKind::Mono; f.glide = 0.03f; f.tied = false; f.sustains = false; f.hold = 2.0f;
         f.split = 60; f.upper.sustains = true; f.upper.moves = true; f.upper.hold = 8.0f;
     }},
    {"autosamplemono", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2;
         auto& f = s.ui.auto_sheet.settings.found;
         piano_found(f, true);
         f.kind = AutoKind::Mono; f.glide = 0.06f; f.hold = 2.4f;
     }},
    // Velocity layers: LAYERS at Auto on an electric piano whose tone opens with velocity (the NOTE row), then 8 by
    // hand; and the check's VELOCITY row.
    {"autosamplelayers", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.row = 1;
         auto& f = s.ui.auto_sheet.settings.found;
         piano_found(f, true);
         f.hold = 4.0f; f.release = 0.5f;
     }},
    {"autosamplelayers8", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.row = 1; s.ui.auto_sheet.settings.layers = 8;
         auto& f = s.ui.auto_sheet.settings.found;
         piano_found(f, true);
         f.hold = 4.0f; f.release = 0.5f;
     }},
    {"autosamplelayerscheck", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2; s.ui.auto_sheet.checking = true;
         auto& job = s.print;
         job.busy = true; job.autosample = true; job.checking = true; job.opened = true; job.track = 2; job.check_step = 4;
         piano_found(job.found, false);
         job.found.heard = false; job.found.hold = 4.0f;
     }},
    {"autosampledrums", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 2;
         auto& a = s.ui.auto_sheet.settings;
         a.low = 36; a.high = 59;
         auto& f = a.found;
         f.heard = true; f.kind = AutoKind::Drums; f.takes = 3; f.scan_low = 36; f.scan_high = 59;
         for (unsigned k : {36u, 37u, 38u, 39u, 40u, 42u, 44u, 46u, 47u, 49u, 50u, 51u}) f.keys[0] |= uint64_t(1) << k;
     }},
    // On a MIDI track: the instrument outside. Its INPUT where a plug-in's TAP is, and the input's level.
    {"autosamplemidi", [](Shell&, Snapshot& s) {
         stage_midi(s, 0, 0);
         s.project.tracks[11].params[midi_track::AudioIn] = midi_track::AudioRear;
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 11; s.ui.auto_sheet.row = 2;
         s.take.left = 0.25f; s.take.right = 0.18f;
     }},
    // The run failed: the input clipped on G#3, kept on the sheet, the key in amber.
    {"autosamplemidiclip", [](Shell&, Snapshot& s) {
         stage_midi(s, 0, 0);
         s.project.tracks[11].params[midi_track::AudioIn] = midi_track::AudioUsb;
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 11; s.ui.auto_sheet.row = 0;
         s.ui.auto_sheet.settings.low = 36; s.ui.auto_sheet.settings.high = 96; s.ui.auto_sheet.settings.step = 2;
         std::snprintf(s.ui.auto_sheet.error, sizeof(s.ui.auto_sheet.error), "%s", "G#3 clips");
         s.ui.auto_sheet.error_key = 56;
     }},
    {"autosamplemidinone", [](Shell&, Snapshot& s) {
         stage_midi(s, 0, 0);
         s.ui.page = PageId::AutoSample;
         s.ui.auto_sheet = UiState::AutoSheet {};
         s.ui.auto_sheet.track = 11; s.ui.auto_sheet.row = 2;
     }},
    {"autosampling", [](Shell&, Snapshot& s) {
         print_scene(s);
         s.ui.page = PageId::AutoSample;
         auto& sheet = s.ui.auto_sheet;
         sheet = UiState::AutoSheet {};
         sheet.track = 2; sheet.sampling = true; sheet.settings.layers = 2;
         auto& job = s.print;
         job.busy = true; job.autosample = true; job.track = 2; job.count = 42; job.through = 17; job.pattern = 63; job.fraction = 0.4f;
         job.times_real = 4.1f; job.seconds_left = 21;
         for (unsigned k = 36; k <= 60; k += 3) job.done[0] |= uint64_t(1) << k;
         job.velocity = 63; job.wave_hold = 76; job.wave_count = 64; // half way through the hold: a pluck settling
         for (unsigned b = 0; b < job.wave_count; ++b)
             job.wave[b] = uint8_t(std::lround(255 * std::clamp(0.45f + 0.5f * std::exp(-float(b) / 14.0f) - 0.07f * float((b * 7) % 5) / 4, 0.0f, 1.0f)));
     }},
    {"printmidi", [](Shell&, Snapshot& s) {
         stage_midi(s, 0, 0);
         for (unsigned n : {0u, 1u, 2u, 3u}) { s.sketches[11][n].notes = true; s.sketches[11][n].length = 64 * sixteenth_ticks; }
         s.ui.page = PageId::Print;
         auto& sheet = s.ui.print_sheet;
         sheet.track = 11; sheet.tail = PrintTail::Ring;
         for (unsigned n : {0u, 1u, 2u, 3u}) sheet.pick(n, true);
     }},
    {"seqprint", [](Shell&, Snapshot& s) { // Seq held + Sample Record: P1 and P3 frozen, P2 playing, P4 and P9 live
         frozen_scene(s);
         s.ui.page = PageId::Stage;
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms; s.ui.seq_print = true;
         s.ui.seq_frozen = {};
         for (unsigned n : {0u, 2u}) s.ui.seq_frozen[0] |= uint64_t(1) << n;
     }},
    {"seqfrozen", [](Shell&, Snapshot& s) { // Seq held on a frozen track: its frozen patterns marked
         frozen_scene(s);
         s.ui.page = PageId::Stage;
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms;
     }},
    {"stagefrozen", [](Shell&, Snapshot& s) { frozen_scene(s); on_stage(s, 2, 1, 0); }}, // the print of P2 playing; the sound's cards dim
    {"stagefrozenshift", [](Shell&, Snapshot& s) { frozen_scene(s); on_stage(s, 2, 1, 0); s.ui.shift = true; }}, // Shift + B3: DEEP FREEZE
    {"askunfreeze", [](Shell&, Snapshot& s) { // a sound card turned on a frozen track
         frozen_scene(s); on_stage(s, 2, 1, 0);
         s.ui.ask = UiState::Ask::Unfreeze; s.ui.ask_target = 2;
     }},
    // Freeze plan F2d: deep freeze. Shift on the PRINT sheet, a deep-frozen track's Stage, Tracks and Seq sheet, its
    // plug-ins loading again (THAWING), and the question an edit of it asks.
    {"printdeep", [](Shell&, Snapshot& s) { print_scene(s); s.ui.shift = true; }},
    {"deepfreeze", [](Shell&, Snapshot& s) { deep_scene(s); on_stage(s, 2, 1, 0); }},
    {"thawing", [](Shell&, Snapshot& s) { deep_scene(s); on_stage(s, 2, 1, 0); s.thawing = 1u << 2; }},
    {"seqdeep", [](Shell&, Snapshot& s) { deep_scene(s); s.ui.page = PageId::Stage; s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms; }},
    {"replaced", [](Shell&, Snapshot& s) { // another plug-in picked over Surge XT on track 4: at once, undo brings Surge XT back
         s.ui.page = PageId::Plugins; s.ui.track = 3; s.ui.plugin_target = UiState::PluginTarget::Instrument;
         undo_said(s, ui::Icon::Plug, "Dexed", UiState::NoticeUndo::Changed);
     }},
    {"askthaw", [](Shell&, Snapshot& s) {
         deep_scene(s); on_stage(s, 2, 1, 0);
         s.ui.ask = UiState::Ask::Unfreeze; s.ui.ask_target = 2;
     }},
    {"seqbank", [](Shell&, Snapshot& s) { // Seq held + Pad Bank: bank B, track 3 plays P18, P20 waits for the bar
         s.ui.page = PageId::Stage; s.ui.track = 2; s.playing = true; s.ui.pattern_bank = 1;
         for (unsigned n : {16u, 17u, 19u, 22u}) { s.sketches[2][n].notes = true; s.sketches[2][n].length = 32 * sixteenth_ticks; }
         s.playing_patterns[2] = 17; s.project.tracks[2].pattern = 19; s.positions[2] = int(9 * sixteenth_ticks);
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms;
     }},
    {"patternsbank", [](Shell&, Snapshot& s) { // Patterns on bank B: P17-P32 across
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.playing = true; s.ui.pattern_bank = 1;
         const uint8_t live[] {16, 17, 16, 0, 18, 16, 0, 0};
         for (unsigned t = 0; t < 8; ++t) {
             s.playing_patterns[t] = live[t]; s.project.tracks[t].pattern = live[t]; s.positions[t] = int((4 + t) * sixteenth_ticks);
             for (unsigned n = 16; n < 16 + t % 4 + 1; ++n) s.sketches[t][n].notes = s.project.tracks[t].used();
         }
     }},
    {"patternsbankh", [](Shell&, Snapshot& s) { // Patterns on bank H: three-digit columns, P113-P128
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.ui.pattern_bank = 7;
         s.project.tracks[0].pattern = 127;
         for (unsigned n = 112; n < 128; n += 3) s.sketches[0][n].notes = true;
     }},
    {"seqchain", [](Shell&, Snapshot& s) { // seq-sheet2 B: track 3 chained P1 > P4 > P2 > P5 > P3, P4 playing
         s.ui.page = PageId::Stage; s.ui.track = 2; s.playing = true;
         auto& t = s.project.tracks[2];
         const uint8_t chain[] {0, 3, 1, 4, 2};
         for (unsigned n = 0; n < 5; ++n) t.chain[n] = chain[n];
         t.chain_count = 5; t.chain_at = 1; t.pattern = 3;
         s.playing_patterns[2] = 3; s.positions[2] = int(6 * sixteenth_ticks);
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms;
     }},
    {"seqbpm", [](Shell&, Snapshot& s) { // Seq held, the wheel by tenths, BPM per pattern: pattern 2's own tempo
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.project.seq_tempo = true;
         s.project.pattern_tempo[1] = 985; s.ui.lead_pattern = 1; s.tempo = 985; s.ui.bpm_tenths = true;
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms;
     }},
    {"seqclear", [](Shell& shell, Snapshot& s) { // Seq held + Erase + pad 2: P2 cleared at once, Shift + Minus brings it back
         s.ui.page = PageId::Mixer; s.ui.track = 2; s.ui.erase = true;
         s.ui.seq_held = true; s.ui.seq_down = s.now - seq_sheet_ms;
         shell.patterns().at[2][1] = Pattern {};
         undo_said(s, ui::Icon::Trash, "A2 cleared");
     }},
    {"countin", [](Shell&, Snapshot& s) { // Seq Record with Count-In: the third beat of the bar before the take
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.playing = true; s.ui.recording = true; s.count_in = 3;
         s.project.signature = 2; // 3/4
         s.ui.settings.rec_quantize = false;
     }},
    {"recarmed", [](Shell&, Snapshot& s) { // Seq Record pressed while stopped: Play starts the take
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.ui.rec_armed = true; s.ui.locate = 5 * ticks_per_quarter + 120;
     }},
    {"timecorrect", [](Shell& shell, Snapshot& s) { // Shift + Pad 14 (time-correct C): 70 % toward Q, swung 62 %, A3's groove, as it plays
         s.ui.page = PageId::TimeCorrect; s.ui.track = 0;
         time_correct_scene(shell, s);
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"timecorrectshift", [](Shell& shell, Snapshot& s) { // and Shift held: B2 ALL, the feel on the track's other clips
         s.ui.page = PageId::TimeCorrect; s.ui.track = 0;
         time_correct_scene(shell, s);
         s.ui.shift = true;
     }},
    {"timecorrectgroove", [](Shell& shell, Snapshot& s) { // B2 GROOVE held: track 1's patterns of bank A, A3's lit, A1 in hand ringed
         s.ui.page = PageId::TimeCorrect; s.ui.track = 0;
         time_correct_scene(shell, s);
         s.ui.tc_groove_held = true; s.ui.tc_groove_track = 0; s.ui.tc_groove_bank = 0;
         for (unsigned n : {0u, 2u, 4u, 8u}) s.sketches[0][n].notes = true;
     }},
    {"timecorrectoff", [](Shell& shell, Snapshot& s) { // QUANTIZE off: the notes as written, nothing slid
         s.ui.page = PageId::TimeCorrect; s.ui.track = 0;
         loose_hand(shell.patterns().at[0][s.project.tracks[0].pattern % pattern_count]);
     }},
    {"patterncopy", [](Shell&, Snapshot& s) { // Shift + Erase on Patterns, then a pattern: where does it go
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.ui.copying = UiState::Copying::Patterns; s.ui.copy_from = 0;
     }},
    {"song", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 24; s.ui.song_view = 16; s.ui.song_zoom = 2;
         s.ui.song_pattern = 2; s.ui.song_length = 4;
         s.playing = s.song_playing = true; s.song_bar = 20; s.ticks = 480 * 4;
         // Punches written with Seq Record: a stutter on the master, a low pass on track 3.
         s.project.song.add_punch({23, 12, 4, 4, 255, 100});
         s.project.song.add_punch({27, 0, 16, 8, 2, 80});
         s.project.song.add_punch({31, 8, 8, 1, 255, 100});
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"songzoom", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 26; s.ui.song_view = 24; s.ui.song_zoom = 0;
         s.playing = s.song_playing = true; s.song_bar = 25; s.ticks = 400 * 4;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"songclip", [](Shell&, Snapshot& s) { // the cursor on a clip: B2 and B3 are its jobs
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 26; s.ui.song_view = 16;
         s.playing = true;
     }},
    {"songshift", [](Shell&, Snapshot& s) { // and with Shift held
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 26; s.ui.song_view = 16; s.ui.shift = true;
     }},
    // Issue 129: a sequence in hand, CANCEL and PLACE on B1 and B3, the cursor at the song's end; markers two bars apart.
    {"songinsert", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 32; s.ui.song_view = 20; s.ui.song_zoom = 2;
         auto& song = s.project.song;
         song.markers[0] = {20, "INTRO"}; song.markers[1] = {22, "VERSE"}; song.markers[2] = {24, "CHORUS"}; song.marker_count = 3;
         s.ui.copying = UiState::Copying::Bars; s.ui.song_hand_bars = 4;
         std::snprintf(s.ui.song_hand, sizeof(s.ui.song_hand), "VERSE");
     }},
    // Issue 121: MOVE CLIP, the clip in hand over free bars, and over another clip.
    {"songmove", [](Shell&, Snapshot& s) { song_move_scene(s, 32); }},
    {"songmovetaken", [](Shell&, Snapshot& s) { song_move_scene(s, 10); }},
    {"songmoveall", [](Shell&, Snapshot& s) { song_move_scene(s, 32); s.ui.song_all = true; }},
    {"songinsertlong", [](Shell&, Snapshot& s) { // the widest name and length beside EXT CLOCK, every track shown
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 32; s.ui.song_view = 17; s.ui.song_zoom = 2; s.ui.song_all = true;
         s.following = true; s.tempo = 1284; s.ui.settings.midi.sync_in = MidiSync::Clock;
         s.ui.copying = UiState::Copying::Bars; s.ui.song_hand_bars = 128;
         std::snprintf(s.ui.song_hand, sizeof(s.ui.song_hand), "WWWWWWWWWWW");
     }},
    // Roadmap P5: the song's tempo lane, a step up on bar 9, a ramp to 140 on bar 17, a step down on bar 25; the
    // cursor on the ramp's point, Shift held: its tempo and shape on K1 and K2.
    {"songtempo", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 16; s.ui.song_view = 4; s.ui.song_zoom = 2; s.ui.shift = true;
         s.project.song.tempo.set(8, 1280, false); s.project.song.tempo.set(16, 1400, true); s.project.song.tempo.set(24, 1000, false);
         s.playing = s.song_playing = true; s.song_bar = 13; s.ticks = 480 * 4;
     }},
    {"songtempoadd", [](Shell&, Snapshot& s) { // the cursor between points: Shift + K1 adds one at the lane's tempo there
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 12; s.ui.song_view = 4; s.ui.song_zoom = 2; s.ui.shift = true;
         s.project.song.tempo.set(8, 1280, false); s.project.song.tempo.set(16, 1400, true);
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"rack", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Rack; s.ui.track = 2; s.ui.fx_cursor[2] = 1; s.playing = true;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"rackshift", [](Shell&, Snapshot& s) { // and Shift held: B3 OPTIONS, the effect under the cursor's
         s.ui.page = PageId::Rack; s.ui.track = 2; s.ui.fx_cursor[2] = 1; s.playing = true;
         s.ui.shift = true;
     }},
    {"bus", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Bus; s.ui.track = 2; s.playing = true;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    // Roadmap P4, MOD (MOTION again on Motion): an LFO on two lanes, a follower ducking a track, a macro on three.
    {"modlfo", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::ModPage; s.ui.track = 2; s.playing = true; s.ui.mod_index = 0; s.ui.mod_target = 1;
         auto& m = s.project.modulators[0];
         m.kind = ModKind::Lfo; m.shape = LfoShape::Triangle; m.sync = true; m.division = 2;
         m.targets[0] = ModTarget {2, uint8_t(motion_fx_param(0, 0)), 0, 40, 0, 100, 0};
         m.targets[1] = ModTarget {4, uint8_t(motion_pan), 0, -70, -50, 50, 0};
         s.mod_values[0] = 0.4f; s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"modfollow", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::ModPage; s.ui.track = 1; s.playing = true; s.ui.mod_index = 3; s.ui.shift = true;
         auto& m = s.project.modulators[3];
         m.kind = ModKind::Follower; m.source = 0; m.attack = 10; m.release = 45;
         m.targets[0] = ModTarget {1, uint8_t(motion_level), 0, -80, 0, 127, 0};
         m.targets[1] = ModTarget {5, uint8_t(motion_send(1)), 0, 50, 0, 100, 0};
         s.mod_values[3] = 0.7f;
     }},
    {"macro", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::ModPage; s.ui.mod_view = 1; s.ui.track = 2; s.playing = true; s.ui.macro_index = 1; s.ui.macro_target = 0;
         auto& m = s.project.macros[1];
         m.value = 88;
         m.targets[0] = MacroTarget {2, uint8_t(motion_fx_param(0, 2)), 0, 10, 90};
         m.targets[1] = MacroTarget {3, uint8_t(motion_level), 0, 100, 40};
         m.targets[2] = MacroTarget {0, uint8_t(motion_return(0)), 0, 20, 80};
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"rackkey", [](Shell&, Snapshot& s) { // roadmap P4: a Compressor on track 3's chain keyed by track 1 (the kick), its KEY row
         s.ui.page = PageId::Rack; s.ui.track = 2; s.playing = true;
         auto& slot = s.project.tracks[2].fx.slots[0];
         slot = EffectSlot {uint8_t(EffectKind::Compressor), false, {-30, 8, 4, 5, 30, 100}, fx_key_track(0)};
         s.ui.fx_cursor[2] = 0; s.ui.fx_row[2] = 2; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"buskey", [](Shell&, Snapshot& s) { // roadmap P4: a Gate on bus A keyed by track 2, KEY on its second row
         s.ui.page = PageId::Bus; s.ui.track = 2; s.ui.sends_bus = 0; s.playing = true;
         auto& chain = s.project.buses[0].fx;
         chain.slots[1] = EffectSlot {uint8_t(EffectKind::Gate), false, {-36, 20, 0, 0, 0, 0}, fx_key_track(1)};
         s.ui.fx_cursor[UiState::cursor_of(bus_chain(0))] = 1; s.ui.fx_row[UiState::cursor_of(bus_chain(0))] = 1;
     }},
    {"fxpick", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Rack; s.ui.track = 2; s.ui.fx_cursor[2] = 3; s.playing = true;
         s.ui.picker_open = true; s.ui.picker_items = true; s.ui.picker_family = 2; s.ui.picker_item = 2;
     }},
    {"pads", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample(); s.ui.turning = 1; s.ui.turned_at = s.now;
         pad_waves(s);
     }},
    {"padscolour", [](Shell&, Snapshot& s) { // a kit in colours of its own (Stage's COLOUR, an MPC kit's)
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         coloured_kit(s);
         pad_waves(s);
     }},
    {"padsplaying", [](Shell&, Snapshot& s) { // the pad in hand as it plays: a head on its small waveform
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         playing_head(s, 9000, 0.8f);
         pad_waves(s);
     }},
    {"padslines", [](Shell&, Snapshot& s) { // a kit playing: a line along the foot of each sounding pad, the one in hand too
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         pad_voice(s, 0, 8, 40, 0.62f, 0.9f);  // A09, in hand: a line in the background colour
         pad_voice(s, 1, 0, 39, 0.3f, 1.0f);   // A01 kick
         pad_voice(s, 2, 2, 38, 0.85f, 0.35f); // A03 hat, fading
         pad_voice(s, 3, 5, 37, 0.18f, 0.8f);  // A06
         pad_voice(s, 4, 0, 30, 0.95f, 0.1f);  // an older kick: the newest one's line shows
         pad_waves(s);
     }},
    {"padcopy", [](Shell&, Snapshot& s) { // Shift + Erase, then a pad: where does it go
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample(); s.ui.copying = UiState::Copying::Pads; s.ui.copy_from = 2;
     }},
    {"mutepads", [](Shell&, Snapshot& s) { // mute mode latched on a kit page: two pads muted
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample(); s.ui.mute_latch = true; s.playing = true;
         s.project.tracks[3].set_pad_muted(1, true); s.project.tracks[3].set_pad_muted(6, true);
     }},
    {"copytrack", [](Shell&, Snapshot& s) { // Pad Bank held, Shift + Erase, track 2 picked: where does it go
         s.ui.page = PageId::Stage; s.ui.track = 1; s.ui.pad_bank = true;
         s.ui.copying = UiState::Copying::Tracks; s.ui.copy_from = 1;
     }},
    {"movetrack", [](Shell&, Snapshot& s) { // Pad Bank held, B2 MOVE, track 2 picked: where does it go (B1 back)
         s.ui.page = PageId::Stage; s.ui.track = 1; s.ui.pad_bank = true;
         s.ui.copying = UiState::Copying::Tracks; s.ui.moving = true; s.ui.copy_from = 1;
     }},
    {"cleartrack", [](Shell&, Snapshot& s) { // Pad Bank held + Erase + pad 1: track 1 cleared at once, Shift + Minus brings it back
         s.ui.page = PageId::Stage; s.ui.track = 0; s.ui.pad_bank = true; s.ui.erase = true;
         undo_said(s, ui::Icon::Trash, "Track 1 cleared");
     }},
    {"repeat", [](Shell& shell, Snapshot& s) { // Note Repeat latched on Roll: 1/8, 1/16, 1/32 on B1-B3
         roll_bass(shell, s, 22, 60);
         s.playing = true; s.project.tracks[s.ui.track].repeat = true; s.project.tracks[s.ui.track].repeat_rate = 4;
         s.ui.held_pads = 1u << 4;
     }},
    {"repeattriplets", [](Shell& shell, Snapshot& s) { // and with Shift held: the triplets
         roll_bass(shell, s, 22, 60);
         s.playing = true; s.project.tracks[s.ui.track].repeat = true; s.project.tracks[s.ui.track].repeat_rate = 5;
         s.ui.shift = true; s.ui.shift_used = true;
     }},
    {"repeatsamples", [](Shell&, Snapshot& s) { // Note Repeat latched on the browser: B1 stays BACK (the controls audit)
         s.ui.page = PageId::Samples; s.ui.track = 3; s.playing = true; s.ui.files_cursor = 1; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root; s.files_top = false;
         for (auto name : {"BREAK", "DRUM LOOP", "VOCAL"}) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name + ".wav", name, 0, false});
         s.ui.files_count = uint16_t(s.files.size()); // as the shell sets it: K1 JUMP counts them
         s.project.tracks[3].repeat = true; s.project.tracks[3].repeat_rate = 4;
     }},
    {"padempty", [](Shell&, Snapshot& s) { // Erase + kit pad A05, stopped: the pad empty at once, the undo keys, the gap hint
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample();
         s.project.tracks[3].pads[4] = PadSound {};
         undo_said(s, ui::Icon::Trash, "A05");
     }},
    {"gapclosed", [](Shell&, Snapshot& s) { // Erase + the empty pad A05 again: the pads after it down one, the undo keys
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample();
         undo_said(s, ui::Icon::ArrowDown, "A06-A16 down one", UiState::NoticeUndo::Changed);
     }},
    {"undo", [](Shell&, Snapshot& s) { // Shift + Minus: what came back
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample();
         said(s, ui::Icon::Undo, "Delete A05");
     }},
    // N9-A: a notice is a glyph and up to three words. A press that does nothing here, a limit, and a job that runs
    // (a print, on another page): its pill stays in the header until it ends.
    {"noticeban", [](Shell&, Snapshot& s) { // Seq held + Pad 13 with Sequences Off
         s.ui.page = PageId::Patterns; s.ui.track = 0;
         said(s, ui::Icon::Ban, "Scenes off");
     }},
    {"noticelimit", [](Shell&, Snapshot& s) { // a 129th cut on Chop
         on_stage(s, 3, 0, 0); s.sample = break_sample();
         said(s, ui::Icon::Scissors, "128 max");
     }},
    {"jobpill", [](Shell&, Snapshot& s) { // track 3 printing, the pads of track 4 in hand
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample();
         job_said(s, "Printing T3");
     }},
    {"history", [](Shell&, Snapshot& s) { // Shift + Minus held: the undo list, two steps undone above NOW, the cursor three below
         s.ui.page = PageId::Pads; s.ui.track = 3; s.sample = break_sample();
         s.now = 3600000;
         struct Row { const char* what; uint8_t track; uint32_t ago; HistoryKind kind; };
         const Row rows[] {{"Take", 2, 20000, HistoryKind::Pattern}, {"Pitch A05", 3, 70000, HistoryKind::Pad},
                           {"Load BREAK", 3, 130000, HistoryKind::Pad}, {"Slices to pads", 3, 250000, HistoryKind::Pattern},
                           {"Delete A05", 3, 370000, HistoryKind::Pad}, {"Copy A01 to A02", 3, 420000, HistoryKind::Pad},
                           {"New track", 2, 560000, HistoryKind::Track}};
         for (const auto& r : rows) s.history.push_back({r.what, r.track, s.now - r.ago, r.kind});
         s.history_redos = 2;
         s.ui.history = true; s.ui.history_row = 5; // UNDO 3
     }},
    {"samples", [](Shell&, Snapshot& s) { // the browser on the card: STARRED and RECENT, folders, then files
         s.ui.page = PageId::Samples; s.ui.track = 3; s.playing = true; s.ui.files_cursor = 5; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root; s.files_top = false;
         preview_lists(s, 12, 16);
         for (auto name : {"EDITS", "LOOPER", "RECORDED"}) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name, name, 0, true});
         const char* files[] {"BASS LOOP", "BREAK", "DRUM LOOP", "KEYS", "PERC", "VOCAL"};
         for (auto name : files) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name + ".wav", name, 0, false});
         s.files[6].path = s.project.samples[4].path;
         s.files[5].starred = true;
         s.ui.files_count = uint16_t(s.files.size()); s.ui.turning = 0; s.ui.turned_at = s.now; // K1 JUMP turned
         s.ui.files_audio = true; // a sample under the cursor: K2 END raises the trim sheet
     }},
    {"samplesstar", [](Shell&, Snapshot& s) { // Shift held on the browser: B3 STAR, its LED lit on a starred file
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.files_cursor = 2; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Loops"; s.files_top = false;
         for (auto name : {"BASS LOOP", "BREAK", "DRUM LOOP", "KEYS", "PERC", "VOCAL"}) s.files.push_back({s.files_folder + "/" + name + ".wav", name, 0, false});
         s.files[2].starred = true; s.files[4].starred = true;
         s.ui.files_count = uint16_t(s.files.size());
         s.ui.shift = true; s.ui.shift_used = true;
     }},
    {"samplesrecent", [](Shell&, Snapshot& s) { // RECENT: the last files loaded, newest first, each with its folder
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.files_cursor = 0; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = recent_list; s.files_top = false;
         struct Row { const char* name; const char* where; bool starred; };
         const Row rows[] {{"KICK 909", "Drums", false}, {"BASS LOOP", "Loops", true}, {"VOX CHOP 3", "Edits", false},
                           {"BREAK", "Samples", false}, {"RHODES C3", "Keys", false}, {"CLAP WIDE", "Drums", true}};
         for (const auto& r : rows) {
             SampleFile f;
             f.path = std::string("/media/card/Melodee/Samples/") + r.where + "/" + r.name + ".wav"; f.name = r.name;
             f.where = r.where; f.starred = r.starred;
             s.files.push_back(f);
         }
         s.files[3].path = s.project.samples[4].path; // on a pad of this kit
         s.ui.files_count = uint16_t(s.files.size());
     }},
    {"samplesdelete", [](Shell&, Snapshot& s) { // Erase on a row of the browser: the question (shell/delete_jobs.h), B3 DELETE
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.files_cursor = 1; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Keygroups/Huge Saw"; s.files_top = false;
         s.files.push_back({s.files_folder + "/Huge Saw.xty", "HUGE SAW", 0, false});
         s.files.back().instrument = true;
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 0;
         s.ui.ask = UiState::Ask::DeleteFile; s.ui.ask_target = int(DeleteWhat::Program);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "Huge Saw.xty");
     }},
    {"samplesdeletefolder", [](Shell&, Snapshot& s) { // a folder: all in it goes
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root; s.files_top = false;
         for (auto name : {"EDITS", "KEYGROUPS", "RECORDED"}) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name, name, 0, true});
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 0;
         s.ui.ask = UiState::Ask::DeleteFile; s.ui.ask_target = int(DeleteWhat::Folder);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "Edits");
     }},
    {"samplesinstruments", [](Shell&, Snapshot& s) { // a folder of instruments: each tagged by its kind, a kit, an expansion
         s.ui.page = PageId::Samples; s.ui.track = 3; s.playing = true; s.ui.files_cursor = 0; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Instruments"; s.files_top = false;
         struct Row { const char* name; const char* file; bool instrument, kit, expansion; };
         const Row rows[] {{"CHOIR", "Choir.exs", true, false, false},
                           {"PIANO", "Piano.sfz", true, false, false},
                           {"ELECTRIC PIANO", "Electric Piano.xpm", true, false, false},
                           {"ORGAN", "Organ.xty", true, false, false},
                           {"DRUM KIT", "Drum Kit.xpm", false, true, false},
                           {"EXPANSION", "Expansion.xpn", false, false, true}};
         for (const auto& r : rows) {
             SampleFile f;
             f.path = s.files_folder + "/" + r.file; f.name = r.name;
             f.instrument = r.instrument; f.kit = r.kit; f.expansion = r.expansion;
             s.files.push_back(f);
         }
         s.ui.files_count = uint16_t(s.files.size()); s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"samplesexpansions", [](Shell&, Snapshot& s) { expansions_scene(s, 2); }}, // 1C: a cover at a time
    {"samplesexpansionsnoart", [](Shell&, Snapshot& s) { expansions_scene(s, 1); }}, // 6A: no picture, its monogram
    {"samplesexpansion", [](Shell&, Snapshot& s) { // 2B: inside an expansion, its cover's band over the list
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
         s.files_folder = demo_pack("Velvet Organs Vol. 2"); s.files_top = false;
         for (auto name : {"Organ-Velvet Combo", "Organ-Velvet Drawbar", "Organ-Velvet Gospel", "Organ-Velvet Jazz", "Organ-Velvet Percussive", "Organ-Velvet Tonewheel"}) {
             SampleFile f;
             f.path = s.files_folder + "/" + name + ".xty"; f.name = juce::String(name).toUpperCase().toStdString(); f.instrument = true;
             s.files.push_back(f);
         }
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 1;
     }},
    {"sampleslongnames", [](Shell&, Snapshot& s) { // a long folder name on a kit track (the pad chip makes room) and long file names, whole
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
         s.files_folder = demo_pack("Velvet Organs Demo - Studio Edition"); s.files_top = false;
         for (auto name : {"Organ-Velvet Grit Split", "Organ-Velvet Tonewheel Percussive Click", "Organ-Velvet Old Jazz Leslie Slow"}) {
             SampleFile f;
             f.path = s.files_folder + "/" + name + ".xty"; f.name = juce::String(name).toUpperCase().toStdString(); f.instrument = true;
             s.files.push_back(f);
         }
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 1;
     }},
    {"samplesxpn", [](Shell&, Snapshot& s) { // 3A: an .xpn under the cursor, what Push installs on a sheet under its row
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
         s.files_folder = s.sample_root; s.files_top = false;
         for (auto name : {"EXPANSIONS", "LOOPS"}) s.files.push_back({s.sample_root + "/" + juce::String(name).toLowerCase().toStdString(), name, 0, true});
         SampleFile f;
         f.path = "/media/card/Samples/Velvet Organs Vol 2.xpn"; f.name = "VELVET ORGANS VOL 2"; f.expansion = true; f.bytes = 23434459;
         s.files.push_back(f);
         s.files.push_back({s.sample_root + "/Break.wav", "BREAK", 0, false});
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 2;
     }},
    {"samplesrecentcovers", [](Shell&, Snapshot& s) { // 5C: RECENT, each file from an expansion with its cover
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
         s.files_folder = recent_list; s.files_top = false;
         struct Row { std::string path; const char* name; const char* where; bool kit, instrument; };
         const Row rows[] {{demo_pack("Dust Kits") + "/Kit-Dust Heavy.xpm", "KIT-DUST HEAVY", "Dust Kits", true, false},
                           {demo_pack("Velvet Organs Vol. 2") + "/Organ-Velvet Combo.xty", "ORGAN-VELVET COMBO", "", false, true}, // a folder over 14 characters: no name, its cover
                           {"/media/card/Samples/Loops/Bass Loop.wav", "BASS LOOP", "Loops", false, false},
                           {demo_pack("Tape Keys") + "/Keys-Tape Rhodes.xpm", "KEYS-TAPE RHODES", "Tape Keys", false, true},
                           {"/media/card/Samples/Break.wav", "BREAK", "Samples", false, false}};
         for (const auto& r : rows) {
             SampleFile f;
             f.path = r.path; f.name = r.name; f.where = r.where; f.kit = r.kit; f.instrument = r.instrument;
             s.files.push_back(f);
         }
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_cursor = 0;
     }},
    {"samplesloadkitcover", [](Shell&, Snapshot& s) { // 5A: LOAD KIT on an expansion's kit, its cover by its name
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Samples";
         s.files_folder = demo_pack("Dust Kits"); s.files_top = false;
         SampleFile f;
         f.path = s.files_folder + "/Kit-Dust Heavy.xpm"; f.name = "KIT-DUST HEAVY"; f.kit = true;
         s.files.push_back(f);
         s.ui.files_count = 1; s.ui.files_cursor = 0;
         s.ui.sheet_open = true; s.ui.sheet_row = 4; // BANK C
         auto& k = s.ui.kit_sheet;
         std::snprintf(k.name, sizeof(k.name), "Kit-Dust Heavy");
         k.pads[0] = 16; k.pads[1] = 1;
         k.into[2] = 0;
     }},
    {"samplesloadkit", [](Shell&, Snapshot& s) { // Push on an MPC kit: LOAD KIT, its bank A (16 pads) into bank C, B (1 pad) left out
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Drums"; s.files_top = false;
         SampleFile f;
         f.path = s.files_folder + "/Drum Kit.xpm"; f.name = "DRUM KIT"; f.kit = true;
         s.files.push_back(f);
         s.ui.files_count = 1; s.ui.files_cursor = 0;
         s.ui.sheet_open = true; s.ui.sheet_row = 4; // BANK C
         auto& k = s.ui.kit_sheet;
         std::snprintf(k.name, sizeof(k.name), "Drum Kit");
         k.pads[0] = 16; k.pads[1] = 1;
         k.into[2] = 0;
     }},
    {"samplesloadkitfx", [](Shell&, Snapshot& s) { // issue 109: a kit whose pads use buses or submixes, B2 SEND FX
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Drums"; s.files_top = false;
         SampleFile f;
         f.path = s.files_folder + "/Toms.mldp"; f.name = "TOMS"; f.kit = true;
         s.files.push_back(f);
         s.ui.files_count = 1; s.ui.files_cursor = 0;
         s.ui.sheet_open = true; s.ui.sheet_row = 4; // BANK C
         auto& k = s.ui.kit_sheet;
         std::snprintf(k.name, sizeof(k.name), "Toms");
         k.pads[0] = 16; k.pads[1] = 1;
         k.into[2] = 0; k.carries = true;
     }},
    {"samplespreview", [](Shell&, Snapshot& s) { // B3 on: the file under the cursor fills its row as it plays, 1.2 of 3.1 s
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.settings.preview = true; s.ui.files_cursor = 5; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root; s.files_top = false;
         for (auto name : {"EDITS", "LOOPER", "RECORDED"}) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name, name, 0, true});
         const char* files[] {"BASS LOOP", "BREAK", "DRUM LOOP", "KEYS", "PERC", "VOCAL"};
         for (auto name : files) s.files.push_back({std::string("/media/card/Melodee/Samples/") + name + ".wav", name, 0, false});
         s.files[4].path = s.project.samples[4].path;
         s.ui.files_count = uint16_t(s.files.size()); s.ui.files_audio = true;
         PlayHead h; // the audition voice on the preview slot
         h.serial = 50; h.pad = int16_t(sampler_pads); h.slot = uint16_t(preview_slot);
         h.from = 0; h.to = 137592; h.loop_at = 0; h.at = 52920; h.step = 1; h.level = 0.85f; h.wake = 1;
         s.heads[0] = h;
     }},
    {"samplestrim", [](Shell&, Snapshot& s) { // K2 turned on an audio file: the trim sheet up, the closer view round START
         trim_sheet(s, 19000, 0, 0);
     }},
    {"samplestrimend", [](Shell&, Snapshot& s) { // K3 turned: the view round END, its last second heard once
         trim_sheet(s, 19000, 210800, 1);
         PlayHead h; // the sheet's audition voice
         h.serial = 51; h.pad = int16_t(sampler_pads); h.slot = 6;
         h.from = 210800 - 44100; h.to = 210800; h.loop_at = h.from; h.at = 209600; h.step = 1; h.level = 0.85f; h.wake = 1;
         s.heads[0] = h;
     }},
    {"samplestrimrise", [](Shell&, Snapshot& s) { // 60 ms after the turn: the sheet on its way up from the cards
         trim_sheet(s, 19000, 0, 0);
         s.ui.browse.opened_at = s.now - 60;
     }},
    {"samplestrimloading", [](Shell&, Snapshot& s) { // the file still being read: no handles yet
         trim_sheet(s, 0, 0, 0);
         s.project.samples.edit(6).frames = 0; s.sample = LoadedSample {};
         s.detail_from = s.detail_to = 0;
     }},
    {"banks", [](Shell&, Snapshot& s) { // the card's Samples/Banks: bank files, Push loads one into the bank in view
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.files_cursor = 1; s.sample_root = "/media/card/Melodee/Samples";
         s.files_folder = s.sample_root + "/Banks"; s.files_top = false; s.project.tracks[3].bank = 2;
         for (auto name : {"BREAKS", "DRUMS A", "VOCAL CHOPS"}) s.files.push_back({s.files_folder + "/" + name + ".mldb", name, 0, false, true});
         s.ui.files_count = uint16_t(s.files.size());
         said(s, ui::Icon::Folder, "Bank C \xc2\xb7 " + notice_name("DRUMS A"));
     }},
    {"savebank", [](Shell&, Snapshot& s) { // Shift + Sample Select on Samples: Save Bank's Name sheet
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Melodee/Samples"; s.files_folder = s.sample_root;
         s.project.tracks[3].bank = 1; s.sample = break_sample();
         s.ui.name.start(NameTarget::Bank, "KIT B", name_length - 1, true);
     }},
    {"savebanks", [](Shell&, Snapshot& s) { // Shift + Sample Select on a kit of three filled banks: SAVE BANK, A and B picked
         s.ui.page = PageId::Samples; s.ui.track = 3; s.sample_root = "/media/card/Melodee/Samples"; s.files_folder = s.sample_root;
         s.sample = break_sample();
         s.ui.sheet_open = true; s.ui.sheet_row = 3; // BANK B
         auto& k = s.ui.kit_sheet;
         k.save = true;
         std::snprintf(k.name, sizeof(k.name), "Drums");
         k.pads[0] = 16; k.pads[1] = 12; k.pads[2] = 4;
         k.into[0] = 0; k.into[1] = 1;
     }},
    {"browserinternal", [](Shell&, Snapshot& s) { // B2: the internal drive's categories, preview on
         s.ui.page = PageId::Samples; s.ui.track = 3; s.ui.files_drive = 1; s.ui.settings.preview = true; s.ui.files_cursor = 7;
         s.sample_root = "/media/card/Melodee/Samples"; s.files_folder = ""; s.files_top = true;
         for (auto name : {"808", "BASS", "BREAK", "CLAPS", "CYMBALS", "FX", "HI-HATS", "KICKS", "LOOPS", "MELODIC", "PERC", "PHRASES", "SNARES", "TOMS", "USER", "VOCAL"})
             s.files.push_back({std::string("/content/Samples/") + name, name, 0, true});
         s.ui.files_count = uint16_t(s.files.size());
     }},
    {"trim", [](Shell&, Snapshot& s) { // Stage on a kit: B1 TRIM, the last pad's region
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    // The STEMS sheet (Shift + B3 on a kit pad's TRIM): before SEPARATE, and the job two thirds done.
    {"stems", [](Shell&, Snapshot& s) { stems_scene(s); }},
    {"namesampleas", [](Shell&, Snapshot& s) {
         stems_scene(s);
         s.ui.page = PageId::Stage;
         s.ui.name.start(NameTarget::SampleAs, "DUSTY BREAK", 27, false);
     }},
    {"stemstwo", [](Shell&, Snapshot& s) { stems_scene(s); s.ui.settings.stems_make = uint8_t(StemsMake::VocalsRest); }}, // K1 MAKE (issue 144)
    {"stemsone", [](Shell&, Snapshot& s) { stems_scene(s); s.ui.settings.stems_make = uint8_t(StemsMake::Instrumental); }},
    {"stemsrun", [](Shell&, Snapshot& s) {
         stems_scene(s);
         s.ui.stems_sheet.running = true;
         s.stems.busy = true; s.stems.fraction = 0.64f; s.stems.seconds_left = 6;
     }},
    // Keygroup tracks: Stage on the one sound, B1 ZONES (or TRIM on a WAV), TUNE, AMP ENV, FILTER, FILT ENV; B2 PLAY,
    // ARP, CHORD; B3 the track's MIX, SENDS, FX.
    {"kgzones", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Trim); }},
    {"kgzonescover", [](Shell&, Snapshot& s) { // 5B: a keygroup from an expansion, its cover before the facts
         keygroup_scene(s, StageKind::Trim);
         const std::string path = demo_pack("Velvet Organs Vol. 2") + "/Organ-Velvet Combo.xty";
         auto& ref = s.project.samples.edit(s.project.tracks[3].pads[0].sample % sample_slots);
         std::snprintf(ref.path, sizeof(ref.path), "%s", path.c_str());
         std::snprintf(ref.name, sizeof(ref.name), "ORGAN-VELVET COMBO");
         s.project.tracks[3].set_name("ORGAN-VELVET COMBO");
         s.sample.path = path; s.sample.name = ref.name;
     }},
    {"kgtrim", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Trim, true); }},
    {"kgtune", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Tune); }},
    {"kgtunenote", [](Shell&, Snapshot& s) { // one sample on A, 18 cents flat: the tuner, as a kit pad's (issue 127)
         keygroup_scene(s, StageKind::Tune, true);
         auto& ref = s.project.samples.edit(s.project.tracks[3].pads[0].sample % sample_slots);
         ref.root = 9; ref.cents = -18;
     }},
    {"kgampenv", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::AmpEnv); }},
    {"kgfilter", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Filter); }},
    {"kgfiltenv", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::FiltEnv); }},
    {"kgplay", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Play, true); }},
    {"kgarp", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Arp); }},
    {"kgmix", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Mix); }},
    {"kgsends", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Sends); }},
    {"kgfx", [](Shell&, Snapshot& s) { keygroup_scene(s, StageKind::Fx); }},
    {"kgnamed", [](Shell&, Snapshot& s) { // a keygroup named KEYS: its sound's name in the pill, as it differs
         keygroup_scene(s, StageKind::Trim); s.project.tracks[3].set_name("KEYS");
     }},
    {"triminstrument", [](Shell&, Snapshot& s) { // ZONES (TRIM's place) on a pad holding an .exs: a tile a zone over its keys, the one in hand named
         on_stage(s, 3, 0, 0); s.playing = true; choir_pad(s, 8);
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"zonestrimmed", [](Shell&, Snapshot& s) { // ZONES: the zone in hand tuned 12 cents up and 1.5 dB down (round 3 "instrument C")
         on_stage(s, 3, 0, 0); s.playing = true; choir_pad(s, 8);
         auto& t = s.project.tracks[3];
         set_trim(t.zone_trims, 8, 9, t.pads[8].sample, 12, -15);
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"zoneslayered", [](Shell&, Snapshot& s) { // ZONES on a layered SFZ: three velocity rows, round robin, C4 at velocity 100's zone in hand
         on_stage(s, 3, 0, 0); s.playing = true; piano_pad(s, 8);
     }},
    {"zonesreading", [](Shell&, Snapshot& s) { // ZONES while its files are first read: outlines until each lands, the ring
         on_stage(s, 3, 0, 0); choir_pad(s, 8);
         for (unsigned n = 12; n < 22; ++n) s.sample.part_state[n] = PartState::Waiting;
         s.sample.parts_ready = 12;
     }},
    {"zonesproblems", [](Shell&, Snapshot& s) { // ZONES with three files missing, regions left out and opcodes it does not play
         on_stage(s, 3, 0, 0); choir_pad(s, 8);
         for (unsigned n : {5u, 6u, 15u}) s.sample.part_state[n] = PartState::Failed;
         s.sample.parts_ready = 19; s.sample.parts_failed = 3; s.sample.error = "Files missing";
         s.sample.left = 4; s.sample.ignored = "cutoff2, eg06_time1, lfo01_freq";
     }},
    {"instrumentampenv", [](Shell&, Snapshot& s) { // AMP ENV on an instrument: the key strip, the envelope under it
         on_stage(s, 3, 0, 3); s.playing = true; choir_pad(s, 8);
         auto& pad = s.project.tracks[3].pads[8]; pad.attack = 30; pad.decay = 100; pad.release = 55; pad.velocity_sense = 60;
     }},
    {"instrumenttune", [](Shell&, Snapshot& s) { // TUNE on an instrument, Semi -5: two octaves round the key a hit plays, C4 outlined
         on_stage(s, 3, 1, 0); s.playing = true; choir_pad(s, 8);
         s.project.tracks[3].pads[8].pitch = -5;
     }},
    {"instrumentfilter", [](Shell&, Snapshot& s) { // FILTER on an instrument: the strip, the pad's filter under it
         on_stage(s, 3, 2, 0); s.playing = true; choir_pad(s, 8);
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Lpf2; pad.cutoff = 70; pad.resonance = 40;
     }},
    {"instrumentmix", [](Shell&, Snapshot& s) { // MIX on an instrument: the map, the zone a hit plays lit
         on_stage(s, 3, 0, 2); s.playing = true; choir_pad(s, 8);
     }},
    {"trimplaying", [](Shell&, Snapshot& s) { // TRIM while the pad plays: the head, its wake, the time heard
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000;
         playing_head(s, 53100); // 1.204 s in
     }},
    {"stagevoices", [](Shell&, Snapshot& s) { // PLAY, Poly: a roll of three voices, the newest strong with its wake
         on_stage(s, 3, 1, 1); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000;
         stage_voice(s, 0, 12, 38000, 1.0f);
         stage_voice(s, 1, 11, 75000, 0.7f);
         stage_voice(s, 2, 10, 112000, 0.35f);
     }},
    {"stagemono", [](Shell&, Snapshot& s) { // PLAY, Mono: the new hit cut the last one, whose head is fading out
         on_stage(s, 3, 1, 1); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.mono = true;
         stage_voice(s, 0, 12, 26000, 1.0f);
         stage_voice(s, 1, 11, 81000, 0.4f).cut = true;
     }},
    {"trimlooping", [](Shell&, Snapshot& s) { // TRIM, Loop on: the head just went round, the ghost at the end it left
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 40000; pad.end = 140000;
         pad.loop = true; pad.loop_lock = false; pad.loop_start = 82000; pad.play = PadPlay::Gate;
         PlayHead& h = stage_voice(s, 0, 7, 84300, 1.0f);
         h.pass = 2; h.wrap = 0.8f;
     }},
    {"trimpong", [](Shell&, Snapshot& s) { // TRIM, LOOP at ping-pong, on its way back from the End
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.set_loop(LoopWay::PingPong);
         pad.loop_lock = false; pad.loop_start = 70000;
         PlayHead& h = stage_voice(s, 0, 7, 128000, 1.0f);
         h.pong = true; h.step = -1; h.pass = 1; h.wrap = 0.6f;
     }},
    {"trimquantum", [](Shell&, Snapshot& s) { // TRIM, LOOP at Quantum: the stretch of the tail that is held
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.set_loop(LoopWay::Quantum);
         pad.tail.is = QuantumLoop::Is::Found; pad.tail.sample = pad.sample; pad.tail.from = pad.start; pad.tail.to = pad.end;
         pad.tail.start = 118000; pad.tail.end = 141000;
         stage_voice(s, 0, 7, 124000, 1.0f).pass = 2;
     }},
    {"trimreverse", [](Shell&, Snapshot& s) { // TRIM, reversed: the head runs right to left, its wake to its right
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.reverse = true;
         stage_voice(s, 0, 7, 96000, 0.9f);
     }},
    {"chop", [](Shell&, Snapshot& s) { // Threshold on the pad's region, slice 5 in hand
         s.ui.page = PageId::Chop; s.ui.track = 3; s.playing = true; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.slices = chop(ChopMode::Regions, 12, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_mode = ChopMode::Regions;
         s.ui.chop_slice = 4; s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"chopmanual", [](Shell&, Snapshot& s) { // Manual: pad 1 is playing the region, three cuts tapped so far
         s.ui.page = PageId::Chop; s.ui.track = 3; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.chop_mode = ChopMode::Manual;
         s.ui.slices = chop(ChopMode::Manual, 0, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         for (uint32_t at : {28000u, 57000u, 86000u}) s.ui.slices.add(at, s.sample.frames, manual_slices);
         s.ui.chop_slice = 3; s.ui.chop_take_at = s.now > 2400 ? s.now - 2400 : 1;
         chop_voice(s, s.ui.slices.start[0], s.ui.slices.end(s.ui.slices.count - 1, s.sample.frames), 0.48f, 0.9f);
     }},
    {"chopplaying", [](Shell&, Snapshot& s) { // a pad playing slice 8 while slice 5 is in hand: it lights, its head runs through it
         s.ui.page = PageId::Chop; s.ui.track = 3; s.playing = true; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.slices = chop(ChopMode::Regions, 12, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_mode = ChopMode::Regions; s.ui.chop_slice = 4;
         chop_voice(s, s.ui.slices.start[7], s.ui.slices.end(7, s.sample.frames), 0.55f, 0.85f);
     }},
    {"chopdense", [](Shell&, Snapshot& s) { // 37 slices: numbers that would collide step aside, slice 12 in hand and 20 sounding keep theirs
         s.ui.page = PageId::Chop; s.ui.track = 3; s.playing = true; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.slices = chop(ChopMode::Regions, 37, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_mode = ChopMode::Regions; s.ui.chop_slice = 11;
         chop_voice(s, s.ui.slices.start[19], s.ui.slices.end(19, s.sample.frames), 0.5f, 0.85f);
     }},
    {"chopplayingsel", [](Shell&, Snapshot& s) { // the slice in hand playing: its raised ground and handles stay, the head over them
         s.ui.page = PageId::Chop; s.ui.track = 3; s.playing = true; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.slices = chop(ChopMode::Regions, 12, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_mode = ChopMode::Regions; s.ui.chop_slice = 4;
         chop_voice(s, s.ui.slices.start[4], s.ui.slices.end(4, s.sample.frames), 0.4f, 1.0f);
     }},
    {"chopbeats", [](Shell&, Snapshot& s) { // Beats on the break's own tempo (two bars at 92 BPM): its tempo by the file's length
         s.ui.page = PageId::Chop; s.ui.track = 3; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.sample.beats.tempo = 920;
         for (unsigned n = 0; n < 8; ++n) s.sample.beats.at.push_back(230087u * n / 8);
         s.ui.chop_mode = ChopMode::Beats;
         s.ui.slices = chop(ChopMode::Beats, 4, 0, 0, s.sample.frames, s.sample.hits, s.sample.hit_count, 1240, &s.sample.beats);
         s.ui.chop_slice = 2; s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"chopshift", [](Shell&, Snapshot& s) { // Shift: Extract / Split / Merge, zoomed in at the slice's end
         s.ui.page = PageId::Chop; s.ui.track = 3; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.ui.slices = chop(ChopMode::Threshold, 40, 20000, 200000, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_slice = 2; s.ui.chop_zoom = 45; s.ui.chop_focus = 1; s.ui.chop_fine = true;
         s.project.samples.edit(4).frames = s.sample.frames;
         s.ui.shift = true; s.ui.shift_used = true;
     }},
    {"chopfine", [](Shell&, Snapshot& s) { // K1 touched, zoomed in at the slice's start: the wheel's handle drawn wider
         s.ui.page = PageId::Chop; s.ui.track = 3; s.sample = break_sample(); s.ui.chop_sample = 4;
         s.project.samples.edit(4).frames = s.sample.frames;
         s.ui.slices = chop(ChopMode::Threshold, 40, 20000, 200000, s.sample.frames, s.sample.hits, s.sample.hit_count, 920);
         s.ui.chop_slice = 2; s.ui.chop_zoom = 30; s.ui.chop_focus = 0; s.ui.chop_fine = true; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"levels", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Pads; s.ui.levels_held = true; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& t = s.project.tracks[3]; t.levels = true; t.levels_pad = 1; t.last_pad = 1;
         t.levels_kind = uint8_t(LevelsKind::Velocity); t.levels_ends[unsigned(LevelsKind::Velocity)] = {40, 127}; // sixteen levels from 40
         s.sample.frames = 26460;
         s.ui.levels_hit = 10; s.ui.levels_value = level_velocity(10);
     }},
    {"inputconfig", [](Shell&, Snapshot& s) { // Shift + Sample: Record before a take, its sockets (R8-A); the mic, monitored: the speaker goes quiet
         s.ui.page = PageId::Record; s.ui.track = 3; s.take.level = 0.12f;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Mic; in.threshold = -24; in.monitor = Monitor::On; in.length = rec_seq;
         s.monitoring = true; s.speaker_quieted = true;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"inputusb", [](Shell&, Snapshot& s) { // USB-C L, waiting for the computer; Knob FX on the input (Shift + B2)
         s.project.knob_fx.on = true; load_knob(s.project.knob_fx, 0);
         s.ui.page = PageId::Record; s.ui.track = 3; s.take.level = 0.0f;
         auto& in = s.ui.settings.input;
         in.source = InputSource::UsbL; in.threshold = InputConfig::threshold_min; in.monitor = Monitor::Off; in.fx = true; in.gain = 6;
         s.usb_state = uint8_t(UsbStreamState::Waiting);
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"stageaudioinput", [](Shell&, Snapshot& s) { audio_scene(s, false); on_stage(s, 12, 1, 0); }}, // freeze plan F3: INPUT, A1 empty
    {"stageaudioarmed", [](Shell&, Snapshot& s) { // Seq Record pressed: Play records; the mic heard, the speaker quiet
         audio_scene(s, false); on_stage(s, 12, 1, 0);
         s.ui.rec_armed = true; s.speaker_quieted = true; s.take.left = 0.4f; s.take.right = 0.36f;
     }},
    {"stageaudioarmedtake", [](Shell&, Snapshot& s) { // Seq Record pressed on A1, which has a take: the pill says the new one replaces it
         audio_scene(s, true); on_stage(s, 12, 1, 0);
         s.ui.rec_armed = true; s.take.left = 0.4f; s.take.right = 0.36f;
     }},
    {"stageaudiorec", [](Shell&, Snapshot& s) { // recording A1, two bars set on Patterns K1, in its second bar
         audio_scene(s, false); on_stage(s, 12, 1, 0);
         s.pattern.free = false; s.pattern.length = 2 * s.project.bar_ticks();
         s.sketches[12][0].length = s.pattern.length;
         s.ui.recording = true; s.ui.audio_rec_track = 12; s.ui.audio_rec_running = true; s.speaker_quieted = true;
         s.playing = true; s.position = 4800; s.take.left = 0.5f; s.take.right = 0.45f;
     }},
    {"stageaudiofree", [](Shell&, Snapshot& s) { // D13-B: recording A1, empty and Free: grown to 4 bars, in its third
         audio_scene(s, false); on_stage(s, 12, 1, 0);
         s.pattern.free = false; s.pattern.length = 4 * s.project.bar_ticks();
         s.sketches[12][0].length = s.pattern.length;
         s.ui.free_growing = true;
         s.ui.recording = true; s.ui.audio_rec_track = 12; s.ui.audio_rec_running = true; s.speaker_quieted = true;
         s.playing = true; s.position = 2 * s.project.bar_ticks() + 2900; s.take.left = 0.5f; s.take.right = 0.45f;
     }},
    {"stageaudioagain", [](Shell&, Snapshot& s) { // recording over A1's take: the old one dim under the new
         audio_scene(s, true); on_stage(s, 12, 1, 0);
         s.ui.recording = true; s.ui.audio_rec_track = 12; s.ui.audio_rec_running = true; s.speaker_quieted = true;
         s.playing = true; s.position = 2300; s.take.left = 0.5f; s.take.right = 0.45f;
     }},
    {"stageaudioclip", [](Shell&, Snapshot& s) { // A1's take playing; its start trimmed and faded in
         audio_scene(s, true); on_stage(s, 12, 0, 0);
         auto& r = s.pattern.audio;
         r.gain = 15; r.offset = 3175; r.frames -= 3175; r.fade_in = 1323; r.fade_out = 6615;
         s.sketches[12][0].audio = r;
         s.playing = true; s.position = 2900;
     }},
    {"stageaudiowarp", [](Shell&, Snapshot& s) { // A1's take fitted to the tempo, kept at its pitch
         audio_scene(s, true); on_stage(s, 12, 0, 2);
         s.pattern.audio.warp = true; s.pattern.audio.tempo = 1080; // recorded at 108 BPM
         s.sketches[12][0].audio = s.pattern.audio;
     }},
    {"stageaudiofades", [](Shell&, Snapshot& s) {
         audio_scene(s, true); on_stage(s, 12, 0, 1);
         s.pattern.audio.fade_in = 8820; s.pattern.audio.fade_out = 22050;
         s.sketches[12][0].audio = s.pattern.audio;
     }},
    {"songaudio", [](Shell&, Snapshot& s) { audio_scene(s, true); s.ui.page = PageId::Song; s.ui.song_cursor = 24; s.ui.song_view = 16; }},
    {"record", [](Shell&, Snapshot& s) { // a take onto B01 with three pads cut from it
         s.ui.page = PageId::Record; s.ui.track = 3; s.playing = true;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Rear; in.length = 2 + 3; in.gain = 6; // 4 bars
         s.ui.rec_pad = 16; s.ui.rec_track = 3; s.ui.rec_slot = 5;
         s.take.state = uint8_t(TakeRecorder::State::Recording); s.take.length = 4 * 88200; s.take.frames = 88200 + 50000;
         s.take.level = 0.5f;
         s.ui.rec_chops = 3;
         s.ui.rec_chop_pad = {17, 18, 19}; s.ui.rec_chop_at = {22050, 66150, 110250};
         for (unsigned c = 0; c < 128 * s.take.frames / s.take.length; ++c)
             s.take.peaks[c] = uint8_t(std::clamp((c % 22 < 3 ? 0.9 : 0.55) * (0.8 + 0.2 * std::sin(c * 0.9)) * (c < 4 ? 0.1 : 1.0), 0.0, 1.0) * 255);
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"record_notes_ready", [](Shell&, Snapshot& s) { note_take_scene(s, 0); }},    // a plug-in's: before a take, as a kit's
    {"record_notes_shift", [](Shell&, Snapshot& s) { note_take_scene(s, 0); s.ui.shift = true; }}, // NOTES, KNOB FX, GAIN
    {"record_notes_settings", [](Shell&, Snapshot& s) { note_take_scene(s, 1); s.ui.turning = 0; s.ui.turned_at = s.now; }}, // Shift + B1
    {"record_notes_voice", [](Shell&, Snapshot& s) { note_take_scene(s, 1); s.ui.settings.input.notes.sound = NoteSound::Voice; }}, // always Mono
    {"record_live", [](Shell&, Snapshot& s) { note_take_scene(s, 0); s.ui.live = true; s.ui.shift = true; s.ui.live_key = 52; s.ui.live_off = 12; s.ui.live_last = {52, 50, 47, 45, 43, 40, 45, 47}; }},
    {"record_live_keys", [](Shell&, Snapshot& s) { note_take_scene(s, 2); s.ui.live = true; s.ui.live_key = -1; s.ui.live_last = {52, 50, 47, -1, -1, -1, -1, -1}; }},
    {"record_notes_piano", [](Shell&, Snapshot& s) { note_take_scene(s, 1); s.ui.settings.input.notes.sound = NoteSound::Piano; }}, // BENDS always Off
    {"record_notes_take", [](Shell&, Snapshot& s) { // a take running
         note_take_scene(s, 0);
         s.ui.note_state = 1; s.playing = true;
         s.take.state = uint8_t(TakeRecorder::State::Recording); s.take.length = 4 * 88200; s.take.frames = 211000; s.take.level = 0.3f;
         for (unsigned c = 0; c < 128 * s.take.frames / s.take.length; ++c) s.take.peaks[c] = uint8_t(255 * std::exp(-double(c % 16) / 9));
     }},
    {"record_notes_poly", [](Shell&, Snapshot& s) { // after it: chords, the faint ones left out
         note_take_scene(s, 2);
         s.ui.note_state = 3;
         static const std::vector<std::vector<int>> chords {{40, 47, 52, 55, 59, 64}, {48, 52, 55, 60, 64}, {43, 47, 50, 55, 59, 67}, {50, 57, 62, 66}};
         auto drawn = std::make_shared<NotePicture>();
         drawn->clip.length = 4 * 3840;
         auto note = [](uint32_t tick, uint32_t length, int key) { Event e; e.tick = tick; e.length = length; e.key = uint8_t(key); return e; };
         for (unsigned n = 0; n < 8; ++n) for (int key : chords[n / 2]) drawn->clip.add(note(n * 1920, 1800, key));
         drawn->left_out = {note(460, 460, 68), note(4150, 900, 67), note(7990, 600, 62), note(11980, 900, 45), note(13820, 760, 69)};
         for (unsigned c = 0; c < 128; ++c) drawn->wave[c] = uint8_t(255 * std::exp(-double(c % 16) / 9));
         s.note_picture = drawn;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"record_notes_off", [](Shell&, Snapshot& s) { note_bend_scene(s, NoteBends::Off); }}, // one phrase, its third note bent up and back,
    {"record_notes_steps", [](Shell&, Snapshot& s) { note_bend_scene(s, NoteBends::Steps); }}, // its fourth with vibrato
    {"record_notes_bend", [](Shell&, Snapshot& s) { note_bend_scene(s, NoteBends::Bend); }},
    {"record_notes_faint", [](Shell&, Snapshot& s) { // a take with nothing strong enough: all of it left out, SENSITIVITY in hand
        note_bend_scene(s, NoteBends::Off);
        auto drawn = std::make_shared<NotePicture>(*s.note_picture);
        drawn->left_out = std::move(drawn->clip.events);
        drawn->clip.events.clear();
        s.note_picture = drawn;
        s.ui.settings.input.notes.sensitivity = 0;
        s.ui.turning = 0;
    }},
    {"recordtrack", [](Shell&, Snapshot& s) { // sampling track 1's PROPHET after its effects: the pads play it, the take ends on its own
         s.ui.page = PageId::Record; s.ui.track = 3;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Track; in.track = 0; in.post = true; in.length = rec_free; in.threshold = -48; in.monitor = Monitor::Auto;
         s.monitoring = true;
         s.ui.rec_pad = 4; s.ui.rec_track = 3; s.ui.rec_slot = 5;
         s.take.state = uint8_t(TakeRecorder::State::Recording); s.take.length = TakeRecorder::max_frames; s.take.frames = 3 * 44100;
         s.take.level = 0.42f;
         for (unsigned c = 0; c < 128 * s.take.frames / s.take.length; ++c)
             s.take.peaks[c] = uint8_t(std::clamp((0.35 + 0.5 * std::fabs(std::sin(c * 0.7))) * (c < 1 ? 0.2 : 1.0), 0.0, 1.0) * 255);
         s.ui.held_pads = 1u << 5 | 1u << 9;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"inputtrack", [](Shell&, Snapshot& s) { // a track as the source, before its effects
         s.ui.page = PageId::Record; s.ui.track = 3; s.take.level = 0.2f;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Track; in.track = 0; in.post = false; in.monitor = Monitor::On;
         s.monitoring = true;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"recordseq", [](Shell&, Snapshot& s) { // Rec length Seq while playing: the take waits for the pattern to come round
         s.ui.page = PageId::Record; s.ui.track = 3; s.playing = true;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Resample; in.length = rec_seq; in.threshold = InputConfig::threshold_min;
         s.ui.rec_pad = 2; s.ui.rec_track = 3; s.ui.rec_slot = 5;
         s.take.state = uint8_t(TakeRecorder::State::Cued); s.take.level = 0.3f;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"recordsource", [](Shell&, Snapshot& s) { // a take on B01 kept; K1 SOURCE turning to the mic: the sockets for a moment (R8-A)
         s.ui.page = PageId::Record; s.ui.track = 3;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Mic; in.length = 2 + 3; in.threshold = -30; in.monitor = Monitor::Auto;
         s.ui.rec_pad = 16; s.ui.rec_track = 3; s.ui.rec_slot = 5; s.take.level = 0.2f;
         s.ui.turning = 0; s.ui.turned_at = s.now; s.ui.last_pot_page = PageId::Record;
     }},
    {"resample", [](Shell&, Snapshot& s) { // Shift + Pad 11: the pad to render onto
         s.ui.page = PageId::Pads; s.ui.track = 3; s.ui.resample_pick = true;
     }},
    {"resampling", [](Shell&, Snapshot& s) { // the render playing, on Patterns
         s.ui.page = PageId::Patterns; s.ui.track = 3; s.playing = true; s.ui.rendering = 1; s.render_frames = 44100 * 3 + 2000;
         s.render_state = uint8_t(Bounce::State::Running); job_said(s, "Resample");
     }},
    {"songexport", [](Shell&, Snapshot& s) { // Song, B1: Export
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 0; s.ui.song_export = true;
         Clip clip; clip.track = 2; clip.pattern = 0; clip.bar = 0; clip.bars = 16;
         s.project.song.place(clip);
     }},
    {"songstems", [](Shell&, Snapshot& s) { // roadmap P4: Export with the wheel on STEMS
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 0; s.ui.song_export = true; s.ui.export_kind = 3;
         Clip clip; clip.track = 2; clip.pattern = 0; clip.bar = 0; clip.bars = 16;
         s.project.song.place(clip);
     }},
    {"songmidifile", [](Shell&, Snapshot& s) { // roadmap P4: Export with the wheel on MIDI FILE, no song: the patterns
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 0; s.ui.song_export = true; s.ui.export_kind = 4;
     }},
    {"songmpc3", [](Shell&, Snapshot& s) { // Export with the wheel on MPC 3: a project for MPC One and up
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 0; s.ui.song_export = true; s.ui.export_kind = 5;
         Clip clip; clip.track = 2; clip.pattern = 0; clip.bar = 0; clip.bars = 16;
         s.project.song.place(clip);
     }},
    {"mpc3name", [](Shell&, Snapshot& s) { // Export on MPC 3, B2: the project's name
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.export_kind = 5;
         s.ui.name.start(NameTarget::Mixdown, "Project 1", 31, false);
     }},
    {"songlive", [](Shell&, Snapshot& s) { // Export with the wheel on LIVE SET: an Ableton Live Set
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 0; s.ui.song_export = true; s.ui.export_kind = export_kinds::live;
         Clip clip; clip.track = 2; clip.pattern = 0; clip.bar = 0; clip.bars = 16;
         s.project.song.place(clip);
     }},
    {"mixdownname", [](Shell&, Snapshot& s) { // Export, B2: the mixdown's name
         s.ui.page = PageId::Song; s.ui.track = 2;
         s.ui.name.start(NameTarget::Mixdown, "Project 1", 31, false);
     }},
    {"project", [](Shell&, Snapshot& s) { // Shift + Pad 16: SAVE, OPEN, NEW
         s.ui.page = PageId::Project; s.playing = true;
         preview_projects(s);
     }},
    {"projectlist", [](Shell&, Snapshot& s) { // OPEN: the list, the open project in hand
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 3;
         preview_projects(s);
     }},
    {"projectlistshift", [](Shell&, Snapshot& s) { // Shift held on the list: B2 FIND (issue 94)
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 3; s.ui.shift = true; s.ui.shift_used = true;
         preview_projects(s);
     }},
    {"projectlisttop", [](Shell&, Snapshot& s) { // issue 182: STARRED and RECENT lead, two projects starred
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 1;
         preview_project_lists(s);
     }},
    {"projectstar", [](Shell&, Snapshot& s) { // Shift held on a starred project: B3 STAR, lit
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 6; s.ui.shift = true; s.ui.shift_used = true;
         preview_project_lists(s);
     }},
    {"projectrecent", [](Shell&, Snapshot& s) { // RECENT opened: newest first, each with its folder
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 2;
         preview_project_lists(s);
         auto& v = s.projects;
         s.project_folder = v.folder = recent_projects;
         v.entries.erase(v.entries.begin(), v.entries.begin() + 4);
         v.entries.insert(v.entries.begin() + 1, {ProjectEntry::Kind::Project, "Night Drive", v.root + "/Songs/Night Drive.mldp", 9, 1180, 0, 9});
         s.ui.project_rows = uint16_t(project_rows(v.entries.size()));
     }},
    {"projectfind", [](Shell&, Snapshot& s) { // FIND, "DR" typed: what is found beside the pads
         s.ui.page = PageId::Project; s.ui.project_list = true; s.ui.project_cursor = 3;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectFind, "DR", NameEntry::capacity - 1, true);
         s.find_rows = {{"Drive home", "Live", 0, 2}, {"DRIVER 2", "", 0, 2}, {"Dry drums", "Beats", 0, 2}, {"Night Drive", "", 6, 2}, {"Late night drum study", "Songs/2026", 11, 2}};
         s.ui.find.count = 7; s.ui.find.cursor = 3;
     }},
    {"projectfindtyping", [](Shell&, Snapshot& s) { // the 7 just tapped on FIND's narrow keys
         s.ui.page = PageId::Project; s.ui.project_list = true; s.ui.project_cursor = 3;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectFind, "DR", NameEntry::capacity - 1, true);
         s.ui.name.last_pad = 4; s.ui.name.last_at = s.now;
         s.find_rows = {{"Drive home", "Live", 0, 2}, {"DRIVER 2", "", 0, 2}, {"Dry drums", "Beats", 0, 2}, {"Night Drive", "", 6, 2}, {"Late night drum study", "Songs/2026", 11, 2}};
         s.ui.find.count = 7; s.ui.find.cursor = 3;
     }},
    {"nameword", [](Shell&, Snapshot& s) { // a word read from its taps, the next ones on K1 and pads 1 and 3
         s.ui.page = PageId::Project; s.playing = true;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectSave, "Dusty ", sizeof(s.project.name) - 1, false);
         NameTyper typer;
         for (unsigned pad : {14u, 4u, 5u, 10u}) typer.press(s.ui.name, pad, s.now); // 3 7 8 6: Drum
         s.name_choices = typer.choices;
         for (auto& w : s.name_choices) for (size_t n = 1; n < w.size(); ++n) w[n] = NameEntry::lower_of(w[n]);
     }},
    {"nameabc", [](Shell&, Snapshot& s) { // T9 off: the 2 tapped twice, its B still open to a third
         s.ui.page = PageId::Project; s.playing = true;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectSave, "Wu", sizeof(s.project.name) - 1, false);
         NameTyper typer;
         for (unsigned pad : {NameEntry::mode_pad, 13u, 13u}) typer.press(s.ui.name, pad, s.now);
     }},
    {"projectfindnone", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.project_list = true; s.ui.project_cursor = 3;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectFind, "ZEBRA", NameEntry::capacity - 1, true);
     }},
    {"saveas", [](Shell&, Snapshot& s) { // SAVE AS, its folder on K3 (issue 168)
         s.ui.page = PageId::Project;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectSaveAs, "Project 1", sizeof(s.project.name) - 1, false);
         s.save_folders.offer(s.ui.name, s.projects.folders, "Songs/2026");
     }},
    {"saveasnewfolder", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectSaveAs, "Project 1", sizeof(s.project.name) - 1, false);
         s.save_folders.offer(s.ui.name, s.projects.folders, "");
         s.ui.name.folder = uint16_t(s.ui.name.folder_count() - 1);
     }},
    {"filesheet", [](Shell&, Snapshot& s) { // Push on the open project: its jobs as cards, SAVE lit
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 3; s.ui.sheet_open = true;
         preview_projects(s);
     }},
    {"filesheetscroll", [](Shell&, Snapshot& s) { // turned to the last card: the rows scrolled, DELETE in hand
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 3; s.ui.sheet_open = true;
         s.ui.sheet_row = 8; // REVERT on the sheet too: the preview's project has changes
         preview_projects(s);
     }},
    {"askdelete", [](Shell&, Snapshot& s) { // DELETE pushed, or Erase on the row: undo can't bring the file back, so it asks
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 4; s.ui.sheet_open = true;
         preview_projects(s);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", "Project 2");
         s.ui.ask = UiState::Ask::DeleteProject;
     }},
    {"askreplace", [](Shell&, Snapshot& s) { // issue 183: SAVE AS under a name another project has
         s.ui.page = PageId::Project;
         preview_projects(s);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", "Project 2");
         s.ui.ask = UiState::Ask::ReplaceProject;
     }},
    {"asksaveover", [](Shell&, Snapshot& s) { // the open project's own name
         s.ui.page = PageId::Project;
         preview_projects(s);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", "Project 1");
         s.ui.ask = UiState::Ask::ReplaceProject; s.ui.ask_target = 1;
     }},
    // Issue 18: Settings > SEQ > Autosave Off. B1 SAVE to the project's file; its sheet's REVERT asking first;
    // another project's LOAD saying the changes are lost, and asking; Exit leaving them behind.
    {"projectshift", [](Shell&, Snapshot& s) { // Shift held: B1 SAVE AS, B2 AUTOSAVE on or off
         s.ui.page = PageId::Project; s.ui.shift = true; s.ui.shift_used = true;
         preview_projects(s);
     }},
    {"projectsave", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.settings.autosave = false;
         preview_projects(s);
     }},
    {"filesheetrevert", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.settings.autosave = false; s.ui.project_list = true; s.ui.project_cursor = 3;
         s.ui.sheet_open = true; s.ui.sheet_row = 1;
         preview_projects(s);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", "Project 1"); // the open one (preview_projects)
         s.ui.ask = UiState::Ask::RevertProject;
     }},
    {"loadlost", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.settings.autosave = false; s.ui.project_list = true; s.ui.project_cursor = 4; s.ui.sheet_open = true;
         preview_projects(s);
     }},
    {"loadlostask", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.settings.autosave = false; s.ui.project_list = true; s.ui.project_cursor = 4; s.ui.sheet_open = true;
         preview_projects(s);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", "Project 2");
         s.ui.ask = UiState::Ask::LoadLoses; s.ui.ask_target = 3;
     }},
    {"exitunsaved", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Stage; s.ui.exit_open = true; s.ui.exit_pick = 1; s.ui.settings.autosave = false; s.dirty = true;
         s.projects.root = "/media/card/Melodee/Projects"; s.project_path = "/media/card/Melodee/Projects/Song.mldp";
     }},
    // Parity phase 10: another project's sheet with Load kit, New project asking first.
    {"loadkit", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.project_list = true; s.ui.project_cursor = 4; s.ui.sheet_open = true; s.ui.sheet_row = 1;
         preview_projects(s);
     }},
    // Parity phase 10b: SD card access, its row on Project, then the card on a computer, ejected, held, and none to lend.
    {"cardrow", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.project_list = true; s.ui.project_cursor = 0;
         preview_projects(s);
     }},
    {"cardaccess", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::CardAccess; s.ui.card.state = 2; s.ui.card.connected = true;
     }},
    {"cardejected", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::CardAccess; s.ui.card.state = 2; s.ui.card.connected = true; s.ui.card.ejected = true;
     }},
    {"cardlocked", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::CardAccess; s.ui.card.state = 2; s.ui.card.connected = true; s.ui.card.locked = true;
         s.ui.ask = UiState::Ask::TakeCardBack;
     }},
    {"cardnocomputer", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::CardAccess; s.ui.card.state = 2; s.playing = true;
     }},
    {"cardnone", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::CardAccess; s.ui.card.note = CardNote::NoCard;
     }},
    {"cardcamera", [](Shell&, Snapshot& s) { // not lent: a computer shows Screen Mirror's camera, which the drive would unplug
         s.ui.page = PageId::CardAccess; s.ui.card.note = CardNote::Camera;
     }},
    {"newproject", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.project_cursor = 0; s.ui.ask = UiState::Ask::NewProject; s.ui.ask_target = 1;
         preview_projects(s);
     }},
    {"movefolder", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_list = true; s.ui.project_cursor = 3; s.ui.move_open = true; s.ui.move_cursor = 1;
         preview_projects(s);
     }},
    {"tempolongkey", [](Shell&, Snapshot& s) { // a long key and a long project name: the name gives way (D3)
         s.ui.page = PageId::Tempo; s.project.root = 6; s.project.scale = 22; // F# 8-TONE SPAN
         std::snprintf(s.project.name, sizeof(s.project.name), "%s", "Late Night Session Nine");
     }},
    {"tempo", [](Shell&, Snapshot& s) { s.ui.page = PageId::Tempo; s.playing = true; s.ticks = ticks_per_quarter; s.ui.settings.click = 1; s.project.swing = 54; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"captured", [](Shell&, Snapshot& s) { // Shift + Seq Record on Patterns (capture C): P3 took the last bars, the undo keys a moment
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.playing = true;
         s.ui.captured_pattern = 2; s.ui.captured_at = s.now;
     }},
    {"capturedmany", [](Shell&, Snapshot& s) { // roadmap P5: three tracks played in the phrase, each into its next empty pattern
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.playing = true;
         s.ui.captured_pattern = 2; s.ui.captured_tracks = 3; s.ui.captured_at = s.now;
     }},
    {"padfx", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::PadFx; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& t = s.project.tracks[3];
         t.last_pad = 1;
         auto& chain = t.pad_fx.at[1];
         const EffectKind kinds[] {EffectKind::Transient, EffectKind::Drive};
         for (unsigned k = 0; k < 2; ++k) {
             chain.slots[k].kind = uint8_t(kinds[k]);
             const auto& info = effect_info(kinds[k]);
             for (unsigned q = 0; q < effect_params; ++q) chain.slots[k].params[q] = info.params[q].label ? info.params[q].initial : 0;
         }
         chain.slots[0].params[1] = -20;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    // Parity phase 7: Knob FX, the master compressor, the picker's new effects.
    {"knobfx", [](Shell&, Snapshot& s) { // a kit: Ensemble on three pads of bank A, the fader 40 % of the way from A to B
         s.ui.page = PageId::KnobFx; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& k = s.project.knob_fx;
         load_knob(k, 19); k.on = true;
         for (unsigned pad : {0u, 1u, 4u}) k.set_pad(3, pad, true);
         knob_settings(k, {0.2f, 0.35f, 0.6f}, {0.7f, 0.9f, 0.15f}, 51);
         s.ui.knob_cursor = 19; s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"knobfxpageshift", [](Shell&, Snapshot& s) { // and Shift held: B2 ALL, every pad
         s.ui.page = PageId::KnobFx; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& k = s.project.knob_fx;
         load_knob(k, 19); k.on = true;
         for (unsigned pad : {0u, 1u, 4u}) k.set_pad(3, pad, true);
         knob_settings(k, {0.2f, 0.35f, 0.6f}, {0.7f, 0.9f, 0.15f}, 51);
         s.ui.knob_cursor = 19; s.ui.shift = true;
     }},
    {"knobfxb", [](Shell&, Snapshot& s) { // B in hand, at B; the wheel turned to another effect, Push to load it
         s.ui.page = PageId::KnobFx; s.ui.track = 3; s.sample = break_sample();
         auto& k = s.project.knob_fx;
         load_knob(k, 19); k.on = true;
         knob_settings(k, {0.2f, 0.35f, 0.6f}, {0.7f, 0.9f, 0.15f}, 127);
         k.editing = 1;
         s.ui.knob_cursor = 22;
     }},
    {"knobfxtracks", [](Shell&, Snapshot& s) { // a synth track: Delay on three tracks
         s.ui.page = PageId::KnobFx; s.ui.track = 2; s.playing = true;
         auto& k = s.project.knob_fx;
         load_knob(k, 0); k.on = true;
         for (unsigned t : {0u, 2u, 5u}) k.set_track(t, true);
         s.ui.knob_cursor = 0;
     }},
    {"knobfxbypass", [](Shell&, Snapshot& s) { // bypassed, on every track
         s.ui.page = PageId::KnobFx; s.ui.track = 0; s.playing = true;
         auto& k = s.project.knob_fx;
         load_knob(k, 7); k.on = true; k.bypass = true; k.tracks = 0xffff;
         s.ui.knob_cursor = 7;
     }},
    {"knobfxstage", [](Shell&, Snapshot& s) { // the mode on away from its page: the pots are Amp Sim's
         s.ui.page = PageId::Stage; s.ui.track = 0; s.playing = true;
         auto& k = s.project.knob_fx;
         load_knob(k, 16); k.on = true; k.set_track(0, true);
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"knobfxshift", [](Shell&, Snapshot& s) { // and Shift held: its second row (bass, mid, treble)
         s.ui.page = PageId::Stage; s.ui.track = 0; s.ui.shift = true;
         auto& k = s.project.knob_fx;
         load_knob(k, 16); k.on = true; k.set_track(0, true);
     }},
    {"compressor", [](Shell&, Snapshot& s) { // Shift + Pad 5: engaged, Color on, taking 4.5 dB off
         s.ui.page = PageId::Compressor; s.playing = true;
         auto& c = s.project.compressor;
         c.on = true; c.color = true; c.amount = 60; c.attack = 25; c.release = 40; c.boost = 3;
         s.compression = 4.5f; s.ui.turning = 2; s.ui.turned_at = s.now;
         for (unsigned n = 0; n < comp_columns; ++n) { // a busy mix: beats over a held bed
             unsigned beat = n % 15;
             s.comp_trail[n] = {-14.0f + 9.0f * std::exp(-float(beat) / 3) + 1.5f * std::sin(float(n) * 0.7f),
                                1.5f + 3.5f * std::exp(-float(beat) / 4)};
         }
         kick_bar(s, 0.4f, 5.0f);
     }},
    {"compressorside", [](Shell&, Snapshot& s) { // Sidechain: track 4 (a kit) keys it whole, the tracks on the pads, track 1 selected
         s.ui.page = PageId::Compressor; s.playing = true; s.ui.track = 0;
         auto& c = s.project.compressor;
         c.on = true; c.color = true; c.sidechain = true; c.key = 3; c.amount = 55; c.attack = 5; c.release = 60;
         s.project.tracks[3].set_name("ACOUSTIC DRUM KITS"); // a long name, as the device's own
         s.compression = 7.0f;
         kick_trail(s);
         kick_bar(s, 0.62f, 9.0f);
     }},
    {"compressoroff", [](Shell&, Snapshot& s) { // bypassed: BYPASSED beside the page name, B3 lit, the curve grey
         s.ui.page = PageId::Compressor; s.playing = true;
         s.project.compressor.amount = 60;
     }},
    {"compressorsideoff", [](Shell&, Snapshot& s) { // the most the header holds: bypassed, Sidechain on a kit pad, Color
         s.ui.page = PageId::Compressor; s.playing = true; s.ui.track = 0;
         auto& c = s.project.compressor;
         c.on = false; c.color = true; c.sidechain = true; c.key = 3; c.key_pad = 1; c.amount = 60;
         s.ui.comp_pads = true; s.ui.comp_bank = 0;
     }},
    {"compressorkick", [](Shell&, Snapshot& s) { // Sidechain on the kit's A01 Kick alone: its pads, bank A
         s.ui.page = PageId::Compressor; s.playing = true; s.ui.track = 0;
         auto& c = s.project.compressor;
         c.on = true; c.sidechain = true; c.key = 3; c.key_pad = 0; c.amount = 60; c.attack = 5; c.release = 70;
         s.ui.comp_pads = true; s.ui.comp_bank = 0;
         kick_trail(s);
         kick_bar(s, 0.85f, 11.0f);
     }},
    {"pickerdirt", [](Shell&, Snapshot& s) { // the picker on Dirt: Amp sim, Tube drive, Soft clipper, Vintage, Vinyl, Tape emulator
         s.ui.page = PageId::Rack; s.ui.track = 2; s.ui.fx_cursor[2] = 2; s.playing = true;
         s.ui.picker_open = true; s.ui.picker_items = true; s.ui.picker_family = uint8_t(Family::Dirt); s.ui.picker_item = 8;
     }},
    {"rackspring", [](Shell&, Snapshot& s) { // Spring and Pumper in a track's chain; Shift + K turns the second row
         s.ui.page = PageId::Rack; s.ui.track = 2; s.ui.fx_cursor[2] = 0; s.playing = true;
         auto& chain = s.project.tracks[2].fx;
         const EffectKind kinds[] {EffectKind::Spring, EffectKind::Pumper};
         for (unsigned k = 0; k < 2; ++k) {
             chain.slots[k].kind = uint8_t(kinds[k]);
             const auto& info = effect_info(kinds[k]);
             for (unsigned q = 0; q < effect_params; ++q) chain.slots[k].params[q] = info.params[q].label ? info.params[q].initial : 0;
         }
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"settings", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.playing = true; s.ui.settings_door = 4; }}, // the doors, AUDIO in hand
    {"settingspads", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 0; s.ui.settings_cursor = Settings::PadResponse; }},
    {"settingslights", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 0; s.ui.settings_cursor = Settings::PadFade; }},
    {"settingsslicefade", [](Shell&, Snapshot& s) { // PADS on Slice fade, set to 10 ms
         s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 0; s.ui.settings_cursor = Settings::SliceFade; s.ui.settings.slice_fade = 2;
     }},
    {"settingsseq", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 1; s.ui.settings_cursor = Settings::RecQuantize; s.ui.settings.seq_follow = 1; }},
    {"settingsmetronome", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 1; s.ui.settings_cursor = Settings::MetronomeSound; s.ui.settings.click_sound = 4; }},
    {"settingsscreen", [](Shell&, Snapshot& s) { s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Palette; }},
    // Push on Palette / Font: the cards, the screen in the one lit (DAY; Melodee Pixel).
    {"settingspalette", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Palette;
         s.ui.settings_look = true; s.ui.settings.palette = 1;
     }},
    {"settingslcd", [](Shell&, Snapshot& s) { // LCD: no colour, Melodee Pixel
         s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Palette;
         s.ui.settings_look = true; s.ui.settings.palette = uint8_t(ui::palettes.size() - 1);
     }},
    {"settingsfont", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Font;
         s.ui.settings_look = true; s.ui.settings.font = 6;
     }},
    {"settingsaudio", [](Shell&, Snapshot& s) { // AUDIO's rows, 48 kHz with a dropout
        s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 4; s.ui.settings_cursor = Settings::AudioBuffer;
        s.ui.settings.audio_rate = 48000; s.ui.settings.audio_periods = 4;
        s.audio_rate = 48000; s.audio_periods = 4; s.audio_xruns = 1;
        s.machine.render_load = 0.47f; // the blocks' share of their time, beside the dropout (roadmap P2)
        s.machine.pdc_frames = 152;    // a 44.1 kHz plug-in effect's converter held back (roadmap P4)
    }},
    {"settingssampling", [](Shell&, Snapshot& s) { // the sampling rows: how Audio Recall cuts, when a take ends on its own
        s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 5; s.ui.settings_cursor = Settings::RecallLength;
    }},
    {"settingsmirror", [](Shell&, Snapshot& s) { // SCREEN's rows with Screen Mirror on at 1280 x 960, 60 fps, a computer showing it
        s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::MirrorSize;
        s.ui.settings.mirror = true; s.ui.settings.mirror_size = 3; s.ui.settings.mirror_fps = 60;
        s.mirror_state = uint8_t(MirrorState::Streaming); s.mirror_width = 1280; s.mirror_height = 960;
    }},
    {"settingsmirrornetwork", [](Shell&, Snapshot& s) { // firmware 1.4: no webcam, the stream over the network, a browser showing it
        s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Mirror;
        s.ui.settings.mirror = true; s.ui.settings.mirror_size = 1; s.ui.settings.mirror_fps = 60;
        s.mirror_state = uint8_t(MirrorState::Streaming); s.mirror_width = 640; s.mirror_height = 480; s.mirror_network = true;
    }},
    {"settingsmirrorheld", [](Shell&, Snapshot& s) { // turned off while a computer shows it: it waits for the computer to close the camera
        s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 3; s.ui.settings_cursor = Settings::Mirror;
        s.ui.settings.mirror = false; s.ui.settings.mirror_size = 3;
        s.mirror_state = uint8_t(MirrorState::Streaming); s.mirror_width = 1280; s.mirror_height = 960; s.mirror_held = true;
    }},
    {"about", [](Shell&, Snapshot& s) { // System C: how the machine is doing, all well
         s.ui.page = PageId::System; s.playing = true;
         s.audio_rate = 48000; s.audio_periods = 3;
         auto& m = s.machine;
         m.cores = 4; m.core_load = {{38, 52, 30, 44}}; m.render_load = 0.31f;
         m.card = true; m.card_total = 31'900'000'000ull; m.card_free = 21'400'000'000ull;
         m.plugins = 3; m.plugins_load = 0.22f;
         m.usb_devices = 2; m.usb_device = "FM-1";
     }},
    {"abouttrouble", [](Shell&, Snapshot& s) { // a core near full, a dropout, the card late twice, no plug-ins
         s.ui.page = PageId::System; s.playing = true;
         s.audio_rate = 44100; s.audio_periods = 2; s.audio_xruns = 1;
         auto& m = s.machine;
         m.cores = 4; m.core_load = {{91, 64, 20, 12}}; m.render_load = 0.88f;
         m.card = true; m.card_total = 31'900'000'000ull; m.card_free = 640'000'000ull; m.stream_late = 2;
         m.usb_devices = 0;
     }},
    {"aboutsharing", [](Shell&, Snapshot& s) { // FILE SHARING in hand (step 8: from Settings > AUDIO), Minus / Plus turn it on
         s.ui.page = PageId::System; s.ui.system_cursor = 7; s.ui.settings.file_sharing = true;
         s.audio_rate = 48000; s.audio_periods = 3;
         auto& m = s.machine;
         m.cores = 4; m.core_load = {{38, 52, 30, 44}}; m.render_load = 0.31f;
         m.card = true; m.card_total = 31'900'000'000ull; m.card_free = 21'400'000'000ull;
     }},
    {"aboutnetwork", [](Shell&, Snapshot& s) { // a USB Ethernet adapter online, NETWORK in hand
         s.ui.page = PageId::System; s.ui.system_cursor = 6; s.ui.settings.usb_port = 1;
         s.audio_rate = 48000; s.audio_periods = 3;
         auto& m = s.machine;
         m.cores = 4; m.core_load = {{38, 52, 30, 44}}; m.render_load = 0.31f;
         m.card = true; m.card_total = 31'900'000'000ull; m.card_free = 21'400'000'000ull;
         m.usb_devices = 1; m.usb_device = "USB 10/100/1000 LAN";
         m.network = "192.168.1.42"; m.network_online = true;
     }},
    {"network", [](Shell&, Snapshot& s) { // where the web page is on the network, and its PIN
         s.ui.page = PageId::Network; s.ui.settings.usb_port = 1;
         s.machine.network = "192.168.1.42"; s.machine.network_online = true; s.machine.network_pin = "482915";
     }},
    {"networknone", [](Shell&, Snapshot& s) { // a USB host with no adapter on it
         s.ui.page = PageId::Network; s.ui.settings.usb_port = 1; s.machine.network = "No adapter";
     }},
    {"networktrust", [](Shell&, Snapshot& s) { // an iPhone in the hub that has not been told to trust the MPC
         s.ui.page = PageId::Network; s.ui.settings.usb_port = 1; s.machine.network = "Tap Trust on the iPhone";
     }},
    {"networkhotspot", [](Shell&, Snapshot& s) { // trusted, and its Personal Hotspot off
         s.ui.page = PageId::Network; s.ui.settings.usb_port = 1; s.machine.network = "Turn on Personal Hotspot";
     }},
    {"aboutiphone", [](Shell&, Snapshot& s) { // SYSTEM's row while the iPhone waits for Trust
         s.ui.page = PageId::System; s.ui.system_cursor = 6; s.ui.settings.usb_port = 1;
         s.audio_rate = 48000; s.audio_periods = 3;
         auto& m = s.machine;
         m.cores = 4; m.core_load = {{38, 52, 30, 44}}; m.render_load = 0.31f;
         m.card = true; m.card_total = 31'900'000'000ull; m.card_free = 21'400'000'000ull;
         m.usb_devices = 1; m.usb_device = "iPhone"; m.network = "Tap Trust on the iPhone";
     }},
    {"aboutcredits", [](Shell&, Snapshot& s) { s.ui.page = PageId::System; s.ui.system_view = 1; }},
    {"usbdevice", [](Shell&, Snapshot& s) { // A2: an FM-1 on the port, Both, its in gain up 6 dB
         s.ui.page = PageId::UsbDevice; s.ui.settings.usb_port = 1; s.ui.settings.use_usb_device("FM-1"); s.ui.settings.usb_dev_gain = 6;
         auto& m = s.machine;
         m.usb_cards = {"FM-1"}; m.usb_card_rate = 48000; m.usb_card_in = m.usb_card_out = true; m.usb_in_peak = 0.4f; m.usb_out_peak = 0.2f;
     }},
    // Round 2, pad-fx C: Low latched from the bar's start and Stutter held from its third beat, heard; an Echo kept
    // with the pattern on the fourth (quieter); the playhead between.
    {"punch", [](Shell& shell, Snapshot& s) {
         s.ui.page = PageId::Punch; s.ui.track = 2; s.playing = true; s.project.punch_target = 1;
         s.project.punch_bank = 0; // Melodee's first bank: Low latched, Stutter held
         s.ui.engaged[0] = {8, -1, true, 100}; s.ui.engaged[1] = {4, 4, false, 100}; s.ui.engaged_count = 2;
         s.ui.punch_slot = {{8, 4, -1, -1}}; s.ui.punch_selected = 4;
         s.ui.turning = 1; s.ui.turned_at = s.now;
         auto& pattern = shell.patterns().at[2][s.project.tracks[2].pattern];
         uint32_t bar = s.project.bar_ticks(), pass = std::max<uint32_t>(pattern.length, bar);
         pattern.punches = {{bar * 13 / 16, bar / 8, 14, 2, 100, 2, 1}};
         s.positions[2] = int(bar * 11 / 16); s.ticks = 4 * pass + uint32_t(s.positions[2]);
         s.ui.spans[0] = {4ull * pass, 0, 8, 2, 100, 2, 1, false};
         s.ui.spans[1] = {4ull * pass + bar * 10 / 16, 0, 4, 2, 100, 2, 1, false};
         s.ui.span_count = 2;
     }},
    {"punchkept", [](Shell& shell, Snapshot& s) { // stopped: what the pattern keeps, no playhead
         s.ui.page = PageId::Punch; s.ui.track = 2; s.project.punch_target = 1; s.project.punch_bank = 0;
         auto& pattern = shell.patterns().at[2][s.project.tracks[2].pattern];
         uint32_t bar = s.project.bar_ticks();
         pattern.punches = {{0, bar / 4, 1, 2, 100, 2, 1}, {bar / 2, bar / 8, 5, 2, 100, 2, 1}, {bar * 13 / 16, bar / 8, 14, 2, 100, 2, 1}};
     }},
    {"punchquantize", [](Shell&, Snapshot& s) { // Shift held: B3 QUANTIZE, its LED dark (punches start at once)
         s.ui.page = PageId::Punch; s.ui.track = 0; s.playing = true; s.project.punch_bank = 2; s.ui.shift = true;
         s.project.punch_quantize = false;
     }},
    {"punchfree", [](Shell&, Snapshot& s) { // quantize off on a track: the header's magnet says OFF beside its tag
         s.ui.page = PageId::Punch; s.ui.track = 2; s.playing = true; s.project.punch_target = 1; s.project.punch_bank = 0;
         s.project.punch_quantize = false;
     }},
    {"puncherase", [](Shell& shell, Snapshot& s) { // Erase held: the kept punches red, as Erase + pad takes them out
         s.ui.page = PageId::Punch; s.ui.track = 2; s.project.punch_target = 1; s.project.punch_bank = 0; s.ui.erase = true;
         auto& pattern = shell.patterns().at[2][s.project.tracks[2].pattern];
         uint32_t bar = s.project.bar_ticks();
         pattern.punches = {{0, bar / 4, 1, 2, 100, 2, 1}, {bar / 2, bar / 8, 5, 2, 100, 2, 1}, {bar * 13 / 16, bar / 8, 14, 2, 100, 2, 1}};
     }},
    // Parity phase 7b: the MPC's Pad FX, five engaged (the first bypassed), and Flex Beat.
    {"padfxmpc", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Punch; s.ui.track = 0; s.playing = true; s.project.punch_bank = 2; s.project.punch_target = 0;
         const int8_t kinds[] {int8_t(punch_mpc_first + 5), int8_t(punch_mpc_first + 1), int8_t(punch_mpc_first + 12),
                               int8_t(punch_mpc_first + 14), int8_t(punch_mpc_first + 9)};
         for (unsigned n = 0; n < 5; ++n) s.ui.engaged[n] = {kinds[n], int8_t(n == 4 ? 9 : -1), n == 1, 100};
         s.ui.engaged_count = 5;
         s.ui.punch_slot = {{kinds[1], kinds[2], kinds[3], kinds[4]}}; s.ui.punch_selected = kinds[4];
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"flexbeat", [](Shell&, Snapshot& s) { // Loop mode, Backspin playing, quantize on
         s.ui.page = PageId::FlexBeat; s.playing = true; s.project.flex.mode = 1; s.project.flex.mix = 80;
         s.flex_playing = 2; s.ui.flex_chosen = 2; s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    // Parity phase 8: the fader.
    {"fader", [](Shell&, Snapshot& s) { // Shift + Pad 9 on the kit (fader C): it follows K2's Filter, still to reach it (Pickup)
         s.ui.page = PageId::FaderPage; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& t = s.project.tracks[3];
         t.params[sampler::Filter] = 62;
         t.fader_learned = {FaderLearn::Lane, uint16_t(sampler::Filter), uint8_t(t.engine), 1};
         s.ui.fader = {100, false, 1};
     }},
    {"faderstock", [](Shell&, Snapshot& s) { // the wheel walked the kit's eight to Pad Pan on A09
         s.ui.page = PageId::FaderPage; s.ui.track = 3; s.sample = break_sample();
         auto& t = s.project.tracks[3];
         t.fader_target = uint8_t(FaderTarget::PadPan); t.pads[8].pan = -18;
     }},
    {"faderpin", [](Shell&, Snapshot& s) { // a synth's fader pinned to the chorus's mix, learned from Rack's K3
         s.ui.page = PageId::FaderPage; s.ui.track = 2;
         auto& t = s.project.tracks[2];
         t.fader_learned = {FaderLearn::Lane, uint16_t(motion_fx_param(0, 2)), uint8_t(t.engine), 2};
         t.fader_pin = true;
     }},
    {"fadersend", [](Shell&, Snapshot& s) { // the wheel walked a synth's own mix to Send B: its seven dots
         s.ui.page = PageId::FaderPage; s.ui.track = 2;
         auto& t = s.project.tracks[2];
         t.fader_target = uint8_t(FaderTarget::SendB); t.mix.sends[1] = 35;
     }},
    {"faderbend", [](Shell&, Snapshot& s) { // a plug-in track's fader on Pitch Bend, bent a little up
         s.ui.page = PageId::FaderPage; s.ui.track = 2;
         auto& t = s.project.tracks[2];
         t.fader_target = uint8_t(FaderTarget::PitchBend); t.bend = 20;
     }},
    {"fadersynth", [](Shell&, Snapshot& s) { // a synth track with its fader off
         s.ui.page = PageId::FaderPage; s.ui.track = 2;
         auto& t = s.project.tracks[2];
         t.fader_on = false; t.wheel = 70;
     }},
    {"fadercard", [](Shell&, Snapshot& s) { // the fader moved on Tracks: the selected track's level, on K2's card
         s.ui.page = PageId::Mixer; s.ui.track = 2; s.playing = true;
         s.ui.fader = {90, true, 1}; s.ui.fader_moved_at = s.now;
         s.project.tracks[2].mix.level = 90;
         const float meters[] {0.5f, 0.42f, 0.2f, 0, 0.6f, 0.25f, 0.3f, 0.05f, 0.18f, 0.08f};
         for (unsigned t = 0; t < 10; ++t) s.meters[t] = meters[t];
     }},
    {"faderpickup", [](Shell&, Snapshot& s) { // the fader moved on the kit's Pads page: A09's volume on K2, not reached yet
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         s.project.tracks[3].pads[8].level = 100;
         s.ui.fader = {40, false, 1}; s.ui.fader_moved_at = s.now;
     }},
    {"faderheader", [](Shell&, Snapshot& s) { // the fader on Kit Volume, which no card on Pads shows: the header says it
         s.ui.page = PageId::Pads; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         s.project.tracks[3].fader_target = uint8_t(FaderTarget::KitVolume);
         s.ui.fader = {100, true, 1}; s.ui.fader_moved_at = s.now;
     }},
    {"faderheaderwait", [](Shell&, Snapshot& s) { // a synth's mod wheel on its Keys page, the fader not there yet
         s.ui.page = PageId::Keys; s.ui.track = 2; s.playing = true;
         s.project.tracks[2].wheel = 70;
         s.ui.fader = {20, false, 1}; s.ui.fader_moved_at = s.now;
     }},
    {"fadersettings", [](Shell&, Snapshot& s) { // Settings: the three takeover rows, the fader's open
         s.ui.page = PageId::SettingsPage; s.ui.settings_in = true; s.ui.settings_door = 2; s.ui.settings_cursor = Settings::FaderTakeover;
     }},
    // Parity phase 9: MIDI and sync.
    {"midiconfig", [](Shell&, Snapshot& s) { // Shift + Pad 8: Sync In open on MIDI Clock, MIDI just came in
         s.ui.page = PageId::MidiConfig; s.ui.track = 2; s.playing = true;
         auto& m = s.ui.settings.midi;
         m.sync_in = MidiSync::Clock; m.pad_out = PadMidiOut::Empty; m.in_channel = 1;
         s.project.tracks[2].midi_channel = 3;
         s.ui.midi_cursor = SyncInRow; s.ui.midi_in_at = s.now;
     }},
    {"midiconfigcv", [](Shell&, Snapshot& s) { // further down: CV/Sync Out on, 24 PPQN, MIDI panic last (the takeover rows are KNOBS')
         s.ui.page = PageId::MidiConfig; s.ui.track = 0;
         auto& m = s.ui.settings.midi;
         m.cv_out = true; m.cv_base = 1; m.cv_division = 24; m.sync_out = MidiSync::Clock;
         s.ui.midi_cursor = CvDivisionRow; s.ui.midi_out_at = s.now;
     }},
    {"midireset", [](Shell&, Snapshot& s) { // SYSTEM's RESET (step 8: no longer MIDI Config's): asks first, B1 CANCEL, B3 RESET
         s.ui.page = PageId::System; s.ui.system_cursor = 8; s.ui.ask = UiState::Ask::ResetSettings;
     }},
    // MIDI tracks (docs/MIDI_TRACKS.md, phase M1).
    {"miditrack", [](Shell&, Snapshot& s) { // Edit on a MIDI track: DEVICE, USB-C on channel 10, the channel just turned
         s.ui.page = PageId::Edit; s.ui.track = 4; s.ui.edit_page[4] = 0; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         t.params[midi_track::Port] = midi_track::UsbC; t.params[midi_track::Channel] = 10;
         s.ui.midi_outputs = 1 | 2;
         s.ui.turning = 1; s.ui.turned_at = s.now; s.ui.midi_out_at = s.now;
     }},
    {"midiroute", [](Shell&, Snapshot& s) { // the DEVICE picture on All USB with a device plugged in, a note just sent
         s.ui.page = PageId::Edit; s.ui.track = 4; s.ui.edit_page[4] = 0; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         t.params[midi_track::Port] = midi_track::AllUsb; t.params[midi_track::Channel] = 2;
         s.ui.midi_outputs = 1 | 2 | 1 << 8; s.ui.track_out_at[4] = s.now;
         sent_notes(s, 4);
     }},
    // Roadmap P4 (docs/MIDI_TRACKS.md M2-M5): a MIDI track's device by name gone offline, its slots, its Drum map, its
    // input taken elsewhere, its SysEx going out.
    {"mididevice", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Edit; s.ui.track = 4; s.ui.edit_page[4] = 0; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         t.params[midi_track::Port] = midi_track::UsbDevice; t.params[midi_track::Channel] = 1; t.params[midi_track::Delay] = -8;
         std::snprintf(t.midi.device, sizeof(t.midi.device), "%s", "USB Synth");
         std::snprintf(s.ui.usb_devices[0].data(), 32, "%s", "USB Drums");
         s.ui.usb_device_count = 1; s.ui.midi_outputs = 1 | 2 | 1 << 8;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"midislots", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Edit; s.ui.track = 4; s.ui.edit_page[4] = 3; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         t.params[midi_track::slot_address(3)] = int16_t(midi_track::address_cc14 + 5);
         t.params[midi_track::slot_address(4)] = int16_t(midi_track::address_nrpn + 300);
         t.params[midi_track::slot_address(5)] = int16_t(midi_track::address_bend);
         t.params[midi_track::slot_value(3)] = 90; t.params[midi_track::slot_value(4)] = 40; t.params[midi_track::slot_value(5)] = 64;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"mididrum", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Edit; s.ui.track = 4; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         use_drum_pads(t);
         t.midi.drum_note[2] = 39; t.last_pad = 2;
         s.ui.edit_page[4] = uint8_t(2 + midi_track::slot_pages);
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"midiaudio", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Edit; s.ui.track = 4; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         t.params[midi_track::AudioIn] = midi_track::AudioMic;
         s.ui.midi_in_use = 1 << 4;
         s.ui.edit_page[4] = uint8_t(4 + midi_track::slot_pages);
     }},
    {"midisysex", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Edit; s.ui.track = 4; s.playing = true;
         auto& t = s.project.tracks[4];
         load_sound(t, EngineKind::Midi, 0);
         std::snprintf(t.midi.sysex, sizeof(t.midi.sysex), "%s", "synth-bank.syx");
         t.params[midi_track::SysexOnLoad] = 1;
         s.ui.sysex_percent[4] = 37;
         s.ui.edit_page[4] = uint8_t(5 + midi_track::slot_pages);
     }},
    {"midipanic", [](Shell&, Snapshot& s) { // MIDI Config's MIDI Panic under the cursor
         s.ui.page = PageId::MidiConfig; s.ui.midi_cursor = PanicRow; s.ui.midi_out_at = s.now;
     }},
    {"extclock", [](Shell&, Snapshot& s) { // Patterns while MIDI clock in leads: EXT CLOCK, its tempo
         s.ui.page = PageId::Patterns; s.ui.track = 0; s.playing = true; s.following = true; s.tempo = 1284;
         s.ui.settings.midi.sync_in = MidiSync::Clock;
     }},
    {"extmtc", [](Shell&, Snapshot& s) { // the song while MTC in leads (parity phase 9b): EXT MTC, the song's own tempo
         s.ui.page = PageId::Song; s.ui.track = 2; s.ui.song_cursor = 25; s.ui.song_view = 16; s.ui.song_zoom = 2;
         s.playing = s.song_playing = true; s.song_bar = 25; s.ticks = 480 * 4;
         s.following = true; s.following_mtc = true;
         s.ui.settings.midi.sync_in = MidiSync::Mtc;
     }},
    {"pad", [](Shell&, Snapshot& s) { s.ui.page = PageId::PadPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.pitch = 3; pad.fine = -8; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"layers", [](Shell&, Snapshot& s) { s.ui.page = PageId::LayersPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         layered_pad(s, LayerPlay::Velocity); s.ui.turning = 1; s.ui.turned_at = s.now; }},
    {"layerscycle", [](Shell&, Snapshot& s) { s.ui.page = PageId::LayersPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         layered_pad(s, LayerPlay::Cycle); s.ui.pad_layer = 2; }},
    {"layerseight", [](Shell&, Snapshot& s) { // a pad of eight, layer 7 in hand: rows 4-7 in view
         s.ui.page = PageId::LayersPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         layered_pad(s, LayerPlay::Velocity);
         auto& pad = s.project.tracks[3].pads[8];
         pad.high_velocity = 15;
         for (unsigned n = 1; n < pad_layers; ++n) { auto& l = pad.layers[n - 1]; l.sample = uint16_t(1 + n % 2); l.low = uint8_t(n * 16); l.high = uint8_t(n * 16 + 15); }
         s.ui.pad_layer = 6; }},
    {"layerseightcycle", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::LayersPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         layered_pad(s, LayerPlay::Cycle);
         for (unsigned n = 1; n < pad_layers; ++n) s.project.tracks[3].pads[8].layers[n - 1].sample = uint16_t(1 + n % 2);
         s.ui.pad_layer = 2; }},
    {"play", [](Shell&, Snapshot& s) { s.ui.page = PageId::PlayPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3]; t.last_pad = 3; t.pads[2].group = 1; t.pads[3].group = 1; t.pads[3].link = 7; t.pads[3].offset = 25; t.pads[3].loop = true;
         s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"envelope", [](Shell&, Snapshot& s) { s.ui.page = PageId::EnvelopePage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.attack = 30; pad.decay = 60; pad.sustain = 55; pad.release = 40; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"filter", [](Shell&, Snapshot& s) { s.ui.page = PageId::FilterPage; s.ui.track = 3; s.playing = true;
         s.project.tracks[3].params[sampler::Filter] = 81; s.project.tracks[3].params[sampler::Resonance] = 34; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"follow", [](Shell&, Snapshot& s) { s.ui.page = PageId::FollowPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3]; t.params[sampler::Follow] = 1; t.last_pad = 4; t.pads[4].start = 0; t.pads[4].end = 230087; t.pads[4].own_tempo = 920;
         s.ui.turning = 1; s.ui.turned_at = s.now; }},
    {"cloudplaying", [](Shell&, Snapshot& s) { s.ui.page = PageId::CloudPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3]; t.last_pad = 8;
         auto& pad = t.pads[8]; pad.start = 0; pad.end = 230087; pad.cloud = true; pad.cloud_position = 38;
         cloud_heard(s, 230087 * 0.38);
     }},
    {"cloud", [](Shell&, Snapshot& s) { s.ui.page = PageId::CloudPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3]; t.last_pad = 4; t.pads[4].cloud = true; t.pads[4].start = 0; t.pads[4].end = 230087; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    // Parity phase 10: the sampler's page map (Push) over Play.
    {"samplermap", [](Shell&, Snapshot& s) { s.ui.page = PageId::PlayPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         s.ui.map_open = true; s.ui.map_cursor = 7; }},
    // Parity phase 4: Sample Mode.
    {"padmix", [](Shell&, Snapshot& s) { s.ui.page = PageId::PadMix; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& t = s.project.tracks[3]; t.pads[8].level = 88; t.pads[8].pan = -18; t.params[sampler::Level] = 110; s.ui.turning = 0; s.ui.turned_at = s.now; }},
    {"padfilter", [](Shell&, Snapshot& s) { s.ui.page = PageId::PadFilterPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Lpf4; pad.cutoff = 62; pad.resonance = 55; pad.filter_amount = 40;
         s.ui.turning = 2; s.ui.turned_at = s.now; }},
    {"filterenv", [](Shell&, Snapshot& s) { s.ui.page = PageId::FilterEnvPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.filter = PadFilter::Classic; pad.cutoff = 35; pad.filter_amount = 60;
         pad.filter_attack = 30; pad.filter_decay = 70; pad.filter_sustain = 30; pad.decay_from_start = true; s.ui.turning = 2; s.ui.turned_at = s.now; }},
    {"trimloop", [](Shell&, Snapshot& s) { // a loop with its own point, normalized, Note On and reversed (the icons)
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample();
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.loop = true; pad.loop_lock = false; pad.loop_start = 60000;
         pad.gain = 420; pad.play = PadPlay::Gate; pad.reverse = true; s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"trimshift", [](Shell&, Snapshot& s) { // Shift on Trim: Loop Lock and Normalize on B1 / B2, zoom on K1-K3
         on_stage(s, 3, 0, 0); s.playing = true; s.sample = break_sample(); s.ui.shift = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000; pad.loop = true;
     }},
    {"trimzoom", [](Shell&, Snapshot& s) { // Shift + K1 turned: closer in round the start, smoothly (0-100%)
         on_stage(s, 3, 0, 0); s.sample = break_sample(); s.ui.shift = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.start = 18000; pad.end = 150000;
         s.project.samples.edit(pad.sample % sample_slots).frames = s.sample.frames;
         s.ui.trim_zoom = 35; s.ui.trim_focus = 0; s.ui.last_pot = 0; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"ampenv", [](Shell&, Snapshot& s) { s.ui.page = PageId::EnvelopePage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.attack = 20; pad.decay = 70; pad.velocity_sense = 60; s.ui.turning = 1; s.ui.turned_at = s.now; }},
    {"tune", [](Shell&, Snapshot& s) { s.ui.page = PageId::PadPage; s.ui.track = 3; s.sample = break_sample(); s.playing = true;
         auto& pad = s.project.tracks[3].pads[8]; pad.pitch = -2; pad.warp = warp_seq; pad.beats = 8; s.ui.turning = 2; s.ui.turned_at = s.now; }},
    // TUNE's tuner: a sample on A 18 cents flat; Shift held (B1 TUNE A); tuned (Fine +18, green).
    {"tunenote", [](Shell&, Snapshot& s) { tune_note_scene(s, false, 0); }},
    {"tuneshift", [](Shell&, Snapshot& s) { tune_note_scene(s, true, 0); }},
    {"tunetuned", [](Shell&, Snapshot& s) { tune_note_scene(s, false, 18); }},
    {"levelsfilter", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Pads; s.ui.levels_held = true; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& t = s.project.tracks[3]; t.levels = true; t.levels_pad = 1; t.last_pad = 1; t.levels_kind = uint8_t(LevelsKind::Filter);
         t.pads[1].cutoff = 70; s.sample.frames = 26460; s.ui.levels_hit = 5;
     }},
    {"levelssynth", [](Shell&, Snapshot& s) { // 16 Levels on a synth: its last note, by Tune
         s.ui.page = PageId::Keys; s.ui.levels_held = true; s.ui.track = 0; s.playing = true;
         auto& t = s.project.tracks[0]; t.levels = true; t.levels_kind = uint8_t(LevelsKind::Tune); s.ui.levels_hit = 3;
     }},
    {"shift", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.shift = true; s.playing = true; }},
    {"shiftkeys", [](Shell&, Snapshot& s) { // Shift held on Keys: the Transpose card; Full Level and Rec Quantize on
         s.ui.page = PageId::Keys; s.ui.shift = true; s.project.tracks[0].transpose = 2;
         s.ui.settings.toggle_full_level(); s.ui.settings.rec_quantize = true;
     }},
    {"shiftkit", [](Shell&, Snapshot& s) { // a kit track on Pads: Save sample, Reverse, Copy pad; metronome on Rec
         s.ui.page = PageId::Pads; s.ui.track = 3; s.ui.shift = true; s.ui.settings.click = 2;
     }},
    {"shifttempo", [](Shell&, Snapshot& s) { // Shift held on Tempo: no Shift row, the key only in the header (D3)
         s.ui.page = PageId::Tempo; s.ui.shift = true; s.project.root = 0; s.project.scale = chromatic_scale;
     }},
    {"levelsoctave", [](Shell&, Snapshot& s) { // 16 Levels by Tune on an instrument's pad, + pressed once: an octave up
         s.ui.page = PageId::Pads; s.ui.levels_held = true; s.ui.track = 3; s.playing = true;
         auto& t = s.project.tracks[3]; t.levels = true; t.levels_pad = 8; t.last_pad = 8; t.levels_kind = uint8_t(LevelsKind::Tune);
         t.octave = int8_t(kit_level_octave + 1);
         choir_pad(s, 8);
         s.ui.levels_hit = 3; s.ui.levels_value = 12;
         said(s, ui::Icon::Keyboard, "Octave +1");
     }},
    {"levelsscale", [](Shell&, Snapshot& s) { // 16 Levels up the scale on a kit: K2 the root, K3 the scale, pad 1 the root
         s.ui.page = PageId::Pads; s.ui.levels_held = true; s.ui.track = 3; s.playing = true; s.sample = break_sample();
         auto& t = s.project.tracks[3]; t.levels = true; t.levels_pad = 1; t.last_pad = 1; t.levels_kind = uint8_t(LevelsKind::Scale);
         s.project.root = 0; s.project.scale = 7; s.ui.levels_hit = 5;
     }},
    {"levelszones", [](Shell&, Snapshot& s) { // Zones on a percussion instrument's pad: its 23 keys, page 1 of 2, pad 3 hit
         s.ui.page = PageId::Pads; s.ui.levels_held = true; s.ui.track = 3; s.playing = true;
         auto& t = s.project.tracks[3]; t.levels = true; t.levels_pad = 8; t.last_pad = 8; t.levels_kind = uint8_t(LevelsKind::Zones);
         t.octave = kit_level_octave;
         auto& ref = s.project.samples.edit(t.pads[8].sample % sample_slots);
         std::snprintf(ref.path, sizeof(ref.path), "/media/card/Melodee/Samples/Percussion/Percussion.dspreset");
         std::snprintf(ref.name, sizeof(ref.name), "PERCUSSION");
         ref.frames = 0; ref.zones = 67; ref.keys = {};
         for (unsigned key : {48u, 50u, 52u, 53u, 55u, 57u, 59u, 60u, 61u, 62u, 63u, 64u, 65u, 66u, 67u, 68u, 69u, 70u, 71u, 72u, 74u, 76u, 77u})
             ref.keys[key / 64] |= uint64_t(1) << (key % 64);
         s.ui.levels_hit = 2; s.ui.levels_value = 52;
     }},
    {"levelsscalesynth", [](Shell&, Snapshot& s) { // and on a synth: D Dorian from D3 in the track's octave, pad 10 hit
         s.ui.page = PageId::Keys; s.ui.levels_held = true; s.ui.track = 0; s.playing = true;
         auto& t = s.project.tracks[0]; t.levels = true; t.levels_kind = uint8_t(LevelsKind::Scale); t.octave = 3;
         s.project.root = 2; s.project.scale = 2; s.ui.levels_hit = 9;
     }},
    {"exit", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.exit_open = true; }},
    // Updates from the card (shell/update.h): question, install in progress, failed install.
    {"updateask", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; s.ui.project_cursor = 0; preview_projects(s);
         s.ui.ask = UiState::Ask::InstallUpdate; std::snprintf(s.ui.update.version, sizeof s.ui.update.version, "v0.2.0");
     }},
    {"updating", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; preview_projects(s);
         s.ui.update.phase = uint8_t(UpdatePhase::Writing); std::snprintf(s.ui.update.version, sizeof s.ui.update.version, "v0.2.0");
     }},
    {"updatefailed", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Project; preview_projects(s);
         s.ui.update.phase = uint8_t(UpdatePhase::Failed); s.ui.update.error = uint8_t(UpdateError::CardFull);
         std::snprintf(s.ui.update.version, sizeof s.ui.update.version, "v0.2.0");
     }},
    {"loading", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.loading = true; s.ui.loading_total = s.ui.loading_left = s.ui.loading_samples = 40; std::strncpy(s.project.name, "PROJECT 1", sizeof s.project.name - 1); }},
    {"loadingsamples", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Stage; s.ui.loading = true; s.ui.loading_samples = s.ui.loading_total = 40; s.ui.loading_samples_in = 28; s.ui.loading_left = 12;
         s.ui.loading_bar = 700; s.ui.loading_slot = 3; std::strncpy(s.project.samples.edit(3).name, "KICK LONG", sizeof(SampleRef::name) - 1);
         std::strncpy(s.project.name, "PROJECT 1", sizeof s.project.name - 1); }},
    // A project with instruments: its samples in, its instruments' files landing, the one being read named.
    {"loadinginstruments", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Stage; s.ui.loading = true; s.ui.loading_samples = s.ui.loading_samples_in = 24; s.ui.loading_instruments = 3;
         s.ui.loading_files = 108; s.ui.loading_files_in = 61; s.ui.loading_total = 132; s.ui.loading_left = 47; s.ui.loading_bar = 643;
         s.ui.loading_slot = 5; std::strncpy(s.project.samples.edit(5).name, "GRAND PIANO", sizeof(SampleRef::name) - 1);
         std::strncpy(s.project.name, "PROJECT 1", sizeof s.project.name - 1); }},
    {"exitcard", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.exit_open = true; s.projects.root = "/media/card/Melodee/Projects"; s.project_path = "/media/card/Melodee/Projects/Song.mldp"; }},
    {"exitoff", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.exit_open = s.ui.exit_off = true; s.projects.root = "/media/card/Melodee/Projects"; }},
    {"exitsaved", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.exit_open = s.ui.exit_off = s.ui.exit_saved = true; s.projects.root = "/media/card/Melodee/Projects"; }},
    {"name", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Song; s.ui.song_cursor = 16; s.playing = true;
         s.ui.name.start(NameTarget::Marker, "CHORUS", 11, true);
         NameTyper typer;
         typer.press(s.ui.name, 1, s.now); typer.press(s.ui.name, 13, s.now); // a letter guessed, its pad lit
         s.name_choices = typer.choices;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"namesound", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Sounds; s.ui.track = 2; s.playing = true;
         s.ui.name.start(NameTarget::Sound, "PLUCK", name_length - 1, true);
         s.ui.name.digits = true; s.ui.name.insert(' '); s.ui.name.insert('2');
     }},
    {"savesample", [](Shell&, Snapshot& s) { // Shift + Sample Select on a kit: saved at once, named after the pad's sample (D10-A)
         on_stage(s, 3, 0, 0); s.sample = break_sample();
         said(s, ui::Icon::Save, notice_name("BREAK 2"));
     }},
    {"choptopads", [](Shell&, Snapshot& s) { // Chop's B3 tapped: the slices laid with the last choice, Stage, and Undo beside it (D10-C)
         on_stage(s, 3, 0, 0); s.sample = break_sample();
         undo_said(s, ui::Icon::Pads, "B01 \xc2\xb7 12 POLY", UiState::NoticeUndo::Changed);
     }},
    {"chopcancelled", [](Shell&, Snapshot& s) { // Chop's B1 CANCEL: the slices as on entry, the WAV too (D14-A)
         on_stage(s, 3, 0, 0); s.sample = break_sample();
         undo_said(s, ui::Icon::Scissors, "Cancelled \xc2\xb7 12 slices", UiState::NoticeUndo::Changed);
     }},
    {"takereplaced", [](Shell&, Snapshot& s) { // a take onto a pad that had a sound: its settings gone to the defaults, said
         s.ui.page = PageId::Record; s.ui.track = 3;
         auto& in = s.ui.settings.input;
         in.source = InputSource::Rear; in.length = 2 + 3; in.threshold = -30;
         s.ui.rec_pad = 16; s.ui.rec_track = 3; s.take.level = 0.2f;
         s.take.state = uint8_t(TakeRecorder::State::Idle); s.take.length = 4 * 88200; s.take.frames = 4 * 88200;
         for (unsigned c = 0; c < 128; ++c) s.take.peaks[c] = uint8_t(std::clamp((c % 22 < 3 ? 0.9 : 0.5) * (c < 4 ? 0.1 : 1.0), 0.0, 1.0) * 255);
         undo_said(s, ui::Icon::Check, "B01 \xc2\xb7 pad reset", UiState::NoticeUndo::Changed);
     }},
    {"nameproject", [](Shell&, Snapshot& s) { // Save on a project with no file yet: a name first (QUICKSTART.md)
         s.ui.page = PageId::Project; s.playing = true; s.ui.project_cursor = 4;
         preview_projects(s);
         s.ui.name.start(NameTarget::ProjectSave, "Project 1", sizeof(s.project.name) - 1, false);
     }},
    // Parity phase 3. These come last: they write into the shell's patterns, which the previews before them share.
    {"rollkit", [](Shell& shell, Snapshot& s) { // Roll on a kit: a lane per pad, pad 3's hit at 1.2.1 in focus
         step_edit_kit(shell, s);
         s.ui.page = PageId::Roll; s.ui.roll_key = uint8_t(sampler_first_note + 2); s.ui.roll_top = uint8_t(sampler_first_note + 11);
     }},
    {"stepedit", [](Shell& shell, Snapshot& s) { // Shift + Seq (step entry): the caret on the kit's step 5, what it holds
         step_edit_kit(shell, s);
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"stepeditgrow", [](Shell& shell, Snapshot& s) { // the caret on the last bar: + and an arrow at the right edge, it can grow
         step_edit_kit(shell, s);
         s.ui.step_cursor = 27;
     }},
    {"stepeditspare", [](Shell& shell, Snapshot& s) { // past the last step: the next bar's steps as outlines, NEW, the mark amber
         step_edit_kit(shell, s);
         s.ui.step_cursor = 31; s.ui.spare_step = 36; s.ui.steps_bar = 2;
     }},
    {"stepeditsparesteps", [](Shell& shell, Snapshot& s) { // STEPS past the last step: the new bar's pads, NEW BAR
         step_edit_kit(shell, s);
         s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2;
         s.ui.step_cursor = 31; s.ui.spare_step = 32; s.ui.steps_bar = 2;
     }},
    {"stepentrychord", [](Shell& shell, Snapshot& s) { // a chord going in at the caret: A01 and A03 held, a fixed velocity
         step_edit_kit(shell, s);
         s.ui.step_cursor = 6; s.ui.entry_velocity = 100; s.ui.entry_length = 2;
         s.ui.entry_held = 0b101; s.held_keys[0] = int16_t(sampler_first_note); s.held_keys[2] = int16_t(sampler_first_note + 2);
     }},
    {"rollnudge", [](Shell& shell, Snapshot& s) { // Roll, Shift held: NUDGE on K1, the note in focus a little late
         step_edit_kit(shell, s);
         s.ui.page = PageId::Roll; s.ui.step_cursor = 4; s.ui.roll_key = uint8_t(sampler_first_note + 1);
         s.ui.roll_top = uint8_t(sampler_first_note + 11); s.ui.shift = true;
     }},
    {"erasepad", [](Shell& shell, Snapshot& s) { // Erase + pad 1 on Step Edit: its notes go at once, Shift + Minus brings them back
         step_edit_kit(shell, s);
         auto& events = shell.patterns().at[s.ui.track][s.track().pattern].events;
         const auto before = events.size();
         events.erase(std::remove_if(events.begin(), events.end(), [](const Event& e) { return e.key == int(sampler_first_note); }), events.end());
         const auto gone = before - events.size();
         undo_said(s, ui::Icon::Trash, "A01 \xc2\xb7 " + std::to_string(gone) + (gone == 1 ? " note" : " notes"));
     }},
    {"padmotion", [](Shell& shell, Snapshot& s) { // Motion on a kit: the last pad's level and tune, recorded per pad
         pad_motion_kit(shell, s);
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"eraselane", [](Shell& shell, Snapshot& s) { // Erase + fader on its lane: cleared at once, Shift + Minus brings it back
         pad_motion_kit(shell, s);
         const int lane = motion_lane(motion_pad_param(PadParam::Level), 8);
         auto& p = shell.patterns().at[3][0];
         const unsigned moves = p.lane_points(lane_param(lane), lane_pad(lane));
         p.clear_lane(lane_param(lane), lane_pad(lane) % sampler_pads);
         undo_said(s, ui::Icon::Trash, notice_name(lane_name(s.project.tracks[3], lane, &s.project)) + " \xc2\xb7 " + std::to_string(moves) + " moves");
     }},
    {"motionerase", [](Shell& shell, Snapshot& s) { // Erase held on Motion while playing: A01 LEVEL's points go as the playhead passes
         pad_motion_kit(shell, s);
         s.ui.erase = true; s.ui.erase_used = true; s.ui.motion_erase_from = int32_t(4 * sixteenth_ticks);
     }},
    {"motionempty", [](Shell&, Snapshot& s) { // Motion on a pattern with none: "No motion", no cards
         s.ui.page = PageId::Motion; s.ui.track = 3; s.project.tracks[3].pattern = 9;
     }},
    // Roll R1 (shell/roll.h): track 1's pattern rewritten, so last of all.
    {"roll", [](Shell& shell, Snapshot& s) { // the chord at 2.2.3, C4 in focus, K2 turning
         roll_bass(shell, s, 22, 60);
         s.playing = true; s.position = 26 * sixteenth_ticks; s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"rollapart", [](Shell& shell, Snapshot& s) { // Roll on P1 while P2 plays: the pattern chip amber
         roll_bass(shell, s, 22, 60);
         s.playing = true; s.position = 26 * sixteenth_ticks;
         s.playing_patterns[s.ui.track % track_count] = uint8_t((s.project.tracks[s.ui.track % track_count].pattern + 1) % pattern_count);
     }},
    {"notesheet", [](Shell& shell, Snapshot& s) { // Push on the note in focus: Accent, Slide, Tie, Delete as cards
         roll_bass(shell, s, 24, 57);
         s.ui.sheet_open = true;
     }},
    {"rolledges", [](Shell& shell, Snapshot& s) { // the rows lower: notes above and below are dots on the edges
         roll_bass(shell, s, 30, 55);
         s.ui.roll_top = 63;
     }},
    {"rollwhole", [](Shell& shell, Snapshot& s) { // the whole clip in view, the cursor on its last step: its place in full at the edge (issue 198)
         roll_bass(shell, s, 63, 57);
         s.ui.roll_span[s.ui.track % track_count] = roll_all;
     }},
    // Roadmap P1 (drums and sequencer): these rewrite the shell's patterns too.
    {"rollratchet", [](Shell& shell, Snapshot& s) { // Roll's TRIG row (B2 again): the note in focus a ratchet of four, ramped down
         roll_bass(shell, s, 24, 57);
         auto& p = shell.patterns().at[0][s.project.tracks[0].pattern % pattern_count];
         for (auto& e : p.events) if (e.tick == 24 * sixteenth_ticks && e.key == 57) { e.ratchet = 4; e.ramp = -50; }
         for (auto& e : p.events) if (e.tick == 34 * sixteenth_ticks) { e.ratchet = 3; e.ramp = 60; }
         s.ui.trig_cards = true; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"rollmarks", [](Shell& shell, Snapshot& s) { // Roll's selection: four notes marked by Shift + wheel, the last two muted
         roll_bass(shell, s, 24, 57);
         auto& p = shell.patterns().at[0][s.project.tracks[0].pattern % pattern_count];
         s.ui.roll_marked = 0; s.ui.roll_mark_track = 0; s.ui.roll_mark_pattern = s.project.tracks[0].pattern;
         for (auto& e : p.events) {
             if (e.tick < 24 * sixteenth_ticks || s.ui.roll_marked >= 4) continue;
             if (s.ui.roll_marked >= 2) e.flags |= step_mute;
             s.ui.roll_marks[s.ui.roll_marked++] = {e.tick, e.key, e.pitch};
         }
     }},
    {"stepsratchet", [](Shell& shell, Snapshot& s) { // Steps' TRIG row on the kit, the hat's lane: step 5 a ratchet of three rising, Shift held
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2;
         for (auto& e : shell.patterns().at[3][0].events) if (e.tick == 960 && e.key == sampler_first_note + 2) { e.ratchet = 3; e.ramp = 40; e.pitch_ramp = 5; }
         for (auto& e : shell.patterns().at[3][0].events) if (e.tick == 1440) { e.ratchet = 2; }
         s.ui.step_cards = 2; s.ui.shift = true;
     }},
    {"stepstrig", [](Shell& shell, Snapshot& s) { // Steps' TRIG row: K3 turning a trig condition, the hat at step 5 on 3:4, step 3 FILL
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2;
         for (auto& e : shell.patterns().at[3][0].events) {
             if (e.tick == 960 && e.key == sampler_first_note + 2) { e.ratchet = 3; e.ramp = 40; e.condition = uint8_t(trig_of(3, 4)); }
             if (e.tick == 480) e.condition = uint8_t(trig_fill);
         }
         s.ui.step_cards = 2; s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"stepslock", [](Shell& shell, Snapshot& s) { // step 5 held on the kit's hat lane: the cards lock the hat's level, tune and pan there
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2; s.ui.held_step = 4;
         auto& p = shell.patterns().at[3][0];
         auto lock = [&](uint32_t tick, PadParam which, int value) {
             MotionPoint m;
             m.tick = tick; m.param = uint8_t(motion_pad_param(which)); m.pad = 2; m.value = int16_t(value); m.hold = 240;
             p.write_motion(m);
         };
         lock(960, PadParam::Pitch, 5); lock(960, PadParam::Level, 70); lock(1440, PadParam::Pitch, -3);
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"motionlocks", [](Shell& shell, Snapshot& s) { // Motion with locks: the hat's tune recorded, two steps locked over it
         pad_motion_kit(shell, s);
         auto& p = shell.patterns().at[3][0];
         for (auto [tick, value] : {std::pair<uint32_t, int>{3 * sixteenth_ticks, 12}, {11 * sixteenth_ticks, -9}}) {
             MotionPoint m;
             m.tick = tick; m.param = uint8_t(motion_pad_param(PadParam::Pitch)); m.pad = 8; m.value = int16_t(value); m.hold = sixteenth_ticks;
             p.write_motion(m);
         }
         s.ui.motion_hand = motion_lane(motion_pad_param(PadParam::Pitch), 8); // the locked lane in hand, on K3
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"motionpoints", [](Shell& shell, Snapshot& s) { // Motion's draw mode: A09 LEVEL's points set by hand in lines, the cursor on the third
         pad_motion_kit(shell, s);
         s.playing = false; s.ui.recording = false;
         auto& p = shell.patterns().at[3][0];
         const unsigned level = motion_pad_param(PadParam::Level);
         p.clear_lane(level, 8);
         for (auto [sixteenth, value] : {std::pair<unsigned, int>{2, 30}, {5, 110}, {8, 60}, {12, 120}}) {
             MotionPoint m;
             m.tick = sixteenth * sixteenth_ticks; m.param = uint8_t(level); m.pad = 8;
             m.value = int16_t(value); m.ramp = sixteenth != 12;
             p.write_motion(m);
         }
         s.ui.motion_hand = motion_lane(level, 8);
         s.ui.motion_tick = int32_t(8 * sixteenth_ticks); s.ui.motion_draw = true;
     }},
    {"stepseuclid", [](Shell& shell, Snapshot& s) { // STEPS a third time on the kit: the hat's lane as E(5,8), K1 turning its hits
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2;
         lay_euclid(shell.patterns().at[3][0], uint8_t(sampler_first_note + 2), 5, 8, 0, 90);
         s.ui.step_cards = 3; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"stepeditsound", [](Shell& shell, Snapshot& s) { // SOUND on the kit's hat lane, step 5 held: B01's sample, PLAY REV; step 7 forward
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2; s.ui.held_step = 4;
         s.ui.step_cards = cards_sound;
         const uint16_t other = s.project.tracks[3].pads[0].sample; // the kick's sample on the hat's step
         for (auto& e : shell.patterns().at[3][0].events) {
             if (e.tick == 960 && e.key == sampler_first_note + 2) { e.sample = uint16_t(other + 1); e.flags = with_play(e.flags, StepPlay::Reverse); }
             if (e.tick == 1440) e.flags = with_play(e.flags, StepPlay::Random);
         }
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"stepeditsounds", [](Shell& shell, Snapshot& s) { // step 5 held + SAMPLE SELECT: the kit's sounds on the pads, the kick's picked
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2; s.ui.step_cards = cards_sound;
         s.ui.sounds_step = 4; s.ui.sounds_for = 3; s.ui.sounds_track = 3; s.ui.sounds_bank = 0;
         const uint16_t other = s.project.tracks[3].pads[0].sample;
         for (auto& e : shell.patterns().at[3][0].events) if (e.tick == 960 && e.key == sampler_first_note + 2) e.sample = uint16_t(other + 1);
     }},
    {"patternsdirection", [](Shell&, Snapshot& s) { // Patterns: track 2 backward at x1/2, track 3 (selected) shuffled at x1/4, track 4 at x2
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.playing = true;
         const uint8_t live[] {1, 0, 0, 2, 1, 0, 0, 0};
         for (unsigned t = 0; t < 8; ++t) { s.playing_patterns[t] = live[t]; s.project.tracks[t].pattern = live[t]; s.positions[t] = int((4 + t) * sixteenth_ticks); }
         s.project.tracks[1].direction = uint8_t(PlayDirection::Reverse); s.project.tracks[1].speed = 5;
         s.project.tracks[2].direction = uint8_t(PlayDirection::Random); s.project.tracks[2].speed = 4;
         s.project.tracks[3].speed = 9;
     }},
    {"patternsspeed", [](Shell&, Snapshot& s) { // Shift held on Patterns: K3 SPEED turning, x1/4
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.playing = true; s.ui.shift = true;
         for (unsigned t = 0; t < 8; ++t) { s.playing_patterns[t] = 0; s.positions[t] = int((4 + t) * sixteenth_ticks); }
         s.project.tracks[2].speed = 4;
         s.ui.turning = 2; s.ui.turned_at = s.now;
     }},
    {"patternsvary", [](Shell& shell, Snapshot& s) { // Shift + B3 on Patterns: VARY, Busier picked, amount 30 %
         step_edit_kit(shell, s);
         s.ui.page = PageId::Patterns; s.ui.sheet_open = true; s.ui.sheet_row = 1;
     }},
    {"repeatrates", [](Shell& shell, Snapshot& s) { // Note Repeat on the kit's Step Edit (PLAY) at 1/64: B3 pressed again (dots under B1 and B3)
         step_edit_kit(shell, s); s.playing = true;
         s.project.tracks[3].repeat = true; s.project.tracks[3].repeat_rate = 8;
     }},
    {"stepslane", [](Shell& shell, Snapshot& s) { // Shift + K1 on the kit's Steps: the hat's lane loops over six steps of the bar's sixteen
         step_edit_kit(shell, s);
         s.ui.page = PageId::StepEdit; s.ui.set_step_pads(true); s.project.tracks[3].last_pad = 2;
         auto& p = shell.patterns().at[3][0];
         p.set_lane_length(sampler_first_note + 2, 6 * sixteenth_ticks);
         s.position = 9 * sixteenth_ticks; s.pass = 0; // the hat's lane at its step 4 while the pattern is at 10
         s.ui.shift = true; s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    // Roadmap P5: scenes on Patterns. Shift + B1 SCENE: the cursor's scene, its tempo on K1 (Push names it).
    {"patternsscene", [](Shell& shell, Snapshot& s) {
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.playing = true; s.ui.patterns_cards = 1;
         s.project.scenes[0].set_name("INTRO"); s.project.scenes[1].set_name("VERSE"); s.project.scenes[1].tempo = 1240;
         s.project.scenes[2].set_name("DROP"); s.project.scenes[2].tempo = 1280; s.project.scenes[5].set_name("BREAKDOWN");
         s.project.tracks[2].pattern = 1;
         for (unsigned t = 0; t < track_count; ++t) { s.playing_patterns[t] = t == 2 ? 1 : 0; s.positions[t] = t == 5 ? -1 : int(t * sixteenth_ticks); }
         auto& f = shell.patterns().at[2][1].follow;
         f.action = uint8_t(FollowAction::Next); f.other = uint8_t(FollowAction::Any); f.chance = 75; f.count = 4;
         s.ui.turning = 0; s.ui.turned_at = s.now;
     }},
    {"patternsfollow", [](Shell& shell, Snapshot& s) { // Shift + B2 FOLLOW: the pattern in hand's follow action on K1-K3
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.playing = true; s.ui.patterns_cards = 2;
         s.project.tracks[2].pattern = 1;
         auto& f = shell.patterns().at[2][1].follow;
         f.action = uint8_t(FollowAction::Next); f.other = uint8_t(FollowAction::Any); f.chance = 75; f.count = 4;
         s.ui.turning = 1; s.ui.turned_at = s.now;
     }},
    {"patternsshift", [](Shell& shell, Snapshot& s) { // Shift held on Patterns: SCENE, FOLLOW, VARY; FOLLOW's Shift + K1 the second action
         s.ui.page = PageId::Patterns; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.ui.shift = true; s.ui.patterns_cards = 2; s.project.tracks[2].pattern = 1;
         auto& f = shell.patterns().at[2][1].follow;
         f.action = uint8_t(FollowAction::Again); f.other = uint8_t(FollowAction::Stop); f.chance = 50; f.count = 2; f.plays = true;
     }},
    {"scenesnames", [](Shell&, Snapshot& s) { // issue 165: names too long for their cells
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.project.scene = 1; preview_links(s);
         const char* const names[] {"CHORUS", "VERSE 1", "VERSE 2", "BREAKDOWN", "BRIDGE 12", "PRE-CHORUS", "MAIN DROP A", "WWWWWWWWWWW", "ARR-B", "INTRO", "OUTRO LONG", "FILL"};
         for (unsigned n = 0; n < std::size(names); ++n) s.project.scenes[n].set_name(names[n]);
     }},
    // Roadmap P5: SCENES (B1 again on Patterns), the bank's scenes and the selected track's pattern's follow action.
    {"scenes", [](Shell& shell, Snapshot& s) {
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.playing = true;
         s.project.scenes[0].set_name("INTRO"); s.project.scenes[1].set_name("VERSE"); s.project.scenes[1].tempo = 1240;
         s.project.scenes[2].set_name("DROP"); s.project.scenes[2].tempo = 1280; s.project.scenes[5].set_name("BREAK");
         s.project.scenes[3].set_name("ARR-A"); s.project.scenes[4].set_name("ARR-B"); // issue 165
         s.project.tracks[2].pattern = 1;
         for (unsigned t = 0; t < track_count; ++t) { s.playing_patterns[t] = t == 2 ? 1 : 0; s.positions[t] = t == 5 ? -1 : int(t * sixteenth_ticks); }
         auto& f = shell.patterns().at[2][1].follow;
         f.action = uint8_t(FollowAction::Next); f.other = uint8_t(FollowAction::Any); f.chance = 75; f.count = 4;
     }},
    {"scenesreturn", [](Shell& shell, Snapshot& s) { // issue 156: RETURN on K1's card and as the second action, the longest name there
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.project.tracks[2].pattern = 1;
         auto& f = shell.patterns().at[2][1].follow;
         f.action = f.other = uint8_t(FollowAction::Return); f.chance = 0; f.count = 1; f.plays = true;
     }},
    {"scenescapture", [](Shell&, Snapshot& s) { // Scenes, Shift + B2 CAPTURE: a pad picks the scene what plays goes to
         s.ui.page = PageId::Scenes; s.ui.track = 2; s.project.scene = 1; preview_links(s); s.playing = true;
         s.project.scenes[0].set_name("INTRO"); s.project.scenes[1].set_name("VERSE"); s.project.scenes[2].set_name("DROP");
         for (unsigned t = 0; t < track_count; ++t) s.playing_patterns[t] = uint8_t(t % 3);
         s.ui.scene_capture = true;
     }},
    {"stepeditshift", [](Shell& shell, Snapshot& s) { // Shift held on Step Edit: PADS, TIE, INSERT; the pattern's length, Q, time signature
         step_edit_kit(shell, s);
         s.ui.shift = true;
     }},
};

void draw(juce::Graphics& g, const Snapshot& s) {
    show_track_colours(s.project); // issue 69: the colour each track shows
    ui::use_palette(s.ui.settings.palette); // Settings > SCREEN: the colours and the face this frame is drawn in
    ui::use_face(ui::palette().face >= 0 ? unsigned(ui::palette().face) : s.ui.settings.font); // LCD sets its own
    ui::Paint p(g);
    g.fillAll(ui::colour::bg);
    page_spec(s.ui.page).draw(p, s);
    draw_overlays(p, s);
}

// The text audit's findings that pass: each a frame in motion or a brief list over the page, the steady page clean.
// Remove a line when its page is fixed; the finding then fails the run again if it comes back.
struct KnownText {
    const char *preview, *text, *why;
};
constexpr KnownText known_text[] = {
    {"songinsert", "Ver\xe2\x80\xa6", ""}, // a marker's and the hand's name, shortened on purpose (issue 129)
    {"songinsertlong", "Wwwwww\xe2\x80\xa6 \xc2\xb7 128 BARS", ""},
    {"scenesnames", "Chor\xe2\x80\xa6", ""}, // names shortened on purpose (issue 165)
    {"scenesnames", "Brea\xe2\x80\xa6", ""},
    {"scenesnames", "Bri\xe2\x80\xa6" "12", ""},
    {"scenesnames", "Pre\xe2\x80\xa6", ""},
    {"scenesnames", "Mai\xe2\x80\xa6" "A", ""},
    {"scenesnames", "Www\xe2\x80\xa6", ""},
    {"scenesnames", "Outro\xe2\x80\xa6", ""},
    {"keylist", "SAMPLER", "partly covered"},      // B3's list of pages over the header's track chip, for a moment
    {"mixerslide", "4", "partly covered"},         // strips to card 100 ms in: the card sliding over its neighbour
    {"mixerslide", "M", "partly covered"},
    {"samplestrimrise", "A05", "cut by the clip"}, // the trim sheet 60 ms on its way up: the list's top row under it
    {"samplestrimrise", "Break", "cut by the clip"},
};
bool known_issue(const char* preview, const ui::TextIssue& i) {
    return std::any_of(std::begin(known_text), std::end(known_text), [&](const KnownText& k) {
        return std::strcmp(k.preview, preview) == 0 && i.text == juce::String::fromUTF8(k.text) && i.why == k.why;
    });
}

int preview(const std::string& folder, const std::vector<std::string>& names) {
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    ui::covers_at_once(true); // each frame drawn once: its covers decoded as it asks
    demo_covers();
    unsigned written = 0, text_issues = 0, control_breaks = 0;
    // The controls audit (shell/controls_rules.h): every preview's B1-B3 and K1-K3, as a table beside the PNGs.
    // `shift`: the row's labels with Shift held, where nothing is over the page's own row.
    std::string table = "preview\tpage\tover\tB1\tB2\tB3\tshift\tK1\tK2\tK3\tbreaks\n";
    // and every engine's Stage table, once (stage_table_breaks)
    for (EngineKind kind : {EngineKind::None, EngineKind::Sampler, EngineKind::Midi, EngineKind::Plugin, EngineKind::Keygroup, EngineKind::Audio})
        for (const auto& b : stage_table_breaks(stage_table(kind))) {
            std::printf("MELODEE_CONTROLS stage-table %s %s\n", engine_info(kind).name, b.c_str());
            ++control_breaks;
        }
    if (names.empty()) { // every page: first the PNGs of pages that are gone, so no removed screen lingers among them
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
            auto stem = entry.path().stem().string();
            if (entry.path().extension() != ".png") continue;
            if (stem.size() > 3 && stem.compare(stem.size() - 3, 3, "@2x") == 0) stem.resize(stem.size() - 3);
            bool known = std::any_of(std::begin(previews), std::end(previews), [&](const auto& p) { return stem == p.name; });
            if (!known) std::filesystem::remove(entry.path(), error);
        }
    }
    // MELODEE_PREVIEW_CANVAS=WxH (1024x768: the TrimUI Brick): every page also as the console draws it on that panel
    // (melodee/console/frame.h), <name>@brick.png, the hint bar and margins audited as the page is; then the console's
    // own states over Step Edit and GO. The 320 x 240 previews stay as they are.
    DisplayCanvas canvas;
    if (auto* v = std::getenv("MELODEE_PREVIEW_CANVAS")) {
        int w = 0, h = 0;
        if (std::sscanf(v, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240 && w <= 4096 && h <= 4096) canvas = DisplayCanvas::fit(w, h);
    }
    auto draw_brick = [&](const std::string& name, const Snapshot& s, const console::View& view) {
        juce::Image image(juce::Image::ARGB, canvas.width, canvas.height, true);
        std::vector<ui::TextIssue> issues;
        ui::audit_text(&issues);
        {
            juce::Graphics g(image);
            console::draw_frame(g, canvas, s, view, {0.45f, 0.3f}, [&](juce::Graphics& page) { draw(page, s); });
        }
        ui::audit_text(nullptr);
        for (const auto& i : issues) {
            std::printf("MELODEE_TEXT %s@brick \"%s\" size %.1f width %.0f in %.0f\n", name.c_str(), i.text.toRawUTF8(), double(i.size),
                        double(i.needed), double(i.box));
            ++text_issues;
        }
        save_png(image, folder + "/" + name + "@brick.png");
    };
    console::View nav;
    nav.used = true;
    // As the Brick shows a page: a game controller drives it (Settings' CONTROLLER, no MPC shortcuts), notices in its keys.
    auto brick_view = [](Snapshot& s) {
        s.ui.console = true;
        const std::string words = console::brick_words(s.ui.notice);
        std::snprintf(s.ui.notice, sizeof(s.ui.notice), "%s", words.c_str());
    };
    for (const auto& preview : previews) {
        if (!names.empty() && std::find(names.begin(), names.end(), preview.name) == names.end()) continue;
        auto snapshot = std::make_unique<Snapshot>();
        shell.snapshot(*snapshot, 100000);
        snapshot->ui = UiState {};
        snapshot->now = 100000;
        const Pattern before = snapshot->pattern;
        preview.set(shell, *snapshot);
        // MELODEE_PALETTE / MELODEE_FONT: every page in another of Settings' palettes or faces (by number).
        if (auto* v = std::getenv("MELODEE_PALETTE"); v && !snapshot->ui.settings_look) snapshot->ui.settings.palette = uint8_t(std::atoi(v));
        if (auto* v = std::getenv("MELODEE_FONT"); v && !snapshot->ui.settings_look) snapshot->ui.settings.font = uint8_t(std::atoi(v));
        // The pattern in view follows the track the preview picked (unless it set one of its own).
        const auto& track = snapshot->project.tracks[snapshot->ui.track];
        if (snapshot->pattern == before) snapshot->pattern = shell.patterns().at[snapshot->ui.track][track.pattern];
        // MELODEE_PREVIEW_SCALE: one more size beside 1x and 2x (4: the docs' drawings, as <name>@4x.png).
        std::vector<int> scales {1, 2};
        if (auto* v = std::getenv("MELODEE_PREVIEW_SCALE"); v && std::atoi(v) > 2 && std::atoi(v) <= 8) scales.push_back(std::atoi(v));
        for (int scale : scales) {
            juce::Image image(juce::Image::ARGB, screen_width * scale, screen_height * scale, true);
            std::vector<ui::TextIssue> issues;
            ui::ControlsSeen seen;
            ui::audit_text(scale == 1 ? &issues : nullptr);
            ui::audit_controls(scale == 1 ? &seen : nullptr);
            {
                juce::Graphics g(image);
                g.addTransform(juce::AffineTransform::scale(float(scale)));
                draw(g, *snapshot);
            }
            ui::audit_text(nullptr);
            ui::audit_controls(nullptr);
            if (scale == 1) {
                auto row = controls_row(snapshot->ui, snapshot->project.tracks[snapshot->ui.track % track_count].repeat);
                row.keys_drawn = seen.keys_drawn;
                row.own_marks = ui::own_marks();
                row.active = seen.active; row.toggles = seen.toggles; row.shift = seen.shift; row.dots = seen.dots; row.group = seen.group;
                for (size_t k = 0; k < 3; ++k) {
                    row.keys[k] = seen.keys[k].toStdString(); row.knobs[k] = seen.knobs[k].toStdString(); row.back[k] = seen.back[k];
                }
                std::string shifted;
                if (!row.overlay && row.keys_drawn) { // the page again with Shift held, for its row alone
                    const bool used = snapshot->ui.shift_used;
                    snapshot->ui.shift = true; snapshot->ui.shift_used = false;
                    juce::Image scratch(juce::Image::ARGB, screen_width, screen_height, true);
                    ui::ControlsSeen held;
                    ui::audit_controls(&held);
                    {
                        juce::Graphics g(scratch);
                        draw(g, *snapshot);
                    }
                    ui::audit_controls(nullptr);
                    snapshot->ui.shift = false; snapshot->ui.shift_used = used;
                    row.shift_drawn = held.keys_drawn;
                    row.shift_active = held.active; row.shift_toggles = held.toggles; row.shift_arrows = held.shift;
                    for (size_t k = 0; k < 3; ++k) {
                        row.shift_keys[k] = held.keys[k].toStdString();
                        row.group[k] = std::max(row.group[k], held.group[k]);
                    }
                    shifted = row.shift_keys[0] + " / " + row.shift_keys[1] + " / " + row.shift_keys[2];
                }
                auto breaks = controls_breaks(row);
                std::string said;
                for (const auto& b : breaks) {
                    std::printf("MELODEE_CONTROLS %s %s\n", preview.name, b.c_str());
                    said += (said.empty() ? "" : "; ") + b;
                    ++control_breaks;
                }
                table += std::string(preview.name) + '\t' + usage_page_name(row.page) + '\t' + (row.overlay ? "yes" : "") + '\t' + row.keys[0]
                       + '\t' + row.keys[1] + '\t' + row.keys[2] + '\t' + shifted + '\t' + row.knobs[0] + '\t' + row.knobs[1] + '\t' + row.knobs[2] + '\t' + said + '\n';
            }
            for (const auto& i : issues) {
                if (known_issue(preview.name, i)) {
                    std::printf("MELODEE_TEXT_KNOWN %s \"%s\" %s\n", preview.name, i.text.toRawUTF8(), i.why.toRawUTF8());
                    continue;
                }
                if (i.why.isEmpty())
                    std::printf("MELODEE_TEXT %s \"%s\" size %.1f width %.0f in %.0f\n", preview.name,
                                i.text.toRawUTF8(), double(i.size), double(i.needed), double(i.box));
                else if (i.why == "box shorter")
                    std::printf("MELODEE_TEXT %s \"%s\" size %.1f in a box %.0f high\n", preview.name, i.text.toRawUTF8(), double(i.size), double(i.box));
                else
                    std::printf("MELODEE_TEXT %s \"%s\" %s%s%s\n", preview.name, i.text.toRawUTF8(), i.why.toRawUTF8(),
                                i.with.isEmpty() ? "" : i.why == "shortened" ? " from \"" : " \"",
                                i.with.isEmpty() ? "" : (i.with + "\"").toRawUTF8());
                ++text_issues;
            }
            save_png(image, folder + "/" + preview.name + (scale == 1 ? std::string() : "@" + std::to_string(scale) + "x") + ".png");
        }
        if (!canvas.screen_only()) {
            brick_view(*snapshot);
            draw_brick(preview.name, *snapshot, nav);
        }
        ++written;
    }
    // The console's states, on the panel: the focus on the soft row and on the cards, Select held, Actions, LIVE,
    // Places (GO with its hints).
    struct ConsoleState { const char* name; const char* page; void (*set)(console::View&, Snapshot&); };
    static const ConsoleState console_states[] {
        {"console-soft", "stepeditsteps", [](console::View& v, Snapshot&) { v.zone = console::Zone::Soft; v.soft = 1; }},
        {"console-cards", "stepeditsteps", [](console::View& v, Snapshot&) { v.zone = console::Zone::Cards; v.card = 1; }},
        {"console-select", "stepeditsteps", [](console::View& v, Snapshot& s) { v.select = true; s.ui.shift = true; }},
        {"console-actions", "stepeditsteps", [](console::View& v, Snapshot& s) {
             v.actions = true; v.list = console::actions_for(s.project, s.ui, {}); v.action = 9; v.action_top = 4; }},
        {"console-live", "stepeditsteps", [](console::View& v, Snapshot&) { v.layer = console::Layer::Live; v.half = 1; }},
        {"console-places", "menugo", [](console::View&, Snapshot&) {}},
        // Phase 2's profiles: Step Edit's STEPS, a step held, a step copied; Roll; Patterns' cell cursor; the tracks.
        {"console-steps", "stepeditsteps", [](console::View&, Snapshot&) {}},
        {"console-steps-held", "stepeditsteps", [](console::View& v, Snapshot&) { v.a_held = true; }},
        {"console-steps-copy", "stepeditsteps", [](console::View& v, Snapshot&) { v.clip = true; }},
        {"console-roll", "roll", [](console::View&, Snapshot&) {}},
        {"console-patterns", "patterns", [](console::View& v, Snapshot&) { v.cell = 6; }},
        {"console-tracks", "stepeditsteps", [](console::View& v, Snapshot& s) { v.grid = true; v.cell = int8_t(s.ui.track); }},
        // Phase 3: L3's map, the Name keyboard, the lists and pages with profiles, Settings' CONTROLLER, Stage's pages
        // held, LIVE playing with a punch on the right stick, the fader in hand.
        {"console-help", "stepeditsteps", [](console::View& v, Snapshot&) { v.help = true; }},
        {"console-name", "name", [](console::View& v, Snapshot&) { v.key_at = 13; }},
        {"console-samples", "samples", [](console::View&, Snapshot&) {}},
        {"console-mixer", "mixer", [](console::View&, Snapshot&) {}},
        {"console-song", "song", [](console::View&, Snapshot&) {}},
        {"console-chop", "chop", [](console::View&, Snapshot&) {}},
        {"console-looper", "looper", [](console::View&, Snapshot&) {}},
        {"console-controller", "settings", [](console::View&, Snapshot& s) { s.ui.settings_door = 6; }},
        {"console-controller-rows", "settings", [](console::View&, Snapshot& s) {
             s.ui.settings_door = 6; s.ui.settings_in = true; s.ui.settings_cursor = Settings::StickGesture; }},
        {"console-stage-tabs", "stage", [](console::View& v, Snapshot& s) {
             const auto& t = s.project.tracks[s.ui.track];
             const auto& groups = stage_groups(t.engine);
             for (unsigned g = 0; g < 3; ++g)
                 for (unsigned sub = 0; sub < groups.groups[g].count && v.tab_count < 16; ++sub) {
                     const unsigned i = v.tab_count++;
                     std::snprintf(v.tab_names[i].data(), v.tab_names[i].size(), "%s", stage_page_at(t, g, sub).key);
                 }
             v.tabs = true; v.tab_at = 2; }},
        {"console-live-play", "stepeditsteps", [](console::View& v, Snapshot&) { v.layer = console::Layer::Live; v.live_down = 0x11; v.punch = 2; }},
        {"console-fader", "mixer", [](console::View& v, Snapshot&) { v.card = 3; }},
    };
    for (const auto& state : console_states) {
        if (canvas.screen_only()) break;
        if (!names.empty() && std::find(names.begin(), names.end(), state.name) == names.end()) continue;
        const auto* base = std::find_if(std::begin(previews), std::end(previews), [&](const Preview& p) { return std::strcmp(p.name, state.page) == 0; });
        if (base == std::end(previews)) continue;
        auto snapshot = std::make_unique<Snapshot>();
        shell.snapshot(*snapshot, 100000);
        snapshot->ui = UiState {};
        snapshot->now = 100000;
        const Pattern before = snapshot->pattern;
        base->set(shell, *snapshot);
        const auto& track = snapshot->project.tracks[snapshot->ui.track];
        if (snapshot->pattern == before) snapshot->pattern = shell.patterns().at[snapshot->ui.track][track.pattern];
        console::View view = nav;
        brick_view(*snapshot);
        state.set(view, *snapshot);
        draw_brick(state.name, *snapshot, view);
        ++written;
    }
    require(written > 0, "Unknown Melodee page; use stage stagemix stagemidi stageemptysynth tracks keys sounds edit mix steps roll notesheet motion patterns seqsheet seqbpm seqclear rollkit song songzoom songclip songshift length rack sends bus fxpick pads samples trim chop chopfine levels record project filesheet tempo arp chord capture pad play envelope filter follow cloud padmix padfilter filterenv trimloop trimshift trimzoom ampenv tune levelsfilter levelssynth shift exit exitcard exitoff exitsaved");
    if (names.empty()) { // every page: the table of their controls
        std::ofstream out(folder + "/controls.tsv", std::ios::trunc);
        out << table;
    }
    std::cout << "MELODEE_PREVIEW pages=" << written << " text_issues=" << text_issues << " control_breaks=" << control_breaks << '\n';
    // Text under the floor or cut by its box, and a soft key or card against the controls rules, fail the build check.
    return text_issues || control_breaks ? 1 : 0;
}

// Ableton Move's own states for its previews (melodee/move_screens/): the screens only a Move reaches (the Set
// Overview, Workflow, Session's grid, the Device View, the options sheets), and a knob turned. Each starts from a
// preview of the MPC's (`base`, or none: the stage).
struct MovePreview {
    const char* name;
    const char* base;
    void (*set)(Shell&, Snapshot&);
};
// The selected pattern `pages` pages of sixteen steps long, page `in_view` on the steps, playing in page `playing`.
void step_pages(Snapshot& s, unsigned pages, unsigned in_view, unsigned playing) {
    const unsigned t = s.ui.track % track_count;
    s.pattern.length = pages * bar_steps * s.pattern.q();
    s.ui.step_cursor = int16_t(in_view * bar_steps + 3);
    s.playing = true;
    s.playing_patterns[t] = uint8_t(s.project.tracks[t].pattern);
    s.positions[t] = int((playing * bar_steps + 5) * s.pattern.q());
    s.position = unsigned(s.positions[t]);
}
const MovePreview move_previews[] {
    {"move-knob", "stage", [](Shell&, Snapshot& s) { s.ui.turning = 0; s.ui.turned_at = s.now - 100; }},
    {"move-knob-shift", "stagekitmix", [](Shell&, Snapshot& s) { s.ui.turning = 1; s.ui.last_pot_shift = true; s.ui.turned_at = s.now - 100; }},
    {"move-fader", "stagekitmix", [](Shell&, Snapshot& s) { s.ui.fader_moved_at = s.now - 100; }},
    // The Volume knob touched or turned: the main meter, playing, and with nothing heard.
    {"move-volume", "stagekitmix", [](Shell&, Snapshot& s) {
         s.ui.volume_touched = true; s.main_volume = 0.7f; s.playing = true;
         s.strips[master_chain] = {0.8f, 0.55f, 0.0f};
     }},
    {"move-volume-quiet", "stage", [](Shell&, Snapshot& s) { s.ui.volume_shown_at = s.now - 100; s.main_volume = 0.0f; }},
    // The overlays a Move opens (melodee/move/): a device's options sheets, the sixteen tracks latched, TRACK COLOUR,
    // the typing strip part way through a name.
    {"move-options-browser", "samples", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Browser; s.ui.options_row = 1; }},
    {"move-options-punch", "punch", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Punch; s.ui.options_row = 2; }},
    {"move-options-slice", "chop", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Slice; }},
    {"move-options-sample", "trim", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Sample; s.ui.options_row = 3; }},
    {"move-options-pad", "stagekitplay", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Sample; s.ui.options_row = 2; s.project.tracks[3].pads[s.project.tracks[3].last_pad].set_loop(LoopWay::PingPong); }},
    {"move-options-device", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Device; s.ui.device_focus = 3; }},
    {"move-options-knobfx", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::KnobFx; }},
    {"move-options-mix", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::MixPages; s.ui.options_row = 1; }},
    {"move-options-track", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Track; s.ui.options_track = 2; s.ui.options_row = 4; }},
    {"move-options-clip", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Clip; }},
    {"move-options-transpose", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Clip; s.ui.options_row = 6; s.ui.options_turning = true; s.ui.options_by = 5; }},
    {"move-options-song", "stage", [](Shell&, Snapshot& s) { s.ui.options = UiState::Options::Song; }},
    // A kit pad's PLAY page: a value on each of the eight knobs; the loop's turned.
    {"move-play-knobs", "stagekitplay", [](Shell&, Snapshot& s) { s.project.tracks[3].pads[s.project.tracks[3].last_pad].set_loop(LoopWay::Quantum); }},
    {"move-play-loop", "stagekitplay", [](Shell&, Snapshot& s) { s.project.tracks[3].pads[s.project.tracks[3].last_pad].set_loop(LoopWay::PingPong); s.ui.knob_turned = 6; s.ui.knob_turned_at = s.now - 100; }},
    {"move-tracks", "stage", [](Shell&, Snapshot& s) { s.ui.tracks_shown = UiState::TracksShown::Latched; s.ui.track = 4; }},
    {"move-tempo-swing", "stage", [](Shell&, Snapshot& s) { s.ui.page = PageId::Tempo; s.ui.tempo_swing = true; s.project.swing = 58; }},
    {"move-colour", "stage", [](Shell&, Snapshot& s) { s.ui.colour_sheet = true; s.ui.colour_track = 2; s.ui.colour_from = 2; s.ui.track = 2; }},
    {"move-typing", "name", [](Shell&, Snapshot& s) { s.ui.name.strip = 7; }},
    {"move-typing-ok", "name", [](Shell&, Snapshot& s) { s.ui.name.strip = uint8_t(NameEntry::strip_count - 1); }},
    // Session's grid (the Patterns page with the Move's track bank), Loop Mode, a step held on Play.
    {"move-session", "patterns", [](Shell&, Snapshot& s) { s.ui.track_bank = 0; s.ui.session_page = 0; s.playing = true; }},
    {"move-session-bank", "patterns", [](Shell&, Snapshot& s) { s.ui.track_bank = 1; s.ui.track = 5; s.ui.session_page = 1; }},
    {"move-loop", "stagekitmix", [](Shell&, Snapshot& s) { s.ui.page = PageId::Stage; s.ui.loop_mode = true; s.ui.loop_bar = 0; s.playing = true; }},
    {"move-step-held", "stage", [](Shell&, Snapshot& s) { s.ui.held_step = 4; s.ui.held_step_button = true; }},
    {"move-step-trig", "stage", [](Shell&, Snapshot& s) { s.ui.held_step = 4; s.ui.held_step_button = true; s.ui.held_trig = true; }},
    {"move-device-fx", "stagekitmix", [](Shell&, Snapshot& s) { s.ui.device_focus = 2; }},
    // Play with a pattern of more than one page of sixteen steps: the pages in the rail, the one in view filled, the
    // playhead's ticked. Four pages on page 2 playing page 3; a kit's on its last; twelve as "5/12"; a knob turned.
    {"move-step-page", "stage", [](Shell&, Snapshot& s) { step_pages(s, 4, 1, 2); }},
    {"move-step-page-kit", "stagekitmix", [](Shell&, Snapshot& s) { step_pages(s, 3, 2, 0); }},
    {"move-step-page-long", "stage", [](Shell&, Snapshot& s) { step_pages(s, 12, 4, 7); }},
    {"move-step-page-knob", "stage", [](Shell&, Snapshot& s) { step_pages(s, 4, 1, 1); s.ui.turning = 0; s.ui.turned_at = s.now - 100; }},
    // The Set Overview: the project open picked, a folder, an empty pad, Delete asking.
    {"move-overview", "projectlist", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Overview;
         for (unsigned n = 0; n < s.projects.entries.size(); ++n) s.projects.entries[n].pad = int(n);
         s.ui.overview_pick = s.projects.entries.size() > 1 ? 1 : 0;
     }},
    {"move-overview-empty", "projectlist", [](Shell&, Snapshot& s) { s.ui.page = PageId::Overview; s.ui.overview_pick = 30; }},
    {"move-overview-folder", "projectlist", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Overview;
         for (unsigned n = 0; n < s.projects.entries.size(); ++n) s.projects.entries[n].pad = int(n);
         for (unsigned n = 0; n < s.projects.entries.size(); ++n)
             if (s.projects.entries[n].kind == ProjectEntry::Kind::Folder) { s.ui.overview_pick = int16_t(n); break; }
     }},
    {"move-workflow", "stage", [](Shell&, Snapshot& s) { s.ui.page = PageId::Workflow; s.ui.workflow_row = 2; }},
    // A Schwung module's own pages (melodee-move's plug-in kind): its picture, the whole screen.
    {"move-module-page", "stagemodulepanel", [](Shell&, Snapshot&) {}},
    {"move-overview-delete", "projectlist", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Overview;
         for (unsigned n = 0; n < s.projects.entries.size(); ++n) s.projects.entries[n].pad = int(n);
         s.ui.overview_pick = 2; s.ui.overview_asks = 2;
     }},
    // The Overview's way out with changes that would go (Autosave Off): the Project list's LOAD question over it (Back or
    // Play on another project's pad), and its NEW question (Back on an empty pad).
    {"move-overview-load-asked", "projectlist", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Overview;
         for (unsigned n = 0; n < s.projects.entries.size(); ++n) s.projects.entries[n].pad = int(n);
         for (unsigned n = 0; n < s.projects.entries.size(); ++n) // another project than the one open
             if (s.projects.entries[n].kind == ProjectEntry::Kind::Project && s.projects.entries[n].path != s.project_path) { s.ui.overview_pick = int16_t(n); break; }
         const auto* e = overview_entry(s.projects, s.ui.overview_pick);
         std::snprintf(s.ui.ask_name.data(), s.ui.ask_name.size(), "%s", e ? e->name.c_str() : "Other");
         s.ui.ask = UiState::Ask::LoadLoses; s.ui.ask_target = 3; s.dirty = true;
     }},
    {"move-overview-new-asked", "projectlist", [](Shell&, Snapshot& s) {
         s.ui.page = PageId::Overview; s.ui.overview_pick = 30;
         s.ui.ask = UiState::Ask::NewProject; s.ui.ask_target = 3; s.dirty = true;
     }},
};

// --melodee-move-preview DIR [NAME...]: every preview state (the MPC's previews' and move_previews') as the Move
// draws it, DIR/<name>.png at 128 x 64 and DIR/<name>@4x.png, and DIR/contact.png, all of them on one sheet. A label
// cut by its box fails it (MOVE_TEXT lines).
int move_preview(const std::string& folder, const std::vector<std::string>& names) {
    using namespace melodee::move_screens;
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    std::filesystem::create_directories(folder);
    if (names.empty()) { // every state: the PNGs of states that are gone first
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
            if (entry.path().extension() == ".png") std::filesystem::remove(entry.path(), error);
        }
    }
    unsigned written = 0, text_issues = 0;
    std::vector<std::pair<std::string, Screen>> shown;
    auto fresh = [&](const char* base, Shell& sh) {
        auto snapshot = std::make_unique<Snapshot>();
        sh.snapshot(*snapshot, 100000);
        snapshot->ui = UiState {};
        snapshot->now = 100000;
        const Pattern before = snapshot->pattern;
        for (const auto& p : previews)
            if (!std::strcmp(p.name, base)) { p.set(sh, *snapshot); break; }
        const auto& track = snapshot->project.tracks[snapshot->ui.track];
        if (snapshot->pattern == before) snapshot->pattern = sh.patterns().at[snapshot->ui.track][track.pattern];
        return snapshot;
    };
    auto render = [&](const std::string& name, const Snapshot& s) {
        Screen screen;
        std::vector<TextIssue> issues;
        audit(&issues);
        show_track_colours(s.project);
        melodee::move_screens::draw(screen, s);
        audit(nullptr);
        for (const auto& i : issues) {
            std::printf("MOVE_TEXT %s \"%s\" width %d in %d\n", name.c_str(), i.text.c_str(), i.needed, i.box);
            ++text_issues;
        }
        for (int scale : {1, 4}) {
            juce::Image image(juce::Image::ARGB, width * scale, height * scale, true);
            screen.to_image(image, scale);
            save_png(image, folder + "/" + name + (scale == 1 ? std::string() : "@4x") + ".png");
        }
        shown.emplace_back(name, screen);
        ++written;
    };
    for (const auto& preview : previews) {
        if (!names.empty() && std::find(names.begin(), names.end(), preview.name) == names.end()) continue;
        auto snapshot = fresh(preview.name, shell);
        // The MPC's previews turn a card to show it turning; on the Move a turned knob takes the screen (knob_view()),
        // which move_previews show: here each page is seen as it stands.
        snapshot->ui.turning = -1;
        snapshot->ui.fader_moved_at = 0;
        render(preview.name, *snapshot);
    }
    for (const auto& preview : move_previews) {
        if (!names.empty() && std::find(names.begin(), names.end(), preview.name) == names.end()) continue;
        auto snapshot = fresh(preview.base ? preview.base : "stage", shell);
        preview.set(shell, *snapshot);
        render(preview.name, *snapshot);
    }
    require(written > 0, "Unknown preview name");
    { // the contact sheet: each state at 2x with its name under it, six a row
        constexpr int scale = 2, columns = 6, gap = 6, label = 22;
        const int tile_w = width * scale, tile_h = height * scale + label, rows = int((shown.size() + columns - 1) / columns);
        juce::Image sheet(juce::Image::ARGB, columns * (tile_w + gap) + gap, rows * (tile_h + gap) + gap, true);
        {
        juce::Image::BitmapData data(sheet, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < data.height; ++y)
            for (int x = 0; x < data.width; ++x) data.setPixelColour(x, y, juce::Colour(0xff2a2d33));
        for (size_t n = 0; n < shown.size(); ++n) {
            const int left = gap + int(n % columns) * (tile_w + gap), top = gap + int(n / columns) * (tile_h + gap);
            Screen caption; // the state's name in the Move's own face, under its screen
            caption.label(0, 0, width, shown[n].first, Align::Left);
            for (int y = 0; y < height * scale; ++y)
                for (int x = 0; x < tile_w; ++x)
                    data.setPixelColour(left + x, top + y, shown[n].second.get(x / scale, y / scale) ? juce::Colour(0xffe8f4ff) : juce::Colours::black);
            for (int y = 0; y < 9 * scale; ++y)
                for (int x = 0; x < tile_w; ++x)
                    if (caption.get(x / scale, y / scale)) data.setPixelColour(left + x, top + height * scale + 4 + y, juce::Colour(0xffa0a8b0));
        }
        }
        save_png(sheet, folder + "/contact.png");
    }
    std::cout << "MELODEE_MOVE_PREVIEW pages=" << written << " text_issues=" << text_issues << '\n';
    return text_issues ? 1 : 0;
}

// The boot animation at 30 frames a second, fading out over the starting
// project's first page, as DIR/boot-NNN.png.
int boot_frames(const std::string& folder) {
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    auto snapshot = std::make_unique<Snapshot>();
    shell.snapshot(*snapshot, 100000);
    snapshot->ui = UiState {};
    snapshot->now = 100000;
    const auto& track = snapshot->project.tracks[snapshot->ui.track];
    snapshot->pattern = shell.patterns().at[snapshot->ui.track][track.pattern];
    ui::BootAnimation boot;
    unsigned written = 0;
    for (uint32_t ms = 0;; ms += 1000 / 30) {
        juce::Image image(juce::Image::ARGB, screen_width, screen_height, true);
        {
            juce::Graphics g(image);
            if (boot.covers(ms)) boot.draw(g, ms);
            else { draw(g, *snapshot); boot.draw(g, ms); }
        }
        char name[32];
        std::snprintf(name, sizeof name, "/boot-%03u.png", written++);
        save_png(image, folder + name);
        if (boot.finished(ms)) break;
    }
    std::cout << "MELODEE_BOOT frames=" << written << '\n';
    return written > 1 ? 0 : 1;
}

// Draws every preview page `rounds` times at 320 x 240 and prints the mean
// time per draw, for comparing drawing cost before and after a change.
int bench(unsigned rounds, const std::vector<std::string>& names) {
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    // MELODEE_PREVIEW_CANVAS=WxH: each page in the console's frame on that panel (melodee/console/frame.h).
    DisplayCanvas canvas;
    if (auto* v = std::getenv("MELODEE_PREVIEW_CANVAS")) {
        int w = 0, h = 0;
        if (std::sscanf(v, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240 && w <= 4096 && h <= 4096) canvas = DisplayCanvas::fit(w, h);
    }
    console::View nav;
    nav.used = true;
    auto draw = [&](juce::Graphics& g, const Snapshot& s) {
        if (canvas.screen_only()) { melodee::draw(g, s); return; }
        console::draw_frame(g, canvas, s, nav, {0.4f, 0.3f}, [&](juce::Graphics& page) { melodee::draw(page, s); });
    };
    juce::Image image(juce::Image::ARGB, canvas.width, canvas.height, true);
    double total = 0;
    unsigned pages = 0;
    for (const auto& preview : previews) {
        if (!names.empty() && std::find(names.begin(), names.end(), preview.name) == names.end()) continue;
        auto snapshot = std::make_unique<Snapshot>();
        shell.snapshot(*snapshot, 100000);
        snapshot->ui = UiState {};
        snapshot->now = 100000;
        preview.set(shell, *snapshot);
        const auto& track = snapshot->project.tracks[snapshot->ui.track];
        snapshot->pattern = shell.patterns().at[snapshot->ui.track][track.pattern];
        { juce::Graphics g(image); draw(g, *snapshot); } // warm caches
        auto start = std::chrono::steady_clock::now();
        for (unsigned n = 0; n < rounds; ++n) { juce::Graphics g(image); draw(g, *snapshot); }
        double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / rounds;
        std::printf("MELODEE_BENCH %-10s %8.0f us\n", preview.name, us);
        total += us; ++pages;
    }
    require(pages > 0, "Unknown Melodee page");
    std::printf("MELODEE_BENCH mean       %8.0f us over %u pages\n", total / pages, pages);
    return 0;
}

void little(std::ofstream& file, uint32_t value, unsigned bytes) {
    for (unsigned n = 0; n < bytes; ++n) file.put(char((value >> (n * 8)) & 255));
}

// Two bars of the starter project at 120 BPM (4 s), then two seconds of
// tail: its beat must sound, stay below full scale and end in silence. The
// kit plays three drums made here (its synth tracks are plug-ins, not loaded
// in the self-test): a falling sine kick, a noise snare and a short hat.
int sound(const std::string& path) {
    EngineHost host;
    Shell shell(host);
    starter_project(shell.project(), shell.patterns());
    shell.load_engine();
    std::array<SampleData, 3> drums;
    uint32_t seed = 1;
    auto noise = [&] { seed = seed * 1664525u + 1013904223u; return int32_t(seed) * (1.0f / 2147483648.0f); };
    for (unsigned d = 0; d < drums.size(); ++d) {
        auto& data = drums[d];
        data.frames = 22050;
        data.left.resize(data.frames); data.right.resize(data.frames);
        double phase = 0;
        for (unsigned n = 0; n < data.frames; ++n) {
            double t = n / 44100.0;
            float x = 0;
            if (d == 0) { phase += 2 * 3.14159265358979 * (50 + 120 * std::exp(-t * 30)) / 44100.0; x = float(std::sin(phase) * std::exp(-t * 9)); }
            else if (d == 1) x = float(noise() * 0.6 * std::exp(-t * 18) + std::sin(n * 0.04) * 0.3 * std::exp(-t * 25));
            else x = float(noise() * 0.4 * std::exp(-t * 60));
            data.left[n] = data.right[n] = x * 0.8f;
        }
        require(host.offer_sample(d, &data), "Offer the sound check's drums");
    }
    host.send({Command::Type::Play});
    constexpr unsigned rate = 44100, frames = rate * 6, block = EngineHost::block;
    std::ofstream file(path, std::ios::binary);
    require(bool(file), "Create Melodee test audio");
    file.write("RIFF", 4); little(file, 36 + frames * 4, 4); file.write("WAVEfmt ", 8);
    little(file, 16, 4); little(file, 1, 2); little(file, 2, 2); little(file, rate, 4);
    little(file, rate * 4, 4); little(file, 4, 2); little(file, 16, 2);
    file.write("data", 4); little(file, frames * 4, 4);
    std::array<int32_t, block * 2> samples {};
    double energy = 0, tail = 0;
    float peak = 0;
    for (unsigned offset = 0; offset < frames; offset += block) {
        if (offset >= rate * 4 && offset < rate * 4 + block) host.send({Command::Type::Stop});
        host.render(samples.data(), block, 0.7f);
        for (unsigned i = 0; i < block * 2; ++i) {
            float value = samples[i] / 2147483648.0f;
            peak = std::max(peak, std::fabs(value));
            energy += double(value) * value;
            if (offset > rate * 5) tail += double(value) * value;
            little(file, uint16_t(samples[i] >> 16), 2);
        }
    }
    double rms = std::sqrt(energy / (frames * 2)), tail_rms = std::sqrt(tail / (rate * 2));
    std::cout << "MELODEE_SOUND peak=" << peak << " rms=" << rms << " tail_rms=" << tail_rms << '\n';
    require(file.good() && rms > 0.005 && peak < 0.999f && tail_rms < 0.001, "Melodee sound check failed");
    return 0;
}

} // namespace

// A multisampled instrument as the sample library reads it, its samples found on the card or disk.
static int instrument_read(const char* path) {
    std::string error;
    auto read = read_instrument(path, &error);
    if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
    std::string ignored, left_by;
    for (const auto& i : read.ignored) ignored += i + ",";
    for (const auto& i : read.left_by) left_by += i + ",";
    const auto& e = read.envelope;
    std::printf("zones=%zu left=%u left_by=%s velocity=%.0f ignored=%s attack=%.3f decay=%.3f sustain=%.1f release=%.3f mono=%d legato=%d tied=%d glide=%.3f mono_keys=%u-%u\n",
                read.regions.size(), read.left, left_by.c_str(), read.velocity, ignored.c_str(), e.attack.value_or(-1), e.decay.value_or(-1),
                e.sustain.value_or(-1), e.release.value_or(-1), read.mono, read.legato, read.tied, read.glide, read.mono_low, read.mono_high);
    for (const auto& r : read.regions) {
        const auto& z = r.zone;
        std::printf("  keys %u-%u root %u vel %u-%u tune %d track %d gain %.1f pan %.2f from %lld to %lld loop %d %u-%u one_shot %d seq %u/%u choke %u %s\n", z.low_key,
                    z.high_key, z.root, z.low_velocity, z.high_velocity, z.tune, z.keytrack, z.gain, z.pan, (long long)r.offset, (long long)r.end, int(z.loop),
                    z.loop_start, z.loop_end, z.one_shot, z.sequence, z.sequence_length, z.off_by, r.sample.c_str());
    }
    return 0;
}

// What an MPC Sample project or an MPC drum program becomes, for the build's checks and a look at a real file.
static int mpc_import(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    if (is_mpc_program(path) && !is_drum_program(path)) { // a keygroup program: one pad's instrument
        KeygroupProgram program;
        auto error = read_program(path, std::string(bytes.begin(), bytes.end()), program);
        if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
        auto read = read_keygroup(program);
        std::string ignored;
        for (const auto& i : read.ignored) ignored += i + " ";
        std::printf("keygroup name=%s zones=%zu left=%u velocity=%.0f ignored=%s preview=%s\n", program.tags["ProgramName"].c_str(), read.regions.size(),
                    read.left, read.velocity, ignored.c_str(), program_preview(path).c_str());
        unsigned missing = 0;
        for (const auto& r : read.regions) {
            bool there = std::filesystem::exists(std::filesystem::path(path).parent_path() / r.sample);
            missing += !there;
            std::printf("  keys %u-%u root %u vel %u-%u tune %d gain %.1f end %lld %s%s\n", r.zone.low_key, r.zone.high_key, r.zone.root, r.zone.low_velocity,
                        r.zone.high_velocity, r.zone.tune, r.zone.gain, (long long)r.end, r.sample.c_str(), there ? "" : " MISSING");
        }
        std::printf("missing=%u\n", missing);
        return 0;
    }
    auto project = std::make_unique<Project>();
    auto patterns = std::make_unique<PatternBank>();
    MpcImport report;
    auto began = std::chrono::steady_clock::now();
    const std::string kind = std::filesystem::path(path).extension().string();
    auto error = is_mpc_program(path) ? import_mpc_program(bytes, path, *project, report) // .xpm, .xty, .xtd (issue 62)
                                                  : import_mpc_project(bytes, path, *project, *patterns, report);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
    if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
    std::printf("name=%s tracks=%u sequences=%u pads=%u notes=%u over_limit=%u missing=%u tempo=%u seq_tempo=%d signature=%u/%u ms=%lld\n", project->name, report.tracks,
                report.sequences, report.pads, report.notes, report.over_limit, report.missing, project->tempo, project->seq_tempo,
                project->time_signature().beats, project->time_signature().unit, (long long)ms);
    for (unsigned n = 0; n < pattern_count; ++n)
        if (project->scenes[n].name[0]) std::printf("scene %u name=%s\n", n, project->scenes[n].name);
    const auto& song = project->song; // the MPC song (model/song_steps.h)
    std::printf("song steps=%u steps_left_out=%u songs_left_out=%u clips=%u markers=%u tempo_points=%u bars=%u\n", report.song_steps,
                report.steps_left_out, report.songs_left_out, song.count, song.marker_count, song.tempo.count, song.length());
    for (unsigned n = 0; n < song.count; ++n)
        std::printf("clip track=%u pattern=%u bar=%u bars=%u\n", song.clips[n].track, song.clips[n].pattern, song.clips[n].bar, song.clips[n].bars);
    for (unsigned n = 0; n < song.marker_count; ++n) std::printf("marker bar=%u name=%s\n", song.markers[n].bar, song.markers[n].name);
    for (unsigned n = 0; n < song.tempo.count; ++n)
        std::printf("tempo bar=%u tempo=%u ramp=%d\n", song.tempo.points[n].bar, song.tempo.points[n].tempo, int(song.tempo.points[n].ramp));
    for (unsigned n = 0; n < sample_slots; ++n) { // each file's chop, from its WAV
        const auto& c = project->chops[n];
        if (!c.used()) continue;
        std::printf("chop file=%s from=%u to=%u slices=%u", project->samples[n].name, c.from, c.to, c.slices.count);
        for (unsigned k = 0; k < c.slices.count; ++k) std::printf(" %u-%u", c.slices.start[k], c.slices.stop[k]);
        std::printf("\n");
    }
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& track = project->tracks[t];
        if (!track.used()) continue;
        std::printf("track %u name=%s level=%u pan=%d mute=%d pattern=%u engine=%u\n", t, track.name, track.mix.level, track.mix.pan, track.mix.mute,
                    track.pattern, unsigned(track.engine));
        if (track.is_audio()) { // freeze plan F3: each pattern's take, and the file it is copied from
            for (unsigned p = 0; p < pattern_count; ++p) {
                const auto& r = patterns->at[t][p].audio;
                if (!r.used()) continue;
                std::string file;
                for (const auto& [take, source] : report.takes) if (take == r.take) file = std::filesystem::path(source).filename().string();
                std::printf("take %u %u take=%u file=%s offset=%u frames=%u tempo=%u gain=%d warp=%d semi=%d\n", t, p, r.take, file.c_str(), r.offset,
                            r.frames, r.tempo, r.gain, int(r.warp), int(r.semi));
            }
            std::printf("regions=%u regions_left_out=%u\n", report.regions, report.regions_left_out);
        }
        for (unsigned n = 0; n < sampler_pads; ++n) {
            const auto& pad = track.pads[n];
            if (!pad.used()) continue;
            char label[4];
            pad_label(n, label);
            std::printf("pad %s file=%s start=%u end=%u level=%u pan=%d pitch=%d play=%d mono=%d group=%u filter=%s cutoff=%u warp=%u attack=%u decay=%u loop=%d colour=%06x link=%u\n", label, project->samples[pad.sample].name,
                        pad.start, pad.end, pad.level, pad.pan, pad.pitch, int(pad.play), pad.mono, pad.group, pad_filter_name(pad.filter), pad.cutoff, pad.warp, pad.attack, pad.decay, pad.loop, unsigned(pad.colour), pad.link);
            const auto& ref = project->samples[pad.sample];
            std::string file, which;
            if (ref.instrument() && split_program_pad(ref.path, file, which) && which.size() > 1 && which[0] == 'k') { // a keygroup track's
                std::string why;
                auto read = read_instrument(ref.path, &why);
                std::printf("  keygroup zones=%zu%s\n", read.regions.size(), why.empty() ? "" : (" error=" + why).c_str());
            } else if (ref.instrument() && split_program_pad(ref.path, file, which)) { // its layers, as the sample library will read them
                std::string why;
                auto pads = program_pads(file, why);
                auto found = pads.find(which);
                if (found == pads.end()) { std::printf("  layers: not found %s\n", why.c_str()); continue; }
                auto read = read_drum_pad(found->second);
                std::printf("  layers=%zu", read.regions.size());
                for (const auto& r : read.regions)
                    std::printf(" [%s vel %u-%u seq %u/%u gain %.1f end %lld%s]", r.sample.c_str(), r.zone.low_velocity, r.zone.high_velocity,
                                r.zone.sequence, r.zone.sequence_length, r.zone.gain, (long long)r.end,
                                std::filesystem::exists(std::filesystem::path(file).parent_path() / r.sample) ? "" : " MISSING");
                std::printf("\n");
            } else std::printf("  path=%s%s\n", ref.path, std::filesystem::exists(ref.path) ? "" : " MISSING");
        }
        for (unsigned p = 0; p < pattern_count; ++p) {
            const auto& pattern = patterns->at[t][p];
            if (pattern.events.empty()) continue;
            std::printf("pattern %u %u length=%u notes=%zu first=%u:%u:%u\n", t, p, pattern.length, pattern.events.size(), pattern.events[0].tick, pattern.events[0].key, pattern.events[0].velocity);
        }
    }
    return 0;
}

// A Melodee project (.mldp) or an MPC Sample project (.xpj, read as Melodee reads one) written as an MPC 3 project, or
// with `live` as an Ableton Live Set, into FOLDER, for the build's checks. Each change after them is made first: "T.P=PATH" puts a file or an instrument on
// pad P of track T (from 0), "T.P^N" plays that pad's notes N semitones up, "T.P^A,B,C" each next note at the next,
// "T@P=PATH" makes track T a plug-in track with PATH as its print of pattern P (the prints all in one folder),
// "T.P~W" warps that pad at W (1 Seq, 50..200 %), "S:T.P@B+N" puts a song clip of pattern P on track T's lane at bar B
// (from 0) for N bars, "L:T.P=TICKS" sets pattern P of track T that long (960 a quarter), "K:T=PATH" makes track T a
// keygroup of PATH (its notes kept, as MIDI notes), "M:T=CH,PROG" a MIDI track on channel CH sending program PROG
// (as Stage shows it, 0 Off; its notes kept).
static int project_export(bool live, const char* path, const char* folder, const char* name, int changes, char** change) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    auto project = std::make_unique<Project>();
    auto patterns = std::make_unique<PatternBank>();
    auto prints = std::make_unique<PrintTable>();
    std::string prints_dir, audio_dir;
    std::string error;
    if (is_mpc_project(path)) {
        MpcImport imported;
        error = import_mpc_project(bytes, path, *project, *patterns, imported);
    } else {
        error = load_project(bytes, *project, *patterns, nullptr, nullptr, prints.get());
        prints_dir = prints_folder(path);
    }
    if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
    for (int c = 0; c < changes; ++c) {
        unsigned t = 0, n = 0;
        int used = 0;
        unsigned bar = 0, bars = 0;
        unsigned channel = 0, program = 0;
        unsigned out = 0, level = 0, mute = 0;
        int pan = 0;
        if (std::sscanf(change[c], "O:%u=%u", &t, &out) == 2 && t < track_count) { // the mixer: track t into submix `out` (0 the master)
            project->tracks[t].mix.out = uint8_t(out <= sub_count ? out : 0);
            continue;
        }
        if (std::sscanf(change[c], "U:%u=%u,%d,%u", &n, &level, &pan, &mute) == 4 && n < sub_count) { // submix n's level, pan, mute
            project->subs[n].mix.level = uint8_t(std::min(level, 127u));
            project->subs[n].mix.pan = int8_t(std::clamp(pan, -50, 50));
            project->subs[n].mix.mute = mute != 0;
            continue;
        }
        if (std::sscanf(change[c], "M:%u=%u,%u", &t, &channel, &program) == 3 && t < track_count) {
            auto& track = project->tracks[t];
            load_sound(track, EngineKind::Midi, 0);
            track.params[midi_track::Channel] = int16_t(channel);
            track.params[midi_track::Program] = int16_t(program);
            continue;
        }
        if (std::sscanf(change[c], "K:%u=%n", &t, &used) == 1 && used && t < track_count) {
            unsigned slot = 0;
            while (slot < sample_slots && project->samples[slot].used()) ++slot;
            if (slot == sample_slots) { std::printf("error=no free slot\n"); return 1; }
            std::snprintf(project->samples.edit(slot).path, sizeof(SampleRef::path), "%s", change[c] + used);
            std::snprintf(project->samples.edit(slot).name, sizeof(SampleRef::name), "%s", std::filesystem::path(change[c] + used).stem().string().c_str());
            auto& track = project->tracks[t];
            track.engine = EngineKind::Keygroup;
            track.pads = {};
            track.pads[0].sample = uint16_t(slot);
            track.last_pad = 0;
            { // as a Load lands it (shell/sample_files.cpp): the envelope most of its zones have goes on the pad
                std::string why;
                const auto e = read_instrument(project->samples[slot].path, &why).envelope;
                auto& pad = track.pads[0];
                if (e.attack) pad.attack = uint8_t(*e.attack > 0 ? sfz_attack_step(*e.attack) : 0);
                if (e.decay) pad.decay = uint8_t(sfz_decay_step(*e.decay));
                if (e.sustain) pad.sustain = uint8_t(sfz_percent_step(*e.sustain));
                if (e.release) pad.release = uint8_t(sfz_release_step(*e.release));
            }
            continue;
        }
        unsigned ticks = 0;
        if (std::sscanf(change[c], "L:%u.%u=%u", &t, &n, &ticks) == 3 && t < track_count && n < pattern_count && ticks) {
            patterns->at[t][n].length = ticks;
            continue;
        }
        if (std::sscanf(change[c], "S:%u.%u@%u+%u", &t, &n, &bar, &bars) == 4) {
            Clip clip;
            clip.track = uint8_t(t);
            clip.pattern = uint8_t(n);
            clip.bar = uint16_t(bar);
            clip.bars = uint16_t(bars);
            project->song.place(clip);
            continue;
        }
        if (std::sscanf(change[c], "%u@%u=%n", &t, &n, &used) == 2 && used && t < track_count && n < pattern_count) {
            const std::filesystem::path file(change[c] + used);
            auto& track = project->tracks[t];
            if (track.engine != EngineKind::Plugin) { track = Track {}; track.engine = EngineKind::Plugin; track.set_name("Synth"); }
            PrintRecord record;
            record.track = uint8_t(t);
            record.pattern = uint8_t(n);
            record.file = file.filename().string();
            std::ifstream wav(file, std::ios::binary);
            char chunk[12];
            unsigned align = 0;
            wav.read(chunk, 12); // RIFF, size, WAVE; then its chunks
            while (wav.read(chunk, 8)) {
                const uint32_t size = juce::ByteOrder::littleEndianInt(chunk + 4);
                if (!std::memcmp(chunk, "fmt ", 4)) {
                    char format[16];
                    wav.read(format, 16);
                    record.rate = juce::ByteOrder::littleEndianInt(format + 4);
                    align = juce::ByteOrder::littleEndianShort(format + 12);
                    wav.seekg(std::streamoff(size - 16 + (size & 1)), std::ios::cur);
                } else if (!std::memcmp(chunk, "data", 4)) {
                    record.frames = align ? size / align : 0;
                    break;
                } else {
                    wav.seekg(std::streamoff(size + (size & 1)), std::ios::cur);
                }
            }
            record.pass = uint32_t(std::llround(record.frames * 44100.0 / std::max(record.rate, 1u)));
            prints->put(record);
            prints_dir = file.parent_path().string();
            continue;
        }
        if (std::sscanf(change[c], "A:%u.%u=%n", &t, &n, &used) == 2 && used && t < track_count && n < pattern_count) {
            // Freeze plan F3: "A:T.P=FOLDER/Take NNN.wav": track T an audio track, pattern P playing that take whole.
            const std::filesystem::path file(change[c] + used);
            auto& track = project->tracks[t];
            if (track.engine != EngineKind::Audio) { track = Track {}; track.engine = EngineKind::Audio; track.set_name("Vox"); }
            WavReader reader;
            if (!reader.open(file.string(), 3600).empty() || !reader.rate()) { std::printf("error=take %s\n", file.string().c_str()); return 1; }
            AudioRegion r;
            r.take = uint16_t(audio_take_of(file.filename().string()));
            r.frames = r.take_frames = uint32_t(uint64_t(reader.frames()) * 44100 / reader.rate());
            r.tempo = project->tempo;
            patterns->at[t][n].audio = r;
            audio_dir = file.parent_path().string();
            continue;
        }
        if (std::sscanf(change[c], "%u.%u%n", &t, &n, &used) != 2 || t >= track_count || n >= sampler_pads) { std::printf("error=change %s\n", change[c]); return 1; }
        const char* rest = change[c] + used;
        auto& track = project->tracks[t];
        if (*rest == '=') {
            unsigned slot = 0;
            while (slot < sample_slots && project->samples[slot].used()) ++slot;
            if (slot == sample_slots) { std::printf("error=no free slot\n"); return 1; }
            std::snprintf(project->samples.edit(slot).path, sizeof(SampleRef::path), "%s", rest + 1);
            std::snprintf(project->samples.edit(slot).name, sizeof(SampleRef::name), "%s", std::filesystem::path(rest + 1).stem().string().c_str());
            if (!track.used()) load_sound(track, EngineKind::Sampler, 0);
            track.pads[n] = PadSound {};
            track.pads[n].sample = uint16_t(slot);
        } else if (*rest == '^') { // "^N" or "^A,B,C": the pad's notes in turn take each
            std::vector<int> steps;
            for (const char* at = rest + 1; *at; at = std::strchr(at, ',') ? std::strchr(at, ',') + 1 : at + std::strlen(at))
                steps.push_back(std::atoi(at));
            size_t next = 0;
            for (auto& pattern : patterns->at[t])
                for (auto& e : pattern.events)
                    if (e.key == sampler_first_note + n && !steps.empty()) e.pitch = int8_t(steps[next++ % steps.size()]);
        } else if (*rest == '~') {
            track.pads[n].warp = uint8_t(std::atoi(rest + 1));
            track.pads[n].own_tempo = project->tempo;
        } else { std::printf("error=change %s\n", change[c]); return 1; }
    }
    auto began = std::chrono::steady_clock::now();
    if (live) {
        LiveExport report;
        const LiveColours colours = live_track_colours(*project);
        error = export_live_set(*project, *patterns, folder, name, report, prints.get(), prints_dir, audio_dir, &colours);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
        if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
        std::printf("exported tracks=%u clips=%u arranged=%u scenes=%u notes=%u samples=%u missing=%u skipped=%u ms=%lld\n", report.tracks,
                    report.clips, report.arranged, report.scenes, report.notes, report.samples, report.missing, report.skipped, (long long)ms);
        return 0;
    }
    Mpc3Export report;
    error = export_mpc3_project(*project, *patterns, folder, name, report, prints.get(), prints_dir, audio_dir);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
    if (!error.empty()) { std::printf("error=%s\n", error.c_str()); return 1; }
    std::printf("exported tracks=%u keygroups=%u audio=%u regions=%u midi=%u sequences=%u song=%u%s%s%s pads=%u notes=%u samples=%u skipped_tracks=%u skipped_pads=%u missing=%u ms=%lld chops=%u\n",
                report.tracks, report.keygroups, report.audio, report.regions, report.midi, report.sequences, report.song_bars,
                report.song_left_out ? " song_left_out" : "", report.song_full ? " song_full" : "", report.song_tempo_left_out ? " song_tempo_left_out" : "", report.pads, report.notes, report.samples, report.skipped_tracks, report.skipped_pads,
                report.missing, (long long)ms, report.chops);
    return 0;
}

namespace {
// A plug-in's own screen (sdk/sample-plugin-sdk/include/sample_screen.h) for its maker, without an MPC: opens the plug-in at
// `path` (a CLAP library's first, or a VST2 .so) as Edit on its PLUGIN track shows it and writes the screen into
// `folder` as PNGs, 0.png and one after each step but wait. Steps: wheel:N, push, minus, plus, mute, erase, shift (held until shift again), k1:V, k2:V,
// k3:V (a pot to V, 0..127, driving its parameter from then), play, stop, wait:MS.
std::unique_ptr<juce::AudioPluginInstance> open_plugin(const char* path, juce::String& error) {
    const juce::File file {juce::String(path)};
    if (file.hasFileExtension("clap")) return ClapInstance::load(file, 0, 48000.0, 256, error);
    return Vst2Instance::load(file, 48000.0, 256, error);
}

// A VST2 plug-in as a companion screen's screen.json names it (sdk/sample-plugin-sdk/include/sample_companion.h).
CompanionTarget companion_target(juce::AudioPluginInstance& plugin, bool clap) {
    juce::PluginDescription d;
    plugin.fillInPluginDescription(d);
    CompanionTarget t;
    t.who.name = d.name.toStdString();
    t.who.vendor = d.manufacturerName.toStdString();
    if (!clap) t.who.vst2 = d.uniqueId;
    t.vst2 = !clap;
    for (auto* p : plugin.getParameters()) t.names.push_back(p->getName(64).trim().toStdString());
    return t;
}

// A companion package's folder read and checked against the plug-in: its manifest, else -1 with the reason printed.
int check_companion(juce::AudioPluginInstance& plugin, bool clap, const std::string& package, CompanionManifest& m) {
    std::ifstream in(std::filesystem::path(package) / "screen.json", std::ios::binary);
    std::string json((std::istreambuf_iterator<char>(in)), {});
    std::string why;
    if (json.empty()) { std::printf("error=no screen.json in %s\n", package.c_str()); return -1; }
    if (!read_companion_manifest(json, m, why)) { std::printf("error=%s\n", why.c_str()); return -1; }
    const auto fit = companion_fit(m, companion_target(plugin, clap), why);
    if (fit == CompanionFit::Other) { std::printf("error=screen.json names another plug-in\n"); return -1; }
    if (fit == CompanionFit::Wrong) { std::printf("error=%s\n", why.c_str()); return -1; }
    std::error_code e;
    if (!std::filesystem::is_regular_file(std::filesystem::path(package) / m.library, e)) { std::printf("error=no %s\n", m.library.c_str()); return -1; }
    return 0;
}

// The plug-in's parameters, for a companion's maker writing screen.json: index, name, value, text, default.
int plugin_params(const char* path) {
    juce::String error;
    auto plugin = open_plugin(path, error);
    if (!plugin) { std::printf("error=%s\n", error.toRawUTF8()); return 1; }
    juce::PluginDescription d;
    plugin->fillInPluginDescription(d);
    std::printf("name=%s\nvendor=%s\nvst2=%s\nparams=%d\nprograms=%d\n", d.name.toRawUTF8(), d.manufacturerName.toRawUTF8(),
                vst2_code(d.uniqueId).c_str(), plugin->getParameters().size(), plugin->getNumPrograms());
    for (auto* p : plugin->getParameters()) {
        const float v = p->getValue();
        const int steps = p->getNumSteps();
        std::printf("%d\t%s\t%.4f\t%s\t%.4f\t%d\n", p->getParameterIndex(), p->getName(64).trim().toRawUTF8(), v,
                    p->getText(v, 64).trim().toRawUTF8(), p->getDefaultValue(), steps > 1 && steps < 100000 ? steps - 1 : 0);
    }
    return 0;
}

int companion_check(const char* path, const std::string& package) {
    juce::String error;
    auto plugin = open_plugin(path, error);
    if (!plugin) { std::printf("error=%s\n", error.toRawUTF8()); return 1; }
    CompanionManifest m;
    if (check_companion(*plugin, juce::File(juce::String(path)).hasFileExtension("clap"), package, m) < 0) return 1;
    std::printf("fits=%s params=%zu sdk=%ld library=%s\n", m.name.c_str(), m.params.size(), m.sdk, m.library.c_str());
    return 0;
}

// `package`: a companion screen's folder, drawn in its own process as on the MPC (plugin/companion_screen.h), its
// requests made on the plug-in as the shell would; else the plug-in's own screen.
int plugin_screen(const char* path, const std::string& folder, const std::vector<std::string>& steps, const char* package = nullptr) {
    juce::String error;
    const juce::File file {juce::String(path)};
    const bool clap = file.hasFileExtension("clap");
    std::unique_ptr<juce::AudioPluginInstance> plugin = open_plugin(path, error);
    if (!plugin) { std::printf("error=%s\n", error.toRawUTF8()); return 1; }
    ScreenSource* screen = nullptr;
    std::unique_ptr<CompanionHost> helper;
    std::unique_ptr<CompanionScreen> companion;
    if (package) {
        CompanionManifest m;
        if (check_companion(*plugin, clap, package, m) < 0) return 1;
        CompanionPackage pack;
        pack.folder = std::filesystem::path(package).filename().string();
        pack.library = std::filesystem::absolute(std::filesystem::path(package) / m.library).string();
        pack.manifest = std::move(m);
        helper = std::make_unique<CompanionHost>();
        companion = std::make_unique<CompanionScreen>(*plugin, *helper, std::move(pack), 1);
        screen = companion.get();
    } else {
        screen = dynamic_cast<ScreenSource*>(plugin.get());
        if (!screen || !screen->hasScreen()) { std::printf("error=no screen (%s)\n", clap ? SAMPLE_SCREEN_CLAP : SAMPLE_SCREEN_VST2_CANDO); return 1; }
    }
    plugin->prepareToPlay(48000.0, 256);
    std::error_code made;
    std::filesystem::create_directories(folder, made);
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    auto s = std::make_unique<Snapshot>();
    shell.snapshot(*s, 100000);
    s->ui = UiState {};
    s->now = 100000;
    plugin_track(*s, PluginStatus::Ready);
    { // Stage's PANEL, where the MPC shows a plug-in's screen (plugin_track() leaves it on EDIT)
        const auto at = stage_find(EngineKind::Plugin, StageKind::PluginScreen);
        on_stage(*s, 2, at.at.group, at.at.sub);
    }
    auto& panel = s->ui.plugin_panel;
    std::snprintf(panel.name, sizeof(panel.name), "%s", plugin->getName().toRawUTF8());
    std::snprintf(panel.format, sizeof(panel.format), "%s", clap ? "CLAP" : "VST2");
    panel.has_screen = panel.screen = true;
    std::vector<uint32_t> canvas(size_t(picture_width) * picture_rows_most, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = canvas.data();
    frame.width = picture_width;
    frame.height = app_profile().plugin_page_rows;
    frame.stride = picture_width;
    frame.redraw_all = 1;
    frame.colour = ui::track_colour(s->ui.track).getARGB() & 0xffffffu;
    for (auto& p : frame.pots) p = -1;
    std::array<int, 3> controls {-1, -1, -1};
    const auto& params = plugin->getParameters();
    const auto start = std::chrono::steady_clock::now();
    unsigned written = 0;
    uint32_t serial = 0;
    auto run_block = [&] { // values set here reach it with its next block
        juce::AudioBuffer<float> buffer(std::max(2, plugin->getTotalNumOutputChannels()), 256);
        buffer.clear();
        juce::MidiBuffer midi;
        plugin->processBlock(buffer, midi);
        if (auto* c = dynamic_cast<ClapInstance*>(plugin.get())) c->idle(); // its values read again
    };
    // A companion's requests, made on the plug-in as the shell makes them (Context::companion_requests), and said.
    auto requests = [&] {
        if (!companion) return;
        std::vector<CompanionRequest> asked;
        companion->take(asked);
        for (const auto& r : asked) {
            if (r.program) { plugin->setCurrentProgram(r.index); std::printf("program=%d\n", r.index); }
            else if (r.index >= 0 && r.index < params.size()) {
                params[r.index]->setValue(r.value);
                std::printf("edit=%d:%.4f\n", r.index, double(params[r.index]->getValue()));
            }
        }
    };
    auto shoot = [&] {
        frame.time_ms = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        bool changed = false;
        if (companion) companion->takeRedraw(); // reads the plug-in's values again, as the screen thread does
        screen->screenDraw(frame, changed);
        requests();
        if (companion && !companion->hasScreen()) { std::printf("stopped=%s\n", companion->stop_reason().c_str()); return; }
        frame.redraw_all = 0;
        auto picture = std::make_shared<ScreenPicture>();
        picture->entry = 0;
        picture->serial = ++serial;
        picture->width = uint16_t(frame.width);
        picture->height = uint16_t(frame.height);
        picture->pixels.resize(size_t(frame.width) * frame.height);
        for (size_t n = 0; n < picture->pixels.size(); ++n) picture->pixels[n] = canvas[n] | 0xff000000u;
        s->plugin_picture = picture;
        screen->screenControls(controls);
        for (unsigned k = 0; k < 3; ++k) {
            auto& card = panel.params[k];
            card = {};
            if (controls[k] < 0 || controls[k] >= params.size()) continue;
            auto* p = params[controls[k]];
            card.used = true;
            std::snprintf(card.name, sizeof(card.name), "%s", p->getName(int(sizeof(card.name)) - 1).toRawUTF8());
            std::snprintf(card.text, sizeof(card.text), "%s", p->getText(p->getValue(), 64).toRawUTF8());
            card.value = int16_t(std::lround(std::clamp(p->getValue(), 0.0f, 1.0f) * plugin_param_max));
            s->ui.pots[k].position = frame.pots[k];
            s->ui.pots[k].engaged = frame.pots_live[k] != 0;
        }
        s->ui.shift = frame.shift != 0;
        s->playing = frame.playing != 0;
        std::printf("controls=%d,%d,%d\n", controls[0], controls[1], controls[2]);
        juce::Image image(juce::Image::ARGB, screen_width, screen_height, true);
        { juce::Graphics g(image); draw(g, *s); }
        save_png(image, folder + "/" + std::to_string(written++) + ".png");
    };
    shoot();
    for (const auto& step : steps) {
        if (companion && !companion->hasScreen()) break;
        const auto colon = step.find(':');
        const std::string word = step.substr(0, colon);
        const int value = colon == std::string::npos ? 0 : std::atoi(step.c_str() + colon + 1);
        auto send = [&](uint32_t kind, int32_t v) {
            sample_screen_input_t in {kind, v, frame.shift};
            bool used = false;
            screen->screenInput(in, used);
            requests();
        };
        if (word == "wheel") send(SAMPLE_SCREEN_WHEEL, value);
        else if (word == "push") send(SAMPLE_SCREEN_PUSH, 1);
        else if (word == "minus") send(SAMPLE_SCREEN_STEP, -1);
        else if (word == "plus") send(SAMPLE_SCREEN_STEP, 1);
        else if (word == "mute") send(SAMPLE_SCREEN_MUTE, 1);   // sent whatever keys() says: the plug-in's answer is what is tried
        else if (word == "erase") send(SAMPLE_SCREEN_ERASE, 1);
        else if (word == "shift") frame.shift = frame.shift ? 0 : 1;
        else if (word == "play" || word == "stop") frame.playing = word == "play" ? 1 : 0;
        else if (word.size() == 2 && word[0] == 'k' && word[1] >= '1' && word[1] <= '3') {
            const unsigned k = unsigned(word[1] - '1');
            frame.pots[k] = int16_t(std::clamp(value, 0, 127));
            frame.pots_live[k] = 1;
            if (controls[k] >= 0 && controls[k] < params.size()) params[controls[k]]->setValue(float(frame.pots[k]) / 127.0f);
        } else if (word == "param" && colon != std::string::npos) { // param:INDEX:VALUE (0..1000): set from outside (MIDI, a preset)
            const auto second = step.find(':', colon + 1);
            const int index = value, to = second == std::string::npos ? 0 : std::atoi(step.c_str() + second + 1);
            if (index >= 0 && index < params.size()) params[index]->setValue(std::clamp(to, 0, 1000) / 1000.0f);
        } else if (word == "program") { // program:N from outside
            plugin->setCurrentProgram(value);
        } else if (word == "wait") {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::max(0, value)));
            continue;
        } else {
            std::printf("error=unknown step %s\n", step.c_str());
            return 1;
        }
        run_block();
        shoot();
    }
    if (companion && !companion->hasScreen()) { // the plug-in plays on without it
        for (int n = 0; n < 20; ++n) run_block();
        std::printf("audio=ok\n");
    }
    plugin->releaseResources();
    std::printf("written=%u\n", written);
    if (companion && !companion->hasScreen()) return 2;
    if (companion) // every parameter it lists, as the plug-in has them now
        for (const auto& p : companion->package().manifest.params)
            std::printf("value=%d:%.4f\n", p.index, double(params[p.index]->getValue()));
    return 0;
}
} // namespace

namespace {
// A companion package for the tools below: read, checked and pointed at its library where it lies.
bool companion_package(juce::AudioPluginInstance& plugin, const std::string& folder, CompanionPackage& out) {
    CompanionManifest m;
    if (check_companion(plugin, false, folder, m) < 0) return false;
    out.folder = std::filesystem::path(folder).filename().string();
    out.library = std::filesystem::absolute(std::filesystem::path(folder) / m.library).string();
    out.manifest = std::move(m);
    return true;
}

// Two instances of a VST2 plug-in, each with its own companion screen, sharing one process as on the MPC. Prints
// pair=ok when: a screen's edits reach its own plug-in only, five wheel detents in a row add up, the other screen's
// page and K1-K3 are its own, and a screen shown again starts afresh.
int companion_pair(const char* path, const std::string& folder) {
    juce::String error;
    auto a = open_plugin(path, error), b = open_plugin(path, error);
    if (!a || !b) { std::printf("error=%s\n", error.toRawUTF8()); return 1; }
    CompanionPackage pack;
    if (!companion_package(*a, folder, pack)) return 1;
    CompanionHost helper;
    CompanionScreen sa(*a, helper, pack, 1), sb(*b, helper, pack, 2);
    std::vector<uint32_t> canvas(size_t(picture_width) * picture_rows_most, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = canvas.data();
    frame.width = picture_width;
    frame.height = app_profile().plugin_page_rows;
    frame.stride = picture_width;
    frame.redraw_all = 1;
    for (auto& p : frame.pots) p = -1;
    auto draw = [&](CompanionScreen& s) { bool changed = false; s.takeRedraw(); s.screenDraw(frame, changed); };
    auto input = [&](CompanionScreen& s, uint32_t kind, int32_t value) {
        sample_screen_input_t in {kind, value, 0};
        bool used = false;
        s.screenInput(in, used);
    };
    auto apply = [&](CompanionScreen& s, juce::AudioPluginInstance& p) {
        std::vector<CompanionRequest> asked;
        s.take(asked);
        for (const auto& r : asked) if (!r.program) p.getParameters()[r.index]->setValue(r.value);
        return asked.size();
    };
    auto controls = [](CompanionScreen& s) { std::array<int, 3> c {}; s.screenControls(c); return c; };
    const float a_before = a->getParameters()[2]->getValue(), b_before = b->getParameters()[2]->getValue();
    draw(sa);
    input(sa, SAMPLE_SCREEN_PUSH, 1); // edit K1, A's pitch (2)
    for (int n = 0; n < 5; ++n) input(sa, SAMPLE_SCREEN_WHEEL, 1);
    const size_t asked = apply(sa, *a);
    const float a_after = a->getParameters()[2]->getValue(), b_after = b->getParameters()[2]->getValue();
    const auto a_controls = controls(sa);
    draw(sb);
    input(sb, SAMPLE_SCREEN_STEP, 1); // B on its second row
    draw(sb);
    const auto b_controls = controls(sb);
    const size_t b_asked = apply(sb, *b);
    draw(sa); // A again: a fresh screen, its first row
    const auto a_again = controls(sa);
    const bool ok = asked == 1 && std::abs(a_after - (a_before + 5.0f / 60.0f)) < 0.01f && b_after == b_before && b_asked == 0
                    && a_controls == std::array<int, 3> {2, 3, 10} && b_controls == std::array<int, 3> {27, 28, 29}
                    && a_again == std::array<int, 3> {2, 3, 10} && sa.hasScreen() && sb.hasScreen();
    std::printf("a=%.4f->%.4f b=%.4f->%.4f asked=%zu b_asked=%zu a=%d,%d,%d b=%d,%d,%d again=%d,%d,%d\n", a_before, a_after, b_before,
                b_after, asked, b_asked, a_controls[0], a_controls[1], a_controls[2], b_controls[0], b_controls[1], b_controls[2],
                a_again[0], a_again[1], a_again[2]);
    std::printf("pair=%s\n", ok ? "ok" : "failed");
    return ok ? 0 : 1;
}

// The plug-in's sound and state for one take (notes, 400 blocks), with a companion screen drawing and turning pages
// all along when `folder` is given: OUT.raw (float stereo) and OUT.state, to compare with a take without one.
int companion_render(const char* path, const std::string& out, const char* folder) {
    juce::String error;
    auto plugin = open_plugin(path, error);
    if (!plugin) { std::printf("error=%s\n", error.toRawUTF8()); return 1; }
    std::unique_ptr<CompanionHost> helper;
    std::unique_ptr<CompanionScreen> screen;
    if (folder) {
        CompanionPackage pack;
        if (!companion_package(*plugin, folder, pack)) return 1;
        helper = std::make_unique<CompanionHost>();
        screen = std::make_unique<CompanionScreen>(*plugin, *helper, std::move(pack), 1);
    }
    plugin->prepareToPlay(48000.0, 256);
    std::vector<uint32_t> canvas(size_t(picture_width) * picture_rows_most, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = canvas.data();
    frame.width = picture_width;
    frame.height = app_profile().plugin_page_rows;
    frame.stride = picture_width;
    for (auto& p : frame.pots) p = -1;
    std::ofstream raw(out + ".raw", std::ios::binary | std::ios::trunc);
    juce::AudioBuffer<float> buffer(std::max(2, plugin->getTotalNumOutputChannels()), 256);
    for (int block = 0; block < 400; ++block) {
        juce::MidiBuffer midi;
        if (block == 2) midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
        if (block == 20) midi.addEvent(juce::MidiMessage::noteOn(1, 67, uint8_t(90)), 17);
        if (block == 150) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 5);
        if (block == 160) midi.addEvent(juce::MidiMessage::noteOff(1, 67), 0);
        buffer.clear();
        plugin->processBlock(buffer, midi);
        for (int f = 0; f < 256; ++f)
            for (int c = 0; c < 2; ++c) { float v = buffer.getSample(std::min(c, buffer.getNumChannels() - 1), f); raw.write(reinterpret_cast<const char*>(&v), sizeof(v)); }
        if (screen && block % 4 == 0) {
            bool changed = false, used = false;
            frame.redraw_all = block == 0;
            screen->takeRedraw();
            screen->screenDraw(frame, changed);
            sample_screen_input_t in {SAMPLE_SCREEN_STEP, block % 8 ? 1 : -1, 0};
            screen->screenInput(in, used);
        }
    }
    juce::MemoryBlock state;
    plugin->getStateInformation(state);
    std::ofstream(out + ".state", std::ios::binary | std::ios::trunc).write(static_cast<const char*>(state.getData()), std::streamsize(state.getSize()));
    std::printf("rendered=%s screen=%s\n", out.c_str(), screen ? (screen->hasScreen() ? "on" : "stopped") : "none");
    return screen && !screen->hasScreen() ? 2 : 0;
}
// --melodee-test-project FILE.mldp DIR: a sixteen-track project for checks on a device (the console's gate on the
// TrimUI Brick): sixteen kits, each a hit on every other sixteenth (its four pads in turn), an effect each and a send
// into bus A's reverb, at 124 BPM; the four drums they play written to DIR as WAVs (named by DIR's full path).
int test_project(const std::string& path, const std::string& dir) {
    auto project = std::make_unique<Project>();
    auto bank = std::make_unique<PatternBank>();
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    static const char* const names[] {"Test Kick", "Test Snare", "Test Hat", "Test Tone"};
    uint32_t seed = 7;
    auto noise = [&] { seed = seed * 1664525u + 1013904223u; return int32_t(seed) * (1.0f / 2147483648.0f); };
    for (unsigned d = 0; d < 4; ++d) {
        constexpr unsigned rate = 44100, frames = rate / 2;
        const std::string wav = dir + "/" + names[d] + ".wav";
        std::ofstream file(wav, std::ios::binary);
        require(bool(file), "Create the test project's drums");
        file.write("RIFF", 4); little(file, 36 + frames * 4, 4); file.write("WAVEfmt ", 8);
        little(file, 16, 4); little(file, 1, 2); little(file, 2, 2); little(file, rate, 4);
        little(file, rate * 4, 4); little(file, 4, 2); little(file, 16, 2);
        file.write("data", 4); little(file, frames * 4, 4);
        double phase = 0;
        for (unsigned n = 0; n < frames; ++n) {
            const double t = n / double(rate);
            float x = 0;
            if (d == 0) { phase += 2 * 3.14159265358979 * (50 + 120 * std::exp(-t * 30)) / rate; x = float(std::sin(phase) * std::exp(-t * 9)); }
            else if (d == 1) x = float(noise() * 0.6 * std::exp(-t * 18));
            else if (d == 2) x = float(noise() * 0.4 * std::exp(-t * 60));
            else x = float(std::sin(2 * 3.14159265358979 * 330 * t) * std::exp(-t * 6) * 0.5);
            const auto v = uint16_t(int16_t(std::lround(x * 0.7f * 32767)));
            little(file, v, 2); little(file, v, 2);
        }
        require(file.good(), "Write the test project's drums");
        auto& ref = project->samples.edit(d);
        std::snprintf(ref.path, sizeof ref.path, "%s", wav.c_str());
        std::snprintf(ref.name, sizeof ref.name, "%s", names[d]);
    }
    const EffectKind fx[] {EffectKind::Drive, EffectKind::Filter, EffectKind::Chorus, EffectKind::Compressor};
    for (unsigned t = 0; t < track_count; ++t) {
        auto& track = project->tracks[t];
        load_sound(track, EngineKind::Sampler, 0);
        track.mix.pan = int8_t(int(t % 8) * 12 - 42);
        track.mix.sends[0] = 30;
        track.fx.slots[0] = {uint8_t(fx[t % 4]), false, {50, 50, 40, 50, 30, 0}};
        for (unsigned pad = 0; pad < 4; ++pad) { track.pads[pad].sample = uint16_t(pad); track.pads[pad].play = PadPlay::OneShot; }
        auto& q = bank->at[t][0];
        for (unsigned step = 0; step < 16; step += 2) {
            Step hit;
            hit.notes[0] = {uint8_t(sampler_first_note + (step / 2 + t) % 4), uint8_t(60 + (t * 5 + step) % 40)};
            q.set_step(step, hit);
        }
    }
    project->buses[0].fx.slots[0] = {uint8_t(EffectKind::Reverb), false, {60, 50, 40, 50, 0, 0}};
    project->tempo = 1240;
    const auto data = save_project(*project, *bank);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    require(out.good(), "Write the test project");
    std::printf("MELODEE_TEST_PROJECT %s tracks=%u bytes=%zu\n", path.c_str(), track_count, data.size());
    return 0;
}

// A device's plug-in's own screen (plugin/screen_source.h), as the rack's screen thread uses it: drawn whole, knob 1
// turned where it takes the knobs, then the wheel and the push handed to it and drawn again, then Back until its
// page says it is out (8 at most). "none" without one; else its size, the pixels lit, the inputs it used, whether
// the picture moved, whether the knob moved a value, the Backs to leave.
std::string plugin_screen_probe(juce::AudioPluginInstance& instance) {
    auto* source = dynamic_cast<ScreenSource*>(&instance);
    if (!source || !source->hasScreen()) return "none";
    uint32_t w = picture_width, h = app_profile().plugin_page_rows; // the page's size unless it draws its own
    source->screenSize(0, w, h);
    w = std::clamp<uint32_t>(w, 1, picture_width);
    h = std::clamp<uint32_t>(h, 1, picture_rows_most);
    std::vector<uint32_t> pixels(size_t(w) * h, 0u);
    sample_screen_frame_t frame {};
    frame.pixels = pixels.data();
    frame.width = w;
    frame.height = h;
    frame.stride = w;
    frame.redraw_all = 1;
    bool left = false;
    auto draw = [&](int frames) { // as the rack's screen thread draws it, about 50 times a second
        for (int n = 0; n < frames; ++n) {
            bool changed = false;
            for (int tries = 0; tries < 100 && !source->screenDraw(frame, changed); ++tries) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            frame.redraw_all = 0;
            left = source->screenLeft() || left;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    };
    auto input = [&](ScreenKey key, int value) {
        bool used = false;
        ScreenInput in;
        in.key = key;
        in.value = value;
        for (int tries = 0; tries < 100 && !source->screenEvent(in, used); ++tries) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        left = source->screenLeft() || left;
        return used;
    };
    draw(15); // its first ticks done
    unsigned lit = 0, used = 0;
    for (auto c : pixels) lit += c != 0;
    // Knob 1 turned on its first page, where it takes the knobs: one of its values moved (its page set it). First,
    // before the wheel takes it to another page (a module of one page has Schwung's Module page next).
    std::string knob = "none";
    if (source->screenKeys() & screen_key_knobs) {
        std::vector<float> before;
        for (auto* p : instance.getParameters()) before.push_back(p->getValue());
        ScreenInput turn;
        turn.key = ScreenKey::Knob;
        turn.index = 0;
        turn.value = 4;
        bool taken = false;
        for (int tries = 0; tries < 100 && !source->screenEvent(turn, taken); ++tries) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        draw(3);
        bool changed = false;
        for (int n = 0; n < instance.getParameters().size() && n < int(before.size()); ++n) changed = changed || instance.getParameters()[n]->getValue() != before[size_t(n)];
        knob = changed ? "moved" : "still";
    }
    const auto first = pixels;
    used += input(ScreenKey::Wheel, 1);
    draw(3);
    used += input(ScreenKey::Push, 1);
    draw(3);
    const bool moved = pixels != first;
    unsigned backs = 0;
    while (backs < 8 && !left) {
        if (!input(ScreenKey::Back, 1)) left = true;
        else draw(3);
        ++backs;
    }
    return std::to_string(w) + "x" + std::to_string(h) + " lit=" + std::to_string(lit) + " inputs=" + std::to_string(used) +
           " moved=" + std::to_string(int(moved)) + " knob=" + knob + " left=" + (left ? std::to_string(backs) : std::string("no"));
}

// --melodee-plugin-open PATH: a plug-in of a device's own kind (plugin/plugin_kinds.h) opened as the rack opens one,
// a note played into it (an effect: a tone through it) for a while: its name, its kind's tag, instrument or effect,
// its parameters and the peak it made. Then what else the rack asks of it: its own screen (plugin_screen_probe()),
// a preset picked and its name, and its state kept and given to a second one opened the same way, whose values must
// read the same (a project saved and opened again), and what its kind reports of it (PluginKind::report: the play
// head it got, 123 BPM and playing, what it sent out). For the device's checks (melodee-move's tools/check-one.sh: a
// Schwung module on the simulated Move). Fails where it is no such plug-in, does not open, stays silent, or its
// state does not come back.
int plugin_open(const std::string& path) {
    auto file = describe_plugin(path);
    if (file.format != PluginFormat::Device) { std::printf("MELODEE_PLUGIN error=not a device's plug-in: %s\n", path.c_str()); return 1; }
    const PluginKind* kind = plugin_kind(file.kind);
    std::string why;
    constexpr int block = int(EngineHost::block);
    auto instance = kind && kind->open ? kind->open(file, 44100.0, block, why) : nullptr;
    if (!instance) { std::printf("MELODEE_PLUGIN error=%s\n", why.c_str()); return 1; }
    instance->prepareToPlay(44100.0, block);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    // The rack's play head as a song gives it: 123 BPM, 4/4, playing from the start, a block's beats on each block.
    struct Head final : juce::AudioPlayHead {
        double beats = 0;
        juce::Optional<PositionInfo> getPosition() const override {
            PositionInfo at;
            at.setBpm(123.0);
            at.setTimeSignature(TimeSignature {4, 4});
            at.setIsPlaying(true);
            at.setPpqPosition(beats);
            return at;
        }
    } head;
    instance->setPlayHead(&head);
    float peak = 0;
    double phase = 0;
    // Paced as the audio thread calls it, a block's time apart (a source renders ahead on its own thread meanwhile).
    const auto began = std::chrono::steady_clock::now();
    for (int n = 0; n < 200; ++n, head.beats += block * 123.0 / 60.0 / 44100.0) {
        std::this_thread::sleep_until(began + std::chrono::microseconds(int64_t(n) * block * 1000000 / 44100));
        buffer.clear();
        midi.clear();
        if (n == 2) midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
        if (n == 150) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        if (file.instrument == 0)
            for (int f = 0; f < block; ++f, phase += 2 * 3.14159265358979 * 440 / 44100.0)
                buffer.setSample(0, f, float(0.3 * std::sin(phase))), buffer.setSample(1, f, float(0.3 * std::sin(phase)));
        instance->processBlock(buffer, midi);
        peak = std::max({peak, buffer.getMagnitude(0, 0, block), buffer.getMagnitude(1, 0, block)});
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // no block runs now: the plug-in's other calls are made directly
    const std::string screen = plugin_screen_probe(*instance);
    // A preset picked (the fourth, where it has as many): its name as it says it.
    std::string program = "none";
    if (instance->getNumPrograms() > 3) {
        instance->setCurrentProgram(3);
        program = std::to_string(instance->getCurrentProgram()) + ":" + instance->getProgramName(instance->getCurrentProgram()).toStdString();
        for (auto& c : program) if (c == ' ') c = '_';
    }
    // A value moved, the state kept, a second one opened with it: every value the same.
    const auto& params = instance->getParameters();
    if (!params.isEmpty()) params[0]->setValueNotifyingHost(params[0]->getValue() > 0.5f ? 0.2f : 0.8f);
    juce::MemoryBlock kept;
    instance->getStateInformation(kept);
    auto again = kind->open(file, 44100.0, block, why);
    std::string state = "lost";
    if (again) {
        again->setStateInformation(kept.getData(), int(kept.getSize()));
        bool same = again->getParameters().size() == params.size() && again->getCurrentProgram() == instance->getCurrentProgram();
        for (int n = 0; same && n < params.size(); ++n)
            same = params[n]->getText(params[n]->getValue(), 64) == again->getParameters()[n]->getText(again->getParameters()[n]->getValue(), 64);
        state = same ? "same" : "differs";
    }
    const std::string report = kind->report ? kind->report(*instance) : std::string("none");
    instance->releaseResources();
    std::printf("MELODEE_PLUGIN name=%s kind=%s instrument=%d params=%d peak=%.4f screen=%s program=%s state=%s report=%s\n", file.name.c_str(),
                file.kind.c_str(), int(file.instrument), int(params.size()), double(peak), screen.c_str(), program.c_str(), state.c_str(),
                report.c_str());
    return peak > 0 && state == "same" ? 0 : 1;
}

// A Move pad straight to its sound (melodee/move/direct_pads.cpp): on the Device View a kit pad read in the audio
// cycle sounds in the block rendered right after it (EngineHost::hand_note()), and the shell's own NoteOn for the same
// press, once the MIDI thread has it, is dropped: one note, not two. With Shift held the pad has other jobs: nothing
// goes straight to the engine. The failures, counted.
unsigned move_direct() {
    auto owned_host = std::make_unique<EngineHost>(); // large: on the heap, not the stack
    auto& host = *owned_host;
    auto owned_shell = std::make_unique<Shell>(host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    shell.load_engine();
    unsigned failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) { std::printf("MOVE_JOBS failed: %s\n", what); ++failed; }
    };
    unsigned kit = track_count;
    for (unsigned t = 0; t < track_count && kit == track_count; ++t)
        if (shell.project().tracks[t].engine == EngineKind::Sampler && shell.project().tracks[t].pads[0].used()) kit = t;
    check(kit < track_count, "the starter project has a kit");
    if (kit == track_count) return failed;
    SampleData data;
    data.frames = 4410;
    data.left.assign(data.frames, 0.5f); data.right.assign(data.frames, 0.5f);
    check(host.offer_sample(shell.project().tracks[kit].pads[0].sample, &data), "the kit pad's sound offered");
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    shell.console(now, [&](Context& c) { c.select_track(kit); c.open(PageId::Stage); });
    std::array<int32_t, 2 * EngineHost::block> out {};
    auto block = [&] {
        host.render(out.data(), EngineHost::block, 1.0f);
        int32_t peak = 0;
        for (int32_t v : out) peak = std::max(peak, v == INT32_MIN ? INT32_MAX : std::abs(v));
        return peak;
    };
    for (int n = 0; n < 4; ++n) block(); // the offered sound in
    MoveLights lights;
    layer.lights(lights, now); // the pads' jobs published (and lit)
    MoveInput press;
    press.kind = MoveInput::Kind::Pad; press.index = 0; press.down = true; press.value = 100; press.timestamp_ns = uint64_t(now) * 1000000;
    check(block() == 0, "silent before the press");
    check(layer.hand(press, host), "a kit pad on the Device View goes straight to the engine");
    check(block() > 0, "it sounds in the block rendered right after it was read");
    layer.input(press, now); // the MIDI thread's turn: the shell plays it as ever, its NoteOn dropped
    now += 5;
    block();
    check(host.notes_handed() == 1 && host.handed_matched() == 1, "the shell's NoteOn for the handed press dropped, one note");
    MoveInput release = press;
    release.down = false; release.value = 0;
    layer.input(release, now);
    now += 5;
    layer.input(move_key(move_surface::Button::Shift, true), now);
    press.timestamp_ns = uint64_t(now) * 1000000;
    check(!layer.hand(press, host), "Shift held: a pad does not go straight to the engine");
    layer.input(move_key(move_surface::Button::Shift, false), now);
    return failed;
}

// The Move's simpler layout (Kerem, 2026-12-17): Shift + the wheel's push the options of what is chosen, on every
// screen; Shift + Loop the clip's, Shift + a track button the track's; a pad's loop and One shot reached; Fill on
// Capture held; Loop held the length alone; the track buttons tracks on the Looper too; Shift + Step 4 again a list of
// the three pages behind the Mixer. On a real shell, as the Move sends them. The failures, counted.
unsigned move_layout() {
    auto owned_host = std::make_unique<EngineHost>();
    auto& host = *owned_host;
    auto owned_shell = std::make_unique<Shell>(host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns()); // tracks 1-6 used (6 a kit with a beat), the rest empty
    shell.load_engine();
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    shell.console(now, [](Context& c) { c.ui.settings.full_features = true; });
    using M = move_surface::Button;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: layout: %s\n", what.c_str()); ++failed; }
    };
    std::array<int32_t, 2 * EngineHost::block> out {};
    auto block = [&] { host.render(out.data(), EngineHost::block, 1.0f); };
    auto send = [&](MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); };
    auto key = [&](M b, bool down) { send(move_key(b, down)); };
    auto press = [&](M b) { now += 400; key(b, true); key(b, false); };
    auto wait = [&](uint32_t ms) { now += ms; layer.tick(now); };
    auto pad = [&](unsigned physical, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(physical); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto tap_step = [&](unsigned n) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = true; in.value = 100;
        send(in);
        in.down = false; in.value = 0;
        send(in);
    };
    auto turn = [&](MoveInput::Kind kind, unsigned index, int delta) {
        MoveInput in; in.kind = kind; in.index = uint8_t(index); in.delta = delta;
        send(in);
    };
    auto wheel = [&](int delta) { turn(MoveInput::Kind::Wheel, 0, delta); };
    auto shifted = [&](auto&& what) { now += 400; key(M::Shift, true); what(); key(M::Shift, false); };
    auto ui = [&] { return shell.console(now, [](Context& c) { return c.ui; }); };
    auto project = [&]() -> Project { return shell.console(now, [](Context& c) { return c.project; }); };
    auto undo_steps = [&] { return shell.console(now, [](Context& c) { c.close_gesture(); return int(c.edits.size()); }); };
    auto page = [&](PageId p) { shell.console(now, [&](Context& c) { c.ui.options = UiState::Options::None; c.open(PageId::Stage); if (p != PageId::Stage) c.open(p); }); };
    auto on_track = [&](unsigned t) { shell.console(now, [&](Context& c) { c.ui.options = UiState::Options::None; c.open(PageId::Stage); c.select_track(t); c.ui.device_focus = 0; }); };
    // The options sheet as the screen names it, and a row of it done: the wheel onto the first that starts so, the push.
    auto rows = [&] {
        const auto r = option_rows(project(), ui());
        std::string all;
        for (unsigned n = 0; n < r.count; ++n) all += (n ? "|" : "") + r.names[n];
        return all;
    };
    auto row = [&](const std::string& name) {
        const auto r = option_rows(project(), ui());
        for (unsigned n = 0; n < r.count; ++n) if (r.names[n].rfind(name, 0) == 0) return int(n);
        return -1;
    };
    auto onto = [&](const std::string& name) {
        const int at = row(name);
        check(at >= 0, name + " is a row of: " + rows());
        if (at < 0) return false;
        wheel(-20);
        if (at) wheel(at);
        return true;
    };
    auto choose = [&](const std::string& name) { if (!onto(name)) return false; press(M::WheelPush); return true; };
    auto options = [&] { shifted([&] { press(M::WheelPush); }); };
    auto kit = [&]() -> PadSound { const auto p = project(); return p.tracks[5].pads[p.tracks[5].last_pad % sampler_pads]; };

    // ------------------------------------------------ a kit pad: its loop and One shot, in its options
    on_track(5);
    shell.console(now, [](Context& c) {
        c.project.samples.edit(sample_slots - 1).frames = 96000;
        c.track().last_pad = 0;
        c.pad() = PadSound {};
        c.pad().sample = uint16_t(sample_slots - 1);
    });
    options();
    for (const char* name : {"CHOP", "REVERSE", "LOOP ", "LOOP LOCK", "PLAY", "TRIM", "NORMALIZE", "SAVE"})
        check(row(name) >= 0, std::string("a pad's options have ") + name + ": " + rows());
    check(row("LOOP OFF") >= 0, "the loop says how it is: Off");
    if (choose("LOOP OFF")) {
        check(kit().loop_way() == LoopWay::On && row("LOOP ON") >= 0, "LOOP pushed: On, the sheet open");
        press(M::WheelPush);
        check(kit().loop_way() == LoopWay::PingPong && row("LOOP PING-PONG") >= 0, "again: Ping-pong");
        press(M::WheelPush);
        check(kit().loop_way() == LoopWay::Quantum && row("LOOP QUANTUM") >= 0, "again: Quantum");
        press(M::WheelPush);
        check(kit().loop_way() == LoopWay::Off, "again: Off");
        press(M::WheelPush);
        const bool lock = kit().loop_lock;
        choose("LOOP LOCK");
        check(kit().loop_lock != lock, "LOOP LOCK turns over");
        const PadPlay was = kit().play;
        choose("PLAY");
        check(kit().play != was, "PLAY: One shot or Note On");
    }
    press(M::Back);
    check(ui().options == UiState::Options::None && ui().page == PageId::Stage, "Back closes the options");
    shell.console(now, [](Context& c) { c.pad().set_loop(LoopWay::Off); c.pad().play = PadPlay::OneShot; c.close_gesture(); });

    // ------------------------------------------------ its PLAY page: all eight knobs
    shell.console(now, [](Context& c) { stage_go(c.ui, c.track().engine, StageKind::Play); });
    turn(MoveInput::Kind::Knob, 6, 1);
    check(kit().loop_way() == LoopWay::On && kit().loop_lock, "PLAY's knob 7: the loop On, locked to the start");
    turn(MoveInput::Kind::Knob, 6, 1);
    check(kit().loop_way() == LoopWay::PingPong, "a step on: Ping-pong");
    turn(MoveInput::Kind::Knob, 6, 5);
    check(kit().loop_way() == LoopWay::Quantum, "to its end: Quantum");
    turn(MoveInput::Kind::Knob, 6, -2);
    check(kit().loop_way() == LoopWay::On, "back: On");
    turn(MoveInput::Kind::Knob, 7, 4);
    check(kit().loop_xfade == 4, "knob 8: the crossfade");
    turn(MoveInput::Kind::Knob, 5, 1);
    check(kit().reverse, "knob 6: Reverse");
    turn(MoveInput::Kind::Knob, 4, kit().play == PadPlay::OneShot ? (int(PadPlay::Gate) > int(PadPlay::OneShot) ? 1 : -1) : 0);
    check(kit().play == PadPlay::Gate, "knob 5: Note On");
    turn(MoveInput::Kind::Knob, 3, 2);
    check(kit().link == 2, "knob 4: Pad Link");
    turn(MoveInput::Kind::Knob, 1, 3);
    check(kit().group == 3, "knob 2: the mute group, as before");
    {
        const Project p = project();
        shell.console(now, [](Context& c) { stage_go(c.ui, c.track().engine, StageKind::PadMix); });
        turn(MoveInput::Kind::Knob, 7, 4);
        check(project().tracks[5].pads[p.tracks[5].last_pad].loop_xfade == 4, "another page: knob 8 has no job there");
    }
    press(M::Undo);
    check(kit().group == 0, "a knob's turn is one undo step");
    shell.console(now, [](Context& c) { c.pad().set_loop(LoopWay::Off); stage_go(c.ui, c.track().engine, StageKind::Trim); });

    // ------------------------------------------------ a sheet is of what it was opened on
    options();
    check(ui().options == UiState::Options::Sample, "the pad's options");
    press(M::Row1);
    check(ui().track != 5 && ui().options == UiState::Options::None, "another track: the pad's options closed");
    on_track(5);
    options();
    shifted([&] { tap_step(6); });
    check(ui().page == PageId::Tempo && ui().options == UiState::Options::None, "another page: the pad's options closed");
    page(PageId::Stage);

    // ------------------------------------------------ a synth: SWAP, BYPASS, REMOVE
    auto rack = std::make_unique<PluginRack>(host, "move-layout-"); // the picker's list
    shell.set_plugins(rack.get());
    on_track(0);
    options();
    check(row("SWAP") == 0 && row("BYPASS") >= 0 && row("REMOVE") >= 0, "a synth's options, SWAP first: " + rows());
    check(ui().page == PageId::Stage, "nothing swapped yet");
    if (choose("SWAP")) check(ui().page == PageId::Plugins && ui().options == UiState::Options::None, "SWAP: the picker");
    press(M::Back);

    // ------------------------------------------------ the browser: STAR, as a row
    page(PageId::Samples);
    options();
    check(row("STAR / UNSTAR") == 0 && row("SAVE KIT") > 0, "Shift + the push in the browser: its options: " + rows());
    press(M::Back);
    now += 400; key(M::Shift, true); wait(600); key(M::Shift, false);
    check(ui().options == UiState::Options::None, "Shift held alone in the browser: nothing");

    // ------------------------------------------------ the Mixer, then the three pages behind it by name
    page(PageId::Stage);
    shifted([&] { tap_step(3); });
    check(ui().page == PageId::Mixer, "Shift + Step 4: the Mixer");
    shifted([&] { tap_step(3); });
    check(rows() == "KNOB FX|PAD FX|FLEX BEAT", "again: the three by name: " + rows());
    if (choose("PAD FX")) check(ui().page == PageId::Punch, "PAD FX opens it");
    shifted([&] { tap_step(3); });
    check(ui().page == PageId::Mixer, "Shift + Step 4 on Pad FX: the Mixer again");
    shifted([&] { tap_step(3); });
    if (choose("FLEX BEAT")) check(ui().page == PageId::FlexBeat, "FLEX BEAT opens it");
    shell.console(now, [](Context& c) { c.project.knob_fx.on = true; }); // on already: its page opens, it stays on
    shifted([&] { tap_step(3); }); shifted([&] { tap_step(3); });
    if (choose("KNOB FX")) check(ui().page == PageId::KnobFx && project().knob_fx.on, "KNOB FX opens it, on");
    options();
    check(row("ALL TRACKS") >= 0 && row("BYPASS") >= 0, "Knob FX's options: " + rows());
    {
        const auto on = [&] { const auto p = project(); unsigned n = 0; for (unsigned t = 0; t < track_count; ++t) n += p.knob_fx.track_on(t); return n; };
        const unsigned was = on();
        choose("ALL TRACKS");
        check(on() != was, "ALL TRACKS turns them all over");
    }
    page(PageId::Stage);
    shifted([&] { tap_step(3); }); shifted([&] { tap_step(3); }); shifted([&] { tap_step(3); });
    check(ui().page == PageId::Stage && ui().options == UiState::Options::None, "Shift + Step 4 on the list: out, where it was opened");

    // ------------------------------------------------ the track's options
    on_track(0);
    shifted([&] { press(M::Row2); });
    check(rows() == "COLOUR|NAME|COPY|MOVE|PRINT|CLEAR" && ui().track == 0, "Shift + a track button: its options, the track selected staying so: " + rows());
    if (choose("COLOUR")) check(ui().colour_sheet && ui().colour_track == 1, "COLOUR: that track's");
    shell.console(now, [](Context& c) { c.ui.colour_sheet = false; });
    shifted([&] { press(M::Row2); });
    if (choose("NAME")) check(ui().name.open(), "NAME: the typing strip");
    shell.console(now, [](Context& c) { c.cancel_name(); });
    shifted([&] { press(M::Row2); });
    if (choose("COPY")) {
        check(ui().tracks_shown == UiState::TracksShown::Latched, "COPY: the sixteen tracks to pick from");
        tap_step(8);
        const Project p = project();
        check(p.tracks[8].used() && p.tracks[1].used() && p.tracks[8].engine == p.tracks[1].engine && ui().tracks_shown == UiState::TracksShown::None, "a step: copied there");
    }
    shifted([&] { press(M::Row2); });
    if (choose("MOVE")) {
        tap_step(9);
        const Project p = project();
        check(p.tracks[9].used() && !p.tracks[1].used(), "MOVE, then a step: moved there");
        press(M::Undo);
        check(project().tracks[1].used(), "a move is one undo step");
    }
    shifted([&] { press(M::Row2); });
    if (choose("COPY")) {
        press(M::Back);
        check(ui().tracks_shown == UiState::TracksShown::None, "Back calls it off");
        shifted([&] { press(M::Menu); });
        tap_step(10);
        check(!project().tracks[10].used(), "called off: the next sixteen tracks only pick");
        press(M::Back); // the sixteen put away
    }
    on_track(0);
    shifted([&] { press(M::Row2); });
    if (choose("PRINT")) check(ui().page == PageId::Print && ui().print_sheet.track == 1, "PRINT: that track's");
    on_track(0);
    shifted([&] { press(M::Row2); });
    if (choose("CLEAR")) check(!project().tracks[1].used() && project().tracks[0].used(), "CLEAR: that track's, at once");
    press(M::Undo);
    check(project().tracks[1].used(), "its Undo brings it back");
    page(PageId::Stage);
    key(M::Row1, true); press(M::Sample); key(M::Row1, false);
    check(ui().page != PageId::Print, "a track button held + Sampling: no PRINT any more");
    page(PageId::Mixer);
    shell.console(now, [](Context& c) { c.select_track(2); });
    options();
    check(row("COLOUR") == 0 && row("CLEAR") > 0, "Shift + the push on the Mixer: the channel's track: " + rows());

    // ------------------------------------------------ the clip's options
    auto pattern = [&] { return shell.console(now, [](Context& c) { return c.pattern(); }); };
    on_track(5);
    shifted([&] { press(M::Loop); });
    check(rows().rfind("STEP EDIT|ROLL|MOTION|MOD|HALF SPEED|DOUBLE SPEED|TRANSPOSE|LENGTH", 0) == 0, "Shift + Loop: the clip's options: " + rows());
    if (choose("ROLL")) check(ui().page == PageId::Roll, "ROLL opens it");
    options();
    check(row("STEP EDIT") == 0, "Shift + the push on an editor: the clip's options too: " + rows());
    press(M::Back);
    shifted([&] { press(M::Loop); });
    check(ui().page == PageId::Stage && ui().options == UiState::Options::None, "Shift + Loop on an editor: back out of it");
    shifted([&] { press(M::Loop); });
    check(row("SCENES") < 0, "Sequences Off: no SCENES");
    shell.console(now, [](Context& c) { c.ui.settings.sequences = true; });
    if (choose("SCENES")) check(ui().page == PageId::Scenes, "SCENES: the clips' follow actions, on no other key");
    shifted([&] { press(M::Loop); });
    check(ui().page == PageId::Stage, "Shift + Loop on Scenes: back out of it");
    shell.console(now, [](Context& c) { c.ui.settings.sequences = false; });
    {
        const auto was = pattern();
        shifted([&] { press(M::Loop); });
        choose("HALF SPEED");
        check(pattern().length == 2 * was.length, "HALF SPEED: twice the length");
        press(M::Back); press(M::Undo);
        check(pattern().length == was.length, "it is one undo step");
        shifted([&] { press(M::Loop); });
        const int steps = undo_steps();
        if (choose("TRANSPOSE")) {
            const unsigned at = ui().options_row;
            wheel(2); wheel(1);
            check(pattern().events[0].pitch == was.events[0].pitch + 3 && ui().options_row == at, "TRANSPOSE pushed, the wheel turns it");
            press(M::WheelPush);
            wheel(1);
            check(ui().options_row == at + 1 && pattern().events[0].pitch == was.events[0].pitch + 3, "pushed again, the wheel walks the rows");
            check(undo_steps() == steps + 1, "the turns are one undo step");
            check(rows().find("TRANSPOSE +3") != std::string::npos, "TRANSPOSE says how far");
            press(M::Undo);
            check(pattern().events[0].pitch == was.events[0].pitch && rows().find("TRANSPOSE +") == std::string::npos, "Undo, the sheet open: back, and it says so");
            press(M::WheelPush); wheel(1);
            check(pattern().length == was.length + project().bar_ticks(), "LENGTH pushed, the wheel turns it a bar");
            press(M::Back);
            check(ui().options == UiState::Options::None, "Back closes it");
        }
        shell.console(now, [&](Context& c) { c.pattern() = was; c.sync_pattern(5, c.track().pattern); });
    }
    page(PageId::Patterns);
    options();
    check(row("STEP EDIT") == 0, "Shift + the push on Session: the clip's options: " + rows());
    press(M::Back);

    // ------------------------------------------------ Loop held: the length alone; Fill on Capture held
    on_track(5);
    {
        const auto was = pattern();
        key(M::Loop, true); press(M::Up); key(M::Loop, false);
        check(pattern().events[0].pitch == was.events[0].pitch, "Loop held + Plus: no transpose any more");
        shifted([&] { key(M::Loop, true); press(M::Right); key(M::Loop, false); });
        check(pattern().length == was.length, "Shift + Loop held + Right: no speed any more");
        key(M::Loop, true); press(M::Right); key(M::Loop, false);
        check(pattern().length == 2 * was.length, "Loop held + Right: doubled, as before");
        shell.console(now, [&](Context& c) { c.pattern() = was; c.sync_pattern(5, c.track().pattern); });
    }
    shell.console(now, [](Context& c) { c.play(); });
    block(); block();
    check(host.playing(), "playing");
    key(M::Loop, true); wait(500);
    check(!ui().fill, "Loop held while playing: no Fill");
    key(M::Loop, false);
    now += 400; key(M::Capture, true); wait(500);
    check(ui().fill, "Capture held while playing: Fill");
    pad(0, true); pad(0, false);
    check(ui().fill, "a pad played meanwhile: still Fill");
    key(M::Capture, false);
    check(!ui().fill, "let go: no Fill");
    now += 400; key(M::Capture, true); pad(0, true); pad(0, false); key(M::Capture, false);
    check(layer.last_job() == "Recall", "Capture tapped while pads play: still keeps them");
    shell.console(now, [](Context& c) { c.stop(); });
    block(); block();
    tap_step(0); tap_step(0);
    now += 400; key(M::Capture, true); wait(500);
    check(!ui().fill && layer.last_job() == "Fill", "Capture held stopped: no Fill");
    key(M::Capture, false);

    // ------------------------------------------------ the Looper: the track buttons tracks, the loops by their pads
    on_track(5);
    shell.console(now, [](Context& c) { set_looper(c, true); });
    for (int n = 0; n < 16; ++n) { host.looper().service(); block(); }
    page(PageId::Looper);
    shell.console(now, [](Context& c) { c.ui.loop = 0; });
    press(M::Row3);
    check(ui().track == 2 && ui().loop == 0 && ui().page == PageId::Looper, "a track button on the Looper: that track, the loop as it was");
    wheel(1);
    check(ui().loop == 1, "the wheel picks the loop");
    key(M::Mute, true); press(M::Row4); key(M::Mute, false);
    check(project().tracks[3].mix.mute && !project().loop_mix[3].mute, "Mute held + a track button: that track");
    key(M::Mute, true); pad(2, true); pad(2, false); key(M::Mute, false);
    check(project().loop_mix[2].mute && !project().loop_mix[0].mute, "Mute held + a loop's pad: that loop");
    shifted([&] { key(M::Mute, true); pad(11, true); pad(11, false); key(M::Mute, false); });
    check(project().loop_mix[3].solo, "Shift + Mute held + a loop's pad: that loop alone");
    press(M::Mute);
    check(project().loop_mix[1].mute, "Mute tapped: the loop in hand");
    options();
    check(ui().loop_sheet, "Shift + the push on the Looper: the loop's sheet");
    press(M::Back);
    shell.console(now, [](Context& c) { set_looper(c, false); });
    for (int n = 0; n < 16; ++n) { host.looper().service(); block(); }

    // ------------------------------------------------ Song's options
    page(PageId::Song);
    shell.console(now, [](Context& c) { c.ui.song_cursor = 0; c.project.song.marker_count = 0; c.sync_song(); });
    options();
    check(row("MARKER") == 0 && row("COPY PART") > 0 && row("MOVE CLIP") > 0 && row("INSERT SCENE") > 0, "Song's options: " + rows());
    if (choose("MARKER")) {
        check(project().song.marker_count == 1 && row("MARKER INTRO") == 0, "MARKER: one put, named, the sheet open: " + rows());
        press(M::WheelPush);
        check(row("MARKER VERSE") == 0, "again: the next name");
    }
    press(M::Back);
    shell.console(now, [](Context& c) {
        c.track().pattern = 0; c.launch_scene(0);
        Clip clip; clip.track = 5; clip.pattern = 0; clip.bar = 0; clip.bars = 2;
        c.select_track(5); c.project.song.count = 0; c.project.song.place(clip); c.sync_song(); c.ui.song_cursor = 1;
    });
    options();
    if (choose("MOVE CLIP")) check(ui().copying == UiState::Copying::Bars && ui().moving, "MOVE CLIP: the clip in hand");
    press(M::Back);
    page(PageId::Song);
    shell.console(now, [](Context& c) { c.ui.stop_copying(); });
    options();
    if (choose("COPY PART")) check(ui().copying == UiState::Copying::Bars && !ui().moving, "COPY PART: the part in hand");
    shell.console(now, [](Context& c) { c.ui.stop_copying(); });
    check(layer.jobs_missing() == 0, "every job reached is done: " + layer.last_missing());
    shell.set_plugins(nullptr);
    return failed;
}

// The Move layer's arrangement and navigation (the 0.7 audit's, builder B): Session's Copy, Delete, slide and columns,
// stopped Session launching the transport, track buttons copying and deleting, Shift + Mute's solos first, Shift + a
// track button's colours, the Mixer's steps, rounds and doors, Back held and Back on the Overview, a locked Shift and
// the pads, a menu's steps; on a real shell, as the Move sends them. The failures, counted.
unsigned move_navigation() {
    auto owned_host = std::make_unique<EngineHost>();
    auto& host = *owned_host;
    auto owned_shell = std::make_unique<Shell>(host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns()); // tracks 1-6 used (6 a kit with a beat), the rest empty
    shell.load_engine();
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    shell.console(now, [](Context& c) { c.ui.settings.full_features = true; }); // the Move is always Full: the submixes
    using M = move_surface::Button;
    unsigned failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) { std::printf("MOVE_JOBS failed: %s\n", what); ++failed; }
    };
    std::array<int32_t, 2 * EngineHost::block> out {};
    auto block = [&] { host.render(out.data(), EngineHost::block, 1.0f); };
    auto send = [&](MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); };
    auto key = [&](M b, bool down) { send(move_key(b, down)); };
    auto press = [&](M b) { key(b, true); key(b, false); };
    auto pad = [&](unsigned physical, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(physical); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto step = [&](unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto tap_step = [&](unsigned n) { step(n, true); step(n, false); };
    auto wheel = [&](int delta) { MoveInput in; in.kind = MoveInput::Kind::Wheel; in.delta = delta; send(in); };
    auto shifted = [&](auto&& what) { now += 400; key(M::Shift, true); what(); key(M::Shift, false); }; // apart: no Shift lock
    auto wait = [&](uint32_t ms) { now += ms; layer.tick(now); };
    auto ui = [&] { UiState o; shell.console(now, [&](Context& c) { o = c.ui; }); return o; };
    auto project = [&] { Project o; shell.console(now, [&](Context& c) { o = c.project; }); return o; };
    auto undo_steps = [&] { return shell.console(now, [](Context& c) { return c.edits.size(); }); };
    auto stop = [&] { shell.console(now, [](Context& c) { c.stop(); }); block(); block(); };

    { // LOOP on a kit pad: off, on, ping-pong, Quantum, off
        auto with = [&](auto&& what) { return shell.console(now, what); };
        const uint8_t was = with([](Context& c) { const uint8_t t = c.ui.track; c.ui.track = 5; c.pad().set_loop(LoopWay::Off); return t; });
        auto state = [&] { return with([](Context& c) { return c.pad().loop_way(); }); };
        for (LoopWay expected : {LoopWay::On, LoopWay::PingPong, LoopWay::Quantum, LoopWay::Off, LoopWay::On}) {
            with([](Context& c) { c.toggle_loop(); return 0; });
            check(state() == expected, "LOOP goes off, on, ping-pong, Quantum, off");
        }
        with([&](Context& c) { c.pad().set_loop(LoopWay::Off); c.ui.track = was; return 0; });
    }

    // Load Kit with the buses its pads use (issue 109): one undo takes the kit and the bus back, redo brings both again.
    {
        auto kit = std::make_unique<Project>();
        load_sound(kit->tracks[0], EngineKind::Sampler, 0);
        std::snprintf(kit->samples.edit(0).path, sizeof(SampleRef::path), "/card/TOM.wav");
        kit->tracks[0].pads[0].sample = 0; kit->tracks[0].pads[0].sends[0] = 60; kit->tracks[0].pads[0].out = out_sub(1);
        kit->buses[0].fx.slots[0] = {uint8_t(EffectKind::Reverb), false, {70, 50, 40, 50, 0, 0}};
        kit->buses[0].level = 91; kit->subs[1].mix.level = 64;
        auto before = std::make_unique<Project>(project());
        auto edit = [&](auto&& what) { shell.console(now, what); block(); };
        auto bus_with = [&](const Project& p, unsigned level) { int n = -1; for (unsigned b = 0; b < bus_count; ++b) if (p.buses[b].level == level) n = int(b); return n; };
        const unsigned steps = unsigned(undo_steps());
        uint8_t was = 0;
        edit([&](Context& c) { // its sample is in the project already: this shell reads no files
            c.project.samples.edit(sample_slots - 1) = kit->samples[0];
            was = c.ui.track; c.ui.track = 10; c.load_kit(*kit, "TOMS");
        });
        auto p = std::make_unique<Project>(project());
        const int at = bus_with(*p, 91);
        check(undo_steps() == steps + 1, "a kit with its bus is one undo");
        check(at >= 0 && p->buses[unsigned(at)].fx.count() == 1 && p->tracks[10].pads[0].sends[unsigned(at)] == 60, "a kit's bus comes with it");
        check(p->tracks[10].pads[0].out && p->subs[p->tracks[10].pads[0].out - 1u].mix.level == 64, "a kit's submix comes with it");
        edit([](Context& c) { c.undo(); });
        *p = project();
        check(bus_with(*p, 91) < 0 && !p->tracks[10].pads[0].used(), "undo takes the kit and its bus back");
        for (unsigned b = 0; b < bus_count; ++b) check(p->buses[b].fx.count() == before->buses[b].fx.count() && p->buses[b].level == before->buses[b].level, "undo leaves the buses as they were");
        for (unsigned n = 0; n < sub_count; ++n) check(p->subs[n].plain() == before->subs[n].plain(), "undo leaves the submixes as they were");
        edit([](Context& c) { c.redo(); });
        check(bus_with(project(), 91) == at, "redo brings the bus again");
        edit([](Context& c) { c.undo(); });
        edit([&](Context& c) { c.load_kit(*kit, "TOMS", false); }); // SEND FX off: the pads' sends go to the project's own buses
        *p = project();
        check(bus_with(*p, 91) < 0 && p->tracks[10].pads[0].sends[0] == 60, "SEND FX off leaves the buses alone");
        edit([&](Context& c) { c.undo(); });
        // Issue 181, from the Samples browser onto an empty kit: a kit of one filled bank loads at once, one of two opens
        // LOAD KIT on WHOLE KIT; onto a kit with sounds it opens on LOAD, as before.
        edit([&](Context& c) { load_sound(c.project.tracks[10], EngineKind::Sampler, 0); c.kit_ask = true; c.load_kit(*kit, "TOMS"); });
        check(!ui().sheet_open && project().tracks[10].pads[0].used(), "a kit of one bank onto an empty kit loads at once");
        edit([&](Context& c) { c.undo(); kit->tracks[0].pads[16].sample = 0; c.kit_ask = true; c.load_kit(*kit, "TOMS"); });
        check(ui().sheet_open && ui().sheet_row == 1 && !project().tracks[10].pads[0].used(), "a kit of two banks onto an empty kit asks, on WHOLE KIT");
        edit([&](Context& c) { c.ui.kit_sheet.into.fill(-1); c.ui.kit_sheet.into[2] = 1; c.load_kit_banks(); });
        *p = project();
        check(p->tracks[10].pads[32].used() && !p->tracks[10].pads[0].used() && !p->tracks[10].pads[16].used(), "its bank B into bank C alone");
        edit([&](Context& c) { c.kit_ask = true; c.load_kit(*kit, "TOMS"); });
        check(ui().sheet_open && ui().sheet_row == 0, "onto a kit with sounds LOAD KIT opens on LOAD");
        edit([&](Context& c) { c.ui.sheet_open = false; c.kit_held.reset(); c.undo(); c.project.tracks[10] = before->tracks[10];
                               c.ui.track = was; c.project.samples.edit(sample_slots - 1) = SampleRef {}; });
    }

    // Session: stopped, a pad launches its pattern and the transport starts with it.
    shell.console(now, [](Context& c) { c.open(PageId::Patterns); c.ui.track_bank = 0; c.ui.session_page = 0; });
    check(!host.playing(), "stopped before Session's pad");
    pad(24, true); pad(24, false); block(); block();
    check(host.playing(), "stopped, a Session pad starts the transport");
    stop();
    // A pad held + a pad of another row launches that one (a scene slid); of its own row, a chain.
    pad(24, true); pad(19, true); pad(19, false); pad(24, false); block();
    check(project().tracks[1].pattern == 3, "a pad held + a pad of another row launches its pattern");
    stop();
    // Copy on Session duplicates the selected pattern into the next empty one; Delete clears it.
    shell.console(now, [](Context& c) { c.select_track(0); c.pick(0, 0); });
    press(M::Copy);
    {
        const Project p = project();
        check(p.tracks[0].pattern != 0 && shell.console(now, [&](Context& c) { return c.patterns.at[0][p.tracks[0].pattern].events.size(); })
                                              == shell.console(now, [](Context& c) { return c.patterns.at[0][0].events.size(); }),
              "Copy on Session: the pattern duplicated and picked");
    }
    press(M::Delete);
    check(shell.console(now, [](Context& c) { return c.pattern().events.empty(); }), "Delete on Session: the pattern cleared");
    // Shift + Copy: the column copied into the next empty one (one undo step); Shift + Delete: the column cleared.
    {
        const auto steps = undo_steps();
        shifted([&] { press(M::Copy); });
        check(layer.last_job() == "CopyColumn" && undo_steps() == steps + 1, "Shift + Copy on Session: the column copied, one undo step");
        shifted([&] { press(M::Delete); });
        check(layer.last_job() == "ClearColumn", "Shift + Delete on Session: the column cleared");
    }
    // Note/Session from Sequences goes to Play, as from Patterns.
    shell.console(now, [](Context& c) { c.open(PageId::Scenes); });
    press(M::Menu);
    check(ui().page == PageId::Stage, "Note/Session on Sequences: Play");

    // Copy held + a track button, then another: that track copied there, one undo step, nothing asked.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(0); c.ui.track_bank = 1; clear_track(c, 6); });
    check(!project().tracks[6].used(), "track 7 empty");
    shell.console(now, [](Context& c) { c.ui.track_bank = 1; });
    {
        const auto steps = undo_steps();
        key(M::Copy, true); press(M::Row2); press(M::Row3); key(M::Copy, false); // tracks 6 and 7 of the second bank
        check(project().tracks[6].used() && project().tracks[6].engine == project().tracks[5].engine && undo_steps() == steps + 1,
              "Copy + a track button, then another: the track copied, one undo step");
        check(ui().ask == UiState::Ask::None, "nothing asked");
        // Delete held + a track button: that track cleared (asked where Melodee asks: the same button says yes).
        key(M::Delete, true); press(M::Row3);
        if (ui().ask == UiState::Ask::ClearTrack) press(M::Row3);
        key(M::Delete, false);
        check(!project().tracks[6].used(), "Delete + a track button: the track cleared");
    }
    shell.console(now, [](Context& c) { c.ui.track_bank = 0; c.select_track(0); });
    // Shift + a track button: its options, COLOUR first, the track selected staying so.
    shifted([&] { press(M::Row3); });
    press(M::WheelPush);
    check(ui().colour_sheet && ui().colour_track == 2 && ui().track == 0, "its options, COLOUR: its colour sheet, the selection kept");
    press(M::Back);
    check(!ui().colour_sheet, "Back closes the colour sheet");
    // Issue 179: with Seq Record on, a track's mute goes into the clip that track plays, whichever track is selected;
    // the mute heard then follows it, and a press turns what is heard. All of it is part of the take's one undo.
    {
        auto points = [&](unsigned t) {
            return shell.console(now, [&](Context& c) {
                std::vector<MotionPoint> out;
                for (const auto& m : c.patterns.at[t][c.host.pattern_of(t)].motion) if (m.param == motion_track_mute) out.push_back(m);
                return out;
            });
        };
        auto mute = [&] { shell.console(now, [](Context& c) { c.ui.page = PageId::Mixer; c.ui.mixer_bank = 0; mute_pad(c, 1, false); }); block(); block(); };
        auto run = [&](uint32_t tick) { for (unsigned n = 0; n < 4000 && host.position_of(1) < int(tick); ++n) block(); };
        auto heard = [&] { return shell.console(now, [](Context& c) { return c.track_muted(1); }); };
        shell.console(now, [](Context& c) {
            c.select_track(0);
            auto& p = c.patterns.at[1][c.project.tracks[1].pattern];
            p = Pattern {}; p.free = false; p.length = c.project.bar_ticks();
            Event e; e.length = p.q(); e.key = 60; e.velocity = 100; p.add(e);
            c.sync_pattern(1, c.project.tracks[1].pattern);
            c.close_gesture();
            c.ui.settings.count_in = false; c.ui.settings.mute_quantize = false;
            c.play(); c.set_recording(true);
        });
        block(); block();
        const auto steps = undo_steps();
        run(1000); mute();
        check(points(1).size() == 1 && points(1)[0].value == 1 && points(1)[0].tick >= 1000 && points(1)[0].tick < 1100, "a track muted while recording: its own clip holds it");
        check(points(0).empty() && heard(), "not the selected track's, and it is heard");
        run(2000); mute();
        check(points(1).size() == 2 && points(1)[1].value == 0 && !heard(), "unmuted: a second point");
        shell.console(now, [](Context& c) { c.set_recording(false); });
        check(undo_steps() == steps + 1, "the mutes are one undo step");
        run(3500); for (unsigned n = 0; n < 4000 && host.position_of(1) > 1200; ++n) block();
        run(1200);
        check(heard() && !project().tracks[1].mix.mute, "the next pass: muted by the clip, not as set");
        mute();
        check(!heard() && points(1).size() == 2, "a press turns what is heard; Seq Record off, nothing is written");
        stop();
        check(!heard(), "stopped: as set");
        shell.console(now, [](Context& c) { c.undo(); });
        check(points(1).empty(), "undo: the clip as before the take");
        shell.console(now, [](Context& c) { c.redo(); });
        check(points(1).size() == 2, "redo: both points back");
        shell.console(now, [](Context& c) { c.undo(); });
    }
    // Shift + Mute: the solos first, then every mute.
    shell.console(now, [](Context& c) { c.set_solo(0, true); c.set_mute(2, true); });
    shifted([&] { press(M::Mute); });
    check(!project().tracks[0].mix.solo && project().tracks[2].mix.mute, "Shift + Mute with a solo: only the solos go");
    shifted([&] { press(M::Mute); });
    check(!project().tracks[2].mix.mute, "Shift + Mute again: every mute goes");
    // A kit with its pads muted by hand down to one is no pad solo: Shift + Mute takes every mute off, the track's too.
    shell.console(now, [](Context& c) {
        c.open(PageId::Stage); c.select_track(5);
        auto& t = c.track();
        bool first = true;
        for (unsigned n = 0; n < sampler_pads; ++n) if (t.pads[n].used()) { t.set_pad_muted(n, !first); first = false; }
        c.set_mute(2, true);
    });
    {
        auto kit_muted = [&] {
            const Track t = project().tracks[5];
            unsigned used = 0, muted = 0;
            for (unsigned n = 0; n < sampler_pads; ++n) if (t.pads[n].used()) { ++used; muted += t.pad_muted(n); }
            return used >= 2 ? muted : 99u;
        };
        check(kit_muted() >= 1 && kit_muted() != 99u, "a kit with pads muted by hand, one sounding");
        shifted([&] { press(M::Mute); });
        check(kit_muted() == 0 && !project().tracks[2].mix.mute, "Shift + Mute on pads muted by hand: every mute goes, not a solo's");
        // A pad soloed (Shift + Mute held + a pad): Shift + Mute takes the solo alone, the track's mute stays.
        shell.console(now, [](Context& c) { c.set_mute(2, true); c.track().last_pad = 0; });
        const unsigned kit = shell.console(now, [](Context& c) { return view_kit_pad(c.track(), c.ui, move::kit_pad(0)); });
        now += 400; key(M::Shift, true); key(M::Mute, true); pad(0, true); pad(0, false); key(M::Mute, false); key(M::Shift, false);
        check(pad_soloed(project().tracks[5], kit), "Shift + Mute + a pad: that pad soloed");
        shifted([&] { press(M::Mute); });
        check(kit_muted() == 0 && project().tracks[2].mix.mute, "Shift + Mute after a pad solo: the solo goes, the track's mute stays");
        shifted([&] { press(M::Mute); });
        check(!project().tracks[2].mix.mute, "Shift + Mute again: the mute goes");
    }

    // The Mixer: Copy + a step, then another, copies a track (the first step the source, not track 1).
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(0); clear_track(c, 8); });
    shifted([&] { tap_step(3); });
    check(ui().page == PageId::Mixer, "Shift + Step 4: the Mixer");
    key(M::Copy, true); tap_step(2); tap_step(8); key(M::Copy, false);
    check(project().tracks[8].used() && project().tracks[8].engine == project().tracks[2].engine, "Copy + a step, then another, on the Mixer: copied");
    { // Delete + a step on the Mixer, asked (the stock profile asks first): another step leaves the pattern under the
      // question alone, Copy + a step copies nothing, the same step says yes.
        const AppProfile profile = app_profile();
        app_profile().stock_sequencer = true;
        key(M::Delete, true); tap_step(8);
        check(ui().ask == UiState::Ask::ClearTrack && ui().ask_target == 8, "Delete + a step on the Mixer: asked first");
        const auto events = shell.console(now, [](Context& c) { return c.patterns.at[8][c.project.tracks[8].pattern].events.size(); });
        tap_step(4);
        check(ui().ask == UiState::Ask::ClearTrack && project().tracks[8].used()
                  && shell.console(now, [](Context& c) { return c.patterns.at[8][c.project.tracks[8].pattern].events.size(); }) == events,
              "Delete + another step under the question: nothing erased, still asked");
        key(M::Delete, false);
        const std::string before = layer.last_job();
        key(M::Copy, true); tap_step(4); key(M::Copy, false);
        check(layer.last_job() == before && ui().ask == UiState::Ask::ClearTrack, "Copy + a step under the question: nothing");
        key(M::Delete, true); tap_step(8); key(M::Delete, false);
        app_profile() = profile;
        check(ui().ask == UiState::Ask::None && !project().tracks[8].used(), "Delete + the same step again: yes, the track cleared");
    }
    tap_step(9); // an empty track: selected only
    check(ui().track == 9 && ui().page == PageId::Mixer, "a step on an empty track on the Mixer: selected, no new-track sheet");
    // The submixes: steps 1-8 are S1-S8; Mute + a step mutes one.
    press(M::Right); press(M::Right);
    check(ui().mixer_bank == 1, "Right twice: the submixes");
    tap_step(1);
    check(mixer_strip(ui()) == strip_sub(1), "a step on the submixes picks S2");
    key(M::Mute, true); tap_step(2); key(M::Mute, false);
    check(project().subs[2].mix.mute, "Mute + a step on the submixes mutes S3");
    // A track button held: the steps are the sixteen tracks there too.
    key(M::Row1, true); tap_step(4);
    check(ui().track == 4 && mixer_strip(ui()) != strip_sub(4), "a track button held + a step on the submixes: track 5 picked");
    key(M::Mute, true); tap_step(5); key(M::Mute, false);
    check(project().tracks[5].mix.mute && !project().subs[5].mix.mute, "a track button held + Mute + a step on the submixes: track 6 muted");
    key(M::Mute, true); tap_step(5); key(M::Mute, false);
    key(M::Row1, false);
    check(!project().tracks[5].mix.mute, "again: unmuted");
    press(M::Left);
    // The Mixer's list of the pages behind it, then out, where it was opened.
    shifted([&] { tap_step(3); });
    check(ui().options == UiState::Options::MixPages, "Shift + Step 4 on the Mixer: the pages behind it");
    shifted([&] { tap_step(3); });
    check(ui().page == PageId::Stage, "Shift + Step 4 on the list: out of the Mixer");

    // Tempo: Step 5 the tempo, Step 7 the swing on the wheel; the same step closes it.
    shifted([&] { tap_step(4); });
    check(ui().page == PageId::Tempo && !ui().tempo_swing, "Shift + Step 5: Tempo, the tempo in focus");
    shifted([&] { tap_step(6); });
    check(ui().page == PageId::Tempo && ui().tempo_swing, "Shift + Step 7 on Tempo: the swing in focus");
    {
        const unsigned swing = project().swing;
        wheel(2);
        check(unsigned(project().swing) == std::min(swing + 2, 75u), "the wheel turns the swing");
        // A sheet over Tempo (the colour sheet, the undo list) takes the wheel: the swing stays.
        const unsigned now_swing = project().swing;
        shell.console(now, [](Context& c) { c.ui.colour_sheet = true; c.ui.colour_track = 0; });
        wheel(-2);
        shell.console(now, [](Context& c) { c.ui.colour_sheet = false; c.ui.history = true; });
        wheel(-2);
        shell.console(now, [](Context& c) { c.ui.history = false; });
        check(unsigned(project().swing) == now_swing && ui().page == PageId::Tempo, "a sheet over Tempo: the wheel leaves the swing");
    }
    // A step on a menu leaves the pattern under it as it is.
    {
        const auto before = shell.console(now, [](Context& c) { return c.pattern().events.size(); });
        tap_step(5);
        check(shell.console(now, [](Context& c) { return c.pattern().events.size(); }) == before, "a step on Tempo: no note put");
    }
    shifted([&] { tap_step(6); });
    check(ui().page != PageId::Tempo, "Shift + Step 7 again: Tempo closed");

    // Back held in Chop: the press leaves Chop, holding on goes nowhere further (only Back's own press keeps its hold).
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open(PageId::Mixer); c.open(PageId::Chop); });
    if (ui().page == PageId::Chop) {
        key(M::Back, true); wait(500); key(M::Back, false);
        check(ui().page == PageId::Mixer && layer.last_job() == "LeaveChop", "Back held in Chop: out of Chop alone, not to Play");
    } else check(false, "Chop opened");
    // Shift + Loop on Session: the clip's options (Patterns is Session's grid, no editor to leave); again closes them.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open(PageId::Patterns); });
    shifted([&] { press(M::Loop); });
    check(ui().options == UiState::Options::Clip && ui().page == PageId::Patterns, "Shift + Loop on Session: the clip's options");
    shifted([&] { press(M::Loop); });
    check(ui().options == UiState::Options::None && ui().page == PageId::Patterns, "again: closed, Session still there");
    // Song's options: MARKER puts one, again its next name, each push one undo step.
    shell.console(now, [](Context& c) {
        c.open(PageId::Stage); c.open(PageId::Song);
        c.ui.song_cursor = 0; c.project.song.marker_count = 0; c.sync_song();
    });
    shifted([&] { press(M::WheelPush); });
    {
        auto marker = [&] { const Project p = project(); return p.song.marker_count ? std::string(p.song.markers[0].name) : std::string("?"); };
        press(M::WheelPush);
        const std::string first = marker();
        check(first != "?", "Song's options, MARKER: a marker");
        press(M::WheelPush);
        check(marker() != first, "again: the marker's next name");
        press(M::Back); press(M::Undo);
        check(marker() == first, "a step of the marker's name is one undo step");
    }

    // Back held goes to Play from any depth (the press has gone up one level first).
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open(PageId::Mixer); c.open(PageId::Song); });
    key(M::Back, true); wait(500); key(M::Back, false);
    check(ui().page == PageId::Stage && layer.last_job() == "BackToPlay", "Back held: Play");
    // The Overview: Shift + Step 1 again closes it; Back held leaves for Play, nothing opened. Opened, its pads are kept
    // in the folders from now on (the store's overview_in_use(); before, nothing is written there).
    auto store = std::make_unique<ProjectStore>();
    shell.console(now, [&](Context& c) { c.store = store.get(); });
    check(!store->overview_in_use(), "the Overview not yet in use");
    shifted([&] { tap_step(0); });
    check(ui().page == PageId::Overview, "Shift + Step 1: the Overview");
    check(store->overview_in_use(), "the Overview opened: in use");
    shell.console(now, [](Context& c) { c.store = nullptr; });
    { // Only the Overview's own requests mark it in use: a claimed pad, a copy onto a pad; a plain copy, a rename or a
      // removal (the MPC's Project list) do not.
        auto plain = std::make_unique<ProjectStore>();
        plain->duplicate("/nowhere/A.mldp"); plain->rename("/nowhere/A.mldp", "B"); plain->remove("/nowhere/B.mldp");
        check(!plain->overview_in_use(), "a copy, a rename, a removal: the Overview not in use");
        plain->claim_pad("/nowhere/A.mldp", 2);
        check(plain->overview_in_use(), "a pad claimed: in use");
        auto copied = std::make_unique<ProjectStore>();
        copied->duplicate("/nowhere/A.mldp", 3);
        check(copied->overview_in_use(), "a copy onto a pad: in use");
    }
    shifted([&] { tap_step(0); });
    check(ui().page != PageId::Overview, "Shift + Step 1 again: closed");
    shifted([&] { tap_step(0); });
    {
        const std::string name = project().name;
        key(M::Back, true); wait(500); key(M::Back, false);
        check(ui().page == PageId::Stage && std::string(project().name) == name && ui().overview_new < 0, "Back held on the Overview: Play, nothing opened");
    }

    // A locked Shift: Shift + a step still one-handed; a kit's pad still plays it (not picked quietly), its light blinks.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(5); c.track().last_pad = 2; });
    now += 400; press(M::Shift); press(M::Shift);
    {
        MoveLights a, b;
        layer.lights(a, 0); layer.lights(b, 300);
        check(a.button_at(M::Shift) != b.button_at(M::Shift), "a locked Shift's light blinks");
    }
    pad(0, true); pad(0, false);
    check(layer.last_job() == "PlayPad" && project().tracks[5].last_pad == 0, "a locked Shift: a kit's pad plays");
    // Typing: the pads' letters are capitals.
    shell.console(now, [](Context& c) { c.name_track(0); c.ui.name.set(""); });
    pad(24, true); pad(24, false);
    {
        const std::string typed = ui().name.text;
        check(!typed.empty() && typed[0] >= 'A' && typed[0] <= 'Z', "a locked Shift: typing's letters are capitals");
    }
    shell.console(now, [](Context& c) { c.cancel_name(); });
    press(M::Shift); // unlocked
    check(layer.jobs_missing() == 0, "every navigation job reached is done");
    if (layer.jobs_missing()) std::printf("MOVE_JOBS missing: %u, last %s\n", layer.jobs_missing(), layer.last_missing().c_str());
    return failed;
}

// A card with the project "Mine" open, its sample in its own folder, and beside it "Other" and a folder "Set".
struct ProjectFileBench {
    std::unique_ptr<EngineHost> host = std::make_unique<EngineHost>();
    std::unique_ptr<ProjectStore> store = std::make_unique<ProjectStore>();
    std::unique_ptr<Shell> shell = std::make_unique<Shell>(*host);
    const Platform& platform;
    std::filesystem::path root;
    uint32_t now = 1000;
    template <class F> auto with(F&& what) { return shell->console(now += 5, what); }
    ProjectFileBench(const Platform& p, const std::filesystem::path& r) : platform(p), root(r) {
        std::error_code e;
        std::filesystem::remove_all(root, e);
        std::filesystem::create_directories(root / "Set", e);
        std::filesystem::create_directories(root / "Mine Samples", e);
        std::ofstream(root / "Mine Samples" / samples_folder_mark);
        std::ofstream(root / "Mine Samples" / "Kick.wav") << "a sound";
        starter_project(shell->project(), shell->patterns());
        shell->set_store(store.get());
        with([&](Context& c) {
            const unsigned kick = c.project.tracks[5].pads[0].sample;
            for (unsigned n = 0; n < sample_slots; ++n) // no other file: the starter project's are not here
                if (n == kick || (c.project.samples[n].used() && c.project.samples[n].path[0] == '/'))
                    std::snprintf(c.project.samples.edit(n).path, sizeof(SampleRef::path), "%s", (root / "Mine Samples" / "Kick.wav").c_str());
        });
        card(); // finds the folder
        with([&](Context& c) { c.ui.settings.autosave = false; c.project.tempo = 1000; c.save_project_to(at("Other")); });
        card();
        with([&](Context& c) { c.project.tempo = 1200; c.project_path = at("Mine"); c.save_project(); });
        settle();
    }
    std::string at(const std::string& name) const { return (root / (name + ".mldp")).string(); }
    void card() { for (int n = 0; n < 8; ++n) store->service(platform); } // the service thread: every request done
    void tick() { SurfaceLights lights; shell->lights(lights, now += 5); } // the MIDI thread: what came of them
    void settle() { card(); tick(); }
    void rename(const std::string& path, const char* name) {
        with([&](Context& c) { c.rename_project(path, "x"); c.ui.name.set(name); c.finish_name(); });
    }
    void save_as(const char* name) { with([&](Context& c) { c.name_project(true); c.ui.name.set(name); c.finish_name(); }); settle(); }
    bool asks() { return with([](Context& c) { return c.ui.ask == UiState::Ask::ReplaceProject; }); }
    void answer(SurfaceButton key) { with([&](Context& c) { ask_button(c, key); }); settle(); }
    void move(const std::string& path, const char* folder) { with([&](Context& c) { c.store->move(path, folder); c.store->list(""); }); }
    void edit(unsigned bpm) { with([&](Context& c) { c.project.tempo = uint16_t(bpm * 10); c.dirty = true; }); }
    std::string path() { return with([](Context& c) { return c.project_path; }); }
    std::string name() { return with([](Context& c) { return std::string(c.project.name); }); }
    std::string sample() { return with([](Context& c) { return std::string(c.project.samples[c.project.tracks[5].pads[0].sample].path); }); }
    std::string message() { ProjectStore::View v; store->view(v); return v.message; }
    int tempo(const std::string& path) const { // of a file; 0 not there
        std::ifstream in(path, std::ios::binary);
        const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(in), {});
        auto project = std::make_unique<Project>();
        auto patterns = std::make_unique<PatternBank>();
        return !bytes.empty() && load_project(bytes, *project, *patterns).empty() ? project->tempo / 10 : 0;
    }
};

// The open project and its file (shell/project_store.h): a rename or a move asked for on the MIDI thread is done later,
// on the service thread, and may be refused. The project follows its file only once that is done, so a save never lands
// on another project's file. Real files in a folder of their own; the failures, counted.
unsigned project_file_jobs() {
    namespace fs = std::filesystem;
    using Bench = ProjectFileBench;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: a project's file, %s\n", what.c_str()); ++failed; }
    };
    const fs::path top = fs::temp_directory_path() / ("melodee-project-files-" + std::to_string(::getpid()));
    const fs::path root = top / "Projects";
    std::error_code error;
    fs::remove_all(top, error);
    const char* env = std::getenv("MELODEE_PROJECTS");
    const std::string env_before = env ? env : "";
    ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
    const Platform platform(top / "sys", top / "proc"); // no card of its own

    { // The case itself, on a save and on a background save, before the card answered and after.
        for (bool background : {false, true}) for (bool answered : {false, true}) {
            Bench b(platform, root);
            const std::string how = std::string(background ? "autosave" : "save") + (answered ? "" : " before the answer");
            check(b.tempo(b.at("Other")) == 100 && b.tempo(b.at("Mine")) == 120 && b.path() == b.at("Mine"), "the two projects there");
            b.rename(b.at("Mine"), "Other");
            if (answered) b.settle();
            b.edit(140);
            b.with([&](Context& c) { if (background) c.autosave(); else c.save_project(); });
            b.settle();
            check(b.tempo(b.at("Other")) == 100, "renamed to a name another has, " + how + ": the other project as it was");
            check(b.tempo(b.at("Mine")) == 140, "renamed to a name another has, " + how + ": into its own file");
            check(b.path() == b.at("Mine") && b.name() == "Mine", "renamed to a name another has, " + how + ": path and name kept");
            check(b.sample() == (root / "Mine Samples" / "Kick.wav").string(), "renamed to a name another has, " + how + ": samples folder kept");
            check(b.message() == "A project has that name", "renamed to a name another has, " + how + ": said");
        }
    }
    { // The card cannot rename it (its file is gone).
        Bench b(platform, root);
        fs::remove(b.at("Mine"), error);
        b.rename(b.at("Mine"), "New");
        b.settle();
        check(b.path() == b.at("Mine") && b.name() == "Mine" && b.sample() == (root / "Mine Samples" / "Kick.wav").string(), "not renamed: all as it was");
        check(b.message() == "Could not rename", "not renamed: said");
    }
    { // Renamed: the project follows, and a save asked for before the card had done it goes into the renamed file.
        Bench b(platform, root);
        b.rename(b.at("Mine"), "New");
        b.settle();
        check(b.path() == b.at("New") && b.name() == "New", "renamed: path and name");
        check(b.sample() == (root / "New Samples" / "Kick.wav").string() && fs::exists(b.sample(), error), "renamed: the samples folder with it");
        b.rename(b.at("New"), "Newer");
        b.edit(150);
        b.with([](Context& c) { c.save_project(); });
        b.settle();
        check(b.path() == b.at("Newer") && b.tempo(b.at("Newer")) == 150, "a save right after a rename: in the renamed file");
        check(!fs::exists(b.at("New"), error) && !fs::exists(root / "New Samples", error), "a save right after a rename: nothing under the old name");
        check(fs::exists(root / "Newer Samples" / "Kick.wav", error), "a save right after a rename: its sample kept");
        b.rename(b.at("Newer"), "One"); // twice before the shell looks
        b.card();
        b.rename(b.at("One"), "Two");
        b.settle();
        check(b.path() == b.at("Two") && b.name() == "Two", "renamed twice: the last name");
    }
    { // Another project renamed: the open one stays.
        Bench b(platform, root);
        b.rename(b.at("Other"), "Else");
        b.settle();
        check(b.path() == b.at("Mine") && b.name() == "Mine" && fs::exists(b.at("Else"), error), "another project renamed: the open one as it was");
    }
    { // Moved to a folder; a save asked for before the card had done it; the folder has one of that name.
        Bench b(platform, root);
        fs::copy_file(b.at("Other"), b.at("Set/Mine"), error);
        b.move(b.at("Mine"), "Set");
        b.edit(150);
        b.with([](Context& c) { c.save_project(); });
        b.settle();
        check(b.tempo(b.at("Set/Mine")) == 100, "moved where one has its name: that one as it was");
        check(b.path() == b.at("Set/Mine 2") && b.name() == "Mine 2" && b.tempo(b.at("Set/Mine 2")) == 150, "moved where one has its name: the number after it, the save in it");
        check(!fs::exists(b.at("Mine"), error) && !fs::exists(root / "Mine Samples", error), "moved: nothing left where it was");
        // A later project saved where it was is a project of its own.
        b.with([&](Context& c) { c.new_project(); c.project.tempo = 900; c.save_project_to(c.store->named_path("Mine")); });
        b.settle();
        b.edit(95);
        b.with([](Context& c) { c.save_project(); });
        b.settle();
        check(b.path() == b.at("Mine") && b.tempo(b.at("Mine")) == 95, "a new project where a moved one was: its own file");
        check(b.tempo(b.at("Set/Mine 2")) == 150, "a new project where a moved one was: the moved one as it was");
    }
    { // A move the card cannot do.
        Bench b(platform, root);
        fs::remove(b.at("Mine"), error);
        b.move(b.at("Mine"), "Set");
        b.settle();
        check(b.path() == b.at("Mine") && b.message() == "Could not move", "not moved: as it was, and said");
    }
    { // Issue 182: STARRED and RECENT.
        Bench b(platform, root);
        fs::remove(top / "StarredProjects.txt", error);
        fs::remove(top / "RecentProjects.txt", error);
        b.store = std::make_unique<ProjectStore>(); // a start without the lists' files
        b.with([&](Context& c) { c.store = b.store.get(); });
        b.shell->set_store(b.store.get());
        b.settle();
        auto rows = [&] { ProjectStore::View v; b.store->view(v); sort_projects(v, false); return v.entries; };
        auto names = [&] { std::string all; for (const auto& e : rows()) all += (all.empty() ? "" : ",") + e.name; return all; };
        auto show = [&](const std::string& folder) { b.with([&](Context& c) { c.ui.page = PageId::Project; c.ui.project_list = c.project_list_opened = true; c.ui.sheet_open = false; c.project_folder = folder; c.store->list(folder); }); b.settle(); };
        auto hand = [&](const std::string& name) { b.with([&](Context& c) { const auto r = rows(); for (size_t n = 0; n < r.size(); ++n) if (r[n].name == name) c.ui.project_cursor = uint16_t(n + 1); }); };
        auto key = [&](int k, bool shift) { b.with([&](Context& c) { c.ui.shift = shift; project_page.soft(c, k); c.ui.shift = false; }); b.settle(); };
        show("");
        check(rows().size() > 2 && rows()[0].list == 1 && rows()[1].list == 2 && rows()[2].name == "Set", "STARRED and RECENT lead the list, then folders");
        check(rows()[1].projects == 1, "RECENT without its file: the project last open");
        show("Set");
        check(rows().empty(), "no lists in a folder of the projects'");
        show("");
        hand("Other");
        key(2, true);
        check(rows()[0].projects == 1, "Shift + B3: one starred");
        hand("STARRED");
        key(2, false);
        check(names() == "Other" && b.with([](Context& c) { return c.project_folder; }) == starred_projects, "STARRED opened: its project");
        b.move(b.at("Other"), "Set");
        b.with([&](Context& c) { c.store->rename(b.at("Set/Other"), "Song"); });
        show(starred_projects);
        check(names() == "Song" && rows()[0].path == b.at("Set/Song"), "a starred project moved and renamed: still there");
        hand("Song");
        b.with([&](Context& c) { c.store->duplicate(rows()[0].path); });
        b.settle();
        check(fs::exists(b.at("Set/Song copy"), error) && !fs::exists(b.at("Song copy"), error), "duplicated from STARRED: beside it");
        b.with([&](Context& c) { c.store->load(b.at("Set/Song")); });
        b.settle(); b.settle();
        show(recent_projects);
        check(names() == "Song,Mine", "RECENT: the last opened first");
        hand("Song");
        b.with([](Context& c) { project_erase(c); });
        b.settle();
        check(names() == "Mine" && fs::exists(b.at("Set/Song"), error), "Erase on RECENT: off it, the file kept");
        b.with([&](Context& c) { c.project_list_from.clear(); project_folder_up(c); });
        b.settle();
        check(b.with([](Context& c) { return c.project_folder.empty() && c.ui.project_cursor == 2; }), "BACK from RECENT: on its row");
        b.with([&](Context& c) { c.store->remove(b.at("Set/Song")); });
        b.settle();
        show(starred_projects);
        check(rows().empty(), "a starred project deleted: off the list");
        show(recent_projects);
        b.with([](Context& c) { c.name_project(true); c.ui.name.set("New one"); c.finish_name(); });
        b.settle();
        check(fs::exists(b.at("New one"), error), "SAVE AS with RECENT open: into the projects' own folder");
        auto again = std::make_unique<ProjectStore>(); // the next start
        for (int n = 0; n < 8; ++n) again->service(platform);
        again->list(recent_projects);
        for (int n = 0; n < 8; ++n) again->service(platform);
        ProjectStore::View v;
        again->view(v);
        check(v.entries.size() == 2 && v.entries[0].name == "New one" && v.entries[1].name == "Mine", "the next start: RECENT as it was");
    }
    { // Issue 187: opened on the track it was saved on; one saved on track 1 on that.
        Bench b(platform, root);
        b.with([](Context& c) { c.select_track(5); c.save_project(); });
        b.settle();
        b.with([&](Context& c) { c.store->load(b.at("Other")); });
        b.settle();
        check(b.path() == b.at("Other") && b.with([](Context& c) { return c.ui.track; }) == 0, "opened: track 1, as it was saved");
        b.with([&](Context& c) { c.store->load(b.at("Mine")); });
        b.settle();
        check(b.path() == b.at("Mine") && b.with([](Context& c) { return c.ui.track; }) == 5, "opened: the track it was saved on");
    }
    { // Issue 201: opened in the mode it was saved in, SEQ (on Scenes, or Clips with Scenes Off) or SAMPLE.
        Bench b(platform, root);
        auto page = [&] { return b.with([](Context& c) { return c.ui.page; }); };
        auto opened = [&](const char* name) { b.with([&](Context& c) { c.store->load(b.at(name)); }); b.settle(); return page(); };
        for (bool scenes : {true, false}) {
            b.with([&](Context& c) { c.ui.settings.sequences = scenes; c.open(PageId::Roll); c.open(PageId::Project); c.save_project(); });
            b.settle();
            check(opened("Other") == PageId::Stage, "saved in SAMPLE: opened on Stage");
            check(opened("Mine") == (scenes ? PageId::Scenes : PageId::Patterns), "saved in SEQ, from the Project page: opened in SEQ");
            check(b.with([](Context& c) { return back_target(c.ui) == PageId::Stage && !c.dirty; }), "and Back goes to Stage, nothing changed");
        }
        b.with([](Context& c) { c.open(PageId::Stage); c.save_project(); });
        b.settle();
        opened("Other");
        check(opened("Mine") == PageId::Stage, "saved in SAMPLE again: opened on Stage");
    }
    { // Saved under a name that is taken: on the card, by a save still waiting for it, and by a rename still waiting.
        Bench b(platform, root);
        b.with([](Context& c) { c.project.tempo = 1300; });
        b.save_as("Other");
        check(b.asks() && b.path() == b.at("Mine"), "Save As a name another has: asks");
        b.answer(SurfaceButton::TopMiddle);
        check(b.tempo(b.at("Other")) == 100 && b.path() == b.at("Other 2") && b.tempo(b.at("Other 2")) == 130, "Save As a name another has, KEEP BOTH: the number after it");
        b.with([&](Context& c) { c.project.tempo = 1310; c.save_project_to(c.store->named_path("Song")); c.new_project(); });
        b.with([&](Context& c) { c.project.tempo = 1320; c.save_project_to(c.store->path_in("", "Song")); });
        b.settle();
        check(b.tempo(b.at("Song")) == 131 && b.tempo(b.at("Song 2")) == 132, "a name a save is on its way to: the number after it");
        b.rename(b.at("Other"), "Tune");
        b.with([&](Context& c) { c.new_project(); c.project.tempo = 1330; c.save_project_to(c.store->named_path("Tune")); });
        b.settle();
        check(b.tempo(b.at("Tune")) == 100 && b.tempo(b.at("Tune 2")) == 133, "a name a rename is on its way to: the number after it");
    }
    { // Issue 183: over another project. Its samples go; one of the same name, newer, is not taken for this one's.
        Bench b(platform, root);
        const fs::path samples = root / "Other Samples";
        auto words = [&](const fs::path& file) { std::ifstream in(file); return std::string(std::istreambuf_iterator<char>(in), {}); };
        fs::create_directories(samples, error);
        std::ofstream(samples / samples_folder_mark);
        std::ofstream(samples / "Kick.wav") << "another sound";
        std::ofstream(samples / "Snare.wav") << "its snare";
        fs::last_write_time(samples / "Kick.wav", fs::last_write_time(root / "Mine Samples" / "Kick.wav", error) + std::chrono::hours(1), error);
        b.with([](Context& c) { c.project.tempo = 1300; });
        b.save_as("Other");
        b.answer(SurfaceButton::TopLeft);
        check(b.with([](Context& c) { return c.ui.name.open() && std::string(c.ui.name.text) == "Other"; }), "over another project, CANCEL: the name again");
        check(b.path() == b.at("Mine") && b.tempo(b.at("Other")) == 100 && words(samples / "Kick.wav") == "another sound", "over another project, CANCEL: nothing saved");
        b.with([](Context& c) { c.finish_name(); });
        check(b.asks(), "over another project: asks again");
        b.answer(SurfaceButton::TopRight);
        check(b.path() == b.at("Other") && b.name() == "Other" && b.tempo(b.at("Other")) == 130, "over another project, REPLACE: its file");
        check(!fs::exists(b.at("Other 2"), error) && b.tempo(b.at("Mine")) == 120, "over another project, REPLACE: no second file, the old one as saved");
        check(words(samples / "Kick.wav") == "a sound", "over another project, REPLACE: its own sample, not the one there");
        check(!fs::exists(samples / "Snare.wav", error), "over another project, REPLACE: the samples there gone");
        b.edit(140);
        b.save_as("Other"); // its own name
        check(b.asks() && b.with([](Context& c) { return c.ui.ask_target; }) == 1, "its own name: asks");
        b.answer(SurfaceButton::TopRight);
        check(b.path() == b.at("Other") && b.tempo(b.at("Other")) == 140 && !fs::exists(b.at("Other 2"), error), "its own name, SAVE: its own file");
        check(words(samples / "Kick.wav") == "a sound", "its own name, SAVE: its sample kept");
    }
    { // Issue 183: a project with no samples over one that has some; one whose samples folder was made by hand.
        Bench b(platform, root);
        b.with([](Context& c) { c.new_project(); c.project.tempo = 900; });
        b.save_as("Mine");
        b.answer(SurfaceButton::TopRight);
        check(b.path() == b.at("Mine") && b.tempo(b.at("Mine")) == 90 && !fs::exists(root / "Mine Samples" / "Kick.wav", error), "a project with no samples over another: the samples there gone");
        Bench h(platform, root);
        fs::create_directories(root / "Other Samples", error);
        fs::remove(root / "Other Samples" / samples_folder_mark, error);
        std::ofstream(root / "Other Samples" / "Kick.wav") << "by hand";
        h.save_as("Other");
        h.answer(SurfaceButton::TopRight);
        std::ifstream in(root / "Other Samples" / "Kick.wav");
        check(std::string(std::istreambuf_iterator<char>(in), {}) == "by hand", "over a project whose samples folder was made by hand: its files kept");
        h.with([&](Context& c) { c.store->load(h.at("Other")); });
        h.settle();
        check(h.sample() == (root / "Mine Samples" / "Kick.wav").string(), "over a project whose samples folder was made by hand: samples named where they are");
    }
    { // Loops written one a pass, the project renamed in between and again before the shell hears of it: all beside its file.
        Bench b(platform, root);
        auto library = std::make_unique<SampleLibrary>(*b.host);
        b.with([&](Context& c) { c.library = library.get(); c.project.looper.on = true; });
        b.shell->load_engine(); // the Looper on
        std::vector<int32_t> out(EngineHost::block * 2);
        auto passes = [&](unsigned count) {
            for (unsigned n = 0; n < count; ++n) {
                b.host->render(out.data(), EngineHost::block, 1.0f);
                b.host->looper().service();
                library->service(platform);
            }
        };
        for (unsigned n = 0; n < 2; ++n) {
            LoopLoad loop;
            loop.frames = 4410; loop.loop = uint8_t(n); loop.ticks = 96; loop.tempo = 1200; loop.stopped = true;
            loop.buffer = new LoopBuffer(44100);
            std::fill(loop.buffer->left.get(), loop.buffer->left.get() + loop.frames, 0.25f);
            std::fill(loop.buffer->right.get(), loop.buffer->right.get() + loop.frames, 0.25f);
            if (!b.host->looper().give_load(loop)) delete loop.buffer;
        }
        passes(8);
        check(b.host->looper().view(0).length && b.host->looper().view(1).length, "two loops in the Looper");
        auto at = [&](const char* folder, unsigned n) { return fs::exists(root / folder / ("Loop " + std::to_string(n) + ".wav"), error); };
        b.with([](Context& c) { c.save_project(); });
        for (int n = 0; n < 100 && !at("Mine Loops", 1); ++n) passes(1);
        check(at("Mine Loops", 1) && !at("Mine Loops", 2), "the first loop written, the second waiting");
        b.rename(b.at("Mine"), "New");
        b.card();
        passes(50);
        check(at("New Loops", 1) && at("New Loops", 2), "renamed while its loops are written: all of them beside its file");
        check(!fs::exists(root / "Mine Loops", error), "renamed while its loops are written: none under the old name");
        fs::remove_all(root / "New Loops", error);
        b.with([](Context& c) { c.save_project(); }); // the shell has not heard of the rename yet
        passes(50);
        check(at("New Loops", 1) && at("New Loops", 2) && !fs::exists(root / "Mine Loops", error), "a save right after a rename: its loops beside its file");
        b.settle();
        b.with([](Context& c) { c.save_project(); c.library = nullptr; });
        passes(50);
        check(at("New Loops", 2) && !fs::exists(root / "Mine Loops", error), "a later save: its loops beside its file");
    }
    { // Renamed and not saved since: its file names its samples where they were. A new project of the old name has a
      // sample of the same name there; the renamed one opens with its own.
        Bench b(platform, root);
        b.rename(b.at("Mine"), "New");
        b.settle();
        b.with([&](Context& c) { c.new_project(); });
        fs::create_directories(root / "Mine Samples", error);
        std::ofstream(root / "Mine Samples" / samples_folder_mark);
        std::ofstream(root / "Mine Samples" / "Kick.wav") << "another sound";
        b.with([&](Context& c) { c.store->load(b.at("New")); });
        b.settle();
        check(b.path() == b.at("New") && b.sample() == (root / "New Samples" / "Kick.wav").string(), "a renamed project beside a new one of its old name: its own samples");
        // A project that names its own folder was saved there: another project's sample in it is meant.
        Project mixed;
        std::snprintf(mixed.samples.edit(0).path, sizeof(SampleRef::path), "%s", (root / "New Samples" / "Kick.wav").c_str());
        std::snprintf(mixed.samples.edit(1).path, sizeof(SampleRef::path), "%s", (root / "Mine Samples" / "Kick.wav").c_str());
        check(!samples_in_project_now(mixed, b.at("New")), "another project's sample in a project saved since: as named");
        // Nor is a folder made by hand another project's.
        fs::remove(root / "Mine Samples" / samples_folder_mark, error);
        mixed.samples.edit(0) = SampleRef {};
        check(!samples_in_project_now(mixed, b.at("New")), "a sample in a folder made by hand: as named");
    }
    { // A name whose file is gone but whose folder of loops, takes, prints or samples is there belongs to that folder:
      // nothing in it is written over, by a rename, a move, a copy or a save under a new name.
        Bench b(platform, root);
        const auto folder = [&](const std::string& name) {
            fs::create_directories(root / name, error);
            std::ofstream(root / name / "1.wav") << "not the project's";
        };
        const auto kept = [&](const std::string& name) {
            std::ifstream in(root / name / "1.wav");
            std::string words;
            std::getline(in, words);
            return words == "not the project's";
        };
        for (const char* name : {"Night Loops", "Late Audio", "Set/Mine Prints", "Other copy Samples", "Set/Dawn Audio"}) folder(name);
        fs::create_directories(root / "Mine Loops", error);
        std::ofstream(root / "Mine Loops" / "1.wav") << "its own";
        for (const char* name : {"Night", "Late"}) {
            b.rename(b.at("Mine"), name);
            b.settle();
            check(fs::exists(b.at("Mine"), error) && !fs::exists(b.at(name), error) && !b.message().empty(), std::string("renamed to ") + name + ", whose folder is there: refused and said");
        }
        check(kept("Night Loops") && kept("Late Audio"), "a refused rename: the folders as they were");
        b.with([&](Context& c) { c.store->duplicate(b.at("Other")); c.store->list(""); });
        b.settle();
        check(kept("Other copy Samples") && !fs::exists(b.at("Other copy"), error) && fs::exists(b.at("Other copy 2"), error), "a copy: the next number");
        b.move(b.at("Mine"), "Set");
        b.settle();
        check(kept("Set/Mine Prints") && !fs::exists(b.at("Set/Mine"), error) && fs::exists(b.at("Set/Mine 2"), error) && fs::exists(root / "Set/Mine 2 Loops/1.wav", error),
              "moved: the next number, its own folders with it");
        fs::create_directories(root / "Set/Mine 2 Audio", error);
        std::ofstream(root / "Set/Mine 2 Audio" / "1.wav") << "its own";
        b.save_as("Dawn");
        check(kept("Set/Dawn Audio") && !fs::exists(b.at("Set/Dawn"), error) && fs::exists(b.at("Set/Dawn 2"), error), "saved under a new name: the next number, " + b.path());
    }
    { // A project deleted takes its folders with it. The open project plays a sample in one of them: it stays, at the question
      // and at its yes.
        Bench b(platform, root);
        const fs::path its = root / "Other Samples" / "Tom.wav";
        fs::create_directories(its.parent_path(), error);
        std::ofstream(its.parent_path() / samples_folder_mark);
        std::ofstream(its) << "a sound";
        const auto yes = [&] {
            b.with([&](Context& c) { c.ui.notice[0] = 0; c.load_asked = b.at("Other"); project_ask_yes(c, UiState::Ask::DeleteProject); });
            b.settle();
            return b.with([](Context& c) { return std::string(c.ui.notice); });
        };
        const std::string was = b.sample();
        const auto play = [&](const std::string& path) { b.with([&](Context& c) { std::snprintf(c.project.samples.edit(c.project.tracks[5].pads[0].sample).path, sizeof(SampleRef::path), "%s", path.c_str()); }); };
        play(its.string());
        std::string said = yes();
        check(said == "In use" && fs::exists(its, error) && fs::exists(b.at("Other"), error), "deleted while the open project plays its sample: refused: " + said);
        play((root / "OTHER samples" / "TOM.wav").string()); // the same file on a card
        said = yes();
        check(said == "In use" && fs::exists(b.at("Other"), error), "the same in other letters: " + said);
        play(was);
        yes();
        check(!fs::exists(b.at("Other"), error) && !fs::exists(its, error), "nothing played from it: deleted, its folders with it");
    }
    { // A kit or a bank file whose samples moved since it was saved (its project renamed, say): looked for on the card, as
      // on opening a project. All there: no search. Found nowhere: named as it was, and said.
        enum class From { Kit, Bank, Banks };
        enum class Files { There, Moved, Gone };
        const fs::path root = top / "Card" / "Melodee" / "Projects"; // a card of its own: all of it is looked through
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        for (From from : {From::Kit, From::Bank, From::Banks}) for (Files files : {Files::There, Files::Moved, Files::Gone}) {
            Bench b(platform, root);
            const std::string how = std::string(from == From::Kit ? "a kit" : from == From::Bank ? "a bank file" : "a file of two banks")
                                  + (files == Files::There ? ", its sample there" : files == Files::Moved ? ", its sample moved" : ", its sample gone");
            const fs::path was = root / "Source Samples" / "Boom.wav", now = root / "Renamed Samples" / "Boom.wav";
            fs::create_directories(was.parent_path(), error);
            SampleData sound;
            adopt(sound, std::vector<float>(4410, 0.5f), std::vector<float>(4410, 0.5f), 44100);
            check(write_wav(was.string(), sound).empty(), how + ": its file made");
            auto kit = std::make_unique<Project>();
            load_sound(kit->tracks[0], EngineKind::Sampler, 0);
            for (auto& pad : kit->tracks[0].pads) pad = PadSound {};
            std::snprintf(kit->samples.edit(0).path, sizeof(SampleRef::path), "%s", was.c_str());
            std::snprintf(kit->samples.edit(0).name, sizeof(SampleRef::name), "Boom");
            kit->tracks[0].pads[0].sample = 0;
            if (from == From::Banks) kit->tracks[0].pads[bank_pads].sample = 0;
            const std::string file = (root / (from == From::Kit ? "Source.mldp" : "Source.mldb")).string();
            const auto bytes = from == From::Kit ? save_project(*kit, *std::make_unique<PatternBank>())
                             : from == From::Bank ? save_bank(bank_of(*kit, 0, 0, "Source")) : save_banks(banks_of(*kit, 0, 3, "Source"));
            std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            if (files == Files::Moved) fs::rename(was.parent_path(), now.parent_path(), error);
            if (files == Files::Gone) fs::remove_all(was.parent_path(), error);

            auto library = std::make_unique<SampleLibrary>(*b.host);
            b.with([&](Context& c) {
                c.library = library.get();
                c.select_track(5);
                if (from == From::Kit) c.load_kit_file(file, "Source"); else c.load_bank_file(file, "Source");
            });
            std::vector<int32_t> out(EngineHost::block * 2);
            auto until = [&](auto&& done) { // the threads' passes, until `done` or five seconds
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (!done() && std::chrono::steady_clock::now() < end) {
                    library->service(platform);
                    b.host->render(out.data(), EngineHost::block, 1.0f);
                    b.settle();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                return done();
            };
            if (from == From::Banks) {
                check(until([&] { return b.with([](Context& c) { return bool(c.banks_held); }); }), how + ": LOAD KIT asks");
                b.with([](Context& c) { c.load_kit_banks(true); });
            }
            auto slot = [&] { return b.with([](Context& c) { return unsigned(c.project.tracks[5].pads[0].sample); }); };
            auto named = [&] { return slot() < sample_slots ? b.sample() : std::string(); };
            auto said = [&](const char* words) { return b.with([&](Context& c) { return std::string(c.ui.notice).find(words) != std::string::npos; }); };
            const std::string expected = (files == Files::Moved ? now : was).string();
            check(until([&] { return named() == expected; }), how + ": named " + expected + ", not " + named());
            if (files == Files::Gone) check(until([&] { return said("1 not found"); }), how + ": said");
            else check(until([&] { return slot() < sample_slots && library->slot(slot()).ready; }), how + ": plays");
            if (files == Files::Moved) check(said("1 sample found") && b.with([](Context& c) { return c.dirty; }), how + ": said, and to be saved");
            if (files == Files::There) check(!said("found"), how + ": not looked for");
            b.with([](Context& c) { c.library = nullptr; });
        }
    }
    if (env_before.empty()) ::unsetenv("MELODEE_PROJECTS"); else ::setenv("MELODEE_PROJECTS", env_before.c_str(), 1);
    fs::remove_all(top, error);
    return failed;
}

// Ableton Move's screens have no MIDI FX page: Shift + the wheel through a track's Stage pages never meets it, and a
// project's chain there still plays and is saved. With the MPC's profile the same walk ends B2 on it.
unsigned move_note_fx() {
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: the Move's MIDI FX, %s\n", what.c_str()); ++failed; }
    };
    for (bool on_move : {true, false}) {
        const auto profile = app_profile();
        const auto places = device_places();
        DevicePlaces device;
        if (on_move) device.ableton = {"/data/CoreLibrary", "/data/UserData/UserLibrary"}; // as melodee-move names them
        set_device_places(device);
        fit_profile(app_profile());
        {
            auto host = std::make_unique<EngineHost>();
            auto owned_shell = std::make_unique<Shell>(*host);
            auto& shell = *owned_shell;
            starter_project(shell.project(), shell.patterns());
            shell.load_engine();
            move::MoveLayer layer(shell);
            uint32_t now = 1000;
            auto send = [&](const MoveInput& in) { layer.input(in, now); now += 20; layer.tick(now); };
            auto with = [&](auto&& what) { return shell.console(now, what); };
            std::vector<int32_t> out(EngineHost::block * 2);
            SurfaceLights lights;
            for (unsigned t : {5u, unsigned(track_count)}) { // the drum kit, then the first plug-in track
                with([&](Context& c) {
                    if (t == track_count) for (t = 0; c.project.tracks[t].engine != EngineKind::Plugin && t + 1 < track_count; ++t) {}
                    c.ui.settings.full_features = true;
                    c.select_track(t);
                    c.open(PageId::Stage); stage_go(c.ui, 0, 0);
                    return 0;
                });
                const std::string name = t == 5 ? "a kit" : "a plug-in track";
                check(with([&](Context& c) { return c.track().engine == (t == 5 ? EngineKind::Sampler : EngineKind::Plugin) && c.add_note_fx(NoteFxKind::Echo); }), name + " with ECHO");
                const auto chain = with([](Context& c) { return c.track().note_fx; });
                std::vector<std::string> met;
                now += 400;
                send(move_key(move_surface::Button::Shift, true));
                for (int way : {1, -1}) for (int n = 0; n < 20; ++n) {
                    MoveInput in; in.kind = MoveInput::Kind::Wheel; in.delta = way;
                    send(in);
                    met.push_back(with([](Context& c) { return std::string(stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())).key); }));
                }
                send(move_key(move_surface::Button::Shift, false));
                const auto has = [&](const char* page) { return std::find(met.begin(), met.end(), page) != met.end(); };
                check(has(t == 5 ? "CLOUD" : "CHORD") && has("FX"), name + ": Shift + the wheel walks its pages");
                check(has("MIDI FX") != on_move, name + (on_move ? ": no MIDI FX page on the Move" : ": the MPC's profile has the page"));
                for (int n = 0; n < 40; ++n) { now += 5; shell.lights(lights, now); host->render(out.data(), EngineHost::block, 1.0f); }
                check(host->note_fx_on(t), name + ": its notes go through ECHO");
                auto back = std::make_unique<Project>();
                auto clips = std::make_unique<PatternBank>();
                check(with([&](Context& c) { return load_project(save_project(c.project, c.patterns), *back, *clips).empty() && same_note_fx(c.track().note_fx, chain); })
                          && chain.count() == 1 && same_note_fx(back->tracks[t].note_fx, chain), name + ": ECHO saved and loaded");
            }
        }
        set_device_places(places);
        app_profile() = profile;
    }
    return failed;
}

// Issue 203: Save Sample (Shift + Sample Select on a kit, shell/flatten_jobs.cpp): the pad with its settings as a new
// file under the name typed, the pad and the project as they were. A real file, library and render; the failures, counted.
unsigned save_as_jobs() {
    namespace fs = std::filesystem;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: Save Sample, %s\n", what.c_str()); ++failed; }
    };
    const fs::path top = fs::temp_directory_path() / ("melodee-save-as-" + std::to_string(::getpid()));
    const fs::path samples = top / "Samples", tone = samples / "Tone.wav";
    std::error_code error;
    fs::remove_all(top, error);
    fs::create_directories(samples, error);
    const char* env = std::getenv("MELODEE_SAMPLES");
    const std::string env_before = env ? env : "";
    ::setenv("MELODEE_SAMPLES", samples.c_str(), 1);
    const unsigned rate = unsigned(std::lround(dsp::sample_rate()));
    auto length = [&](const fs::path& file) { WavReader in; return in.open(file.string(), 60).empty() ? double(in.frames()) / in.rate() : 0.0; };
    {
        WavStream wav; // one second of a tone
        std::vector<float> both(2 * rate);
        for (unsigned f = 0; f < rate; ++f) both[2 * f] = both[2 * f + 1] = 0.5f * std::sin(6.2831853f * 220.0f * float(f) / float(rate));
        check(wav.open(tone.string(), rate, 24, 0, 2) && wav.add(both.data(), rate) && wav.close(), "the tone written");
        const Platform platform(top / "sys", top / "proc"); // no card of its own
        auto host = std::make_unique<EngineHost>();
        auto library = std::make_unique<SampleLibrary>(*host);
        auto printer = std::make_unique<PrintEngine>(library.get());
        auto shell = std::make_unique<Shell>(*host);
        uint32_t now = 1000;
        std::array<int32_t, 2 * EngineHost::block> out {};
        shell->set_library(library.get());
        shell->set_printer(printer.get());
        auto with = [&](auto&& what) { return shell->console(now += 5, what); };
        auto settle = [&](auto&& done) { // the service, audio and MIDI threads' turns, 20 s at most
            for (int n = 0; n < 4000; ++n) {
                library->service(platform);
                host->render(out.data(), EngineHost::block, 1.0f);
                SurfaceLights lights;
                shell->lights(lights, now += 5);
                if (done()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return false;
        };
        with([](Context& c) { c.ui.track = 0; c.project.tracks[0] = Track {}; c.project.tracks[0].engine = EngineKind::Sampler; });
        shell->load_engine();
        settle([&] { return !library->root().empty(); });
        with([&](Context& c) { c.load_file(tone.string(), "Tone", false, 0, 0); });
        check(settle([&] { return with([](Context& c) { return c.project.samples[c.pad().sample % sample_slots].frames > 0; }); }), "the tone on a pad");
        with([](Context& c) { c.pad().pitch = 12; c.send_pad(c.ui.track, c.track().last_pad); c.dirty = false; });
        const PadSound before = with([](Context& c) { return c.pad(); });
        auto save = [&](const char* name) {
            for (auto [button, down] : {std::pair {SurfaceButton::Shift, true}, {SurfaceButton::SampleSelect, true}, {SurfaceButton::SampleSelect, false}, {SurfaceButton::Shift, false}}) {
                SurfaceEvent e;
                e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(button); e.input.pressed = down;
                shell->surface(e, now += 20);
            }
            check(with([](Context& c) { return c.ui.name.open() && c.ui.name.target == NameTarget::SampleAs; }), "asks for a name");
            with([&](Context& c) { c.ui.name.set(name); c.finish_name(); });
            settle([&] { return with([](Context& c) { return c.ui.flatten_track < 0; }); });
        };
        save("High Tone");
        const double made = length(samples / "High Tone.wav");
        check(made > 0.45 && made < 0.6, "an octave up, half as long: " + std::to_string(made) + " s");
        save("High Tone");
        check(fs::exists(samples / "High Tone 2.wav", error), "a name that is taken: the number after it");
        check(!fs::exists(samples / "Flattened", error), "nothing in Flattened");
        // Past what a render takes (2 minutes): its region copied as it is, under the name typed.
        const uint32_t frames = with([](Context& c) { auto& ref = c.project.samples.edit(c.pad().sample % sample_slots); return std::exchange(ref.frames, flatten_most_frames + 1); });
        save("Long");
        check(settle([&] { return length(samples / "Long.wav") > 0.99; }), "over 2 minutes: the region as it is");
        with([&](Context& c) { c.project.samples.edit(c.pad().sample % sample_slots).frames = frames; });
        const PadSound after = with([](Context& c) { return c.pad(); });
        check(std::memcmp(&before, &after, sizeof(before)) == 0 && !with([](Context& c) { return c.dirty; }), "the pad and the project as they were");
        { // Flatten: the pad's effects compared by their values. The byte after a slot's last value is nobody's, and a copy need
          // not have it: the pad is not changed by it.
            with([](Context& c) {
                auto& slot = c.track().pad_fx.at[c.track().last_pad % sampler_pads].slots[0];
                slot = EffectSlot {1};
                c.flatten_pad();
                static_assert(sizeof(EffectSlot) == 16);
                reinterpret_cast<unsigned char*>(&slot)[15] ^= 0x5a;
            });
            settle([&] { return with([](Context& c) { return c.ui.flatten_track < 0; }); });
            settle([&] { return with([](Context& c) { return std::all_of(c.pending_files.begin(), c.pending_files.end(), [](const auto& f) { return f.slot < 0; }); }); });
            check(with([](Context& c) { return !c.track().pad_fx.at[c.track().last_pad % sampler_pads].slots[0].used() && c.edits.last() && !c.edits.last()->what.compare(0, 7, "Flatten"); }),
                  "Flatten lands on a pad nobody changed: " + with([](Context& c) { return std::string(c.ui.notice); }));
        }
        with([&](Context& c) { c.pad() = PadSound {}; c.save_sample(); });
        check(with([](Context& c) { return !c.ui.name.open(); }), "an empty pad: no name asked");
        shell.reset(); printer.reset(); library.reset();
    }
    if (env) ::setenv("MELODEE_SAMPLES", env_before.c_str(), 1); else ::unsetenv("MELODEE_SAMPLES");
    fs::remove_all(top, error);
    return failed;
}

// Step Edit's INSERT (Shift + B3): Motion that moves past the clip's end goes, as notes do, at most one point a lane stays there.
unsigned step_insert_jobs() {
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: edits, %s\n", what.c_str()); ++failed; }
    };
    auto host = std::make_unique<EngineHost>();
    auto shell = std::make_unique<Shell>(*host);
    starter_project(shell->project(), shell->patterns());
    uint32_t now = 1000;
    auto with = [&](auto&& what) { return shell->console(now += 5, what); };
    const auto insert_at = [&](unsigned step) {
        with([&](Context& c) { c.open(PageId::StepEdit); c.ui.step_cursor = int16_t(step); c.ui.shift = true; step_edit_page.soft(c, 2); c.ui.shift = false; });
        return with([](Context& c) { return c.pattern(); });
    };
    for (bool ramp : {false, true}) {
        const std::string how = ramp ? "INSERT, a line: " : "INSERT, steps: ";
        const Pattern was = with([&](Context& c) {
            auto& p = c.pattern();
            p = Pattern {}; p.free = false; p.length = c.project.bar_ticks();
            const uint32_t q = p.q();
            for (auto [tick, value] : {std::pair<uint32_t, int> {0, 10}, {p.length / 2, 40}, {p.length - q, 60}, {p.length - q / 2, 90}, {p.length - 2, 100}}) {
                MotionPoint m; m.tick = tick; m.param = 71; m.value = int16_t(value); m.ramp = ramp; p.motion.push_back(m);
            }
            p.sort_motion();
            return p;
        });
        const Pattern now_is = insert_at(4);
        const auto late = std::count_if(now_is.motion.begin(), now_is.motion.end(), [&](const MotionPoint& m) { return m.tick + now_is.q() > now_is.length; });
        check(late <= 1, how + "one point of the lane at most at the end: " + std::to_string(late));
        for (size_t n = 1; n < now_is.motion.size(); ++n) check(now_is.motion[n].tick != now_is.motion[n - 1].tick, how + "no two points on one tick");
        check(std::all_of(now_is.motion.begin(), now_is.motion.end(), [&](const MotionPoint& m) { return m.within(now_is.length); }), how + "none past the end");
        for (uint32_t tick = was.length / 2 + was.q(); tick < was.length; tick += 37)
            check(std::abs(now_is.lane_value(tick, 71, 0, -1) - was.lane_value(tick - was.q(), 71, 0, -1)) <= 1, how + "what was there is heard a step later, at " + std::to_string(tick));
        with([](Context& c) { c.undo(); });
        check(with([](Context& c) { return c.pattern(); }) == was, how + "undone");
    }
    return failed;
}

// The Move's pattern, sequencing and sound jobs (the 2026-12-11 audit, builder A), pressed as the Move sends them:
// Loop held the whole pattern, Loop Mode's long keys, Delete + a step, a held step one undo step, a note track's step
// held + pad, Repeat and the arp one rate and never both on, Copy across a kit's banks, Delete and Shift + Delete on
// kit pads, Mute + push on a kit's pad, the last pad's light, Chop's Shift + pad and its right bank's Delete, the
// browser's STAR row, Fill stopped, the SEQ editors on Shift + the wheel and Shift + Loop again. The failures, counted.
unsigned move_seq_jobs() {
    auto owned_host = std::make_unique<EngineHost>();
    auto& host = *owned_host;
    auto owned_shell = std::make_unique<Shell>(host);
    auto& shell = *owned_shell;
    board_project(shell);
    load_sound(shell.project().tracks[10], EngineKind::Sampler, 0); // a kit on track 11
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    using M = move_surface::Button;
    unsigned failed = 0, checks = 0;
    auto check = [&](bool ok, const char* what) {
        ++checks;
        if (!ok) { std::printf("MOVE_JOBS failed: %s\n", what); ++failed; }
    };
    auto send = [&](MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); };
    auto key = [&](M b, bool down) { send(move_key(b, down)); };
    auto press = [&](M b) { key(b, true); key(b, false); };
    auto hold = [&](M b) { key(b, true); now += 500; layer.tick(now); key(b, false); }; // past a tap: its Hold
    auto pad = [&](unsigned physical, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(physical); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto tap_pad = [&](unsigned physical) { pad(physical, true); pad(physical, false); };
    auto step = [&](unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto tap_step = [&](unsigned n) { step(n, true); step(n, false); };
    auto turn = [&](MoveInput::Kind kind, unsigned index, int delta) {
        MoveInput in; in.kind = kind; in.index = uint8_t(index); in.delta = delta;
        send(in);
    };
    auto shifted = [&](auto&& what) { now += 400; key(M::Shift, true); what(); key(M::Shift, false); }; // apart: no Shift lock
    auto ui = [&] { UiState out; shell.console(now, [&](Context& c) { out = c.ui; }); return out; };
    auto project = [&] { Project out; shell.console(now, [&](Context& c) { out = c.project; }); return out; };
    auto pattern = [&] { Pattern out; shell.console(now, [&](Context& c) { out = c.pattern(); }); return out; };
    auto shown = [&] { return std::string(ui().notice); };
    auto undo = [&] { press(M::Undo); };
    const unsigned slot = sample_slots - 1;
    // The kit on track 11: pads A01, A03 and B01 with a sound (a free slot's length: the walk has no audio), notes on
    // A01 at steps 1 and 5, a two-bar pattern.
    auto kit_setup = [&] {
        shell.console(now, [&](Context& c) {
            c.open(PageId::Stage);
            c.select_track(10);
            c.ui.loop_mode = false;
            c.project.samples.edit(slot).frames = 96000;
            auto& t = c.track();
            for (auto& p : t.pads) p.sample = no_sample;
            for (unsigned n : {0u, 2u, 16u}) { t.pads[n].sample = uint16_t(slot); t.pads[n].colour = 0xff0000; t.set_pad_muted(n, false); }
            t.last_pad = 0; t.bank = 0; c.ui.kit_rows = 0;
            auto& p = c.pattern();
            p.events.clear();
            p.length = 2 * c.project.bar_ticks();
            for (unsigned st : {0u, 4u}) { Event e; e.tick = st * p.q(); e.length = p.q(); e.key = uint8_t(sampler_first_note); p.add(e); }
            c.sync_pattern(c.ui.track, t.pattern);
        });
    };

    // Loop held + Left halves the pattern, + Right doubles it; Shift + Loop held + Left half speed (twice the length,
    // every note twice as far), + Right back; each one undo step.
    kit_setup();
    const uint32_t two_bars = pattern().length;
    key(M::Loop, true); press(M::Left); key(M::Loop, false);
    check(pattern().length == two_bars / 2 && !ui().loop_mode, "Loop held + Left: Half Seq, no Loop Mode");
    key(M::Loop, true); press(M::Right); key(M::Loop, false);
    check(pattern().length == two_bars, "Loop held + Right: Double Seq");
    // The clip's options: HALF SPEED twice the length, every note twice as far; DOUBLE SPEED back.
    kit_setup();
    shifted([&] { press(M::Loop); });
    shell.console(now, [](Context& c) { c.ui.options_row = 4; });
    press(M::WheelPush);
    {
        const Pattern p = pattern();
        check(p.length == two_bars * 2 && p.events.size() == 2 && p.events[1].tick == 8 * p.q(), "HALF SPEED: twice the length, no note lost");
    }
    shell.console(now, [](Context& c) { c.ui.options_row = 5; });
    press(M::WheelPush); press(M::Back);
    check(pattern().length == two_bars && pattern().events[1].tick == 4 * pattern().q(), "DOUBLE SPEED: half the length");
    undo();
    check(pattern().length == two_bars * 2, "Double Speed is one undo step");
    // Play's pages of sixteen steps (Kerem, 2026-12-11: which 16 am I on?). A one-bar pattern doubled by Loop held +
    // Right, a note only in bar 2: on page 1 Left dark, Right lit; Right says "Page 2/2", the steps show bar 2 and a
    // step puts its note there; then Left lit, Right dark; Left back to page 1.
    kit_setup();
    key(M::Loop, true); press(M::Left); key(M::Loop, false);
    shell.console(now, [](Context& c) { c.ui.step_cursor = 0; });
    const uint32_t one_bar = pattern().length;
    key(M::Loop, true); press(M::Right); key(M::Loop, false);
    check(pattern().length == 2 * one_bar && pattern().steps() == 2 * bar_steps, "a one-bar pattern doubled: two pages");
    shell.console(now, [](Context& c) {
        auto& p = c.pattern();
        Event e; e.tick = (bar_steps + 12) * p.q(); e.length = p.q(); e.key = uint8_t(sampler_first_note); p.add(e);
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    auto lights = [&] { MoveLights lit; layer.lights(lit, now); return lit; };
    {
        const MoveLights lit = lights();
        check(lit.button_at(M::Left) == 0 && lit.button_at(M::Right) != 0, "page 1 of 2: Left dark, Right lit");
        check(lit.step_at(12) != lit.step_at(0), "page 1: no note on step 13");
    }
    now += 400; press(M::Right);
    check(ui().step_cursor / int(bar_steps) == 1 && shown() == "Page 2/2", "Right: page 2, said \"Page 2/2\"");
    {
        const MoveLights lit = lights();
        check(lit.step_at(12) == lit.step_at(0) && lit.step_at(12) != lit.step_at(1), "page 2: the steps show bar 2 (its note on step 13)");
        check(lit.button_at(M::Left) != 0 && lit.button_at(M::Right) == 0, "page 2 of 2: Left lit, Right dark");
    }
    {
        const size_t before = pattern().events.size();
        tap_step(8);
        const auto ev = pattern().events;
        check(ev.size() == before + 1 && std::any_of(ev.begin(), ev.end(), [&](const Event& e) { return e.tick == (bar_steps + 8) * pattern().q(); })
                  && std::none_of(ev.begin(), ev.end(), [&](const Event& e) { return e.tick == 8 * pattern().q(); }),
              "a step on page 2: its note in bar 2");
    }
    const std::string said = shown();
    now += 400; press(M::Right);
    check(ui().step_cursor / int(bar_steps) == 1 && shown() == said, "Right on the last page: stays, nothing said");
    now += 400; press(M::Left);
    {
        const MoveLights lit = lights();
        check(ui().step_cursor / int(bar_steps) == 0 && shown() == "Page 1/2" && lit.button_at(M::Left) == 0 && lit.button_at(M::Right) != 0,
              "Left: back to page 1, said, Left dark again");
    }
    // Loop Mode, a bar held: long Plus an octave, long Right a whole step, Shift + Left a hundredth.
    kit_setup();
    press(M::Loop);
    check(ui().loop_mode, "Loop: Loop Mode");
    step(0, true); hold(M::Up); step(0, false);
    check(pattern().events[0].pitch == 12, "Loop Mode: a bar held + long Plus, an octave");
    step(0, true); hold(M::Right); step(0, false);
    check(pattern().events[0].tick == pattern().q(), "Loop Mode: a bar held + long Right, a whole step");
    step(0, true); key(M::Shift, true); press(M::Left); key(M::Shift, false); step(0, false);
    check(pattern().events[0].tick == pattern().q() - std::max(pattern().q() / 100, 1u), "Loop Mode: a bar held + Shift + Left, a hundredth");
    press(M::Loop);
    // Delete held + a step: its notes out, one undo step.
    kit_setup();
    key(M::Delete, true); tap_step(4); key(M::Delete, false);
    check(pattern().events.size() == 1, "Delete held + a step: its notes out");
    undo();
    check(pattern().events.size() == 2, "Delete + a step is one undo step");
    // A step held: its note put, the Volume knob's velocity, let go: one undo step for all of it.
    kit_setup();
    step(8, true); now += 500; layer.tick(now);
    turn(MoveInput::Kind::Volume, 0, -20);
    step(8, false);
    check(pattern().events.size() == 3, "a step held puts its note");
    undo();
    check(pattern().events.size() == 2, "a step held and its velocity: one undo step");
    // A note track: a step held + a pad puts that pad's note on the step, again takes it off.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(1); c.ui.pad_shift = 0; c.pattern().events.clear(); c.sync_pattern(1, c.track().pattern); });
    {
        const int want = shell.console(now, [](Context& c) { return int(shifted_pad_note(c.project, c.track(), move::kit_pad(31), 0).key); });
        step(2, true); tap_pad(31);
        const auto ev = pattern().events;
        check(std::any_of(ev.begin(), ev.end(), [&](const Event& e) { return e.key == want && e.tick == 2 * pattern().q(); }), "a note track: a step held + a pad, that note on the step");
        tap_pad(31); step(2, false);
        const auto after = pattern().events;
        check(std::none_of(after.begin(), after.end(), [&](const Event& e) { return e.key == want; }), "the pad again: off");
    }
    // Repeat and the arp (a note track, its ARP in the Device View): never both on; one rate.
    shell.console(now, [](Context& c) { c.set_repeat(1, false); c.set_arp(1, false); });
    shifted([&] { tap_step(10); });
    check(project().tracks[1].repeat, "Shift + Step 11: Repeat on");
    shell.console(now, [](Context& c) {
        const auto items = device_items(c.project, c.ui);
        for (size_t n = 0; n < items.size(); ++n) if (items[n].kind == DeviceItem::Kind::Arp) c.ui.device_focus = uint8_t(n);
    });
    key(M::Mute, true); press(M::WheelPush); key(M::Mute, false);
    check(project().tracks[1].arp && !project().tracks[1].repeat, "the arp turned on turns Repeat off");
    shifted([&] { tap_step(10); });
    check(project().tracks[1].repeat && !project().tracks[1].arp, "Repeat turned on turns the arp off");
    {
        const unsigned rate = project().tracks[1].repeat_rate;
        shifted([&] { step(10, true); turn(MoveInput::Kind::Wheel, 0, rate + 1 < arp_rates ? 1 : -1); step(10, false); });
        const Track t = project().tracks[1];
        check(t.repeat_rate != rate && t.arp_rate == t.repeat_rate && t.repeat, "Shift + Step 11 held + the wheel: one rate, Repeat still on");
    }
    // A track with both on and two rates (as a project may hold them): a job that turns neither on and sets no rate
    // leaves them so, and so do Undo and Redo.
    shell.console(now, [](Context& c) {
        c.select_track(1); c.set_repeat(1, true); c.set_arp(1, true);
        auto& t = c.track();
        t.arp_rate = uint8_t((t.repeat_rate + 1) % arp_rates);
    });
    {
        auto both = [&] { const Track t = project().tracks[1]; return t.arp && t.repeat && t.arp_rate != t.repeat_rate; };
        check(both(), "both on, two rates");
        now += 400; press(M::Mute); now += 400; press(M::Mute);
        check(both(), "a job that turns neither on: both stay, two rates");
        now += 400; press(M::Undo);
        check(both(), "Undo: both stay");
        shifted([&] { press(M::Undo); });
        check(both(), "Redo: both stay");
    }
    shell.console(now, [](Context& c) { c.set_repeat(1, false); c.set_arp(1, false); });
    // Copy held: a kit pad, Plus (the next 16), a pad: copied across banks, at once.
    kit_setup();
    key(M::Copy, true); tap_pad(0); press(M::Up);
    const unsigned to = shell.console(now, [](Context& c) { return view_kit_pad(c.track(), c.ui, move::kit_pad(1)); });
    tap_pad(1); key(M::Copy, false);
    check(to >= 16 && project().tracks[10].pads[to].sample == slot, "Copy held + a pad, Plus, a pad: copied into the next bank");
    shell.console(now, [](Context& c) { c.track().bank = 0; });
    // Delete held + an empty pad: nothing (PAD EMPTY); Shift + Delete held + it: the gap closed.
    kit_setup();
    key(M::Delete, true); tap_pad(1); key(M::Delete, false);
    check(project().tracks[10].pads[2].sample == slot && shown() == "Pad empty", "Delete + an empty pad: PAD EMPTY, nothing moved");
    key(M::Shift, true); key(M::Delete, true); tap_pad(1); key(M::Delete, false); key(M::Shift, false);
    check(project().tracks[10].pads[1].sample == slot && project().tracks[10].pads[2].sample == no_sample, "Shift + Delete + an empty pad: the gap closed");
    // Mute held + the push on a kit's pad in the Device View: that pad muted, again back.
    kit_setup();
    shell.console(now, [](Context& c) {
        const auto items = device_items(c.project, c.ui);
        for (size_t n = 0; n < items.size(); ++n) if (items[n].kind == DeviceItem::Kind::Sound) c.ui.device_focus = uint8_t(n);
    });
    key(M::Mute, true); press(M::WheelPush); key(M::Mute, false);
    check(project().tracks[10].pad_muted(0), "Mute + the push on a kit's pad: muted");
    key(M::Mute, true); press(M::WheelPush); key(M::Mute, false);
    check(!project().tracks[10].pad_muted(0), "again: back");
    // The last pad lit bright in its colour (red), not grey.
    {
        MoveLights lit;
        layer.lights(lit, now);
        const uint32_t c = lit.pad_at(0);
        check(c != MoveLights::unset && (c >> 16 & 255) > 2 * (c >> 8 & 255) && (c >> 16 & 255) > 128, "the last pad bright in its colour");
    }
    // Chop: Shift + a pad splits its slice, quiet; Delete + a right-bank pad takes its cut out.
    shell.console(now, [&](Context& c) {
        c.open(PageId::Chop);
        c.ui.chop_sample = uint16_t(slot);
        c.ui.chop_from = 0; c.ui.chop_to = 0;
        c.ui.slices.whole(0, 96000);
        for (unsigned k = 1; k < 24; ++k) c.ui.slices.add(3200 * k, 96000, max_slices);
        c.ui.chop_slice = 0;
    });
    if (ui().page == PageId::Chop && ui().slices.count == 24) {
        key(M::Shift, true); tap_pad(1); key(M::Shift, false);
        check(ui().slices.count == 25 && ui().chop_slice == 1, "Shift + a pad in Chop: that slice split");
        key(M::Delete, true); tap_pad(4); key(M::Delete, false); // the right bank's first: slice 17
        check(ui().slices.count == 24, "Delete + a right-bank pad in Chop: its cut out");
    } else check(false, "Chop with 24 slices");
    shell.console(now, [](Context& c) { c.ui.slices = {}; c.open(PageId::Stage); });
    // The browser's options lead with STAR / UNSTAR; Shift + the push on them is theirs, never Play's.
    shell.console(now, [](Context& c) { c.open(PageId::Samples); });
    key(M::Shift, true); press(M::WheelPush); now += 400;
    check(ui().options == UiState::Options::Browser && option_rows(project(), ui()).names[0] == "STAR / UNSTAR", "Shift + the push in the browser: STAR / UNSTAR first");
    press(M::WheelPush); key(M::Shift, false);
    check(layer.last_job() == "ListPush" && ui().options == UiState::Options::None && ui().page == PageId::Samples, "Shift + the push on the options: their row, not Sample Options");
    // On Sounds (Plugins, presets) no STAR / UNSTAR: the Samples page's cursor is not theirs.
    shell.console(now, [](Context& c) { c.open(PageId::Sounds); });
    now += 400; key(M::Shift, true); press(M::WheelPush);
    {
        const auto rows = option_rows(project(), ui());
        check(ui().options == UiState::Options::Browser && rows.count == 3 && rows.names[0] == "SAVE SAMPLE", "Shift + the push on Sounds: its options, no STAR / UNSTAR");
    }
    key(M::Shift, false);
    shell.console(now, [](Context& c) { c.ui.options = UiState::Options::None; c.open(PageId::Samples); });
    shell.console(now, [](Context& c) { c.open(PageId::Stage); });
    // The SEQ editors: Shift + the wheel from Step Edit to Roll; Shift + Loop again leaves them.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open(PageId::StepEdit); });
    shifted([&] { turn(MoveInput::Kind::Wheel, 0, 1); });
    check(ui().page == PageId::Roll, "Shift + the wheel on Step Edit: Roll");
    shifted([&] { press(M::Loop); });
    check(ui().page == PageId::Stage, "Shift + Loop again: back out of the SEQ editors");
    check(layer.jobs_missing() == 0, "every sequencing job reached is done");
    if (layer.jobs_missing()) std::printf("MOVE_JOBS missing: %u, last %s\n", layer.jobs_missing(), layer.last_missing().c_str());
    std::printf("MOVE_JOBS sequencing: %u checks, %u failed\n", checks, failed);
    return failed;
}

// A stand-in for a device's plug-in whose page takes the knobs (a Schwung module's), for move_jobs(): it keeps which
// knobs its page was turned, a bit each.
struct KnobPage : juce::AudioPluginInstance, ScreenSource {
    static inline std::atomic<unsigned> turned {0};
    static inline std::atomic<bool> pads {false}; // its keyboard open: the pads its keys
    static inline std::atomic<int> notes_on {0}, notes_off {0}; // as the engine plays it
    KnobPage() : juce::AudioPluginInstance(BusesProperties().withOutput("Out", juce::AudioChannelSet::stereo())) {}
    static bool describe(const std::string& path, PluginFile& out) {
        if (path != "/tmp") return false; // the rack opens only what is there
        out.path = out.library = path;
        out.name = "Knob Page";
        out.instrument = 1;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<KnobPage>(); }
    const juce::String getName() const override { return "Knob Page"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.name = getName(); }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        buffer.clear();
        for (const auto meta : midi) {
            const auto m = meta.getMessage();
            if (m.isNoteOn()) ++notes_on;
            else if (m.isNoteOff()) ++notes_off;
        }
    }
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}
    bool hasScreen() const override { return true; }
    bool screenDraw(const sample_screen_frame&, bool& changed) override { changed = true; return true; }
    bool screenInput(const sample_screen_input&, bool& used) override { used = false; return true; }
    bool screenControls(std::array<int, 3>& indices) override { indices = {-1, -1, -1}; return true; }
    bool takeRedraw() override { return false; }
    uint32_t screenKeys() const override { return screen_key_back | screen_key_knobs | (pads ? screen_key_pads : 0u); }
    bool screenEvent(const ScreenInput& in, bool& used) override {
        used = in.key == ScreenKey::Knob || in.key == ScreenKey::Pad;
        if (used) turned |= 1u << in.index;
        return true;
    }
    bool wantsProcess() const override { return false; }
};

// Undo of a pattern's values on a real shell (issue 172): an audio track's take, the pattern's length and Q, and Roll's
// octave of marked notes. Each turn one step, undone to the pattern as it was, redone, the edit before it left alone.
unsigned undo_jobs() {
    auto owned_host = std::make_unique<EngineHost>(); // large: on the heap, not the stack
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: undo, %s\n", what.c_str()); ++failed; }
    };
    using K = Binding::Kind;
    auto turn = [&](K kind, int value) { now += 20; shell.console(now, [&](Context& c) { Binding b; b.kind = kind; b.min = value; b.max = value; c.apply(b, value); }); };
    auto undo = [&] { now += 20; shell.console(now, [](Context& c) { c.undo(); }); };
    auto redo = [&] { now += 20; shell.console(now, [](Context& c) { c.redo(); }); };
    auto pattern = [&] { return shell.console(now, [](Context& c) { return c.pattern(); }); };
    // `values` turned one after the other on one knob: one step.
    auto one_step = [&](const char* what, K kind, std::initializer_list<int> values) {
        turn(K::FeelHumanize, 10 + int(now / 20 % 80)); // the edit before
        const Pattern before = pattern();
        for (int v : values) turn(kind, v);
        const Pattern after = pattern();
        check(after != before, std::string(what) + ": changed");
        undo();
        check(pattern() == before && pattern().lanes == before.lanes, std::string(what) + ": undone, the edit before kept");
        redo();
        check(pattern() == after, std::string(what) + ": redone");
        undo();
        check(pattern() == before, std::string(what) + ": undone again");
    };
    // Every other track off, so that an empty pattern can be Free; track 1 a synth, 2 an audio track.
    shell.console(now, [](Context& c) {
        for (unsigned t = 0; t < track_count; ++t) c.project.tracks[t].off = t > 1;
        auto& audio = c.project.tracks[1];
        audio = Track {};
        audio.engine = EngineKind::Audio;
        c.patterns.at[1][0] = Pattern {};
        c.select_track(1);
        auto& r = c.pattern().audio;
        r.take = 1; r.frames = r.take_frames = 4 * 44100;
    });
    one_step("CLIP START", K::RegionStart, {200, 500});
    one_step("CLIP END", K::RegionEnd, {3500, 3000});
    one_step("CLIP LEVEL", K::RegionGain, {-10, -60});
    one_step("FADE IN", K::RegionFadeIn, {100, 300});
    one_step("FADE OUT", K::RegionFadeOut, {100, 300});
    one_step("REVERSE", K::RegionReverse, {1});
    one_step("WARP", K::RegionWarp, {1, 2});
    one_step("WARP BPM", K::RegionBpm, {1000, 900});
    one_step("SEMI", K::RegionSemi, {1, 5});
    one_step("FINE", K::RegionFine, {10, 20});
    shell.console(now, [](Context& c) {
        c.patterns.at[1][0] = Pattern {};
        c.select_track(0);
        auto& p = c.pattern();
        p = Pattern {};
        p.length = 4 * c.project.bar_ticks();
        p.free = false;
        for (unsigned n = 0; n < 4; ++n) { Event e; e.tick = n * c.project.bar_ticks(); e.length = p.q(); e.key = 60; e.velocity = 100; p.add(e); }
        p.set_lane_length(60, 2 * c.project.bar_ticks());
    });
    one_step("LENGTH", K::PatternLength, {2, 1, 0});
    one_step("LENGTH in sixteenths", K::PatternSteps, {40, 20});
    one_step("Q", K::Division, {0, 1});
    // Empty: Free to a number of bars, and back to Free.
    shell.console(now, [](Context& c) { c.pattern() = Pattern {}; });
    one_step("Free to 8 bars", K::PatternLength, {1, 7});
    check(pattern().is_free(), "Free again");
    shell.console(now, [](Context& c) { auto& p = c.pattern(); p.free = false; p.length = 4 * c.project.bar_ticks(); p.set_lane_length(60, 2 * c.project.bar_ticks()); });
    one_step("4 bars to Free", K::PatternLength, {-1});
    check(!pattern().is_free() && pattern().lanes.size() == 1, "its length and its lane's back");
    // A length turned while a Free take grows ends the growing and is the take's: one step, back to Free.
    shell.console(now, [](Context& c) { c.pattern() = Pattern {}; c.set_recording(true); });
    check(shell.console(now, [](Context& c) { return c.free_take.track == 0; }), "a Free take grows");
    turn(K::PatternLength, 2);
    shell.console(now, [](Context& c) { c.set_recording(false); });
    check(pattern().length == 3 * shell.project().bar_ticks(), "the length set by hand stays");
    undo();
    check(pattern().is_free(), "undo of that take: Free again");
    redo();
    check(pattern().length == 3 * shell.project().bar_ticks() && !pattern().is_free(), "redo: the length again");
    // Roll's marked notes an octave up (Plus): one step a press, none left that undoes nothing.
    shell.console(now, [](Context& c) {
        auto& p = c.pattern();
        Event e; e.length = p.q(); e.key = 60; e.velocity = 100;
        p.add(e);
        c.open(PageId::Roll);
        roll_remark(c.ui, p.events);
        c.ui.roll_mark_track = c.ui.track; c.ui.roll_mark_pattern = c.track().pattern;
    });
    turn(K::FeelHumanize, 77);
    const size_t steps = shell.console(now, [](Context& c) { c.close_gesture(); return c.edits.size(); });
    for (bool down : {true, false}) {
        SurfaceEvent event;
        event.input.kind = SurfaceInput::Kind::Button;
        event.input.index = uint8_t(SurfaceButton::Plus);
        event.input.pressed = down;
        shell.surface(event, now += 20);
    }
    check(pattern().events[0].key == 72, "Plus: the marked note an octave up");
    check(shell.console(now, [](Context& c) { c.close_gesture(); return c.edits.size(); }) == steps + 1, "an octave is one step");
    undo();
    check(pattern().events[0].key == 60 && pattern().feel.humanize == 77, "the octave undone");
    undo();
    check(pattern().feel.humanize != 77, "the next undo takes the edit before");
    // The console's A on an empty place of Roll writes a note: a step of its own.
    {
        console::Console con(shell);
        shell.console(now, [](Context& c) { c.pattern().events.clear(); roll_unmark(c.ui); c.close_gesture(); });
        turn(K::FeelHumanize, 66);
        for (bool down : {true, false}) { now += 40; con.gamepad(gamepad_key(GamepadKey::A, down), now); con.tick(now); }
        check(pattern().events.size() == 1, "A on Roll writes a note");
        undo();
        check(pattern().events.empty() && pattern().feel.humanize == 66, "undo takes the note, the edit before kept");
    }
    // An audio track's take onto the song: its file comes in after Seq Record went off, whatever was done in between.
    {
        auto with = [&](auto&& job) { now += 20; return shell.console(now, job); };
        const std::string path = with([](Context& c) { return c.project_path; });
        with([](Context& c) { c.project_path = "/nowhere/Song.mlds"; c.project.song = Song {}; for (auto& p : c.patterns.at[1]) p = Pattern {}; c.edits.clear(); return 0; });
        // As record_song_audio() leaves it once two bars were heard; `muted`: another track's clip got a mute meanwhile.
        auto record = [&](bool muted) {
            with([&](Context& c) {
                auto edit = std::make_unique<Edit>(c.begin_edit("Record audio", 1, 5, true));
                c.project.song.place({1, 5, 4, 2, false});
                c.song_take = {};
                c.song_take.track = 1; c.song_take.pattern = 5; c.song_take.bar = 4; c.song_take.last = 5;
                c.song_take.edit = std::move(edit);
                if (muted) {
                    c.take_edit = std::make_unique<Edit>(c.begin_edit("Take", 0, -1, false));
                    c.take_edit->patterns_before.push_back({0, 0, c.patterns.at[0][0]});
                    c.patterns.at[0][0].motion.push_back(MotionPoint {});
                }
                c.end_song_take();
                return 0;
            });
        };
        auto lands = [&](const char* error = "") {
            with([&](Context& c) {
                AudioTakeDone done;
                done.job.folder = c.takes_folder(); done.job.take = 7; done.job.track = 1; done.job.tempo = 1200;
                done.frames = 44100 * 8; done.rate = 44100; done.error = error;
                *c.ui.notice = 0;
                c.land_song_take(done);
                return 0;
            });
        };
        auto take = [&] { return with([](Context& c) { return c.patterns.at[1][5].audio.used() ? int(c.patterns.at[1][5].audio.take) : 0; }); };
        auto said = [&] { return with([](Context& c) { return std::string(c.ui.notice); }); };
        auto top = [&] { return with([](Context& c) { return c.edits.last() ? c.edits.last()->what : std::string(); }); };
        record(true);
        check(top() == "Record audio", "a track muted in the take: the take is the newest step, " + top());
        lands();
        check(take() == 7 && said().find("recorded") != std::string::npos, "a track muted in the take: the take is in its clip, " + said());
        undo();
        check(!take() && with([](Context& c) { return c.project.song.count == 0 && !c.patterns.at[0][0].motion.empty(); }), "undone: the clip goes, the mute stays");
        redo();
        check(take() == 7, "redone with its take");
        undo(); undo();

        record(false);
        with([](Context& c) { Edit e = c.begin_edit("Other", 1, 5, false); c.patterns.at[1][5].motion.push_back(MotionPoint {}); c.commit_edit(std::move(e)); return 0; });
        undo(); redo();
        lands();
        check(take() == 7, "a step of that clip before its file was in");
        undo();
        check(take() == 7, "that step undone: the take stays");
        undo();
        check(!take(), "and the take's own");
        redo(); redo();
        check(take() == 7, "both again");
        undo(); undo();

        record(false);
        undo();
        lands();
        check(!take() && said().find("recorded") == std::string::npos && said() != "Take not kept", "undone before its file was in: " + said());
        redo();
        check(take() == 7, "and redo has the take");
        undo();

        record(false);
        undo();
        with([](Context& c) { Edit e = c.begin_edit("Other", 0, 0, false); c.patterns.at[0][0].motion.push_back(MotionPoint {}); c.commit_edit(std::move(e)); return 0; });
        lands();
        check(!take() && said() == "Take not kept", "nowhere to put it: that is said, " + said());

        record(false);
        lands("cannot write to the card");
        check(!take() && !with([](Context& c) { return awaits_take(c.patterns.at[1][5]); }) && !said().empty(), "a file that failed leaves no mark: " + said());
        with([&](Context& c) { c.project_path = path; c.project.song = Song {}; c.sync_song(); c.edits.clear(); return 0; });
    }
    // Song's keys while Seq Record writes into the song: no bars in or out.
    shell.console(now, [&](Context& c) {
        c.open(PageId::Song); c.ui.song_all = true;
        c.project.song = Song {};
        c.project.song.place({0, 0, 0, 8, false});
        c.project.song.loop_start = 2; c.project.song.loop_end = 4;
        song_copy_bars(c);
        c.ui.song_cursor = 4;
        const bool plays = c.played_song;
        c.ui.recording = true; c.played_song = true;
        const auto press = [&](const char* what, auto&& key, unsigned length, bool refused) {
            *c.ui.notice = 0;
            key();
            check(c.project.song.length() == length && (std::string(c.ui.notice) == "Take running") == refused, std::string(what) + ": " + std::to_string(c.project.song.length()) + " bars, " + c.ui.notice);
        };
        press("bars placed in a take", [&] { page_spec(PageId::Song).push(c); }, 8, true);
        press("bars taken out in a take", [&] { song_erase(c); }, 8, true);
        c.played_song = false; // a take of the clips: the song is free
        c.project.song.loop_start = 2; c.project.song.loop_end = 4;
        press("bars taken out in a take of the clips", [&] { song_erase(c); }, 6, false);
        c.ui.recording = false; c.played_song = plays;
        press("bars placed after it", [&] { page_spec(PageId::Song).push(c); }, 8, false);
        c.ui.stop_copying(); c.ui.song_all = false;
        c.project.song = Song {}; c.sync_song();
        c.edits.clear();
    });
    return failed;
}

// A clip a frozen track has no print of, changed every way there is: a deep freeze plays nothing of it, so it asks
// "Unfreeze track N?" and nothing changes; a normal freeze plays it live, so the change is made.
unsigned frozen_clip_jobs() {
    auto owned_host = std::make_unique<EngineHost>(); // large: on the heap, not the stack
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    using B = SurfaceButton;
    constexpr unsigned t = 2, other = 3, printed = 0, target = 5; // track 3's clip A6: empty, not printed
    Event note; note.key = 60; note.length = 60;
    for (const auto state : {FreezeState::Deep, FreezeState::Frozen}) {
        const bool deep = state == FreezeState::Deep;
        // `ready` sets the clips up, live; `job` is the change.
        auto change = [&](const char* what, auto&& ready, auto&& job) {
            shell.console(now += 5000, [&](Context& c) {
                auto& ui = c.ui;
                c.prints.freeze = {};
                for (unsigned n : {t, other}) {
                    c.project.tracks[n].engine = EngineKind::Plugin;
                    c.project.tracks[n].pattern = uint8_t(n == t ? target : printed);
                    for (auto& clip : c.patterns.at[n]) { clip = Pattern {}; clip.length = c.project.bar_ticks(); clip.free = false; }
                    c.patterns.at[n][printed].add(note);
                }
                c.project.song = Song {};
                c.edits.clear();
                c.select_track(t);
                ready(c);
                c.close_gesture();
                c.prints.freeze[t].state = state;
                c.prints.freeze[t].set(printed, true);
                ui.ask = UiState::Ask::None;
                const auto clips = c.patterns.at[t];
                const auto playing = c.project.tracks[t].pattern;
                const Song song = c.project.song;
                job(c);
                c.close_gesture();
                const bool asked = ui.ask == UiState::Ask::Unfreeze && ui.ask_target == int(t);
                const bool same = c.patterns.at[t] == clips && c.project.tracks[t].pattern == playing && std::memcmp(&c.project.song, &song, sizeof(Song)) == 0;
                if (asked != deep || same != deep) {
                    std::printf("MOVE_JOBS failed: %s freeze, %s: %s, %s\n", deep ? "deep" : "normal", what, asked ? "asked" : "not asked", same ? "as it was" : "changed");
                    ++failed;
                }
                ui.ask = UiState::Ask::None;
                ui.recording = false;
                ui.stop_copying();
                ui.shift = ui.erase = false;
            });
        };
        auto nothing = [](Context&) {};
        auto press = [](Context& c, auto&& job) { PageEdit step(c, B::WheelPush, false); job(); step.finish(); };
        auto add = [&](Context& c) { c.pattern().add(note); c.sync_pattern(t, target); };
        change("a note on Roll", [](Context& c) { c.open(PageId::Roll); }, [&](Context& c) { press(c, [&] { add(c); }); });
        change("a note on Step Edit", [](Context& c) { c.open(PageId::StepEdit); }, [&](Context& c) { press(c, [&] { add(c); }); });
        change("a pad held on Step Edit", [](Context& c) { c.open(PageId::StepEdit); }, [&](Context& c) { c.open_hold(0); add(c); c.close_hold(0); });
        change("a note while another track records", [](Context& c) { c.open(PageId::Roll); }, [&](Context& c) { c.ui.recording = true; press(c, [&] { add(c); }); });
        change("a pad held while another track records", [](Context& c) { c.open(PageId::StepEdit); },
               [&](Context& c) { c.ui.recording = true; c.open_hold(0); add(c); c.close_hold(0); });
        change("Q turned", nothing, [](Context& c) { Binding b; b.kind = Binding::Kind::Division; b.max = 8; c.apply(b, int(c.pattern().division) ? 0 : 1); });
        change("a clip copied onto it", nothing, [](Context& c) {
            c.ui.copying = UiState::Copying::Patterns; c.ui.copy_from = int8_t(printed); c.ui.copy_track = t; c.ui.pattern_bank = 0;
            pattern_copy_pad(c, target);
        });
        change("another track's clip copied onto it", nothing, [](Context& c) {
            c.ui.copying = UiState::Copying::Patterns; c.ui.copy_from = int8_t(printed); c.ui.copy_track = other; c.ui.pattern_bank = 0;
            pattern_copy_pad(c, target);
        });
        change("a variation into an empty clip", [](Context& c) { c.project.tracks[t].pattern = uint8_t(printed); }, [](Context& c) { c.vary(Variation::Thinner); });
        change("a Song clip copied from another lane", [](Context& c) {
            Clip clip; clip.track = other; clip.pattern = printed; clip.bar = 0; clip.bars = 1;
            c.project.song.place(clip);
        }, [](Context& c) { song_copy_clip(c, other, 0, t, 4); });
        change("the song into a clip", [](Context& c) {
            Clip clip; clip.track = t; clip.pattern = printed; clip.bar = 0; clip.bars = 1;
            c.project.song.place(clip);
        }, [](Context& c) { c.song_to_pattern(); });
        change("a Song clip given its own clip", [](Context& c) {
            c.project.tracks[t].pattern = uint8_t(printed);
            Clip clip; clip.track = t; clip.pattern = printed; clip.bar = 0; clip.bars = 1;
            c.project.song.place(clip);
            c.ui.song_cursor = 0;
        }, [](Context& c) { c.ui.shift = true; page_spec(PageId::Song).soft(c, 2); });
        change("Recall", [](Context& c) { c.project.tracks[t].pattern = uint8_t(printed); }, [](Context& c) {
            c.capture_ring->clear();
            c.keep_played(t, 60, 100, true); c.now += 300; c.keep_played(t, 60, 0, false);
            c.ui.settings.capture_bars = 1;
            c.capture();
        });
        change("a scene copied", [](Context& c) {
            for (auto& track : c.project.tracks) track.in_scene = {};
            c.project.tracks[t].in_scene[0] = scene_value(printed);
        }, [&](Context& c) {
            c.copy_scene(0, 1);
            if ((c.project.tracks[t].in_scene[1] != 0) == c.deep(t)) { std::printf("MOVE_JOBS failed: a scene copied without its clips, or the other way\n"); ++failed; }
        });
        change("undo of a note taken out", [&](Context& c) {
            add(c);
            c.edit_pattern(t, target, "Clear clip", [&] { c.clear_pattern(t, target); });
        }, [](Context& c) { c.undo(); });
        change("redo of a note", [&](Context& c) { c.edit_pattern(t, target, "Note", [&] { add(c); }); c.undo(); }, [](Context& c) { c.redo(); });
        shell.console(now += 5000, [&](Context& c) { // Seq Record asks on either: a frozen track takes no recording
            c.ui.rec_armed = false;
            c.seq_record();
            if (c.ui.ask != UiState::Ask::Unfreeze || c.ui.rec_armed || c.ui.recording) { std::printf("MOVE_JOBS failed: SEQ RECORD on a frozen track\n"); ++failed; }
            c.ui.ask = UiState::Ask::None;
        });
        // Armed on a live track, then Play on the frozen one: it plays, asks, and no take starts. Armed still, Seq Record lets go.
        for (const bool on : {false, true}) {
            shell.console(now += 5000, [&](Context& c) {
                c.select_track(other);
                c.seq_record();
                const bool armed = c.ui.rec_armed;
                c.select_track(t);
                if (on) c.play_continue(); else c.play();
                if (!armed || c.ui.ask != UiState::Ask::Unfreeze || c.ui.ask_target != int(t) || c.ui.rec_armed || c.ui.recording) {
                    std::printf("MOVE_JOBS failed: PLAY with SEQ RECORD armed, on a frozen track\n"); ++failed;
                }
                c.ui.ask = UiState::Ask::None;
                c.stop();
                c.select_track(other);
                c.seq_record();
                c.select_track(t);
                c.seq_record();
                if (c.ui.rec_armed || c.ui.ask != UiState::Ask::None) { std::printf("MOVE_JOBS failed: SEQ RECORD armed, let go on a frozen track\n"); ++failed; }
                c.select_track(other);
                c.seq_record();
                c.play();
                if (!c.ui.recording) { std::printf("MOVE_JOBS failed: PLAY with SEQ RECORD armed, on a live track\n"); ++failed; }
                c.stop();
                c.ui.ask = UiState::Ask::None;
            });
        }
        // Another track copied onto it: a deep freeze prints the clips that came, undo those that were there.
        shell.console(now += 5000, [&](Context& c) {
            for (unsigned n : {t, other}) for (auto& clip : c.patterns.at[n]) { clip = Pattern {}; clip.length = c.project.bar_ticks(); clip.free = false; }
            c.patterns.at[t][printed].add(note);
            c.patterns.at[other][target].add(note);
            c.prints.freeze[t] = TrackFreeze {};
            c.prints.freeze[t].state = state;
            c.prints.freeze[t].set(printed, true);
            c.edits.clear();
            copy_track(c, other, t);
            const auto& f = c.prints.freeze[t];
            const bool came = f.state == state && f.plays(target) == deep && f.plays(printed) == !deep;
            c.undo();
            if (!came || f.state != state || !f.plays(printed) || f.plays(target)) { std::printf("MOVE_JOBS failed: a track copied onto a frozen one\n"); ++failed; }
            c.project.tracks[other].engine = EngineKind::Midi; // cannot be frozen
            copy_track(c, other, t);
            if (c.frozen(t)) { std::printf("MOVE_JOBS failed: a MIDI track copied onto a frozen one\n"); ++failed; }
        });
    }
    return failed;
}

// MIDI FX jobs through a real Context and rack (shell/note_fx_jobs.h holds the plain part, in tests/melodee.cpp): each
// one step, undone and done again, no clip touched, a frozen track asked about, a copied track's plug-in its own.
unsigned midi_fx_jobs() {
    auto owned_host = std::make_unique<EngineHost>(); // large: on the heap, not the stack
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: MIDI FX, %s\n", what.c_str()); ++failed; }
    };
    shell.console(now, [&](Context& c) {
        using K = NoteFxKind;
        auto& ui = c.ui;
        c.select_track(6);
        auto& t = c.track();
        check(!c.add_note_fx(K::Echo) && !t.note_fx.count(), "an empty track has none");
        t.engine = EngineKind::Midi;
        Event e; e.key = 60;
        c.pattern().events.push_back(e);
        const auto clips = c.patterns.at[6];
        auto& cursor = ui.note_fx_cursor[6];
        auto one = [&](const char* what, const char* step, auto&& job) { // one step: undone, done again
            const auto before = t.note_fx;
            const unsigned pushes = c.edits.pushes;
            job();
            c.close_gesture();
            const auto after = t.note_fx;
            check(!same_note_fx(before, after), std::string(what) + ": changed");
            check(c.edits.pushes == pushes + 1 && c.edits.last()->what == step, std::string(what) + ": one step, " + step);
            const uint8_t at = cursor;
            c.undo();
            check(same_note_fx(t.note_fx, before) && cursor <= note_fx_last(before), std::string(what) + ": undone");
            c.redo();
            check(same_note_fx(t.note_fx, after) && cursor <= note_fx_last(after), std::string(what) + ": done again");
            cursor = at;
            check(c.patterns.at[6] == clips, std::string(what) + ": no clip touched");
        };
        one("add", "Add ECHO", [&] { c.add_note_fx(K::Echo); });
        one("add before", "Add STRUM", [&] { c.add_note_fx(K::Strum); });
        check(t.note_fx.slots[0].kind == K::Strum && t.note_fx.slots[1].kind == K::Echo, "added at the cursor");
        cursor = 2;
        one("turn", "T7 MIDI FX", [&] { for (int v : {4, 5, 6}) { c.now += 20; c.set_note_fx(1, 1, v); } });
        check(t.note_fx.slots[1].params[1] == 6, "turned");
        one("turn past its end", "T7 MIDI FX", [&] { c.set_note_fx(1, 1, 900); });
        check(t.note_fx.slots[1].params[1] == 8, "held at its end");
        one("bypass", "ECHO off", [&] { c.toggle_note_fx(1); });
        one("on again", "ECHO on", [&] { c.toggle_note_fx(1); });
        one("copy", "Copy ECHO", [&] { c.copy_note_fx(1); });
        check(t.note_fx.count() == 3 && t.note_fx.slots[2].params[1] == 8 && cursor == 2, "the copy after it, the cursor on it");
        cursor = 0;
        one("move", "Move STRUM", [&] { c.move_note_fx(0, 1); });
        check(cursor == 1 && t.note_fx.slots[1].kind == K::Strum, "the cursor goes with it");
        cursor = 3;
        one("add a fourth", "Add SCALE", [&] { c.add_note_fx(K::Scale); });
        { // as a new one starts: with the project's scale, and HOME where the track's pads are; every value kept in the file
            auto& s = t.note_fx.slots[3].params;
            const uint8_t had_scale = c.project.scale;
            const int8_t had_octave = t.octave, had_transpose = t.transpose;
            t.transpose = 3;
            for (uint8_t scale : {chromatic_scale, uint8_t(1)}) {
                c.project.scale = scale; t.octave = scale == 1 ? 4 : 2;
                c.remove_note_fx(3);
                one("add SCALE", "Add SCALE", [&] { cursor = 3; c.add_note_fx(K::Scale); });
                check(s[0] == (scale == 1 ? 1 : 0) && s[1] == 0 && s[2] == 0 && s[3] == (scale == 1 ? 0 : -3) && s[4] == t.octave, "SCALE starts in " + note_fx_value(K::Scale, 0, s[0], 0));
                c.replace_note_fx(3, K::Random);
                one("change to SCALE", "Change to SCALE", [&] { c.replace_note_fx(3, K::Scale); });
                check(s[0] == (scale == 1 ? 1 : 0) && s[3] == (scale == 1 ? 0 : -3) && s[4] == t.octave, "by CHANGE too");
            }
            for (unsigned q = 0; q < 5; ++q) { const int values[] {5, 8, 3, -5, 6}; one("turn SCALE", "T7 MIDI FX", [&] { c.now += 2000; c.set_note_fx(3, q, values[q]); }); }
            auto back = std::make_unique<Project>();
            auto clips_back = std::make_unique<PatternBank>();
            check(load_project(save_project(c.project, c.patterns), *back, *clips_back).empty() && same_note_fx(back->tracks[6].note_fx, t.note_fx)
                  && back->tracks[6].note_fx.slots[3].params == std::array<int16_t, 6> {5, 8, 3, -5, 6, 0}, "saved and loaded");
            c.project.scale = had_scale; t.octave = had_octave; t.transpose = had_transpose;
            cursor = 3;
        }
        const unsigned pushes = c.edits.pushes;
        check(!c.add_note_fx(K::Echo) && t.note_fx.count() == 4 && c.edits.pushes == pushes, "full");
        one("remove the last", "Remove SCALE", [&] { c.remove_note_fx(3); });
        check(cursor == 2, "the cursor on the one before");
        one("remove the first", "Remove ECHO", [&] { c.remove_note_fx(0); });
        check(cursor == 1 && t.note_fx.count() == 2, "the rest close up, the cursor still on its effect");

        c.prints.freeze[6].state = FreezeState::Frozen;
        const auto kept = t.note_fx;
        c.remove_note_fx(0);
        check(ui.ask == UiState::Ask::Unfreeze && same_note_fx(t.note_fx, kept), "a frozen track: asked first");
        ui.ask = UiState::Ask::None;
        // The project's key: asked about where the print holds a SCALE that follows it, set where none does.
        auto turn = [&](Binding::Kind kind, int value) { Binding b; b.kind = kind; b.min = value; b.max = value; c.now += 20; c.apply(b, value); };
        const int root = (c.project.root + 3) % 12, scale = (c.project.scale + 1) % 5;
        turn(Binding::Kind::Root, root); turn(Binding::Kind::Scale, scale);
        check(ui.ask == UiState::Ask::None && c.project.root == root && c.project.scale == scale, "a new key, no SCALE frozen: set at once");
        NoteFxSlot follows = new_note_fx(K::Scale); // Steps on Project
        check(insert_note_fx(t.note_fx, 2, follows), "SCALE on Project");
        turn(Binding::Kind::Root, root);
        check(ui.ask == UiState::Ask::None, "the same key again: nothing asked");
        for (auto kind : {Binding::Kind::Root, Binding::Kind::Scale}) {
            turn(kind, kind == Binding::Kind::Root ? (root + 1) % 12 : scale + 1);
            check(ui.ask == UiState::Ask::Unfreeze && ui.ask_target == 6 && c.project.root == root && c.project.scale == scale, "a new key with SCALE frozen: asked first");
            ui.ask = UiState::Ask::None;
        }
        t.note_fx.slots[2].params = {1, 1, 1, 0, 2, 0}; // Convert to a key and scale of its own: from the project's
        for (auto kind : {Binding::Kind::Root, Binding::Kind::Scale}) {
            turn(kind, kind == Binding::Kind::Root ? (root + 1) % 12 : scale + 1);
            check(ui.ask == UiState::Ask::Unfreeze && c.project.root == root && c.project.scale == scale, "Convert with its own key and scale: asked too");
            ui.ask = UiState::Ask::None;
        }
        t.note_fx.slots[2].params[0] = 2; // Nearest: the project's play no part
        turn(Binding::Kind::Scale, scale + 1);
        check(ui.ask == UiState::Ask::None && c.project.scale == scale + 1, "Nearest with its own: set at once");
        turn(Binding::Kind::Scale, scale);
        t.note_fx.slots[2].params = {1, 0, 0, 0, 2, 0}; // Convert on Project, as a new one is: every note as it was
        turn(Binding::Kind::Root, (root + 1) % 12); turn(Binding::Kind::Scale, scale + 1);
        check(ui.ask == UiState::Ask::None && c.project.root == (root + 1) % 12 && c.project.scale == scale + 1, "Convert on Project: set at once");
        turn(Binding::Kind::Root, root); turn(Binding::Kind::Scale, scale);
        t.note_fx.slots[2].params = follows.params;
        c.unfreeze(6);
        check(!c.frozen(6), "unfrozen");
        turn(Binding::Kind::Root, (root + 1) % 12);
        check(ui.ask == UiState::Ask::None && c.project.root == (root + 1) % 12, "unfrozen: the new key set");
        c.note_key_tick();
        check(c.note_key_sent && c.note_key_sent->index == c.project.root, "and told: the track plays, and is printed, in it");
        take_note_fx(t.note_fx, 2);
        { // two alike change places: the cursor goes along, no step
            const auto was = t.note_fx;
            t.note_fx.slots[1] = t.note_fx.slots[0];
            const unsigned steps = c.edits.pushes;
            cursor = 0;
            c.move_note_fx(0, 1);
            check(c.edits.pushes == steps && cursor == 1, "two alike moved: no step");
            t.note_fx = was;
        }

        // A copied track's MIDI FX plug-in: an entry of its own, opened beside the first; a removed one let go, its undo back.
        register_plugin_kind({"TEST", KnobPage::describe, KnobPage::open});
        auto rack = std::make_unique<PluginRack>(c.host);
        c.plugins = rack.get();
        const unsigned entry = unsigned(free_plugin_entry(c.project)); // the starter project's plug-ins have the first ones
        std::snprintf(c.project.plugins[entry].path, plugin_path_length, "/tmp");
        std::snprintf(c.project.plugins[entry].name, sizeof(c.project.plugins[entry].name), "Two Words");
        NoteFxSlot plugin = new_note_fx(K::Plugin);
        plugin.params[0] = int16_t(entry);
        check(insert_note_fx(t.note_fx, 2, plugin), "a plug-in in the chain");
        auto tick = [&] { for (int n = 0; n < 3; ++n) { c.now += 20; c.plugins_tick(c.now); } };
        tick();
        check(rack->holds(entry), "the rack opens a chain's plug-in");
        c.added_prints[8].failed[0] = 2;
        copy_track(c, 6, 8);
        check(c.added_prints[8].failed == ClipSet {}, "a track copied onto: its failed prints forgotten");
        tick();
        const unsigned own = unsigned(c.project.tracks[8].note_fx.slots[2].params[0]);
        check(own != entry && own < max_plugins && rack->holds(own) && unsigned(t.note_fx.slots[2].params[0]) == entry, "a copied track's: its own entry");
        one("remove a plug-in", ("Remove " + notice_name("Two Words")).c_str(), [&] { c.remove_note_fx(2); tick(); });
        check(!plugin_used_by(c.project, entry), "removed");
        c.undo();
        tick();
        check(rack->holds(entry) && plugin_used_by(c.project, entry), "undone: the rack has it again");
        // Deep frozen as a MIDI track: its clip still goes out through it, so it stays open; as a PLUGIN track it sleeps.
        c.prints.freeze[6].state = FreezeState::Deep;
        tick();
        check(!rack->asleep(entry), "a deep-frozen MIDI track's stays awake");
        t.engine = EngineKind::Plugin; t.plugin = max_plugins - 1;
        c.ui.settings.midi.pad_out = PadMidiOut::Never;
        tick();
        check(rack->asleep(entry), "a deep-frozen PLUGIN track's sleeps");
        c.ui.settings.midi.pad_out = PadMidiOut::Always;
        t.midi_channel = 2;
        tick();
        check(!rack->asleep(entry), "... but where it has Pad MIDI Out");
        c.plugins = nullptr;
        plugin_kinds().pop_back();
        c.prints.freeze[6].state = FreezeState::None;

        // A track made a kit (Context::load_sound()) loses its MIDI FX, here and on the audio thread; a kit's go on.
        std::vector<int32_t> out(EngineHost::block * 2);
        auto played = [&] { for (int n = 0; n < 40; ++n) c.host.render(out.data(), EngineHost::block, 1.0f); }; // the commands sent, taken
        played();
        c.select_track(10);
        c.load_sound(10, EngineKind::Midi, 0);
        check(c.add_note_fx(K::Echo), "ECHO on a MIDI track");
        played();
        check(c.track().note_fx.count() == 1 && c.host.note_fx_on(10), "its notes go through it");
        c.load_sound(10, EngineKind::Sampler, 0);
        played();
        check(!c.track().note_fx.count() && !c.host.note_fx_on(10), "made a kit: without it");
        check(c.add_note_fx(K::Echo), "ECHO on the kit");
        c.load_sound(10, EngineKind::Sampler, 0);
        played();
        check(c.track().note_fx.count() == 1 && c.host.note_fx_on(10), "a kit loaded again keeps it");
        c.select_track(6);

        // The project's key to the audio thread: told when it changed, once.
        c.note_key_tick();
        check(c.note_key_sent && c.note_key_sent->index == c.project.root, "the key told");
        c.project.root = uint8_t((c.project.root + 5) % 12);
        c.note_key_tick();
        check(c.note_key_sent && c.note_key_sent->index == c.project.root, "a new key told");
        cursor = 2;
        c.added_prints[6].failed[0] = 2;
        trade_tracks(c, 6, 9);
        check(c.added_prints[6].failed == ClipSet {} && c.added_prints[9].failed[0] == 2, "a track moved: its failed prints go with it");
        check(!c.note_key_sent, "a track loaded: told again at the next tick");
        check(ui.note_fx_cursor[9] == 2 && ui.note_fx_cursor[6] == 0, "a track's cursor goes with it");
    });
    return failed;
}

// Stage's MIDI FX page by the MPC's own keys on a real shell (shell/note_fx_view.h, pages/note_fx_page.cpp).
unsigned note_fx_presses() {
    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: MIDI FX page, %s\n", what.c_str()); ++failed; }
    };
    using B = SurfaceButton;
    using F = NoteFxKind;
    SurfaceLights lights;
    auto tick = [&] { shell.lights(lights, now); };
    auto send = [&](const SurfaceEvent& e) { shell.surface(e, now += 20); tick(); };
    auto key = [&](B b, bool down) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(b); e.input.pressed = down; send(e); };
    auto press = [&](B b) { key(b, true); key(b, false); };
    auto shifted = [&](B b) { key(B::Shift, true); press(b); key(B::Shift, false); };
    auto wheel = [&](int delta) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(SurfaceControl::Wheel); e.input.delta = delta; send(e); };
    auto pot = [&](unsigned k, int value) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(unsigned(SurfaceControl::K1) + k); e.input.value = uint8_t(value); send(e); };
    auto with = [&](auto&& what) { return shell.console(now, what); };
    auto chain = [&] { return with([](Context& c) { return c.track().note_fx; }); };
    auto steps = [&] { return with([](Context& c) { c.close_gesture(); return c.edits.pushes; }); };
    struct View { bool panel, sheet, picker; int cursor; std::string page; };
    auto view = [&] { return with([](Context& c) {
        return View {c.ui.note_fx_panel, c.ui.sheet_open, c.ui.picker_open, c.ui.note_fx_cursor[c.ui.track],
                     c.ui.page == PageId::Stage ? stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())).key : ""}; }); };
    auto shut = [&] { const auto v = view(); return !v.panel && !v.sheet && !v.picker; };
    unsigned t = 0; // the starter project's first track with notes for them, and one more
    with([&](Context& c) {
        while (!note_fx_takes(c.project.tracks[t].engine)) ++t;
        c.ui.settings.knob_takeover = Takeover::Instant;
        c.select_track(t); c.open(PageId::Stage);
        stage_go(c.ui, c.track().engine, StageKind::Chord);
        return 0;
    });
    press(B::TopMiddle);
    check(view().page == "MIDI FX", "B2 after CHORD");
    // Push on the plus: the picker, at once on its effects; the wheel and Minus / Plus walk it, Push and B3 add, B1 goes back.
    press(B::WheelPush);
    check(view().picker, "Push on the plus: the picker");
    press(B::TopLeft);
    check(shut() && view().page == "MIDI FX" && !chain().count(), "B1 back, nothing added");
    press(B::WheelPush); wheel(9); press(B::Minus); press(B::Minus); press(B::Minus); // Plug-ins, RANDOM, SCALE, ECHO
    press(B::WheelPush);
    check(shut() && chain().count() == 1 && chain().slots[0].kind == F::Echo, "Push adds ECHO");
    press(B::Plus); press(B::Plus);
    check(view().cursor == 1, "Plus: the plus, and no further");
    press(B::WheelPush); press(B::TopRight);
    check(shut() && chain().count() == 2 && chain().slots[1].kind == F::Strum && view().cursor == 1, "B3 adds STRUM after it");
    press(B::Minus); press(B::Minus);
    check(view().cursor == 0, "Minus: ECHO, and no further");
    // K1: one turn over many values is one undo step; each Shift value its own. Erase + a pot: its first value.
    unsigned was = steps();
    for (int v : {10, 40, 70, 100, 127}) pot(0, v);
    check(chain().slots[0].params[0] == note_fx_info(F::Echo).params[0].high && steps() == was + 1, "a turn: one step");
    key(B::Shift, true); pot(1, 0); pot(1, 127); key(B::Shift, false);
    check(chain().slots[0].params[4] == note_fx_info(F::Echo).params[4].high && steps() == was + 2, "Shift + K2: its second value");
    key(B::Erase, true); pot(0, 60); key(B::Erase, false);
    check(chain().slots[0].params[0] == note_fx_info(F::Echo).params[0].initial && chain().count() == 2, "Erase + K1: its first value, the effect kept");
    { // SCALE's Shift row, and Erase + a pot: as the effect was added, Convert and the pads' octave here
        const auto kept = chain();
        const auto had = with([](Context& c) { const auto was = std::pair(int(c.project.scale), int(c.track().octave)); c.project.scale = 1; c.track().octave = 4; c.replace_note_fx(0, F::Scale); return was; });
        check(chain().slots[0].params[0] == 1 && chain().slots[0].params[4] == 4, "SCALE in a Minor project: Convert, HOME at the pads");
        key(B::Shift, true); pot(0, 0); pot(0, 127); pot(1, 0); pot(1, 127); key(B::Shift, false);
        check(chain().slots[0].params[3] == 14 && chain().slots[0].params[4] == 7, "Shift + K1 and K2: MOVE and HOME");
        pot(0, 0); pot(0, 127);
        check(chain().slots[0].params[0] == 5, "K1: MODE");
        key(B::Erase, true); pot(0, 60); key(B::Shift, true); pot(0, 60); pot(1, 60); key(B::Shift, false); key(B::Erase, false);
        check((chain().slots[0].params == std::array<int16_t, 6> {1, 0, 0, 0, 4, 0}) && chain().count() == kept.count(), "Erase + each: as it was added");
        const int had_transpose = with([](Context& c) { const int was = c.track().transpose; c.project.scale = chromatic_scale; c.track().transpose = 5; return was; });
        key(B::Erase, true); pot(0, 60); key(B::Shift, true); pot(0, 60); key(B::Shift, false); key(B::Erase, false);
        check(chain().slots[0].params[0] == 0 && chain().slots[0].params[3] == -5, "Erase in a Chromatic project: Steps, MOVE back by the transpose");
        with([&](Context& c) { c.track().transpose = int8_t(had_transpose); return 0; });
        with([&](Context& c) { c.project.scale = uint8_t(had.first); c.track().octave = int8_t(had.second); c.change_note_fx(kept, "Back"); return 0; });
    }
    { // the wheel is for a plug-in's rows: nothing here, on the strip and on the page
        const auto before = chain();
        wheel(1); press(B::WheelPush); wheel(1); press(B::WheelPush);
        check(same_note_fx(chain(), before) && shut(), "the wheel changes nothing");
    }
    // Push: the full page; Push, B2 or Shift + Push leave it; Minus / Plus walk on it; the plus has none.
    press(B::WheelPush); check(view().panel, "Push: the full page");
    press(B::WheelPush); check(shut(), "Push again: the slots");
    press(B::WheelPush); press(B::TopMiddle);
    check(shut() && view().page == "MIDI FX", "B2: the slots, the same page");
    press(B::WheelPush); press(B::Plus);
    check(view().panel && view().cursor == 1, "Plus on it: the next effect's");
    press(B::Plus);
    check(shut() && view().cursor == 2, "Plus again: the plus has no page");
    press(B::Minus); press(B::WheelPush); press(B::TopRight);
    check(shut() && view().page != "MIDI FX", "B3 from it: where B3 goes");
    with([](Context& c) { stage_go(c.ui, c.track().engine, StageKind::NoteFx); return 0; });
    press(B::WheelPush); shifted(B::WheelPush);
    check(view().sheet && !view().panel, "Shift + Push from it: the sheet");
    // The sheet: BYPASS lit and it stays; MOVE LEFT; CHANGE, with ECHO lit; REMOVE.
    press(B::WheelPush); check(view().sheet && chain().slots[1].bypass, "BYPASS");
    press(B::WheelPush); check(view().sheet && !chain().slots[1].bypass, "and back");
    wheel(1); press(B::WheelPush);
    check(shut() && chain().slots[0].kind == F::Strum && chain().slots[1].kind == F::Echo && view().cursor == 0, "MOVE LEFT, the cursor with it");
    shifted(B::WheelPush); wheel(-1); press(B::WheelPush);
    check(view().picker && !view().sheet, "CHANGE: the picker");
    was = steps();
    wheel(3); press(B::WheelPush);
    check(shut() && chain().count() == 2 && chain().slots[0].kind == F::Random && chain().slots[0].params == new_note_fx(F::Random).params && steps() == was + 1, "another in its place, one step");
    with([](Context& c) { c.undo(); return 0; });
    check(chain().slots[0].kind == F::Strum, "CHANGE undone");
    // MUTE tapped, on the strip and on the page; held with a pad it mutes as ever.
    press(B::Mute); check(chain().slots[0].bypass, "MUTE: off");
    check(!with([](Context& c) { return c.ui.mute_mode(); }), "and no mute mode");
    press(B::WheelPush); press(B::Mute);
    check(!chain().slots[0].bypass && view().panel, "MUTE on the full page: on");
    press(B::WheelPush);
    key(B::Mute, true); { SurfaceEvent e; e.pad = 1; e.midi.status = 0x90; e.midi.value = 100; send(e); e.midi.status = 0x80; e.midi.value = 0; send(e); } key(B::Mute, false);
    check(!chain().slots[0].bypass && with([](Context& c) { return c.project.tracks[1].mix.mute; }), "MUTE + a pad: that track");
    with([](Context& c) { c.set_mute(1, false); return 0; });
    // SHIFT + ERASE again after itself; ERASE out, from the full page too; their undo.
    shifted(B::Erase);
    check(chain().count() == 3 && chain().slots[1].kind == F::Strum && view().cursor == 1, "SHIFT + ERASE: again after itself");
    press(B::WheelPush); press(B::Erase);
    check(shut() && chain().count() == 2 && chain().slots[1].kind == F::Echo, "ERASE: out, and its page closed");
    // What was open goes with its effect, its track, its page and its project.
    with([](Context& c) { c.ui.note_fx_cursor[c.ui.track] = 2; return 0; });
    press(B::WheelPush); press(B::TopRight); press(B::WheelPush);
    check(view().panel && chain().count() == 3, "STRUM added, its page open");
    with([](Context& c) { c.undo(); return 0; }); tick();
    check(shut() && chain().count() == 2, "its undo closes the page");
    with([](Context& c) { c.ui.note_fx_cursor[c.ui.track] = 0; return 0; });
    for (int what = 0; what < 4; ++what) {
        with([](Context& c) { c.open(PageId::Stage); stage_go(c.ui, c.track().engine, StageKind::NoteFx); c.ui.note_fx_panel = true; return 0; });
        tick();
        check(view().panel, "the full page again");
        with([&](Context& c) {
            if (what == 0) c.select_track(t + 1);
            if (what == 1) c.open(PageId::Samples);
            if (what == 2) stage_go(c.ui, c.track().engine, StageKind::Arp);
            if (what == 3) restore_track(c, t, {Track {}, {}});
            return 0;
        });
        tick();
        check(shut(), "gone with its track, page, Stage page or a track restored (" + std::to_string(what) + ")");
        with([&](Context& c) { c.select_track(t); return 0; });
    }
    // A frozen track: the turn asks; nothing changes.
    with([&](Context& c) {
        c.select_track(0);
        c.track().engine = EngineKind::Midi;
        c.track().note_fx = NoteFxChain {}; c.track().note_fx.slots[0] = new_note_fx(F::Echo);
        c.open(PageId::Stage); stage_go(c.ui, EngineKind::Midi, StageKind::NoteFx);
        c.ui.note_fx_cursor[0] = 0;
        c.prints.freeze[0].state = FreezeState::Frozen;
        return 0;
    });
    const auto asked = [&] { return with([](Context& c) { const bool yes = c.ui.ask == UiState::Ask::Unfreeze; c.ui.ask = UiState::Ask::None; return yes; }); };
    const auto frozen = chain();
    pot(0, 5); pot(0, 120); check(asked() && same_note_fx(chain(), frozen), "frozen: a pot asks");
    press(B::Mute); check(asked() && same_note_fx(chain(), frozen), "frozen: MUTE asks");
    press(B::Erase); check(asked() && same_note_fx(chain(), frozen), "frozen: ERASE asks");
    // Pickup: a pot that moved away from its value meets it again before it turns it.
    with([&](Context& c) {
        c.prints.freeze[0].state = FreezeState::None;
        c.ui.settings.knob_takeover = Takeover::Pickup;
        return 0;
    });
    auto put = [&](std::initializer_list<F> kinds) {
        with([&](Context& c) {
            NoteFxChain next; unsigned n = 0;
            for (F kind : kinds) next.slots[n++] = new_note_fx(kind);
            c.restore_note_fx(c.ui.track, next);
            c.ui.note_fx_cursor[c.ui.track] = 0;
            return 0;
        });
    };
    auto time = [&](unsigned slot = 0) { return int(chain().slots[slot].params[0]); };
    auto sweep = [&](int from, int to) { for (int v = from; v != to; v += from < to ? 1 : -1) pot(0, v); pot(0, to); };
    auto engaged = [&] { return with([](Context& c) { return c.ui.pots[0].engaged; }); };
    put({F::Strum});
    sweep(0, 127); sweep(127, 40);
    const int at_40 = time();
    check(engaged() && at_40 > 0 && at_40 < note_fx_info(F::Strum).params[0].high, "Pickup: K1 has TIME");
    key(B::Shift, true); sweep(40, 90); key(B::Shift, false); // STRUM has nothing on Shift + K1
    check(time() == at_40 && !engaged(), "Shift + K1 turns nothing");
    pot(0, 91); check(time() == at_40, "Shift let go: no jump");
    sweep(91, 41); check(engaged() && std::abs(time() - at_40) <= 2, "K1 back on TIME: it has it");
    sweep(41, 40);
    shifted(B::WheelPush); sweep(40, 90); press(B::TopLeft);
    check(shut() && time() == at_40, "K1 under the sheet turns nothing");
    pot(0, 91); check(time() == at_40, "the sheet closed: no jump");
    put({F::Echo, F::Echo});
    const int second = time(1);
    sweep(0, 127); check(engaged() && time() == note_fx_info(F::Echo).params[0].high, "K1 has the first ECHO");
    press(B::Erase);
    check(chain().count() == 1 && time() == second, "the first out: the second in its slot");
    pot(0, 126); check(time() == second && !engaged(), "the second ECHO: no jump");
    sweep(126, 0); sweep(0, 64); steps();
    const int kept_time = time();
    sweep(64, 110); steps();
    const int turned_time = time();
    with([](Context& c) { c.undo(); return 0; });
    check(time() == kept_time && turned_time != kept_time, "a turn undone");
    pot(0, 111); check(time() == kept_time, "undone: no jump");
    pot(0, 110);
    with([](Context& c) { c.redo(); return 0; });
    check(time() == turned_time, "done again");
    sweep(110, 20); with([](Context& c) { c.undo(); c.redo(); return 0; });
    check(with([](Context& c) { return !c.ui.pots[0].engaged && !c.ui.pots[0].bound; }), "redo: the pots let go");
    // A bypass changes no value: K1-K3 keep theirs. Another value or effect in the slot lets them go.
    put({F::Strum, F::Echo});
    auto all = [&] { return with([](Context& c) { return c.ui.pots[0].engaged && c.ui.pots[1].engaged && c.ui.pots[2].engaged; }); };
    auto take = [&] { for (unsigned k = 0; k < 3; ++k) for (int from : {0, 127}) for (int n = 0; n <= 127; ++n) pot(k, std::abs(from - n)); pot(0, 64); };
    auto turns = [&](int to) { const int before = time(); pot(0, to); return time() != before; };
    take(); check(all(), "K1-K3 have STRUM's values");
    press(B::Mute); check(chain().slots[0].bypass && all() && turns(70), "MUTE: off, K1-K3 keep their values");
    press(B::Mute); check(!chain().slots[0].bypass && all() && turns(64), "MUTE: on, they keep them");
    shifted(B::WheelPush); press(B::WheelPush); press(B::TopLeft);
    check(shut() && chain().slots[0].bypass && all() && turns(70), "the sheet's BYPASS: they keep them");
    steps(); press(B::Mute); with([](Context& c) { c.undo(); return 0; });
    check(chain().slots[0].bypass && all() && turns(64), "a bypass undone: they keep them");
    with([](Context& c) { auto next = c.track().note_fx; next.slots[1].params[0] = 1; c.restore_note_fx(c.ui.track, next); return 0; });
    check(all(), "a value of another slot: they keep them");
    with([](Context& c) { auto next = c.track().note_fx; next.slots[0].params[1] = 1; c.restore_note_fx(c.ui.track, next); return 0; });
    check(!with([](Context& c) { return c.ui.pots[0].bound || c.ui.pots[1].bound || c.ui.pots[2].bound; }), "a value of this slot: let go");
    take(); shifted(B::Erase); press(B::Minus);
    check(chain().count() == 3 && !engaged(), "an effect more: let go");

    // What the page draws: B2's LED while an effect is on; whose cards K1-K3 are.
    auto drawn = [&] {
        auto snap = std::make_unique<Snapshot>();
        shell.snapshot(*snap, now);
        juce::Image image(juce::Image::ARGB, int(ui::zone::width), int(ui::zone::height), true);
        ui::ControlsSeen seen;
        ui::audit_controls(&seen);
        { juce::Graphics g(image); draw(g, *snap); }
        ui::audit_controls(nullptr);
        return seen;
    };
    auto led = [&] { const auto seen = drawn(); return (seen.toggles & 2) ? (seen.lit & 2 ? 1 : 0) : -1; };
    put({}); check(led() == 0, "LED: no effect, dark");
    put({F::Echo, F::Strum}); check(led() == 1, "LED: lit");
    press(B::Mute); check(led() == 1, "LED: one of two off, lit");
    press(B::Plus); press(B::Mute); check(led() == 0, "LED: both off, dark");
    press(B::WheelPush); check(view().panel && led() == 0, "LED: dark on the full page");
    press(B::Mute); check(led() == 1, "LED: lit on the full page");
    press(B::WheelPush); press(B::Minus);
    auto knob_fx = [&](bool on) { // its key, then back here from its page
        press(B::KnobFx);
        with([](Context& c) { c.open(PageId::Stage); return 0; }); tick();
        check(with([&](Context& c) { return (c.project.knob_fx.on && c.project.knob_fx.kind) == on; }) && view().page == "MIDI FX", on ? "Knob FX on" : "Knob FX off");
    };
    knob_fx(true);
    check(drawn().knobs[0] == "TIME" && with([](Context& c) { return page_bindings(c.project, c.ui, c.pattern())[0].kind == Binding::Kind::NoteFxValue; }), "Knob FX on: the strip keeps its knobs");
    press(B::Plus); press(B::Plus);
    check(with([](Context& c) { return page_bindings(c.project, c.ui, c.pattern())[0].kind == Binding::Kind::KnobParam; }), "on the plus: Knob FX's");
    knob_fx(false); press(B::Minus); press(B::Minus);
    for (bool full : {false, true}) {
        if (full) press(B::WheelPush);
        key(B::SixteenLevels, true);
        const auto before = chain();
        check(drawn().knobs[0].isNotEmpty() && drawn().knobs[0] != "TIME", "16 Levels held: its cards");
        sweep(0, 30); check(same_note_fx(chain(), before), "16 Levels held: K1 its own");
        key(B::SixteenLevels, false);
        pot(0, 31); check(same_note_fx(chain(), before) && !engaged(), "16 Levels let go: no jump");
        if (full) press(B::WheelPush);
    }
    { // Minus / Plus on a full page whose effect uses them (none of the four does): its own; one that does not: the effects
        static int used_value; static bool takes;
        static const sample_screen_t stand_in {nullptr, [](const void*, const sample_screen_input_t* in) { if (in->kind == SAMPLE_SCREEN_STEP) used_value += in->value; return takes; }, nullptr};
        put({F::Echo, F::Strum}); press(B::WheelPush);
        used_value = 0; takes = true;
        with([](Context& c) { note_fx_nudge(c, 1, &stand_in); return 0; });
        check(used_value == 1 && view().cursor == 0 && view().panel, "Plus the effect uses: its own");
        takes = false;
        with([](Context& c) { note_fx_nudge(c, 1, &stand_in); return 0; });
        check(used_value == 2 && view().cursor == 1 && view().panel, "Plus it does not use: the next effect");
        press(B::WheelPush);
        with([](Context& c) { note_fx_nudge(c, -1, &stand_in); return 0; });
        check(used_value == 2 && view().cursor == 0, "Minus on the strip: never the effect's");
    }
    // The cards are what each effect's screen says the pots turn, with and without Shift.
    with([&](Context& c) {
        c.prints.freeze[0].state = FreezeState::None;
        std::vector<uint32_t> pixels(size_t(picture_width) * app_profile().plugin_strip_rows);
        for (bool kit : {false, true}) for (unsigned n = 0; n < note_fx_built_in(kit); ++n)
            for (bool shift : {false, true}) {
                const F kind = note_fx_pick(n, kit);
                c.track().engine = kit ? EngineKind::Sampler : EngineKind::Midi;
                stage_go(c.ui, c.track().engine, StageKind::NoteFx);
                c.track().note_fx.slots[0] = new_note_fx(kind);
                NoteFxScreenState state {c.track().note_fx.slots[0]};
                state.kit = kit;
                sample_screen_frame_t frame {};
                frame.pixels = pixels.data(); frame.width = frame.stride = picture_width; frame.height = app_profile().plugin_strip_rows;
                frame.area = SAMPLE_SCREEN_STRIP; frame.redraw_all = 1; frame.shift = shift;
                const auto* screen = note_fx_screen(kind);
                screen->draw(&state, &frame);
                uint32_t ids[3];
                screen->controls(&state, ids);
                const auto cards = page_bindings(c.project, c.ui, c.pattern(), shift);
                for (unsigned k = 0; k < 3; ++k)
                    check(cards[k].bound() ? ids[k] == note_fx_binding_param(cards[k].id) : ids[k] == SAMPLE_SCREEN_NO_CONTROL,
                          std::string(note_fx_info(kind).name) + (kit ? " on a kit" : "") + ": K" + std::to_string(k + 1) + (shift ? " with Shift" : "") + " is what its screen names");
            }
        c.track().engine = EngineKind::Midi; // as the loop found it
        c.track().note_fx = NoteFxChain {};
        return 0;
    });
    { // A kit: the page after CLOUD, for the whole kit whatever pad was hit last; no SCALE, no PITCH, OCTAVE or RANGE.
        with([](Context& c) {
            c.ui.settings.knob_takeover = Takeover::Instant;
            c.select_track(5); // the starter project's drum kit
            c.ui.settings.full_features = true;
            c.track().note_fx = NoteFxChain {};
            c.open(PageId::Stage); stage_go(c.ui, c.track().engine, StageKind::Cloud);
            return 0;
        });
        check(with([](Context& c) { const auto& t = c.track(); return t.engine == EngineKind::Sampler && t.pads[t.last_pad % sampler_pads].used(); })
                  && view().page == "CLOUD", "a kit's CLOUD, a pad with a sound hit last");
        press(B::TopMiddle); check(view().page == "MIDI FX" && led() == 0, "a kit: B2 after CLOUD");
        press(B::TopMiddle); check(view().page == "PLAY", "a kit: PLAY again after it");
        with([](Context& c) { stage_go(c.ui, c.track().engine, StageKind::NoteFx); return 0; });
        press(B::WheelPush); wheel(9); press(B::Minus); press(B::WheelPush);
        check(shut() && chain().count() == 1 && chain().slots[0].kind == F::Random && led() == 1, "a kit: RANDOM is the one before Plug-ins");
        auto values = [&](bool shift) { // every knob turned, with and without Shift and Erase: the values after it
            if (shift) key(B::Shift, true);
            for (unsigned k = 0; k < 3; ++k) { pot(k, 0); pot(k, 127); }
            if (shift) key(B::Shift, false);
            return chain().slots[0].params;
        };
        with([](Context& c) { c.track().note_fx.slots[0].params = {10, 50, 20, 2, 0, 0}; return 0; });
        check(values(true) == std::array<int16_t, 6> {10, 50, 20, 2, 0, 0}, "a kit's RANDOM: nothing on Shift");
        check(values(false) == std::array<int16_t, 6> {100, 100, 20, 2, 0, 0}, "a kit's RANDOM: K3 turns nothing, OCTAVE and RANGE kept");
        key(B::Erase, true); for (unsigned k = 0; k < 3; ++k) pot(k, 60); key(B::Erase, false);
        check(chain().slots[0].params[2] == 20 && chain().slots[0].params[0] == note_fx_info(F::Random).params[0].initial && chain().count() == 1, "a kit's RANDOM: Erase + K1-K3");
        with([](Context& c) { c.set_note_fx(0, 2, 90); c.set_note_fx(0, 3, 1); return 0; });
        check(chain().slots[0].params[2] == 20 && chain().slots[0].params[3] == 2, "a kit's RANDOM: no job turns them");
        press(B::Plus);
        check(with([](Context& c) { const unsigned pushes = c.edits.pushes; return !c.add_note_fx(F::Scale) && c.edits.pushes == pushes; }) && chain().count() == 1, "a kit: SCALE not added");
        press(B::Minus);
        with([](Context& c) { c.replace_note_fx(0, F::Scale); return 0; });
        check(chain().slots[0].kind == F::Random, "a kit: no CHANGE to SCALE");
        shifted(B::WheelPush); wheel(-1); press(B::WheelPush); // the sheet's CHANGE, on RANDOM
        check(view().picker && with([](Context& c) { return c.ui.picker_item == 2; }), "a kit's CHANGE: on RANDOM");
        press(B::Minus); press(B::WheelPush);
        check(shut() && chain().slots[0].kind == F::Echo, "a kit: RANDOM changed to ECHO");
        with([](Context& c) { c.track().note_fx.slots[0].params[3] = 7; return 0; });
        check(values(true)[3] == 7 && chain().slots[0].params[4] == note_fx_info(F::Echo).params[4].high && chain().slots[0].params[5] == 0, "a kit's ECHO: Shift + K2 GATE, PITCH kept");
        const auto before = drawn();
        const auto pad = with([](Context& c) { const auto was = c.track().last_pad; c.track().last_pad = 100; return was; });
        check(with([](Context& c) { return !c.track().pads[100].used(); }), "a kit: a pad with no sound");
        const auto after = drawn();
        check(before.knobs == after.knobs && before.keys == after.keys && before.lit == after.lit, "a kit: the same page on another pad");
        press(B::Mute); check(chain().slots[0].bypass && led() == 0, "a kit: MUTE, the effect");
        shifted(B::Erase); check(chain().count() == 2, "a kit: SHIFT + ERASE, the effect again");
        press(B::Erase); check(chain().count() == 1, "a kit: ERASE, the effect");
        with([&](Context& c) { c.track().last_pad = pad; c.track().note_fx.slots[0] = new_note_fx(F::Scale); return 0; });
        check(led() == 0, "a kit: a SCALE left there does nothing, LED dark");
    }
    return failed;
}

// A stand-in for a MIDI FX plug-in with its own page, for note_fx_plugins(): six parameters, two presets, its pads lit
// its own way, and what its page was handed.
struct NotePage final : KnobPage {
    static inline std::atomic<int> wheel {0}, step {0}, pushes {0};
    static inline std::atomic<bool> turned_page {false}, one_name {false}; // the other three on the knobs; every value named alike
    static inline std::atomic<bool> shift_row {false}, shifted {false}; // the other three while SHIFT is held, as the frame says
    static inline std::atomic<bool> hold {false}, held {false}; // its opening waits, and the rack with it
    struct Value final : HostedParameter {
        explicit Value(int n) : number(n), now(0.1f * float(n)) {}
        float getValue() const override { return now; }
        void setValue(float v) override { now = v; }
        float getDefaultValue() const override { return 0; }
        juce::String getName(int) const override { return one_name ? juce::String("Value") : "Value " + juce::String(number + 1); }
        juce::String getLabel() const override { return {}; }
        float getValueForText(const juce::String& text) const override { return text.getFloatValue(); }
        juce::String getParameterID() const override { return juce::String(number); }
        const int number;
        std::atomic<float> now;
    };
    NotePage() { for (int n = 0; n < 6; ++n) addHostedParameter(std::make_unique<Value>(n)); }
    static bool describe(const std::string& path, PluginFile& out) {
        if (path.size() < 9 || path.compare(path.size() - 9, 9, ".notepage") != 0) return false;
        out.path = out.library = path; out.name = "Note Page"; out.instrument = 0;
        return true;
    }
    // One that says itself it is a MIDI FX, as a device's MIDI effect does (a Schwung module's): its Module page's Swap.
    static bool describe_note_fx(const std::string& path, PluginFile& out) {
        if (path.size() < 7 || path.compare(path.size() - 7, 7, ".notefx") != 0) return false;
        out.path = out.library = path; out.name = std::filesystem::path(path).stem().string(); out.instrument = 0; out.note_fx = 1;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) {
        while (hold) { held = true; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        return std::make_unique<NotePage>();
    }
    int getNumPrograms() override { return 2; }
    const juce::String getProgramName(int n) override { return n ? "Two" : "One"; }
    bool screenDraw(const sample_screen_frame& frame, bool& changed) override { shifted = shift_row && frame.shift; changed = true; return true; }
    bool screenInput(const sample_screen_input& in, bool& used) override {
        used = true;
        if (in.kind == SAMPLE_SCREEN_WHEEL) wheel += in.value;
        if (in.kind == SAMPLE_SCREEN_STEP) step += in.value;
        if (in.kind == SAMPLE_SCREEN_PUSH) ++pushes;
        return true;
    }
    bool screenControls(std::array<int, 3>& indices) override { indices = turned_page || shifted ? std::array<int, 3> {0, 1, 2} : std::array<int, 3> {3, 4, 5}; return true; }
    uint32_t screenKeys() const override { return 0; }
    bool screenEvent(const ScreenInput& in, bool& used) override { return ScreenSource::screenEvent(in, used); } // as a plug-in's of sample_screen.h
    bool screenPads(std::array<uint32_t, 16>& out) const override { out = {}; out[2] = 0x00FF00; return true; }
};

// Plug-ins on Stage's MIDI FX page by the MPC's own keys: the picker's card, one picked from ALL PLUG-INS, a slot whose
// plug-in will not open, and one with a screen of its own.
unsigned note_fx_plugins() {
    namespace fs = std::filesystem;
    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: MIDI FX plug-ins, %s\n", what.c_str()); ++failed; }
    };
    using B = SurfaceButton;
    SurfaceLights lights;
    auto tick = [&] { shell.lights(lights, now); };
    auto send = [&](const SurfaceEvent& e) { shell.surface(e, now += 20); tick(); };
    auto key = [&](B b, bool down) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(b); e.input.pressed = down; send(e); };
    auto press = [&](B b) { key(b, true); key(b, false); };
    auto shifted = [&](B b) { key(B::Shift, true); press(b); key(B::Shift, false); };
    auto control = [&](SurfaceControl c, int delta, int value) { SurfaceEvent e; e.input.kind = SurfaceInput::Kind::Control; e.input.index = uint8_t(c); e.input.delta = delta; e.input.value = uint8_t(value); send(e); };
    auto wheel = [&](int delta) { control(SurfaceControl::Wheel, delta, 0); };
    auto pot = [&](unsigned k, int value) { control(SurfaceControl(unsigned(SurfaceControl::K1) + k), 0, value); };
    auto with = [&](auto&& what) { return shell.console(now, what); };
    auto chain = [&] { return with([](Context& c) { return c.track().note_fx; }); };
    // Ticks until `ready`: the rack works on its own thread.
    auto wait = [&](auto&& ready) {
        for (int n = 0; n < 600; ++n) {
            now += 60;
            if (with([&](Context& c) { c.plugins_tick(c.now); return ready(c); })) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    };

    // A card with a file that says it is an aarch64 library, a VST2 that will not open, and a VST3 with no build for this
    // device (one with a build would be opened to be listed, which needs JUCE's message thread).
    const fs::path card = fs::temp_directory_path() / "melodee-note-fx-card", plugins = card / "Melodee" / "Plugins";
    fs::remove_all(card);
    const std::string elf = std::string("\x7f" "ELF\x02\x01\x01", 7) + std::string(9, '\0') + std::string("\x03\0\xb7\0", 4) + std::string(64, '\0');
    auto put = [&](const fs::path& at) { fs::create_directories(at.parent_path()); std::ofstream(at, std::ios::binary) << elf; };
    put(plugins / "Arp Lab.so");
    fs::create_directories(plugins / "Bundle.vst3" / "Contents");
    std::ofstream(card / "One.notepage") << "x";
    register_plugin_kind({"TEST", NotePage::describe, NotePage::open});
    auto rack = std::make_unique<PluginRack>(*owned_host, "note-fx-");
    rack->set_card(card.string());
    with([&](Context& c) {
        c.plugins = rack.get();
        c.select_track(6); c.track().engine = EngineKind::Midi;
        c.open(PageId::Stage); stage_go(c.ui, EngineKind::Midi, StageKind::NoteFx);
        c.ui.settings.knob_takeover = Takeover::Instant;
        return 0;
    });
    auto rows = [&] { std::string out; for (const auto& f : rack->view().files) out += (out.empty() ? "" : ", ") + f.name; return out; };
    auto listed = [&](const std::string& wanted) {
        const bool there = wait([&](Context& c) { return c.ui.page == PageId::Plugins && rows() == wanted && c.ui.plugins_count == rack->view().files.size(); });
        check(there, "the list: " + wanted + " (" + rows() + ")");
    };
    auto on_page = [&] { return with([](Context& c) { return c.ui.page == PageId::Stage && note_fx_page_shown(c.project, c.ui) && !c.ui.picker_open && !c.ui.sheet_open; }); };
    auto pushes = [&] { return with([](Context& c) { c.close_gesture(); return c.edits.pushes; }); };
    auto said = [&] { return with([](Context& c) { return std::string(c.ui.notice); }); };
    auto open_list = [&] { press(B::WheelPush); wheel(9); press(B::WheelPush); };

    // The plus, Plug-ins: an empty list but for ALL PLUG-INS; B1 comes back. There the VST3 cannot be picked.
    open_list();
    listed("ALL PLUG-INS");
    press(B::TopLeft);
    check(on_page() && !chain().count(), "B1: back, nothing added");
    open_list(); listed("ALL PLUG-INS");
    press(B::WheelPush); listed("Arp Lab, Bundle");
    wheel(1); press(B::WheelPush);
    check(with([](Context& c) { return c.ui.page == PageId::Plugins; }) && !chain().count() && said() == "Cannot load", "one with no build: not picked");
    with([&](Context& c) {
        c.ui.notice[0] = 0;
        for (PluginFormat format : {PluginFormat::Vst3, PluginFormat::Lv2, PluginFormat::Vst2Arm32}) {
            PluginFile f;
            f.path = f.library = (plugins / "Bundle.vst3").string(); f.name = "Bundle"; f.format = format; f.instrument = 0; f.plugins = 3;
            c.choose_plugin(f);
            check(std::string(c.ui.notice) == "Cannot load" && !c.track().note_fx.count() && c.ui.page == PageId::Plugins, std::string(format_tag(format)) + ": not picked, not opened");
            c.ui.notice[0] = 0;
        }
        return 0;
    });
    press(B::TopLeft); listed("ALL PLUG-INS"); // B1: back to the MIDI FX
    press(B::WheelPush); listed("Arp Lab, Bundle");
    // Every entry in use: said, nothing changed.
    const unsigned before = pushes();
    const auto kept = with([](Context& c) { return std::make_shared<Project>(c.project); });
    with([](Context& c) { // 32 users: every slot of five chains and two more
        unsigned used = 0;
        for (unsigned n = 0; n < mix_chain_count && used < max_plugins; ++n)
            for (unsigned k = 0; k < c.project.chain(n).size && used < max_plugins; ++k, ++used) {
                c.project.chain(n).slots[k] = {plugin_effect_kind, false, {int16_t(used), 0, 0, 0, 0, 0}};
                std::snprintf(c.project.plugins[used].path, plugin_path_length, "/none/%u.so", used);
            }
        c.ui.plugins_cursor = 0;
        return 0;
    });
    auto first = [&] { const auto files = rack->view().files; return files.empty() ? PluginFile {} : files.front(); };
    with([&](Context& c) { c.choose_plugin(first()); return 0; });
    check(said() == "Plug-ins full" && !chain().count() && pushes() == before, "32 in use: Plug-ins full, the chain as it was (" + said() + ")");
    with([&](Context& c) { c.project = *kept; return 0; });
    // Picked: in the slot, one step, back on the page; listed from then on.
    with([](Context& c) { c.ui.plugins_cursor = 0; return 0; });
    press(B::WheelPush);
    check(on_page() && chain().count() == 1 && chain().slots[0].kind == NoteFxKind::Plugin && pushes() == before + 1, "picked: in the slot, one step");
    check(with([](Context& c) { return c.edits.last()->what; }) == "Add " + notice_name("Arp Lab"), "named");
    const unsigned entry = unsigned(chain().slots[0].params[0]);
    with([](Context& c) { c.undo(); return 0; }); check(!chain().count(), "undone");
    with([](Context& c) { c.redo(); return 0; }); check(chain().count() == 1, "done again");
    check(wait([&](Context& c) { return c.ui.plugin_panel.entry == entry && c.ui.plugin_panel.status == PluginStatus::Failed; }), "it will not open: the slot says so");
    press(B::WheelPush); press(B::Plus); // its full page has nothing to step: the next slot
    check(with([](Context& c) { return !c.ui.note_fx_panel && c.ui.note_fx_cursor[6] == 1; }), "Plus goes on to the plus");
    open_list(); listed("Arp Lab, ALL PLUG-INS");
    check(first().marked, "listed by hand");
    with([](Context& c) { c.ui.plugins_cursor = 0; return 0; });
    press(B::Erase);
    listed("ALL PLUG-INS");
    check(fs::exists(plugins / "Arp Lab.so") && with([](Context& c) { return c.ui.ask == UiState::Ask::None; }), "ERASE: off the list, the file kept");
    press(B::TopLeft);

    // One with a screen of its own, in that plug-in's place (CHANGE): one step back.
    press(B::Minus);
    shifted(B::WheelPush); wheel(-9); press(B::WheelPush);
    check(with([](Context& c) { return c.ui.picker_open && c.ui.picker_replaces && c.ui.picker_item == note_fx_built_in(false); }), "CHANGE: on Plug-ins");
    press(B::WheelPush); listed("ALL PLUG-INS");
    const unsigned at = pushes();
    PluginFile page;
    page.path = page.library = (card / "One.notepage").string(); page.name = "Note Page"; page.format = PluginFormat::Vst2; page.note_fx = 1; page.instrument = 0;
    with([&](Context& c) { c.choose_plugin(page); return 0; });
    check(on_page() && chain().count() == 1 && unsigned(chain().slots[0].params[0]) == entry && pushes() == at + 1, "another in its place, one step");
    check(wait([](Context& c) { return c.ui.plugin_panel.screen; }), "its own screen");
    auto place = [&] { return with([](Context& c) { return plugin_screen_place(c.project, c.ui); }); };
    check(place().entry == int(entry) && place().area == 1, "its strip under the slots");
    auto value = [&](unsigned k) { return with([&](Context& c) { c.plugin_panel_at = 0; c.plugins_tick(c.now += 60); return int(c.ui.plugin_panel.params[k].value); }); };
    pot(0, 127); check(value(0) == plugin_param_max, "K1 turns the first its screen names");
    auto on_k1 = [&](int param) { return wait([param](Context& c) { return c.ui.plugin_panel.screen && c.ui.plugin_panel.screen_params[0] == param; }); };
    key(B::Shift, true); pot(0, 10); key(B::Shift, false); const int plain = value(0);
    check(plain > 0 && plain < plugin_param_max / 4, "Shift + K1, its screen without a Shift row: the same value, as on PANEL");
    for (const bool full : {false, true}) { // a Shift row of its own (Rotomatic's): on the strip and on the full page
        const std::string where = full ? "its full page: " : "its strip: ";
        if (full) { press(B::WheelPush); check(wait([](Context& c) { return note_fx_full(c.project, c.ui) && c.ui.plugin_panel.screen; }), where + "open"); }
        NotePage::shift_row = true;
        key(B::Shift, true); check(on_k1(0), where + "Shift puts its second values on the knobs");
        pot(0, 127); pot(0, 0); pot(0, full ? 100 : 64); // over its value, wherever it is: picked up
        const int second = value(0);
        check(second > plugin_param_max / 3 && second < plugin_param_max, where + "Shift + K1 turns the second value");
        key(B::Shift, false); check(on_k1(3) && value(0) == plain, where + "Shift let go: the first value as it was");
        key(B::Shift, true); check(on_k1(0) && value(0) == second, where + "the second value kept");
        key(B::Shift, false); NotePage::shift_row = false; on_k1(3);
        if (full) press(B::TopMiddle);
    }
    key(B::SixteenLevels, true); pot(0, 30); key(B::SixteenLevels, false); check(value(0) == plain, "16 Levels held: K1 its own");
    wheel(1); check(with([&](Context& c) { return c.ui.plugin_row[entry]; }) == 1 && !NotePage::wheel, "the wheel: its rows");
    // Push: its full page. The wheel, Push, Minus / Plus and the pad lights are its own; B2 comes back.
    auto handed = [&](std::atomic<int>& what, int wanted) { for (int n = 0; n < 400 && what != wanted; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(5)); return what == wanted; };
    press(B::WheelPush); check(place().area == 0 && with([](Context& c) { return note_fx_full(c.project, c.ui); }), "Push: its full page");
    check(wait([](Context& c) { return c.ui.plugin_panel.screen; }), "its page drawn");
    wheel(2); check(handed(NotePage::wheel, 2), "the wheel is its own");
    press(B::Plus); check(handed(NotePage::step, 1) && with([](Context& c) { return c.ui.note_fx_cursor[6]; }) == 0, "Plus is its own");
    press(B::WheelPush); check(handed(NotePage::pushes, 1) && place().area == 0, "Push is its own");
    check(wait([](Context& c) { return c.ui.plugin_pads_on && c.ui.plugin_pads[2] == 0x00FF00; }), "its pad colours");
    press(B::TopMiddle); check(on_page() && place().area == 1, "B2: the slots");
    check(wait([](Context& c) { return !c.ui.plugin_pads_on; }), "the pads the track's again");
    // Its page turned, with the same name on the knob: another value, so the pot lets go.
    NotePage::one_name = true;
    press(B::WheelPush); check(wait([](Context& c) { return c.ui.plugin_panel.screen; }), "its page again");
    pot(0, 64); check(with([](Context& c) { return c.ui.pots[0].engaged; }), "K1 has its value");
    NotePage::turned_page = true;
    key(B::Shift, true); wait([](Context&) { return true; }); std::this_thread::sleep_for(std::chrono::milliseconds(200)); key(B::Shift, false);
    check(wait([](Context& c) { return !c.ui.pots[0].engaged; }), "another value on K1: the pot lets go");
    NotePage::turned_page = NotePage::one_name = false;
    key(B::Shift, true); wait([](Context&) { return true; }); key(B::Shift, false); // drawn again
    check(wait([](Context& c) { return c.ui.plugin_panel.screen_params[0] == 3; }), "its first page again");
    // Off on its full page: the pads are the track's, and Plus goes on to the next slot.
    press(B::Mute);
    check(chain().slots[0].bypass && with([](Context& c) { return note_fx_full(c.project, c.ui); }), "MUTE on its full page");
    check(wait([](Context& c) { return !c.ui.plugin_pads_on; }), "off: its pad colours go");
    const int steps_had = NotePage::step, row_had = with([&](Context& c) { return int(c.ui.plugin_row[entry]); });
    press(B::Plus);
    check(with([&](Context& c) { return c.ui.note_fx_cursor[6] == 1 && int(c.ui.plugin_row[entry]) == row_had; }) && NotePage::step == steps_had, "off: Plus goes to the next slot");
    with([](Context& c) { c.ui.note_fx_cursor[6] = 0; c.ui.note_fx_panel = true; c.undo(); return 0; });
    check(!chain().slots[0].bypass, "on again");
    shifted(B::WheelPush);
    check(with([](Context& c) { return c.ui.sheet_open && !c.ui.note_fx_panel; }), "SHIFT + Push: the sheet");
    // The sheet: BYPASS lit, TRANSPORT after it, PRESETS before it.
    wheel(1); press(B::WheelPush);
    check(with([&](Context& c) { return c.ui.sheet_open && !c.project.plugins[entry].transport; }), "TRANSPORT off, the sheet stays");
    wheel(-2); press(B::WheelPush);
    check(with([&](Context& c) { return c.ui.page == PageId::PluginPresets && c.ui.presets_entry == entry; }), "PRESETS");
    press(B::TopLeft); check(on_page(), "B1: back on MIDI FX");
    // Its own page's rows (a Schwung MIDI effect's Module page): Swap puts another in the slot's place the MIDI FX
    // picker's way, one step, the full page kept for the new one's pages; one the slot does not take, or a row the shell
    // has no job for here, leaves the page rather than leave it waiting for a module that does not come.
    {
        register_plugin_kind({"TEST", NotePage::describe_note_fx, NotePage::open});
        auto full = [&] { return with([](Context& c) { return note_fx_full(c.project, c.ui); }); };
        auto in_slot = [&] { return with([&](Context& c) { return std::string(c.project.plugins[entry].name); }); };
        auto ask_page = [&](ScreenAction::Kind kind, const std::string& path, const std::string& what) {
            with([](Context& c) { c.ui.note_fx_panel = true; return 0; });
            check(wait([&](Context& c) { const auto at = plugin_screen_place(c.project, c.ui); return at.entry == int(entry) && at.area == 0; }), what + ": its full page");
            with([&](Context& c) { ScreenAction a; a.kind = kind; a.path = path; c.plugin_page_action(entry, a); return 0; });
        };
        const unsigned swaps = pushes();
        ask_page(ScreenAction::Kind::Swap, (card / "Two.notefx").string(), "Swap");
        check(chain().count() == 1 && unsigned(chain().slots[0].params[0]) == entry && in_slot() == "Two" && pushes() == swaps + 1,
              "Swap: another in its place, one step (" + in_slot() + ")");
        check(full() && on_page() && !with([](Context& c) { return c.ui.plugin_replace; }), "Swap: its full page stays, for the new one's pages");
        with([](Context& c) { c.undo(); return 0; });
        check(chain().count() == 1 && in_slot() == "Note Page", "Swap undone: the one before in its place");
        ask_page(ScreenAction::Kind::Swap, (card / "Missing.so").string(), "a Swap the slot does not take");
        check(!full() && on_page() && in_slot() == "Note Page" && pushes() == swaps + 1 && !with([](Context& c) { return c.ui.plugin_replace; }),
              "a Swap the slot does not take: out of its page, the slot as it was");
        ask_page(ScreenAction::Kind::Sample, {}, "Auto Sample");
        check(!full() && on_page() && in_slot() == "Note Page", "a row with no job on a MIDI FX: out of its page");
        plugin_kinds().pop_back();
    }
    // A frozen track: a pot, the sheet's jobs, another plug-in and the undo of one ask first; nothing changes.
    with([](Context& c) { c.prints.freeze[6].state = FreezeState::Frozen; return 0; });
    const auto asked = [&] { return with([](Context& c) { const bool yes = c.ui.ask == UiState::Ask::Unfreeze; c.ui.ask = UiState::Ask::None; return yes; }); };
    const int was = value(1);
    pot(1, 5); pot(1, 120); check(asked() && value(1) == was, "frozen: a pot asks");
    shifted(B::WheelPush); wheel(1); press(B::WheelPush);
    check(asked() && !with([&](Context& c) { return c.project.plugins[entry].transport; }), "frozen: TRANSPORT asks");
    wheel(-2); press(B::WheelPush); check(asked() && with([](Context& c) { return c.ui.page; }) == PageId::Stage, "frozen: PRESETS asks");
    press(B::TopLeft);
    with([&](Context& c) { PluginFile other = page; other.id = 7; c.ui.plugin_target = UiState::PluginTarget::NoteFx; c.choose_plugin(other); return 0; });
    check(asked() && with([&](Context& c) { return c.project.plugins[entry].id; }) == page.id, "frozen: another plug-in asks");
    with([](Context& c) { c.undo(); return 0; });
    check(asked() && with([&](Context& c) { return std::string(c.project.plugins[entry].name); }) == "Note Page", "frozen: the undo of one asks");
    with([](Context& c) { c.prints.freeze[6].state = FreezeState::None; return 0; });
    // MUTE off and on: no screen while it is off. Undo of the plug-in: the one before.
    press(B::Mute); check(chain().slots[0].bypass && place().entry == -1, "MUTE: off");
    press(B::Mute); check(!chain().slots[0].bypass && place().entry == int(entry), "MUTE: on");
    with([](Context& c) { c.undo(); c.undo(); c.undo(); return 0; });
    check(with([&](Context& c) { return std::string(c.project.plugins[entry].name); }) == "Arp Lab", "undone: the plug-in before");

    // The list is for the track and the slot it was opened on: another track, or that slot used otherwise, and it closes.
    auto there = [&] { return with([](Context& c) { c.plugins_tick(c.now += 60); return c.ui.page == PageId::Plugins; }); };
    auto set_track = [&](unsigned t, EngineKind engine, std::initializer_list<NoteFxKind> kinds) {
        with([&](Context& c) {
            auto& tr = c.project.tracks[t]; tr.engine = engine; tr.note_fx = NoteFxChain {};
            unsigned n = 0; for (auto kind : kinds) tr.note_fx.slots[n++] = new_note_fx(kind);
            return 0;
        });
    };
    auto on_stage = [&] { return with([](Context& c) { return c.ui.page == PageId::Stage; }); }; // that track's own Stage page
    auto hand = [&](unsigned t) { with([&](Context& c) { c.select_track(t); c.ui.note_fx_cursor[t] = 0; return 0; }); };
    auto page_up = [&] { with([](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Midi, StageKind::NoteFx); return 0; }); };
    set_track(7, EngineKind::Midi, {}); set_track(8, EngineKind::Midi, {NoteFxKind::Echo}); set_track(9, EngineKind::Sampler, {});
    const auto untouched = with([](Context& c) { return c.project.tracks[8].note_fx; });
    hand(7); page_up();
    open_list(); check(there(), "the list of track 8's +");
    with([&](Context& c) { c.select_track(8); c.choose_plugin(page); return 0; }); // picked before the next look
    check(!there() && same_note_fx(chain(), untouched) && on_stage(), "another track: the list closes, its effect kept");
    hand(7); page_up(); open_list(); there(); hand(8);
    check(!there() && on_stage(), "another track: it closes at the next look");
    hand(7); page_up(); open_list(); there(); hand(9);
    check(!there(), "a kit: it closes");
    // An undo and a redo under it.
    hand(7); page_up();
    with([](Context& c) { c.add_note_fx(NoteFxKind::Echo); c.ui.note_fx_cursor[7] = 0; return 0; });
    shifted(B::WheelPush); wheel(-9); press(B::WheelPush); wheel(9); press(B::WheelPush); // CHANGE, Plug-ins
    check(there(), "the list to change the echo");
    with([](Context& c) { c.undo(); return 0; });
    check(!there() && !chain().count(), "the echo undone: it closes");
    open_list(); check(there(), "the list of the +");
    with([&](Context& c) { c.redo(); c.choose_plugin(page); return 0; });
    check(!there() && chain().count() == 1 && chain().slots[0].kind == NoteFxKind::Echo, "the echo back in that slot: it closes, the echo kept");

    // Another list asked for while the rack is at something else: the rows that were up go at once, and the wheel, Push
    // and ERASE do nothing until the new ones are there.
    press(B::TopLeft);
    put(plugins / "Deep" / "Inner.so");
    set_track(7, EngineKind::Midi, {});
    unsigned holds = 0;
    auto busy = [&] { // the rack opens a plug-in on another track's chain, and is not done with it until `ready`
        NotePage::held = false; NotePage::hold = true;
        with([&](Context& c) {
            const unsigned e = unsigned(free_plugin_entry(c.project));
            std::snprintf(c.project.plugins[e].path, plugin_path_length, "%s", page.path.c_str());
            c.project.chain(10 + holds++).slots[0] = {plugin_effect_kind, false, {int16_t(e), 0, 0, 0, 0, 0}};
            return 0;
        });
        check(wait([](Context&) { return NotePage::held.load(); }), "the rack held");
    };
    auto nothing = [&](const std::string& what) { // while it waits, then the rows asked for
        const bool empty = rows().empty();
        wheel(1); press(B::WheelPush); press(B::Erase); press(B::Plus); press(B::WheelPush);
        check(empty && rows().empty() && with([](Context& c) { return c.ui.page == PageId::Plugins && c.ui.ask == UiState::Ask::None && !c.ui.plugins_cursor; }) && !chain().count(),
              what + ": no rows of the list before (" + rows() + ")");
    };
    auto ready = [&](const std::string& wanted) { NotePage::hold = false; listed(wanted); };
    const std::string all_rows = "Deep, Arp Lab, Bundle";
    hand(7); page_up(); open_list(); listed("ALL PLUG-INS");
    press(B::WheelPush); listed(all_rows);
    page_up(); // left on the folder
    busy(); open_list(); nothing("the MIDI FX list"); ready("ALL PLUG-INS");
    busy(); press(B::WheelPush); nothing("ALL PLUG-INS"); ready(all_rows);
    busy(); press(B::WheelPush); nothing("a folder"); ready("Inner");
    busy(); press(B::TopLeft); nothing("up a folder"); ready(all_rows);
    check(with([](Context& c) { return c.ui.plugins_cursor == 0; }), "on the folder it came out of");
    busy(); press(B::WheelPush); press(B::TopLeft); press(B::TopLeft); nothing("in, up and up"); ready("ALL PLUG-INS");
    busy(); press(B::TopLeft); check(on_page(), "B1 from the MIDI FX list");
    with([](Context& c) { c.open(PageId::Rack); c.open_plugin_picker(UiState::PluginTarget::Effect, 7, 0); return 0; });
    nothing("an effect's list"); ready(all_rows);
    with([&](Context& c) { c.ui.plugins_cursor = 1; c.open(PageId::Rack); return 0; });
    busy(); with([](Context& c) { c.open_plugin_picker(UiState::PluginTarget::Effect, 7, 0); return 0; });
    check(rows() == all_rows && with([](Context& c) { return c.ui.plugins_cursor == 1; }), "the same list again: its rows stay");
    ready(all_rows);
    // Each kind of slot opens its list where that kind's was left, never in another's folder, where nothing would fit
    // it: an effect's left in a folder; an instrument's then at its top; the effect's again in its folder.
    with([](Context& c) { c.ui.plugins_cursor = 0; return 0; });
    press(B::WheelPush); listed("Inner");
    with([](Context& c) { c.open(PageId::Stage); c.open_plugin_picker(UiState::PluginTarget::Instrument); return 0; });
    listed(all_rows);
    check(with([](Context& c) { return c.ui.plugins_cursor == 0; }), "an instrument's list after an effect's folder: at its top");
    with([](Context& c) { c.open(PageId::Rack); c.open_plugin_picker(UiState::PluginTarget::Effect, 7, 0); return 0; });
    listed("Inner");
    press(B::TopLeft); listed(all_rows); // up, as it was

    // A mark the card does not take: said.
    press(B::TopLeft);
    const fs::path marks = note_fx_marks_file(card.string());
    fs::remove_all(marks); fs::create_directories(marks / "in the way");
    hand(7); page_up(); with([](Context& c) { c.ui.note_fx_cursor[7] = 1; return 0; });
    auto unmarked = page; unmarked.note_fx = 0;
    open_list(); there();
    with([&](Context& c) { c.choose_plugin(unmarked); return 0; });
    check(wait([](Context& c) { return std::string(c.ui.notice) == "Not saved"; }), "a mark not written: said");

    with([](Context& c) { c.plugins = nullptr; return 0; });
    rack.reset();
    plugin_kinds().pop_back();
    fs::remove_all(card);
    return failed;
}

// A plug-in page that starts over each time it is shown anew (its whole frame, redraw_all), as a Schwung module's
// pages do, for screen_first_frame(): what reached it, in order. While `stall` is set its frames are refused (busy
// elsewhere, as a module's lock can be), so the rack tries again; `tries` counts its frames asked for.
struct RestartPage final : KnobPage {
    static inline std::mutex lock;
    static inline std::vector<std::string> seen;
    static inline std::atomic<bool> stall {false};
    static inline std::atomic<unsigned> tries {0};
    static bool describe(const std::string& path, PluginFile& out) {
        static const std::string kind = ".restart-page";
        if (path.size() < kind.size() || path.compare(path.size() - kind.size(), kind.size(), kind) != 0) return false;
        out.path = out.library = path; out.name = "Restart Page"; out.instrument = 1;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<RestartPage>(); }
    static void note(const std::string& what) { std::lock_guard<std::mutex> held(lock); seen.push_back(what); }
    static std::string since(size_t n) { // what reached it from the `n`th on
        std::lock_guard<std::mutex> held(lock);
        std::string out;
        for (size_t k = n; k < seen.size(); ++k) out += (out.empty() ? "" : ", ") + seen[k];
        return out;
    }
    static size_t count() { std::lock_guard<std::mutex> held(lock); return seen.size(); }
    bool screenDraw(const sample_screen_frame& frame, bool& changed) override {
        ++tries;
        if (stall) return false;
        if (frame.redraw_all) note("start");
        changed = true;
        return true;
    }
    bool screenEvent(const ScreenInput& in, bool& used) override {
        used = true;
        note(in.key == ScreenKey::Wheel ? "wheel " + std::to_string(in.value) : in.key == ScreenKey::Push ? "push" : "key");
        return true;
    }
    uint32_t screenKeys() const override { return screen_key_back; }
};

// Inputs made as a plug-in's page comes into view: each reaches that page once, after its first whole frame (which
// starts it over), in order, however long that frame takes; one made on a page left before it was drawn acts on no
// other; one made in the tick the page came into view is not lost.
unsigned screen_first_frame() {
    namespace fs = std::filesystem;
    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: a page's first frame, %s\n", what.c_str()); ++failed; }
    };
    auto with = [&](auto&& what) { return shell.console(now, what); };
    auto tick = [&] { with([](Context& c) { c.plugins_tick(c.now); return 0; }); };
    auto wait = [&](auto&& ready) {
        for (int n = 0; n < 600; ++n) {
            now += 60;
            if (with([&](Context& c) { c.plugins_tick(c.now); return ready(c); })) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    };
    // The rack's screen thread asked for at least two more frames: it went round with what was queued in hand.
    auto round = [&] {
        const unsigned at = RestartPage::tries;
        for (int n = 0; n < 2000 && RestartPage::tries < at + 2; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return RestartPage::tries >= at + 2;
    };
    const fs::path file = fs::temp_directory_path() / "melodee-first-frame.restart-page";
    std::ofstream(file) << "x";
    register_plugin_kind({"TEST", RestartPage::describe, RestartPage::open});
    auto rack = std::make_unique<PluginRack>(*owned_host, "first-frame-");
    auto page = [](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen); };
    auto edit = [](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Plugin, StageKind::PluginEdit); };
    unsigned entry = 0;
    auto in_view = [&](Context& c) { return plugin_screen_place(c.project, c.ui).entry == int(entry) && c.ui.plugin_panel.screen; };
    with([&](Context& c) { // as choose_plugin() puts one on a track
        c.plugins = rack.get();
        c.select_track(6);
        entry = unsigned(free_plugin_entry(c.project));
        std::snprintf(c.project.plugins[entry].path, plugin_path_length, "%s", file.c_str());
        c.track().plugin = uint8_t(entry);
        c.send({Command::Type::TrackPlugin, 6, 0, 0, int16_t(entry)});
        c.load_sound(6, EngineKind::Plugin, 0);
        c.sync_plugins();
        edit(c);
        return 0;
    });
    check(wait([&](Context& c) { return c.ui.plugin_panel.entry == entry && c.ui.plugin_panel.status == PluginStatus::Ready && c.ui.plugin_panel.has_screen; }),
          "it opens");
    with([&](Context& c) { page(c); return 0; });
    check(wait(in_view), "its page drawn");
    // Away and back, its first frame refused until let go: what was turned and pushed meanwhile comes after it.
    with([&](Context& c) { edit(c); c.plugins_tick(c.now); return 0; });
    RestartPage::stall = true;
    size_t at = RestartPage::count();
    with([&](Context& c) { page(c); c.plugins_tick(c.now); return 0; });
    const bool taken = with([](Context& c) { return c.plugin_screen_input(ScreenKey::Wheel, 1) && c.plugin_screen_input(ScreenKey::Wheel, 2) && c.plugin_screen_input(ScreenKey::Push, 1); });
    check(taken, "taken while its frame waits");
    check(round(), "the screen thread goes round");
    RestartPage::stall = false;
    check(wait([&](Context&) { return RestartPage::count() >= at + 4; }), "all of it reached the page (" + RestartPage::since(at) + ")");
    check(RestartPage::since(at) == "start, wheel 1, wheel 2, push", "once each, after the page started over (" + RestartPage::since(at) + ")");
    // Turned on a page that is left before it was drawn, then back: the turn acts on neither.
    with([&](Context& c) { edit(c); c.plugins_tick(c.now); return 0; });
    RestartPage::stall = true;
    at = RestartPage::count();
    check(with([&](Context& c) { page(c); c.plugins_tick(c.now); return c.plugin_screen_input(ScreenKey::Wheel, 5); }), "taken");
    check(round(), "the screen thread goes round again");
    with([&](Context& c) { edit(c); c.plugins_tick(c.now); return 0; });
    with([&](Context& c) { page(c); c.plugins_tick(c.now); return 0; });
    RestartPage::stall = false;
    check(wait([&](Context&) { return RestartPage::count() >= at + 1; }), "drawn again");
    check(with([](Context& c) { return c.plugin_screen_input(ScreenKey::Wheel, 6); }), "turned there");
    check(wait([&](Context&) { return RestartPage::count() >= at + 2; }), "the turn made there reached it");
    tick();
    check(RestartPage::since(at) == "start, wheel 6", "a turn made on a page left before it was drawn: dropped (" + RestartPage::since(at) + ")");
    // Turned in the very tick its page came into view (before the tick tells the rack): not lost.
    with([&](Context& c) { edit(c); c.plugins_tick(c.now); return 0; });
    at = RestartPage::count();
    with([&](Context& c) { page(c); return c.plugin_screen_input(ScreenKey::Wheel, 3); });
    check(wait([&](Context&) { return RestartPage::count() >= at + 2; }), "turned as it came into view: reached it (" + RestartPage::since(at) + ")");
    check(RestartPage::since(at) == "start, wheel 3", "after its first frame (" + RestartPage::since(at) + ")");

    with([](Context& c) { c.plugins = nullptr; return 0; });
    rack.reset();
    plugin_kinds().pop_back();
    fs::remove(file);
    return failed;
}

// A plug-in picked from PLUG-INS into a chain's slot: one undo step, whatever its entry in Project::plugins held. With
// all 32 filled and one of them unused, that one is taken, and an undo gives back what it named as well.
unsigned plugin_add_steps() {
    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns());
    auto rack = std::make_unique<PluginRack>(*owned_host, "add-steps-");
    uint32_t now = 1000;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: a plug-in added, %s\n", what.c_str()); ++failed; }
    };
    auto with = [&](auto&& what) { return shell.console(now += 20, what); };
    auto file = [](const char* name) {
        PluginFile f;
        f.path = f.library = std::string("/none/") + name + ".so"; f.name = name; f.format = PluginFormat::Vst2; f.instrument = 0; f.note_fx = 1;
        return f;
    };
    constexpr unsigned spare = 7, chain = 5; // the entry nothing uses; track 6's chain
    with([&](Context& c) {
        c.plugins = rack.get();
        for (auto& t : c.project.tracks) if (t.engine == EngineKind::Plugin) t.engine = EngineKind::Midi;
        for (unsigned n = 0; n < mix_chain_count; ++n) for (unsigned k = 0; k < max_slots; ++k) c.project.chain(n).slots[k] = {};
        unsigned e = 0;
        for (unsigned n = 8; n < mix_chain_count && e < max_plugins; ++n)
            for (unsigned k = 0; k < c.project.chain(n).size && e < max_plugins; ++k, ++e) {
                std::snprintf(c.project.plugins[e].path, plugin_path_length, "/none/old%u.so", e);
                std::snprintf(c.project.plugins[e].name, sizeof c.project.plugins[e].name, "Old %u", e);
                if (e != spare) c.project.chain(n).slots[k] = {plugin_effect_kind, false, {int16_t(e), 0, 0, 0, 0, 0}};
            }
        c.select_track(chain);
        c.plugins_tick(now);
        return 0;
    });
    auto pushes = [&] { return with([](Context& c) { c.close_gesture(); return c.edits.pushes; }); };
    auto named = [&] { return with([&](Context& c) { return std::string(c.project.plugins[spare].name); }); };
    auto slot = [&](unsigned k) { return with([&](Context& c) { return c.project.chain(chain).slots[k]; }); };
    auto undo = [&] { with([](Context& c) { c.undo(); return 0; }); };
    auto redo = [&] { with([](Context& c) { c.redo(); return 0; }); };
    auto pick = [&](unsigned k, const PluginFile& f) {
        with([&](Context& c) { c.open(PageId::Rack); c.open_plugin_picker(UiState::PluginTarget::Effect, chain, k); c.choose_plugin(f); return 0; });
    };
    auto holds = [&](unsigned k) { const auto s = slot(k); return s.kind == plugin_effect_kind && s.params[0] == int(spare); };

    check(with([](Context& c) { return free_plugin_entry(c.project); }) == int(spare), "one entry is unused");
    unsigned before = pushes();
    pick(0, file("New"));
    check(holds(0) && named() == "New" && pushes() == before + 1, "an effect: one step (" + std::to_string(pushes() - before) + ")");
    undo(); check(!slot(0).used() && named() == "Old 7", "undone: the slot empty, the entry as it was");
    redo(); check(holds(0) && named() == "New", "done again");
    before = pushes();
    pick(0, file("Other"));
    check(holds(0) && named() == "Other" && pushes() == before + 1, "another in its place: one step");
    undo(); check(holds(0) && named() == "New", "undone: the one before");
    undo(); check(!slot(0).used() && named() == "Old 7", "and the add");
    // CHANGE on a built-in effect.
    with([](Context& c) { c.set_effect(chain, 0, EffectKind::TapeEcho); c.set_effect_param(chain, 0, 0, 3); return 0; });
    const auto echo = slot(0);
    before = pushes();
    pick(0, file("New"));
    check(holds(0) && pushes() == before + 1, "in a built-in effect's place: one step");
    undo(); check(slot(0).kind == echo.kind && slot(0).params == echo.params && named() == "Old 7", "undone: that effect and its values");
    redo(); check(holds(0) && named() == "New", "done again in its place");
    undo();
    // Another track in hand with the list still open: it closes, both tracks' effects kept.
    with([](Context& c) { c.set_effect(chain + 1, 0, EffectKind::TapeEcho); c.open(PageId::Rack); c.open_plugin_picker(UiState::PluginTarget::Effect, chain, 0); return 0; });
    const bool shut = with([&](Context& c) { c.select_track(chain + 1); c.choose_plugin(file("New")); return c.ui.page == PageId::Rack; });
    check(shut && slot(0).kind == echo.kind && named() == "Old 7", "another track: the list closes, nothing replaced");
    const bool closed = with([&](Context& c) { c.select_track(chain); c.open_plugin_picker(UiState::PluginTarget::Effect, chain, 0); c.set_effect(chain, 0, EffectKind::None); c.choose_plugin(file("New")); return c.ui.page; }) != PageId::Plugins;
    check(closed && !slot(0).used() && named() == "Old 7", "its effect gone: the list closes, nothing added");
    with([](Context& c) { c.set_effect(chain + 1, 0, EffectKind::None); c.select_track(chain); return 0; });
    // A MIDI FX the same way: added, then in a built-in one's place.
    with([](Context& c) { c.set_effect(chain, 0, EffectKind::None); c.track().engine = EngineKind::Midi; c.track().note_fx = NoteFxChain {}; return 0; });
    auto fx = [&] { return with([](Context& c) { return c.track().note_fx; }); };
    auto pick_fx = [&](unsigned k, const PluginFile& f) {
        with([&](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Midi, StageKind::NoteFx); c.open_plugin_picker(UiState::PluginTarget::NoteFx, chain, k); c.choose_plugin(f); return 0; });
    };
    auto plays = [&](unsigned k) { const auto c = fx(); return c.slots[k].kind == NoteFxKind::Plugin && c.slots[k].params[0] == int(spare); };
    before = pushes();
    pick_fx(0, file("New"));
    check(plays(0) && named() == "New" && pushes() == before + 1, "a MIDI FX: one step");
    undo(); check(!fx().count() && named() == "Old 7", "a MIDI FX undone: the slot empty, the entry as it was");
    redo(); check(plays(0) && named() == "New", "a MIDI FX done again");
    before = pushes();
    pick_fx(0, file("Other"));
    check(plays(0) && named() == "Other" && pushes() == before + 1, "another MIDI FX in its place: one step");
    undo(); check(plays(0) && named() == "New", "undone: the MIDI FX before");
    undo(); check(!fx().count() && named() == "Old 7", "and its add");
    with([](Context& c) { c.add_note_fx(NoteFxKind::Strum); return 0; });
    const auto strum = fx();
    before = pushes();
    pick_fx(0, file("New"));
    check(plays(0) && fx().count() == 1 && pushes() == before + 1, "in a built-in MIDI FX's place: one step");
    undo(); check(same_note_fx(fx(), strum) && named() == "Old 7", "undone: that MIDI FX and its values");
    redo(); check(plays(0) && named() == "New", "done again in that MIDI FX's place");
    undo();
    // An entry no plug-in was ever in: one step too.
    with([](Context& c) { c.project.plugins[spare] = {}; c.set_effect(chain, 0, EffectKind::None); return 0; });
    before = pushes();
    pick(0, file("New"));
    check(holds(0) && pushes() == before + 1, "a free entry: one step");
    undo(); check(!slot(0).used(), "undone: the slot empty");
    // An instrument on a track: its entry the same way.
    with([](Context& c) { std::snprintf(c.project.plugins[spare].path, plugin_path_length, "/none/old7.so"); std::snprintf(c.project.plugins[spare].name, 16, "Old 7"); return 0; });
    before = pushes();
    auto synth = file("Synth"); synth.instrument = 1;
    const auto was = with([](Context& c) { return c.track().engine; });
    with([&](Context& c) { c.open(PageId::Stage); c.open_plugin_picker(UiState::PluginTarget::Instrument); c.choose_plugin(synth); return 0; });
    check(with([](Context& c) { return c.track().engine == EngineKind::Plugin && c.track().plugin == spare; }) && named() == "Synth" && pushes() == before + 1, "an instrument: one step");
    undo(); check(with([](Context& c) { return c.track().engine; }) == was && named() == "Old 7", "undone: the track and the entry as they were");
    with([](Context& c) { c.plugins = nullptr; return 0; });
    return failed;
}

// A stand-in whose state is never read whole by its time (plugin/timed_state.h), as a Schwung module's page that waits on
// the network: every save with it on a track is late (Context::plugins_late).
struct LateState final : KnobPage, TimedState {
    static bool describe(const std::string& path, PluginFile& out) {
        static const std::string kind = ".late-state";
        if (path.size() < kind.size() || path.compare(path.size() - kind.size(), kind.size(), kind) != 0) return false;
        out.path = out.library = path; out.name = "Late State"; out.instrument = 1;
        return true;
    }
    static std::unique_ptr<juce::AudioPluginInstance> open(const PluginFile&, double, int, std::string&) { return std::make_unique<LateState>(); }
    StateRead stateBy(juce::MemoryBlock&, std::chrono::steady_clock::time_point, bool) override { return StateRead::Late; }
};

// The Move's controls on a ProjectFileBench: "Mine" open (tempo 120 in its file), "Other" (100) and the folder "Set"
// beside it; autosave and the open project's changes (tempo 140) as given.
struct OverviewBench : ProjectFileBench {
    using M = move_surface::Button;
    move::MoveLayer layer;
    std::array<int32_t, 2 * EngineHost::block> out {};
    OverviewBench(const Platform& p, const std::filesystem::path& r, bool autosave, bool changed) : ProjectFileBench(p, r), layer(*shell) {
        shell->load_engine(); // what it sends the engine marks the project changed: saved again, as it is
        with([&](Context& c) { c.ui.settings.autosave = autosave; c.save_project(); });
        settle();
        if (changed) edit(140);
    }
    void send(MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); }
    void key(M k, bool down) { send(move_key(k, down)); }
    void press(M k) { key(k, true); key(k, false); }
    void pad(unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    }
    void tap_pad(int n) { pad(unsigned(n), true); pad(unsigned(n), false); }
    void step(unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    }
    void wheel(int delta) { MoveInput in; in.kind = MoveInput::Kind::Wheel; in.delta = delta; send(in); }
    void overview_keys() { now += 400; key(M::Shift, true); step(0, true); step(0, false); key(M::Shift, false); } // Shift + Step 1, nothing caught up
    void overview() { overview_keys(); settle_all(); } // Shift + Step 1
    uint32_t waits_for() { return with([](Context& c) { return c.overview_load; }); } // the load the Overview's Play waits for, 0 none
    bool playing() { for (int n = 0; n < 4; ++n) host->render(out.data(), EngineHost::block, 1.0f); return host->playing(); }
    void settle_all() { for (int n = 0; n < 4; ++n) { settle(); playing(); } } // the card, the shell and the engine caught up
    void yes() { wheel(1); press(M::WheelPush); settle_all(); } // the wheel onto the verb, its push
    void no() { press(M::Back); settle_all(); }                   // a sheet's Back: its B1, cancel
    int pad_of(const std::string& file) {
        ProjectStore::View v;
        store->view(v);
        for (const auto& e : v.entries) if (e.path == file) return e.pad;
        return -1;
    }
    UiState ui() { return with([](Context& c) { return c.ui; }); }
    bool dirty() { return with([](Context& c) { return c.dirty; }); }
    int tempo_now() { return with([](Context& c) { return c.project.tempo / 10; }); }
    std::string drawn(bool asked) { // the Move's screen as drawn now (`asked` false: the same without the question)
        auto s = std::make_unique<Snapshot>();
        shell->snapshot(*s, now);
        if (!asked) s->ui.ask = UiState::Ask::None;
        melodee::move_screens::Screen screen;
        melodee::move_screens::draw(screen, *s);
        std::string bits;
        for (int y = 0; y < melodee::move_screens::height; ++y)
            for (int x = 0; x < melodee::move_screens::width; ++x) bits += screen.get(x, y) ? '1' : '0';
        return bits;
    }
};

// The Set Overview (Ableton Move's Shift + Step 1) never drops unsaved changes. Every way out of it that opens another
// project or makes a new one (Back or a track button with its pad picked, Play on it, Back on an empty pad) does as the
// Project list's LOAD and NEW: the open project saved first where autosave is on, the Project list's question where
// its changes would go (Autosave Off, no file yet, a save that came late). No leaves the project, its changes and the
// Overview as they were; yes goes on with what was asked. The open project's own pad and a folder ask nothing. All of it
// through the Move's own controls, on real files.
unsigned overview_unsaved() {
    namespace fs = std::filesystem;
    using M = move_surface::Button;
    using Ask = UiState::Ask;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: the Set Overview, %s\n", what.c_str()); ++failed; }
    };
    const fs::path top = fs::temp_directory_path() / ("melodee-overview-unsaved-" + std::to_string(::getpid()));
    const fs::path root = top / "Projects";
    std::error_code error;
    fs::remove_all(top, error);
    const char* env = std::getenv("MELODEE_PROJECTS");
    const std::string env_before = env ? env : "";
    ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
    const Platform platform(top / "sys", top / "proc"); // no card of its own
    const std::string mine = (root / "Mine.mldp").string(), other = (root / "Other.mldp").string();
    // What stays while the question is open, or once it is answered No: the Overview, "Mine" with its changes, its file
    // as it was saved, nothing playing.
    auto unchanged = [&](OverviewBench& b, const std::string& what, Ask asked) {
        const auto u = b.ui();
        check(u.ask == asked, what + ": " + (asked == Ask::None ? "no question" : "asked"));
        check(u.page == PageId::Overview, what + ": the Overview stays");
        check(b.path() == mine && b.dirty() && b.tempo_now() == 140, what + ": Mine still open, its changes unsaved");
        check(b.tempo(mine) == 120, what + ": Mine's file as it was saved");
        check(!b.playing(), what + ": nothing playing");
    };

    { // Autosave Off, changes: Back with another project's pad picked.
        OverviewBench b(platform, root, false, true);
        b.overview();
        check(b.ui().page == PageId::Overview, "Shift + Step 1: the Overview");
        b.tap_pad(b.pad_of(other));
        b.press(M::Back);
        b.settle_all();
        unchanged(b, "Back on Other, Autosave Off", Ask::LoadLoses);
        check(b.ui().ask_target == 3, "Back on Other: the Project list's question, Mine stays as last saved");
        check(b.with([](Context& c) { return ask_title(c.project, c.ui); }) == "Load Other?", "Back on Other: asks to load Other");
        check(b.drawn(true) != b.drawn(false), "Back on Other: the question drawn on the Move's screen");
        b.no();
        unchanged(b, "Back on Other, No", Ask::None);
        check(b.ui().overview_pick == b.pad_of(other), "No: Other still picked");
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Back on Other again: asked again");
        b.yes();
        check(b.ui().ask == Ask::None && b.path() == other && b.tempo_now() == 100, "Back on Other, yes: Other open");
        check(b.ui().page == PageId::Stage && !b.playing(), "Back on Other, yes: on Play (Stage), not playing");
        check(b.tempo(mine) == 120, "Back on Other, yes: Mine's changes left behind, its file as it was saved");
    }
    { // Autosave Off, changes: a track button with another project's pad picked (opens it, as Back does).
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Row2);
        b.settle_all();
        unchanged(b, "a track button on Other, Autosave Off", Ask::LoadLoses);
        b.no();
        unchanged(b, "a track button on Other, No", Ask::None);
        b.press(M::Row2);
        b.settle_all();
        b.yes();
        check(b.path() == other && b.ui().page == PageId::Stage && !b.playing(), "a track button on Other, yes: Other open on Play, not playing");
    }
    { // Autosave Off, changes: Play with another project's pad picked (opens it and plays it, the Overview staying).
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        unchanged(b, "Play on Other, Autosave Off", Ask::LoadLoses);
        b.no();
        unchanged(b, "Play on Other, No", Ask::None);
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Play on Other again: asked again");
        b.yes();
        b.settle_all();
        check(b.path() == other && b.tempo_now() == 100, "Play on Other, yes: Other open");
        check(b.ui().page == PageId::Overview && b.ui().overview_pick == b.pad_of(other), "Play on Other, yes: the Overview stays, Other picked");
        check(b.playing(), "Play on Other, yes: Other playing");
        check(b.tempo(mine) == 120, "Play on Other, yes: Mine's changes left behind");
    }
    { // Autosave Off, changes: Back on an empty pad (a new project, there at its first save).
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        unchanged(b, "Back on an empty pad, Autosave Off", Ask::NewProject);
        check(b.ui().ask_target == 3, "Back on an empty pad: the Project list's NEW question, Mine stays as last saved");
        check(b.drawn(true) != b.drawn(false), "Back on an empty pad: the question drawn on the Move's screen");
        check(b.ui().overview_new < 0, "Back on an empty pad, asked: the pad not taken yet");
        b.no();
        unchanged(b, "Back on an empty pad, No", Ask::None);
        check(b.ui().overview_pick == 30 && b.ui().overview_new < 0, "Back on an empty pad, No: the pad still picked, not taken");
        b.press(M::Back);
        b.settle_all();
        b.yes();
        check(b.path().empty() && b.ui().page == PageId::Stage && b.ui().overview_new == 30, "Back on an empty pad, yes: a new project on Play, for pad 31");
        check(!b.playing(), "Back on an empty pad, yes: not playing");
        check(b.tempo(mine) == 120, "Back on an empty pad, yes: Mine's changes left behind");
        b.with([&](Context& c) { c.save_project_to(b.at("Fresh")); c.store->list(""); });
        b.settle_all();
        check(b.pad_of(b.at("Fresh")) == 30, "Back on an empty pad, yes: the new project takes pad 31 at its first save");
    }
    { // Autosave Off, changes: Delete's question answered by Back, the options' LOAD, a folder, the open project's own pad.
        OverviewBench b(platform, root, false, true);
        b.overview();
        const int at = b.pad_of(other);
        b.tap_pad(at);
        b.key(M::Delete, true); b.tap_pad(at); b.key(M::Delete, false);
        check(b.ui().overview_asks == at, "Delete held + Other's pad: asked");
        b.press(M::Back);
        b.settle_all();
        check(b.ui().overview_asks < 0 && fs::exists(other), "Back while Delete asks: no, Other kept");
        unchanged(b, "Back while Delete asks", Ask::None);
        // Its options (Shift + its pad): the Project list's sheet, whose LOAD asks as the Project list does.
        b.now += 400; // apart from the last Shift: no Shift lock
        b.key(M::Shift, true); b.tap_pad(at); b.key(M::Shift, false);
        b.settle_all();
        check(b.ui().page == PageId::Project && b.ui().sheet_open, "Shift + Other's pad: its options");
        b.press(M::WheelPush);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses && b.path() == mine && b.dirty(), "the options' LOAD: asked");
        b.no();
        check(b.ui().ask == Ask::None && b.path() == mine && b.dirty() && b.tempo_now() == 140, "the options' LOAD, No: Mine still open, unsaved");
        b.overview();
        check(b.ui().page == PageId::Overview, "Shift + Step 1 from the options: the Overview again");
        // A folder: in, nothing asked.
        b.tap_pad(b.pad_of((root / "Set").string()));
        b.press(M::Back);
        b.settle_all();
        check(b.with([](Context& c) { return c.project_folder; }) == "Set", "Back on a folder: in");
        check(b.ui().overview_pick < 0, "Back on a folder: nothing picked in it (Mine is not there)");
        unchanged(b, "Back on a folder", Ask::None);
        // Back with nothing picked there: Play, nothing asked.
        b.now += 600; // apart from the last Back: no double press
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.ui().page == PageId::Stage && b.path() == mine && b.dirty(), "Back in a folder, nothing picked: Play, nothing asked");
        // The open project's own pad: Play, nothing asked, its changes kept.
        b.with([](Context& c) { c.project_folder.clear(); });
        b.overview();
        b.tap_pad(b.pad_of(mine));
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.ui().page == PageId::Stage, "Back on Mine's own pad: Play, nothing asked");
        check(b.path() == mine && b.dirty() && b.tempo_now() == 140, "Back on Mine's own pad: its changes kept");
    }
    { // Autosave on, changes: saved first, then on, nothing asked.
        OverviewBench b(platform, root, true, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path() == other && b.tempo_now() == 100 && b.ui().page == PageId::Stage, "Back on Other, Autosave on: Other open, nothing asked");
        check(b.tempo(mine) == 140, "Back on Other, Autosave on: Mine's file holds its changes");
        check(!b.playing(), "Back on Other, Autosave on: not playing");
    }
    {
        OverviewBench b(platform, root, true, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path() == other && b.ui().page == PageId::Overview, "Play on Other, Autosave on: Other open, nothing asked, the Overview stays");
        check(b.playing(), "Play on Other, Autosave on: playing");
        check(b.tempo(mine) == 140, "Play on Other, Autosave on: Mine's file holds its changes");
    }
    {
        OverviewBench b(platform, root, true, true);
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path().empty() && b.ui().page == PageId::Stage && b.ui().overview_new == 30, "Back on an empty pad, Autosave on: a new project for pad 31, nothing asked");
        check(b.tempo(mine) == 140, "Back on an empty pad, Autosave on: Mine's file holds its changes");
        check(!b.playing(), "Back on an empty pad, Autosave on: not playing");
    }
    { // No changes: nothing asked.
        OverviewBench b(platform, root, false, false);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path() == other && b.ui().page == PageId::Overview && b.playing(), "no changes, Play on Other: playing, nothing asked");
        b.with([](Context& c) { c.stop(); });
        b.playing();
        b.tap_pad(b.pad_of(mine));
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path() == mine && b.ui().page == PageId::Stage, "no changes, Back on Mine: open, nothing asked");
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::None && b.path().empty() && b.ui().overview_new == 30, "no changes, Back on an empty pad: a new project, nothing asked");
        // A project with no file yet, and changes: they would go, so asked (never saved).
        b.edit(90);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 2 && b.path().empty(), "never saved, changes, Back on Other: asked");
    }
    { // Round 2: a job done at once under the Overview's question (Delete held + a track button: that track cleared,
      // ask(ClearTrack) done at once) leaves the question the Overview's: LOAD after Play still plays it there.
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Play on Other, then Delete + a track button: asked first");
        b.key(M::Delete, true); b.press(M::Row1); b.key(M::Delete, false);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Delete + a track button under the question: the question still open");
        b.yes();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview && b.playing(), "Delete + a track button, then yes: Other plays, the Overview stays");
    }
    { // The same under NEW: yes still makes the new project for the pad picked.
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        b.key(M::Delete, true); b.press(M::Row1); b.key(M::Delete, false);
        b.settle_all();
        check(b.ui().ask == Ask::NewProject, "Delete + a track button under NEW: the question still open");
        b.yes();
        check(b.path().empty() && b.ui().page == PageId::Stage && b.ui().overview_new == 30, "Delete + a track button, then NEW: the new project for pad 31");
    }
    { // Round 2: Play, LOAD, then Play again (or Back) on that pad before it is in: not asked about again.
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.wheel(1); b.press(M::WheelPush); // LOAD: Other on its way, not in yet
        b.press(M::Play);
        check(b.ui().ask == Ask::None, "Play again before Other is in: not asked again");
        b.settle_all();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview && b.playing(), "Play again before Other is in: it plays once in, the Overview staying");
    }
    {
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.wheel(1); b.press(M::WheelPush);
        b.now += 600;
        b.press(M::Back);
        check(b.ui().ask == Ask::None, "Back before Other is in: not asked again");
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Stage && !b.playing(), "Back before Other is in: Other open on Play, not playing");
    }
    { // Round 2, held in round 4: the Overview left before Play's project is in (Shift + Step 1, or Back on its pad), or
      // once it is in but its samples still load (Back): the wait for it ends there, its samples still loading. It comes
      // in as any load, not played, and the Overview opened again while the Loading sheet shows plays nothing once they
      // are in. The audio thread parks for a load, as on the device, so the Loading sheet stays until a block is rendered
      // or 250 ms pass with none: the shell ticks (settle()) with no block rendered (playing()) until the Overview is open
      // again.
      // Autosave on: Mine's changes written first, Other's load asked for only then.
        enum class Left { Closed, Back, Loading };
        for (const Left left : {Left::Closed, Left::Back, Left::Loading})
            for (const bool autosave : {false, true}) {
                const std::string what = std::string(left == Left::Closed ? "left before Other is in (Shift + Step 1)"
                                                     : left == Left::Back ? "left before Other is in (Back on its pad)"
                                                                          : "left once Other is in, its samples loading (Back)")
                    + (autosave ? ", Autosave on" : "");
                OverviewBench b(platform, root, autosave, autosave);
                b.host->set_parking(true);
                b.overview();
                b.tap_pad(b.pad_of(other));
                b.press(M::Play);
                if (autosave) {
                    check(b.waits_for() == 0 && b.path() == mine, what + ": Mine saved first, Other not asked for yet");
                    b.settle(); // written: Other asked for
                    check(b.tempo(mine) == 140 && b.waits_for() != 0 && b.path() == mine, what + ": Mine's changes written, then Other asked for");
                }
                if (left == Left::Closed) b.overview_keys();
                else if (left == Left::Back) { b.now += 600; b.press(M::Back); }
                else {
                    b.settle(); // in, under the Overview
                    const auto u = b.ui();
                    check(b.path() == other && u.loading && u.page == PageId::Overview && b.waits_for() != 0, what + ": in under the Overview, its samples loading, still waited for");
                    b.press(M::Back); // at once: its samples still loading
                }
                check(b.ui().page != PageId::Overview, what + ": the Overview closed");
                b.settle(); // in (or a tick of it in) with the Overview closed
                const auto in = b.ui();
                check(b.path() == other && in.loading && in.page != PageId::Overview, what + ": Other open, the Overview closed, its samples loading");
                check(b.waits_for() == 0, what + ": in with the Overview closed: the wait for it ended");
                b.overview_keys(); // Shift + Step 1 while the Loading sheet shows
                const auto again = b.ui();
                check(again.loading && again.page == PageId::Overview && again.overview_pick == b.pad_of(other),
                      what + ": the Overview again while its samples load, Other's pad picked");
                b.settle_all();
                b.settle_all();
                check(!b.ui().loading && b.ui().page == PageId::Overview && b.path() == other && !b.playing(), what + ": its samples in: nothing plays");
            }
    }
    { // Round 2: a load that fails leaves nothing to play: the open project does not play unasked later.
        OverviewBench b(platform, root, false, false);
        b.overview();
        std::ofstream(other, std::ios::binary | std::ios::trunc) << "not a project";
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.settle_all();
        check(b.path() == mine && !b.playing(), "Play on a project that cannot load: Mine open, nothing to play");
        b.overview();
        b.overview(); // closed, opened again: Mine picked
        b.settle_all();
        check(b.ui().page == PageId::Overview && !b.playing(), "the Overview again after a failed load: nothing plays");
    }
    { // Round 2: the Overview closed (Shift + Step 1) under its question. Play's yes cannot play there any more: the
      // question closes as No. LOAD from Back and NEW still do what was asked.
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Play on Other: asked");
        b.overview();
        b.settle_all();
        check(b.ui().ask == Ask::None && b.ui().page != PageId::Overview, "Play's question, the Overview closed: closed as No");
        check(b.path() == mine && b.dirty() && b.tempo_now() == 140 && !b.playing(), "Play's question closed as No: Mine as it was, nothing playing");
    }
    {
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Back);
        b.settle_all();
        b.overview();
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Back's question, the Overview closed: still asked");
        b.yes();
        check(b.path() == other && b.ui().page == PageId::Stage && !b.playing(), "Back's question answered after Shift + Step 1: Other open on Play");
    }
    {
        OverviewBench b(platform, root, false, true);
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        b.overview();
        b.settle_all();
        check(b.ui().ask == Ask::NewProject, "NEW's question, the Overview closed: still asked");
        b.yes();
        check(b.path().empty() && b.ui().page == PageId::Stage && b.ui().overview_new == 30, "NEW answered after Shift + Step 1: the new project for pad 31");
    }
    { // Round 3: a job done at once under the Overview's question (Delete held + a track button: that track cleared at
      // once) leaves the question its own target, name and file: drawn as it was. LOAD (Play on Other), NEW (Back on an
      // empty pad).
        for (bool load : {true, false}) {
            OverviewBench b(platform, root, false, true);
            b.overview();
            b.tap_pad(load ? b.pad_of(other) : 30);
            b.press(load ? M::Play : M::Back);
            b.settle_all();
            const std::string what = load ? "LOAD's question" : "NEW's question";
            const auto before = b.ui();
            const std::string drawn = b.drawn(true), file = b.with([](Context& c) { return c.load_asked; });
            const bool used = b.with([](Context& c) { return c.project.tracks[0].used(); });
            check(before.ask == (load ? Ask::LoadLoses : Ask::NewProject) && before.ask_target == 3, what + ": asked, Mine stays as last saved");
            b.key(M::Delete, true); b.press(M::Row1); b.key(M::Delete, false);
            b.settle_all();
            const auto after = b.ui();
            check(used && !b.with([](Context& c) { return c.project.tracks[0].used(); }), what + ", Delete + a track button: track 1 cleared");
            check(after.ask == before.ask && after.ask_target == before.ask_target, what + ", Delete + a track button: its own target kept");
            check(std::string(after.ask_name.data()) == before.ask_name.data() && b.with([](Context& c) { return c.load_asked; }) == file,
                  what + ", Delete + a track button: its own name and file kept");
            check(b.drawn(true) == drawn, what + ", Delete + a track button: every word drawn as before");
        }
    }
    // An MPC project beside them (Other's, written as MPC 3 writes one); `data` false: its samples' folder not there.
    auto mpc_project = [&](const std::string& name, bool data) {
        { // a real WAV under Mine's kick, so that the project's folder gets a copy
            std::ofstream f(root / "Mine Samples" / "Kick.wav", std::ios::binary | std::ios::trunc);
            auto le = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i) f.put(char((v >> (8 * i)) & 0xff)); };
            const uint32_t frames = 64;
            f.write("RIFF", 4); le(36 + frames * 4, 4); f.write("WAVEfmt ", 8); le(16, 4); le(1, 2); le(2, 2);
            le(44100, 4); le(44100 * 4, 4); le(4, 2); le(16, 2); f.write("data", 4); le(frames * 4, 4);
            for (uint32_t n = 0; n < frames * 2; ++n) le(0, 2);
        }
        std::ifstream in(other, std::ios::binary);
        const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(in), {});
        auto project = std::make_unique<Project>();
        auto patterns = std::make_unique<PatternBank>();
        Mpc3Export report;
        const bool made = load_project(bytes, *project, *patterns).empty() && export_mpc3_project(*project, *patterns, root.string(), name, report).empty();
        if (!data) fs::remove_all(root / (name + "_[ProjectData]"), error);
        const std::string path = (root / (name + ".xpj")).string();
        check(made && fs::exists(path), "an MPC project " + name + " beside them");
        return path;
    };
    { // Round 3: Play on an MPC project (opened as a copy, with no file of its own yet): played once it is in, as any
      // other; and Play on its pad after is not dead (asked, as for any project not open: the copy is not saved).
        OverviewBench b(platform, root, false, false);
        const std::string imported = mpc_project("Imported", true);
        b.overview();
        check(b.pad_of(imported) >= 0, "the MPC project on a pad");
        b.tap_pad(b.pad_of(imported));
        b.press(M::Play);
        b.settle_all();
        b.settle_all();
        check(b.path().empty() && b.with([](Context& c) { return c.import_unsaved; }) && b.ui().page == PageId::Overview && b.playing(),
              "Play on an MPC project: opened as a copy and played, the Overview staying");
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses, "Play on the MPC project's pad again: not dead (asked, the copy not saved)");
    }
    { // Round 3: a load that fails before Play's lands (Play on a broken project, then on Other, before either is in):
      // Other still plays once it is in.
        OverviewBench b(platform, root, false, false);
        const std::string broken = (root / "Broken.mldp").string();
        std::ofstream(broken, std::ios::binary) << "not a project";
        b.overview();
        check(b.pad_of(broken) >= 0, "the broken project on a pad");
        b.tap_pad(b.pad_of(broken));
        b.press(M::Play);
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle_all();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview && b.playing(), "a load failed before Play's: Other plays once in");
    }
    { // Round 3: the Overview closed and opened again before Play's project is in: its pad picked again, and it plays
      // once it is in, the Overview staying. Play on it then: the open one, stopped. Round 4: its samples held loading
      // (the audio thread parks for a load), it is still waited for while they load.
        OverviewBench b(platform, root, false, false);
        b.host->set_parking(true);
        auto shift_step = [&] { b.now += 400; b.key(M::Shift, true); b.step(0, true); b.step(0, false); b.key(M::Shift, false); };
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        shift_step();
        check(b.ui().page != PageId::Overview && b.path() == mine, "Shift + Step 1 before Other is in: the Overview closed");
        shift_step();
        check(b.ui().page == PageId::Overview && b.ui().overview_pick == b.pad_of(other), "opened again before Other is in: Other's pad picked");
        b.settle(); // in, under the Overview
        check(b.path() == other && b.ui().loading && b.ui().page == PageId::Overview && b.waits_for() != 0,
              "opened again before Other is in: in, its samples loading, still waited for");
        b.settle_all();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview && b.playing(), "opened again before Other is in: Other plays once in");
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::None && !b.playing(), "Play on it then: the open one, stopped");
    }
    { // Round 3, the MPC's own projects (app_profile stock_projects): Play on one whose samples are not in its folder is
      // asked about first, as its Load is ("Sample not found"). ABORT gives that load up: Mine stays, nothing plays, and
      // Play on the pad again asks again.
        OverviewBench b(platform, root, false, false);
        const std::string stock = mpc_project("Stock", false);
        const auto profile = app_profile();
        app_profile().stock_projects = true;
        b.overview();
        b.tap_pad(b.pad_of(stock));
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::MissingSamples && b.path() == mine, "Play on an MPC project with its samples missing: asked first");
        b.no();
        check(b.ui().ask == Ask::None && b.path() == mine && b.ui().page == PageId::Overview && !b.playing(), "ABORT: Mine stays, nothing plays");
        b.press(M::Play);
        b.settle_all();
        check(b.ui().ask == Ask::MissingSamples, "Play on it again after ABORT: asked again, not dead");
        b.no();
        app_profile() = profile;
    }
    { // Autosave on, changes, a plug-in whose state comes late: the save before leaving is late, so asked as with Autosave
      // Off; yes makes the new project on the pad picked.
        const fs::path file = top / "late.late-state";
        std::ofstream(file) << "x";
        register_plugin_kind({"LATE", LateState::describe, LateState::open});
        OverviewBench b(platform, root, true, true);
        auto rack = std::make_unique<PluginRack>(*b.host, "overview-late-");
        unsigned entry = 0;
        b.with([&](Context& c) { // as choose_plugin() puts one on a track
            c.plugins = rack.get();
            c.select_track(6);
            entry = unsigned(free_plugin_entry(c.project));
            std::snprintf(c.project.plugins[entry].path, plugin_path_length, "%s", file.c_str());
            c.track().plugin = uint8_t(entry);
            c.send({Command::Type::TrackPlugin, 6, 0, 0, int16_t(entry)});
            c.load_sound(6, EngineKind::Plugin, 0);
            c.sync_plugins();
            c.select_track(0);
            c.dirty = true;
        });
        bool ready = false;
        for (int n = 0; n < 600 && !ready; ++n) {
            ready = b.with([&](Context& c) { c.plugins_tick(c.now); return c.plugins->status(entry) == PluginStatus::Ready; });
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(ready, "a late save: the stand-in open");
        b.overview();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 3, "a late save, Back on an empty pad: asked");
        check(b.ui().page == PageId::Overview && b.path() == mine && b.dirty(), "a late save, asked: the Overview, Mine still open and unsaved");
        b.no();
        check(b.ui().ask == Ask::None && b.ui().page == PageId::Overview && b.path() == mine && b.dirty(), "a late save, No: as it was");
        b.tap_pad(b.pad_of(other));
        b.press(M::Back);
        b.settle_all();
        check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3 && b.path() == mine, "a late save, Back on Other: asked");
        b.no();
        b.tap_pad(30);
        b.press(M::Back);
        b.settle_all();
        b.yes();
        check(b.ui().page == PageId::Stage && b.path().empty() && b.ui().overview_new == 30, "a late save, yes: the new project for pad 31, on Play");
        check(!b.playing(), "a late save, yes: not playing");
        b.with([](Context& c) { c.plugins = nullptr; });
        rack.reset();
    }
    if (env_before.empty()) ::unsetenv("MELODEE_PROJECTS"); else ::setenv("MELODEE_PROJECTS", env_before.c_str(), 1);
    fs::remove_all(top, error);
    return failed;
}

// A projects folder that really refuses the writes a save makes (task 8F): on a small tmpfs (a container's /dev/shm)
// filled to its last byte, the card full; elsewhere, or with `want_full` false, folders no one may write to, written
// to as another user (setfsuid) while this runs as root, which may write anywhere. room() gives the room back; so does
// its end, which also takes its folder away.
struct RefusingCard {
    std::filesystem::path top; // the card's folder: the projects in top/Projects
    bool full = false;         // filled; else its folders read only
    bool refusing = false;
    explicit RefusingCard(bool want_full) {
        struct statvfs shm {};
        full = want_full && ::statvfs("/dev/shm", &shm) == 0 && uint64_t(shm.f_blocks) * shm.f_frsize <= (uint64_t(256) << 20)
            && ::access("/dev/shm", W_OK) == 0;
        top = (full ? std::filesystem::path("/dev/shm") : std::filesystem::temp_directory_path())
            / ((full ? "melodee-full-" : "melodee-locked-") + std::to_string(::getpid()));
    }
    ~RefusingCard() {
        room();
        std::error_code error;
        std::filesystem::remove_all(top, error);
    }
    std::filesystem::path filler() const { return top / "filler"; }
    std::vector<std::filesystem::path> folders() const { return {top, top / "Projects", top / "Projects" / "Set", top / "Projects" / "Mine Samples"}; }
    void refuse() {
        if (refusing) return;
        refusing = true;
        if (full) { // to the last byte: big blocks, then pages, then bytes, each until the next will not go
            const int fd = ::open(filler().c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
            std::vector<char> block(size_t(1) << 16, 'x');
            for (size_t size : {block.size(), size_t(4096), size_t(1)})
                while (fd >= 0 && ::write(fd, block.data(), size) == ssize_t(size)) {}
            if (fd >= 0) ::close(fd);
            return;
        }
        for (const auto& folder : folders()) ::chmod(folder.c_str(), 0555);
        if (::geteuid() == 0) ::setfsuid(65534); // this thread's writes (the bench's service thread) as nobody's
    }
    void room() {
        if (!refusing) return;
        refusing = false;
        if (full) { ::unlink(filler().c_str()); return; }
        if (::geteuid() == 0) ::setfsuid(0);
        for (const auto& folder : folders()) ::chmod(folder.c_str(), 0755);
    }
};

// A save the card refuses never costs the changes (task 8F). The project counts as saved only once its file is
// written: refused, it stays open as it was, still changed (UNSAVED in the header, which reads `dirty`), its file as it
// was before, and says why. With Autosave on every way out of it (the Project list's LOAD, NEW and its KIT, the Set
// Overview's open, Play and empty pad, INSTALL, POWER OFF and MPC APP on the Exit sheet) goes on only once the project
// is on the card; refused, the question that a late save asks lets the musician leave without it, or stay. SAVE by
// hand and the background save the same, the background save trying again later; a project's first save refused
// leaves it never saved; an edit made while a save is on its way stays a change, and a project with none stays as it
// was saved. No question opens, and nothing is opened, while a save of the project is still on its way (SAVE with
// Autosave Off, a late plug-in's first save); LEARN's lesson waits for its save too. On real folders that refuse: a full
// tmpfs where there is a small one (a container's /dev/shm), and folders no one may write to.
unsigned failed_saves() {
    namespace fs = std::filesystem;
    using M = move_surface::Button;
    using B = SurfaceButton;
    using Ask = UiState::Ask;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: a refused save, %s\n", what.c_str()); ++failed; }
    };
    const char* env = std::getenv("MELODEE_PROJECTS");
    const std::string env_before = env ? env : "";
    auto bytes = [](const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
    };
    auto said = [](OverviewBench& b) { return b.with([](Context& c) { return std::string(c.ui.notice); }); };
    auto mpc_press = [](OverviewBench& b, B key) {
        for (bool down : {true, false}) {
            SurfaceEvent e;
            e.input.kind = SurfaceInput::Kind::Button;
            e.input.index = uint8_t(key);
            e.input.pressed = down;
            b.shell->surface(e, b.now += 20);
            b.tick();
        }
    };
    auto answer = [](OverviewBench& b, B key) { b.with([&](Context& c) { ask_button(c, key); }); b.settle_all(); };
    // The Project list open on the card's top, then its LOAD on Other (its sheet's first card), as the shell does it.
    auto list = [](OverviewBench& b) {
        b.with([](Context& c) { c.open(PageId::Project); c.ui.project_list = true; c.project_folder.clear(); c.store->list(""); });
        b.settle();
    };
    auto load = [](OverviewBench& b, const std::string& path) {
        b.with([&](Context& c) {
            ProjectStore::View v;
            c.store->view(v);
            sort_projects(v, c.ui.settings.project_sort);
            for (size_t n = 0; n < v.entries.size(); ++n)
                if (v.entries[n].path == path) c.ui.project_cursor = uint16_t(n + 1); // under SD card access
            c.ui.project_list = true;
            c.ui.sheet_open = true;
            c.ui.sheet_row = 0;
            project_page.push(c);
        });
    };
    auto new_tile = [](OverviewBench& b) { b.with([](Context& c) { c.open(PageId::Project); c.ui.project_list = false; project_page.soft(c, 2); }); };
    // A plug-in whose state is never read whole (LateState) on track 7, as choose_plugin() puts one there: its saves late.
    const fs::path late_file = fs::temp_directory_path() / ("melodee-failed-save-" + std::to_string(::getpid()) + ".late-state");
    std::ofstream(late_file) << "x";
    register_plugin_kind({"LATE", LateState::describe, LateState::open});
    auto late_plugin = [&](OverviewBench& b, PluginRack& rack) {
        unsigned entry = 0;
        b.with([&](Context& c) {
            c.plugins = &rack;
            c.select_track(6);
            entry = unsigned(free_plugin_entry(c.project));
            std::snprintf(c.project.plugins[entry].path, plugin_path_length, "%s", late_file.c_str());
            c.track().plugin = uint8_t(entry);
            c.send({Command::Type::TrackPlugin, 6, 0, 0, int16_t(entry)});
            c.load_sound(6, EngineKind::Plugin, 0);
            c.sync_plugins();
            c.select_track(0);
            c.dirty = true;
        });
        bool ready = false;
        for (int n = 0; n < 600 && !ready; ++n) {
            ready = b.with([&](Context& c) { c.plugins_tick(c.now); return c.plugins->status(entry) == PluginStatus::Ready; });
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return ready;
    };
    // LEARN's factory kit (shell/lesson.h), made where it is missing (a container) and taken away after, by its names.
    struct FactoryKit {
        std::vector<fs::path> made; // what this made, deepest last
        bool there = false;
        FactoryKit() {
            std::error_code error;
            const fs::path kit(factory_kit_path);
            if (fs::exists(kit, error)) { there = true; return; }
            for (fs::path at = kit.parent_path(); !at.empty() && at != at.root_path() && !fs::exists(at, error); at = at.parent_path()) made.insert(made.begin(), at);
            for (const auto& dir : made) { fs::create_directory(dir, error); ::chmod(dir.c_str(), 0755); } // readable as nobody too
            std::ofstream(kit) << "{}";
            ::chmod(kit.c_str(), 0644);
            if (fs::exists(kit, error)) { made.push_back(kit); there = true; }
        }
        ~FactoryKit() { std::error_code error; for (auto at = made.rbegin(); at != made.rend(); ++at) fs::remove(*at, error); }
    };

    auto walk = [&](RefusingCard& card) {
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc"); // no card of its own
        const std::string mine = (root / "Mine.mldp").string(), other = (root / "Other.mldp").string();
        const std::string words = card.full ? "Unsaved \xc2\xb7 card full" : "Could not save";
        const std::string how = card.full ? " (card full)" : " (read only)";
        const std::string failed_words = card.full ? "Failed \xc2\xb7 card full" : "Could not save"; // nothing unsaved
        // What a refused save leaves: Mine open with its changes, still changed, its file as it was, and why said.
        auto kept = [&](OverviewBench& b, const std::string& what, const std::vector<uint8_t>& file) {
            check(b.path() == mine && b.tempo_now() == 140, what + how + ": Mine still open, its changes in hand");
            check(b.dirty(), what + how + ": still changed, UNSAVED in the header");
            check(bytes(mine) == file, what + how + ": Mine's file as it was");
            const std::string notice = said(b);
            check(notice == words, what + how + ": says why (\"" + notice + "\")");
        };

        { // SAVE by hand (the Project page's B1), refused; SAVE again once there is room. A file in its samples folder
          // the project no longer names stays until the save is written: the file as it was may still name it.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            const fs::path old = root / "Mine Samples" / "Old.wav";
            std::ofstream(old) << "x";
            card.refuse();
            b.with([](Context& c) { c.open(PageId::Project); c.ui.project_list = false; project_page.soft(c, 0); });
            b.settle_all();
            kept(b, "SAVE", file);
            check(fs::exists(old), "SAVE refused" + how + ": the samples folder as it was");
            card.room();
            b.with([](Context& c) { project_page.soft(c, 0); });
            b.settle_all();
            check(!b.dirty() && b.tempo(mine) == 140 && said(b) == "Mine", "SAVE once there is room" + how + ": written, SAVED");
        }
        { // The background save, refused: tried again as after a save that found no card, and written once there is room.
            card.room();
            OverviewBench b(platform, root, true, false);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) { c.samples_to_load = sample_slots; }); // no library here: every slot counts as read
            b.edit(140);
            b.now += autosave_idle_ms + 100; // the controls left alone
            b.settle_all();
            kept(b, "the background save", file);
            card.room();
            b.now += 1000;
            b.settle_all();
            check(b.dirty() && bytes(mine) == file, "the background save refused" + how + ": not tried again at once");
            b.now += autosave_retry_ms;
            b.settle_all();
            check(!b.dirty() && b.tempo(mine) == 140, "the background save refused" + how + ", room again: tried again, written");
        }
        { // A project's first save refused: still a project never saved, leaving it asks so; written once there is room.
            card.room();
            OverviewBench b(platform, root, true, false);
            b.with([](Context& c) { c.new_project(); });
            b.settle_all();
            b.with([](Context& c) { c.samples_to_load = sample_slots; });
            const std::string name = b.name();
            list(b);
            card.refuse();
            b.edit(90);
            b.now += autosave_idle_ms + 100;
            b.tick(); // the background save asked for
            const std::string first = b.path();
            b.settle_all();
            check(!first.empty(), "a new project's first save: asked for" + how);
            check(b.path().empty() && b.name() == name, "a new project's first save refused" + how + ": still never saved, its name as it was");
            check(b.dirty() && !fs::exists(first), "a new project's first save refused" + how + ": still changed, no file");
            check(said(b) == words, "a new project's first save refused" + how + ": says why (\"" + said(b) + "\")");
            check(ProjectStore::read_settings_file(root).last != first, "a new project's first save refused" + how + ": not the one to open at the next start");
            load(b, other);
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 2 && b.path().empty(), "a new project's first save refused" + how + ": LOAD asks, never saved");
            answer(b, B::TopLeft);
            card.room();
            b.now += autosave_retry_ms;
            b.settle_all();
            check(b.path() == first && fs::exists(first) && !b.dirty(), "a new project's first save refused" + how + ", room again: written");
        }
        { // An edit made while a save is on its way stays a change, whichever way the save ends.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(150); // before the card has the save
            b.settle_all();
            check(b.dirty() && b.tempo_now() == 150 && bytes(mine) == file, "an edit while a refused save was on its way" + how + ": still changed, the file as it was");
            card.room();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(160);
            b.settle_all();
            check(b.tempo(mine) == 150 && b.dirty() && b.tempo_now() == 160, "an edit while a written save was on its way" + how + ": the file as saved, the edit still a change");
        }
        { // The Project list's LOAD, Autosave on: refused, asked; CANCEL stays, LOAD again asks again, its yes leaves.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            list(b);
            card.refuse();
            load(b, other);
            b.settle_all();
            kept(b, "the Project list's LOAD of Other", file);
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3, "the Project list's LOAD refused" + how + ": asked, Mine stays as last saved");
            answer(b, B::TopLeft);
            check(b.ui().ask == Ask::None && b.path() == mine && b.dirty() && bytes(mine) == file, "the Project list's LOAD refused" + how + ", CANCEL: as it was");
            load(b, other);
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.path() == mine && bytes(mine) == file, "the Project list's LOAD refused again" + how + ": asked again");
            answer(b, B::TopRight);
            b.settle_all();
            check(b.path() == other && b.tempo_now() == 100 && bytes(mine) == file, "the Project list's LOAD refused" + how + ", yes: Other open, Mine's file as it was");
        }
        { // A save already on its way when LOAD is pressed (nothing changed since): LOAD waits for it; NEW meanwhile is
          // not a second way out.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            list(b);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            load(b, other);
            b.with([](Context& c) { c.ui.project_list = false; project_page.soft(c, 2); ask_button(c, SurfaceButton::TopRight); });
            b.settle_all();
            kept(b, "a save on its way, then LOAD and NEW", file);
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3, "a save on its way, then LOAD and NEW, refused" + how + ": LOAD's question, NEW not taken");
            answer(b, B::TopLeft);
            card.room();
            list(b);
            b.with([](Context& c) { c.save_and_say(); });
            load(b, other);
            b.settle_all();
            check(b.path() == other && b.tempo(mine) == 140, "a save on its way, then LOAD, written" + how + ": Other open after it, Mine's file holds its changes");
        }
        { // NEW (B3) and NEW with KIT (B2), Autosave on: refused, asked again; CANCEL stays, the yes starts the new one.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            new_tile(b);
            check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 1, "NEW: asked, saved first");
            answer(b, B::TopRight);
            kept(b, "NEW", file);
            check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 3, "NEW refused" + how + ": asked, Mine stays as last saved");
            answer(b, B::TopLeft);
            check(b.ui().ask == Ask::None && b.path() == mine && b.dirty(), "NEW refused" + how + ", CANCEL: Mine open, unsaved");
            new_tile(b);
            answer(b, B::TopMiddle); // KIT
            kept(b, "NEW with KIT", file);
            check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 3, "NEW with KIT refused" + how + ": asked");
            answer(b, B::TopRight);
            check(b.path().empty() && b.ui().ask == Ask::None && bytes(mine) == file, "NEW refused" + how + ", yes: a new project, Mine's file as it was");
        }
        { // The Exit sheet's MPC APP, Autosave on: refused, Melodee stays; MPC APP again leaves without saving.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.shell->power_pressed();
            b.tick();
            check(b.ui().exit_open, "Power: the Exit sheet");
            mpc_press(b, B::TopRight);
            b.settle_all();
            check(!b.shell->leaving() && b.ui().exit_open && !b.ui().exit_off, "MPC APP refused" + how + ": Melodee stays, the sheet open");
            kept(b, "MPC APP", file);
            mpc_press(b, B::TopRight);
            b.settle_all();
            check(b.shell->leaving() && bytes(mine) == file, "MPC APP refused" + how + ", again: leaves without saving, Mine's file as it was");
        }
        { // POWER OFF the same.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.shell->power_pressed();
            b.tick();
            mpc_press(b, B::TopMiddle);
            b.settle_all();
            b.now += 1500;
            b.settle_all();
            check(!b.shell->powering_off() && b.ui().exit_open && !b.ui().exit_off, "POWER OFF refused" + how + ": stays on, the sheet open");
            kept(b, "POWER OFF", file);
            mpc_press(b, B::TopMiddle);
            b.settle_all();
            b.now += 1500;
            b.settle_all();
            check(b.shell->powering_off() && bytes(mine) == file, "POWER OFF refused" + how + ", again: off without saving, Mine's file as it was");
        }
        { // INSTALL, Autosave on: refused, asked again with the changes lost; INSTALL then installs as it is.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) {
                std::snprintf(c.ui.update.version, sizeof(c.ui.update.version), "%s", "9.9.9");
                ask(c, Ask::InstallUpdate, 0);
                ask_button(c, SurfaceButton::TopRight);
            });
            b.settle_all();
            kept(b, "INSTALL", file);
            check(b.ui().ask == Ask::InstallUpdate && b.ui().ask_target == 1 && b.ui().update.phase == 0, "INSTALL refused" + how + ": asked again, the project as last saved");
            answer(b, B::TopRight);
            check(b.ui().update.phase >= uint8_t(UpdatePhase::Checking) && bytes(mine) == file, "INSTALL refused" + how + ", again: installs, Mine's file as it was");
        }
        { // The Move's Set Overview, Autosave on: Back and Play on Other refused, asked, the Overview staying and nothing
          // playing; No stays, yes plays Other there.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.overview();
            b.tap_pad(b.pad_of(other));
            b.press(M::Back);
            b.settle_all();
            kept(b, "the Set Overview's Back on Other", file);
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3 && b.ui().page == PageId::Overview && !b.playing(), "the Set Overview's Back on Other refused" + how + ": asked, the Overview stays, nothing playing");
            b.no();
            check(b.ui().ask == Ask::None && b.ui().page == PageId::Overview && b.path() == mine && b.dirty(), "the Set Overview's Back on Other refused" + how + ", No: as it was");
            b.press(M::Play);
            b.settle_all();
            kept(b, "the Set Overview's Play on Other", file);
            check(b.ui().ask == Ask::LoadLoses && b.ui().page == PageId::Overview && !b.playing(), "the Set Overview's Play on Other refused" + how + ": asked, nothing playing");
            b.yes();
            b.settle_all();
            check(b.path() == other && b.ui().page == PageId::Overview && b.playing() && bytes(mine) == file, "the Set Overview's Play refused" + how + ", yes: Other plays there, Mine's file as it was");
        }
        { // Task 8E round 4: Play's save refused asks for no load, so nothing is waited for: nothing plays, the Overview
          // closed (its question closed as No) and opened again. Asked again, its yes asks for Other's load from then,
          // waited for as any: in with the Overview closed, the Overview opened again while its samples load (the audio
          // thread parked, no block rendered) plays nothing.
            card.room();
            OverviewBench b(platform, root, true, true);
            b.host->set_parking(true);
            const auto file = bytes(mine);
            card.refuse();
            b.overview();
            b.tap_pad(b.pad_of(other));
            b.press(M::Play);
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.waits_for() == 0 && !b.playing(), "the Set Overview's Play refused" + how + ": asked, no load waited for");
            b.overview(); // closed: its question closed as No
            b.overview(); // opened again
            check(b.ui().ask == Ask::None && b.ui().page == PageId::Overview && b.waits_for() == 0 && !b.playing(),
                  "the Set Overview's Play refused" + how + ", the Overview closed and opened again: nothing waited for, nothing playing");
            check(b.path() == mine && b.dirty() && b.tempo_now() == 140 && bytes(mine) == file,
                  "the Set Overview's Play refused" + how + ", the Overview closed and opened again: Mine open, its changes in hand, its file as it was");
            b.tap_pad(b.pad_of(other));
            b.press(M::Play);
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.waits_for() == 0, "the Set Overview's Play refused again" + how + ": asked again");
            b.wheel(1); b.press(M::WheelPush); // LOAD: Other asked for, not in yet
            check(b.waits_for() != 0 && b.path() == mine, "the Set Overview's Play refused" + how + ", yes: Other asked for");
            b.overview_keys(); // Shift + Step 1: closed before it is in
            b.settle();
            check(b.path() == other && b.ui().loading && b.ui().page != PageId::Overview && b.waits_for() == 0,
                  "the Set Overview's Play refused" + how + ", yes, closed before Other is in: in, its samples loading, the wait ended");
            b.overview_keys(); // opened again while the Loading sheet shows
            check(b.ui().loading && b.ui().page == PageId::Overview, "the Set Overview's Play refused" + how + ", yes: the Overview again while Other's samples load");
            b.settle_all();
            b.settle_all();
            check(!b.ui().loading && b.path() == other && !b.playing() && bytes(mine) == file,
                  "the Set Overview's Play refused" + how + ", yes: Other's samples in, nothing plays, Mine's file as it was");
        }
        { // Its empty pad: refused, asked; yes makes the new project for that pad.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.overview();
            b.tap_pad(30);
            b.press(M::Back);
            b.settle_all();
            kept(b, "the Set Overview's empty pad", file);
            check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 3 && b.ui().page == PageId::Overview && b.ui().overview_new < 0, "the Set Overview's empty pad refused" + how + ": asked, the pad not taken");
            b.yes();
            check(b.path().empty() && b.ui().page == PageId::Stage && b.ui().overview_new == 30 && bytes(mine) == file, "the Set Overview's empty pad refused" + how + ", yes: a new project for pad 31, Mine's file as it was");
        }
        // Fix round 1. A refusal puts back what was so before the save: with nothing changed, nothing is marked changed
        // (no UNSAVED, no DISCARDS); a project never saved stays never saved.
        { // SAVE, then MPC APP on the Exit sheet, of a project with no changes.
            card.room();
            OverviewBench b(platform, root, true, false);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.settle_all();
            check(b.path() == mine && !b.dirty() && bytes(mine) == file, "SAVE refused with nothing changed" + how + ": not marked changed");
            check(said(b) == failed_words, "SAVE refused with nothing changed" + how + ": says it failed and why, not unsaved (\"" + said(b) + "\")");
            b.shell->power_pressed();
            b.tick();
            mpc_press(b, B::TopRight);
            b.settle_all();
            check(!b.shell->leaving() && b.ui().exit_open && b.ui().exit_unsaved && !b.dirty(), "MPC APP refused with nothing changed" + how + ": stays, not marked changed (no DISCARDS)");
            mpc_press(b, B::TopLeft); // stays: the sheet closed
            b.with([](Context& c) { c.new_project(); });
            b.settle_all();
            b.with([](Context& c) { c.save_and_say(); });
            b.settle_all();
            check(b.path().empty() && !b.dirty() && said(b) == failed_words, "SAVE refused on a new project with nothing in it" + how + ": still never saved, not marked changed");
        }
        // Fix round 1. No question's yes, and no load, runs ahead of a save on its way: the question opens once that
        // save has ended, and says what is so then. Autosave Off, SAVE on its way, a change after it.
        { // The Project list's LOAD; a yes pressed before the save ended does nothing.
            card.room();
            OverviewBench b(platform, root, false, true);
            const auto file = bytes(mine);
            list(b);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(150);
            load(b, other);
            check(b.ui().ask == Ask::None, "Autosave Off, LOAD while SAVE is on its way" + how + ": not asked yet");
            b.with([](Context& c) { ask_button(c, SurfaceButton::TopRight); });
            b.settle_all();
            check(b.path() == mine && b.tempo_now() == 150 && b.dirty() && bytes(mine) == file, "Autosave Off, LOAD while a refused SAVE was on its way" + how + ": Mine open with every change, its file as it was");
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3, "Autosave Off, LOAD while a refused SAVE was on its way" + how + ": asked once it ended");
            answer(b, B::TopLeft);
            card.room();
            list(b);
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(160);
            load(b, other);
            check(b.ui().ask == Ask::None, "Autosave Off, LOAD while a SAVE is on its way, room" + how + ": not asked yet");
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3 && b.tempo(mine) == 150 && b.path() == mine, "Autosave Off, LOAD after a written SAVE and a change" + how + ": asked, the file as SAVE wrote it");
            answer(b, B::TopRight);
            check(b.path() == other && b.tempo(mine) == 150, "Autosave Off, LOAD after a written SAVE, yes" + how + ": Other open, Mine's file as SAVE wrote it");
        }
        { // NEW.
            card.room();
            OverviewBench b(platform, root, false, true);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(150);
            new_tile(b);
            check(b.ui().ask == Ask::None, "Autosave Off, NEW while SAVE is on its way" + how + ": not asked yet");
            b.with([](Context& c) { ask_button(c, SurfaceButton::TopRight); });
            b.settle_all();
            check(b.path() == mine && b.tempo_now() == 150 && b.dirty() && bytes(mine) == file, "Autosave Off, NEW while a refused SAVE was on its way" + how + ": Mine open with every change");
            check(b.ui().ask == Ask::NewProject && b.ui().ask_target == 3, "Autosave Off, NEW while a refused SAVE was on its way" + how + ": asked once it ended");
        }
        { // The Set Overview's Back on Other.
            card.room();
            OverviewBench b(platform, root, false, true);
            const auto file = bytes(mine);
            b.overview();
            b.tap_pad(b.pad_of(other));
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(150);
            b.press(M::Back);
            check(b.ui().ask == Ask::None && b.ui().page == PageId::Overview, "Autosave Off, the Set Overview's Back while SAVE is on its way" + how + ": not asked yet, the Overview");
            b.settle_all();
            check(b.path() == mine && b.tempo_now() == 150 && b.dirty() && bytes(mine) == file && !b.playing(), "Autosave Off, the Set Overview's Back while a refused SAVE was on its way" + how + ": Mine open with every change");
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 3 && b.ui().page == PageId::Overview, "Autosave Off, the Set Overview's Back while a refused SAVE was on its way" + how + ": asked once it ended");
            b.no();
        }
        // REVERT (TO SAVED) on the open project's row, `path` its file as listed.
        auto revert = [](OverviewBench& b, const std::string& path) {
            b.with([&](Context& c) {
                ProjectStore::View v;
                c.store->view(v);
                sort_projects(v, c.ui.settings.project_sort);
                for (size_t n = 0; n < v.entries.size(); ++n)
                    if (v.entries[n].path == path) c.ui.project_cursor = uint16_t(n + 1);
                c.ui.project_list = true;
                c.ui.sheet_open = true;
                c.ui.sheet_row = 1; // the open one's sheet: SAVE, REVERT, ...
                project_page.push(c);
            });
        };
        { // Tail. REVERT (TO SAVED) on the open project while SAVE is on its way, a change after it: asked once that SAVE
          // has ended; refused, Mine keeps every change (its yes would open the file as it was before that SAVE).
            card.room();
            OverviewBench b(platform, root, false, true);
            const auto file = bytes(mine);
            list(b);
            card.refuse();
            b.with([](Context& c) { c.save_and_say(); });
            b.edit(150);
            revert(b, mine);
            check(b.ui().ask == Ask::None, "REVERT while SAVE is on its way" + how + ": not asked yet");
            b.with([](Context& c) { ask_button(c, SurfaceButton::TopRight); });
            b.settle_all();
            check(b.path() == mine && b.tempo_now() == 150 && b.dirty() && bytes(mine) == file, "REVERT while a refused SAVE was on its way" + how + ": Mine open with every change, its file as it was");
            check(b.ui().ask == Ask::RevertProject, "REVERT while a refused SAVE was on its way" + how + ": asked once it ended");
            answer(b, B::TopLeft);
        }
        // Tail, round 2. Autosave on: SAVE on its way for longer than the background save waits, a knob turned after it,
        // REVERT. While REVERT waits nothing saves the project again; its yes brings back what that SAVE wrote (or,
        // refused, the file as it was), with no trace of the knob in the file or the project.
        for (const bool refused : {false, true}) {
            const std::string what = std::string("Autosave on, REVERT while a slow SAVE is on its way") + (refused ? ", refused" : "") + how;
            card.room();
            OverviewBench b(platform, root, true, true); // Mine's file at 120, the project at 140
            b.with([](Context& c) { c.samples_to_load = sample_slots; }); // no library here: every slot counts as read
            list(b);
            if (refused) card.refuse();
            b.with([](Context& c) { c.save_and_say(); }); // 140
            b.edit(150);                                    // the knob
            revert(b, mine);
            check(b.ui().ask == Ask::None, what + ": not asked yet");
            for (int n = 0; n < 4; ++n) { b.now += autosave_idle_ms + 100; b.tick(); } // the card not served: SAVE still on its way
            check(b.with([](Context& c) { return c.saves_out.size(); }) == 1, what + ": no other save started meanwhile");
            b.settle_all();
            check(b.ui().ask == Ask::RevertProject, what + ": asked once it ended");
            answer(b, B::TopRight);
            b.settle_all();
            const int want = refused ? 120 : 140;
            check(b.tempo(mine) == want && b.tempo_now() == want && !b.dirty(), what + ", yes: the file and the project as that SAVE left them (" +
                  std::to_string(b.tempo(mine)) + ", " + std::to_string(b.tempo_now()) + ")");
        }
        // Tail, round 2. REVERT goes back to the project's own file as it is when asked: SAVE AS over another project's
        // file, refused, leaves Mine open (REVERT brings back Mine's file, not Other's); a project never saved has none
        // (nothing asked, the refusal's words stay).
        for (const bool saved : {true, false}) {
            const std::string what = std::string("REVERT behind a refused SAVE AS over Other") + (saved ? "" : ", a project never saved") + how;
            card.room();
            OverviewBench b(platform, root, true, true);
            if (!saved) { b.with([](Context& c) { c.new_project(); }); b.settle_all(); b.edit(140); }
            const auto other_file = bytes(other);
            list(b);
            card.refuse();
            b.with([&](Context& c) { c.save_project_to(other, true); }); // as REPLACE on SAVE AS's name taken
            b.edit(150);
            revert(b, other); // the open one's row now
            b.settle_all();
            if (saved) {
                check(b.path() == mine && b.ui().ask == Ask::RevertProject, what + ": Mine open, asked");
                answer(b, B::TopRight);
                b.settle_all();
                check(b.path() == mine && b.tempo_now() == 120 && !b.dirty() && bytes(other) == other_file, what + ", yes: Mine's file, Other's untouched");
            } else {
                check(b.ui().ask == Ask::None && b.path().empty() && b.tempo_now() == 150 && b.dirty() && said(b) == words,
                      what + ": nothing to go back to, not asked, every change kept");
                check(bytes(other) == other_file, what + ": Other's file untouched");
            }
        }
        { // Fix round 1. A plug-in late at a new project's first save, the card refusing: LOAD waits for that save, then
          // asks as for a project never saved, not "stays as last saved".
            card.room();
            OverviewBench b(platform, root, true, false);
            b.with([](Context& c) { c.new_project(); });
            b.settle_all();
            auto rack = std::make_unique<PluginRack>(*b.host, "failed-save-late-");
            check(late_plugin(b, *rack), "a late plug-in" + how + ": the stand-in open");
            list(b);
            card.refuse();
            b.with([](Context& c) { c.save_project(); }); // its first save, the plug-in late
            load(b, other);
            check(b.ui().ask == Ask::None, "a late plug-in, LOAD while the first save is on its way" + how + ": not asked yet");
            b.settle_all();
            check(b.ui().ask == Ask::LoadLoses && b.ui().ask_target == 2 && b.path().empty() && b.dirty(), "a late plug-in, LOAD, the first save refused" + how + ": asked as never saved");
            answer(b, B::TopLeft);
            b.with([](Context& c) { c.plugins = nullptr; });
            rack.reset();
        }
        // Fix round 1. LEARN's START: the project saved first (whatever Autosave says), the lesson once it is written.
        card.room();
        FactoryKit kit;
        if (!kit.there) { std::printf("MOVE_JOBS note: a refused save, no factory kit here: LEARN not walked\n"); return; }
        { // Refused: no lesson; the project and its changes stay.
            card.room();
            OverviewBench b(platform, root, true, true);
            const auto file = bytes(mine);
            card.refuse();
            b.with([](Context& c) { lesson_start(c, 0); });
            check(!b.ui().lesson, "LEARN while its save is on its way" + how + ": not started yet");
            b.settle_all();
            kept(b, "LEARN", file);
            check(!b.ui().lesson, "LEARN refused" + how + ": no lesson");
        }
        { // Written: the lesson; its end opens that file. Autosave Off saves here all the same.
            card.room();
            OverviewBench b(platform, root, false, true);
            b.with([](Context& c) { lesson_start(c, 0); });
            check(!b.ui().lesson, "LEARN while its save is on its way, room" + how + ": not started yet");
            b.settle_all();
            check(b.ui().lesson && b.with([](Context& c) { return c.lesson_return; }) == mine && b.tempo(mine) == 140, "LEARN, its save written" + how + ": the lesson, Mine's file with its changes");
        }
        { // A change made while it was saved: saved once more, then the lesson.
            card.room();
            OverviewBench b(platform, root, true, true);
            b.with([](Context& c) { lesson_start(c, 0); });
            b.edit(150);
            b.settle_all();
            check(b.ui().lesson && b.tempo(mine) == 150, "LEARN, a change while its save was on its way" + how + ": saved again, then the lesson");
        }
    };

    RefusingCard full(true);
    walk(full);
    if (!full.full) std::printf("MOVE_JOBS note: a refused save, no small tmpfs here: walked on read-only folders only\n");
    else { // read-only folders too: SAVE by hand
        RefusingCard locked(false);
        const fs::path root = locked.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(locked.top / "sys", locked.top / "proc");
        const std::string mine = (root / "Mine.mldp").string();
        OverviewBench b(platform, root, true, true);
        const auto file = bytes(mine);
        locked.refuse();
        b.with([](Context& c) { c.save_and_say(); });
        b.settle_all();
        check(b.path() == mine && b.dirty() && b.tempo_now() == 140 && bytes(mine) == file, "SAVE into a read-only folder: Mine open, still changed, its file as it was");
        check(said(b) == "Could not save", "SAVE into a read-only folder: says so (\"" + said(b) + "\")");
    }
    { // Fix round 1. The MPC's own projects (app_profile stock_projects): INSTALL with changes writes the stock app's
      // temp project first; its folder refusing, asked again; INSTALL there installs, the project as last saved, without
      // trying that save again.
        const fs::path temp("/data/TempProjects");
        std::error_code error;
        if (fs::exists(temp, error) || ::geteuid() != 0) std::printf("MOVE_JOBS note: a refused save, the stock temp project not walked (not in a container)\n");
        else {
            const bool data_made = !fs::exists("/data", error);
            RefusingCard card(false);
            const fs::path root = card.top / "Projects";
            ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
            const Platform platform(card.top / "sys", card.top / "proc");
            OverviewBench b(platform, root, true, false);
            { // a real WAV under Mine's kick, so that the MPC project's folder gets a copy
                std::ofstream f(root / "Mine Samples" / "Kick.wav", std::ios::binary | std::ios::trunc);
                auto le = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i) f.put(char((v >> (8 * i)) & 0xff)); };
                const uint32_t frames = 64;
                f.write("RIFF", 4); le(36 + frames * 4, 4); f.write("WAVEfmt ", 8); le(16, 4); le(1, 2); le(2, 2);
                le(44100, 4); le(44100 * 4, 4); le(4, 2); le(16, 2); f.write("data", 4); le(frames * 4, 4);
                for (uint32_t n = 0; n < frames * 2; ++n) le(0, 2);
            }
            const auto other_bytes = bytes((root / "Other.mldp").string());
            auto project = std::make_unique<Project>();
            auto patterns = std::make_unique<PatternBank>();
            Mpc3Export report;
            const bool made = load_project(other_bytes, *project, *patterns).empty() && export_mpc3_project(*project, *patterns, root.string(), "Stock", report).empty();
            const std::string stock = (root / "Stock.xpj").string();
            const auto profile = app_profile();
            app_profile().stock_projects = true;
            b.with([&](Context& c) { c.store->load(stock); });
            b.settle_all();
            check(made && b.path() == stock, "the stock profile: an MPC project open as itself");
            const auto stock_file = bytes(stock);
            b.edit(140);
            fs::create_directories(temp / "Temp-Project_[ProjectData]", error);
            if (data_made) ::chmod("/data", 0755);
            for (const fs::path& dir : {temp, temp / "Temp-Project_[ProjectData]"}) ::chmod(dir.c_str(), 0555);
            ::setfsuid(65534); // the bench's service work, as nobody: the temp project's folder refuses it
            b.with([](Context& c) {
                std::snprintf(c.ui.update.version, sizeof(c.ui.update.version), "%s", "9.9.9");
                ask(c, UiState::Ask::InstallUpdate, 0);
                ask_button(c, SurfaceButton::TopRight);
            });
            b.settle_all();
            check(b.ui().ask == Ask::InstallUpdate && b.ui().ask_target == 1 && b.ui().update.phase == 0 && b.dirty(), "the stock profile, INSTALL, the temp project refused: asked again, still changed");
            answer(b, B::TopRight);
            check(b.ui().update.phase >= uint8_t(UpdatePhase::Checking) && b.ui().ask == Ask::None, "the stock profile, INSTALL refused, again: installs, not saved again");
            ::setfsuid(0); // and read back as root: the project's own file (0600 here) as last saved
            check(b.path() == stock && bytes(stock) == stock_file, "the stock profile, INSTALL refused, again: the project as last saved");
            for (const fs::path& dir : {temp, temp / "Temp-Project_[ProjectData]"}) ::chmod(dir.c_str(), 0755);
            app_profile() = profile;
            fs::remove_all(temp, error);
            if (data_made) fs::remove(fs::path("/data"), error);
        }
    }
    { // Tail. The Exit sheet over an empty track (a new project's track types, the plug-in picker for one): its keys
      // answer it, POWER OFF and MPC APP as anywhere else.
        RefusingCard card(false);
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc");
        for (const bool picker : {false, true}) {
            const std::string where = picker ? "the plug-in picker for an empty track" : "an empty track's Stage";
            OverviewBench b(platform, root, true, false);
            b.with([&](Context& c) {
                c.start_new_project(false, false); // no tracks: the track types on track 1
                if (picker) { c.ui.plugin_target = UiState::PluginTarget::Instrument; c.open(PageId::Plugins); }
            });
            b.settle_all();
            check(b.with([](Context& c) { return new_track_locked(c); }), where + ": the empty track in hand");
            b.shell->power_pressed();
            b.tick();
            mpc_press(b, picker ? B::TopMiddle : B::TopRight);
            if (picker) check(b.ui().exit_off, "the Exit sheet over " + where + ": POWER OFF taken");
            b.settle_all();
            if (!picker) check(b.shell->leaving(), "the Exit sheet over " + where + ": MPC APP leaves");
        }
    }
    { // Tail. The Set Overview's Play: its project in under the Overview, its samples loading. Play on its pad there
      // starts it and Play again stops it: the musician's, so the wait for it ends and nothing starts it once they are in.
        RefusingCard card(false);
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc");
        const std::string other = (root / "Other.mldp").string();
        OverviewBench b(platform, root, false, false);
        b.host->set_parking(true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        b.settle(); // in, under the Overview
        b.with([](Context& c) { c.slots_waiting.push_back(0); }); // a sample still to come (no library here to read it)
        for (int n = 0; n < 3; ++n) { b.playing(); b.settle(); } // built, the audio thread running again
        check(b.path() == other && b.ui().loading && b.waits_for() != 0, "the Overview's Play: in, its samples loading, waited for");
        b.press(M::Play); // the open one now: started by hand
        check(!b.with([](Context& c) { return c.overview_play; }), "Play on it while its samples load: the wait to play it ended");
        check(b.playing() && b.ui().loading, "Play on it while its samples load: playing");
        b.press(M::Play);
        check(!b.playing(), "Play again while its samples load: stopped");
        b.with([](Context& c) { c.slots_waiting.clear(); }); // its samples in
        b.settle_all();
        b.settle_all();
        check(!b.ui().loading && !b.playing(), "its samples in after Play and Play again: not started again");
    }
    { // Tail, round 2. Play by hand on the open project while another project's Play load is on its way: the wish to play
      // that one ends, the load stays known: it comes in under the Overview, and Play on its pad meanwhile asks for no
      // second load (it wants it played again).
        RefusingCard card(false);
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc");
        const std::string mine = (root / "Mine.mldp").string(), other = (root / "Other.mldp").string();
        OverviewBench b(platform, root, false, false);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        const uint32_t load = b.waits_for();
        check(load != 0 && b.path() == mine, "the Overview's Play on Other: its load on its way");
        b.tap_pad(b.pad_of(mine));
        b.press(M::Play); // the open one, by hand
        check(b.waits_for() == load && !b.with([](Context& c) { return c.overview_play; }), "Play on Mine meanwhile: Other's load still known, not to be played");
        b.tap_pad(b.pad_of(other));
        b.press(M::Play);
        check(b.waits_for() == load && b.with([](Context& c) { return c.overview_play; }), "Play on Other again while on its way: no second load, to be played");
        b.settle_all();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview && b.waits_for() == 0, "Other in: under the Overview");
    }
    { // Tail. A pad picked while the save before the Overview's Play is on its way: Play's project opens (it was asked
      // for), the pick stays where the musician put it, and so it does not play.
        RefusingCard card(false);
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc");
        const std::string other = (root / "Other.mldp").string();
        OverviewBench b(platform, root, true, true);
        b.overview();
        b.tap_pad(b.pad_of(other));
        b.press(M::Play); // Mine saved first
        b.tap_pad(30);    // meanwhile, an empty pad
        b.settle_all();
        b.settle_all();
        check(b.path() == other && b.ui().page == PageId::Overview, "a pad picked while Play's save was on its way: Other open, the Overview stays");
        check(b.ui().overview_pick == 30 && !b.playing(), "a pad picked while Play's save was on its way: the pick kept, not playing");
    }
    { // SD card access while a save is on its way: not lent until it has ended ("Still writing", as for a take).
        RefusingCard card(false);
        const fs::path root = card.top / "Projects";
        ::setenv("MELODEE_PROJECTS", root.c_str(), 1);
        const Platform platform(card.top / "sys", card.top / "proc");
        OverviewBench b(platform, root, true, true);
        b.with([](Context& c) { c.save_and_say(); c.card_access(); });
        check(b.ui().page != PageId::CardAccess && said(b) == "Still writing", "SD card access while a save is on its way: not lent, says so");
        b.settle_all();
    }
    if (env_before.empty()) ::unsetenv("MELODEE_PROJECTS"); else ::setenv("MELODEE_PROJECTS", env_before.c_str(), 1);
    std::error_code error;
    fs::remove(late_file, error);
    return failed;
}

// The Move's new-track sheet (an empty track's Stage, shell/new_track.h) on its wheel: however the empty track was
// reached (a track button held + an empty step, a track button on an empty track, a new project), the wheel turns
// its cards and the Move's screen with them, the push picks (a type's sources, then the source), Back goes back a
// step (the types again, then the track and page it was picked from); with Shift held or locked too. A used track's
// wheel still walks its items.
unsigned new_track_wheel() {
    auto owned_host = std::make_unique<EngineHost>();
    auto owned_shell = std::make_unique<Shell>(*owned_host);
    auto& shell = *owned_shell;
    starter_project(shell.project(), shell.patterns()); // tracks 1-6 used (6 a kit), the rest empty
    shell.load_engine();
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    shell.console(now, [](Context& c) { c.ui.settings.full_features = true; });
    using M = move_surface::Button;
    unsigned failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) { std::printf("MOVE_JOBS failed: the new-track sheet, %s\n", what.c_str()); ++failed; }
    };
    auto send = [&](MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); };
    auto key = [&](M b, bool down) { send(move_key(b, down)); };
    auto press = [&](M b) { key(b, true); key(b, false); };
    auto step = [&](unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto pad = [&](unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto wheel = [&](int delta) { MoveInput in; in.kind = MoveInput::Kind::Wheel; in.delta = delta; send(in); };
    auto ui = [&] { return shell.console(now, [](Context& c) { return c.ui; }); };
    auto used = [&](unsigned t) { return shell.console(now, [&](Context& c) { return c.project.tracks[t % track_count].used(); }); };
    auto drawn = [&] { // the Move's screen as drawn now
        auto s = std::make_unique<Snapshot>();
        shell.snapshot(*s, now);
        melodee::move_screens::Screen screen;
        melodee::move_screens::draw(screen, *s);
        std::string bits;
        for (int y = 0; y < melodee::move_screens::height; ++y)
            for (int x = 0; x < melodee::move_screens::width; ++x) bits += screen.get(x, y) ? '1' : '0';
        return bits;
    };
    auto on_sheet = [&](unsigned t, const std::string& how) {
        const auto u = ui();
        check(u.page == PageId::Stage && u.track == t && !used(t) && !u.new_sources, how + ": the new-track sheet, its types");
    };
    // The cards turned and pushed, `shifted`: Shift held through it (`locked`: Shift locked first, unlocked after).
    auto walk = [&](unsigned t, const std::string& how, bool shifted, bool locked) {
        if (locked) {
            now += 400; press(M::Shift); press(M::Shift);
            MoveLights a, b;
            layer.lights(a, 0); layer.lights(b, 300);
            check(a.button_at(M::Shift) != b.button_at(M::Shift), how + ": the lock on (Shift's light blinks)");
        }
        if (shifted) key(M::Shift, true);
        const auto from = ui().new_pick;
        const std::string before = drawn();
        wheel(1);
        check(ui().new_pick == from + 1, how + ": the wheel turns the types");
        check(layer.last_job() == ((shifted || locked) ? "Page" : "Focus"), how + ": the wheel's job with Shift " + ((shifted || locked) ? "on" : "off"));
        check(drawn() != before, how + ": the Move's screen turns with them");
        wheel(-1);
        check(ui().new_pick == from && drawn() == before, how + ": and back");
        while (ui().new_pick > uint8_t(NewType::Drum)) wheel(-1);
        press(M::WheelPush);
        auto u = ui();
        check(u.page == PageId::Stage && u.new_sources && u.new_type == uint8_t(NewType::Drum) && !used(t), how + ": the push opens the kit's sources");
        wheel(1);
        check(ui().new_pick == 1, how + ": the wheel turns the sources");
        if (shifted) key(M::Shift, false);
        if (locked) press(M::Shift); // unlocked
        now += 600;
        press(M::Back);
        u = ui();
        check(u.page == PageId::Stage && !u.new_sources && u.new_pick == uint8_t(NewType::Drum) && u.track == t && !used(t), how + ": Back, the types again");
    };

    // A track button held + an empty step (track 12).
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(0); });
    key(M::Row1, true); step(11, true); step(11, false); key(M::Row1, false);
    on_sheet(11, "a track button held + step 12");
    walk(11, "a track button held + step 12", false, false);
    now += 600;
    press(M::Back);
    {
        const auto u = ui();
        check(u.page == PageId::Stage && u.track != 11 && used(u.track), "Back on the types: back to a used track, the sheet left");
    }
    // A track button on an empty track (the third bank's first, track 9).
    shell.console(now, [](Context& c) { c.ui.track_bank = 2; });
    press(M::Row1);
    on_sheet(8, "a track button on track 9");
    walk(8, "Shift held", true, false);
    walk(8, "Shift locked", false, true);
    // A used track: the wheel still walks its items.
    shell.console(now, [](Context& c) { c.ui.track_bank = 1; });
    press(M::Row2); // track 6, the kit
    {
        const auto was = ui().device_focus;
        wheel(1);
        check(used(5) && ui().track == 5 && layer.last_job() == "Focus" && ui().device_focus != was, "a used track: the wheel walks its items");
        wheel(-1);
    }
    // A new project (the Set Overview's empty pad): every track empty, its first on the sheet.
    now += 400; key(M::Shift, true); step(0, true); step(0, false); key(M::Shift, false);
    pad(3, true); pad(3, false);
    press(M::Back);
    if (ui().ask == UiState::Ask::NewProject) { wheel(1); press(M::WheelPush); } // the walk's changes, never saved: yes
    { // in: the audio thread takes it, the Loading sheet goes
        std::array<int32_t, 2 * EngineHost::block> out {};
        SurfaceLights lights;
        for (int n = 0; n < 20 && ui().loading; ++n) { owned_host->render(out.data(), EngineHost::block, 1.0f); shell.lights(lights, now += 20); }
        check(!ui().loading, "a new project: in");
    }
    on_sheet(0, "a new project");
    walk(0, "a new project", false, false);
    { // Back on the types with every track empty: nothing to go back to, so Back as from any page (here Play itself)
        now += 600;
        press(M::Back);
        const auto u = ui();
        bool none = true;
        for (unsigned t = 0; t < track_count; ++t) none = none && !used(t);
        check(layer.last_job() == "Back" && u.page == PageId::Stage && u.track == 0 && !u.new_sources && none,
              "a new project, Back on the types: still the sheet, no track made");
    }
    check(layer.jobs_missing() == 0, "every job reached is done");
    return failed;
}

// --melodee-move-jobs: the Move layer (melodee/move/) on a real shell: Ableton Move's controls, as the Move sends
// them, do what docs/MOVE_CONTROLS.md says, and nothing reached here is a job the layer does not do yet.
int move_jobs() {
    auto owned_host = std::make_unique<EngineHost>(); // the host and the shell are large: on the heap, not the stack
    auto& host = *owned_host;
    auto owned_shell = std::make_unique<Shell>(host);
    auto& shell = *owned_shell;
    board_project(shell);
    load_sound(shell.project().tracks[10], EngineKind::Sampler, 0); // a kit on track 11
    move::MoveLayer layer(shell);
    uint32_t now = 1000;
    using M = move_surface::Button;
    unsigned failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) { std::printf("MOVE_JOBS failed: %s\n", what); ++failed; }
    };
    auto send = [&](MoveInput in) { in.timestamp_ns = uint64_t(now) * 1000000; layer.input(in, now); now += 20; layer.tick(now); };
    auto key = [&](M b, bool down) { send(move_key(b, down)); };
    auto press = [&](M b) { key(b, true); key(b, false); };
    auto pad = [&](unsigned physical, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Pad; in.index = uint8_t(physical); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto step = [&](unsigned n, bool down) {
        MoveInput in; in.kind = MoveInput::Kind::Step; in.index = uint8_t(n); in.down = down; in.value = down ? 100 : 0;
        send(in);
    };
    auto tap_step = [&](unsigned n) { step(n, true); step(n, false); };
    auto ui = [&] { UiState out; shell.console(now, [&](Context& c) { out = c.ui; }); return out; };
    auto project = [&] { Project out; shell.console(now, [&](Context& c) { out = c.project; }); return out; };
    auto events = [&](unsigned t) {
        std::vector<Event> out;
        shell.console(now, [&](Context& c) { out = c.patterns.at[t][c.project.tracks[t].pattern % pattern_count].events; });
        return out;
    };

    // Shift + Step 5: Tempo; Back leaves it.
    key(M::Shift, true); tap_step(4); key(M::Shift, false);
    check(ui().page == PageId::Tempo, "Shift + Step 5 opens Tempo");
    press(M::Back);
    check(ui().page != PageId::Tempo, "Back leaves Tempo");
    // Note/Session: the patterns, and back.
    press(M::Menu);
    check(ui().page == PageId::Patterns, "Note/Session opens the patterns");
    // Session's grid: the top-left pad is track 1's first pattern; Plus the next four tracks.
    check(project().tracks[0].pattern == 1, "track 1 starts on its second pattern");
    pad(24, true); pad(24, false);
    check(project().tracks[0].pattern == 0, "Session's top-left pad launches track 1's first pattern");
    press(M::Up);
    check(ui().track_bank == 1, "Plus on Session: the next four tracks");
    press(M::Down);
    press(M::Menu);
    check(ui().page == PageId::Stage, "Note/Session again: Play");
    // Row 2: track 2 of the bank; Mute + Row 3 mutes track 3.
    press(M::Row2);
    check(ui().track == 1, "Row 2 selects track 2");
    key(M::Mute, true); press(M::Row3); key(M::Mute, false);
    check(project().tracks[2].mix.mute, "Mute + Row 3 mutes track 3");
    // The kit on track 11 (Row 3 of the third bank): a step puts its last pad's note, its tap clears it.
    shell.console(now, [&](Context& c) { c.select_track(10); c.track().last_pad = 0; });
    const auto before = events(10).size();
    step(0, true); now += 500; step(0, false); // held: kept
    check(events(10).size() == before + 1, "a step pressed puts the last pad's note");
    tap_step(0);
    check(events(10).size() == before, "a step tapped clears it");
    // The right 16: the kit's next bank (Move pad 5, the bottom row's fifth: kit pad 17).
    pad(4, true); pad(4, false);
    check(project().tracks[10].last_pad == 16, "a right-hand pad plays the kit's next bank");
    // Shift + Step 8: 16 Pitches; the right 16 then play the last pad at pitches (still the last pad), Plus their octave.
    key(M::Shift, true); tap_step(7); key(M::Shift, false);
    check(ui().pitches, "Shift + Step 8: 16 Pitches");
    shell.console(now, [&](Context& c) { c.track().last_pad = 3; });
    pad(4, true); pad(4, false);
    check(project().tracks[10].last_pad == 3, "a pitch pad keeps the last pad");
    press(M::Up);
    check(ui().pitches_octave == 1, "Plus: the pitches an octave up");
    key(M::Shift, true); tap_step(7); key(M::Shift, false);
    check(!ui().pitches, "Shift + Step 8 again: the kit's next bank");
    // Loop Mode: Loop, then a step picks the bar.
    press(M::Loop);
    check(ui().loop_mode, "Loop: Loop Mode");
    tap_step(2);
    check(ui().loop_bar == 2, "a step in Loop Mode picks the bar");
    press(M::Loop);
    check(!ui().loop_mode, "Loop again: out of Loop Mode");
    // Shift + Step 13: Song.
    key(M::Shift, true); tap_step(12); key(M::Shift, false);
    check(ui().page == PageId::Song, "Shift + Step 13 opens Song");
    press(M::Back);
    // The Looper (Shift + Step 12): the left 16 as the MPC's pads, as they light: a loop a column, L1 the left one,
    // record on the top row down to clear on the bottom one.
    {
        std::vector<int32_t> out(EngineHost::block * 2);
        auto settle = [&] { for (int n = 0; n < 16; ++n) { host.looper().service(); host.render(out.data(), EngineHost::block, 1.0f); } };
        auto empty = [&](unsigned l) { return host.looper().view(l).state == looper::State::Empty; };
        shell.console(now, [](Context& c) { set_looper(c, true); });
        settle();
        key(M::Shift, true); tap_step(11); key(M::Shift, false);
        check(ui().page == PageId::Looper, "Shift + Step 12 opens the Looper");
        for (unsigned l = 0; l < loop_tracks; ++l) {
            pad(24 + l, true); pad(24 + l, false); settle();
            check(ui().loop == l && !empty(l), "the Looper's top row records, a loop a column");
        }
        pad(0, true);
        check(ui().loop == 0 && ui().loop_clear == 0, "the bottom-left pad is loop 1's clear");
        now += 700;
        SurfaceLights lights;
        shell.lights(lights, now); // a frame: a held clear is timed there (looper_tick)
        pad(0, false); settle();
        check(empty(0) && !empty(1) && !empty(2) && !empty(3), "held, it clears loop 1 alone");
        key(M::Delete, true); pad(3, true); pad(3, false); key(M::Delete, false); settle();
        check(empty(3) && !empty(1) && !empty(2), "Delete held + a pad of the fourth column clears loop 4");
        press(M::Back);
        shell.console(now, [](Context& c) { set_looper(c, false); });
        settle();
    }
    auto turn = [&](MoveInput::Kind kind, unsigned index, int delta) {
        MoveInput in; in.kind = kind; in.index = uint8_t(index); in.delta = delta;
        send(in);
    };
    auto touch = [&](unsigned index, bool down) { MoveInput in; in.kind = MoveInput::Kind::Touch; in.index = uint8_t(index); in.down = down; send(in); };
    auto shifted = [&](auto&& what) { now += 400; key(M::Shift, true); what(); key(M::Shift, false); }; // apart: no double press (Shift lock)
    // Loop held + the wheel: the pattern's length, a turn one undo step (issue 172); a loop's bars in Loop Mode one too.
    {
        auto length = [&] { return shell.console(now, [](Context& c) { return c.pattern().length; }); };
        const uint32_t was = length();
        now += 3000;
        key(M::Loop, true); turn(MoveInput::Kind::Wheel, 0, 1); turn(MoveInput::Kind::Wheel, 0, 1); key(M::Loop, false);
        check(length() == was + 2 * project().bar_ticks(), "Loop held + the wheel: two bars longer");
        press(M::Undo);
        check(length() == was, "Undo takes the whole turn back");
        shell.console(now, [](Context& c) { if (!c.ui.loop_mode) c.ui.loop_mode = true; });
        step(0, true); step(2, true); step(2, false); step(0, false);
        check(layer.last_job() == "LoopRange" && length() == 3 * project().bar_ticks(), "Loop Mode, two steps: the loop's bars");
        press(M::Undo);
        check(length() == was, "Undo takes the loop's bars back");
        shell.console(now, [](Context& c) { c.ui.loop_mode = false; });
    }
    // The mixer (Shift + Step 4): the wheel the channel; Right tracks 9-16, then the second row; Left back.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(0); });
    shifted([&] { tap_step(3); });
    check(ui().page == PageId::Mixer, "Shift + Step 4 opens the mixer");
    turn(MoveInput::Kind::Wheel, 0, 1);
    check(ui().track == 1, "the wheel on the mixer: the next channel");
    press(M::Right);
    check(ui().track == 9 && ui().mixer_bank == 0, "Right on the mixer: tracks 9-16");
    press(M::Right);
    check(ui().mixer_bank == 1, "Right again: the second row");
    press(M::Left);
    check(ui().mixer_bank == 0 && ui().track == 9, "Left: tracks 9-16 again");
    shell.console(now, [](Context& c) { c.open(PageId::Stage); });
    // The sixteen tracks: a track button held shows them until let go; Shift + Note/Session latches them, a step
    // picks one there, Back lets them go.
    key(M::Row1, true); now += 500; layer.tick(now);
    check(ui().tracks_shown == UiState::TracksShown::Held, "a track button held shows the sixteen tracks");
    key(M::Row1, false);
    check(ui().tracks_shown == UiState::TracksShown::None, "let go, they go");
    shifted([&] { press(M::Menu); });
    check(ui().tracks_shown == UiState::TracksShown::Latched, "Shift + Note/Session latches the sixteen tracks");
    tap_step(10);
    check(ui().track == 10, "a step on the tracks picks track 11");
    press(M::Back);
    check(ui().tracks_shown == UiState::TracksShown::None && ui().page == PageId::Stage, "Back lets the tracks go first");
    // Shift + Plus / Minus: a kit's pads a row of four on (its bank kept with it); a note track's a note of the key.
    shell.console(now, [](Context& c) { c.select_track(10); c.ui.kit_rows = 0; c.track().bank = 0; });
    shifted([&] { press(M::Up); });
    check(ui().kit_rows == 1 && project().tracks[10].bank == 0, "Shift + Plus on a kit: the pads four on");
    pad(0, true); pad(0, false);
    check(project().tracks[10].last_pad == 4, "the bottom-left pad then plays the kit's fifth");
    shifted([&] { press(M::Down); });
    check(ui().kit_rows == 0, "Shift + Minus: back");
    shell.console(now, [](Context& c) { c.select_track(1); c.ui.pad_shift = 0; });
    shifted([&] { press(M::Up); });
    pad(0, true); pad(0, false);
    {
        const Project p = project();
        check(ui().pad_shift == 1 && p.tracks[1].last_note == pad_note(p, p.tracks[1], 1).key, "Shift + Plus on a note track: the pads a note of the key up");
    }
    shifted([&] { press(M::Down); });
    // Chop: Plus pages its slices by 32, a pad of the right bank plays the slice past the left's sixteen; a step
    // plays the region from its sixteenth.
    shell.console(now, [](Context& c) {
        c.select_track(10);
        c.track().last_pad = 0; c.track().bank = 0;
        c.open(PageId::Chop);
        // The walk's kit has no audio: a free slot's length is enough for Chop's slices.
        c.ui.chop_sample = uint16_t(sample_slots - 1);
        c.project.samples.edit(c.ui.chop_sample).frames = 96000;
        c.ui.chop_from = 0; c.ui.chop_to = 0;
        c.ui.slices.whole(0, 96000);
        for (unsigned k = 1; k < 60; ++k) c.ui.slices.add(1600 * k, 96000, max_slices);
        c.ui.chop_slice = 0;
    });
    if (ui().page == PageId::Chop && ui().slices.count > 48) {
        press(M::Up);
        check(ui().chop_slice == 32, "Plus on Chop: slices 33-64");
        pad(4, true); pad(4, false); // the bottom row's fifth: the right bank's first, slice 49
        check(ui().chop_slice == 48, "a pad of the right bank: slice 49");
        tap_step(8);
        check(layer.last_job() == "PlayFromPart", "a step on Chop plays the region from its ninth sixteenth");
        press(M::Down);
        check(ui().chop_slice == 0, "Minus: slices 1-32");
    } else {
        check(false, "Chop opens on the kit's first pad, its slices cut");
        std::printf("MOVE_JOBS chop: page=%s slices=%u frames=%u\n", usage_page_name(ui().page), ui().slices.count,
                    shell.console(now, [](Context& c) { return chop_frames(c.project, c.ui); }));
    }
    shell.console(now, [](Context& c) { c.ui.slices = {}; c.open(PageId::Stage); });
    // PRINT: Plus the patterns 33-64, Minus back; a pad picks its pattern.
    shell.console(now, [](Context& c) { c.select_track(0); c.open_print_sheet(); });
    check(ui().page == PageId::Print, "the PRINT sheet");
    press(M::Up);
    check(ui().pattern_bank == 2, "Plus on PRINT: patterns 33-64");
    press(M::Down);
    {
        const bool before = ui().print_sheet.picked(0);
        pad(0, true); pad(0, false);
        check(ui().print_sheet.picked(0) != before, "a pad on PRINT picks its pattern, or leaves it out");
    }
    shell.console(now, [](Context& c) { c.open(PageId::Stage); });
    // Song: Copy held, a clip's pad, then an empty one on another lane: the clip copied there.
    shifted([&] { tap_step(12); });
    press(M::Right); press(M::Right); // the pads' bars 17-24, where the board's clips are
    {
        const Project p = project();
        int from = -1, to = -1;
        for (int n = 0; n < 32 && (from < 0 || to < 0); ++n) {
            const unsigned lane = 3u - unsigned(n) / 8, bar = 16 + unsigned(n) % 8;
            const bool clip = p.song.clip_at(lane, bar) >= 0;
            if (clip && from < 0) from = n;
            else if (!clip && to < 0 && p.tracks[lane].used() && from >= 0 && unsigned(from) / 8 != unsigned(n) / 8) to = n;
        }
        if (from >= 0 && to >= 0) {
            key(M::Copy, true); pad(unsigned(from), true); pad(unsigned(from), false); pad(unsigned(to), true); pad(unsigned(to), false); key(M::Copy, false);
            check(project().song.clip_at(3u - unsigned(to) / 8, 16 + unsigned(to) % 8) >= 0, "Copy held + a clip + an empty pad: the clip copied there");
        } else {
            check(false, "the Song board has a clip and an empty bar on another lane");
        }
    }
    press(M::Back);
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(10); });
    // Shift + Capture: nothing played kept.
    pad(0, true); pad(0, false);
    check(shell.console(now, [](Context& c) { return c.capture_ring->count(); }) > 0, "a pad played is kept for Recall");
    shifted([&] { press(M::Capture); });
    check(shell.console(now, [](Context& c) { return c.capture_ring->count(); }) == 0, "Shift + Capture: nothing kept");
    // A step held + the wheel's push: its cards TRIG; a knob its ratchet.
    shell.console(now, [](Context& c) { c.track().last_pad = 0; });
    step(2, true); now += 500; layer.tick(now);
    check(shell.console_card(0, false).kind == Binding::Kind::Lock || !shell.console_card(0, false).bound(), "a step held: its cards its locks");
    press(M::WheelPush);
    check(ui().held_trig && shell.console_card(0, false).kind == Binding::Kind::StepRatchet, "the wheel's push: its TRIG cards");
    turn(MoveInput::Kind::Knob, 0, 1);
    {
        const auto ev = events(10);
        bool ratchet = false;
        for (const auto& e : ev) ratchet |= e.hits() == 2;
        check(ratchet, "knob 1: the held step's ratchet");
    }
    step(2, false);
    check(!ui().held_trig, "let go: TRIG goes with it");
    // Shift + a knob touched: its card in full; touched alone, not.
    shifted([&] { touch(0, true); touch(0, false); });
    check(ui().card_fine == 0, "Shift + knob 1 touched: its card in full");
    touch(0, true); touch(0, false);
    check(ui().card_fine == -1, "knob 1 touched alone: the card as it is");
    // The options sheets: Shift + the wheel's push in a browser, on a kit's Play, Pad FX and Chop. The
    // wheel walks the rows, its push does one, Back closes the sheet.
    shell.console(now, [](Context& c) { c.select_track(10); c.track().last_pad = 0; c.open(PageId::Samples); });
    now += 400; shifted([&] { press(M::WheelPush); });
    check(ui().options == UiState::Options::Browser, "Shift + the push in the browser: its options");
    turn(MoveInput::Kind::Wheel, 0, 2);
    check(ui().options_row == 2, "the wheel walks the options");
    press(M::Back);
    check(ui().options == UiState::Options::None && ui().page == PageId::Samples, "Back closes the options, the browser stays");
    // Back in a browser is its page's B1: up a level where there is one, else out of it.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(0); c.open(PageId::Sounds); c.ui.sounds_filter = 1; });
    press(M::Back);
    check(ui().page == PageId::Sounds && ui().sounds_filter == 0, "Back in a filtered sound list: up to the whole list");
    press(M::Back);
    check(ui().page == PageId::Stage, "Back on the whole list: out of it");
    shell.console(now, [](Context& c) { c.select_track(10); c.open(PageId::Samples); });
    shell.console(now, [](Context& c) { // the walk's kit has no audio: its first pad a free slot's length
        c.open(PageId::Stage);
        c.project.samples.edit(sample_slots - 1).frames = 96000;
        c.track().pads[0].sample = uint16_t(sample_slots - 1);
        c.track().last_pad = 0;
    });
    shifted([&] { press(M::WheelPush); });
    check(ui().options == UiState::Options::Sample, "Shift + the wheel's push on a kit: Sample Options");
    turn(MoveInput::Kind::Wheel, 0, 1);
    {
        const bool reverse = project().tracks[10].pads[0].reverse;
        press(M::WheelPush);
        check(ui().options == UiState::Options::None && project().tracks[10].pads[0].reverse != reverse, "Sample Options' REVERSE");
    }
    shell.console(now, [](Context& c) { c.open(PageId::Punch); });
    shifted([&] { press(M::WheelPush); });
    check(ui().options == UiState::Options::Punch, "Shift + the wheel's push on Pad FX: its options");
    turn(MoveInput::Kind::Wheel, 0, 2);
    {
        const bool quantize = project().punch_quantize;
        press(M::WheelPush);
        check(project().punch_quantize != quantize && ui().options == UiState::Options::Punch, "Pad FX's QUANTIZE, the options kept open");
    }
    press(M::Back);
    shell.console(now, [](Context& c) {
        c.open(PageId::Chop);
        c.ui.chop_sample = uint16_t(sample_slots - 1);
        c.ui.chop_from = 0; c.ui.chop_to = 0;
        c.ui.slices.whole(0, 96000);
        for (unsigned k = 1; k < 8; ++k) c.ui.slices.add(1600 * k, 96000, max_slices);
    });
    shifted([&] { press(M::WheelPush); });
    check(ui().options == UiState::Options::Slice, "Shift + the wheel's push on Chop: Slice options");
    turn(MoveInput::Kind::Wheel, 0, 3);
    press(M::WheelPush);
    check(ui().options == UiState::Options::None && ui().slices.count == 1, "Slice options' REMOVE ALL CUTS");
    shell.console(now, [](Context& c) { c.ui.slices = {}; c.open(PageId::Stage); });
    // The typing strip: the wheel from OK onto A, its push types it; back onto OK, its push is done.
    shell.console(now, [](Context& c) { c.name_track(c.ui.track); c.ui.name.set("AB"); });
    turn(MoveInput::Kind::Wheel, 0, 1);
    press(M::WheelPush);
    check(std::string(ui().name.text) == "ABA", "the strip's push types its character");
    turn(MoveInput::Kind::Wheel, 0, -1);
    press(M::WheelPush);
    check(!ui().name.open() && std::string(project().tracks[10].name) == "ABA", "OK on the strip: done");
    // Record's rows: the wheel walks them, the push on LENGTH its next length.
    shell.console(now, [](Context& c) { c.open(PageId::Record); c.ui.record_row = 0; });
    turn(MoveInput::Kind::Wheel, 0, 4);
    check(ui().record_row == input_length, "the wheel on Record walks its rows");
    {
        const auto length = ui().settings.input.length;
        press(M::WheelPush);
        check(ui().settings.input.length != length, "the push on LENGTH: the next length");
    }
    turn(MoveInput::Kind::Wheel, 0, -3);
    press(M::WheelPush);
    check(ui().record_row == input_gain && ui().input_turning, "the push on GAIN: the wheel turns it");
    shell.console(now, [](Context& c) { c.ui.input_turning = false; c.open(PageId::Stage); });
    // Workflow (Shift + Step 3): the wheel walks its rows, the push the row's next value, knob 1 a card's.
    shifted([&] { tap_step(2); });
    check(ui().page == PageId::Workflow, "Shift + Step 3 opens Workflow");
    turn(MoveInput::Kind::Wheel, 0, 2);
    {
        const bool count_in = ui().settings.count_in;
        press(M::WheelPush);
        check(ui().workflow_row == workflow_count_in && ui().settings.count_in != count_in, "Workflow: COUNT-IN switched");
    }
    turn(MoveInput::Kind::Wheel, 0, -2);
    {
        const int strength = shell.console(now, [](Context& c) { return int(c.pattern().feel.strength); });
        turn(MoveInput::Kind::Knob, 0, 5);
        check(shell.console(now, [](Context& c) { return int(c.pattern().feel.strength); }) != strength, "Workflow: knob 1 turns QUANTIZE");
    }
    shifted([&] { tap_step(2); });
    check(ui().page != PageId::Workflow, "Shift + Step 3 again leaves Workflow");
    // The Device View: the wheel walks the track's items (track 3: its three effects, the plus), Shift + the wheel
    // Stage's pages; Copy + the push keeps an effect, a push on the plus pastes it; Delete + the push takes it out.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); c.select_track(2); c.ui.device_focus = 0; });
    {
        const auto items = shell.console(now, [](Context& c) { return device_items(c.project, c.ui); });
        int first_fx = -1;
        for (size_t n = 0; n < items.size() && first_fx < 0; ++n) if (items[n].kind == DeviceItem::Kind::TrackFx) first_fx = int(n);
        check(first_fx > 0 && items.back().plus, "the Device View: the track's items, its effects and the plus");
        turn(MoveInput::Kind::Wheel, 0, first_fx);
        check(ui().device_focus == first_fx && ui().fx_cursor[UiState::cursor_of(2)] == 0, "the wheel: onto the first effect, Stage on its FX");
        const unsigned effects = project().tracks[2].fx.count();
        key(M::Copy, true);
        press(M::WheelPush);
        check(ui().fx_copied_chain == 2, "Copy + the push: the effect kept");
        turn(MoveInput::Kind::Wheel, 0, 10); // to the plus, Copy still held
        press(M::WheelPush);
        key(M::Copy, false);
        check(project().tracks[2].fx.count() == effects + 1 && ui().fx_copied_chain == -1, "a push on the plus, Copy held: pasted there");
        turn(MoveInput::Kind::Wheel, 0, -1);
        key(M::Delete, true); press(M::WheelPush); key(M::Delete, false);
        check(project().tracks[2].fx.count() == effects, "Delete + the push: the effect out");
        const auto sub = ui().stage_sub[2], group = ui().stage_group[2];
        shifted([&] { turn(MoveInput::Kind::Wheel, 0, -1); });
        check(ui().stage_sub[2] != sub || ui().stage_group[2] != group, "Shift + the wheel: Stage's page before");
    }
    // A module's own pages (the Canvas): a PLUGIN track whose plug-in draws its own screen, its panel set as the rack
    // sets it (the walk has no rack), on Stage's PANEL as the push on the Device View's sound opens it. The jog, Shift
    // + the jog, the click and Shift + the click go to its page; Back at its top (no rack to answer: at once) leaves
    // for the Device View's sound (EDIT). There, Shift + the push swaps the module (the plug-in picker, REPLACE asked
    // once one is picked) and Mute + the push bypasses it.
    {
        shell.console(now, [](Context& c) {
            c.select_track(6);
            auto& t = c.track();
            t.engine = EngineKind::Plugin;
            t.plugin = 0;
            std::snprintf(c.project.plugins[0].path, plugin_path_length, "/data/UserData/schwung/modules/sound_generators/fake");
            c.ui.settings.plugin_skins = true;
            auto& panel = c.ui.plugin_panel;
            panel.entry = 0;
            panel.status = PluginStatus::Ready;
            panel.has_screen = panel.screen = true;
            c.open(PageId::Stage);
            const auto items = device_items(c.project, c.ui);
            for (size_t n = 0; n < items.size(); ++n) if (items[n].kind == DeviceItem::Kind::Sound) c.ui.device_focus = uint8_t(n);
            stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen);
        });
        check(layer.where(now).screen == move::bindings::Screen::Canvas, "a module's own page: the Canvas");
        {
            const int octave = project().tracks[6].octave;
            press(M::Up);
            check(project().tracks[6].octave == octave + 1, "Plus on a module's page: the pads an octave up");
            press(M::Down); press(M::Down);
            check(project().tracks[6].octave == octave - 1, "Minus on a module's page: the pads an octave down");
            press(M::Up);
            shell.console(now, [](Context& c) { stage_go(c.ui, EngineKind::Plugin, StageKind::PluginEdit); });
            press(M::Up);
            check(project().tracks[6].octave == octave + 1, "Plus on the plug-in's values: the pads an octave up");
            press(M::Down);
            shell.console(now, [](Context& c) { stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen); });
        }
        turn(MoveInput::Kind::Wheel, 0, 1);
        check(layer.last_job() == "CanvasTurn", "the jog on a module's page: Schwung's jog");
        shifted([&] { turn(MoveInput::Kind::Wheel, 0, -1); });
        check(layer.last_job() == "CanvasTurn", "Shift + the jog: its next section");
        press(M::WheelPush);
        check(layer.last_job() == "CanvasPush", "the click on a module's page");
        shifted([&] { press(M::WheelPush); });
        check(layer.last_job() == "CanvasPush", "Shift + the click: its Sections picker");
        press(M::Back);
        check(layer.last_job() == "CanvasBack", "Back on a module's page");
        const auto out = shell.console(now, [](Context& c) { return stage_page_now(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())).kind; });
        check(out == StageKind::PluginEdit, "Back at its top: out to the Device View's sound");
        shifted([&] { press(M::WheelPush); });
        check(layer.last_job() == "DeviceOptions" && ui().options == UiState::Options::Device, "Shift + the push on the module: its options");
        press(M::Back);
        shell.console(now, [](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Plugin, StageKind::PluginEdit); });
        key(M::Mute, true); press(M::WheelPush); key(M::Mute, false);
        check(layer.last_job() == "BypassEffect", "Mute + the push on the module: bypassed");
        // Its page's own lights, as the rack puts them on its panel (a Schwung module's knob rings, its keyboard's
        // keys on the pads while it has them): lit so on the Canvas, the pads it leaves dark off.
        auto on_page = [](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Plugin, StageKind::PluginScreen); };
        shell.console(now, [&](Context& c) {
            on_page(c);
            auto& panel = c.ui.plugin_panel;
            panel.page_lit = true;
            panel.page_knobs.fill(ScreenLights::none);
            panel.page_pads.fill(ScreenLights::none);
            panel.page_knobs[1] = 0xff0000;
            panel.page_pads[5] = 0x00ff00;
            panel.screen_keys = screen_key_back | screen_key_knobs | screen_key_pads;
        });
        MoveLights page_lit;
        layer.lights(page_lit, now);
        check(page_lit.knob_at(1) == 0xff0000 && page_lit.pad_at(5) == 0x00ff00 && page_lit.pad_at(6) == 0,
              "a module's page lights its knob rings, and its keyboard's keys on the pads");
        // All eight knobs go to a page that takes them, through the rack (its 7 and 8 too, which have the fader's job and
        // none elsewhere).
        {
            register_plugin_kind({"TEST", KnobPage::describe, KnobPage::open});
            Project with = project();
            std::snprintf(with.plugins[0].path, plugin_path_length, "/tmp");
            auto rack = std::make_unique<PluginRack>(host);
            rack->sync(with);
            for (int n = 0; n < 300 && !rack->screen_keys(0); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            check(rack->screen_keys(0) & screen_key_knobs, "the stand-in page takes the knobs");
            ScreenView view;
            view.entry = 0;
            for (unsigned n = 0; n < move_surface::knobs; ++n) {
                shell.console(now, [&](Context& c) { on_page(c); c.plugins = rack.get(); rack->screen_view(view); });
                turn(MoveInput::Kind::Knob, n, 1);
            }
            for (int n = 0; n < 300 && KnobPage::turned != 0xff; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            check(KnobPage::turned == 0xff, "a module's page gets all eight knobs");
            // A pad's release whose press the page did not take is the track's, so its note ends: pressed while the
            // page left the pads to the track and let go once its keyboard took them; pressed before the page opened
            // and let go on it.
            auto recorded = layer.record;
            std::vector<SurfaceEvent> made;
            layer.record = [&](const SurfaceEvent& e) { made.push_back(e); };
            auto ended = [&](const char* what) {
                int key = -1;
                bool off = false;
                for (const auto& e : made) {
                    if ((e.midi.status & 0xf0) == 0x90 && e.midi.value > 0) key = e.midi.key;
                    else if (key >= 0 && e.midi.key == key && ((e.midi.status & 0xf0) == 0x80 || (e.midi.status & 0xf0) == 0x90)) off = true;
                }
                check(key >= 0 && off, what);
                made.clear();
            };
            shell.console(now, [&](Context& c) { on_page(c); c.plugins = rack.get(); rack->screen_view(view); });
            pad(3, true);
            KnobPage::pads = true;
            pad(3, false);
            ended("a pad pressed on a module's page that left it to the track, let go once the page takes the pads: its note ends");
            shell.console(now, [&](Context& c) { c.open(PageId::Stage); stage_go(c.ui, EngineKind::Plugin, StageKind::PluginEdit); });
            pad(2, true);
            shell.console(now, [&](Context& c) { on_page(c); c.plugins = rack.get(); rack->screen_view(view); });
            pad(2, false);
            ended("a pad held as a module's page that takes the pads opens, let go on it: its note ends");
            // The same pads straight to the sound (move/direct_pads.cpp): on the module's page as on the Device View, unless
            // its keyboard has them; one taken by the keyboard just after it went to the engine ends there.
            KnobPage::pads = false;
            layer.record = recorded;
            std::array<int32_t, 2 * EngineHost::block> sound {};
            auto blocks = [&] { for (int n = 0; n < 4; ++n) host.render(sound.data(), EngineHost::block, 1.0f); };
            shell.console(now, [&](Context& c) { on_page(c); c.plugins = rack.get(); rack->screen_view(view);
                c.send({Command::Type::Engine, 6, 0, uint16_t(EngineKind::Plugin), 0}); // the walk set the track's engine on the project alone
                c.send({Command::Type::TrackPlugin, 6, 0, 0, 0});
            });
            blocks();
            MoveLights seen;
            layer.lights(seen, now);
            MoveInput hit;
            hit.kind = MoveInput::Kind::Pad; hit.index = 4; hit.down = true; hit.value = 100;
            hit.timestamp_ns = uint64_t(now) * 1000000;
            KnobPage::notes_on = KnobPage::notes_off = 0;
            check(layer.hand(hit, host), "a pad on a module's page goes straight to the engine");
            layer.input(hit, now); now += 5;
            blocks();
            check(KnobPage::notes_on == 1, "it plays the module one note");
            MoveInput let = hit;
            let.down = false; let.value = 0;
            layer.input(let, now); now += 5;
            blocks();
            check(KnobPage::notes_off >= 1, "let go, the note ends");
            now += 300;
            hit.timestamp_ns = uint64_t(now) * 1000000;
            KnobPage::notes_on = KnobPage::notes_off = 0;
            check(layer.hand(hit, host), "the next press too");
            KnobPage::pads = true; // the keyboard opens before the MIDI thread has the press
            layer.input(hit, now); now += 5;
            blocks();
            check(KnobPage::notes_on == 1 && KnobPage::notes_off >= 1, "a pad the module's keyboard took after it sounded: its note ends");
            layer.input(let, now); now += 5;
            layer.lights(seen, now);
            hit.timestamp_ns = uint64_t(now) * 1000000;
            check(!layer.hand(hit, host), "the module's keyboard has the pads: none goes to the engine");
            KnobPage::pads = false;
            shell.set_plugins(nullptr);
            plugin_kinds().pop_back();
        }
        // Its Module page's rows, as the shell does what it asks: Auto Sample opens the track's sheet; Remove Module
        // takes it out (the track stays), one undo step.
        shell.console(now, [&](Context& c) { ScreenAction a; a.kind = ScreenAction::Kind::Sample; c.plugin_page_action(0, a); });
        check(ui().page == PageId::AutoSample, "its Module page's Auto Sample: the track's AUTO SAMPLE sheet");
        shell.console(now, [&](Context& c) { on_page(c); ScreenAction a; a.kind = ScreenAction::Kind::Remove; c.plugin_page_action(0, a); });
        check(project().tracks[6].engine == EngineKind::None, "its Module page's Remove Module: out, the track stays");
        shell.console(now, [](Context& c) { c.undo(); });
        check(project().tracks[6].engine == EngineKind::Plugin, "Remove Module undone: the module back");
        shell.console(now, [](Context& c) { c.load_sound(c.ui.track, EngineKind::None, 0); c.ui.plugin_panel = PluginPanel {}; c.select_track(10); });
    }
    // The Volume knob (endless): it turns from the place the settings keep and keeps the new one (a start as loud as
    // the last stop); touched, the main meter, and a moment more once let go.
    {
        const int was = ui().settings.main_volume;
        touch(move_surface::touch_volume, true);
        check(ui().volume_touched, "touching the Volume knob shows the main meter");
        turn(MoveInput::Kind::Volume, 0, -6);
        check(ui().settings.main_volume == std::max(was - 6, 0) &&
                  std::fabs(shell.volume() - main_volume_gain(ui().settings.main_volume)) < 1e-6f,
              "the Volume knob turns from the kept place and keeps the new one");
        touch(move_surface::touch_volume, false);
        check(!ui().volume_touched && ui().volume_shown_at, "let go: the meter a moment more");
        Settings kept;
        kept.read(ui().settings.text());
        check(kept.main_volume == ui().settings.main_volume, "the main volume in the settings file");
        turn(MoveInput::Kind::Volume, 0, 6);
        check(ui().settings.main_volume == was, "turned back");
    }
    // The Set Overview (Shift + Step 1): a pad picks, Plus and Minus page, Back with an empty pad picked makes a new
    // project there (last: the walk's project goes, its changes never saved, so asked first; overview_unsaved()).
    shifted([&] { tap_step(0); });
    check(ui().page == PageId::Overview, "Shift + Step 1: the Set Overview");
    pad(3, true); pad(3, false);
    check(ui().overview_pick == 3, "a pad picks");
    press(M::Up);
    check(ui().overview_page == 1, "Plus: the next 32 pads");
    press(M::Down);
    turn(MoveInput::Kind::Wheel, 0, 1);
    check(layer.last_job() == "PickProject", "the wheel walks the projects");
    shell.console(now, [](Context& c) { c.ui.overview_pick = 3; });
    press(M::Back);
    check(ui().ask == UiState::Ask::NewProject && ui().page == PageId::Overview, "Back on an empty pad, changes never saved: asked first");
    turn(MoveInput::Kind::Wheel, 0, 1);
    press(M::WheelPush);
    check(ui().page == PageId::Stage && ui().overview_new == 3, "Back on an empty pad: a new project, there at its first save");
    check(layer.jobs_missing() == 0, "every job reached is done");
    if (layer.jobs_missing()) std::printf("MOVE_JOBS missing: %u, last %s\n", layer.jobs_missing(), layer.last_missing().c_str());
    failed += undo_jobs();
    failed += midi_fx_jobs();
    failed += frozen_clip_jobs();
    failed += note_fx_presses();
    failed += note_fx_plugins();
    failed += screen_first_frame();
    failed += plugin_add_steps();
    failed += move_note_fx();
    failed += move_direct();
    failed += move_seq_jobs();
    failed += move_navigation();
    failed += move_layout();
    failed += project_file_jobs();
    failed += save_as_jobs();
    failed += step_insert_jobs();
    failed += overview_unsaved();
    failed += failed_saves();
    failed += new_track_wheel();
    std::printf("MOVE_JOBS failed=%u\n", failed);
    return failed ? 1 : 0;
}

// --melodee-console-jobs: Phase 3's gate (melodee/console/): every job the MPC's surface does on every page reached
// from the controller. A job is a gesture the shell answers there: a button with a job (button_has_job, the lights'
// own), its Shift job (button_has_shift_job), Shift + each pad, the page's pads, and the held-button chords
// (shell/shell.cpp). The console is walked through short tries (each key, Select + each key, the soft keys and cards,
// every Actions row, LIVE's pads and holds, the tracks held, the grids' cells), its surface events recorded and kept
// from the shell, the state put back after each; a job is reached when a try sent its gesture, modifiers and all.
// Prints a row a page with what no try reached; fails when any is.
int console_jobs() {
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    uint32_t now = 1000;
    using B = SurfaceButton;
    using K = GamepadKey;
    constexpr uint32_t modifiers = (1u << unsigned(B::Shift)) | (1u << unsigned(B::Erase)) | (1u << unsigned(B::Seq))
        | (1u << unsigned(B::Sample)) | (1u << unsigned(B::PadBank)) | (1u << unsigned(B::Mute)) | (1u << unsigned(B::NoteRepeat))
        | (1u << unsigned(B::SixteenLevels)) | (1u << unsigned(B::Loop)) | (1u << unsigned(B::TapTempo)) | (1u << unsigned(B::PadFx))
        | (1u << unsigned(B::KnobFx));
    auto bit = [](B b) { return 1u << unsigned(b); };
    constexpr uint8_t any_pad = 255; // a job any pad does (the page's pads, Mute + pad ...): reached by any of them
    struct Gesture {
        uint8_t what = 0, index = 0; // what: 0 a button, 1 a pad, 2 a pot (K1-K3)
        uint32_t held = 0;           // the modifiers held as it came
        bool operator<(const Gesture& o) const { return std::tie(what, index, held) < std::tie(o.what, o.index, o.held); }
    };
    auto gesture_name = [&](const Gesture& g) {
        std::string out;
        for (unsigned b = 0; b < unsigned(B::Count); ++b)
            if ((g.held >> b) & 1) out += std::string(surface_buttons[b].name) + " + ";
        if (g.what == 0) out += surface_buttons[g.index].name;
        else if (g.what == 1) out += g.index == any_pad ? std::string("pad") : "pad " + std::to_string(g.index + 1);
        else out += "K" + std::to_string(g.index + 1);
        return out;
    };
    console::SoftRow row; // the soft row and cells the page drew, as the console sees them
    // The jobs here.
    auto jobs_here = [&](std::vector<Gesture>& out) {
        out.clear();
        shell.console(now, [&](Context& c) {
            const auto& ui = c.ui;
            bool erase_pots = false;
            for (const auto& b : page_bindings(c.project, ui, c.pattern())) erase_pots |= erase_resets(b);
            const auto& t = c.track(); // as Shell::kit_pads() and key_pads() decide
            const bool kit = t.engine == EngineKind::Sampler && !t.levels && pad_job(ui) == play_pad;
            const bool keys = t.engine != EngineKind::Sampler && t.used() && !t.levels && t.layout != PadLayout::Levels && pad_job(ui) == play_pad;
            const bool sheet = ui.ask != UiState::Ask::None || ui.name.open() || ui.exit_open || ui.history || ui.colour_sheet || ui.menu;
            for (unsigned b = 0; b < unsigned(B::Count); ++b) {
                if (B(b) == B::Shift) continue;
                const bool soft = B(b) == B::TopLeft || B(b) == B::TopMiddle || B(b) == B::TopRight;
                if (sheet && soft) { // a sheet's keys: the ones it labels (their lights say nothing there)
                    if (row.labelled[b - unsigned(B::TopLeft)]) out.push_back({0, uint8_t(b), 0});
                    continue;
                }
                if (button_has_job(c.project, ui, B(b), kit, erase_pots, keys)) out.push_back({0, uint8_t(b), 0});
                if (button_has_shift_job(c.project, ui, B(b), kit, keys)) out.push_back({0, uint8_t(b), bit(B::Shift)});
            }
            if (!sheet) {
                for (unsigned n = 0; n < 16; ++n) out.push_back({1, uint8_t(n), bit(B::Shift)}); // Shift + pad: the printed jobs
                if (page_spec(ui.page).pad) out.push_back({1, any_pad, 0});                      // the page's pads
                out.push_back({1, any_pad, bit(B::Mute)});                   // Mute + pad: mute (Shift: solo)
                out.push_back({1, any_pad, bit(B::Mute) | bit(B::Shift)});
                out.push_back({1, any_pad, bit(B::PadBank)});                // Pad Bank + pad: the track
                out.push_back({1, any_pad, bit(B::PadBank) | bit(B::Erase)}); // ... cleared
                if (kit || keys) out.push_back({1, any_pad, bit(B::Erase)}); // Erase + pad: its notes
                for (unsigned k = 0; k < 3; ++k)                       // Erase + pot: the card back to its start
                    if (erase_resets(page_bindings(c.project, ui, c.pattern(), false)[k])) out.push_back({2, uint8_t(k), bit(B::Erase)});
                for (B with : {B::TopLeft, B::TopMiddle, B::TopRight, B::Minus, B::Plus, B::Stop, B::SeqRecord, B::SampleRecord, B::WheelPush})
                    out.push_back({0, uint8_t(with), bit(B::Seq)});    // Seq held: editors, pattern, link, take, print, tenths
                out.push_back({1, any_pad, bit(B::Seq)});                    // ... and its pads: patterns
                out.push_back({1, any_pad, bit(B::Seq) | bit(B::Erase)});
                for (B with : {B::TopLeft, B::TopMiddle, B::TopRight, B::Minus, B::Plus})
                    out.push_back({0, uint8_t(with), bit(B::PadBank)}); // Pad Bank held: TRACKS, MOVE, COPY; banks
                if (t.used() && ui.page != PageId::Song && ui.page != PageId::Looper)
                    for (B with : {B::TopLeft, B::TopMiddle, B::TopRight})
                        out.push_back({0, uint8_t(with), bit(B::NoteRepeat)}); // Note Repeat held: its rate
                if (t.used() && !t.is_audio()) { // 16 Levels held: its type, the file and set of Chords; its octave
                    const auto lk = levels_keys(t);
                    for (unsigned k = 0; k < 3; ++k)
                        if (lk.key[k] != LevelsKey::None) out.push_back({0, uint8_t(unsigned(B::TopLeft) + k), bit(B::SixteenLevels)});
                    for (B with : {B::Minus, B::Plus}) out.push_back({0, uint8_t(with), bit(B::SixteenLevels)});
                }
                if (kit) out.push_back({0, uint8_t(B::SeqRecord), bit(B::Erase)}); // Erase + Seq Record: the pad's notes
                if (ui.page == PageId::Chop) out.push_back({0, uint8_t(B::Chop), bit(B::Erase)}); // every cut
            }
        });
    };
    // The record of a try: what the console sent the shell.
    std::set<Gesture> seen;
    std::map<Gesture, std::string> via;
    std::string trying;
    uint32_t down = 0;
    auto record = [&](const SurfaceEvent& e) {
        if (e.pad >= 0) {
            if ((e.midi.status & 0xf0) == 0x90 && e.midi.value) {
                const Gesture g {1, uint8_t(e.pad % 16), down & modifiers};
                if (seen.insert(g).second) via[g] = trying;
            }
            return;
        }
        if (e.input.kind == SurfaceInput::Kind::Button) {
            const uint32_t b = 1u << e.input.index;
            if (e.input.pressed) {
                const Gesture g {0, e.input.index, down & modifiers & ~b};
                if (seen.insert(g).second) via[g] = trying;
                down |= b;
            } else {
                down &= ~b;
            }
            return;
        }
        if (e.input.kind == SurfaceInput::Kind::Control && e.input.index >= uint8_t(SurfaceControl::K1) && e.input.index <= uint8_t(SurfaceControl::K3)) {
            const Gesture g {2, uint8_t(e.input.index - uint8_t(SurfaceControl::K1)), down & modifiers};
            if (seen.insert(g).second) via[g] = trying;
        }
    };
    // The jobs reached another way, each named: a held-button chord whose job is a place, a page or a page's cell.
    struct Waiver { Gesture g; const char* how; };
    const Waiver waivers[] {
        {{0, uint8_t(B::TopLeft), bit(B::Seq)}, "Seq + B1 opens Sequences: Places, SEQUENCE"},
        {{0, uint8_t(B::TopMiddle), bit(B::Seq)}, "Seq + B2 opens Roll: Places, ROLL"},
        {{0, uint8_t(B::TopRight), bit(B::Seq)}, "Seq + B3 opens Motion: Places, MOTION (Full)"},
        {{1, any_pad, bit(B::Seq)}, "Seq + pad launches a pattern: Patterns, A on its cell"},
        {{1, any_pad, bit(B::Seq) | bit(B::Erase)}, "Seq + Erase + pad clears a pattern: Patterns, Select + B on its cell"},
        {{0, uint8_t(B::WheelPush), bit(B::Seq)}, "Seq + Push, tempo by tenths: Tempo (Select + Menu)"},
        {{0, uint8_t(B::SampleRecord), bit(B::Seq)}, "Seq + Sample Record, print patterns: Phase 4 (freeze from Patterns)"},
    };
    auto waived = [&](const Gesture& g) -> const char* {
        for (const auto& w : waivers) if (!(w.g < g) && !(g < w.g)) return w.how;
        return nullptr;
    };
    const DisplayCanvas canvas = DisplayCanvas::fit(1024, 768);
    juce::Image image(juce::Image::ARGB, canvas.width, canvas.height, true);
    auto snapshot = std::make_unique<Snapshot>();
    auto saved_project = std::make_unique<Project>();
    auto saved_patterns = std::make_unique<PatternBank>();
    auto saved_ui = std::make_unique<UiState>();
    // One try: a fresh console on the state as it was, `steps` played, the state put back.
    auto attempt = [&](const std::string& name, const std::function<void(console::Console&)>& steps) {
        console::Console con(shell);
        con.deliver = false;
        con.record = record;
        con.soft_row(row);
        trying = name;
        down = 0;
        steps(con);
        shell.console(now, [&](Context& c) { c.project = *saved_project; c.patterns = *saved_patterns; c.ui = *saved_ui; });
    };
    auto redraw = [&](console::Console& con) { // the frame the console sees, as the screen draws it now
        shell.snapshot(*snapshot, now);
        juce::Graphics g(image);
        auto v = con.view();
        con.soft_row(console::draw_frame(g, canvas, *snapshot, v, {}, [&](juce::Graphics& page) { draw(page, *snapshot); }));
    };
    auto tap = [&](console::Console& con, K k) { con.gamepad(gamepad_key(k, true), now); now += 30; con.tick(now); con.gamepad(gamepad_key(k, false), now); now += 30; con.tick(now); };
    auto hold = [&](console::Console& con, K k, bool d) { con.gamepad(gamepad_key(k, d), now); now += 30; con.tick(now); };
    static const K all_keys[] {K::Up, K::Down, K::Left, K::Right, K::A, K::B, K::X, K::Y, K::L1, K::R1, K::L2, K::R2, K::L3, K::R3,
                               K::Select, K::Start, K::Menu, K::F1, K::F2};
    static const K pad_keys[] {K::Left, K::Down, K::Up, K::Right, K::Y, K::B, K::X, K::A};
    struct State { const char* name; PageId page; bool kit; std::function<bool(Context&)> sheet; };
    std::vector<State> states;
    for (unsigned p = 0; p < unsigned(PageId::Count); ++p) {
        states.push_back({usage_page_name(PageId(p)), PageId(p), true, {}});
        states.push_back({usage_page_name(PageId(p)), PageId(p), false, {}});
    }
    // The sheets, over Stage: Name, a question, Exit, the undo list, a track's colour.
    states.push_back({"Name", PageId::Stage, true, [](Context& c) { c.open_name(NameTarget::Sound, "KICK", 16, false); return c.ui.name.open(); }});
    states.push_back({"Ask", PageId::Stage, true, [](Context& c) { ask(c, UiState::Ask::ClearTrack, int(c.ui.track)); return c.ui.ask != UiState::Ask::None; }});
    states.push_back({"Exit", PageId::Stage, true, [](Context& c) { c.ui.exit_open = true; return true; }});
    states.push_back({"Undo list", PageId::Stage, true, [](Context& c) { c.ui.history = true; return true; }});
    states.push_back({"Colour", PageId::Stage, true, [](Context& c) { track_colour_open(c); return c.ui.colour_sheet; }});
    unsigned failures = 0, total = 0, pages = 0;
    std::set<std::string> distinct, distinct_missed, waived_used;
    std::vector<Gesture> jobs;
    for (const auto& st : states) {
        // The track: a kit with a sound on its last pad, or a synth.
        shell.console(now, [&](Context& c) {
            c.ui.menu = menu_closed;
            for (unsigned n = 0; n < track_count; ++n) {
                const auto& t = c.project.tracks[(c.ui.track + n) % track_count];
                const bool kit = t.engine == EngineKind::Sampler && t.pads[t.last_pad % sampler_pads].used();
                if (st.kit ? kit : (t.used() && t.engine != EngineKind::Sampler)) { c.select_track((c.ui.track + n) % track_count); break; }
            }
            c.open(st.page);
        });
        if (shell.ui().page != st.page) continue; // a page that opens elsewhere (an alias) or not here
        if (st.sheet && !shell.console(now, [&](Context& c) { return st.sheet(c); })) { std::printf("MELODEE_JOBS sheet=%s did not open\n", st.name); ++failures; continue; }
        ++pages;
        shell.snapshot(*snapshot, now);
        {
            juce::Graphics g(image);
            row = console::draw_frame(g, canvas, *snapshot, console::View {}, {}, [&](juce::Graphics& page) { draw(page, *snapshot); });
        }
        shell.console(now, [&](Context& c) { *saved_project = c.project; *saved_patterns = c.patterns; *saved_ui = c.ui; });
        jobs_here(jobs);
        seen.clear();
        via.clear();
        for (K k : all_keys) {
            attempt(std::string(gamepad_key_name(k)), [&](console::Console& con) { tap(con, k); });
            if (k != K::Select) attempt(std::string("SELECT + ") + gamepad_key_name(k), [&](console::Console& con) { hold(con, K::Select, true); tap(con, k); hold(con, K::Select, false); });
        }
        attempt("B held", [&](console::Console& con) { hold(con, K::B, true); for (int n = 0; n < 25; ++n) { now += 30; con.tick(now); } hold(con, K::B, false); });
        for (uint8_t n = 0; n < 3; ++n) {
            attempt("soft " + std::to_string(n + 1) + " A", [&](console::Console& con) { con.set_focus(console::Zone::Soft, n); tap(con, K::A); });
            attempt("soft " + std::to_string(n + 1) + " SELECT + A", [&](console::Console& con) { con.set_focus(console::Zone::Soft, n); hold(con, K::Select, true); tap(con, K::A); hold(con, K::Select, false); });
            attempt("card " + std::to_string(n + 1) + " SELECT + B", [&](console::Console& con) { con.set_focus(console::Zone::Cards, n); hold(con, K::Select, true); tap(con, K::B); hold(con, K::Select, false); });
        }
        console::ActionList list;
        const bool naming = shell.ui().name.open(); // the Name sheet's X saves: Select + X opens Actions there
        auto open_actions = [&](console::Console& con) {
            if (naming) { hold(con, K::Select, true); tap(con, K::X); hold(con, K::Select, false); }
            else tap(con, K::X);
        };
        attempt("X", [&](console::Console& con) { open_actions(con); list = con.view().list; });
        for (unsigned i = 0; i < list.count; ++i) {
            if (list.items[i].kind == console::ActionItem::Kind::Here) continue; // HERE's jobs run as the MENU runs them
            const std::string name = std::string("ACTIONS ") + list.items[i].name.data();
            for (bool shift : {false, true})
                attempt(shift ? name + " (SELECT)" : name, [&](console::Console& con) {
                    open_actions(con);
                    for (unsigned d = 0; d < i; ++d) tap(con, K::Down);
                    if (shift) hold(con, K::Select, true);
                    tap(con, K::A);
                    if (shift) hold(con, K::Select, false);
                });
        }
        for (bool high : {false, true})
            for (K k : pad_keys) {
                const std::string name = std::string("LIVE ") + (high ? "L1 " : "") + gamepad_key_name(k);
                auto live = [&](console::Console& con) { tap(con, K::Start); if (high) tap(con, K::L1); };
                attempt(name, [&](console::Console& con) { live(con); tap(con, k); });
                attempt(name + " SELECT", [&](console::Console& con) { live(con); hold(con, K::Select, true); tap(con, k); hold(con, K::Select, false); });
                for (K holder : {K::R1, K::R2})
                    for (bool shift : {false, true})
                        attempt(name + " " + gamepad_key_name(holder) + (shift ? " SELECT" : ""), [&](console::Console& con) {
                            live(con);
                            if (shift) hold(con, K::Select, true);
                            hold(con, holder, true); tap(con, k); hold(con, holder, false);
                            if (shift) hold(con, K::Select, false);
                        });
            }
        for (K k : {K::L2, K::R1, K::R2})
            attempt(std::string("LIVE ") + gamepad_key_name(k), [&](console::Console& con) { tap(con, K::Start); tap(con, k); });
        for (K k : {K::Right, K::X, K::Y, K::L1, K::R1, K::B})
            attempt(std::string("L2 held, ") + (k == K::B ? "SELECT + " : "") + gamepad_key_name(k), [&](console::Console& con) {
                hold(con, K::L2, true);
                now += 400; con.tick(now);
                redraw(con);
                if (k == K::B) { tap(con, K::Right); hold(con, K::Select, true); tap(con, K::B); hold(con, K::Select, false); }
                else tap(con, k);
                hold(con, K::L2, false);
            });
        for (bool shift : {false, true})
            attempt(shift ? "LIVE SELECT + L2 held + LEFT" : "LIVE L2 held + LEFT", [&](console::Console& con) {
                tap(con, K::Start);
                if (shift) hold(con, K::Select, true);
                hold(con, K::L2, true); tap(con, K::Left); hold(con, K::L2, false);
                if (shift) hold(con, K::Select, false);
            });
        for (int8_t cell = 0; cell < 16; ++cell) {
            if (!((row.cells_drawn >> cell) & 1)) continue;
            const std::string name = "cell " + std::to_string(cell + 1);
            attempt(name + " A", [&](console::Console& con) { con.set_cell(cell, now); tap(con, K::A); });
            attempt(name + " SELECT + A", [&](console::Console& con) { con.set_cell(cell, now); hold(con, K::Select, true); tap(con, K::A); hold(con, K::Select, false); });
            attempt(name + " SELECT + B", [&](console::Console& con) { con.set_cell(cell, now); hold(con, K::Select, true); tap(con, K::B); hold(con, K::Select, false); });
        }
        shell.console(now, [&](Context& c) { // the sheet away again for the next state
            c.ui.ask = UiState::Ask::None; c.ui.exit_open = false; c.ui.history = false; c.ui.colour_sheet = false;
            if (c.ui.name.open()) c.cancel_name();
        });
        // What no try reached.
        std::string missed;
        unsigned reached = 0;
        for (const auto& g : jobs) {
            const std::string name = gesture_name(g);
            distinct.insert(name);
            bool hit = seen.count(g) > 0;
            if (g.what == 1 && g.index == any_pad)
                for (const auto& x : seen) hit |= x.what == 1 && x.held == g.held;
            if (hit) { ++reached; continue; }
            if (const char* how = waived(g)) { ++reached; waived_used.insert(how); continue; }
            distinct_missed.insert(name);
            missed += (missed.empty() ? "" : ", ") + name;
        }
        total += unsigned(jobs.size());
        failures += unsigned(jobs.size()) - reached;
        std::printf("MELODEE_JOBS page=%-14s track=%-5s jobs=%2u reached=%2u%s%s\n", st.name, st.kit ? "kit" : "synth", unsigned(jobs.size()), reached,
                    missed.empty() ? "" : " missed: ", missed.c_str());
        if (std::getenv("MELODEE_JOBS_VIA"))
            for (const auto& g : jobs) if (seen.count(g)) std::printf("MELODEE_JOBS   %-34s via %s\n", gesture_name(g).c_str(), via[g].c_str());
    }
    std::printf("MELODEE_JOBS pages=%u jobs=%u distinct=%zu missed=%u distinct_missed=%zu\n", pages, total, distinct.size(), failures, distinct_missed.size());
    for (const auto& how : waived_used) std::printf("MELODEE_JOBS waived %s\n", how.c_str());
    for (const auto& name : distinct_missed) std::printf("MELODEE_JOBS missing %s\n", name.c_str());
    return failures ? 1 : 0;
}

// --melodee-console-check: the console layer's gate on the host (melodee/console/): from Step Edit, every GO place
// reached and left with gamepad keys alone (Menu, the D-pad, A, then B), and the card in hand turned by the right
// stick circled. Prints a row a place; fails when one is not reached or not left.
int console_check() {
    EngineHost host;
    Shell shell(host);
    board_project(shell);
    console::Console con(shell);
    uint32_t now = 1000;
    auto settle = [&] { now += 40; con.tick(now); };
    auto press = [&](GamepadKey k) { con.gamepad(gamepad_key(k, true), now); settle(); con.gamepad(gamepad_key(k, false), now); settle(); };
    auto& ui = shell.ui();
    unsigned failures = 0, reached = 0;
    const auto& places = menu_places();
    // Home: Step Edit, as the Brick starts (D7).
    shell.console(now, [](Context& c) { c.open(PageId::StepEdit); });
    for (unsigned tile = 0; tile < 16; ++tile) {
        if (!menu_tile_shown(ui, tile)) continue;
        if (tile == 2 || tile == 3) // RECORD and CHOP are a kit's: a kit track whose last pad has a sample, picked with L2 / R2
            for (unsigned n = 0; n < track_count && !(shell.context().track().engine == EngineKind::Sampler
                                                      && shell.context().track().pads[shell.context().track().last_pad % sampler_pads].used()); ++n)
                press(GamepadKey::R2);
        if (places[tile].page == ui.page) shell.console(now, [](Context& c) { c.open(PageId::Stage); }); // reached from elsewhere
        const PageId from = ui.page;
        press(GamepadKey::Menu);
        bool ok = ui.menu == menu_go_view;
        // Walk the D-pad to the tile: rows first (pads 13-16 on top), then across.
        auto reading = [](unsigned t) { return int(3 - (t % 16) / 4) * 4 + int(t % 4); };
        for (int step = 0; ok && step < 12 && ui.menu_tile != tile; ++step) {
            const int at = reading(ui.menu_tile), want = reading(tile);
            if (at / 4 != want / 4) press(want / 4 < at / 4 ? GamepadKey::Up : GamepadKey::Down);
            else press(want % 4 < at % 4 ? GamepadKey::Left : GamepadKey::Right);
        }
        ok = ok && ui.menu_tile == tile;
        press(GamepadKey::A);
        const PageId there = ui.page;
        const bool learn = tile == 15;
        const bool arrived = ok && (learn ? ui.menu == menu_learn_view : !ui.menu && (there != from || places[tile].page == from || ui.ask != UiState::Ask::None));
        // Leave: B until the place is gone (a sheet first, then the page).
        unsigned backs = 0;
        while (backs < 4 && (learn || there != PageId::StepEdit) && (learn ? ui.menu != menu_closed : (ui.page == there && there != from))) {
            press(GamepadKey::B);
            ++backs;
        }
        if (there == PageId::StepEdit && !learn) { // the home: B stays; Places leaves it, to STAGE (pad 1)
            press(GamepadKey::Menu);
            for (int step = 0; step < 8 && ui.menu_tile != 0; ++step) press(ui.menu_tile / 4 ? GamepadKey::Down : GamepadKey::Left);
            press(GamepadKey::A);
        }
        const bool left = learn ? ui.menu == menu_closed : ui.page != there && !ui.menu;
        std::printf("MELODEE_CONSOLE place=%-10s reached=%s page=%s left=%s backs=%u now=%s\n", places[tile].name, arrived ? "yes" : "NO",
                    learn ? "LEARN" : usage_page_name(there), left ? "yes" : "NO", backs, usage_page_name(ui.page));
        if (!arrived || !left) ++failures;
        else ++reached;
        // Back to the home for the next place.
        if (ui.page != PageId::StepEdit) shell.console(now, [](Context& c) { c.ui.menu = menu_closed; c.open(PageId::StepEdit); });
    }
    // The card in hand: a quarter turn of the right stick, clockwise, raises card 1 on Stage.
    shell.console(now, [](Context& c) { c.open(PageId::Stage); });
    unsigned card = 0;
    Binding before {};
    for (; card < 3; ++card) { before = shell.console_card(card, false); if (before.bound() && before.value < before.max) break; }
    if (card < 3) {
        for (unsigned n = 0; n < card; ++n) press(GamepadKey::R3);
        for (int step = 0; step <= 16; ++step) { // from up round to the right: a quarter turn
            const double a = 3.14159265358979 / 2 - step * (3.14159265358979 / 2) / 16;
            con.gamepad(gamepad_stick(GamepadStick::Right, float(std::cos(a)), float(std::sin(a))), now);
            settle();
        }
        con.gamepad(gamepad_stick(GamepadStick::Right, 0, 0), now);
        const Binding after = shell.console_card(card, false);
        const bool turned = after.value > before.value;
        std::printf("MELODEE_CONSOLE card=%u from=%d to=%d range=%d..%d turned=%s\n", card + 1, before.value, after.value, before.min,
                    before.max, turned ? "yes" : "NO");
        if (!turned) ++failures;
    }
    // Phase 2, step sequencing (console/profiles.cpp), each frame drawn so the console sees the soft row and cells.
    const DisplayCanvas canvas = DisplayCanvas::fit(1024, 768);
    juce::Image image(juce::Image::ARGB, canvas.width, canvas.height, true);
    auto snapshot = std::make_unique<Snapshot>();
    console::Frame frame;
    auto draw_frame = [&] {
        shell.snapshot(*snapshot, now);
        juce::Graphics g(image);
        auto v = con.view();
        v.used = true;
        con.soft_row(frame.draw(g, canvas, *snapshot, v, {}, [&](juce::Graphics& page) { draw(page, *snapshot); }, true, false));
    };
    auto key = [&](GamepadKey k) { press(k); draw_frame(); };
    auto hold = [&](GamepadKey k, bool down) { con.gamepad(gamepad_key(k, down), now); settle(); draw_frame(); };
    auto check = [&](bool ok, const char* what) { std::printf("MELODEE_CONSOLE step %-34s %s\n", what, ok ? "yes" : "NO"); if (!ok) ++failures; };
    // Home on a kit with a sound on its first pads, Step Edit in STEPS.
    for (unsigned n = 0; n < track_count && !(shell.context().track().engine == EngineKind::Sampler && shell.context().track().pads[0].used()
                                               && shell.context().track().pads[1].used()); ++n)
        shell.console(now, [](Context& c) { c.select_track((c.ui.track + 1) % track_count); });
    shell.console(now, [](Context& c) {
        c.ui.menu = menu_closed; c.open(PageId::StepEdit); c.ui.set_step_pads(true); c.ui.step_cursor = 0;
        auto& t = c.track(); t.last_pad = 0; t.bank = 0; t.last_note = uint8_t(sampler_first_note);
        c.edit_pattern(c.ui.track, t.pattern, "Clear", [&] { c.pattern().events.clear(); });
        c.sync_pattern(c.ui.track, t.pattern);
    });
    draw_frame();
    auto lane_on = [&](unsigned st, unsigned pad) { return step_velocity(shell.context().pattern(), st, int(sampler_first_note + pad)) > 0; };
    key(GamepadKey::A);
    check(lane_on(0, 0), "A sets step 1 (A01)");
    key(GamepadKey::Right); key(GamepadKey::Right); key(GamepadKey::A);
    check(lane_on(2, 0) && ui.step_cursor == 2, "right, right, A sets step 3");
    key(GamepadKey::A);
    check(!lane_on(2, 0), "A again clears it");
    key(GamepadKey::Down);
    const unsigned lane2 = shell.context().track().last_pad;
    check(lane2 > 0, "down: the next pad with a sound");
    key(GamepadKey::A);
    check(lane_on(2, lane2) && !lane_on(2, 0), "A sets that lane alone");
    hold(GamepadKey::Select, true); key(GamepadKey::A); hold(GamepadKey::Select, false);
    check(con.view().clip, "Select + A copies the step");
    key(GamepadKey::Right); key(GamepadKey::A);
    check(lane_on(3, lane2), "A pastes it on step 4");
    key(GamepadKey::B);
    check(!con.view().clip && ui.page == PageId::StepEdit, "B lets the copy go, stays");
    hold(GamepadKey::Select, true); key(GamepadKey::B); hold(GamepadKey::Select, false);
    check(!lane_on(3, lane2), "Select + B clears step 4");
    key(GamepadKey::Left);
    { // A held + right: the held step's note longer
        hold(GamepadKey::A, true);
        const int before = selected_event(shell.context().pattern(), ui) >= 0 ? int(shell.context().pattern().events[size_t(selected_event(shell.context().pattern(), ui))].length) : -1;
        press(GamepadKey::Right);
        const int e = selected_event(shell.context().pattern(), ui);
        const int after = e >= 0 ? int(shell.context().pattern().events[size_t(e)].length) : -1;
        hold(GamepadKey::A, false);
        check(before > 0 && after > before && lane_on(2, lane2), "A held + right: longer, kept");
    }
    { // A held + the right stick: the card's lane locked on that step (Melodee's held step)
        const size_t locks = shell.context().pattern().motion.size();
        hold(GamepadKey::A, true);
        for (int step = 0; step <= 8; ++step) {
            const double a = 3.14159265358979 / 2 - step * (3.14159265358979 / 2) / 8;
            con.gamepad(gamepad_stick(GamepadStick::Right, float(std::cos(a)), float(std::sin(a))), now);
            settle();
        }
        con.gamepad(gamepad_stick(GamepadStick::Right, 0, 0), now);
        hold(GamepadKey::A, false);
        check(shell.context().pattern().motion.size() > locks && lane_on(2, lane2), "A held + right stick: a lock, kept");
    }
    { // L1 / R1: the card sets (B1's cycle)
        const unsigned sets = ui.step_cards;
        key(GamepadKey::R1);
        check(ui.step_cards != sets, "R1: the next card set");
        key(GamepadKey::L1);
        check(ui.step_cards == sets, "L1: back");
    }
    { // Roll: A writes a note at the cursor
        shell.console(now, [](Context& c) { c.open(PageId::Roll); });
        draw_frame();
        const size_t notes = shell.context().pattern().events.size();
        for (int n = 0; n < 32 && roll_focus(shell.context().pattern(), ui, roll_lane(shell.context().track())) >= 0; ++n) key(GamepadKey::Right);
        key(GamepadKey::A);
        check(shell.context().pattern().events.size() == notes + 1, "Roll: A writes a note");
        key(GamepadKey::A);
        check(ui.sheet_open, "Roll: A on it, its sheet");
        key(GamepadKey::B);
        check(!ui.sheet_open && ui.page == PageId::Roll, "Roll: B closes the sheet");
    }
    { // Patterns: the cursor over the cells, A launches
        shell.console(now, [](Context& c) { c.open(PageId::Patterns); });
        draw_frame();
        key(GamepadKey::Right);
        const int cell = con.view().cell;
        check(cell >= 0, "Patterns: right moves the cell cursor");
        key(GamepadKey::A);
        check(cell >= 0 && shell.context().track().pattern == ui.pad_pattern(unsigned(cell)), "Patterns: A launches that pattern");
    }
    { // L2 held: the sixteen tracks; right, let go: the track after
        shell.console(now, [](Context& c) { c.open(PageId::StepEdit); c.select_track(5); });
        draw_frame();
        con.gamepad(gamepad_key(GamepadKey::L2, true), now); // the track before at once, then held
        for (int n = 0; n < 12; ++n) settle();
        draw_frame();
        const bool grid = con.view().grid;
        const unsigned during = ui.track;
        key(GamepadKey::Right);
        const int cell = con.view().cell;
        hold(GamepadKey::L2, false);
        std::printf("MELODEE_CONSOLE grid=%d track_during=%u cell=%d track=%u pad_bank=%d\n", int(grid), during, cell, ui.track, int(ui.pad_bank));
        check(grid && ui.track == 5 && !con.view().grid, "L2 held: track 5, 4, right, pick 5");
    }
    // Phase 3, everything else (console/profiles.cpp, actions.cpp, words.cpp).
    { // L3: the map over the page, B closes it
        key(GamepadKey::L3);
        const bool open = con.view().help;
        key(GamepadKey::B);
        check(open && !con.view().help && ui.page == PageId::StepEdit, "L3: the map, B closes it");
    }
    { // The Name sheet's keyboard: right right A types C, down A types M, B deletes it, Select ABC, X saves
        shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open_name(NameTarget::Sound, "", 16, false); });
        draw_frame();
        key(GamepadKey::Right); key(GamepadKey::Right); key(GamepadKey::A);
        key(GamepadKey::Down); key(GamepadKey::A);
        const std::string typed = ui.name.text;
        key(GamepadKey::B);
        const std::string deleted = ui.name.text;
        key(GamepadKey::Select);
        const bool capitals = ui.name.letter_case == LetterCase::Capitals;
        key(GamepadKey::A);
        const std::string small = ui.name.text;
        key(GamepadKey::X);
        check(typed == "Cm" && deleted == "C" && capitals && small == "CM" && !ui.name.open(), "Name: keys type, B deletes, Select ABC, X saves");
        shell.console(now, [](Context& c) { c.open_name(NameTarget::Sound, "KICK", 16, false); });
        con.gamepad(gamepad_key(GamepadKey::B, true), now);
        for (int n = 0; n < 20; ++n) settle();
        con.gamepad(gamepad_key(GamepadKey::B, false), now); settle();
        check(!ui.name.open(), "Name: B held cancels");
    }
    { // The same sheet on an MPC's pads (shell/t9.h): a word a tap a letter, and the light thread's holds
        SurfaceLights lights;
        auto lit = [&] { shell.lights(lights, now); };
        auto pad = [&](unsigned n, bool down) { SurfaceEvent e; e.pad = int(n); e.midi.status = uint8_t(down ? 0x90 : 0x80); e.midi.key = uint8_t(n); e.midi.value = down ? 100 : 0; shell.surface(e, now); now += 20; lit(); };
        auto type = [&](std::initializer_list<unsigned> pads) { for (unsigned n : pads) { pad(n, true); pad(n, false); } };
        shell.console(now, [](Context& c) { c.open(PageId::Stage); c.open_name(NameTarget::Sound, "", 16, false); });
        type({14, 4, 5, 10, 1}); // 3 7 8 6 0
        check(std::string(ui.name.text) == "Drum ", "Name: 3 7 8 6 0 on the pads types Drum");
        pad(13, true); now += NameTyper::hold_ms; lit();
        const bool held = std::string(ui.name.text) == "Drum 2";
        pad(13, false);
        check(held && std::string(ui.name.text) == "Drum 2", "Name: a key held types its digit");
        shell.console(now, [](Context& c) { c.finish_name(); });
        const std::string kept = ui.settings.name_words.data(); // after the words of the name saved above
        std::printf("MELODEE_CONSOLE name_words=%s\n", kept.c_str());
        check(kept.size() >= 4 && !kept.compare(kept.size() - 4, 4, "DRUM"), "Name: the words of a kept name go in the settings, last");
    }
    { // The fader in R3's cycle, turned by the right stick: the mixer's channel level
        shell.console(now, [](Context& c) { c.ui.menu = menu_closed; c.open(PageId::Mixer); c.ui.mixer_bank = 0; c.select_track(1); });
        draw_frame();
        for (int n = 0; n < 4 && con.view().card != 3; ++n) key(GamepadKey::R3);
        const Binding before_fader = shell.console_card(3, false);
        for (int step = 0; step <= 16; ++step) {
            const double a = 3.14159265358979 / 2 - step * (3.14159265358979 / 2) / 16;
            con.gamepad(gamepad_stick(GamepadStick::Right, float(std::cos(a)), float(std::sin(a))), now);
            settle();
        }
        con.gamepad(gamepad_stick(GamepadStick::Right, 0, 0), now); settle();
        const Binding after_fader = shell.console_card(3, false);
        check(con.view().card == 3 && before_fader.bound() && after_fader.value != before_fader.value, "Mixer: R3 to the fader, the stick moves it");
        const unsigned bank = ui.mixer_bank;
        key(GamepadKey::Y);
        check(ui.mixer_bank != bank, "Mixer: Y the other channels");
        key(GamepadKey::Y);
        for (int n = 0; n < 4 && con.view().card != 0; ++n) key(GamepadKey::R3);
    }
    { // Stage: L1 held lists its pages, down, let go: that page
        for (unsigned n = 0; n < track_count && shell.context().track().engine != EngineKind::Sampler; ++n)
            shell.console(now, [](Context& c) { c.select_track((c.ui.track + 1) % track_count); });
        shell.console(now, [](Context& c) { c.open(PageId::Stage); stage_go(c.ui, 0, 0); });
        draw_frame();
        con.gamepad(gamepad_key(GamepadKey::R1, true), now);
        for (int n = 0; n < 14; ++n) settle();
        const auto shown = con.view();
        key(GamepadKey::Down);
        const auto picked = con.view();
        hold(GamepadKey::R1, false);
        const auto at = shell.console(now, [](Context& c) { return stage_at(c.ui, c.track(), stage_skip(c.project, c.ui, c.track())); });
        const bool went = picked.tab_at < picked.tab_count && at.group == picked.tab_group[picked.tab_at] && at.sub == picked.tab_sub[picked.tab_at];
        check(shown.tabs && shown.tab_count > 2 && went && !con.view().tabs, "Stage: R1 held lists its pages, let go opens one");
    }
    { // Song: down, the next lane (track)
        shell.console(now, [](Context& c) { c.open(PageId::Song); c.select_track(2); });
        draw_frame();
        key(GamepadKey::Down);
        check(ui.page == PageId::Song && ui.track == 3, "Song: down, the lane after");
    }
    { // The browser: left at its top stays (no CANCEL)
        shell.console(now, [](Context& c) { c.open(PageId::Samples); });
        draw_frame();
        key(GamepadKey::Left);
        check(ui.page == PageId::Samples, "Samples: left at the top stays");
    }
    { // Settings: CONTROLLER in MIDI's place; Right stick's row, right: push and hold
        shell.console(now, [](Context& c) { c.open(PageId::SettingsPage); c.ui.settings_door = 6; c.ui.settings_in = false; });
        draw_frame();
        key(GamepadKey::A);
        const bool in = ui.settings_in && ui.settings_cursor == Settings::StickGesture && ui.page == PageId::SettingsPage;
        key(GamepadKey::Right);
        const bool hold_gesture = ui.settings.stick_gesture == 1 && con.view().gesture == console::Gesture::Hold;
        key(GamepadKey::Left);
        key(GamepadKey::B);
        check(in && hold_gesture && !ui.settings_in && con.view().gesture == console::Gesture::Circle, "Settings: CONTROLLER, its stick row, B to the doors");
    }
    { // Actions: Shift jobs and chords by name; the words on the Brick
        const auto list = shell.console(now, [](Context& c) { c.open(PageId::StepEdit); return console::actions_for(c.project, c.ui, {}); });
        bool capture = false, take = false;
        for (unsigned n = 0; n < list.count; ++n) {
            capture |= std::strcmp(list.items[n].name.data(), "CAPTURE") == 0;
            take |= std::strcmp(list.items[n].name.data(), "NEW TAKE") == 0;
        }
        check(capture && take, "Actions: CAPTURE and NEW TAKE");
        check(console::brick_words("Push loads a kit") == "A loads a kit" && console::brick_words("Shift + Minus brings them back") == "Select + left brings them back"
                  && console::brick_words("Pushed") == "Pushed", "Words: Push is A, Shift + Minus is Select + left");
    }
    std::printf("MELODEE_CONSOLE places=%u failures=%u\n", reached, failures);
    return failures ? 1 : 0;
}

} // namespace

std::optional<int> run_tool(int argc, char** argv) {
    // A companion screen's process (sdk/sample-plugin-sdk, sample_host/companion_host.h), started by Melodee itself:
    // first, before anything else. It also loads screens built against Melodee's earlier header (plugin/screen_ids.h).
    if (argc == 2 && (!std::strcmp(argv[1], sample_host::companion_helper_arg) || !std::strcmp(argv[1], "--melodee-companion-helper"))) {
        static const char* const earlier[] {legacy_screen::companion_entry, nullptr};
        return sample_host::companion_helper_main(earlier);
    }
    if (argc >= 2 && !std::strcmp(argv[1], "--melodee-monkey")) { // [SEED COUNT MOVES], build.sh's: 1 12 3000
        auto arg = [&](int n, unsigned fallback) { return argc > n ? unsigned(std::strtoul(argv[n], nullptr, 10)) : fallback; };
        return monkey(arg(2, 1), arg(3, 12), arg(4, 3000));
    }
    if (argc >= 3 && !std::strcmp(argv[1], "--melodee-move-preview")) {
        std::vector<std::string> names(argv + 3, argv + argc);
        return move_preview(argv[2], names);
    }
    if (argc >= 3 && !std::strcmp(argv[1], "--melodee-preview")) {
        std::vector<std::string> names(argv + 3, argv + argc);
        return preview(argv[2], names);
    }
    // --self-test is what device.py and the SD boot run before stopping the stock app.
    if (argc == 3 && (!std::strcmp(argv[1], "--melodee-sound") || !std::strcmp(argv[1], "--self-test"))) return sound(argv[2]);
    if (argc == 3 && !std::strcmp(argv[1], "--mpc-import")) return mpc_import(argv[2]);
    if (argc >= 5 && !std::strcmp(argv[1], "--mpc3-export")) return project_export(false, argv[2], argv[3], argv[4], argc - 5, argv + 5); // IN FOLDER NAME [CHANGE...]
    if (argc >= 5 && !std::strcmp(argv[1], "--live-export")) return project_export(true, argv[2], argv[3], argv[4], argc - 5, argv + 5);  // the same, a Live Set
    if (argc == 3 && !std::strcmp(argv[1], "--instrument-read")) return instrument_read(argv[2]);
    if (argc == 4 && !std::strcmp(argv[1], "--mpc-track")) { // a keygroup program as MPC 3's track file, as the auto sampler writes it
        const auto error = write_mpc3_track(argv[2], argv[3]);
        std::printf("%s\n", error.empty() ? "written" : ("error=" + error).c_str());
        return error.empty() ? 0 : 1;
    }
    if (argc == 4 && !std::strcmp(argv[1], "--mpc-install")) { // an expansion into DIR/<its title>, as Push on one does
        ExpansionInstall install;
        auto error = install.open(argv[2], argv[3]);
        while (error.empty() && install.step(error)) {}
        std::printf("%s folder=%s files=%u/%u\n", error.empty() ? "installed" : ("error=" + error).c_str(), install.folder().c_str(), install.done(), install.total());
        return error.empty() ? 0 : 1;
    }
    if (argc == 3 && !std::strcmp(argv[1], "--melodee-boot")) return boot_frames(argv[2]);
    if (argc >= 4 && !std::strcmp(argv[1], "--melodee-plugin-screen")) // PLUGIN (.clap or VST2 .so) DIR [STEP...]
        return plugin_screen(argv[2], argv[3], std::vector<std::string>(argv + 4, argv + argc));
    // Companion screens (sdk/sample-plugin-sdk/include/sample_companion.h): the plug-in with a package's screen, as the MPC
    // draws it; the plug-in's parameters for writing screen.json; a package checked against the plug-in.
    if (argc >= 5 && !std::strcmp(argv[1], "--melodee-companion-screen")) // PLUGIN PACKAGE DIR [STEP...]
        return plugin_screen(argv[2], argv[4], std::vector<std::string>(argv + 5, argv + argc), argv[3]);
    if (argc == 3 && !std::strcmp(argv[1], "--melodee-plugin-params")) return plugin_params(argv[2]);
    if (argc == 4 && !std::strcmp(argv[1], "--melodee-companion-check")) return companion_check(argv[2], argv[3]);
    if (argc == 4 && !std::strcmp(argv[1], "--melodee-companion-pair")) return companion_pair(argv[2], argv[3]);   // PLUGIN PACKAGE
    if ((argc == 4 || argc == 5) && !std::strcmp(argv[1], "--melodee-companion-render"))                             // PLUGIN OUT [PACKAGE]
        return companion_render(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    if (argc == 2 && !std::strcmp(argv[1], "--melodee-console-check")) return console_check();
    if (argc == 2 && !std::strcmp(argv[1], "--melodee-console-jobs")) return console_jobs();
    if (argc == 2 && !std::strcmp(argv[1], "--melodee-move-jobs")) return move_jobs();
    if (argc == 2 && !std::strcmp(argv[1], "--melodee-record-notes")) return record_notes_check();
    if (argc == 4 && !std::strcmp(argv[1], "--melodee-get-more")) return get_more_check(argv[2], argv[3]);
    if (argc == 6 && !std::strcmp(argv[1], "--melodee-store")) return store_check(argv[2], argv[3], argv[4], argv[5]);
    if (argc >= 4 && argc <= 6 && !std::strcmp(argv[1], "--melodee-schwung-nav"))
        return schwung_nav_check(argv[2], argv[3], argc >= 5 ? argv[4] : "", argc == 6 ? argv[5] : "");
    if (argc == 3 && !std::strcmp(argv[1], "--melodee-plugin-open")) return plugin_open(argv[2]);
    if (argc == 4 && !std::strcmp(argv[1], "--melodee-test-project")) return test_project(argv[2], argv[3]);
    if (argc >= 2 && !std::strcmp(argv[1], "--melodee-dsp-bench")) return dsp_bench(argc, argv);
    if (argc >= 2 && !std::strcmp(argv[1], "--melodee-print-spike")) return print_spike(argc, argv);
    if (argc >= 3 && !std::strcmp(argv[1], "--melodee-bench")) {
        std::vector<std::string> names(argv + 3, argv + argc);
        return bench(unsigned(std::max(1, std::atoi(argv[2]))), names);
    }
    return std::nullopt;
}

} // namespace melodee
