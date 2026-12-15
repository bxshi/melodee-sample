// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// --melodee-monkey: the shell under a random hand. Every control is pressed,
// held and let go in any order (buttons, pads, K1-K3, the fader, the wheel),
// the page is drawn now and then, and after each move what the hand holds is
// checked against what the shell thinks it holds: no layer (Seq, Pad Bank,
// Erase, Mute, Loop, Note Repeat, Sample, Shift) stays on after its button is
// up, no pad sounds after it is up, no step or pattern stays held. Seeded, so a
// failure prints the moves that led to it and runs again the same way.
#include "melodee/tools.h"
#include "melodee/engine/engine_host.h"
#include "melodee/pages/page.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/fader_job.h"
#include "melodee/shell/motion_points.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/track_copy.h"
#include "melodee/model/limits.h"
#include <algorithm>
#include "melodee/shell/snapshot.h"
#include "melodee/ui/paint.h"
#include "runtime/app.h"
#include "surface/controls.h"
#include "surface/leds.h"
#include <cmath>
#include <cstdio>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace melodee {
namespace {
using B = SurfaceButton;

class Monkey {
public:
    explicit Monkey(unsigned seed) : rng(seed), seed(seed) { restart(); }

    // `steps` moves; the number of invariants broken (the first few are printed with their moves).
    unsigned run(unsigned steps) {
        for (step = 0; step < steps && failures < 4; ++step) {
            move();
            check();
            host.render(audio.data(), 256, 0.7f);
            if (step % 7 == 0) draw();
            if (step % 500 == 499) { let_go_all(); check(); }
            if (shell->leaving() || shell->powering_off()) { let_go_all(); restart(); } // the Exit sheet left
        }
        let_go_all();
        check();
        return failures;
    }

private:
    EngineHost host;
    std::unique_ptr<Shell> shell;
    SurfaceLights lights;
    std::mt19937 rng;
    unsigned seed, step = 0, failures = 0;
    uint32_t now = 1000;
    std::array<bool, size_t(B::Count)> held {};
    std::array<bool, 16> pad_held {};
    std::vector<std::string> moves;
    std::vector<int32_t> audio = std::vector<int32_t>(4096 * 2);

    void restart() {
        shell = std::make_unique<Shell>(host);
        shell->load_engine();
        note("-- start");
    }
    unsigned pick(unsigned n) { return std::uniform_int_distribution<unsigned>(0, n - 1)(rng); }
    void note(const std::string& what) {
        moves.push_back(what);
        if (moves.size() > 40) moves.erase(moves.begin());
    }

    void button(B b, bool pressed) {
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Button;
        e.input.index = uint8_t(b);
        e.input.pressed = pressed;
        held[size_t(b)] = pressed;
        note(std::string(pressed ? "press " : "let go ") + surface_buttons[size_t(b)].name);
        shell->surface(e, now);
    }
    void pad(unsigned p, bool down, uint8_t velocity) {
        SurfaceEvent e;
        e.pad = int(p);
        e.midi.status = uint8_t(down ? 0x90 : 0x80);
        e.midi.key = uint8_t(p);
        e.midi.value = down ? velocity : 0;
        pad_held[p] = down;
        note(std::string(down ? "pad " : "pad up ") + std::to_string(p + 1));
        shell->surface(e, now);
    }
    void control(SurfaceControl c, int value, int delta) {
        static const char* const names[] {"volume", "K1", "K2", "K3", "fader", "wheel"};
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Control;
        e.input.index = uint8_t(c);
        e.input.value = uint8_t(value);
        e.input.delta = delta;
        note(std::string(names[size_t(c) % 6]) + " " + std::to_string(delta ? delta : value));
        shell->surface(e, now);
    }

    void move() {
        if (shell->ui().loading) { // the Loading sheet takes the hands' presses: they wait for the project, as a player does
            now += 20;
            shell->lights(lights, now);
            return;
        }
        unsigned r = pick(100);
        now += 5 + pick(r < 5 ? 1500 : 250);
        if (r < 42) { // a button: down if up, up if down; the layers stay held a while
            static const B weighted[] {B::TopLeft, B::TopMiddle, B::TopRight, B::TopLeft, B::TopMiddle, B::TopRight, B::Shift, B::Shift,
                                       B::Seq, B::Seq, B::Sample, B::Sample, B::PadBank, B::Erase, B::Minus, B::Plus, B::WheelPush,
                                       B::WheelPush, B::Play, B::Stop, B::Mute, B::NoteRepeat, B::Loop, B::SixteenLevels, B::Chop,
                                       B::PadFx, B::KnobFx, B::SampleSelect, B::TapTempo, B::SampleRecord, B::SeqRecord};
            B b = weighted[pick(unsigned(std::size(weighted)))];
            bool layer = b == B::Shift || b == B::Seq || b == B::PadBank || b == B::Erase || b == B::Sample || b == B::Loop
                      || b == B::SixteenLevels; // held a while, it meets Loop: the Looper (shell/looper_chord.h)
            if (held[size_t(b)] && layer && pick(3)) return;
            button(b, !held[size_t(b)]);
        } else if (r < 72) {
            unsigned p = pick(16);
            pad(p, !pad_held[p], uint8_t(1 + pick(127)));
        } else if (r < 82) {
            static const SurfaceControl pots[] {SurfaceControl::K1, SurfaceControl::K2, SurfaceControl::K3};
            control(pots[pick(3)], int(pick(128)), 0);
        } else if (r < 95) {
            int d = int(pick(7)) - 3;
            control(SurfaceControl::Wheel, 0, d ? d : 1);
        } else if (r < 98) {
            control(SurfaceControl::Fader, int(pick(128)), 0);
        } else {
            let_go_all();
        }
    }

