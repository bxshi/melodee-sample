// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// --melodee-record-notes: SAMPLE RECORD on a plug-in, keygroup or MIDI track (shell/note_take.cpp) on a real shell:
// sound played into the engine comes out as notes in a clip.
#include "melodee/tools.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/app_profile.h"
#include "melodee/engine/engine_info.h"
#include "melodee/model/limits.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/note_program.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/track_copy.h"
#include "surface/leds.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>

namespace melodee {
namespace {
using State = TakeRecorder::State;
using Type = Command::Type;

struct Rig {
    std::unique_ptr<EngineHost> host = std::make_unique<EngineHost>();
    std::unique_ptr<Shell> shell = std::make_unique<Shell>(*host);
    uint32_t now = 1000;
    uint64_t at = 0; // frames of input played
    unsigned failed = 0;
    SurfaceLights lights;
    std::vector<int32_t> in = std::vector<int32_t>(256), out = std::vector<int32_t>(256);

    template <class F> auto look(F&& f) { return shell->console(now, std::forward<F>(f)); }

    // Track 1 a plug-in, 2 a keygroup, 3 a MIDI track, 4 a kit, 5 and 6 plug-ins.
    Rig() {
        auto& p = shell->project();
        p.tempo = 1200;
        const EngineKind kinds[] {EngineKind::Plugin, EngineKind::Keygroup, EngineKind::Midi, EngineKind::Sampler, EngineKind::Plugin, EngineKind::Plugin};
        for (unsigned t = 0; t < 6; ++t) load_sound(p.tracks[t], kinds[t], 0);
        shell->load_engine();
        look([](Context& c) {
            c.ui.settings.input = InputConfig {};
            c.ui.settings.input.threshold = InputConfig::threshold_min;
            c.input_changed();
            c.select_track(0);
            c.open(PageId::Stage);
        });
        run(0.1);
    }
    void check(bool ok, const std::string& what) {
        if (!ok) { std::printf("RECORD_NOTES failed: %s\n", what.c_str()); ++failed; }
    }
    UiState ui() { UiState u; look([&](Context& c) { u = c.ui; }); return u; }
    State take() const { return host->recorder().state(); }
    Pattern clip(unsigned t, unsigned p) { Pattern x; look([&](Context& c) { x = c.patterns.at[t][p]; }); return x; }
    unsigned picked(unsigned t) { return look([&](Context& c) { return unsigned(c.project.tracks[t].pattern); }); }
    // The engine runs `seconds`, `sound(t)` into both inputs, the shell ticked between its blocks.
    template <class Sound> void run(double seconds, Sound sound) {
        const unsigned blocks = unsigned(seconds * dsp::sample_rate() / 128) + 1;
        double t = 0;
        for (unsigned n = 0; n < blocks; ++n) {
            for (unsigned f = 0; f < 128; ++f, t += 1.0 / dsp::sample_rate()) in[2 * f] = in[2 * f + 1] = int32_t(sound(t) * 2147483647.0);
            host->render(out.data(), 128, 1, in.data());
            at += 128;
            if (n % 8 == 7 || n + 1 == blocks) { now += 23; shell->lights(lights, now); }
        }
    }
    void run(double seconds) { run(seconds, [](double) { return 0.0; }); }
    void press(SurfaceButton b, bool shift = false) {
        auto edge = [&](SurfaceButton which, bool down) {
            SurfaceEvent e;
            e.input.kind = SurfaceInput::Kind::Button; e.input.index = uint8_t(which); e.input.pressed = down;
            now += 30;
            shell->surface(e, now);
        };
        if (shift) edge(SurfaceButton::Shift, true);
        edge(b, true); edge(b, false);
        if (shift) edge(SurfaceButton::Shift, false);
    }
    bool settle() { // the take found its notes, or found none
        for (unsigned n = 0; n < 2000; ++n) {
            run(0.003);
            if (!look([](Context& c) { return c.note_job.busy(); }) && take() == State::Idle && ui().note_state != 1 && ui().note_state != 2) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }
};

double pluck(double t, double at, int key) {
    if (t < at) return 0;
    const double d = t - at, hz = 440 * std::pow(2.0, (key - 69) / 12.0);
    double v = 0;
    for (int h = 1; h <= 8; ++h) v += std::sin(2 * M_PI * hz * h * d) / h;
    return 0.2 * v * std::exp(-4 * d) * std::min(1.0, d * 500);
}
double two(double t) { return pluck(t, 0.25, 45) * (t < 0.75) + pluck(t, 0.75, 52); } // A2, then E3 half a second on

void onto(Rig& r, unsigned t) { r.look([&](Context& c) { c.select_track(t); c.open(PageId::Stage); c.open(PageId::Record); }); r.run(0.2); }
// LIVE, at the pace it is played: the finder has a thread of its own.
template <class Sound> void play(Rig& r, double seconds, Sound sound) {
    const auto begun = std::chrono::steady_clock::now();
    double at = 0;
    while (at < seconds) {
        for (unsigned f = 0; f < 128; ++f, at += 1.0 / dsp::sample_rate()) r.in[2 * f] = r.in[2 * f + 1] = int32_t(sound(at) * 2147483647.0);
        r.host->render(r.out.data(), 128, 1, r.in.data());
        r.now += 3;
        r.shell->lights(r.lights, r.now);
        std::this_thread::sleep_until(begun + std::chrono::duration<double>(at));
    }
}
void played_live(Rig& r) {
    r.look([](Context& c) { c.ui.settings.input.threshold = -30; c.ui.settings.input.notes = NoteTake {}; c.input_changed(); });
    onto(r, 0);
    r.press(SurfaceButton::TopRight, true);
    r.check(r.ui().live && r.ui().page == PageId::Record, "SHIFT + B3 turns LIVE on");
    std::vector<int> keys;
    const int run[] {45, 52, 50, 50, 57};
    bool none = true;
    for (int k : run) { play(r, 0.3, [k](double t) { return pluck(t, 0.02, k) * (t < 0.26); }); none = none && r.ui().live_key < 0; }
    for (int n = 4; n >= 0; --n) keys.push_back(r.ui().live_last[size_t(n)]);
    std::string heard;
    for (int k : keys) heard += std::to_string(k) + " ";
    r.check(std::equal(keys.begin(), keys.end(), run), "five plucks, five notes, one of them twice: " + heard);
    r.check(none, "each let go once it stops");
    play(r, 0.2, [](double t) { return pluck(t, 0.02, 45); });
    r.check(r.ui().live_key == 45, "a note sounds");
    r.look([](Context& c) { c.open(PageId::Stage); });
    play(r, 0.05, [](double) { return 0.0; });
    r.check(!r.ui().live && r.ui().live_key < 0, "leaving Record ends LIVE and its note");
    onto(r, 0);
    r.press(SurfaceButton::TopRight, true); play(r, 0.05, [](double) { return 0.0; });
    r.press(SurfaceButton::WheelPush); r.run(0.05);
    r.check(!r.ui().live && r.take() != State::Idle, "a take ends LIVE");
    r.press(SurfaceButton::WheelPush); r.run(0.05); r.press(SurfaceButton::WheelPush); r.settle();
    r.press(SurfaceButton::TopRight, true);
    r.look([](Context& c) { c.select_track(1); });
    r.run(0.05);
    r.check(!r.ui().live, "another track ends LIVE");
    onto(r, 3); r.press(SurfaceButton::TopRight, true);
    r.check(!r.ui().live, "none on a kit");
    // Seq Record keeps what LIVE plays.
    onto(r, 4);
    r.look([](Context& c) { c.ui.settings.input.threshold = -30; c.input_changed(); });
    r.press(SurfaceButton::TopRight, true);
    r.press(SurfaceButton::SeqRecord); r.press(SurfaceButton::Play);
    play(r, 0.9, [](double t) { return pluck(t, 0.3, 52) * (t < 0.8); });
    r.press(SurfaceButton::Stop);
    const auto kept = r.clip(4, r.picked(4));
    r.check(kept.events.size() == 1 && kept.events[0].key == 52, "SEQ RECORD keeps the note LIVE plays: " + std::to_string(kept.events.size()));
    r.look([](Context& c) { c.live_off(); });
    // Guitar and Bass alone.
    onto(r, 0);
    r.look([](Context& c) { c.ui.settings.input.notes.sound = NoteSound::Voice; });
    r.press(SurfaceButton::TopRight, true);
    r.check(!r.ui().live, "none with SOUND on Voice");
    r.look([](Context& c) { c.ui.settings.input.notes.sound = NoteSound::Bass; });
    r.press(SurfaceButton::TopRight, true);
    r.check(r.ui().live, "LIVE with SOUND on Bass");
    play(r, 0.5, [](double t) { return pluck(t, 0.02, 28); });
    r.check(r.ui().live_key == 28, "a bass's low E: " + std::to_string(int(r.ui().live_key)));
    r.look([](Context& c) { c.ui.settings.input.notes.sound = NoteSound::Piano; });
    r.run(0.05);
    r.check(!r.ui().live && r.ui().live_key < 0, "SOUND turned to Piano ends LIVE and its note");
    r.look([](Context& c) { c.ui.settings.input.notes = NoteTake {}; });
}

void pages(Rig& r) {
    for (unsigned t = 0; t < 3; ++t) {
        r.look([&](Context& c) { c.select_track(t); c.open(PageId::Stage); });
        r.press(SurfaceButton::SampleRecord);
        r.check(r.ui().page == PageId::Record, "SAMPLE RECORD opens Record on track " + std::to_string(t + 1));
        r.press(SurfaceButton::TopRight);
        r.check(r.ui().page == (t == 2 ? PageId::Record : PageId::Print), "B3 there: PRINT, nothing on a MIDI track");
        if (t != 2) r.press(SurfaceButton::SampleRecord);
        r.check(r.ui().page == PageId::Record, "the PRINT sheet closed: Record");
        r.press(SurfaceButton::SampleRecord);
        r.check(r.ui().page == PageId::Stage, "SAMPLE RECORD on Record goes back");
    }
    r.look([](Context& c) { c.select_track(3); c.open(PageId::Stage); });
    r.press(SurfaceButton::SampleRecord);
    r.check(r.ui().page == PageId::Record, "a kit: Record");
    app_profile().record_notes = false;
    r.look([](Context& c) { c.select_track(0); c.open(PageId::Stage); });
    r.press(SurfaceButton::SampleRecord);
    r.check(r.ui().page == PageId::Print, "an app without it: PRINT");
    r.press(SurfaceButton::SampleRecord);
    app_profile().record_notes = true;
}


void the_take(Rig& r) {
    onto(r, 0);
    r.look([](Context& c) { c.ui.settings.input.threshold = -20; c.input_changed(); });
    r.press(SurfaceButton::WheelPush); r.run(0.05);
    r.check(r.take() == State::Armed && r.host->recorder().slot() == TakeRecorder::note_slot && r.ui().note_state == 1, "Push arms a take of notes");
    r.press(SurfaceButton::WheelPush); r.run(0.05);
    r.check(r.take() == State::Recording, "Push again starts it at once");
    r.press(SurfaceButton::SampleRecord);
    r.check(r.ui().page == PageId::Record, "SAMPLE RECORD ends a take, Record stays");
    r.check(r.settle() && r.ui().note_state == 0 && std::string(r.ui().notice) == "No notes found", "a take of silence finds none");
    r.check(r.clip(0, 0).empty() && !r.look([](Context& c) { return c.edits.last() != nullptr; }), "and writes nothing, no step to undo");
    r.look([](Context& c) { c.ui.settings.input.threshold = InputConfig::threshold_min; c.input_changed(); });

    r.look([](Context& c) { auto& p = c.patterns.at[0][0]; p.feel.swing = 60; p.follow.other = 1; c.sync_pattern(0, 0); });
    const Pattern before = r.clip(0, 0);
    r.press(SurfaceButton::WheelPush); r.run(1.5, two);
    r.press(SurfaceButton::WheelPush);
    r.check(r.settle() && r.ui().note_state == 3, "two notes played: written");
    Pattern made = r.clip(0, 0);
    r.check(made.events.size() == 2 && made.events[0].key == 45 && made.events[1].key == 52, "the two notes are in the clip");
    if (made.events.size() == 2) r.check(made.events[0].tick == 0 && std::abs(int(made.events[1].tick) - 960) < 48, "from the first one, a beat apart");
    r.check(made.feel == before.feel && made.follow == before.follow && made.length == 3840 && !made.free, "the clip keeps its feel and its follow");
    r.look([](Context& c) { c.undo(); });
    r.check(r.clip(0, 0) == before, "one undo empties it");

    // Its clip in use: the next that holds nothing, and undo goes back to the one picked before.
    r.look([](Context& c) { Event e; e.key = 60; c.patterns.at[0][0].add(e); MotionPoint m; m.param = 3; c.patterns.at[0][1].write_motion(m); c.sync_pattern(0, 0); c.sync_pattern(0, 1); });
    r.press(SurfaceButton::WheelPush); r.run(1.5, two); r.press(SurfaceButton::WheelPush);
    r.settle();
    r.check(r.clip(0, 2).events.size() == 2 && r.picked(0) == 2, "a clip with Motion only is not empty: the third");
    r.look([](Context& c) { c.undo(); });
    r.check(r.clip(0, 2).empty() && r.picked(0) == 0, "undo goes back to the clip picked before");
}

void refused(Rig& r) {
    auto says = [&](const char* words, const std::string& what) {
        r.press(SurfaceButton::WheelPush);
        r.check(std::string(r.ui().notice) == words, what + ": " + r.ui().notice);
        r.run(0.05);
        r.check(r.take() == State::Idle && r.ui().note_state == 0, what + ": nothing armed");
    };
    onto(r, 4);
    r.look([](Context& c) { for (auto& p : c.patterns.at[4]) { Event e; e.key = 60; p.add(e); } });
    says("No empty clip", "every clip full");
    onto(r, 5);
    r.look([](Context& c) { c.ui.settings.input.source = InputSource::Track; c.ui.settings.input.track = 5; c.input_changed(); });
    says("Same track", "the track itself as the source");
    r.look([](Context& c) { c.ui.settings.input.source = InputSource::Rear; c.project.tempo = 1100; c.ui.settings.input.length = rec_free; c.input_changed(); });
    r.look([](Context& c) { while (rec_bars(c.ui.settings.input.length) != 32) ++c.ui.settings.input.length; c.input_changed(); });
    says("60 s max", "32 bars at 110 BPM");
    r.look([](Context& c) { c.project.tempo = 1200; c.ui.settings.input.length = rec_free; c.input_changed(); c.prints.freeze[5].state = FreezeState::Frozen; });
    r.press(SurfaceButton::WheelPush); r.run(0.05);
    r.check(r.ui().ask == UiState::Ask::Unfreeze && r.take() == State::Idle, "a frozen track asks first");
    r.look([](Context& c) { c.ui.ask = UiState::Ask::None; c.prints.freeze[5].state = FreezeState::None; });
}

void lengths(Rig& r) {
    onto(r, 0);
    const double tick = dsp::sample_rate() * 60.0 / 120 / 960;
    auto armed = [&](double ticks, const std::string& what) {
        r.press(SurfaceButton::WheelPush); r.run(0.02);
        r.check(std::fabs(double(r.host->recorder().length()) * dsp::sample_rate() / dsp::model_rate - ticks * tick) < 4, what);
        r.press(SurfaceButton::WheelPush); r.settle();
    };
    r.look([](Context& c) { c.ui.settings.input.length = rec_seq; c.input_changed(); });
    armed(3840, "Seq with nothing else playing: one bar");
    r.look([](Context& c) { auto& p = c.patterns.at[1][0]; p.length = 4 * 3840; p.free = false; Event e; e.key = 60; p.add(e); c.sync_pattern(1, 0); });
    armed(4 * 3840, "Seq: as long as the clip on track 2");
    // Playing: from where that clip comes round, and each note where it fell in it.
    r.look([](Context& c) { auto& p = c.patterns.at[1][0]; p.length = 3840; c.sync_pattern(1, 0); c.send({Type::Play}); });
    r.run(0.3);
    r.press(SurfaceButton::WheelPush); r.run(0.02);
    r.check(r.take() == State::Cued, "Seq while playing waits for the loop");
    while (r.take() == State::Cued) r.run(0.003);
    r.run(1.9, two); r.run(0.3);
    r.settle();
    const unsigned into = r.picked(0);
    const auto made = r.clip(0, into);
    r.check(made.events.size() == 2 && made.length == 3840, "the loop's length");
    if (made.events.size() == 2) r.check(std::abs(int(made.events[0].tick) - 480) < 60, "tick 0 is where the loop came round: " + std::to_string(made.events[0].tick));
    r.look([](Context& c) { c.undo(); });
    r.run(0.2);
    // Push while it waits: from the first note, as a take that starts at once.
    r.press(SurfaceButton::WheelPush); r.run(0.02);
    r.check(r.take() == State::Cued, "waits for the loop again");
    r.press(SurfaceButton::WheelPush); r.run(1.9, two); r.run(0.3);
    r.settle();
    const auto pushed = r.clip(0, r.picked(0));
    r.check(pushed.events.size() == 2 && pushed.events[0].tick == 0, "started by hand: tick 0 is the first note");
    r.look([](Context& c) { c.undo(); c.send({Type::Stop}); c.ui.settings.input.length = rec_free; c.input_changed(); });
    r.run(0.1);
}

void meanwhile(Rig& r) {
    auto record = [&](unsigned t) { onto(r, t); r.press(SurfaceButton::WheelPush); r.run(1.5, two); };
    auto notes = [&](unsigned t) { size_t n = 0; for (unsigned p = 0; p < pattern_count; ++p) n += r.clip(t, p).events.size(); return n; };
    size_t had0 = notes(0), had2 = notes(2);
    record(0); r.press(SurfaceButton::WheelPush);
    r.look([](Context& c) { c.select_track(2); });
    r.settle();
    r.check(notes(0) == had0 + 2 && notes(2) == had2, "another track picked meanwhile: the notes are on the first");
    r.look([](Context& c) { c.undo(); });

    record(0);
    r.look([](Context& c) { Event e; e.key = 70; auto& p = c.patterns.at[0][c.note_target.pattern]; p.add(e); c.sync_pattern(0, c.note_target.pattern); });
    r.press(SurfaceButton::WheelPush); r.settle();
    r.check(notes(0) == had0 + 1 && std::string(r.ui().notice) == "Clip in use", "its clip filled meanwhile: nothing written");

    had0 = notes(0);
    record(0);
    r.look([](Context& c) { c.load_sound(0, EngineKind::Midi, 0); });
    r.press(SurfaceButton::WheelPush); r.settle();
    r.check(notes(0) == had0 && r.ui().note_state == 0, "another engine on the track meanwhile: nothing written");
    r.look([](Context& c) { c.load_sound(0, EngineKind::Plugin, 0); });

    record(0); // the track moved: the notes go with it
    had2 = notes(2);
    r.look([](Context& c) { trade_tracks(c, 0, 2); });
    r.press(SurfaceButton::WheelPush); r.settle();
    r.check(notes(2) == had0 + 2 && notes(0) == had2, "the track moved meanwhile: the notes go with it");
    r.look([](Context& c) { c.undo(); trade_tracks(c, 0, 2); });

    record(0);
    r.look([](Context& c) { const Project p = c.project; c.switch_to(p, PatternBank(c.patterns), {}); });
    r.run(0.1); r.settle();
    r.check(notes(0) == had0 && !r.look([](Context& c) { return c.note_target.on; }) && r.take() == State::Idle, "another project meanwhile: the take is let go");
}

// A soft note under a loud one: left out at SENSITIVITY 50, there at 100.
double soft(double t) { return pluck(t, 0.25, 45) * (t < 0.75) + pluck(t, 0.75, 52) * (t < 1.2) + 0.05 * pluck(t, 1.2, 64); }

double hum(double t) { double v = 0; for (int h = 1; h < 12; ++h) v += std::sin(2 * M_PI * 50 * h * t + h) / h; return 0.003 * v; }

// Nothing strong enough at this SENSITIVITY: the take is kept and the knob still brings its notes in.
void faint(Rig& r) {
    using K = Binding::Kind;
    onto(r, 0);
    const unsigned into = r.look([](Context& c) { return unsigned(c.note_clip(0)); });
    const Pattern before = r.clip(0, into);
    auto steps = [&] { return r.look([](Context& c) { return unsigned(c.edits.size()); }); };
    const unsigned had = steps();
    for (bool poly : {false, true}) {
        r.look([&](Context& c) { c.ui.settings.input.notes.poly = poly; });
        r.press(SurfaceButton::WheelPush); r.run(3, hum); r.press(SurfaceButton::WheelPush);
        r.check(r.settle() && std::string(r.ui().notice) == "No notes found" && r.clip(0, into) == before && steps() == had, "a take of hum: nothing written, " + std::string(r.ui().notice));
    }
    r.look([](Context& c) { c.ui.settings.input.notes.poly = false; c.ui.settings.input.notes.sensitivity = 0; });
    r.press(SurfaceButton::WheelPush); r.run(1.5, two); r.press(SurfaceButton::WheelPush);
    r.check(r.settle() && r.ui().note_state == 3 && r.ui().note_knobs == 2, "only faint notes: SENSITIVITY is there");
    r.check(r.clip(0, into) == before && steps() == had, "nothing written yet");
    r.check(r.look([](Context& c) { return c.note_picture && c.note_picture->clip.events.empty() && c.note_picture->left_out.size() >= 2; }), "they are drawn as left out");
    r.run(0.3);
    r.look([](Context& c) { c.note_set(K::NoteSensitivity, 50); });
    r.run(0.1);
    r.check(r.clip(0, into).events.size() == 2 && steps() == had + 1 && r.ui().note_state == 3, "turned up: the two notes, one step");
    r.look([](Context& c) { c.note_set(K::NoteSensitivity, 45); });
    r.check(steps() == had + 1, "and no more steps");
    r.look([](Context& c) { c.note_set(K::NoteSensitivity, 50); c.undo(); });
    r.run(0.05);
    r.check(r.clip(0, into) == before && r.ui().note_state == 0, "one undo");
    // The clip filled before the knob turns: left alone.
    r.look([](Context& c) { c.ui.settings.input.notes.sensitivity = 0; });
    r.press(SurfaceButton::WheelPush); r.run(1.5, two); r.press(SurfaceButton::WheelPush); r.settle();
    r.look([&](Context& c) { Event e; e.key = 71; c.patterns.at[0][into].add(e); c.sync_pattern(0, into); c.note_set(K::NoteSensitivity, 50); });
    r.run(0.05);
    r.check(r.clip(0, into).events.size() == 1 && r.ui().note_state == 0, "its clip filled meanwhile: left alone");
    r.look([&](Context& c) { c.patterns.at[0][into] = before; c.sync_pattern(0, into); });
}

void knobs(Rig& r) {
    using K = Binding::Kind;
    auto kinds = [&] { return r.look([](Context& c) { const auto k = page_bindings(c.project, c.ui, c.pattern()); return std::array<K, 3> {k[0].kind, k[1].kind, k[2].kind}; }); };
    const std::array<K, 3> input {K::RecSource, K::RecLength, K::RecThreshold}, notes {K::NoteSound, K::NotePlay, K::NoteBends}, after {K::NoteSensitivity, K::NotePlay, K::NoteBends};
    auto set = [&](K k, int v) { r.look([&](Context& c) { c.note_set(k, v); }); r.run(0.02); };
    auto held = [&] { return r.look([](Context& c) { return c.note_job.held(); }); };
    auto record = [&] { r.press(SurfaceButton::WheelPush); r.run(1.8, soft); r.press(SurfaceButton::WheelPush); r.settle(); };
    onto(r, 0);
    r.check(kinds() == input, "before a take: the input's");
    r.press(SurfaceButton::TopLeft, true);
    r.check(kinds() == notes, "Shift + B1: NOTES");
    r.press(SurfaceButton::TopLeft, true);
    r.check(kinds() == input, "and back");

    set(K::NoteSound, int(NoteSound::Voice)); set(K::NotePlay, 1);
    r.check(!r.ui().settings.input.notes.poly, "Voice: PLAY stays at Mono");
    set(K::NoteSound, int(NoteSound::Guitar));

    const Pattern before = r.clip(0, 0);
    record();
    r.check(kinds() == after && held(), "a clip written: SENSITIVITY, PLAY, BENDS");
    r.press(SurfaceButton::TopLeft, true); r.check(kinds() == notes, "from there NOTES");
    r.press(SurfaceButton::TopLeft, true); r.check(kinds() == input, "then the input's");
    r.press(SurfaceButton::TopLeft, true); r.check(kinds() == after, "then SENSITIVITY again");

    const size_t few = r.clip(0, 0).events.size();
    const unsigned steps = r.look([](Context& c) { return unsigned(c.edits.size()); });
    r.check(r.look([](Context& c) { return c.note_picture && !c.note_picture->left_out.empty(); }), "the soft note is drawn as left out");
    r.look([](Context& c) { c.note_set(K::NoteSensitivity, 100); });
    r.check(!r.look([](Context& c) { return c.note_job.busy(); }), "SENSITIVITY does not hear the take again");
    const size_t more = r.clip(0, 0).events.size();
    r.check(more > few, "SENSITIVITY 100 adds the soft note: " + std::to_string(few) + " to " + std::to_string(more));
    r.check(r.look([](Context& c) { return unsigned(c.edits.size()); }) == steps, "no undo step of its own");
    set(K::NoteSensitivity, 50);
    r.check(r.clip(0, 0).events.size() == few, "and 50 takes it out again");
    r.check(r.look([](Context& c) { c.note_set(K::NotePlay, 1); return c.note_job.busy(); }), "PLAY hears it again");
    r.settle();
    r.check(r.ui().note_state == 3 && !r.clip(0, 0).empty() && r.look([](Context& c) { return unsigned(c.edits.size()); }) == steps, "Poly: written again, the same step");
    set(K::NotePlay, 0); r.settle();
    set(K::NoteSound, int(NoteSound::Bass)); r.settle();
    r.check(r.clip(0, 0).events.size() >= 2, "SOUND hears it again too");
    set(K::NoteSound, int(NoteSound::Guitar)); r.settle();
    r.look([](Context& c) { c.undo(); });
    r.check(r.clip(0, 0) == before, "one undo empties the clip");
    r.run(0.05);
    r.check(kinds() == input && !held(), "undone: the knobs are the input's, the sound let go");
    set(K::NoteSensitivity, 100);
    r.check(r.clip(0, 0) == before, "and SENSITIVITY writes nothing");
    set(K::NoteSensitivity, 50);

    record();
    // A note moved by hand: not touched again, even by a turn that comes before the shell has looked.
    r.look([](Context& c) { c.patterns.at[0][0].events[0].key = 99; c.sync_pattern(0, 0); c.note_set(K::NoteSensitivity, 100); });
    r.check(r.clip(0, 0).events[0].key == 99, "edited by hand: the clip is not touched");
    r.run(0.05);
    r.check(kinds() == input && !held(), "edited by hand: the input's knobs");
    r.look([](Context& c) { c.note_set(K::NoteSensitivity, 50); });

    record();
    r.look([](Context& c) { c.select_track(1); });
    r.run(0.05);
    r.check(kinds() == input && !held(), "another track: the input's knobs");
    r.look([](Context& c) { c.select_track(0); });
    record();
    r.look([](Context& c) { c.open(PageId::Stage); });
    r.run(0.05);
    r.check(!held() && r.ui().note_state == 0, "Record left: the sound is let go");
    onto(r, 0);
    r.check(kinds() == input, "and back on it the input's knobs");
    record();
    r.press(SurfaceButton::WheelPush); r.run(0.05);
    r.check(kinds() == input && !held(), "a new take: the input's knobs");
    r.press(SurfaceButton::WheelPush); r.settle();

    // Nothing found on hearing it again: the clip keeps what it had.
    record();
    const unsigned into = r.picked(0);
    const Pattern had = r.clip(0, into);
    r.look([](Context& c) { c.rewrite_notes(std::make_shared<HeardNotes>()); });
    r.check(r.clip(0, into) == had && !had.empty(), "no notes found the second time: the clip stays");
    // Only faint ones that time: SENSITIVITY works on those, not on what was heard before.
    auto again = std::make_shared<HeardNotes>();
    again->rate = 44100; again->frames = 44100;
    again->notes = {AudioNote {0, 22050, 33, 100, 0.6f}};
    r.look([&](Context& c) { c.rewrite_notes(again); });
    r.check(r.clip(0, into) == had, "only faint ones the second time: the clip stays");
    set(K::NoteSensitivity, 100);
    r.check(r.clip(0, into).events.size() == 1 && r.clip(0, into).events[0].key == 33, "SENSITIVITY brings in what was heard last");
    set(K::NoteSensitivity, 50);
}

// E4 bent up two semitones and back.
double bent(double t) {
    static double phase = 0, before = 0;
    if (t < before) phase = 0;
    const double d = t - 0.2, up = std::clamp(std::min((d - 0.2) / 0.2, (0.9 - d) / 0.2), 0.0, 1.0);
    phase += 440 * std::pow(2.0, (64 + 2 * up - 69) / 12) * (t - before);
    before = t;
    if (d < 0 || d > 1.2) return 0;
    double v = 0;
    for (int h = 1; h <= 8; ++h) v += std::sin(2 * M_PI * h * phase) / h;
    return 0.2 * v * std::exp(-1.5 * d) * std::min(1.0, d * 500);
}

void bend_lanes(Rig& r) {
    using K = Binding::Kind;
    struct Lane { unsigned track; int param, high, centre; };
    for (const Lane& lane : {Lane {0, int(motion_bend), 63, 0}, Lane {1, int(motion_bend), 63, 0}, Lane {2, int(midi_track::Bend), 127, 64}}) {
        const std::string who = "track " + std::to_string(lane.track + 1) + ": ";
        r.look([](Context& c) { c.ui.settings.input.notes.bends = NoteBends::Bend; c.ui.settings.input.notes.range = 0; });
        onto(r, lane.track);
        const unsigned p = r.picked(lane.track);
        const Pattern before = r.clip(lane.track, p);
        auto values = [&] { std::vector<int> v; for (const auto& m : r.clip(lane.track, p).motion) if (int(m.param) == lane.param) v.push_back(m.value); return v; };
        auto most = [&] { int top = -999; for (int v : values()) top = std::max(top, v); return top; };
        r.press(SurfaceButton::WheelPush); r.run(1.8, bent); r.press(SurfaceButton::WheelPush);
        r.check(r.settle() && r.ui().note_state == 3 && r.clip(lane.track, p).events.size() == 1, who + "one note, " + std::to_string(r.clip(lane.track, p).events.size()));
        r.check(most() == lane.high && !values().empty() && values().back() == lane.centre, who + "its lane up and back, " + std::to_string(most()));
        r.look([](Context& c) { c.note_set(K::NoteRange, 3); }); // 12 semitones; a keygroup's stays 2
        const int far = lane.track == 1 ? lane.high : lane.centre + 11;
        r.check(std::abs(most() - far) <= 1, who + "its range, " + std::to_string(most()));
        r.look([](Context& c) { c.note_set(K::NoteBends, int(NoteBends::Steps)); });
        const auto steps = r.clip(lane.track, p);
        r.check(steps.events.size() == 3 && steps.events[1].key == 66 && values().empty(), who + "Steps: three notes, no lane");
        r.look([](Context& c) { c.note_set(K::NoteBends, int(NoteBends::Off)); });
        r.check(r.clip(lane.track, p).events.size() == 1 && values().empty(), who + "Off: one note, no lane");
        r.look([](Context& c) { c.note_set(K::NoteBends, int(NoteBends::Bend)); });
        r.check(!values().empty(), who + "Bend again");
        r.look([](Context& c) { c.undo(); });
        r.check(r.clip(lane.track, p) == before, who + "one undo takes notes and lane");
    }
}

void recall(Rig& r) {
    auto recall = [&] { r.press(SurfaceButton::SampleRecord, true); };
    auto samples = [&] { return r.look([](Context& c) { unsigned n = 0; for (unsigned k = 0; k < sample_slots; ++k) n += c.project.samples[k].used(); return n; }); };
    auto& ring = r.host->recall();
    r.look([](Context& c) { c.select_track(0); c.open(PageId::Stage); });
    ring.restart();
    recall();
    r.check(std::string(r.ui().notice) == "Nothing to recall", "nothing played: " + std::string(r.ui().notice));
    app_profile().record_notes = false; // Ableton Move
    r.run(0.5);
    recall();
    r.check(std::string(r.ui().notice) == "Kit tracks only", "an app without it: as before");
    app_profile().record_notes = true;

    r.run(1.5, two); r.run(0.3);
    const unsigned had = samples();
    recall();
    r.check(r.ui().page == PageId::Record && r.ui().note_state == 2, "the last phrase: Record opens, its notes being found");
    r.check(r.settle() && r.ui().note_state == 3 && r.ui().note_knobs == 2, "then the knobs after a take");
    const Pattern made = r.clip(0, 0);
    r.check(made.events.size() == 2 && made.events[0].key == 45 && made.events[0].tick == 0 && made.events[1].key == 52, "the phrase played, from its first note");
    r.check(samples() == had && r.ui().rec_slot < 0 && r.take() == State::Idle, "no sample, no pad");
    recall();
    r.settle();
    r.check(r.clip(0, 1).events.size() == 2 && r.clip(0, 0) == made, "again: the next empty clip");
    r.look([](Context& c) { c.undo(); });
    r.check(r.clip(0, 1).empty(), "one undo");

    // Longer than a take may be: its last 60 s. 20 s of a low note over and over, then 70 s of a higher one.
    r.look([](Context& c) { c.open(PageId::Stage); });
    r.check(ring.make(240), "a ring of 4 minutes");
    const double rate = ring.rate();
    std::vector<float> block(1024);
    for (uint64_t f = 0; f < uint64_t(90 * rate); f += block.size()) {
        for (size_t n = 0; n < block.size(); ++n) { const double t = double(f + n) / rate; block[n] = float(pluck(std::fmod(t, 0.5), 0, t < 20 ? 40 : 57)); }
        ring.write(block.data(), block.data(), unsigned(block.size()));
    }
    recall();
    r.check(r.settle(), "a long phrase settles");
    const Pattern last = r.clip(0, r.picked(0));
    bool low = false;
    for (const auto& e : last.events) low |= e.key == 40;
    r.check(last.length == 30 * 3840 && last.events.size() >= 110 && !low, "its last 60 s: " + std::to_string(last.length / 3840) + " bars, " + std::to_string(last.events.size()) + " notes");

    r.look([](Context& c) { c.select_track(4); for (auto& p : c.patterns.at[4]) { Event e; e.key = 60; p.add(e); } });
    recall();
    r.check(std::string(r.ui().notice) == "No empty clip", "every clip full: " + std::string(r.ui().notice));
}

void the_pads(Rig& r) {
    onto(r, 5);
    auto context = [&] { return r.look([](Context& c) { return c.record_keys(); }); };
    r.look([](Context& c) { c.ui.settings.input.source = InputSource::Rear; c.input_changed(); });
    r.press(SurfaceButton::WheelPush); r.run(0.02);
    r.check(!context(), "a take from the jacks: the pads play the track");
    r.press(SurfaceButton::WheelPush); r.settle();
    r.look([](Context& c) { c.ui.settings.input.source = InputSource::Track; c.ui.settings.input.track = 3; c.input_changed(); });
    r.check(!context(), "SOURCE Track, no take: the track");
    r.press(SurfaceButton::WheelPush); r.run(0.02);
    r.check(context(), "a take from a track: the pads play the source");
    r.press(SurfaceButton::WheelPush); r.settle();
}
} // namespace

// The guitar note network (shell/note_program.h), a script in its place: the notes it names, two semitones over those
// played, so it is seen whose they are.
struct Script {
    std::filesystem::path folder = std::filesystem::temp_directory_path() / ("melodee-notes-check-" + std::to_string(::getpid()));
    std::filesystem::path work = folder / "work";
    Script() {
        std::filesystem::create_directories(folder);
        for (const char* name : {"guitar.onnx", "piano.onnx"}) std::ofstream(folder / name) << "no weights";
        setenv("MELODEE_NOTES_PROGRAM", program().c_str(), 1);
        setenv("MELODEE_NOTES_WORK", work.c_str(), 1);
    }
    ~Script() {
        unsetenv("MELODEE_NOTES_PROGRAM"); unsetenv("MELODEE_NOTES_WORK");
        std::error_code error;
        std::filesystem::remove_all(folder, error);
    }
    std::string program() const { return (folder / "melodee-notes").string(); }
    void does(const std::string& lines) const {
        std::ofstream(folder / "melodee-notes") << "#!/bin/sh\necho run >> '" << (folder / "runs").string() << "'\nbasename \"$1\" > '" << (folder / "model").string() << "'\nwc -c < \"$2\" > '" << (folder / "bytes").string() << "'\n" << lines << "\n";
    }
    unsigned runs() const { std::ifstream in(folder / "runs"); unsigned n = 0; for (std::string line; std::getline(in, line);) ++n; return n; }
    long bytes() const { std::ifstream in(folder / "bytes"); long n = 0; in >> n; return n; }
    std::string model() const { std::ifstream in(folder / "model"); std::string name; in >> name; return name; }
    bool clean() const { return !std::filesystem::exists(work); }
};
const char* const finds = "echo 'progress 0'; echo 'start 0.25 47 2'; echo 'start 0.75 54 2'; echo 'start 0.75 59 0.6'; echo 'progress 100'; echo done";

void program(Rig& r) {
    Script script;
    std::vector<float> sound(16000);
    auto run = [&](const std::string& lines, double patience = 5, bool room = true) {
        script.does(lines);
        std::vector<NoteStart> out {{9, 9, 9}};
        NoteProgram where;
        where.patience = patience;
        where.room = room ? [](uint64_t) { return true; } : [](uint64_t) { return false; };
        HearStatus status;
        const auto end = run_note_program(where, sound, out, &status);
        r.check(script.clean(), "nothing left in RAM after: " + lines);
        if (end != NoteProgramEnd::Done) r.check(out.empty(), "no starts from: " + lines);
        else r.check(status.done == 1 && out.size() == 3 && out[0].key == 47 && std::fabs(out[1].seconds - 0.75) < 1e-6 && std::fabs(out[2].strength - 0.6f) < 1e-6f, "its starts, all of them");
        return end;
    };
    using End = NoteProgramEnd;
    r.check(run(finds) == End::Done && script.bytes() == 64000, "the program is given the sound and its starts are read");
    r.check(run(std::string(finds) + "; exit 1") == End::Failed, "an error at its end");
    r.check(run("echo 'start 0.25 47 2'") == End::Failed, "ended without done");
    r.check(run("echo 'start 0.25 47 2'; kill -9 $$") == End::Failed, "killed");
    for (const char* line : {"start x y z", "start 1 2", "start 1 200 1", "start -1 50 1", "start nan 50 1", "start 1 50 -2", "start 700 50 1"})
        r.check(run(std::string("echo '") + line + "'; echo done") == End::Failed, std::string("rubbish: ") + line);
    r.check(run("exec sleep 20", 0.3) == End::Failed, "one that says nothing is ended");
    const auto quick = [&](const std::string& lines, double patience, End wanted, const std::string& what) {
        const auto from = std::chrono::steady_clock::now();
        const End end = run(lines, patience);
        r.check(end == wanted && std::chrono::steady_clock::now() - from < std::chrono::seconds(4), what);
    };
    quick("exec sleep 6 >&- 2>&-", 1, End::Failed, "one that stops talking and stays is ended");
    quick(std::string("sleep 6 & ") + finds, 1, End::Done, "another program that holds its line does not matter");
    quick(std::string(finds) + "; exec sleep 6", 1, End::Done, "done, and slow to leave: its starts count");
    quick("end=$(($(date +%s) + 6)); while [ $(date +%s) -lt $end ]; do echo rubbish; done", 0.5, End::Failed, "rubbish without end is no word from it");
    const auto loop = script.folder / "libonnxruntime.so.1";
    std::filesystem::create_symlink(loop, loop);
    r.check(run(finds) == End::Failed, "a library that cannot be read");
    std::filesystem::remove(loop);
    const unsigned had = script.runs();
    r.check(run(finds, 5, false) == End::NoMemory && script.runs() == had, "not started without the memory");
    std::filesystem::remove(script.folder / "guitar.onnx");
    r.check(run(finds) == End::NotThere && script.runs() == had, "no network beside it");
    std::filesystem::remove(script.program());
    std::vector<NoteStart> out;
    r.check(run_note_program(NoteProgram {}, sound, out, nullptr) == End::NotThere, "no program");
    script.does("exec sleep 20");
    std::ofstream(script.folder / "guitar.onnx") << "again";
    HearStatus status;
    std::thread stopper([&] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); status.stop = true; });
    const auto began = std::chrono::steady_clock::now();
    r.check(run_note_program(NoteProgram {}, sound, out, &status) == End::Stopped && std::chrono::steady_clock::now() - began < std::chrono::seconds(2), "called off: ended at once");
    stopper.join();
    r.check(script.clean(), "and nothing left in RAM");
}

