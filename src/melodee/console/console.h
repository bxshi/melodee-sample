// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/console/actions.h"
#include "melodee/model/pattern.h"
#include "melodee/shell/key_marks.h"
#include "surface/gamepad.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>

// The console layer: Melodee driven by a game controller (the TrimUI Brick's
// keys and sticks, base surface/gamepad.h) instead of the MPC's surface, on
// the same shell, pages and jobs (the picks: melodee-brick's
// docs/CONTROLS.md, Kerem, 2026-11-28). Off on the MPC: nothing here runs without
// a gamepad event, and the MPC's frame is drawn as ever.
//
// NAV moves a focus through each page's anatomy: the soft row (B1-B3), the
// picture with the page's own cursor (the wheel), the three cards (K1-K3).
// A presses what has focus (the soft key, or the page's Push), B goes back,
// X opens Actions (HERE's jobs and the MPC's printed buttons), Menu opens
// Places (GO), L1 / R1 the page's tabs, L2 / R2 the track, Select is Shift,
// the right stick turns the card in hand (circling: a whole turn its range),
// R3 picks the next card, F1 plays and stops, F2 records. Start switches to
// LIVE: the D-pad and A B X Y are pads 1-8 (L1: 9-16).
//
// gamepad() and tick() run on the MIDI thread and go to the shell; view()
// and soft_row() on the screen thread, which draws the console's frame from
// them (console/frame.h).
struct SurfaceEvent;