    void let_go_all() {
        for (unsigned p = 0; p < 16; ++p) if (pad_held[p]) pad(p, false, 0);
        for (unsigned b = 0; b < unsigned(B::Count); ++b) if (held[b]) button(B(b), false);
    }

    void fail(const std::string& why) {
        if (++failures > 3) return;
        const auto& ui = shell->ui();
        std::printf("MELODEE_MONKEY seed %u move %u: %s (page %u, track %u)\n", seed, step, why.c_str(), unsigned(ui.page), ui.track + 1u);
        for (const auto& m : moves) std::printf("    %s\n", m.c_str());
    }

    void check() {
        const auto& ui = shell->ui();
        auto& c = shell->context();
        if (unsigned(ui.page) >= unsigned(PageId::Count) || ui.track >= track_count || ui.back_depth > UiState::back_capacity)
            fail("the page, track or back stack out of range");
        bool any_pad = false;
        uint32_t bits = 0;
        for (unsigned p = 0; p < 16; ++p) if (pad_held[p]) { any_pad = true; bits |= 1u << p; }
        if (ui.held_pads != bits) fail("the pads lit as held are not the pads down");
        if (ui.held_step >= 0 && !any_pad) fail("step " + std::to_string(ui.held_step + 1) + " held with no pad down");
        if (ui.pattern_held >= 0 && !pad_held[size_t(ui.pattern_held) % 16]) fail("P" + std::to_string(ui.pattern_held + 1) + " held with its pad up");
        for (unsigned p = 0; p < 16; ++p)
            if (!pad_held[p] && c.pad_keys[p][0] >= 0) {
                fail("pad " + std::to_string(p + 1) + " up, its note " + std::to_string(c.pad_keys[p][0]) + " still on");
                c.pad_keys[p].fill(-1); // once
            }
        const std::pair<bool, B> layers[] {{ui.shift, B::Shift}, {ui.erase, B::Erase}, {ui.pad_bank, B::PadBank}, {ui.seq_held, B::Seq},
                                           {ui.mute, B::Mute}, {ui.sample_held, B::Sample}, {ui.loop_held, B::Loop}, {ui.repeat_held, B::NoteRepeat},
                                           {ui.levels_held, B::SixteenLevels}, {ui.tc_groove_held, B::TopMiddle}};
        for (const auto& [on, b] : layers)
            if (on && !held[size_t(b)]) fail(std::string(surface_buttons[size_t(b)].name) + " still held after it was let go");
    }