void network(Rig& r) {
    using K = Binding::Kind;
    Script script;
    auto set = [&](K kind, int value) { r.look([&](Context& c) { c.note_set(kind, value); }); };
    auto record = [&] { r.press(SurfaceButton::WheelPush); r.run(1.5, two); r.press(SurfaceButton::WheelPush); return r.settle(); };
    auto into = [&] { return r.look([](Context& c) { return unsigned(c.note_target.pattern); }); };
    auto keys = [&] { std::string words; for (const auto& e : r.clip(0, into()).events) words += std::to_string(e.key) + " "; return words; };
    auto undo = [&] { r.look([](Context& c) { c.undo(); }); r.press(SurfaceButton::SampleRecord); onto(r, 0); };
    auto said = [&] { return std::string(r.ui().notice); };
    onto(r, 0);
    set(K::NoteSound, int(NoteSound::Guitar)); set(K::NotePlay, 0);
    script.does(finds);
    r.check(record() && keys() == "47 54 ", "Guitar: the network's notes, not " + keys());
    r.check(said().find("basic") == std::string::npos, "and no word of basic notes: " + said());
    set(K::NotePlay, 1); r.settle();
    r.check(keys() == "47 54 " && script.runs() == 1, "Poly: heard again without the program");
    set(K::NoteSensitivity, 100);
    r.check(keys() == "47 54 59 " && script.runs() == 1, "SENSITIVITY brings the faint one in: " + keys());
    set(K::NoteSensitivity, 50);
    for (NoteSound sound : {NoteSound::Voice, NoteSound::Bass, NoteSound::Other}) { set(K::NoteSound, int(sound)); r.settle(); }
    r.check(keys() == "45 52 " && script.runs() == 1, "Voice, Bass and Other never use it: " + keys());
    set(K::NoteSound, int(NoteSound::Guitar)); r.settle();
    r.check(keys() == "47 54 " && script.runs() == 1 && script.model() == "guitar.onnx", "Guitar again: its starts were kept");
    script.does("echo 'start 0.25 24 2'; echo 'start 0.75 100 2'; echo done");
    set(K::NoteSound, int(NoteSound::Piano)); r.settle();
    r.check(keys() == "24 100 " && script.runs() == 2 && script.model() == "piano.onnx", "Piano: its own network, all its keys: " + keys() + script.model());
    r.check(said().find("basic") == std::string::npos, "and no word of basic notes: " + said());
    set(K::NoteBends, int(NoteBends::Bend));
    r.check(r.look([](Context& c) { return c.ui.settings.input.notes.bends; }) == NoteBends::Off, "BENDS stays as it was: a piano has none");
    for (NoteSound sound : {NoteSound::Guitar, NoteSound::Piano}) {
        set(K::NoteSound, int(sound)); r.settle();
        r.check(keys() == (sound == NoteSound::Piano ? "24 100 " : "47 54 ") && script.runs() == 2, "back and forth: each network's starts were kept: " + keys());
    }
    set(K::NoteSound, int(NoteSound::Guitar)); r.settle();
    undo();
    script.does(finds);
    r.check(record() && script.runs() == 3, "another take runs it again");
    undo();

    for (const char* lines : {"exit 1", "kill -9 $$", "echo 'start x y z'; echo done"}) {
        script.does(lines);
        const unsigned had = script.runs();
        r.check(record() && keys() == "45 52 " && said().find("2 basic") != std::string::npos, std::string(lines) + ": the notes found without it, and said so: " + keys() + said());
        set(K::NotePlay, 0); r.settle();
        r.check(script.runs() == had + 1, "it is not tried again on the same take");
        set(K::NotePlay, 1); r.settle();
        undo();
    }
    script.does(finds);
    std::filesystem::remove(script.folder / "piano.onnx");
    set(K::NoteSound, int(NoteSound::Piano));
    r.check(record() && keys() == "45 52 " && said().find("2 basic") != std::string::npos, "no piano network on the card: found without it, and said so: " + keys() + said());
    set(K::NoteSound, int(NoteSound::Guitar)); r.settle();
    r.check(keys() == "47 54 ", "Guitar has its own still: " + keys());
    undo();
    std::filesystem::remove(script.program());
    r.check(record() && keys() == "45 52 " && said().find("2 basic") != std::string::npos, "no program on the card: the same");
    undo();

    script.does("echo 'progress 40'; sleep 1; echo 'start 0.25 47 2'; echo 'start 0.75 54 2'; echo 'start 0.75 59 2'; echo done");
    auto begin = [&] { // a take whose notes are being found
        r.press(SurfaceButton::WheelPush); r.run(1.5, two); r.press(SurfaceButton::WheelPush);
        for (unsigned n = 0; n < 200 && !r.look([](Context& c) { return c.ui.note_state == 2 && c.note_job.progress() > 0.3f; }); ++n) { r.run(0.003); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
        return r.ui().note_state == 2;
    };
    const unsigned once = script.runs();
    set(K::NotePlay, 0);
    r.check(begin(), "it runs");
    set(K::NotePlay, 1);
    r.settle();
    r.check(script.runs() == once + 1 && keys() == "47 54 59 ", "PLAY turned meanwhile: not begun again, and Poly's notes: " + keys());
    undo();
    script.does("echo 'progress 40'; exec sleep 20");
    const size_t steps = r.look([](Context& c) { return size_t(c.edits.size()); });
    r.check(begin(), "it runs");
    const float shown = r.look([](Context& c) { return c.note_job.progress(); });
    r.check(shown > 0.3f && shown < 0.5f, "the bar shows how far it is: " + std::to_string(shown));
    r.look([](Context& c) { c.note_finding_at = c.now; });
    r.press(SurfaceButton::WheelPush);
    r.check(r.ui().note_state == 2 && said() == "Busy", "a second Push by mistake calls nothing off: " + said());
    r.run(2);
    r.press(SurfaceButton::WheelPush);
    r.check(r.ui().note_state == 0 && said() == "Stopped", "Push calls it off: " + said());
    script.does(finds);
    r.check(record() && keys() == "47 54 ", "the next take is heard, nothing of the last one: " + keys());
    undo();
    r.check(r.look([](Context& c) { return size_t(c.edits.size()); }) == steps, "nothing else was written");
    script.does("exec sleep 20");
    r.check(begin() || r.ui().note_state == 2, "it runs again");
    r.look([](Context& c) { const Project p = c.project; c.switch_to(p, PatternBank(c.patterns), {}); });
    for (unsigned n = 0; n < 200 && !script.clean(); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    r.check(script.clean() && r.ui().note_state == 0, "another project: it is ended");

    script.does(finds); // a take of hum is not worth the wait
    const unsigned had = script.runs();
    onto(r, 0);
    r.press(SurfaceButton::WheelPush); r.run(1.5, hum); r.press(SurfaceButton::WheelPush); r.settle();
    r.check(script.runs() == had && said() == "No notes found", "nothing but hum: not started: " + said());
}

int record_notes_check() {
    unsigned failed = 0;
    for (auto* part : {played_live, pages, the_take, refused, lengths, meanwhile, faint, knobs, bend_lanes, recall, the_pads, program, network}) { auto rig = std::make_unique<Rig>(); part(*rig); failed += rig->failed; }
    std::printf(failed ? "RECORD_NOTES failed=%u\n" : "record notes ok\n", failed);
    return failed ? 1 : 0;
}

} // namespace melodee