namespace melodee {

class Shell;
enum class PageId : uint8_t;

namespace console {

enum class Layer : uint8_t { Nav, Live };
enum class Zone : uint8_t { Soft, Picture, Cards };
enum class Gesture : uint8_t { Circle, Hold }; // D4: the right stick circled, or pushed and held

// What the page drew on its soft row in the last frame (ui::SoftKeys), for the tabs on L1 / R1.
struct SoftRow {
    bool drawn = false;
    int active = -1;
    std::array<uint8_t, 3> dots {}, dot_at {}; // dot_at can hold no_dot: none of the key's pages is in view
    uint8_t toggles = 0;
    std::array<bool, 3> labelled {};
    std::array<std::array<char, 24>, 3> labels {}; // their names, for Actions
    // A grid of the pads' cells (Patterns, Sequences, the tracks: ui::report_cell), at 320 x 240; a bit each drawn.
    std::array<std::array<int16_t, 4>, 16> cells {};
    uint16_t cells_drawn = 0;
    // The page in view of key k, 0 when none is (dot_at no_dot): where L1 / R1 count from.
    int page_of(int k) const { return dot_at[size_t(k)] == no_dot ? 0 : dot_at[size_t(k)]; }
    // The key whose presses step a cycle of pages or sets (its dots): the page's own key when it has one, else
    // the one key with dots (Step Edit's NOTE: its card sets); -1 none. A page's own key without a cycle (Clips
    // with Scenes off) has none: another key's dots are not taken for it.
    int cycle_key() const {
        if (active >= 0 && active < 3) return dots[size_t(active)] > 1 ? active : -1;
        int found = -1;
        for (int k = 0; k < 3; ++k)
            if (dots[size_t(k)] > 1) { if (found >= 0) return -1; found = k; }
        return found;
    }
};

// The console as the screen draws it: a copy taken under a short lock.
struct View {
    bool used = false; // a gamepad event has come
    Layer layer = Layer::Nav;
    Zone zone = Zone::Picture;
    uint8_t soft = 0;  // the soft key in focus
    uint8_t card = 0;  // the card in hand, K1-K3, 3 the fader
    bool select = false, a_held = false;
    uint8_t half = 0;  // LIVE: pads 1-8 (0) or 9-16 (1)
    bool repeat = false, mute = false; // LIVE: Note Repeat and mute held
    uint16_t live_down = 0;            // LIVE: the pads held, a bit each
    bool actions = false;              // the Actions sheet
    uint8_t action = 0, action_top = 0; // its row in focus, the first row shown
    ActionList list;
    Gesture gesture = Gesture::Circle;
    bool turning = false;              // the right stick turns the card now
    int8_t punch = -1;                 // LIVE: the punch the right stick holds (its Punch pad), -1 none
    uint32_t turned_ms = 0;
    int8_t cell = -1;                  // the cursor over a grid of pads (Patterns, Sequences, the tracks), the pad
    bool clip = false;                 // Step Edit: a step copied (Select + A), the next A pastes it
    bool grid = false;                 // L2 / R2 held: the sixteen tracks, the cursor picks one as they are let go
    bool marking = false;              // Roll: Y held, the D-pad marks notes
    bool help = false;                 // L3: the page's whole map, over it
    uint8_t key_at = 0;                // the Name sheet's keyboard: the key in focus (name_keys)
    // L1 / R1 held on Stage: the track's Stage pages as a list, the one in focus; let go, it opens.
    bool tabs = false;
    uint8_t tab_at = 0, tab_count = 0;
    std::array<std::array<char, 16>, 16> tab_names {};
    std::array<uint8_t, 16> tab_group {}, tab_sub {};
};

// The Name sheet's keyboard (D-pad and A, drawn over its pads): ten keys a row, four rows.
constexpr unsigned name_cols = 10, name_rows = 4;
constexpr const char* name_keys = "ABCDEFGHIJ" "KLMNOPQRST" "UVWXYZ-_. " "0123456789";

class Console {
public:
    explicit Console(Shell& shell) : shell(shell) {}
    // MIDI thread: a key or a stick.
    void gamepad(const GamepadEvent& event, uint32_t now_ms);
    // MIDI thread, every pass of the lights (about 5 ms): held keys repeat, a held stick scrolls or turns.
    void tick(uint32_t now_ms);
    // MIDI thread: the home (D7), Step Edit on the selected track, as the console's panel first shows: asked each
    // pass until 15 seconds after the start or the card's project loading (it opens Stage), or until a key is
    // pressed. True then.
    bool home(uint32_t now_ms);
    // Any thread: the right stick's gesture (D4), circling by default: Settings' CONTROLLER > Right stick, set.
    void set_gesture(Gesture g);
    // Screen thread.
    View view() const;
    void soft_row(const SoftRow& row); // what the frame just drawn showed on its soft row
    // The jobs walk (tools.cpp, --melodee-console-jobs): every surface event the console makes goes to `record`
    // too, and to the shell only while `deliver`.
    std::function<void(const SurfaceEvent&)> record;
    bool deliver = true;
    // The jobs walk: the focus put straight on a zone (its soft key or card), the cursor on a grid's cell.
    void set_focus(Zone zone, uint8_t index);
    void set_cell(int8_t cell, uint32_t now);

private:
    void send(const SurfaceEvent& event, uint32_t now);
    struct Held { bool down = false; uint32_t since = 0, next = 0; };
    void key(GamepadKey k, bool down, uint32_t now);
    void stick(GamepadStick s, float x, float y, uint32_t now);
    void live_stick(GamepadStick s, float x, float y, uint32_t now); // LIVE: bend, and Pad FX where the right one points
    void nav_key(GamepadKey k, uint32_t now);
    void live_key(GamepadKey k, bool down, uint32_t now);
    void move(GamepadKey k, uint32_t now); // the D-pad, once (a press or a repeat)
    void button(int b, bool down, uint32_t now);
    void tap(int b, uint32_t now);
    void tap_unshifted(int b, uint32_t now); // with Select held: Shift up around it
    void wheel(int delta, uint32_t now);
    void back(uint32_t now);
    void tab(int way, uint32_t now);
    void track(int way, uint32_t now);
    void places(uint32_t now);
    void open_actions(uint32_t now);
    void run_action(uint32_t now);
    void next_card(int way);
    void turn_card(double turns, uint32_t now);
    void step_card(int way, uint32_t now);
    bool erase_card(uint32_t now); // Select + B on the cards: Erase + the card in hand's pot, where that resets it
    void pad(unsigned index, bool down, uint32_t now);
    void leave_live(uint32_t now);
    void publish();
    // Page profiles (console/profiles.cpp): a key the page's own; true when it took it.
    bool profile_key(GamepadKey k, bool down, uint32_t now);
    bool step_edit_key(GamepadKey k, bool down, uint32_t now);
    bool roll_key(GamepadKey k, bool down, uint32_t now);
    bool cells_key(GamepadKey k, bool down, uint32_t now);
    bool list_key(GamepadKey k, bool down, uint32_t now);
    bool name_key(GamepadKey k, bool down, uint32_t now);
    bool page_key(PageId page, GamepadKey k, bool down, uint32_t now); // the mixer, Song, Chop, the Looper
    bool grid_key_press(GamepadKey k, bool down, uint32_t now);
    void erase_pad(unsigned index, uint32_t now); // Erase held round the pad's hit, Shift up
    void step_lane(int way, uint32_t now);
    void hear(bool down, uint32_t now);
    void grid_start(uint32_t now);
    void grid_tick(uint32_t now); // L2 / R2 held long enough: the tracks
    void grid_end(uint32_t now);
    SoftRow row_seen() const;