    // One snapshot kept from draw to draw, as the app's is. Three frames each time: the first after the moves, taken
    // whole, then two with no control used, light ones. Shell::snapshot() checks each light one against a whole one
    // (snapshot_verify) and counts those that differ: a kit or a pattern changed with no word of it. The last, a
    // light one, is the one drawn.
    std::unique_ptr<Snapshot> snap = std::make_unique<Snapshot>();
    unsigned stale_seen = 0;
    void draw() {
        for (unsigned frame = 0; frame < 3; ++frame) {
            shell->lights(lights, now);
            shell->snapshot(*snap, now);
        }
        if (unsigned stale = shell->snapshot_stale(); stale != stale_seen) {
            stale_seen = stale;
            fail("a light snapshot differed from a whole one: a kit or a pattern changed that the screen was not told of");
        }
        juce::Image image(juce::Image::ARGB, 320, 240, true);
        juce::Graphics g(image);
        ui::Paint p(g);
        g.fillAll(ui::colour::bg);
        page_spec(snap->ui.page).draw(p, *snap);
        draw_overlays(p, *snap);
    }
};
// Borrow each mutable view on a fresh shell so one accessor cannot mask a bug in the other.
bool preview_snapshot_edits() {
    auto host = std::make_unique<EngineHost>();
    for (bool edit_pattern : {false, true}) {
        auto shell = std::make_unique<Shell>(*host);
        shell->load_engine();
        auto frame = std::make_unique<Snapshot>();
        shell->snapshot(*frame, 1000);
        shell->snapshot(*frame, 1001);
        if (frame->whole) return false; // engine initialization still allows light frames
        if (edit_pattern) {
            auto& pattern = shell->patterns().at[0][0];
            shell->snapshot(*frame, 1002);
            pattern.length += sixteenth_ticks;
            shell->snapshot(*frame, 1003);
            if (frame->sketches[0][0].length != pattern.length) return false;
        } else {
            auto& pad = shell->project().tracks[0].pads[0];
            shell->snapshot(*frame, 1002);
            pad.sample ^= 1;
            shell->snapshot(*frame, 1003);
            if (frame->project.tracks[0].pads[0].sample != pad.sample) return false;
        }
        if (shell->snapshot_stale()) return false; // verification must never have to repair a frame
    }
    return true;
}
// Motion's draw mode (shell/motion_points.h) by its own hand: the controls pressed in order on a MIDI track, each
// edit checked on the pattern (what Push, a knob, the fader, Shift + wheel and Erase do to a point; a lock left
// alone; a lane Motion does not show set as on any page; the limit on lines at once). The number of checks broken.
unsigned motion_script() {
    auto host = std::make_unique<EngineHost>();
    auto shell = std::make_unique<Shell>(*host);
    shell->load_engine();
    auto& c = shell->context();
    auto& ui = shell->ui();
    uint32_t now = 1000;
    unsigned failed = 0, checked = 0;
    auto expect = [&](bool ok, const char* what) {
        ++checked;
        if (ok) return;
        ++failed;
        std::printf("MELODEE_MONKEY motion script: %s (notice \"%s\")\n", what, ui.notice);
    };
    auto button = [&](B b, bool pressed) {
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Button;
        e.input.index = uint8_t(b);
        e.input.pressed = pressed;
        now += 40;
        shell->surface(e, now);
    };
    auto tap = [&](B b) { button(b, true); button(b, false); };
    auto control = [&](SurfaceControl which, int value, int delta) {
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Control;
        e.input.index = uint8_t(which);
        e.input.value = uint8_t(value);
        e.input.delta = delta;
        now += 40;
        shell->surface(e, now);
    };
    auto with_shift = [&](auto&& act) { button(B::Shift, true); act(); button(B::Shift, false); };

    ui.settings.knob_takeover = ui.settings.fader_takeover = Takeover::Instant; // a turn sets the value it points at
    c.now = now;
    c.load_sound(0, EngineKind::Midi, 0);
    ui.track = 0;
    c.open(PageId::Motion);
    auto& track = c.track();
    expect(motion_lanes(c.project, ui, c.pattern())[0] < 0, "an empty pattern lists no lane");
    with_shift([&] { tap(B::TopRight); });
    expect(ui.motion_draw, "Shift + B3 turns draw mode on");
    auto lanes = motion_lanes(c.project, ui, c.pattern());
    const int lane = lanes[0];
    expect(lane >= 0 && lanes[1] < 0, "drawing, an empty pattern lists the lane a first point begins on, on K1");
    if (lane < 0) return failed;
    const unsigned lp = lane_param(lane), lk = lane_pad(lane);
    const uint32_t q = c.pattern().q();
    auto point = [&](uint32_t tick) { return c.pattern().point_at(tick, lp, lk); };
    auto cursor = [&] { return uint32_t(std::max<int32_t>(ui.motion_tick, 0)); };
    control(SurfaceControl::K1, 40, 0); // no point at the cursor: the track's own value, and K1's lane is the one drawn
    const int own = motion_param(track, lane, &c.project).value;
    control(SurfaceControl::Wheel, 0, 4);
    expect(cursor() == 4 * q, "the wheel moves the cursor a step of Q a detent");
    tap(B::WheelPush);
    expect(point(4 * q) && point(4 * q)->ramp, "Push adds a point that goes in a line");
    expect(!ui.pots[0].engaged && ui.pots[0].bound == 0, "Push lets K1 pick up the new point's value (no jump)");
    c.undo();
    expect(!point(4 * q), "undo takes the point out again");
    tap(B::WheelPush);
    control(SurfaceControl::K1, 100, 0);
    expect(point(4 * q) && point(4 * q)->value != 40 && motion_param(track, lane, &c.project).value == own,
           "K1 on a point sets the point, not the track's value");
    if (fader_job(c.project, ui).binding.bound()) { // the fader follows K1 (fader C)
        int before = point(4 * q) ? point(4 * q)->value : -1;
        control(SurfaceControl::Fader, 10, 0);
        control(SurfaceControl::Fader, 20, 0);
        expect(point(4 * q) && point(4 * q)->value != before && motion_param(track, lane, &c.project).value == own,
               "the fader on K1's lane sets the point, not the track's value");
    } else std::puts("MELODEE_MONKEY motion script: the fader has no job on this track, its step skipped");
    with_shift([&] { control(SurfaceControl::Wheel, 0, 1); });
    expect(!point(4 * q) && point(5 * q) && cursor() == 5 * q, "Shift + wheel moves the point a step of Q");
    { // turns on two points are two undo steps, however quickly they follow (the wheel between them ends the first)
        control(SurfaceControl::Wheel, 0, 2); // to 7 Q
        tap(B::WheelPush);
        for (uint32_t tick : {5 * q, 7 * q}) // both at the bottom of the lane, so K1 at the top changes each
            if (auto* m = c.pattern().point_at(tick, lp, lk)) m->value = 0;
        control(SurfaceControl::K1, 0, 0); // K1 at the bottom too: the turns below move it
        control(SurfaceControl::Wheel, 0, -2); // the point on 5 Q
        control(SurfaceControl::K1, 127, 0);
        control(SurfaceControl::Wheel, 0, 2); // the point on 7 Q, at once
        control(SurfaceControl::K1, 0, 0);
        control(SurfaceControl::K1, 127, 0);
        const int top = point(5 * q) ? point(5 * q)->value : -1;
        expect(top > 0 && point(7 * q) && point(7 * q)->value == top, "K1 sets each point it is on");
        c.undo();
        expect(point(5 * q) && point(5 * q)->value == top && point(7 * q) && point(7 * q)->value == 0,
               "undo takes back the second point's turn only");
        c.pattern().erase_point(7 * q, lp, lk);
        control(SurfaceControl::Wheel, 0, -2); // the cursor back on 5 Q, its point
    }
    control(SurfaceControl::K1, 120, 0); // K1 on the point (the wheel let it go): engaged
    expect(ui.pots[0].engaged, "K1 is engaged on the point it turned");
    tap(B::Erase);
    expect(!point(5 * q), "Erase takes the point under the cursor out");
    expect(!ui.pots[0].engaged && ui.pots[0].bound == 0, "Erase lets K1 pick up the lane's own value again (no jump)");
    control(SurfaceControl::K1, 110, 0); // engaged again, on the track's value (no point here now)
    c.set_recording(true);
    expect(!ui.pots[0].engaged && ui.pots[0].bound == 0, "Seq Record on lets K1 pick up the track's value again");
    c.set_recording(false);

    { // a lock stays a lock: Push on its tick adds nothing
        MotionPoint lock;
        lock.tick = 5 * q; lock.param = uint8_t(lp); lock.pad = uint8_t(lk); lock.value = 9; lock.hold = 6;
        c.pattern().write_motion(lock);
        tap(B::WheelPush);
        const auto* still = c.pattern().lock_at(5 * q, lp, lk);
        expect(still && still->value == 9 && !point(5 * q), "Push on a lock's tick leaves the lock");
        c.pattern().clear_lane(lp, lk);
    }
    { // Shift + wheel with no point under the cursor changes nothing (no fine edit of another lane's point)
        auto motion = c.pattern().motion;
        int was = motion_param(track, lane, &c.project).value;
        with_shift([&] { control(SurfaceControl::Wheel, 0, 1); });
        expect(c.pattern().motion == motion && motion_param(track, lane, &c.project).value == was,
               "Shift + wheel off a point changes nothing");
    }
    { // a lane Motion does not show is set as on any page, its point left alone
        const int hidden = motion_lane(motion_level);
        auto shown = motion_lanes(c.project, ui, c.pattern());
        std::vector<int> filled;
        for (int other : shown) if (other >= 0) filled.push_back(other);
        filled.push_back(motion_lane(motion_wheel)); filled.push_back(motion_lane(motion_pan));
        for (int other : filled) { // three or more lanes hold motion from tick 0: a later one with a point stays hidden
            MotionPoint held;
            held.param = uint8_t(lane_param(other)); held.pad = uint8_t(lane_pad(other)); held.value = 1;
            c.pattern().write_motion(held);
        }
        shown = motion_lanes(c.project, ui, c.pattern());
        expect(std::find(shown.begin(), shown.end(), hidden) == shown.end(), "the strip's level is not one of Motion's lanes");
        MotionPoint level;
        level.tick = motion_cursor(ui, c.pattern()); level.param = uint8_t(motion_level); level.value = 33; level.ramp = true;
        c.pattern().write_motion(level);
        shown = motion_lanes(c.project, ui, c.pattern());
        if (std::find(shown.begin(), shown.end(), hidden) == shown.end()) { // with a point it may show; only then it is hidden
            c.apply(Binding {Binding::Kind::Level, 0, 0, 127, int(track.mix.level)}, 50);
            expect(track.mix.level == 50 && c.pattern().point_at(level.tick, motion_level, 0)->value == 33,
                   "a hidden lane's card sets the track, not its point");
        } else std::puts("MELODEE_MONKEY motion script: the strip's level showed once it had a point, its step skipped");
        c.pattern().clear_lane(motion_level, 0);
        for (int other : filled) c.pattern().clear_lane(lane_param(other), lane_pad(other));
    }
    { // more lanes in a line at once than a track plays: Push is taken back
        control(SurfaceControl::K1, 0, 0); // K1's lane the one drawn again (the level card turned it last): a turn that changes it
        auto& p = c.pattern();
        for (unsigned k = 0; k < motion_ramps_at_once; ++k) {
            MotionPoint a, b;
            a.param = b.param = uint8_t(100 + k); a.ramp = b.ramp = true; b.tick = p.length; // a line to a point on the end
            a.value = 0; b.value = 1;
            p.write_motion(a); p.write_motion(b);
        }
        MotionPoint end;
        end.tick = p.length - q; end.param = uint8_t(lp); end.pad = uint8_t(lk); end.value = 5;
        p.write_motion(end);
        auto motion = p.motion;
        tap(B::WheelPush); // at the cursor, before `end`: a 65th line
        expect(p.motion == motion, "Push past the limit on lines at once is taken back");
    }
    { // a point on the pattern's end is a line: Push on it does not make it hold (held there, it would hide)
        auto& p = c.pattern();
        p.motion.clear();
        control(SurfaceControl::K1, 0, 0); // K1's lane drawn
        control(SurfaceControl::Wheel, 0, 100); // as far as the cursor goes: the end
        expect(cursor() == p.length, "the wheel goes as far as the pattern's end");
        tap(B::WheelPush);
        tap(B::WheelPush);
        const auto* at_end = point(p.length);
        expect(at_end && at_end->ramp && at_end->within(p.length), "the end's point stays a line");
        p.motion.clear();
    }
    with_shift([&] { tap(B::TopRight); });
    expect(!ui.motion_draw, "Shift + B3 turns draw mode off");
    std::printf("MELODEE_MONKEY motion script: %u checks, %u failed\n", checked, failed);
    return failed;
}
// Roll writes only with Seq Record on: stopped with it off, or playing with it off, a pad and a MIDI key sound and move
// the cursor's row, and the pattern stays; armed, they write at the cursor. The number of checks broken.
unsigned roll_script() {
    auto host = std::make_unique<EngineHost>();
    auto shell = std::make_unique<Shell>(*host);
    shell->load_engine();
    auto& c = shell->context();
    auto& ui = shell->ui();
    SurfaceLights lights;
    std::vector<int32_t> audio(4096 * 2);
    uint32_t now = 1000;
    unsigned failed = 0, checked = 0;
    auto expect = [&](bool ok, const char* what) {
        ++checked;
        if (ok) return;
        ++failed;
        std::printf("MELODEE_MONKEY roll script: %s (notice \"%s\", %u notes)\n", what, ui.notice, unsigned(c.pattern().events.size()));
    };
    auto wait = [&](unsigned ms) {
        for (unsigned t = 0; t < ms; t += 20) { now += 20; host->render(audio.data(), 256, 0.7f); shell->lights(lights, now); }
    };
    auto button = [&](B b, bool pressed) {
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Button;
        e.input.index = uint8_t(b);
        e.input.pressed = pressed;
        now += 40;
        shell->surface(e, now);
    };
    auto tap = [&](B b) { button(b, true); button(b, false); wait(40); };
    auto pad = [&](unsigned n, bool down) {
        SurfaceEvent e;
        e.pad = int(n);
        e.midi.status = uint8_t(down ? 0x90 : 0x80);
        e.midi.key = uint8_t(n);
        e.midi.value = down ? 100 : 0;
        now += 40;
        shell->surface(e, now);
    };
    auto hit = [&](unsigned n) { pad(n, true); pad(n, false); };
    auto key = [&](int k) { midi_entry(c, k, 0, 100, true); midi_entry(c, k, 0, 0, false); };
    auto notes = [&] { return c.pattern().events.size(); };
    auto said = [&](const char* text) { return std::string(ui.notice) == text; };

    c.now = now;
    c.load_sound(0, EngineKind::Midi, 0);
    ui.track = 0;
    c.open(PageId::Roll);
    wait(40);
    c.close_gesture();
    const size_t undos = c.edits.size();
    const int low = pad_key(c.project, c.track(), 0), high = pad_key(c.project, c.track(), 3);

    pad(0, true);
    expect(notes() == 0 && int(ui.roll_key) == low, "stopped, not armed: a pad moves the cursor's row and writes nothing");
    expect(c.pad_keys[0][0] >= 0, "and it sounds");
    expect(said("Arm to write"), "the first one says how to write");
    pad(0, false);
    c.notice(ui::Icon::Note, "-");
    hit(3);
    expect(notes() == 0 && int(ui.roll_key) == high && said("-"), "the next one says nothing");
    key(60);
    expect(notes() == 0 && int(ui.roll_key) == 60, "a MIDI key moves the row and writes nothing");
    c.close_gesture();
    expect(c.edits.size() == undos, "none of them is an undo step");

    tap(B::SeqRecord);
    expect(ui.rec_armed, "Seq Record stopped: armed");
    hit(0);
    expect(notes() == 1 && ui.rec_armed, "armed, a pad writes at the cursor and it stays armed");
    key(high);
    expect(notes() == 2, "armed, a MIDI key writes at the cursor");
    c.close_gesture();
    expect(c.edits.size() == undos + 2, "each is one undo step");
    tap(B::SeqRecord);
    expect(!ui.rec_armed, "Seq Record again: not armed");

    pad(0, true);
    expect(notes() == 2 && ui.held_note == 0, "not armed, a pad on its note at the cursor picks it: the knobs lock it");
    button(B::Shift, true);
    expect(notes() == 2 && ui.roll_marked == 1, "Shift with it held marks the pad's notes and takes none out");
    button(B::Shift, false);
    pad(0, false);
    roll_unmark(ui);

    c.open(PageId::StepEdit);
    c.open(PageId::Roll);
    hit(1);
    expect(notes() == 2 && said("Arm to write"), "Roll opened again: said once more");

    tap(B::Play);
    wait(200);
    expect(host->playing() && !ui.recording, "playing, Seq Record off");
    hit(5);
    key(61);
    expect(notes() == 2, "playing with Seq Record off, pads and keys write nothing");
    tap(B::Stop);
    std::printf("MELODEE_MONKEY roll script: %u checks, %u failed\n", checked, failed);
    return failed;
}

// A section in hand on Song (issue 129: INSERT INTO SONG, COPY PART, LOOP's copy), by its own hand: taken from the
// Menu's card, placed, undone and put down. The number of checks broken.
unsigned song_script() {
    auto host = std::make_unique<EngineHost>();
    auto shell = std::make_unique<Shell>(*host);
    shell->load_engine();
    auto& c = shell->context();
    auto& ui = shell->ui();
    auto& song = c.project.song;
    SurfaceLights lights;
    uint32_t now = 1000;
    unsigned failed = 0, checked = 0;
    auto expect = [&](bool ok, const char* what) {
        ++checked;
        if (ok) return;
        ++failed;
        std::printf("MELODEE_MONKEY song script: %s (notice \"%s\", cursor %u, %u clips)\n", what, ui.notice, unsigned(ui.song_cursor), unsigned(song.count));
    };
    auto button = [&](B b, bool pressed) {
        SurfaceEvent e;
        e.input.kind = SurfaceInput::Kind::Button;
        e.input.index = uint8_t(b);
        e.input.pressed = pressed;
        now += 40;
        shell->surface(e, now);
    };
    auto pad = [&](unsigned n, bool down) {
        SurfaceEvent e;
        e.pad = int(n);
        e.midi.status = uint8_t(down ? 0x90 : 0x80);
        e.midi.key = uint8_t(n);
        e.midi.value = down ? 100 : 0;
        now += 40;
        shell->surface(e, now);
    };
    auto wait = [&](unsigned ms) { for (unsigned t = 0; t < ms; t += 20) { now += 20; shell->lights(lights, now); } };
    auto tap = [&](B b) { button(b, true); button(b, false); wait(20); };
    auto with_shift = [&](B b) { button(B::Shift, true); tap(b); button(B::Shift, false); };
    auto undo = [&] { with_shift(B::Minus); };
    auto redo = [&] { with_shift(B::Plus); };
    auto open_menu = [&] { button(B::WheelPush, true); wait(400); button(B::WheelPush, false); wait(20); }; // on HERE's first card
    auto hand = [&] { return ui.copying == UiState::Copying::Bars; };
    auto said = [&](const char* text) { return std::string(ui.notice) == text; };

    for (unsigned t = 0; t < 2; ++t) { // sequence 5, VERSE: two tracks, 4 bars
        auto& track = c.project.tracks[t];
        if (!track.used()) track.engine = EngineKind::Sampler;
        track.in_scene[4] = 1;
        Event e;
        e.key = 60; e.velocity = 100; e.length = 100;
        auto& p = c.patterns.at[t][0];
        p.length = 4 * c.project.bar_ticks();
        p.events.push_back(e);
    }
    c.project.scenes[4].set_name("VERSE");
    c.project.scene = 4;
    ui.settings.sequences = true;
    song = Song {};

    c.open(PageId::Scenes);
    open_menu();
    button(B::WheelPush, true);
    expect(ui.page == PageId::Song && hand() && said("Places 4 bars"), "INSERT INTO SONG opens Song, the sequence in hand");
    wait(400); button(B::WheelPush, false); wait(20);
    expect(hand() && !song.count && !ui.menu, "the card's push let go late places nothing");
    tap(B::WheelPush);
    expect(song.count == 2 && ui.song_cursor == 4 && hand(), "Push places it, the cursor at its end");
    tap(B::TopRight);
    expect(song.count == 4 && ui.song_cursor == 8 && hand(), "B3 places it again");
    undo();
    expect(song.count == 2 && ui.song_cursor == 4 && hand(), "undo takes the second back, the cursor where it was placed");
    undo();
    expect(!song.count && !song.marker_count && ui.song_cursor == 0 && hand(), "undo takes the first back, the cursor where it was placed");
    redo();
    expect(song.count == 2 && ui.song_cursor == 4, "redo places the first, the cursor at its end");
    redo();
    expect(song.count == 4 && ui.song_cursor == 8, "redo places the second, the cursor at its end");
    undo(); tap(B::WheelPush);
    expect(song.length() == 8 && song.clip_at(0, 4) >= 0 && ui.song_cursor == 8, "undo, then Push: no gap");
    ui.song_cursor = 6; with_shift(B::WheelPush); // a marker
    expect(song.marker_at(6) >= 0, "Shift + Push sets a marker with a part in hand");
    ui.song_cursor = 2; undo();
    expect(song.marker_at(6) < 0 && ui.song_cursor == 2 && hand(), "undo of anything else leaves the cursor");

    ui.song_cursor = 20;
    tap(B::TopLeft);
    expect(!hand() && !ui.song_export && said("Copy off"), "CANCEL puts it down");
    tap(B::WheelPush);
    expect(song.count == 5 && song.marker_count == 1, "Push after CANCEL places a clip, no section");
    ui.song_cursor = 30; undo(); undo();
    expect(song.count == 2 && ui.song_cursor == 30, "nothing in hand: undo leaves the cursor");
    redo();

    auto part = [&] { // COPY PART, from bar 3
        c.open(PageId::Song);
        ui.song_cursor = 2;
        open_menu();
        tap(B::WheelPush);
        expect(hand() && ui.song_cursor == 2 && ui.song_hand_bars == 8 && std::string(ui.song_hand) == "VERSE", "COPY PART: the part in hand, the cursor stays");
    };
    part(); tap(B::Erase);
    expect(!hand() && song.count == 4, "ERASE puts it down, no clip erased");
    part(); tap(B::Seq);
    expect(ui.page != PageId::Song && !hand(), "left by SEQ: put down");
    part(); tap(B::Sample);
    expect(ui.page != PageId::Song && !hand(), "left by SAMPLE: put down");
    part(); button(B::Shift, true); pad(7, true); pad(7, false); button(B::Shift, false);
    expect(ui.page == PageId::SettingsPage && !hand(), "left by Shift + pad 8: put down");
    JamLog jam;
    jam.bars.resize(2);
    c.jams.keep(std::move(jam));
    c.publish_jams();
    part(); with_shift(B::TopLeft);
    expect(ui.jam_sheet && !hand(), "JAMS puts it down");
    tap(B::TopLeft);

    { // MOVE CLIP (issue 121), from inside track 1's clip on bars 5-8
        const Song kept = song;
        song = Song {};
        song.place({0, 0, 4, 4, false}); song.place({0, 0, 12, 4, false}); song.place({1, 0, 4, 4, false});
        c.sync_song();
        auto take_clip = [&](unsigned bar) {
            c.open(PageId::Song);
            c.select_track(0);
            ui.song_cursor = uint16_t(bar);
            open_menu();
            ui.menu_row = 1;
            tap(B::WheelPush);
            expect(hand() && ui.moving && ui.song_cursor == 4 && ui.song_hand_bars == 4, "MOVE CLIP: in hand, the cursor on its first bar");
        };
        take_clip(6);
        ui.song_cursor = 10; tap(B::WheelPush);
        expect(hand() && song.count == 3 && song.clip_at(0, 4) >= 0 && said("Bars not free"), "over another clip: not placed, still in hand");
        ui.song_cursor = 6; tap(B::TopRight);
        expect(!hand() && song.count == 3 && song.clip_at(0, 5) < 0 && song.clip_at(0, 9) >= 0 && song.clip_at(1, 4) >= 0, "onto its own bars and free ones: that clip alone moves");
        undo();
        expect(song.clip_at(0, 4) >= 0 && song.clip_at(0, 9) < 0, "undo takes it back");
        redo();
        expect(song.clip_at(0, 4) < 0 && song.clip_at(0, 9) >= 0, "redo moves it");
        undo();
        take_clip(4);
        ui.song_cursor = 20; tap(B::TopLeft);
        expect(!hand() && song.clip_at(0, 4) >= 0 && song.clip_at(0, 20) < 0 && said("Move off"), "CANCEL: where it was");
        take_clip(4);
        ui.song_cursor = song_bars - 2; tap(B::WheelPush);
        expect(hand() && said("Bars not free"), "past the last bar: not placed");
        pad(1, true); pad(1, false);
        expect(!hand() && ui.track == 1 && song.clip_at(0, 4) >= 0, "another lane's pad puts it down");
        c.select_track(0);
        song = kept;
        c.sync_song();
    }

    song.loop_start = 0; song.loop_end = 1;
    with_shift(B::Erase);
    expect(hand() && !ui.song_hand[0] && said("Places 1 bar"), "LOOP's copy in hand");
    ui.song_cursor = 0; tap(B::TopRight);
    expect(song.length() == 9 && ui.song_cursor == 1 && hand(), "B3 places the bar copied");
    undo(); tap(B::TopLeft);
    song.loop_start = song.loop_end = 0;

    move_track(c, 0, 5);
    part(); undo();
    expect(song.clip_at(0, 0) >= 0 && !hand(), "undo of a track's move puts it down");
    part(); redo();
    expect(song.clip_at(5, 0) >= 0 && !hand(), "so does redo");

    // Two sequences with tempos: their pads set the project's, each part in the song keeps its own.
    for (unsigned n = 0; n < 2; ++n) c.project.tracks[1].in_scene[n] = 1;
    c.project.scenes[0].tempo = 1200; c.project.scenes[1].tempo = 900;
    song = Song {};
    auto take = [&](unsigned n) { // its pad, then its card
        c.open(PageId::Scenes);
        pad(n, true); pad(n, false); wait(20);
        open_menu(); tap(B::WheelPush);
        expect(c.project.tempo == c.project.scenes[n].tempo && hand(), "a sequence's pad sets the tempo; its card takes it in hand");
    };
    auto plays = [&](std::initializer_list<std::pair<double, int>> tempos) {
        bool all = true;
        for (const auto& [at, tempo] : tempos) all = all && int(std::lround(song.tempo.at(at, c.project.tempo))) == tempo;
        return all;
    };
    take(0); tap(B::WheelPush);
    take(1); tap(B::WheelPush);
    expect(song.length() == 8 && plays({{0, 1200}, {3.9, 1200}, {4, 900}, {7.9, 900}}), "one after the other: each part at its tempo");
    take(0); ui.song_cursor = 6; tap(B::WheelPush);
    expect(song.length() == 12 && plays({{0, 1200}, {4, 900}, {5.9, 900}, {6, 1200}, {9.9, 1200}, {10, 900}, {11.9, 900}}), "one in the middle: what follows keeps its tempo");

    c.project.scene = 9;
    c.open(PageId::Scenes);
    open_menu(); tap(B::WheelPush);
    expect(ui.page == PageId::Scenes && !hand() && said("Scene 10 empty"), "an empty sequence stays on Sequences");
    std::printf("MELODEE_MONKEY song script: %u checks, %u failed\n", checked, failed);
    return failed;
}

// Shift + B1 on Stage's TUNE puts the pad in tune: a kit pad, and a keygroup's one sample (issue 127). The number of
// checks broken.
unsigned tune_script() {
    unsigned failed = 0, checked = 0;
    for (auto engine : {EngineKind::Sampler, EngineKind::Keygroup}) {
        auto host = std::make_unique<EngineHost>();
        auto shell = std::make_unique<Shell>(*host);
        shell->load_engine();
        auto& c = shell->context();
        auto& ui = shell->ui();
        SurfaceLights lights;
        uint32_t now = 1000;
        auto expect = [&](bool ok, const char* what) {
            ++checked;
            if (ok) return;
            ++failed;
            std::printf("MELODEE_MONKEY tune script, %s: %s (notice \"%s\")\n", engine == EngineKind::Sampler ? "kit" : "keygroup", what, ui.notice);
        };
        auto button = [&](B b, bool pressed) {
            SurfaceEvent e;
            e.input.kind = SurfaceInput::Kind::Button;
            e.input.index = uint8_t(b);
            e.input.pressed = pressed;
            now += 40;
            shell->surface(e, now);
            shell->lights(lights, now);
        };

        auto& track = c.project.tracks[0]; // one sample on A, 18 cents flat
        track.engine = engine;
        track.last_pad = 0;
        auto& pad = track.pads[0];
        pad.sample = 0;
        pad.pitch = 0; pad.fine = 0;
        auto& ref = c.project.samples.edit(0);
        std::snprintf(ref.path, sizeof(ref.path), "/media/card/Melodee/Samples/A.wav");
        std::snprintf(ref.name, sizeof(ref.name), "A");
        ref.frames = 44100;
        ref.root = 9; ref.cents = -18;
        ui.track = 0;
        const auto tune = stage_find(engine, StageKind::Tune).at;
        ui.stage_group[0] = uint8_t(tune.group); ui.stage_sub[0] = uint8_t(tune.sub);
        c.open(PageId::Stage);

        button(B::Shift, true); button(B::TopLeft, true); button(B::TopLeft, false); button(B::Shift, false);
        expect(track.pads[0].fine == 18, "Shift + B1 sets Fine to +18");
        expect(ui.page == PageId::Stage && ui.stage_group[0] == tune.group && ui.stage_sub[0] == tune.sub, "TUNE stays open");
    }
    std::printf("MELODEE_MONKEY tune script: %u checks, %u failed\n", checked, failed);
    return failed;
}
} // namespace

int monkey(unsigned first, unsigned seeds, unsigned steps) {
    Shell::snapshot_verify = true;
    if (!preview_snapshot_edits()) {
        std::puts("MELODEE_MONKEY retained preview edit or light snapshot check failed");
        return 1;
    }
    if (motion_script() || song_script() || roll_script() || tune_script()) return 1;
    unsigned failed = 0;
    for (unsigned s = first; s < first + seeds; ++s) {
        auto m = std::make_unique<Monkey>(s); // large: off the stack
        if (m->run(steps)) ++failed;
    }
    std::printf("MELODEE_MONKEY seeds=%u moves=%u failed=%u\n", seeds, steps, failed);
    return failed ? 1 : 0;
}

} // namespace melodee
