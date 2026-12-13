// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/input_route.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/note_jobs.h"
#include "melodee/engine/engine_host.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/context.h"
#include "melodee/shell/features.h"
#include "melodee/shell/sample_mode.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace melodee {
using looper::Do;
using Type = Command::Type;

namespace {
std::string loop_name(unsigned loop) { return "L" + std::to_string(loop % loop_tracks + 1); }

// What the audio thread refused, said once, after the loop's name ("L1 · too long"): two words at most.
const char* refusal(looper::Error e) {
    switch (e) {
    case looper::Error::NoMemory: return "memory loading"; // the Looper's memory still coming
    case looper::Error::Locked: return "not now";          // not in the state the loop is in (recording, nothing to undo)
    case looper::Error::TooLong: return "too long";        // at this tempo
    case looper::Error::Tempo: return "wrong tempo";       // the loop cannot fit this tempo
    case looper::Error::Busy: return "busy";
    case looper::Error::Growing: return "press again";     // longer memory being made
    case looper::Error::NoRoom: return "memory full";      // not enough memory for it
    default: return "";
    }
}
// A source in one word, for `status`.
std::string source_word(uint8_t source) {
    std::string name = loop_source_name(source);
    name.erase(std::remove(name.begin(), name.end(), ' '), name.end());
    for (auto& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return name;
}
} // namespace

std::string loop_source_name(uint8_t source) {
    if (source == looper::source_input) return "Input";
    if (source == looper::source_mix) return "Mix";
    if (looper::source_is_track(source)) return "Track " + std::to_string(source);
    if (looper::source_is_loop(source)) return loop_name(source - looper::source_loop(0));
    if (looper::source_is_direct(source)) return input_source_name(looper::direct_input(source));
    return "Input";
}

std::string loop_length_name(unsigned bars) {
    if (!bars) return "Free";
    return std::to_string(bars) + (bars == 1 ? " bar" : " bars");
}

void looper_do(Context& c, Do what, unsigned loop, int value, uint32_t position) {
    loop %= loop_tracks;
    auto& lp = c.project.looper;
    auto view = c.host.looper().view(loop);
    bool taking = view.state == Looper::State::Recording || view.state == Looper::State::Overdub;
    switch (what) {
    case Do::Enable: lp.on = value != 0; break;
    case Do::Length:
        if (view.state != Looper::State::Empty && view.state != Looper::State::Armed) { c.notice(ui::Icon::Ban, "Length before take"); return; }
        lp.loops[loop].bars = uint8_t(std::clamp(value, 0, int(looper::longest_bars)));
        break;
    case Do::Feedback: lp.loops[loop].feedback = uint8_t(std::clamp(value, 0, 100)); break;
    case Do::Source:
        if (taking) { c.notice(ui::Icon::Ban, "Not in take"); return; } // between takes
        if (value < 0 || value >= int(looper::source_count)) return;
        if (loop_source_clashes(lp, loop, uint8_t(value))) { c.notice(ui::Icon::Mic, "Input in use"); return; } // Mic and Rear share one input
        lp.loops[loop].source = uint8_t(value);
        break;
    case Do::Quantize: lp.quantize = uint8_t(std::clamp(value, 0, int(looper::Quantize::Count) - 1)); break;
    case Do::Then: lp.then = uint8_t(std::clamp(value, 0, int(looper::Then::Count) - 1)); break;
    case Do::Transport: lp.transport = uint8_t(std::clamp(value, 0, int(looper::Transport::Count) - 1)); break;
    case Do::Clear: lp.loops[loop].frames = 0; break; // nothing kept for the file any more
    default:
        if (!lp.on) { c.notice(ui::Icon::Ban, "Looper off"); return; }
        // Mic and Rear share one input: none taken from a running take, nor from another loop's.
        if (what == Do::Primary && (view.state == Looper::State::Empty || view.state == Looper::State::Playing) && loop_blocked(lp, c.ui.loop_claim, loop)) {
            if (loop_side(lp, c.ui.loop_claim, loop) == InputRoute::need_mic) c.notice(ui::Icon::Jack, "Rear in use");
            else c.notice(ui::Icon::Mic, "Mic in use");
            return;
        }
        break;
    }
    Command cmd {Type::Looper, uint8_t(loop), 0, uint16_t(what), int16_t(value)};
    cmd.position = position;
    c.send(cmd);
}

void set_looper(Context& c, bool on) {
    looper_do(c, Do::Enable, 0, on);
    if (!on) for (auto& l : c.project.looper.loops) l.frames = 0;
    if (!on) c.ui.loop_sheet = false; // nothing left for it to be about
    c.notice(ui::Icon::Loop, on ? "Looper on" : "Looper off");
}

void set_loop_mix(Context& c, unsigned loop, Binding::Kind kind, int value) {
    loop %= loop_tracks;
    auto& m = c.project.loop_mix[loop];
    uint8_t track = uint8_t(track_count + loop);
    switch (kind) {
    case Binding::Kind::LoopLevel: m.level = uint8_t(std::clamp(value, 0, 127)); c.send({Type::Level, track, 0, 0, m.level}); break;
    case Binding::Kind::LoopPan: m.pan = int8_t(std::clamp(value, -50, 50)); c.send({Type::Pan, track, 0, 0, m.pan}); break;
    case Binding::Kind::LoopSend: m.send = uint8_t(std::clamp(value, 0, 100)); c.send({Type::Send, track, 0, 0, m.send}); break;
    case Binding::Kind::LoopBus: m.bus = uint8_t(std::clamp(value, 0, int(bus_count) - 1)); c.send({Type::SendBus, track, 0, 0, m.bus}); break;
    default: break;
    }
}

void set_loop_mute(Context& c, unsigned loop, bool on) {
    loop %= loop_tracks;
    c.project.loop_mix[loop].mute = on;
    c.send({Type::Mute, uint8_t(track_count + loop), 0, 0, on});
}

void set_loop_solo(Context& c, unsigned loop, bool on) {
    loop %= loop_tracks;
    c.project.loop_mix[loop].solo = on;
    c.send({Type::Solo, uint8_t(track_count + loop), 0, 0, on});
}

// Loop is a hold, not a tap: its release does nothing then.
static void grip_loop(Context& c) { c.ui.loop_grip = true; }

// Shift + Loop's printed job, whether Shift is still down or not: the last pad reversed.
static void reverse_last_pad(Context& c) {
    if (c.track().engine != EngineKind::Sampler) c.notice(ui::Icon::Ban, "Kit tracks only");
    else c.toggle_reverse();
}

// Loop pressed a moment before Shift: Shift + Loop after all.
static void loop_to_shift(Context& c) {
    auto& ui = c.ui;
    ui.loop_held = false;
    ui.loop_shift_held = true; ui.shift_used = true;
}

// Loop's printed job, on release: on Song the brace on the clip's bars, elsewhere the last pad's loop.
static void loop_tap(Context& c) {
    if (c.ui.loop_on_song) song_loop(c);
    else if (c.track().engine == EngineKind::Sampler && c.pad().used()) loop_button(c);
    else c.notice(ui::Icon::Ban, "Kit tracks only");
}

void loop_press(Context& c, bool pressed) {
    auto& ui = c.ui;
    if (!pressed) {
        if (ui.loop_held && !ui.loop_grip && ui.shift) loop_to_shift(c); // Shift came down during the tap
        if (ui.loop_shift_held) { // let go before the hold: Reverse, as printed (the editors: the notes; Patterns: the track's direction)
            if (ui.page == PageId::Patterns) c.cycle_direction();
            else if (!note_reverse(c)) reverse_last_pad(c);
        }
        else if (ui.loop_held && !ui.loop_grip && !edit_loop_tap(c)) loop_tap(c); // the editors: their bars in view loop
        if (ui.loop_held && ui.page != PageId::Looper) ui.loop_clear = -1; // a clear pad still down: no clear
        ui.loop_held = false; ui.loop_grip = false; ui.loop_shift_held = false;
        return;
    }
    if (ui.shift) { // Shift + Loop: Reverse on release; held half a second, the Looper on or off (looper_tick)
        ui.shift_used = true;
        ui.loop_down = c.now; ui.loop_shift_held = true;
        return;
    }
    ui.loop_down = c.now; ui.loop_held = true; ui.loop_grip = false;
    ui.loop_on_song = ui.page == PageId::Song && !ui.song_export && !stock_song();
}

bool loop_held_pad(Context& c, unsigned pad, bool down) {
    if (!loop_grid_held(c.ui)) return false; // not on the Looper's own page; Basic has no grid (shell/features.h)
    if (down) grip_loop(c);
    if (down && c.ui.shift) c.ui.shift_used = true; // Shift + a play / stop pad: at once
    loop_grid_pad(c, pad, down);
    return true;
}

void loop_grid_pad(Context& c, unsigned pad, bool down) {
    auto& ui = c.ui;
    unsigned column = pad % 4, row = pad / 4 % 4; // row 0 is the bottom one (pads 1-4)
    if (!down) { if (row == 0 && ui.loop_clear == int(column)) ui.loop_clear = -1; return; }
    if (!c.project.looper.on) { c.notice(ui::Icon::Ban, "Looper off"); return; }
    ui.loop = uint8_t(column);
    switch (row) {
    case 3: looper_do(c, Do::Primary, column); break;
    case 2: looper_do(c, ui.shift ? Do::Now : Do::Toggle, column); break;
    case 1: looper_do(c, Do::Undo, column); break;
    default:
        if (c.host.looper().view(column).state != Looper::State::Empty) { ui.loop_clear = int8_t(column); ui.loop_clear_at = std::max<uint32_t>(c.now, 1); }
        break;
    }
}

void loop_pedal(Context& c, Do what, bool next) {
    if (!c.project.looper.on) {
        if (next || what != Do::Primary) c.notice(ui::Icon::Ban, "Looper off");
        else set_looper(c, true);
        return;
    }
    auto& loop = c.ui.loop;
    if (next) {
        loop = uint8_t((loop + 1) % loop_tracks);
        c.notice(ui::Icon::Loop, "Loop " + loop_name(loop));
    } else looper_do(c, what, loop);
}

void loop_mute_pad(Context& c, unsigned pad) {
    unsigned loop = pad % 4;
    auto& m = c.project.loop_mix[loop];
    c.ui.loop = uint8_t(loop);
    if (c.ui.shift) { c.ui.shift_used = true; set_loop_solo(c, loop, !m.solo); }
    else set_loop_mute(c, loop, !m.mute);
}

void loop_sheet_key(Context& c, unsigned key) {
    auto& ui = c.ui;
    unsigned loop = ui.loop % loop_tracks;
    auto v = c.host.looper().view(loop);
    auto job = loop_job(key, ui.shift);
    if (ui.shift) ui.shift_used = true;
    switch (job) {
    case LoopJob::Back: ui.loop_sheet = false; return;
    case LoopJob::Commit: case LoopJob::CommitNote: commit_loop(c, loop, job == LoopJob::CommitNote); return; // says why when it cannot
    default: break;
    }
    if (!loop_job_can(job, v, commit_to(c.track(), !c.takes_folder().empty()))) return; // dim on the sheet: nothing to do
    if (job == LoopJob::Toggle) looper_do(c, Do::Toggle, loop);              // on the boundary; again cancels
    else if (job == LoopJob::Clear) ask(c, UiState::Ask::ClearLoop, int(loop));
    else if (job == LoopJob::Now) looper_do(c, loop_going(v) ? Do::Halt : Do::Now, loop); // a take closes on its whole bars
}

void looper_tick(Context& c, uint32_t now) {
    auto& ui = c.ui;
    const auto& looper = c.host.looper();
    // Shift + Loop held: the Looper on, or off (asked first while a loop holds audio); no Reverse.
    if (ui.loop_held && !ui.loop_grip && ui.shift && now - ui.loop_down <= loop_chord_ms) loop_to_shift(c); // Shift a moment after Loop
    if (ui.loop_shift_held && now - ui.loop_down >= loop_hold_ms) {
        ui.loop_shift_held = false;
        bool audio = false;
        for (unsigned n = 0; n < loop_tracks; ++n) audio |= looper.view(n).state != Looper::State::Empty;
        if (!c.project.looper.on) set_looper(c, true);
        else if (audio) ask(c, UiState::Ask::LooperOff, 0);
        else set_looper(c, false);
    }
    // Loop held: the pads are the loop grid (they were from the press), and its release does nothing.
    if (loop_grid_held(ui) && !ui.loop_grip && now - ui.loop_down >= loop_hold_ms) {
        grip_loop(c);
        if (!c.project.looper.on) c.notice(ui::Icon::Ban, "Looper off"); // on, the lit grid says it
    }
    // A clear pad held long enough.
    if (ui.loop_clear >= 0 && now - ui.loop_clear_at >= loop_clear_ms) {
        unsigned loop = unsigned(ui.loop_clear);
        ui.loop_clear = -1;
        looper_do(c, Do::Clear, loop);
        c.notice(ui::Icon::Trash, "L" + std::to_string(loop + 1) + " cleared");
    }
    // What the audio thread refused, said once.
    for (unsigned n = 0; n < loop_tracks; ++n) {
        auto v = looper.view(n);
        if (v.errors != c.loop_errors[n]) {
            c.loop_errors[n] = v.errors;
            if (*refusal(v.error)) c.notice(ui::Icon::Ban, "L" + std::to_string(n + 1) + " \xc2\xb7 " + refusal(v.error));
        }
    }
    // The metronome's Rec setting clicks while a loop records or overdubs, and for one armed while stopped.
    bool click = looper.recording() || (looper.armed() && (!c.host.playing() || c.host.count_in()));
    if (click != c.loop_click) { c.loop_click = click; c.send_click(); }
}

bool parse_looper(const std::string& argument, LooperAsk& out, std::string& error) {
    std::istringstream in(argument);
    std::string verb, a, b, d;
    in >> verb >> a >> b >> d;
    auto loop_of = [&](const std::string& text) {
        int n = std::atoi(text.c_str());
        if (n < 1 || n > int(loop_tracks)) { error = "loops are 1 to 4"; return false; }
        out.loop = uint8_t(n - 1);
        return true;
    };
    out = LooperAsk {};
    using Op = LooperAsk::Op;
    if (verb == "on" || verb == "off") { out.what = Do::Enable; out.value = verb == "on"; return true; }
    struct Simple { const char* name; Do what; };
    static const Simple simple[] {{"rec", Do::Primary}, {"toggle", Do::Toggle}, {"halt", Do::Halt}, {"now", Do::Now}, {"undo", Do::Undo}, {"clear", Do::Clear}};
    for (const auto& s : simple)
        if (verb == s.name) { out.what = s.what; return loop_of(a); }
    if (verb == "length") {
        if (!loop_of(a)) return false;
        out.what = Do::Length;
        out.value = b == "free" ? 0 : std::atoi(b.c_str());
        if (b != "free" && std::find(looper::lengths.begin(), looper::lengths.end(), out.value) == looper::lengths.end()) { error = "length 1, 2, 4, 8, 16, 32, 64, 128 or free"; return false; }
        return true;
    }
    if (verb == "feedback") { if (!loop_of(a)) return false; out.what = Do::Feedback; out.value = std::clamp(int(std::atof(b.c_str()) * 100 + 0.5), 0, 100); return true; }
    if (verb == "level" || verb == "pan" || verb == "send" || verb == "bus") {
        if (!loop_of(a)) return false;
        out.op = Op::Mix;
        out.mix = verb == "level" ? Binding::Kind::LoopLevel : verb == "pan" ? Binding::Kind::LoopPan : verb == "send" ? Binding::Kind::LoopSend : Binding::Kind::LoopBus;
        out.value = verb == "bus" && !b.empty() && std::isalpha(static_cast<unsigned char>(b[0])) ? std::toupper(static_cast<unsigned char>(b[0])) - 'A' : std::atoi(b.c_str());
        return true;
    }
    if (verb == "mute" || verb == "solo") { if (!loop_of(a)) return false; out.op = verb == "mute" ? Op::Mute : Op::Solo; out.value = b != "0" && b != "off"; return true; }
    if (verb == "quantize") {
        out.what = Do::Quantize;
        out.value = a == "bar" ? 0 : a == "beat" ? 1 : a == "off" ? 2 : -1;
        if (out.value < 0) { error = "quantize bar, beat or off"; return false; }
        return true;
    }
    if (verb == "then") {
        out.what = Do::Then;
        out.value = a == "play" ? 0 : a == "overdub" ? 1 : a == "stop" ? 2 : -1;
        if (out.value < 0) { error = "then play, overdub or stop"; return false; }
        return true;
    }
    if (verb == "transport") {
        out.what = Do::Transport;
        out.value = a == "follow" ? 0 : a == "free" ? 1 : -1;
        if (out.value < 0) { error = "transport follow or free"; return false; }
        return true;
    }
    if (verb == "latency") {
        out.what = Do::Latency;
        if (a == "auto") { out.value = -1; return true; }
        out.value = 0; out.position = uint32_t(std::max(0, std::atoi(a.c_str())));
        return true;
    }
    if (verb == "source") {
        if (!loop_of(a)) return false;
        out.what = Do::Source;
        int m = std::atoi(d.c_str());
        if (b == "input") out.value = looper::source_input;
        else if (b == "mix") out.value = looper::source_mix;
        else if (b == "track" && m >= 1 && m <= int(track_count)) out.value = looper::source_track(unsigned(m - 1));
        else if (b == "loop" && m >= 1 && m <= int(loop_tracks) && m - 1 != out.loop) out.value = looper::source_loop(unsigned(m - 1));
        else {
            // A hardware input of its own: rear, rear l, rear r, usb, usb l, usb r, mic (or run together: rearl).
            std::string asked = b + d;
            out.value = -1;
            for (unsigned i = 0; i < looper::direct_inputs.size(); ++i)
                if (asked == source_word(looper::source_direct(i))) out.value = looper::source_direct(i);
            if (out.value < 0) { error = "source input, track 1-16, loop 1-4 (another), mix, rear [l|r], usb [l|r] or mic"; return false; }
        }
        return true;
    }
    if (verb == "commit") { if (!loop_of(a)) return false; out.op = Op::Commit; out.value = b == "note"; return true; }
    error = "melodee-looper status | on | off | rec|toggle|halt|now|undo|clear N | length N 1-128|free | feedback N 0-1 | "
            "level|pan|send|bus N V | mute|solo N 0|1 | quantize bar|beat|off | then play|overdub|stop | source N input|track M|loop M|mix|rear [l|r]|usb [l|r]|mic | "
            "latency FRAMES|auto | transport follow|free | commit N [note]";
    return false;
}

void looper_remote(Context& c, const LooperAsk& a) {
    using Op = LooperAsk::Op;
    switch (a.op) {
    case Op::Do:
        if (a.what == Do::Enable) set_looper(c, a.value != 0);
        else looper_do(c, a.what, a.loop, a.value, a.position);
        break;
    case Op::Mix: set_loop_mix(c, a.loop, a.mix, a.value); break;
    case Op::Mute: set_loop_mute(c, a.loop, a.value != 0); break;
    case Op::Solo: set_loop_solo(c, a.loop, a.value != 0); break;
    case Op::Commit: commit_loop(c, a.loop, a.value != 0); break;
    }
}

std::string looper_status(const Looper& looper) {
    static const char* const pend[] {"", "start", "close", "play", "stop"};
    std::string out = "melodee_looper=" + std::string(looper.enabled_now() ? "on" : "off") + " melodee_loop_quantize=" + looper::quantize_name(looper.quantize())
                    + " melodee_loop_then=" + looper::then_name(looper.then()) + " melodee_loop_transport=" + (looper.transport() ? "free" : "follow")
                    + " melodee_loop_latency=" + (looper.latency() < 0 ? std::string("auto") : std::to_string(looper.latency()))
                    + " melodee_loop_memory=" + std::to_string(looper.buffers_out());
    for (unsigned n = 0; n < loop_tracks; ++n) {
        auto v = looper.view(n);
        const char* word = looper::state_word(v.state);
        out += " melodee_loop" + std::to_string(n + 1) + "=" + (*word ? word : "EMPTY") + ",len=" + std::to_string(v.length)
             + ",pos=" + std::to_string(v.position) + ",bars=" + std::to_string(v.bars) + ",layers=" + std::to_string(v.layers)
             + ",undo=" + std::to_string(int(v.undo)) + ",src=" + source_word(v.source) + ",fb=" + std::to_string(v.feedback)
             + ",tempo=" + std::to_string(v.tempo) + ",stretched=" + std::to_string(v.stretched) + ",fitting=" + std::to_string(v.fitting);
        if (v.pending != Looper::Pending::None) out += std::string(",pending=") + pend[unsigned(v.pending) % 5];
    }
    return out;
}

} // namespace melodee