    Shell& shell;
    View state;              // MIDI thread's; published to `shown`
    std::array<Held, size_t(GamepadKey::Count)> held {};
    std::array<int8_t, size_t(GamepadKey::Count)> live_pad {}; // LIVE: the pad a key holds down + 1, 0 none
    float lx = 0, ly = 0, rx = 0, ry = 0;
    bool dial_on = false;
    float dial_angle = 0;
    double carry = 0;        // a card's turn below one step, kept for the next
    uint32_t scroll_next = 0, hold_next = 0;
    uint32_t home_since = 0;   // when the home was first asked for, or the card's project last seen loading
    bool home_started = false;
    // Step Edit: the step copied (its lane's note on a kit, else the whole step), Y's sound held, A's pad held.
    Step clip_step {};
    int clip_lane = -1;
    int hearing = -1;          // the key Y sounds now, -1 none
    int a_pad = -1;            // the pad A holds down (a step on Step Edit, a cell of a grid), -1 none
    GamepadKey grid_key = GamepadKey::Count; // L2 / R2 held, waiting to become the track grid
    uint32_t grid_at = 0;
    bool y_moved = false;      // Roll: the D-pad marked while Y was held
    bool l2_held = false, l2_erasing = false; // LIVE: L2 down; a pad played under it, Erase held for it
    GamepadKey tab_key = GamepadKey::Count; // L1 / R1 down on Stage, waiting to become its list of pages
    uint32_t tab_at_ms = 0;
    void tabs_open(uint32_t now);
    int bend_sent = 0;         // LIVE: the left stick's bend last applied, -64..63
    int punch_held = -1;       // LIVE: the punch the right stick holds, its pad on the Punch page; -1 none
    bool select_alone = false; // Select down with no other key yet: let go, on the Name sheet, the case
    bool b_long = false;       // B held past its hold on the Name sheet: cancelled, the release does nothing
    uint8_t cell_page = 255;   // the page the cell cursor is on
    std::atomic<uint8_t> gesture_asked {255}; // set_gesture()'s, for Settings' row on the MIDI thread; 255 none
    uint8_t repeat_speed = 1;                 // Settings' Key repeat: 0 slow, 1 normal, 2 fast
    void prefs(uint32_t now);                 // Settings' CONTROLLER rows, read (and set_gesture()'s written)
    mutable std::mutex lock; // `shown` and `seen`
    View shown;
    SoftRow seen;
};

// The pads the LIVE keys play (docs: Kerem's PLAY table): D-pad left down up right pads 1-4, Y B X A pads 5-8,
// pads 9-16 with L1; -1 for a key that is not a pad.
int live_pad_of(GamepadKey key, unsigned half);

} // namespace console
} // namespace melodee
