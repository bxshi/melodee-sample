// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Move's own lights (melodee/move/move_lights.h), as melodee-move's own app lit them (its src/app/
// melodee_app.cpp lights() and its screens'), from melodee-sample's shell.
#include "melodee/move/move_lights.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/scales.h"
#include "melodee/move/pad_layout.h"
#include "melodee/shell/context.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/session_grid.h"
#include "melodee/shell/spare_bar.h"
#include "melodee/shell/step_lane.h"
#include "melodee/ui/shades.h"
#include <algorithm>

namespace melodee::move {

using namespace bindings;
using MB = move_surface::Button;
namespace sh = shades;

namespace {

// A track's colour (the one it shows, issue 69) at `level` of itself.
MoveRgb track_colour(unsigned t, float level = 1.0f) { return MoveRgb::of(ui::track_shades[ui::track_slot(t)][0], level); }
MoveRgb loop_colour(unsigned l, float level = 1.0f) { return MoveRgb::of(ui::loop_shades[l % 4][0], level); }
bool blink(uint32_t now, uint32_t ms) { return (now / ms) % 2 == 0; }

// Whether `control` used now (pressed, or tapped) has a job that is done here.
bool has_job(const LightScene& s, Control control, int index = 0, uint16_t held = held::none) {
    Use u;
    u.control = control; u.index = index; u.held = held;
    for (Gesture g : {Gesture::Press, Gesture::Tap, Gesture::Hold}) {
        u.gesture = g;
        if (const auto* row = find(s.where, u); row && row->status == Status::Done && row->job != Job::Nothing) return true;
    }
    return false;
}
const Binding* shift_step_row(const LightScene& s, unsigned step) {
    Use u;
    u.control = Control::Step; u.index = int(step); u.held = held::shift;
    for (Gesture g : {Gesture::Press, Gesture::Tap}) {
        u.gesture = g;
        if (const auto* row = find(s.where, u); row && row->status == Status::Done && row->job != Job::Nothing) return row;
    }
    return nullptr;
}
// A Shift + step switch that is on now: the metronome, Full Velocity, 16 Pitches, Repeat (or the arp).
bool shift_job_on(const LightScene& s, Job job) {
    const auto& c = s.c;
    const auto& t = c.project.tracks[c.ui.track % track_count];
    switch (job) {
    case Job::Metronome: return c.ui.settings.click;
    case Job::FullVelocity: return c.ui.settings.full_level();
    case Job::SixteenPitches: return c.ui.pitches;
    case Job::Repeat: return t.repeat || t.arp;
    default: return false;
    }
}
bool shift_switch(Job job) { return job == Job::Metronome || job == Job::FullVelocity || job == Job::SixteenPitches || job == Job::Repeat; }
// A Shift + step place that is open now: the projects, Setup, Workflow, the Mixer's round, Tempo (or its swing), Keys,
// the Looper, Song.
bool shift_place_open(const LightScene& s, Job job) {
    const auto& ui = s.c.ui;
    const PageId p = ui.page;
    switch (job) {
    case Job::Projects: return p == PageId::Overview;
    case Job::Setup: return p == PageId::SettingsPage || p == PageId::System || p == PageId::MidiConfig;
    case Job::Workflow: return p == PageId::Workflow;
    case Job::Mixer: return p == PageId::Mixer || p == PageId::KnobFx || p == PageId::Punch || p == PageId::FlexBeat;
    case Job::Tempo: return p == PageId::Tempo && !ui.tempo_swing;
    case Job::Groove: return p == PageId::Tempo && ui.tempo_swing;
    case Job::KeysAndScales: return p == PageId::Keys;
    case Job::Looper: return p == PageId::Looper;
    case Job::Song: return p == PageId::Song;
    default: return false;
    }
}
// A step's light with Shift held: a switch bright while on, dim off; a place dim, bright while open; the pattern's
// actions (14-16) in the track's colour.
MoveRgb shift_step_light(const LightScene& s, Job job) {
    if (job == Job::NewPattern || job == Job::DoubleLoop || job == Job::Quantize) return track_colour(s.c.ui.track % track_count);
    if (shift_switch(job)) return shift_job_on(s, job) ? sh::white : sh::light_grey;
    return shift_place_open(s, job) ? sh::white : sh::light_grey;
}

// ---------------------------------------------------------------- pads

// A kit's 32: two banks side by side (the bank in view on the left), each pad dim in its colour, bright while it
// sounds, white while held, the last one bright in its colour, a muted one dark grey, an empty one off.
MoveRgb kit_pad_light(const LightScene& s, unsigned physical, uint32_t sounding_pads) {
    const auto& c = s.c;
    const auto& t = c.project.tracks[c.ui.track % track_count];
    const unsigned shell = kit_pad(uint8_t(physical));
    const unsigned kit = view_kit_pad(t, c.ui, shell);
    const auto& sound = t.pads[kit % sampler_pads];
    const bool held = s.sounding && (*s.sounding)[physical] != 0;
    if (!sound.used()) return held ? sh::dark_grey : sh::off;
    if (t.pad_muted(kit)) return held ? sh::light_grey : sh::dark_grey;
    if (held) return sh::white;
    const uint32_t own = sound.colour ? sound.colour : ui::track_shades[ui::track_slot(c.ui.track)][0];
    if (sounding_pads >> (shell % 32) & 1) return MoveRgb::of(own);
    if (t.last_pad == kit) return MoveRgb::of(own); // the one in hand (Stage's subject): bright in its colour
    return MoveRgb::of(own, sh::dim);
}

// A note track's (or 16 Pitches' right 16): the key's roots in the track's colour, its other notes light grey, the
// rest dark; held white.
MoveRgb key_light(const Project& project, unsigned t, int key, bool root, bool held) {
    if (held) return sh::white;
    if (root) return track_colour(t);
    std::array<uint8_t, 12> degrees {};
    const unsigned count = scale_degrees(project.scale, degrees);
    const int from_root = ((key - int(project.root)) % 12 + 12) % 12;
    for (unsigned n = 0; n < count; ++n)
        if (degrees[n] == from_root) return sh::light_grey;
    return sh::dark_grey;
}

MoveRgb note_pad_light(const LightScene& s, unsigned physical) {
    const auto& c = s.c;
    const unsigned t = c.ui.track % track_count;
    const auto& track = c.project.tracks[t];
    const bool held = s.sounding && (*s.sounding)[physical] != 0;
    if (!track.used()) return held ? sh::dark_grey : sh::off;
    const unsigned pad = kit_pad(uint8_t(physical));
    if (track.levels || track.layout == melodee::PadLayout::Levels || track.layout == melodee::PadLayout::Prog || drum_pads(track))
        return held ? sh::white : track_colour(t, sh::dim);
    const auto note = shifted_pad_note(c.project, track, pad, c.ui.pad_shift);
    if (track.layout == melodee::PadLayout::Scale || track.layout == melodee::PadLayout::Chords) return held ? sh::white : note.root ? track_colour(t) : sh::light_grey;
    return key_light(c.project, t, note.key, note.root, held);
}

// 16 Pitches' right 16: the last pad up the key from its root (the root on pad 17 and each octave).
MoveRgb pitch_pad_light(const LightScene& s, unsigned physical) {
    const auto& c = s.c;
    const bool held = s.sounding && (*s.sounding)[physical] != 0;
    const unsigned n = kit_pad(uint8_t(physical)) - 16;
    std::array<uint8_t, 12> degrees {};
    const unsigned count = std::max(1u, scale_degrees(c.project.scale, degrees));
    return held ? sh::white : n % count == 0 ? track_colour(c.ui.track) : sh::light_grey;
}

// Session's grid: the bank's four tracks a row, eight patterns a column. Patterns with notes dim in the track's
// colour, the one playing bright, one waiting to start pulsing green, the one in hand pulsing white.
MoveRgb session_light(const LightScene& s, unsigned physical) {
    const auto& c = s.c;
    const unsigned row = row_from_top(int(physical)), column = column_of(int(physical));
    const unsigned t = session_track(c.ui, row) % track_count, p = session_pattern(c.ui, column) % pattern_count;
    const bool notes = !c.patterns.at[t][p].empty();
    const bool playing = c.host.playing() && c.host.pattern_of(t) == p && c.host.position_of(t) >= 0;
    const bool in_hand = c.project.tracks[t].pattern == p;
    const bool pulse = blink(s.now, 250);
    if (t == c.ui.track % track_count && in_hand && pulse) return sh::white;
    if (in_hand && c.host.playing() && !playing) return pulse ? sh::green : sh::off; // waiting for its bar
    if (!notes) return in_hand ? sh::dark_grey : sh::off;
    return playing ? track_colour(t) : track_colour(t, sh::dim);
}

void pads(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    const auto& ui = c.ui;
    const auto& t = c.project.tracks[ui.track % track_count];
    if (s.where.screen == Screen::Typing) { // the keyboard
        for (unsigned at = 0; at < move_surface::pads; ++at) {
            const char key = typing_key(uint8_t(at), pad_layout());
            out.pad(at, key == '\b' ? sh::red : key == ' ' ? sh::azure : key >= 'a' && key <= 'z' ? sh::light_grey : sh::dark_grey);
        }
        return;
    }
    if (ui.exit_open || ui.ask != UiState::Ask::None || ui.menu) { // a sheet over the page: the pads do nothing
        for (unsigned at = 0; at < move_surface::pads; ++at) out.pad(at, sh::off);
        return;
    }
    // The sounds starting now on the selected track: a kit pad flares while its voice is young.
    uint32_t sounding_pads = 0;
    if (t.engine == EngineKind::Sampler) {
        for (unsigned at = 0; at < move_surface::pads; ++at)
            if (s.sounding && (*s.sounding)[at]) sounding_pads |= 1u << (unsigned((*s.sounding)[at] - 1) % 32);
    }
    // A module's pages, and a note track's browser, have no pad rows of their own: the pads play Play's
    // (bindings::under()), all 32, so they light as Play's, not as the MPC's sixteen.
    const bool kit = t.engine == EngineKind::Sampler && !t.levels;
    const bool plays_as_play = s.where.screen == Screen::Canvas || (s.where.screen == Screen::Browser && !kit);
    const bool play_screen = s.where.screen == Screen::Play || s.where.screen == Screen::Loop || s.where.screen == Screen::Tracks || plays_as_play;
    for (unsigned at = 0; at < move_surface::pads; ++at) {
        MoveRgb shown = sh::off;
        const unsigned shell = kit_pad(uint8_t(at));
        if (s.where.screen == Screen::Session) shown = session_light(s, at);
        else if (play_screen && t.engine == EngineKind::Sampler && !t.levels) shown = ui.pitches && shell >= 16 ? pitch_pad_light(s, at) : kit_pad_light(s, at, sounding_pads);
        else if (play_screen) shown = note_pad_light(s, at);
        else if (shell < 16 && s.mpc_pads) { // a page that keeps the MPC's sixteen (the Looper's rows, Chop, Pad FX, Song, PRINT...): as the MPC lights them
            const Rgb m = (*s.mpc_pads)[shell];
            shown = {uint8_t(std::min(255, m.r * 2)), uint8_t(std::min(255, m.g * 2)), uint8_t(std::min(255, m.b * 2))};
        }
        out.pad(at, shown);
    }
}

// ---------------------------------------------------------------- steps

// The sixteen tracks on the steps (a track button held, the Mixer): each its colour, the selected one white, a
// muted one grey, a soloed one blue, an empty one dark.
void track_steps(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    for (unsigned t = 0; t < track_count && t < move_surface::steps; ++t) {
        const auto& track = c.project.tracks[t];
        out.step(t, !track.used() ? (t == c.ui.track ? sh::dark_grey : sh::off) : t == c.ui.track ? sh::white : track.mix.solo ? sh::blue
                    : c.track_muted(t) ? sh::dark_grey : track_colour(t, sh::dim));
    }
}

// The Mixer's submixes on steps 1-8 (its second half): the one in hand white, a soloed one blue, a muted one dark
// grey, one a track plays into light grey, the rest dim; 9-16 off.
void sub_steps(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    const unsigned picked = mixer_strip(c.ui);
    for (unsigned n = 0; n < move_surface::steps; ++n) {
        if (n >= sub_count) { out.step(n, sh::off); continue; }
        const auto& mix = c.project.subs[n].mix;
        bool fed = false;
        for (unsigned t = 0; t < track_count && !fed; ++t) fed = c.project.tracks[t].used() && c.project.tracks[t].mix.out == out_sub(n);
        out.step(n, picked == strip_sub(n) ? sh::white : mix.solo ? sh::blue : mix.mute ? sh::dark_grey : fed ? sh::light_grey
                    : MoveRgb::of(0xffffff, sh::dark));
    }
}

// Play's steps: the bar in view of the selected pattern (a kit: the last pad's lane). White with notes, the track's
// colour dim where empty, dark grey past the pattern's end, the playhead green, a step held white.
void play_steps(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    const auto& ui = c.ui;
    const unsigned t = ui.track % track_count;
    const auto& track = c.project.tracks[t];
    const auto& p = c.patterns.at[t][track.pattern % pattern_count];
    const unsigned bar = ui.loop_mode ? ui.loop_bar : edit_caret(ui, p) / bar_steps;
    const int lane = steps_lane(track);
    const int position = c.host.playing() && c.host.pattern_of(t) == track.pattern ? c.host.position_of(t) : -1;
    const int playing_step = position >= 0 ? position / int(std::max(1u, unsigned(p.q()))) : -1;
    for (unsigned n = 0; n < move_surface::steps; ++n) {
        const unsigned step = bar * bar_steps + n;
        MoveRgb shown = step >= p.steps() ? sh::off : step_velocity(p, step, lane) ? sh::white : track_colour(t, sh::dim);
        if (int(step) == ui.held_step) shown = sh::white;
        if (int(step) == playing_step) shown = sh::green;
        out.step(n, shown);
    }
}

// Loop Mode: the pattern's bars on the steps, the one picked white, the rest in the track's colour, the playhead's
// bar pulsing.
void loop_steps(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    const unsigned t = c.ui.track % track_count;
    const auto& track = c.project.tracks[t];
    const auto& p = c.patterns.at[t][track.pattern % pattern_count];
    const unsigned bars = std::max(1u, (p.steps() + bar_steps - 1) / bar_steps);
    const int position = c.host.playing() && c.host.pattern_of(t) == track.pattern ? c.host.position_of(t) : -1;
    const int playing_bar = position >= 0 ? position / int(std::max(1u, unsigned(p.q()) * bar_steps)) : -1;
    for (unsigned b = 0; b < move_surface::steps; ++b) {
        MoveRgb shown = b >= bars ? sh::off : b == c.ui.loop_bar ? sh::white : track_colour(t);
        if (int(b) == playing_bar && blink(s.now, 200)) shown = track_colour(t, sh::dim);
        out.step(b, shown);
    }
}

void steps(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    for (unsigned n = 0; n < move_surface::steps; ++n) out.step_icon(n, 0);
    // The icons of the metronome and the groove while on, as on the Move.
    for (unsigned n = 0; n < move_surface::steps; ++n)
        if (const auto* row = shift_step_row(s, n); row && ((row->job == Job::Metronome && shift_job_on(s, row->job)) || (row->job == Job::Groove && s.c.project.swing > 50)))
            out.step_icon(n, sh::white_bright);
    if (s.where.screen == Screen::Typing) {
        for (unsigned n = 0; n < move_surface::steps; ++n) out.step(n, n < 10 ? sh::light_grey : sh::dark_grey);
        return;
    }
    if (s.shift && !(s.held & held::track)) { // the steps with a Shift job, and their icons; one that is on bright
        for (unsigned n = 0; n < move_surface::steps; ++n) {
            const auto* row = shift_step_row(s, n);
            out.step(n, !row ? sh::off : shift_step_light(s, row->job));
            out.step_icon(n, row ? sh::white_bright : 0);
        }
        return;
    }
    if (s.held_track < 0 && s.where.screen == Screen::Mixer && c.ui.mixer_bank) { sub_steps(s, out); return; }
    if (s.held_track >= 0 || s.where.screen == Screen::Tracks || s.where.screen == Screen::Mixer) { track_steps(s, out); return; }
    switch (s.where.screen) {
    case Screen::Play: play_steps(s, out); return;
    case Screen::Loop: loop_steps(s, out); return;
    case Screen::Session: { // the eight columns: the selected track's patterns with notes dim, the one in hand bright
        const unsigned t = c.ui.track % track_count;
        for (unsigned n = 0; n < move_surface::steps; ++n) {
            const unsigned p = n < session_columns ? session_pattern(c.ui, n) % pattern_count : pattern_count;
            out.step(n, p >= pattern_count ? sh::off : c.project.tracks[t].pattern == p ? track_colour(t) : !c.patterns.at[t][p].empty() ? track_colour(t, sh::dim) : sh::off);
        }
        return;
    }
    default:
        for (unsigned n = 0; n < move_surface::steps; ++n) out.step(n, sh::off);
    }
}

// ---------------------------------------------------------------- buttons

void buttons(const LightScene& s, MoveLights& out) {
    const auto& c = s.c;
    const auto& ui = c.ui;
    const unsigned t = ui.track % track_count;
    const auto& track = c.project.tracks[t];
    const bool playing = c.host.playing();
    // The track buttons: the bank's four, each its colour, the selected one bright; soloed blue, muted grey, empty dark.
    // On the Looper: L1-L4 in theirs.
    static constexpr MB rows[4] {MB::Row1, MB::Row2, MB::Row3, MB::Row4};
    for (unsigned n = 0; n < 4; ++n) {
        if (s.where.screen == Screen::Looper) {
            out.button(rows[n], ui.loop % loop_tracks == n ? loop_colour(n) : loop_colour(n, sh::dim));
            continue;
        }
        const unsigned at = (ui.track_bank * 4u + n) % track_count;
        const auto& row = c.project.tracks[at];
        const bool selected = at == t;
        out.button(rows[n], !row.used() ? (selected ? sh::dark_grey : sh::off) : row.mix.solo ? sh::blue
                                : c.track_muted(at) ? (selected ? sh::light_grey : sh::dark_grey) : selected ? track_colour(at) : track_colour(at, sh::dim));
    }
    out.button(MB::Play, playing ? sh::green : sh::dark_grey);
    // Rec: flashing through the count-in or while armed, red recording, dim where it can record.
    const bool rec_blink = blink(s.now, 250);
    out.button(MB::Rec, ui.rec_armed || (ui.recording && c.host.count_in()) ? (rec_blink ? sh::red : sh::off) : ui.recording ? sh::red : sh::dark_grey);
    // Sampling: red on its page, pulsing while a take runs; dim where it can record (a kit or an audio track).
    const auto take = c.host.recorder().state();
    const bool taking = take == TakeRecorder::State::Recording;
    out.button(MB::Sample, s.where.screen == Screen::Sampling ? (taking && !blink(s.now, 300) ? MoveRgb::of(0xff0000, sh::dim) : sh::red)
                           : track.engine == EngineKind::Sampler || track.engine == EngineKind::Audio ? sh::dark_grey : sh::off);
    out.button(MB::Capture, c.capture_ring && c.capture_ring->count() ? sh::white_bright : 0);
    // Shift: bright while held, blinking while locked (a double press).
    out.button(MB::Shift, s.shift_locked ? (blink(s.now, 300) ? sh::white_bright : sh::white_dim) : s.shift ? sh::white_bright : sh::white_dim);
    out.button(MB::Mute, c.track_muted(t) || ui.mute_mode() ? sh::white_bright : has_job(s, Control::Mute) ? sh::white_dim : 0);
    out.button(MB::Loop, ui.loop_mode || ui.page == PageId::Looper ? sh::white_bright : has_job(s, Control::Loop) ? sh::white_dim : 0);
    out.button(MB::Menu, s.where.screen == Screen::Session ? sh::white_bright : has_job(s, Control::NoteSession) ? sh::white_dim : 0);
    // The rest lit where they do something here; Copy and Delete bright while held.
    out.button(MB::Copy, s.held & held::copy ? sh::white_bright : has_job(s, Control::Copy) ? sh::white_dim : 0);
    out.button(MB::Delete, s.held & held::del ? sh::white_bright : has_job(s, Control::Delete) ? sh::white_dim : 0);
    out.button(MB::Undo, has_job(s, Control::Undo) && c.edits.size() ? sh::white_dim : 0);
    out.button(MB::Back, has_job(s, Control::Back) ? sh::white_dim : 0);
    // Left / Right on Play itself (no page over it, nothing but Shift held): lit while there is a page of sixteen
    // steps before or after the one in view, dark at the ends, as the steps show it.
    bool left = has_job(s, Control::Left), right = has_job(s, Control::Right);
    if (s.where.screen == Screen::Play && ui.page == PageId::Stage && !(s.held & ~held::shift) && s.held_track < 0) {
        const auto& p = c.patterns.at[t][track.pattern % pattern_count];
        const unsigned pages = (p.steps() + bar_steps - 1) / bar_steps, page = edit_caret(ui, p) / bar_steps;
        left = left && page > 0;
        right = right && page + 1 < pages;
    }
    out.button(MB::Left, left ? sh::white_dim : 0);
    out.button(MB::Right, right ? sh::white_dim : 0);
    out.button(MB::Up, has_job(s, Control::Plus) ? sh::white_dim : 0);
    out.button(MB::Down, has_job(s, Control::Minus) ? sh::white_dim : 0);
    for (unsigned n = 0; n < move_surface::knobs; ++n) out.knob(n, sh::off); // the knobs' rings: none lit yet
}

} // namespace

// A module's own page (Canvas) lights what it lights itself, as Schwung's pages do: the knobs' rings, and the pads
// while its keyboard has them (plugin/plugin_screen.h ScreenLights, through the plug-in's panel).
static void page_lights(const LightScene& s, MoveLights& out) {
    const auto& panel = s.c.ui.plugin_panel;
    if (s.where.screen != Screen::Canvas || !panel.screen || !panel.page_lit) return;
    for (unsigned n = 0; n < move_surface::knobs && n < panel.page_knobs.size(); ++n)
        if (panel.page_knobs[n] != ScreenLights::none) out.knob(n, MoveRgb::of(panel.page_knobs[n]));
    if (!(panel.screen_keys & screen_key_pads)) return;
    for (unsigned n = 0; n < move_surface::pads && n < panel.page_pads.size(); ++n)
        out.pad(n, panel.page_pads[n] == ScreenLights::none ? sh::off : MoveRgb::of(panel.page_pads[n]));
}

void move_lights(const LightScene& s, MoveLights& out) {
    out.pad_fade(s.c.ui.settings.fade_ms());
    pads(s, out);
    steps(s, out);
    buttons(s, out);
    page_lights(s, out);
}

} // namespace melodee::move
