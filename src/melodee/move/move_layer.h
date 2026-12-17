// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/move/bindings.h"
#include "melodee/move/pad_layout.h"
#include "surface/move_lights.h"
#include "surface/move_surface.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

struct SurfaceEvent;

namespace melodee {

class Shell;
class Context;
class EngineHost;

namespace move {

// The Move layer: Melodee driven by Ableton Move's controls (base surface/move_surface.h) on the same shell,
// pages and jobs as the MPC and the console (melodee-move's docs/ONE_MELODEE.md, Kerem, 2026-11-29). Off on the
// MPC and the Brick: nothing here runs without a Move's input.
//
// docs/MOVE_CONTROLS.md is the map, its table melodee/move/bindings.* (Gestures turn the Move's edges into
// presses, taps, holds, double presses and turns; find() picks the row for what is used where). The layer works
// out where the app is from the shell's state (where()), and does each row's job on the shell: as the MPC's own
// surface events where the MPC has the job (the page sees the press it knows), else through the shell's jobs
// under its lock (Shell::console()), each an undo step where it edits.
//
// The knobs (Kerem, 2026-11-30): knobs 1-3 are the page's K1-K3, 4-6 their Shift cards, 7 the fader's job;
// knob 8 has none. A kit pad's PLAY page has a value on each of the eight (Kerem, 2026-12-17, pad_play_knobs()).
//
// input() and tick() run on the MIDI thread.
class MoveLayer {
public:
    explicit MoveLayer(Shell& shell) : shell(shell) {}
    void input(const MoveInput& event, uint32_t now_ms);
    void tick(uint32_t now_ms); // every pass of the lights: holds that came due
    // The Move's own lights (melodee/move/move_lights.h), every pass of the lights after Shell::lights().
    void lights(MoveLights& out, uint32_t now_ms);
    // A pad's way straight to the sound (melodee/move/direct_pads.cpp). Audio thread, in the cycle that read it: a
    // press that can only play a plain note goes to the engine at once (EngineHost::hand_note()); true when it went.
    // Every other control is seen too, so a press read after one the MIDI thread has not taken yet waits for it.
    bool hand(const MoveInput& input, EngineHost& host);

    // Where the app is, as the table reads it.
    bindings::Where where(uint32_t now_ms);
    bindings::Where where_in(const Context& c); // the same, under the shell's lock already

    // The jobs walk and the tests: every surface event the layer makes goes to `record` too, and to the shell
    // only while `deliver`.
    std::function<void(const SurfaceEvent&)> record;
    bool deliver = true;

    // For the status line and the tests: the last job done, and jobs the table names that the layer does not
    // do yet (the plan's phase 2), counted and the last one named.
    std::string last_job() const;
    unsigned jobs_missing() const { return missing.load(std::memory_order_relaxed); }
    std::string last_missing() const;
    unsigned bank() const { return bank_seen.load(std::memory_order_relaxed); }

private:
    using Clock = bindings::Gestures::Clock;
    void use(const bindings::Use& u, uint32_t now);
    bool page_input(const MoveInput& e, uint32_t now); // a module's own page's knob touches and pads (Canvas)
    bool run(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);

    // MPC surface events, to the shell.
    void send(const SurfaceEvent& event, uint32_t now);
    void button(int b, bool down, uint32_t now);
    void tap(int b, uint32_t now);
    void tap_unshifted(int b, uint32_t now); // Shift up around it while the Move's is held
    void wheel(int delta, uint32_t now);
    void mpc_pad(unsigned pad, bool down, uint8_t velocity, uint32_t now);
    void pot(unsigned card, bool shift, int delta, bool fine, uint32_t now);

    // Jobs by area (move_jobs.cpp).
    bool new_track_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now); // before the rest
    bool pad_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool step_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool door_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool track_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool knob_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool wheel_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool key_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now);
    bool more_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now); // move_jobs_more.cpp
    bool rest_job(bindings::Job job, const bindings::Use& u, const bindings::Where& w, uint32_t now); // move_jobs_rest.cpp
    bool track_picked(unsigned to, uint32_t now); // the track options' COPY or MOVE waiting for its track: done; false when none waits
    bool chop_pad(const bindings::Use& u, uint8_t velocity, uint32_t now); // a Chop pad: its slice of the 32 in view
    // A shell job under its lock as one undo step (Shell::console(), shell/undo_scope.h's PageEdit).
    // What each pad plays straight away (direct_pads.cpp), worked out on the MIDI thread under the shell's lock after
    // every input and every pass of the lights.
    void publish_direct(const Context& c, const bindings::Where& w);
    void end_handed(uint32_t value, uint32_t now); // a handed press a module's page took: its note ends
    void edit(uint32_t now, const std::function<void(Context&)>& job);
    void look(uint32_t now, const std::function<void(Context&)>& job); // the same, nothing kept for undo
    // The same as one undo step of the selected track's pattern (shell/undo_scope.h pattern_scope()), whatever page is
    // in view: a held step's edits; inside a step's hold (step_hold below) part of it.
    void edit_steps(uint32_t now, const std::function<void(Context&)>& job);
    static constexpr unsigned step_hold = 0x100; // Context::hold's pad for a Move step held (+ the step): one undo step

    Shell& shell;
    bindings::Gestures gestures;
    bool shift_down = false;
    unsigned track_bank = 0;   // the shell's UiState::track_bank, as where() last read it
    std::atomic<unsigned> bank_seen {0};
    bool peeking = false;      // Note/Session held: the other one shown until let go
    int copy_from = -1;        // Copy held: the pad copied from, until the next pad
    int held_track = -1;       // the track button held first (0-3), -1 none: as it goes down and up
    int held_pad = -1;         // the Move pad held first (Session's chain), -1 none
    int copy_step = -1;        // Copy held: the step (or Loop Mode's bar) copied from, until the next step
    int copy_track_from = -1;  // Copy held: the track (0-15) a track button or a step picked to copy or move, until the next
    unsigned song_page = 0;    // Song: the eight bars on the pads
    unsigned print_choice = 0; // PRINT's wheel: FREEZE, DEEP FREEZE, ALL, NONE, UNFREEZE
    bool filling = false;      // Capture held while playing: Fill until it is let go
    int fader_position = 64;   // knob 7 as the MPC's absolute fader, 0-127
    std::array<int16_t, 16> soloed_pad {}; // by track: the kit pad Shift + Mute + a pad soloed + 1, 0 none (solos_off())
    std::array<int8_t, move_surface::pads> sounding {}; // the shell pad (0-31) a Move pad holds down + 1, 0 none
    uint32_t page_pads = 0;    // the Move pads (a bit each) whose press went to a module's page alone (its keyboard)
    std::array<std::atomic<uint32_t>, move_surface::pads> direct {}; // valid | track << 16 | key, 0 none (direct_pads.cpp)
    std::array<std::atomic<uint32_t>, move_surface::pads> handed {}; // what hand() played for a pad's press, until input() has it
    std::atomic<uint8_t> direct_response {1};
    std::atomic<uint64_t> processed_ns {0}; // the last control's stamp the MIDI thread has taken
    uint64_t other_ns = 0;                   // audio thread: the last control's stamp other than a pad
    std::atomic<unsigned> missing {0};
    mutable std::atomic<uint16_t> last_done {0}, last_absent {0};
};

} // namespace move
} // namespace melodee
