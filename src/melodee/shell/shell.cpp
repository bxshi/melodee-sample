// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/app_profile.h"
#include "melodee/shell/input_choices.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/fader_job.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/stock_seq.h"
#include "melodee/shell/features.h"
#include "melodee/crash_log.h"
#include "melodee/shell/erase_copy.h"
#include "melodee/shell/motion_cursor.h"
#include "melodee/shell/key_pick.h"
#include "melodee/shell/p4_status.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/lesson_jobs.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/looper_chord.h"
#include "melodee/shell/input_route.h"
#include "melodee/engine/engine_host.h"
#include "melodee/pages/common.h"
#include "melodee/pages/page.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/history_jobs.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/card_access.h"
#include "melodee/shell/fader.h"
#include <type_traits>
#include <chrono>
#include "melodee/shell/takeover.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/note_fx_jobs.h"
#include "melodee/shell/note_fx_view.h"
#include "melodee/shell/note_repeat.h"
#include "melodee/shell/pad_light.h"
#include <cstdio>
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/note_jobs.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/mix_hub.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/step_lane.h"
#include "melodee/shell/step_sounds.h"
#include "melodee/shell/zoom_view.h"
#include "melodee/shell/browse_trim.h"
#include "melodee/shell/sample_mode.h"
#include "melodee/shell/progression_jobs.h"
#include "melodee/shell/seq_layer.h"
#include "melodee/shell/shift_pads.h"
#include "melodee/shell/track_colours.h"
#include "melodee/shell/wave_gain.h"
#include "surface/controls.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace melodee {
namespace {
using Button = SurfaceButton;

// A button let go while the Name sheet or SD card access has the controls: what it held lets go, and its
// tap does nothing (it went down before they took them). Left held, Erase would go on deleting and Seq or
// Pad Bank would keep the pads once the sheet closes or the card comes back.
void let_go(Context& c, Button b) {
    auto& ui = c.ui;
    switch (b) {
    case Button::Seq: ui.seq_held = false; ui.seq_left = false; ui.seq_print = false; break;
    case Button::PadBank: ui.pad_bank = false; break;
    case Button::Mute: ui.mute = false; break;
    case Button::Erase: ui.erase = false; break;
    case Button::Sample: ui.sample_held = false; break;
    case Button::Loop: ui.loop_held = ui.loop_grip = ui.loop_shift_held = false; break;
    case Button::SixteenLevels: ui.levels_held = ui.levels_used = false; break;
    case Button::NoteRepeat: repeat_button(c, false); break; // held, the repeat ends with it
    case Button::TopMiddle: ui.tc_groove_held = false; break; // Time Correct's GROOVE: the pads play again
    case Button::TopLeft: ui.bpm_held = false; break;          // the stock app's B1 held: the BPM pop-up
    default: break;
    }
}

} // namespace

Shell::Shell(EngineHost& host)
    : host(host), project_(std::make_unique<Project>()), patterns_(std::make_unique<PatternBank>()),
      context_(*project_, *patterns_, ui_, host) {
    starting_project(*project_, *patterns_);
    context_.card = &card_link;
    context_.updates = &update_link;
}

void Shell::load_engine() {
    host.load(*project_, *patterns_);
    context_.note_key_sent.reset();
}

void Shell::start_settings(const std::string& text) {
    ui_.settings.read(text);
    main_volume_from_settings();
    want_audio_format();
    apply_usb_host_boot();
}

void Shell::apply_usb_host_boot() {
    if (app_profile().stock_projects) return;
    if (!ui_.settings.usb_host_boot || usb_host_boot_applied || ui_.usb_port_user_set) return;
    usb_host_boot_applied = true;
    ui_.settings.usb_port = 1;
    context_.apply_usb_port();
}

void Shell::main_volume_to(uint8_t value, uint32_t now) {
    volume_heard = value;
    main_volume.store(main_volume_gain(value), std::memory_order_relaxed);
    if (ui_.settings.main_volume == value) return;
    ui_.settings.main_volume = value;
    context_.settings_save_at = std::max<uint32_t>(now, 1) + 1000; // a knob turns in many steps: the card gets the last
}

void Shell::main_volume_from_settings() {
    // A control that has spoken already (an MPC's pot as it reports where it sits, a turn before the card was read)
    // is where the volume is: the settings take its value, the sound keeps it.
    if (volume_heard >= 0) ui_.settings.main_volume = uint8_t(volume_heard);
    else main_volume.store(main_volume_gain(ui_.settings.main_volume), std::memory_order_relaxed);
}

namespace {
// The control or MIDI message being handled, for its notes' frame and Seq Record's place (Context::hit_ns).
struct HitStamp {
    Context& context;
    HitStamp(Context& c, uint64_t ns) : context(c) { context.hit_ns = ns; }
    ~HitStamp() { context.hit_ns = 0; }
    HitStamp(const HitStamp&) = delete;
    HitStamp& operator=(const HitStamp&) = delete;
};
} // namespace

void Shell::midi(const MidiPortInfo& port, const MidiPacket& packet, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    ++context_.heavy_serial;
    context_.now = now;
    if (packet.size && packet.bytes[0] < 0xF8) last_input_ = now; // notes and controllers, not the clock: the background save waits
    HitStamp stamp(context_, packet.timestamp_ns);
    midi_io.receive(context_, port, packet);
}

void Shell::looper_ask(const LooperAsk& ask, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    ++context_.heavy_serial;
    context_.now = now;
    looper_remote(context_, ask);
}

void Shell::midi_panic(uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    ++context_.heavy_serial;
    context_.now = now;
    context_.midi_panic();
}

void Shell::usb_host_answer(UsbHost::Answer answer, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    context_.now = now;
    context_.usb_host_answer(answer);
}

void Shell::usb_cards(const std::vector<std::string>& names, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    context_.now = now;
    context_.usb_cards(names);
}

void Shell::midi_lost() {
    std::lock_guard<std::mutex> guard(lock);
    ++context_.heavy_serial;
    midi_io.lost(context_);
}

void Shell::midi_output(MidiOutput& out, MidiIo::Clock::time_point at, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    context_.now = now;
    fader_rest(context_); // a pitch bend the fader left, back to the middle once nothing holds it there
    context_.flush_motion(); // recorded Motion the audio thread has not had yet (roadmap P1)
    context_.take_arp_notes(); // and Note Repeat's notes under Seq Record
    context_.live_tick(); // a note LIVE found, woken for
    midi_io.pump(context_, out, at);
}

void Shell::surface(const SurfaceEvent& event, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    surface_locked(event, now);
}

void Shell::surface_locked(const SurfaceEvent& event, uint32_t now) {
    ++context_.heavy_serial;
    context_.now = now;
    last_input_ = now; // a hand on the controls: the background save waits (shell/autosave.h)
    HitStamp stamp(context_, event.timestamp_ns);
    const auto& input = event.input;
    { // the crash report's last presses (melodee/crash_log.h), with the page and track they were made on
        char line[80] = {};
        uint32_t key = 0;
        const char* run = host.playing() ? "playing" : "stopped";
        const unsigned page = unsigned(ui_.page), track = ui_.track + 1u;
        if (event.pad >= 0) {
            unsigned kind = event.midi.status & 0xf0;
            if (kind == 0x90 || kind == 0x80)
                std::snprintf(line, sizeof line, "page %u track %u %s: pad %d %s %u", page, track, run, event.pad + 1,
                              kind == 0x90 && event.midi.value ? "down" : "up", unsigned(event.midi.value));
        } else if (input.kind == SurfaceInput::Kind::Button) {
            std::snprintf(line, sizeof line, "page %u track %u %s: %s %s", page, track, run, describe_last_input(pack_last_input(input)).c_str(),
                          input.pressed ? "down" : "up");
        } else if (input.kind == SurfaceInput::Kind::Control) {
            if (input.index != uint8_t(SurfaceControl::Wheel)) key = 0x100u | input.index; // a pot turning is one line, its last value
            std::snprintf(line, sizeof line, "page %u track %u %s: %s", page, track, run, describe_last_input(pack_last_input(input)).c_str());
        }
        if (line[0]) crash_log::note(line, key);
    }
    // While a project loads (Loading sheet) or an update runs (shell/update.h), presses and their releases are
    // ignored; pads and keys held from before still release. K1-K3 and the fader keep their positions; the main
    // volume still works. After a failed update, B1 closes the update sheet.
    const bool held_off = ui_.loading || ui_.update.phase != 0;
    if (event.pad >= 0) {
        unsigned kind = event.midi.status & 0xf0;
        bool& eaten = eaten_pads[unsigned(event.pad) % eaten_pads.size()];
        bool down = kind == 0x90 && event.midi.value, up = kind == 0x80 || (kind == 0x90 && !event.midi.value);
        if (held_off && down) { eaten = true; return; }
        if (eaten) { if (up) eaten = false; return; }
        if (held_off && !up) return;
        // A lesson (shell/lesson.h): only the step's pad acts; any other does nothing, its release neither.
        if (ui_.lesson && down && !lesson_takes_pad(ui_, unsigned(event.pad))) { eaten = true; return; }
        if (ui_.lesson && kind == 0xa0 && !lesson_takes_pad(ui_, unsigned(event.pad))) return;
        const bool lesson_hit = ui_.lesson && down && !ui_.menu;
        if (down) pad(unsigned(event.pad), event.midi.value, true);
        else if (up) pad(unsigned(event.pad), 0, false);
        else if (kind == 0xa0) context_.pressure(unsigned(event.pad), event.midi.value); // to the mod matrix
        if (lesson_hit) lesson_pad(ui_, unsigned(event.pad), now); // the step's pad, hit: the next step
        return;
    }
    if (input.kind == SurfaceInput::Kind::Button) {
        const unsigned idx = input.index;
        bool& eaten = eaten_buttons[idx];
        if (held_off && input.pressed) {
            if (ui_.update.phase == uint8_t(UpdatePhase::Failed) && Button(idx) == Button::TopLeft) {
                ui_.update = {};
                update_link.progress(UpdatePhase::None, UpdateError::None);
            }
            eaten = true;
            return;
        }
        if (!input.pressed) hw_buttons_[idx] = false;
        if (eaten && !input.pressed) { eaten = false; return; }
        // A lesson: only the step's button, the one held with it and the encoder act (held, the MENU: the way out).
        if (ui_.lesson && input.pressed && !lesson_takes_button(ui_, Button(idx))) { eaten = true; return; }
        if (input.pressed) hw_buttons_[idx] = true;
        if (ext_buttons_[idx]) return;
        dispatch_button(Button(idx), input.pressed, now);
        return;
    }
    if (input.kind != SurfaceInput::Kind::Control) return;
    if (held_off) {
        switch (SurfaceControl(input.index)) {
        case SurfaceControl::MainVolume: break;
        case SurfaceControl::K1: pot(0, input.value, true); return;
        case SurfaceControl::K2: pot(1, input.value, true); return;
        case SurfaceControl::K3: pot(2, input.value, true); return;
        case SurfaceControl::Fader: fader_move(context_, input.value, true); return;
        default: return;
        }
    }
    // SD card access: the card is on a computer; only the main volume still turns (as the MPC, other modes wait).
    if (card_owns_controls(ui_) && SurfaceControl(input.index) != SurfaceControl::MainVolume) return;
    if (ui_.lesson) { // a lesson: the step's knob or the encoder; the other knobs and the fader keep their positions
        switch (SurfaceControl(input.index)) {
        case SurfaceControl::K1: case SurfaceControl::K2: case SurfaceControl::K3: {
            unsigned n = unsigned(input.index) - unsigned(SurfaceControl::K1);
            if (!lesson_takes_knob(ui_, n)) { pot(n, input.value, true); return; }
            pot(n, input.value, event.syncing);
            if (!event.syncing) lesson_knob(ui_, n, input.value, now);
            return;
        }
        case SurfaceControl::Fader: fader_move(context_, input.value, true); return;
        case SurfaceControl::Wheel:
            if (!input.delta || !lesson_takes_wheel(ui_)) return;
            wheel(input.delta);
            lesson_wheel(ui_, now);
            return;
        default: break; // the main volume
        }
    }
    switch (SurfaceControl(input.index)) {
    case SurfaceControl::MainVolume: main_volume_to(input.value, now); break;
    case SurfaceControl::K1: pot(0, input.value, event.syncing); break;
    case SurfaceControl::K2: pot(1, input.value, event.syncing); break;
    case SurfaceControl::K3: pot(2, input.value, event.syncing); break;
    case SurfaceControl::Fader: fader_move(context_, input.value, event.syncing); break; // shell/fader.cpp: mod wheel, or the page's own job
    case SurfaceControl::Wheel:
        if (!input.delta) break;
        if (context_.usage.on()) { // the usage log: a turn that changed nothing
            if (!wheel_mark) wheel_mark = std::make_unique<UsageMark>();
            usage_mark(*wheel_mark);
            wheel(input.delta);
            if (!usage_changed(*wheel_mark)) context_.usage.nojob(now, "Wheel", ui_.page);
            break;
        }
        wheel(input.delta);
        break;
    default: break;
    }
}

void Shell::dispatch_button(Button b, bool pressed, uint32_t now) {
    const unsigned idx = unsigned(b);
    const bool in_lesson = ui_.lesson && !ui_.menu;
    auto& mark = usage_marks[idx % usage_marks.size()]; // the usage log: did this press do anything?
    if (pressed && context_.usage.on() && b != Button::Shift) {
        if (!mark) mark = std::make_unique<UsageMark>();
        usage_mark(*mark);
    }
    button(b, pressed);
    if (!pressed && mark && context_.usage.on()) {
        if (!usage_changed(*mark) && idx < surface_buttons.size()) context_.usage.nojob(now, surface_buttons[idx].name, ui_.page);
        mark.reset();
    }
    if (in_lesson && ui_.lesson) lesson_button(ui_, b, pressed, now);
}

bool Shell::external_button(SurfaceButton b, bool pressed, uint32_t now_ms, bool cancel_only) {
    std::lock_guard<std::mutex> guard(lock);
    const unsigned idx = unsigned(b);
    if (idx >= ext_buttons_.size()) return false;
    const bool held_off = ui_.loading || ui_.update.phase != 0;
    if (pressed) {
        if (held_off) return false;
        if (ui_.lesson && !lesson_takes_button(ui_, b)) return false;
        if (ext_buttons_[idx]) return false;
        ++context_.heavy_serial;
        context_.now = now_ms;
        last_input_ = now_ms;
        ext_buttons_[idx] = true;
        if (!hw_buttons_[idx]) dispatch_button(b, true, now_ms);
        return true;
    }
    if (!ext_buttons_[idx]) return false;
    ++context_.heavy_serial;
    context_.now = now_ms;
    last_input_ = now_ms;
    ext_buttons_[idx] = false;
    if (hw_buttons_[idx]) return true;
    if (cancel_only) {
        switch (b) {
        case Button::WheelPush:
            enc = {};
            break;
        case Button::Minus:
            history_hold = {};
            if (mixer_view.way < 0) mixer_view = {};
            break;
        case Button::Plus:
            if (mixer_view.way > 0) mixer_view = {};
            break;
        case Button::PadBank:
            ui_.pad_bank = false;
            ui_.pad_bank_used = false;
            break;
        default:
            let_go(context_, b);
            break;
        }
        return true;
    }
    dispatch_button(b, false, now_ms);
    return true;
}

void Shell::external_wheel(int delta, bool with_shift, uint32_t now_ms,
                           const std::function<bool(const UiState&)>& allowed) {
    if (delta == 0) return;
    std::lock_guard<std::mutex> guard(lock);
    if (allowed && !allowed(ui_)) return;
    const unsigned shift_idx = unsigned(Button::Shift);
    const bool press_shift = with_shift && !ui_.shift && !hw_buttons_[shift_idx] && !ext_buttons_[shift_idx];
    if (press_shift) {
        ext_buttons_[shift_idx] = true;
        dispatch_button(Button::Shift, true, now_ms);
        ui_.shift_used = true;
    }
    SurfaceEvent ev;
    ev.input.kind = SurfaceInput::Kind::Control;
    ev.input.index = uint8_t(SurfaceControl::Wheel);
    ev.input.delta = delta;
    surface_locked(ev, now_ms);
    if (press_shift) {
        ext_buttons_[shift_idx] = false;
        if (!hw_buttons_[shift_idx]) dispatch_button(Button::Shift, false, now_ms);
    }
}

bool Shell::console_changes(const std::function<void()>& inputs) {
    auto before = std::make_unique<UsageMark>();
    { std::lock_guard<std::mutex> guard(lock); usage_mark(*before); }
    inputs();
    std::lock_guard<std::mutex> guard(lock);
    return usage_changed(*before);
}

bool Shell::console_wheel(int delta, uint32_t now) {
    return console_changes([&] {
        SurfaceEvent event;
        event.input.kind = SurfaceInput::Kind::Control;
        event.input.index = uint8_t(SurfaceControl::Wheel);
        event.input.delta = delta;
        surface(event, now);
    });
}

Binding Shell::console_card(unsigned n, bool shift) {
    std::lock_guard<std::mutex> guard(lock);
    if (n == 3) return fader_job(*project_, ui_).binding; // the fader, after the cards
    if (n > 2) return {};
    return page_bindings(*project_, ui_, context_.pattern(), shift)[n];
}

Binding Shell::console_knob(unsigned n, bool& on) {
    std::lock_guard<std::mutex> guard(lock);
    const auto play = pad_play_knobs(*project_, ui_);
    on = play.on;
    return on && n < play.knobs.size() ? play.knobs[n] : Binding {};
}

bool Shell::console_knob_turn(unsigned n, int steps, bool fine, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    const auto play = pad_play_knobs(*project_, ui_);
    if (!play.on || n >= play.knobs.size()) return false;
    ++context_.heavy_serial;
    context_.now = now;
    last_input_ = now;
    if (!steps || ui_.loading || ui_.update.phase != 0 || card_owns_controls(ui_)) return true;
    if (ui_.menu || ui_.history || ui_.options != UiState::Options::None || ui_.ask != UiState::Ask::None) return true; // a sheet over it
    const auto& b = play.knobs[n];
    if (!b.bound()) return true;
    if (ui_.shift) ui_.shift_used = true;
    ui_.knob_turned = int8_t(n); ui_.knob_turned_at = now; ui_.turning = -1;
    if (fine) context_.fine_edit(b, steps);
    else context_.apply(b, std::clamp(b.value + steps, b.min, b.max));
    return true;
}

// As pot() turns a card, the pot's position left out: the console turns it by steps (melodee/console/).
void Shell::console_turn(unsigned n, bool shift, int steps, bool fine, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    ++context_.heavy_serial;
    context_.now = now;
    last_input_ = now;
    if (n > 3 || !steps || ui_.loading || ui_.update.phase != 0 || card_owns_controls(ui_)) return;
    if (ui_.menu || ui_.history || ui_.options != UiState::Options::None || ui_.ask != UiState::Ask::None) return; // a sheet over the cards: they wait
    if (n == 3) { // the fader's job here (shell/fader_job.h), as fader_move() applies it, its position let go
        const auto job = fader_job(*project_, ui_);
        if (!job.binding.bound()) return;
        ui_.fader_moved_at = now;
        if (fine) context_.fine_edit(job.binding, steps);
        else context_.apply(job.binding, std::clamp(job.binding.value + steps, job.binding.min, job.binding.max));
        return;
    }
    auto bindings = page_bindings(*project_, ui_, context_.pattern(), shift);
    if (!ui_.browse.up() && ui_.page == PageId::Samples
        && (bindings[n].kind == Binding::Kind::BrowseStart || bindings[n].kind == Binding::Kind::BrowseEnd || bindings[n].kind == Binding::Kind::BrowseZoom)
        && context_.browse_open(bindings[n].kind == Binding::Kind::BrowseZoom ? unsigned(bindings[n].id) : bindings[n].kind == Binding::Kind::BrowseEnd))
        bindings = page_bindings(*project_, ui_, context_.pattern(), shift);
    if (focus_handle(ui_, bindings[n])) bindings = page_bindings(*project_, ui_, context_.pattern(), shift);
    const auto& b = bindings[n];
    if (!b.bound()) return;
    if (shift) ui_.shift_used = true;
    if (ui_.seq_held) ui_.seq_used = true;
    if (ui_.erase) ui_.erase_used = true;
    if (ui_.levels_held) ui_.levels_used = true;
    if (ui_.sheet_open && ui_.page == PageId::Roll) ui_.sheet_open = false; // a card leaves Roll's sheet and does its job
    ui_.turning = int8_t(n); ui_.turned_at = now; ui_.last_pot = int8_t(n); ui_.last_pot_shift = shift;
    learn_fader(context_, b, n);
    if (fine) context_.fine_edit(b, steps);
    else context_.apply(b, std::clamp(b.value + steps, b.min, b.max));
    auto& pot = ui_.pots[n];
    pot.engaged = false; pot.bound = 0; // the value left the knob: it picks it up again
}

void Shell::usage_mark(UsageMark& mark) const {
    static_assert(std::is_trivially_copyable_v<UiState>, "copied and compared as bytes here: no string or vector in UiState");
    std::memcpy(static_cast<void*>(&mark.ui), &ui_, sizeof(UiState)); // every byte, so an unchanged state compares equal
    mark.pushes = context_.edits.pushes; mark.sent = context_.sent; mark.dirty = context_.dirty;
}
bool Shell::usage_changed(const UsageMark& mark) const {
    return context_.edits.pushes != mark.pushes || context_.sent != mark.sent || context_.dirty != mark.dirty
        || std::memcmp(&mark.ui, &ui_, sizeof(UiState)) != 0;
}

void Shell::usage_tick(uint32_t now) {
    auto& log = context_.usage;
    if (!log.on()) { usage_pushes_ = context_.edits.pushes; return; }
    if (context_.edits.pushes != usage_pushes_) { usage_pushes_ = context_.edits.pushes; log.edited(now); }
    log.page(now, ui_.page);
    log.lesson(now, ui_.lesson, ui_.lesson_step);
    if (log.due(now)) context_.flush_usage();
}

// Each press on a page is one undo step of what the page edits, unless it kept
// an edit of its own (parity phase 10); Shift and undo / redo themselves are not.
void Shell::button(Button b, bool pressed) {
    if (card_owns_controls(ui_)) { // SD card access (shell/card_access.h): B1, the question's B3, Play and Stop
        if (!pressed) { // a button held as the card went away lets go, doing nothing
            if (b == Button::Shift) ui_.shift = false;
            if (b == Button::TapTempo) tap.down = false;
            if (b == Button::Play || b == Button::Stop) press(b, pressed);
            else let_go(context_, b);
            return;
        }
        auto r = card_press(ui_, b);
        if (r.request != CardRequest::None) card_link.request.store(uint8_t(r.request));
        if (r.leave) context_.open(PageId::Project);
        if (!r.taken) press(b, pressed);
        return;
    }
    if (pressed && b != Button::Erase && b != Button::Shift && ui_.erase) ui_.erase_used = true; // Erase + a button: its release erases nothing
    // Erase's release is a press of its own (a tap erases the thing in focus): one undo step, as any page press.
    // The encoder's too: its tap acts when it is let go (held, it opens the MENU: shell/menu.h). And Mute's on the
    // FX doors (the mixer's FX block, a chain page, Stage's FX: a tap switches the effect in hand, shell/mute_mode.h;
    // (b) step 6), and the mixer's Minus / Plus (held, the strips or the card: shell/mixer_channels.h).
    const bool release_acts = b == Button::Erase || b == Button::WheelPush
                           || (b == Button::Mute && !ui_.fx_panel && fx_door_chain(context_.project, ui_) >= 0)
                           || ((b == Button::Minus || b == Button::Plus) && mixer_view.down) || (b == Button::TopRight && ui_.to_pads_hold.down);
    if ((!pressed && !release_acts) || b == Button::Shift || ((b == Button::Minus || b == Button::Plus) && ui_.shift)) { press(b, pressed); return; }
    PageEdit step(context_, b, false);
    press(b, pressed);
    step.finish();
}

void Shell::press(Button b, bool pressed) {
    auto& ui = ui_;
    if (b == Button::TopMiddle && !pressed) ui.tc_groove_held = false; // Time Correct's B2 GROOVE let go, wherever it went
    if (b == Button::TopLeft && !pressed && stock_sequencer()) stock_bpm_release(context_); // the stock app's B1: the BPM pop-up closes, a tap Preview
    if (b == Button::Shift) {
        ui.shift = pressed;
        if (pressed) { ui.shift_used = false; roll_shift_down(context_); } // Roll with pads held: their notes marked (issue 110)
        else if (ui.page == PageId::Roll) roll_shift_up(context_); // Roll: marking ends, or a tap clears the marks
        return;
    }
    if (b == Button::Minus && !pressed && history_hold.down) { // Shift + Minus let go: a tap undoes one step
        if (history_release(history_hold)) context_.undo();
        return;
    }
    if (b == Button::TopRight && !pressed && ui.to_pads_hold.down) { // Chop's B3 let go: a tap lays the slices (shell/slices_to_pads.h)
        if (to_pads_release(ui.to_pads_hold)) chop_to_pads_now(context_);
        return;
    }
    if ((b == Button::Minus || b == Button::Plus) && !pressed && mixer_view.down && (b == Button::Plus) == (mixer_view.way > 0)) {
        if (const int way = mixer_view_release(mixer_view); way && ui.page == PageId::Mixer) page_spec(ui.page).nudge(context_, way); // a tap
        return;
    }
    if (b == Button::Play && !pressed && ui.fill) context_.fill(false); // Fill lasts while Play is held
    if (b == Button::Sample && !pressed) { sample_button(context_, false); return; } // always heard, so Sample is never left held
    if (b == Button::WheelPush && !pressed) { // the encoder let go: a tap is the page's Push; held, it opened the MENU
        bool tap = encoder_release(enc);
        if (ui.lesson && !lesson_takes_push(ui)) return; // a lesson: Push acts only as its step
        if (tap && ui.history) { history_go(context_); return; } // the undo list: to the state under the cursor
        if (tap && ui.options != UiState::Options::None) { options_push(context_); return; } // a device's options (shell/options_sheet.h)
        if (tap && !ui.menu && ui.ask == UiState::Ask::None && !ui.name.open() && !ui.exit_open && !card_owns_controls(ui)) {
            page_spec(ui.page).push(context_);
            if (ui.lesson) lesson_push(ui, context_.now);
        }
        return;
    }
    if (pressed && ask_button(context_, b)) return; // a question open (shell/ask.cpp): B1 Cancel, B3 Do it
    // 16 Levels' FILE or SET open (shell/levels_keys.h): B1 back, B3 or Push picks or is done; the other buttons wait.
    if (pressed && ui.levels_sheet && !ui.exit_open && !ui.name.open() && levels_sheet_button(context_, b)) return;
    // TRACK COLOUR open (shell/track_colours.h): B1 back, B2 default, B3 or Push done; the other buttons wait.
    if (pressed && ui.colour_sheet && !ui.exit_open && !ui.name.open() && track_colour_button(context_, b)) return;
    if (new_track_lock(context_, b, pressed)) return; // an empty track in hand: made or left first (shell/new_track.h)
    if (ui.name.open()) { // the Name sheet takes the controls it uses; Play and Stop still work
        if (!pressed) { if (b == Button::TapTempo) tap.down = false; let_go(context_, b); return; }
        if (stock_record() && (ui.name.target == NameTarget::Sample || ui.name.place)) { // the stock app's Save Sample and Save sheet (shell/name_entry.h stock_*)
            switch (b) {
            case Button::TopLeft: context_.cancel_name(); return;
            case Button::TopMiddle: if (ui.shift) { ui.shift_used = true; ui.name.clear(); } else ui.name.stock_erase(); return; // Shift: Erase All
            case Button::TopRight: context_.finish_name(); return;
            case Button::WheelPush: case Button::Plus: ui.name.stock_next(); return;
            case Button::Minus: ui.name.move(-1); return;
            case Button::Play: case Button::Stop: break;
            default: return;
            }
        }
        if (ui.name.target == NameTarget::ProjectFind && (b == Button::Minus || b == Button::Plus)) { // FIND: what is found, a page at a time
            context_.find_move(b == Button::Plus ? int(UiState::ProjectFind::shown) : -int(UiState::ProjectFind::shown));
            return;
        }
        switch (b) {
        case Button::TopLeft: context_.cancel_name(); return;
        case Button::TopMiddle: context_.typer.next_case(ui.name); return;
        case Button::TopRight: case Button::WheelPush: context_.finish_name(); return;
        case Button::Erase: if (ui.shift) { ui.shift_used = true; ui.name.clear(); } else context_.typer.erase(ui.name); return;
        case Button::Minus: context_.typer.move(ui.name, -1); return;
        case Button::Plus: context_.typer.move(ui.name, 1); return;
        case Button::Play: case Button::Stop: break;
        default: return;
        }
    }
    // The MENU over the page (shell/menu.h): B1 back, B2 HERE, B3 GO, Push the lit card or tile; any other
    // button closes it and does its own job.
    if (pressed && ui.menu && !ui.exit_open && menu_button(context_, b)) return;
    // The undo list (shell/history_list.h): B1 back, B3 goes there, Minus / Plus move; any other button closes it
    // and does its own job.
    if (pressed && ui.history && !ui.exit_open && history_button(context_, b)) return;
    // A device's options (shell/options_sheet.h): B1 back, B3 or Push the row; any other button closes it.
    if (pressed && ui.options != UiState::Options::None && !ui.exit_open && options_button(context_, b)) return;
    if (b == Button::Seq && (!ui.exit_open || !pressed)) { seq_press(context_, pressed); return; } // tap, hold or Shift (shell/seq_layer.cpp)
    if (pressed && !ui.exit_open && seq_button(context_, b)) return; // Seq held: B1-B3, Minus / Plus, Stop, Seq Record, Push
    if (pressed && !ui.exit_open && (b == Button::TopLeft || b == Button::TopMiddle || b == Button::TopRight) &&
        sample_key(context_, b == Button::TopLeft ? 0 : b == Button::TopMiddle ? 1 : 2)) return; // Sample held: Stage's sections
    if (b == Button::PadBank) { pad_bank_button(context_, pressed); return; } // shell/pad_bank.cpp
    if (b == Button::Mute) { // shell/mute_mode.cpp; Roll's marked notes first (shell/roll.h)
        if (!pressed || !roll_selection_mute(context_)) mute_button(context_, pressed);
        return;
    }
    if (b == Button::NoteRepeat && (!ui.exit_open || !pressed)) { // shell/note_repeat.cpp; on Song the pads play nothing: it repeats the clip
        if (pressed && ui.shift && !stock_controls() && note_arp(context_)) return; // the note editors: Shift, the arp written as notes
        if (pressed && roll_selection_repeat(context_)) return; // Roll's marked notes: their ratchet
        if (pressed && song_buttons()) song_repeat(context_);
        else repeat_button(context_, pressed);
        return;
    }
    if (b == Button::Sample) { if (!ui.exit_open) sample_button(context_, true); return; } // shell/sample_mode.cpp: held, a pad picks a kit pad
    if ((b == Button::PadFx || b == Button::KnobFx) && (!ui.exit_open || !pressed)) {
        // Pad FX and Knob FX together, in either order: the MIX hub on Tracks (shell/mix_hub.h); alone, their own job
        // when let go. Shift + either acts as it goes down (the cases below).
        switch (fx_chord(ui, b, pressed)) {
        case FxChord::Mix: context_.open(PageId::Mixer); end_copy_away(); return;
        case FxChord::Wait: return;
        case FxChord::Own:
            if (pressed) break; // Shift: below, as printed
            if (ui.exit_open || ui.ask != UiState::Ask::None) return; // let go under a sheet: nothing
            if (b == Button::KnobFx) context_.knob_fx_button();
            else context_.open(PageId::Punch);
            return;
        }
    }
    if ((b == Button::Loop || b == Button::SixteenLevels) && (!ui.exit_open || !pressed)) {
        // Loop and 16 Levels together, in either order: the Looper, and neither's own job (shell/looper_chord.h).
        // 16 Levels alone acts on its release (the last pad on all sixteen; Shift: the type, as it goes down).
        // Held, K1-K3 and − / + are its settings (sample_mode.h); let go after levels_hold_ms, nothing.
        if (b == Button::SixteenLevels && pressed) {
            ui.levels_down = context_.now;
            ui.levels_plain_down = !ui.shift; // the stock app's: held so, its scale (stock_levels_held)
            auto& t = context_.track();
            if (t.engine == EngineKind::Sampler && !t.levels) t.levels_pad = t.last_pad; // its cards are the last pad's
        }
        if (b == Button::SixteenLevels && !pressed && ui.levels_held && context_.now - ui.levels_down >= levels_hold_ms) ui.levels_used = true;
        // The stock app's 16 Levels held and let go (its scale shown, maybe stepped): on, as Tune.
        if (b == Button::SixteenLevels && !pressed && stock_levels() && ui.levels_held && ui.levels_plain_down && ui.levels_used)
            stock_levels_held_end(context_);
        switch (looper_chord(ui, b, pressed)) {
        case ChordAct::Looper: // Loop + 16 Levels: the Looper (Full's, shell/features.h; Basic: nothing)
            if (ui.shift) ui.shift_used = true;
            if (looper_shown(ui)) { context_.open(PageId::Looper); end_copy_away(); }
            return;
        case ChordAct::Levels:
            if (ui.shift) ui.shift_used = true;
            if (!pressed && (ui.exit_open || ui.ask != UiState::Ask::None)) return; // let go under a sheet: nothing
            levels_button(context_);
            end_copy_away();
            return;
        case ChordAct::Nothing: return;
        case ChordAct::Own: break;
        }
        if (b == Button::Loop) { loop_press(context_, pressed); return; } // held: the loop grid (shell/looper_jobs.cpp)
    }
    if (b == Button::Erase) {
        bool was_down = ui.erase;
        ui.erase = pressed;
        if (!pressed) { // tapped on its own: the thing in focus on the page goes (shell/erase_copy.h)
            if (was_down && !ui.erase_used) erase_tap(context_);
            return;
        }
        ui.erase_used = ui.shift || ui.copying != UiState::Copying::Off; // Copy, or leaving it, is the press's job
        ui.erase_cleared = 0;
        if (ui.shift) { // Shift + Erase: Copy, as printed, of what the page holds (shell/erase_copy.h; again: off)
            ui.shift_used = true;
            if (ui.pad_bank) ui.pad_bank_used = true;
            if (ui.seq_held) ui.seq_used = true;
            if (ui.copying != UiState::Copying::Off) { copy_off_notice(context_); ui.stop_copying(); }
            else copy_press(context_, kit_pads(), key_pads());
        } else if (ui.copying != UiState::Copying::Off) { // Erase alone leaves copying (or a track move)
            copy_off_notice(context_);
            ui.stop_copying();
        } else if (song_buttons()) {
            ui.erase_used = true; // the clip goes as Erase goes down; its release erases nothing more
            song_erase(context_); // the clip under the cursor, one undo
        } else if (ui.page == PageId::Motion && context_.live_motion_erase_press()) {
            ui.erase_used = true; // playing: the lane in hand's points go as the playhead passes; let go, nothing more
        }
        return;
    }
    if (!pressed) {
        // Tap Tempo let go: the Tempo page it showed for a turn of the encoder goes back (shell/tap_hold.h)
        if (b == Button::TapTempo && tap_release(tap, ui.page == PageId::Tempo) == TapDo::Close) context_.back();
        return;
    }
    if (ui.shift) ui.shift_used = true;

    if (ui.exit_open) {
        // Only the soft keys answer: B1 stays (even while a save to leave after is on its way), B2 turns
        // the MPC off, B3 leaves for the stock app. Push presses the key the wheel highlights.
        if (b == Button::WheelPush && !ui.exit_off) b = ui.exit_pick == 2 ? Button::TopRight : ui.exit_pick == 1 ? Button::TopMiddle : Button::TopLeft;
        if (b == Button::TopLeft) { ui.exit_open = ui.exit_off = ui.exit_saved = ui.exit_asked = ui.exit_unsaved = false; leave_after_save = -1; off_after_save = false; }
        if ((b == Button::TopMiddle || b == Button::TopRight) && leave_after_save < 0) {
            off_after_save = ui.exit_off = b == Button::TopMiddle;
            context_.send({Command::Type::Stop});
            context_.send({Command::Type::AllNotesOff, 255});
            context_.held_leave = {}; // a way out of the project waiting for its save: leaving Melodee instead
            // The project goes to the card first (a new file if it has none); then away, once its file is written
            // (Shell::lights; refused: Melodee stays, exit_unsaved, task 8F). Autosave Off (issue 18): never saved
            // here, it stays as it was last saved; a save already on its way (SAVE) is waited for all the same.
            ProjectStore::View v;
            if (store_) store_->view(v);
            if (!ui.exit_unsaved) { // its save refused (said so): now leaves without it
                if (!v.root.empty() && !saves_by_hand(ui.settings.autosave, context_.project_path)) leave_after_save = int(context_.save_project());
                else if (!v.root.empty() && app_profile().stock_projects && context_.dirty) leave_after_save = int(context_.autosave_temp()); // the stock app's temp project, as it leaves it
                else if (const uint32_t out = context_.latest_save_out()) leave_after_save = int(out);
            }
            if (leave_after_save < 0) {
                if (off_after_save) { ui.exit_saved = true; off_saved_at = context_.now; } // nothing to save: the second, then off
                else leave.store(true);
            }
        }
        return;
    }
    const auto& page = page_spec(ui.page);
    switch (b) {
    case Button::PadFx: // Pad FX: the punches; Shift: Flex Beat (as printed)
        if (ui.shift) { context_.open(PageId::FlexBeat); break; }
        context_.open(PageId::Punch);
        break;
    case Button::KnobFx:
        if (!ui.shift) { context_.knob_fx_button(); break; } // Knob FX, as on the MPC: the mode on or off (shell/knob_fx.cpp)
        // Shift + Knob FX (FX SELECT): the effect chains, the same cycle as MIX's B3 FX (track, bus, master,
        // a kit's pad); on the Looper the selected loop track's chain. The stock app: Knob FX's list, again staying there.
        if (stock_controls()) {
            if (stock_knob_fx() && ui.page != PageId::KnobFx) ui.knob_cursor = context_.project.stock_knob.fx; // on the effect in use
            context_.open(PageId::KnobFx);
            break;
        }
        if (ui.page == PageId::Looper && context_.project.looper.on) { int8_t l = int8_t(ui.loop % loop_tracks); context_.open(PageId::Rack); ui.fx_loop = l; break; }
        if (ui.page == PageId::Mixer) { context_.open_mixer_chain(false); break; } // the channel in hand's chain; B1 MIXER back
        {
            bool kit = context_.track().engine == EngineKind::Sampler;
            bool own_chain = mix_section(ui.page) == MixSection::Fx && !(ui.page == PageId::Rack && ui.fx_loop >= 0);
            PageId next = own_chain ? mix_next(ui.page, 2, kit) : PageId::Rack;
            if (next == PageId::Rack) { ui.fx_loop = -1; ui.fx_sub = -1; } // the track's own chain, not a loop's
            context_.open(next);
        }
        break;
    case Button::SampleSelect: // on a sampler track it lists samples
        if (ui.shift) { // by engine: on Sounds a star; on Samples Save Bank; a kit: Save Sample; a synth: Save sound
            if (ui.page == PageId::Sounds) context_.toggle_favourite();
            else if (ui.page == PageId::Samples && context_.track().engine == EngineKind::Sampler && !stock_controls()) context_.save_bank();
            else if (context_.track().engine == EngineKind::Sampler) context_.save_sample();
            else context_.save_sound();
            break;
        }
        if (!ui.shift) {
            if (sounds_select(context_)) break; // Step Edit: the step's sounds on the pads (shell/step_sounds.h), or back
            bool kit = context_.track().sampled(); // a kit's or a keygroup's sounds are files
            PageId list = kit ? PageId::Samples : PageId::Sounds;
            if (ui.page == list) { context_.back(); break; } // its opener closes it (HUBS_PLAN T-a)
            context_.open(list);
            if (kit && library_) library_->rescan();
        }
        break;
    case Button::SampleRecord: // a sampler track: the Record page; there, a take ends and Sample Mode has its pad
        if (ui.shift) { context_.audio_recall(); break; } // Audio Recall: the input ring's last stretch (Recall length)
        if (ui.page == PageId::AutoSample && ui.auto_sheet.sampling) break; // AUTO SAMPLE (Shift + Pad 11) runs: B1 calls it off
        if (ui.page == PageId::Print) { context_.print_sheet_cancel(); break; } // again: the sheet closes, calling off its prints
        if (context_.track().is_audio()) { // freeze plan F3: an audio track's input, on Stage's INPUT (Seq Record records)
            stage_go(ui, 1, 0);
            if (ui.page != PageId::Stage) context_.open(PageId::Stage);
            break;
        }
        if (context_.track().engine != EngineKind::Sampler && !note_take_track(context_.track())) { context_.open_print_sheet(); break; } // freeze plan F2c: PRINT
        if (ui.page != PageId::Record) context_.open(PageId::Record);
        else context_.record_button();
        break;
    case Button::Chop: // Chop on the last pad's sample; Shift: Note On; on Song the clip in two; on the note editors split (Shift: legato)
        if (song_buttons()) song_chop(context_);
        else if (!(ui.shift ? note_legato(context_) : note_chop(context_))) chop_button(context_);
        break;
    case Button::Play: // Shift: Continue; held while playing: Fill (roadmap P1)
        if (ui.shift) context_.play_continue();
        else if (context_.host.playing()) context_.fill(true);
        else context_.play();
        break;
    case Button::Stop:
        if (ui.page == PageId::Record && stock_record()) context_.record_button(); // the stock app: the take ends, Sample mode on its pad
        else if (ui.page == PageId::Record) context_.send({Command::Type::RecordStop}); // the take ends; Record stays
        ui.resample_pick = false;
        if (ui.shift) context_.send({Command::Type::AllNotesOff, 255});
        else context_.stop();
        break;
    case Button::SeqRecord:
        if (ui.erase) { ui.erase_used = true; erase_selected_pad(context_); break; } // the selected pad's notes (one undo)
        if (ui.shift) { context_.capture(); break; } // Recall: the last bars played, into the next empty pattern (Capture)
        context_.seq_record(); // arm, record now, or stop recording; a take is undone like any edit (Shift + Minus)
        break;
    case Button::TapTempo:
        if (ui.shift) { // Shift: the metronome, Off -> On -> Rec (only while Seq Record)
            context_.set_click(context_.ui.settings.click + 1u);
            static const char* const modes[] {"Metronome off", "Metronome on", "Metronome on rec"};
            static const char* const stock[] {"Metronome off", "Metronome on", "Metronome: rec"}; // the stock app's words
            context_.notice(ui::Icon::Metro, modes[context_.ui.settings.click % 3], stock[context_.ui.settings.click % 3]);
            break;
        }
        context_.tap_tempo();
        tap_press(tap, context_.now); // held: the tempo on the encoder, or the Tempo page (shell/tap_hold.h)
        break;
    // Shift + Minus / Plus: undo and redo, as printed, on every page. Shift + Minus held: the undo list (shell/history_list.h).
    // Pad Bank held: Minus / Plus jump banks.
    case Button::Minus:
        if (ui.sample_held && ui.light_show && !ui.shift) { light_style_step(-1); break; } // the light show's style
        if (ui.shift) history_press(history_hold, context_.now); // a tap undoes as it is let go; held, the undo list
        else if (stock_levels_held(*project_, ui)) { ui.levels_used = true; stock_levels_scale_step(context_, -1); } // the scale before
        else if (levels_held_cards(*project_, ui)) { ui.levels_used = true; levels_nudge(context_, -1); } // 16 Levels held
        else if (record_track_keys()) context_.record_octave(-1); // the source track's pads, while they play
        else if (pad_bank_move(context_, -1)) {}
        else if (ui.page == PageId::Mixer) mixer_view_press(mixer_view, -1, context_.now); // a tap nudges as it is let go; held, the strips
        else page.nudge(context_, -1);
        break;
    case Button::Plus:
        if (ui.sample_held && ui.light_show && !ui.shift) { light_style_step(1); break; }
        if (ui.shift) context_.redo();
        else if (stock_levels_held(*project_, ui)) { ui.levels_used = true; stock_levels_scale_step(context_, 1); }
        else if (levels_held_cards(*project_, ui)) { ui.levels_used = true; levels_nudge(context_, 1); }
        else if (record_track_keys()) context_.record_octave(1);
        else if (pad_bank_move(context_, 1)) {}
        else if (ui.page == PageId::Mixer) mixer_view_press(mixer_view, 1, context_.now); // held, the card
        else page.nudge(context_, 1);
        break;
    // The pads the tracks (Pad Bank held, a track move or copy): B2 MOVE, B3 COPY, B1 back (shell/pad_bank.h).
    // Note Repeat held (latched: on Roll and Step Edit's PLAY, shell/note_repeat.h): B1-B3 are its rate (Shift: triplets).
    case Button::TopLeft: case Button::TopMiddle: case Button::TopRight: {
        int key = b == Button::TopLeft ? 0 : b == Button::TopMiddle ? 1 : 2;
        if (levels_held_cards(*project_, ui)) { // 16 Levels held: its keys, by the type (shell/levels_keys.h); its release toggles nothing
            ui.levels_used = true;
            levels_key(context_, unsigned(key));
            break;
        }
        if (!stock_controls() || !repeat_keys(*project_, ui)) { // a key of several pages names them for a moment (the stock app: not a rate)
            ui.key_list_key = uint8_t(key); ui.key_list_at = context_.now;
        }
        if (!track_soft(context_, key) && !repeat_soft(context_, key)) page.soft(context_, key);
        break;
    }
    case Button::WheelPush:
        if (ui.shift && ui.page == PageId::Song && !stock_song()) song_marker(context_);
        else if (ui.shift && ui.page == PageId::Project && ui.project_list && !ui.sheet_open && !ui.move_open && project_folder_up(context_)) {
            // up a folder, done
        }
        else if (ui.shift && ui.page == PageId::Mixer && ui.mixer_bank == 0 && context_.track().used()) page.push(context_); // the Name sheet (pages/mixer_page.cpp)
        else if (ui.shift && stock_controls() && ui.page == PageId::Stage) page.push(context_); // the stock app: the card before
        else if (ui.shift && note_fx_hand(*project_, ui) >= 0 && !ui.sheet_open) page.push(context_); // a MIDI FX's sheet (pages/note_fx_page.cpp)
        else if (ui.shift && plugin_screen_sets(*project_, ui)) page.push(context_); // a module's own page: its push, Shift and all
        else if (ui.shift) context_.back();
        else encoder_press(enc, context_.now); // its job waits for the release: held, it opens the MENU (shell/menu.h)
        break;
    default: break;
    }
    end_copy_away(); // left the kit or Patterns: copying ends
}

// A pot drives its value once it meets it (takeover: shell/takeover.h); until
// then the card shows the value dim with a tick where the pot sits. Knob FX's
// cards follow their own mode (Settings), the rest the knobs'.
Takeover Shell::pot_takeover(const Binding& binding) const {
    return binding.kind == Binding::Kind::KnobParam ? ui_.settings.knob_fx_takeover : ui_.settings.knob_takeover;
}

void Shell::check_pickup(unsigned n, const Binding& binding) {
    auto& pot = ui_.pots[n];
    uint32_t key = binding.key(ui_.track);
    if (pot.bound == key) return;
    pot.bound = key;
    pot.scaled = -1;
    pot.engaged = pot_takeover(binding) == Takeover::Instant || takeover_meets(pot.position, binding);
}

void Shell::pot(unsigned n, int position, bool syncing) {
    if ((ui_.menu || ui_.history || ui_.options != UiState::Options::None) && !syncing) return; // the MENU, the undo list or options up: the cards wait
    auto bindings = page_bindings(*project_, ui_, context_.pattern());
    // Samples, K2 (or Shift + K1 / K2) on an audio file: its trim sheet comes up, the file read (shell/browse_trim.h).
    if (!syncing && !ui_.browse.up() && ui_.page == PageId::Samples
        && (bindings[n].kind == Binding::Kind::BrowseStart || bindings[n].kind == Binding::Kind::BrowseEnd || bindings[n].kind == Binding::Kind::BrowseZoom)
        && context_.browse_open(bindings[n].kind == Binding::Kind::BrowseZoom ? unsigned(bindings[n].id) : bindings[n].kind == Binding::Kind::BrowseEnd))
        bindings = page_bindings(*project_, ui_, context_.pattern());
    // A Trim or Chop handle's pot: that handle in focus, the view zoomed in round it (shell/zoom_view.h).
    if (!syncing && focus_handle(ui_, bindings[n])) bindings = page_bindings(*project_, ui_, context_.pattern());
    if (!syncing && (bindings[n].kind == Binding::Kind::ChopStart || bindings[n].kind == Binding::Kind::ChopEnd) && ui_.chop_zoom_auto) {
        chop_unfollow(ui_); // K1 / K2 cover the whole region again; the wheel closes in once more
        bindings = page_bindings(*project_, ui_, context_.pattern());
    }
    const auto& b = bindings[n];
    auto& pot = ui_.pots[n];
    int before = pot.position;
    pot.position = int16_t(position);
    if (syncing) { pot.bound = 0; check_pickup(n, b); return; }
    if (ui_.seq_held) ui_.seq_used = true; // Seq + pot: the pattern's length, Q or swing; its release goes nowhere
    if (ui_.erase) ui_.erase_used = true; // Erase + pot: its release deletes nothing
    if (ui_.levels_held) ui_.levels_used = true; // 16 Levels + pot: its setting; the release toggles nothing
    if (ui_.sheet_open && ui_.page == PageId::Roll) ui_.sheet_open = false; // a pot leaves Roll's sheet and does its job
    if (!b.bound()) { // the usage log: a knob with no card here
        static const char* const knobs[] {"K1", "K2", "K3"};
        context_.usage.nojob(context_.now, knobs[n % 3], ui_.page);
        release(pot); // it moved and its value did not (a MIDI FX under Shift or its sheet): it picks it up again
        return;
    }
    if (b.kind == Binding::Kind::PluginTurn) { // a knob of a plug-in's own page that is no value: turned by the pot's
        pot.bound = b.key(ui_.track);         // movement, a detent each three steps of it; nothing to pick up
        pot.engaged = true;
        ui_.turning = int8_t(n); ui_.turned_at = context_.now; ui_.last_pot = int8_t(n); ui_.last_pot_shift = ui_.shift;
        ui_.last_pot_page = ui_.page;
        if (ui_.shift) ui_.shift_used = true;
        if (ui_.ask != UiState::Ask::None) return;
        if (const int detents = before < 0 ? 0 : position / 3 - before / 3) context_.plugin_screen_pot(n, detents);
        return;
    }
    check_pickup(n, b);
    ui_.turning = int8_t(n); ui_.turned_at = context_.now; ui_.last_pot = int8_t(n); ui_.last_pot_shift = ui_.shift;
    ui_.last_pot_page = ui_.page;
    if (ui_.shift) ui_.shift_used = true;
    if (ui_.ask != UiState::Ask::None) return; // a question open: the pots wait
    if (ui_.erase && b.kind == Binding::Kind::KnobParam) { // Erase + pot on Knob FX's cards: back to the effect's initial value
        context_.apply(b, effect_info(EffectKind(project_->knob_fx.kind)).params[size_t(b.id) % effect_params].initial);
        release(pot);
        return;
    }
    if (ui_.erase && ui_.page == PageId::Motion) { // Erase + pot on Motion: that card's lane gone at once, one undo (no question)
        const auto bit = uint8_t(1u << n);
        if (ui_.erase_cleared & bit) return; // the rest of the turn: the lane moving up into its place stays
        context_.live_motion_erase_cancel(); // playing: Erase was held for this, not to erase the lane in hand
        const int lane = motion_lanes(*project_, ui_, context_.pattern())[n];
        if (lane >= 0 && context_.pattern().has_lane(lane_param(lane), lane_pad(lane) % sampler_pads)) {
            context_.clear_lane(lane);
            ui_.erase_cleared |= bit;
        }
        pot.engaged = false; pot.bound = 0;
        return;
    }
    if (ui_.page == PageId::Motion) motion_knob_take(*project_, ui_, context_.pattern(), n); // the card turned: its lane in hand
    if (ui_.erase && b.kind == Binding::Kind::Lock) { // Erase + pot on a lock card: that lane's lock out, the notes kept
        const auto bit = uint8_t(1u << n);
        if (context_.clear_lock(b, !(ui_.erase_cleared & bit))) ui_.erase_cleared |= bit; // the rest of the turn: quiet
        release(pot);
        return;
    }
    if (ui_.erase && (b.kind == Binding::Kind::StepSound || b.kind == Binding::Kind::StepSlice || b.kind == Binding::Kind::StepPlay)) {
        context_.apply(b, 0); // Erase + pot on Step Edit's SOUND row: that card back to PAD (the pad's own)
        release(pot);
        return;
    }
    if (ui_.erase && b.kind == Binding::Kind::Param) { // Erase + pot: back to the initial value
        context_.apply(b, engine_info(context_.track().engine).params[b.id].initial);
        release(pot);
        return;
    }
    if (ui_.erase && b.kind == Binding::Kind::NoteFxValue) { // a MIDI FX's: as it was added
        context_.apply(b, start_note_fx(note_fx_binding_kind(b.id), *project_, ui_.track).params[note_fx_binding_param(b.id)]);
        release(pot);
        return;
    }
    if (ui_.erase && b.kind == Binding::Kind::PluginParam) { // a plug-in's: back to its default
        if (const auto* card = plugin_card(ui_.plugin_panel, b.id)) context_.apply(b, card->initial);
        release(pot);
        return;
    }
    if (ui_.erase && (b.kind == Binding::Kind::BrowseStart || b.kind == Binding::Kind::BrowseEnd)) { // the trim sheet: that end back to the file's
        context_.browse_erase(b.kind == Binding::Kind::BrowseEnd);
        release(pot);
        return;
    }
    if (int initial = 0; ui_.erase && pad_reset_value(b, initial)) { // a kit pad's own value: back to a new pad's
        context_.apply(b, initial);
        release(pot);
        return;
    }
    if (int initial = 0; ui_.erase && feel_reset_value(b, initial)) { // a pattern's feel (Time Correct's cards, Patterns K3): back to as written
        context_.apply(b, initial);
        pot.engaged = false; pot.bound = 0;
        return;
    }
    learn_fader(context_, b, n); // fader C: the fader follows the pot turned last, unless PIN holds it
    int value = 0;
    if (takeover_move(pot_takeover(b), pot, before, position, b, value)) {
        context_.apply(b, value);
        // A value of a module's page taken a set at a time: its knob touched too, as Schwung shows one being turned.
        if (b.kind == Binding::Kind::PluginParam && plugin_binding_shown(b.id) >= plugin_screen_slot && plugin_screen_sets(*project_, ui_))
            context_.plugin_screen_pot(n, 0);
    }
}

void Shell::wheel(int delta) {
    if (ui_.erase) ui_.erase_used = true; // Erase + the wheel: its release erases nothing
    if (ui_.exit_open) { if (!ui_.exit_off) ui_.exit_pick = key_pick_turn(ui_.exit_pick, delta); return; } // STAY, POWER OFF, MPC APP
    if (ui_.ask == UiState::Ask::Flatten) { ui_.ask_target = std::clamp<int32_t>(ui_.ask_target + delta, 0, flatten_tail_max); return; } // the tail
    if (ui_.ask != UiState::Ask::None) { ui_.ask_pick = key_pick_turn(ui_.ask_pick, delta, 0b101); return; } // CANCEL or the verb
    if (ui_.name.target == NameTarget::ProjectFind) { context_.find_move(delta); return; } // FIND: what is found
    if (ui_.name.open()) { // Shift: the character under the cursor; else the cursor
        if (stock_record() && (ui_.name.target == NameTarget::Sample || ui_.name.place)) { ui_.name.stock_turn(delta); return; } // the stock app's Save Sample and Save sheet
        if (ui_.shift) { ui_.shift_used = true; ui_.name.step_char(delta); } else context_.typer.move(ui_.name, delta);
        return;
    }
    if (ui_.menu) { menu_wheel(context_, delta); return; } // the MENU: the wheel walks its cards or tiles
    if (ui_.history) { history_wheel(context_, delta); return; } // the undo list: its rows
    if (ui_.options != UiState::Options::None) { options_wheel(context_, delta); return; } // a device's options: its rows
    if (ui_.colour_sheet) { track_colour_wheel(context_, delta); return; } // TRACK COLOUR: the next colour
    if (ui_.levels_sheet) { levels_sheet_wheel(context_, delta); return; } // 16 Levels' FILE: its rows (SET: nothing)
    if (stock_levels_held(*project_, ui_)) { // the stock app's 16 Levels held: its scale, a step a detent
        ui_.levels_used = true;
        for (int n = 0; n < std::abs(delta); ++n) stock_levels_scale_step(context_, delta);
        return;
    }
    if (levels_held_cards(*project_, ui_) && LevelsKind(context_.track().levels_kind % unsigned(LevelsKind::Count)) == LevelsKind::Chords) {
        ui_.levels_used = true; // 16 Levels held, of type Chords: the encoder picks the progression from the card, as on Keys' Prog layout
        prog_wheel(context_, delta);
        if (const auto& prog = context_.track().prog; prog.file[0]) context_.notice(ui::Icon::Chord, notice_name(prog.file)); // which one
        return;
    }
    if (tap.down) { // Tap Tempo held, as on the stock app: the tempo by a whole BPM, the Tempo page showing meanwhile
        if (tap_turn(tap, ui_.page == PageId::Tempo) == TapDo::Open) context_.open(PageId::Tempo);
        context_.set_tempo(int(context_.tempo_now()) + delta * 10);
        return;
    }
    if (seq_wheel(context_, delta)) return;     // Seq held: the tempo
    if (pad_bank_move(context_, delta)) return; // Pad Bank held: the wheel jumps banks
    if (sample_held_page(*project_, ui_) == PageId::Keys && prog_pads(context_.track())) { // Keys on Prog: the progression
        ui_.sample_used = true;
        if (!ui_.prog_storing) prog_wheel(context_, delta);
        return;
    }
    // A pot turned on another page is not the one in hand: its card there would change unseen (issue 119).
    if (ui_.shift && ui_.last_pot >= 0 && ui_.last_pot_page == ui_.page
        && ui_.page != PageId::Patterns && ui_.page != PageId::Roll && ui_.page != PageId::Chop // Patterns: locates by Q; Roll: marks notes; Chop: hit to hit
        && ui_.page != PageId::Scenes // Sequences: the sequence's colour (issue 119: it set Follow or Chance after a K1 / K3 turn)
        && !(ui_.page == PageId::Motion && ui_.motion_draw) // Motion, drawing: the page's (moves the point under the cursor)
        && !(stock_sequencer() && ui_.page == PageId::StepEdit) // the stock app's: the place by 10 ticks
        && !(ui_.plugin_panel.screen && plugin_screen_place(*project_, ui_).entry >= 0 // a plug-in's own page: its
             && plugin_screen_place(*project_, ui_).area == 0)) { // wheel, Shift and all (its screen reads in.shift)
        // Shift + wheel: fine edit of the last pot touched, one step a detent.
        ui_.shift_used = true;
        auto bindings = page_bindings(*project_, ui_, context_.pattern(), ui_.last_pot_shift);
        const auto& b = bindings[size_t(ui_.last_pot)];
        if (!b.bound()) return;
        context_.fine_edit(b, delta); // a Trim or Chop handle by the view on screen
        auto& pot = ui_.pots[size_t(ui_.last_pot)];
        release(pot); // the value left the pot: pick it up again
        ui_.turning = ui_.last_pot; ui_.turned_at = context_.now;
        return;
    }
    page_spec(ui_.page).wheel(context_, delta);
}

void Shell::pad(unsigned pad, uint8_t velocity, bool down) {
    if (card_owns_controls(ui_)) { // the pads only play the selected track's sound
        if (down) ui_.held_pads |= 1u << pad; else ui_.held_pads &= ~(1u << pad);
        context_.play_pad(pad, down ? ui_.settings.velocity(velocity) : 0, down);
        return;
    }
    if (!down) {
        hit(pad, velocity, down);
        // Whatever took the release (another page's pads, the Loop grid, the Name sheet), the pad lets go of
        // all it started: its notes, the step it held on Steps, the pattern it held under Seq.
        context_.release_pad(pad);
        context_.live_erase_release(pad); // Erase + pad while playing: the erasing stops
        if (ui_.held_step >= 0 && unsigned(ui_.held_step) % bar_steps == pad % 16) { ui_.held_step = -1; ui_.held_trig = false; ui_.held_step_button = false; }
        if (ui_.held_note == int(pad % 16)) ui_.held_note = -1; // Roll's note held for its locks
        if (ui_.pattern_held >= 0 && unsigned(ui_.pattern_held) % pattern_pads == pad % 16) ui_.pattern_held = -1; // a pattern of any bank
        context_.close_hold(pad);
        return;
    }
    if (ui_.levels_sheet == levels_sheet_pad) levels_set_pad(context_, pad); // 16 Levels' SET: this pad takes the chord (and plays what it has)
    context_.open_hold(pad); // Roll, Steps, Step Edit: press to release is one step (then PageEdit stands aside)
    PageEdit step(context_, Button::Count, true);
    hit(pad, velocity, down);
    step.finish();
}

void Shell::hit(unsigned pad, uint8_t velocity, bool down) {
    if (down) velocity = ui_.settings.velocity(velocity); // the pad response
    if (down) ui_.held_pads |= 1u << pad; else ui_.held_pads &= ~(1u << pad);
    if (down && ui_.erase) ui_.erase_used = true; // Erase + pad: its release deletes nothing
    if (!down) { // a release goes where its press went
        pad_let_go[pad % 16] = context_.now + 1; // its light fades from here
        if (ui_.name.open()) context_.typer.release(ui_.name, pad);
        if (ui_.name.open() || ui_.colour_sheet) return;
        if (loop_held_pad(context_, pad, false)) return;
        if (seq_pad(context_, pad, false)) return;
        if (context_.record_keys() || context_.record_key_held(pad)) { context_.record_key(pad, velocity, false); return; }
        pad_job(ui_)(context_, pad, velocity, false);
        return;
    }
    if (ui_.menu && !ui_.exit_open && ui_.ask == UiState::Ask::None) { menu_pad(context_, pad); return; } // the MENU: GO's pads open their places
    if (ui_.shift && new_track_locked(context_) && !shift_pad_passes_lock(pad)) return; // Shift + pad's jobs wait while an empty track is in hand, but Project's and Settings'
    // A press: what the pads are now, the same choice their lights make (shell/pad_context.h, shell/pad_lights.cpp).
    unsigned kit = context_.track().bank % sampler_banks * 16 + pad % 16;
    switch (pad_context(ui_, context_.track(), pad_facts(), pad)) {
    case PadContext::Sheet: return; // a sheet or a question over the page
    case PadContext::ColourPick: track_colour_pad(context_, pad); return; // TRACK COLOUR: the pad's colour
    case PadContext::Tracks: track_pad(context_, pad); end_copy_away(); return; // Pad Bank + pad: that track (or a track copy's)
    case PadContext::Name: // the pads type; in FIND pads 1 and 3 walk what is found
        if (ui_.name.target == NameTarget::ProjectFind && (pad == NameEntry::before_pad || pad == NameEntry::next_pad)) context_.find_move(pad == NameEntry::next_pad ? 1 : -1);
        else context_.typer.press(ui_.name, pad, context_.now);
        return;
    case PadContext::LoopHeld: loop_held_pad(context_, pad, true); return; // Loop held: the loop grid on any page
    case PadContext::PatternCopy: pattern_copy_pad(context_, pad); return; // Shift + Erase with Seq held: from, then to
    case PadContext::SeqLayer: seq_pad(context_, pad, true); return; // Seq held: the selected track's patterns (shell/seq_layer.cpp)
    case PadContext::RecordKeys: context_.record_key(pad, velocity, true); return; // a take of Melodee's own sound: the instrument
    case PadContext::Mute: mute_pad(context_, pad, kit_pads()); return; // mute; with Shift, solo
    case PadContext::SamplePick: sample_pad(context_, pad); return; // Sample held: the pad becomes the last pad, unheard
    case PadContext::LoopNow: ui_.shift_used = true; loop_grid_pad(context_, pad, true); return; // the loop grid: at once
    case PadContext::Shift: // the printed Shift + pad jobs, on every page but the browser (its next empty pad)
        ui_.shift_used = true;
        if (stock_controls() || !samples_shift_pad(context_)) shift_pad(context_, pad); // the stock app: the printed job there too
        return;
    case PadContext::ResamplePick: context_.resample_pad(kit); return; // Resample (Shift + Pad 11): this pad gets the render
    case PadContext::KeyCopy: key_copy_pad(context_, pad); return;   // a key's notes onto another key (shell/erase_copy.h)
    case PadContext::StepCopy: step_copy_pad(context_, pad); return; // a step onto another step
    case PadContext::KeyErase: key_erase_pad(context_, pad); return; // that key's notes (one undo)
    case PadContext::PadErase: // stopped, the pad empty; playing or recording, its notes out of the pattern
        if (host.playing()) context_.live_erase_press(pad, kit); // as on the MPC: only the notes passed while held
        else if (ui_.recording) context_.erase_pad_notes(kit);
        else context_.delete_pad(kit);
        return;
    case PadContext::PadCopy:
        if (ui_.copy_from < 0) { // first the pad to copy, and its track: Pad Bank + pad between takes it to another kit (issue 48)
            if (context_.track().pads[kit].used()) {
                ui_.copy_from = int8_t(kit); ui_.copy_track = uint8_t(ui_.track % track_count); context_.track().last_pad = uint8_t(kit);
            } else context_.notice(ui::Icon::Ban, pad_text("Empty", kit));
            return;
        }
        if (ui_.copy_track == ui_.track % track_count && unsigned(ui_.copy_from) == kit) return; // then where it goes
        context_.copy_pad(ui_.copy_track, unsigned(ui_.copy_from), kit);
        context_.track().last_pad = uint8_t(kit);
        ui_.stop_copying();
        return;
    case PadContext::Page: break;
    }
    pad_job(ui_)(context_, pad, velocity, down);
}

PadFacts Shell::pad_facts() const {
    PadFacts f;
    f.card = card_owns_controls(ui_);
    f.record_keys = context_.record_keys();
    f.kit_pads = kit_pads();
    f.key_pads = key_pads();
    return f;
}

// A Record take from a synth track: its pads play, so Minus / Plus move their octave.
bool Shell::record_track_keys() const {
    if (!context_.record_keys() || ui_.settings.input.source != InputSource::Track) return false;
    auto engine = project_->tracks[ui_.settings.input.track % track_count].engine;
    return engine != EngineKind::Sampler;
}

// Whether the pads play the selected track's kit on this page, one pad each:
// there Erase + pad deletes a pad and Shift + Erase copies one.
bool Shell::kit_pads() const {
    const auto& t = project_->tracks[ui_.track % track_count];
    return t.engine == EngineKind::Sampler && !t.levels && pad_job(ui_) == play_pad;
}

// Whether the pads play the selected track's keys on this page, a synth's (or a MIDI or plug-in track's): there
// Erase + pad erases that key's notes and Shift + Erase copies them to another key. Not on 16 Levels.
bool Shell::key_pads() const {
    const auto& t = project_->tracks[ui_.track % track_count];
    return t.engine != EngineKind::Sampler && t.used() && !t.levels && t.layout != PadLayout::Levels && pad_job(ui_) == play_pad;
}

// Copying ends once its pads are gone: pads away from a kit, keys away from them, steps away from Steps.
void Shell::end_copy_away() {
    bool here = true; // tracks, patterns: on any page
    switch (ui_.copying) {
    case UiState::Copying::Pads: here = kit_pads(); break;
    case UiState::Copying::Keys: here = key_pads() || ui_.page == PageId::Roll || (ui_.page == PageId::StepEdit && !ui_.step_pads()); break;
    case UiState::Copying::Steps: here = ui_.page == PageId::StepEdit && ui_.step_pads(); break;
    case UiState::Copying::Notes: here = ui_.page == PageId::Roll; break;
    case UiState::Copying::Scenes: here = ui_.page == PageId::Scenes; break;
    case UiState::Copying::Bars: here = ui_.page == PageId::Song; break; // issue 60
    default: break;
    }
    if (ui_.copying != UiState::Copying::Off && !here) ui_.stop_copying();
}

FrameView Shell::zoomed_view() const {
    const auto& t = project_->tracks[ui_.track % track_count];
    if (ui_.page == PageId::Chop && ui_.chop_zoom) return chop_view(*project_, ui_);
    if (ui_.page == PageId::Samples && ui_.browse.up()) return browse_view(*project_, ui_.browse); // the trim sheet's close view
    if (ui_.page == PageId::Stage && ui_.trim_zoom && stage_page_now(ui_, t, stage_skip(*project_, ui_, t)).kind == StageKind::Trim) return trim_view(*project_, ui_);
    return {};
}

namespace {
// A project's copy for the screen without what a frame with no control used cannot have changed: each track's kit
// (its pads, their chains, its zone trims: nine tenths of a project's bytes), which `to` keeps from the last whole
// copy, and the chops, which no page draws. The names stand for Project's members in their order; a member added
// there stops this compiling until it has a line here.
template <class T> void put(T& to, const T& from) { to = from; }
template <class T, size_t N> void put(T (&to)[N], const T (&from)[N]) { std::copy(from, from + N, to); }
void copy_track_light(Track& to, const Track& from) {
    static_assert(std::is_trivially_copyable_v<Track>, "copied here in pieces, byte for byte");
    const char* source = reinterpret_cast<const char*>(&from);
    char* target = reinterpret_cast<char*>(&to);
    auto place = [&](const void* member) { return size_t(reinterpret_cast<const char*>(member) - source); };
    std::array<std::pair<size_t, size_t>, 3> kit {{{place(&from.pad_fx), sizeof from.pad_fx}, {place(&from.pads), sizeof from.pads},
                                                   {place(&from.zone_trims), sizeof from.zone_trims}}};
    std::sort(kit.begin(), kit.end());
    size_t done = 0;
    for (const auto& [at, size] : kit) { std::memcpy(target + done, source + done, at - done); done = at + size; }
    std::memcpy(target + done, source + done, sizeof(Track) - done);
}
void copy_light(Project& to, const Project& from) {
    auto& [name, tempo, seq_tempo, pattern_tempo, signature, pattern_signature, swing, root, scale, punch_target, punch_bank, punch_depth, punch_snap, punch_tail,
           punch_quantize, pad_fx_params, flex, tracks, knob_fx, stock_knob, stock_comp, stock_pad_fx, stock_seq, stock_song, compressor, song, buses, samples, chops, plugins, master, looper, loop_mix, loop_fx,
           modulators, macros, scenes, scene, subs, master_strip, input_strip, input_fx, input_wet] = to;
    const auto& [name_, tempo_, seq_tempo_, pattern_tempo_, signature_, pattern_signature_, swing_, root_, scale_, punch_target_, punch_bank_, punch_depth_, punch_snap_,
                 punch_tail_, punch_quantize_, pad_fx_params_, flex_, tracks_, knob_fx_, stock_knob_, stock_comp_, stock_pad_fx_, stock_seq_, stock_song_, compressor_, song_, buses_, samples_, chops_, plugins_, master_,
                 looper_, loop_mix_, loop_fx_, modulators_, macros_, scenes_, scene_, subs_, master_strip_, input_strip_, input_fx_, input_wet_] = from;
    put(name, name_); put(tempo, tempo_); put(seq_tempo, seq_tempo_); put(pattern_tempo, pattern_tempo_); put(signature, signature_); put(pattern_signature, pattern_signature_);
    put(swing, swing_); put(root, root_); put(scale, scale_); put(punch_target, punch_target_); put(punch_bank, punch_bank_);
    put(punch_depth, punch_depth_); put(punch_snap, punch_snap_); put(punch_tail, punch_tail_); put(punch_quantize, punch_quantize_);
    put(pad_fx_params, pad_fx_params_); put(flex, flex_);
    for (unsigned t = 0; t < track_count; ++t) copy_track_light(tracks[t], tracks_[t]);
    put(knob_fx, knob_fx_); put(stock_knob, stock_knob_); put(stock_comp, stock_comp_); put(stock_pad_fx, stock_pad_fx_); put(stock_seq, stock_seq_); put(stock_song, stock_song_); put(compressor, compressor_); put(song, song_); put(buses, buses_); put(samples, samples_);
    (void)chops; (void)chops_; // not copied: as the whole copy leaves them
    put(plugins, plugins_); put(master, master_); put(looper, looper_); put(loop_mix, loop_mix_); put(loop_fx, loop_fx_);
    put(modulators, modulators_); put(macros, macros_); put(scenes, scenes_); put(scene, scene_);
    put(subs, subs_); put(master_strip, master_strip_); put(input_strip, input_strip_); put(input_fx, input_fx_); put(input_wet, input_wet_);
}
bool same_kits(const Project& a, const Project& b) {
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& x = a.tracks[t];
        const auto& y = b.tracks[t];
        if (std::memcmp(&x.pads, &y.pads, sizeof x.pads) || std::memcmp(&x.pad_fx, &y.pad_fx, sizeof x.pad_fx)
            || std::memcmp(&x.zone_trims, &y.zone_trims, sizeof x.zone_trims)) return false;
    }
    return true;
}
// A pattern as the lists draw it: its length, whether and what it holds, the first note of each of its first 64 sixteenths.
void sketch_of(const Pattern& pattern, PatternSketch& sketch) {
    sketch.length = pattern.length; sketch.keys.fill(0);
    sketch.notes = !pattern.empty();
    sketch.count = uint16_t(std::min<size_t>(pattern.events.size(), 0xffff));
    sketch.moves = uint16_t(std::min<size_t>(pattern.motion.size(), 0xffff));
    sketch.follows = pattern.follow.on(); // roadmap P5
    sketch.program = pattern.program;
    sketch.audio = pattern.audio; // freeze plan F3: an audio track's take
    for (const auto& e : pattern.events) { // the first note of each of the first 64 sixteenths
        unsigned k = e.tick / sixteenth_ticks;
        if (k >= sketch.keys.size() || e.tick >= pattern.length) break;
        if (!sketch.keys[k]) sketch.keys[k] = e.key;
    }
}
} // namespace

void Shell::snapshot(Snapshot& out, uint32_t now) {
    std::lock_guard<std::mutex> guard(lock);
    auto bindings = page_bindings(*project_, ui_, context_.pattern());
    for (unsigned n = 0; n < 3; ++n) if (bindings[n].bound()) check_pickup(n, bindings[n]);
    fader_check(context_);
    edit_loop_check(context_); // an editor's loop ends with the editor (shell/note_jobs.h)
    out.ui = ui_;
    if (ui_.name.target == NameTarget::ProjectFind) out.find_rows = context_.find_rows;
    if (ui_.name.picks_folder()) out.save_folders = context_.save_folders;
    if (ui_.name.choices) {
        out.name_choices = context_.typer.choices;
        const unsigned from = ui_.name.open_from();
        for (auto& word : out.name_choices) for (size_t n = 0; n < word.size(); ++n) word[n] = n ? ui_.name.cased_after(word[n], word[n - 1]) : ui_.name.cased(word[n], from);
        if (ui_.name.reading < out.name_choices.size()) out.name_choices[ui_.name.reading].assign(ui_.name.text + from, ui_.name.cursor - from); // as it stands: opened again after B2, in its old case
    }
    // The kits and pattern sketches are most of what a frame copied (nine tenths of 0.8 MB) and change only with
    // a control, a MIDI message or something told to the audio thread: Context::heavy_serial moves with each of
    // those, and `sent` with every command to the audio thread. While neither has moved the frame is a light one,
    // which leaves both as the last whole frame made them. Whole again at least every half second as a safety net.
    const uint64_t serial = context_.heavy_serial;
    const bool whole = !snapshot_light || preview_editable_.load(std::memory_order_relaxed)
                    || out.heavy_serial != serial || out.sent_seen != context_.sent || now - out.whole_at >= 500;
    if (whole) { // The project, without each sample's chop (Chop draws the slices in hand, UiState's).
        SlotTable<SampleChop> chops = std::move(project_->chops);
        out.project = *project_;
        project_->chops = std::move(chops);
        if (ui_.page == PageId::StepEdit) // except the ones Step Edit draws (shell/step_sounds.h)
            copy_step_chops(out.project, *project_, project_->tracks[ui_.track % track_count], context_.pattern());
    } else {
        copy_light(out.project, *project_);
    }
    out.audio_peaks = context_.audio_peaks; // freeze plan F3
    out.note_picture = context_.note_picture;
    out.jams = context_.jam_view;           // jam capture: JAMS on Song
    out.pattern = context_.pattern();
    for (unsigned t = 0; t < track_count; ++t)
        out.has_notes[t] = !patterns_->at[t][project_->tracks[t].pattern].empty();
    out.playing = host.playing();
    out.mutes_moved = out.mutes_on = 0;
    for (unsigned t = 0; t < track_count; ++t) {
        if (const bool muted = track_muted_now(*project_, host, t); muted != project_->tracks[t].mix.mute) { // issue 179
            out.mutes_moved = uint16_t(out.mutes_moved | 1u << t);
            if (muted) out.mutes_on = uint16_t(out.mutes_on | 1u << t);
        }
        out.positions[t] = host.position_of(t);
        out.playing_patterns[t] = uint8_t(host.pattern_of(t));
    }
    out.launches_waiting = host.launches_waiting();
    out.position = unsigned(std::max(out.positions[ui_.track], 0));
    out.pass = host.pass_of(ui_.track);
    out.ticks = host.ticks();
    out.count_in = host.count_in();
    out.tempo = context_.tempo_now();
    // MIDI clock in leads the tempo while Sync In is on and a clock comes.
    out.following = midi_io.following();
    out.following_mtc = midi_io.following_mtc();
    if (ui_.settings.midi.sync_in == MidiSync::Clock && midi_io.tempo_in()) out.tempo = host.tempo_now();
    {
        const auto& r = host.recorder();
        out.take.state = uint8_t(r.state()); out.take.frames = r.frames(); out.take.length = r.length(); out.take.level = r.level();
        out.take.left = r.level_left(); out.take.right = r.level_right();
        for (unsigned c = 0; c < out.take.peaks.size(); ++c) out.take.peaks[c] = r.peak(c);
        out.render_state = uint8_t(host.bounce().state()); out.render_frames = host.bounce().frames();
        out.recall_frames = uint32_t(uint64_t(host.recall().filled()) * uint32_t(dsp::model_rate) / std::max(1u, host.recall().rate())); // 44.1 kHz frames
        out.monitoring = host.monitoring();
        out.speaker_quieted = input_ && input_->speaker_quieted();
        out.usb_state = input_ ? uint8_t(input_->usb_state()) : 0;
    }
    for (unsigned n = 0; n < 16; ++n) out.held_keys[n] = context_.pad_keys[n][0];
    out.project_path = context_.project_path; out.project_folder = context_.project_folder; out.dirty = context_.dirty;
    if (store_ && (ui_.page == PageId::Project || ui_.exit_open)) store_->view(out.projects);
    if (context_.plugins && ui_.page == PageId::Plugins) out.plugins = context_.plugins->view();
    out.modules = context_.catalog_view(); // GET MORE: the state of the catalog it shows, as last looked at
    if (context_.plugins && ui_.page == PageId::PluginPresets) out.presets = context_.plugins->programs(ui_.presets_entry);
    out.own_sounds.clear();
    if (ui_.page == PageId::Sounds) { // in Context::user_sound()'s order, as sound_list() numbers them
        EngineKind engine = project_->tracks[ui_.track % track_count].engine;
        for (const auto& own : context_.user_sounds)
            if (own.engine == engine) out.own_sounds.emplace_back(own.name, strnlen(own.name, sizeof(own.name)));
    }
    out.plugin_skin = context_.plugins && ui_.plugin_panel.skin_page != -1 ? context_.plugins->skin(ui_.plugin_panel.entry) : nullptr;
    out.plugin_picture = context_.plugins && ui_.plugin_panel.screen ? context_.plugins->screen_picture() : nullptr;
    if (context_.plugins && ui_.page == PageId::Stage) { // Stage PRESETS: the track's plug-in's
        const auto& t = project_->tracks[ui_.track % track_count];
        if (t.engine == EngineKind::Plugin && t.plugin < max_plugins && stage_page_now(ui_, t, stage_skip(*project_, ui_, t)).kind == StageKind::PluginSound)
            out.presets = context_.plugins->programs(t.plugin);
    }
    if (library_) {
        const auto& t = project_->tracks[ui_.track];
        // Step Edit's SOUND row: the sample the step in hand plays (its own, else its pad's)
        unsigned step_slot = no_sample;
        int step_gain = 0; // its pad's Normalize, which its own sample plays at too
        if (ui_.page == PageId::StepEdit && step_set(t, ui_.step_cards) == cards_sound) {
            const auto& p = patterns_->at[ui_.track % track_count][t.pattern % pattern_count]; // the pattern Step Edit edits
            const int n = lane_event(p, sound_step(ui_, p), steps_lane(t));
            if (n >= 0) {
                const auto& e = p.events[size_t(n)];
                step_slot = e.sample ? e.sample - 1u
                          : t.engine == EngineKind::Keygroup ? t.pads[0].sample
                          : e.key >= sampler_first_note ? t.pads[(e.key - sampler_first_note) % sampler_pads].sample : no_sample;
                step_gain = t.engine == EngineKind::Keygroup ? t.pads[0].gain
                          : e.key >= sampler_first_note ? t.pads[(e.key - sampler_first_note) % sampler_pads].gain : 0;
            }
        }
        const bool sheet = ui_.page == PageId::Samples && ui_.browse.up();
        const bool step_slices = sounds_open(ui_) && ui_.sounds_slices && step_slot < sample_slots;
        unsigned slot = ui_.page == PageId::Chop ? context_.chop_cut_slot() // Chop: CLEAN shows the drums stem
                      : sheet ? unsigned(ui_.browse.slot) // the trim sheet's file
                      : step_slices ? step_slot // the sounds' SLICES: the step's sample
                      : t.pads[t.last_pad % sampler_pads].sample;
        // Each waveform as loud as its pad plays it: Normalize is the pad's gain, not in the file's peaks (shell/wave_gain.h).
        const int chop_pad = ui_.page == PageId::Chop ? context_.chop_kit_pad() : -1;
        const int wave_gain = ui_.page == PageId::Chop ? (chop_pad >= 0 ? t.pads[size_t(chop_pad)].gain : 0)
                            : sheet ? 0 // a file, on no pad yet
                            : step_slices ? step_gain
                            : t.pads[t.last_pad % sampler_pads].gain;
        out.step_wave_shown = step_slot < sample_slots && library_->thumbnail(step_slot, 0, 0, out.step_wave.data(), unsigned(out.step_wave.size()));
        raise_wave(out.step_wave, step_gain);
        out.sample = slot < sample_slots ? library_->slot(slot) : LoadedSample {};
        raise_wave(out.sample.overview, wave_gain);
        for (auto& side : out.sample.sides) raise_wave(side, wave_gain);
        out.zone_file = out.sample.instrument && ui_.page != PageId::Chop ? library_->zone_file(slot, ui_.zone) : std::string();
        // Trim and Chop zoomed in: the view's own peaks, from the audio (the overview's 512 are too few that close).
        const FrameView view = zoomed_view();
        out.detail_from = out.detail_to = 0;
        uint8_t* const sides[2] = {out.detail_sides[0].data(), out.detail_sides[1].data()};
        if (view.width() && slot < sample_slots && library_->detail(slot, view.from, view.to, out.detail.data(), unsigned(out.detail.size()), sides)) {
            out.detail_from = view.from; out.detail_to = view.to;
            raise_wave(out.detail, wave_gain);
            for (auto& side : out.detail_sides) raise_wave(side, wave_gain);
        }
        out.pad_waves_shown = 0;
        if (sounds_open(ui_) && !ui_.sounds_slices) { // Step Edit's sounds on the pads: the shown track's bank
            const auto& source = project_->tracks[ui_.sounds_track % track_count];
            for (unsigned n = 0; n < 16; ++n) {
                const auto& pad = source.pads[(ui_.sounds_bank % sampler_banks * 16 + n) % sampler_pads];
                if (pad.used() && library_->thumbnail(pad.sample, pad.start, pad.end, out.pad_waves[n].data(), 32)) {
                    raise_wave(out.pad_waves[n], pad.gain);
                    out.pad_waves_shown = uint16_t(out.pad_waves_shown | 1u << n);
                }
            }
        } else if ((ui_.page == PageId::Pads || ui_.sample_held) && t.engine == EngineKind::Sampler) // pads B (and Sample held's): the bank's sixteen waveforms
            for (unsigned n = 0; n < 16; ++n) {
                const auto& pad = t.pads[t.bank % sampler_banks * 16 + n];
                if (pad.used() && library_->thumbnail(pad.sample, pad.start, pad.end, out.pad_waves[n].data(), 32)) {
                    raise_wave(out.pad_waves[n], pad.gain);
                    out.pad_waves_shown = uint16_t(out.pad_waves_shown | 1u << n);
                }
            }
        if (ui_.page == PageId::Samples) {
            out.files = library_->files(); out.sample_root = library_->root(); out.files_folder = library_->folder(); out.files_top = library_->top();
        }
    }
    out.history.clear();
    out.history_redos = 0;
    if (ui_.history) { // the undo list's rows, top down: the steps undone, then the steps done (shell/history_list.h)
        const auto& edits = context_.edits;
        const unsigned redos = unsigned(edits.redos()), kept = unsigned(edits.size());
        out.history_redos = uint16_t(redos);
        for (unsigned row = 0; row + 1 < history_rows(redos, kept); ++row) {
            bool redo = false;
            unsigned index = 0;
            if (!history_edit_at(row, redos, kept, redo, index)) break;
            const Edit& e = redo ? edits.undone(index) : edits.kept(index);
            out.history.push_back({notice_plain(e.what), e.track, e.at, history_kind(e)}); // a name in it marked (notice_name)
        }
    }
    if (whole)
        for (unsigned t = 0; t < track_count; ++t)
            for (unsigned n = 0; n < pattern_count; ++n) sketch_of(patterns_->at[t][n], out.sketches[t][n]);
    else if (snapshot_verify) { // the light frame against a whole one: a kit or a sketch that differs was changed with no word of it
        bool same = same_kits(out.project, *project_);
        for (unsigned t = 0; t < track_count && same; ++t)
            for (unsigned n = 0; n < pattern_count && same; ++n) {
                PatternSketch fresh = out.sketches[t][n];
                sketch_of(patterns_->at[t][n], fresh);
                same = std::memcmp(&fresh, &out.sketches[t][n], sizeof fresh) == 0;
            }
        if (!same) {
            stale_.fetch_add(1, std::memory_order_relaxed);
            for (unsigned t = 0; t < track_count; ++t) {
                out.project.tracks[t] = project_->tracks[t];
                for (unsigned n = 0; n < pattern_count; ++n) sketch_of(patterns_->at[t][n], out.sketches[t][n]);
            }
        }
    }
    out.whole = whole;
    out.sent_seen = context_.sent;
    if (whole) { out.heavy_serial = serial; out.whole_at = now; }
    out.freeze = context_.prints.freeze; // freeze plan F2c
    out.prints_kept = {};
    for (const auto& r : context_.prints.records) ++out.prints_kept[r.track % track_count];
    out.print = context_.printer ? context_.printer->progress() : PrintProgress {};
    out.stems = library_ ? library_->stems_progress() : StemsProgress {};
    out.live_load = context_.live_load;
    out.printing_tracks = host.printing_tracks();
    out.thawing = context_.thawing; // freeze plan F2d
    {
        unsigned t = ui_.track % track_count, live = (host.playing() ? unsigned(host.pattern_of(t)) : project_->tracks[t].pattern) % pattern_count;
        out.print_peaks_known = false;
        for (const auto& [n, peaks] : context_.print_peaks[t])
            if (n == live) { out.print_peaks = peaks; out.print_peaks_known = true; }
    }
    out.song_playing = host.song_playing();
    out.song_bar = host.song_bar();
    {
        const auto& lp = host.looper();
        out.looper_on = lp.enabled_now();
        out.loop_tick = lp.beat_tick();
        for (unsigned n = 0; n < loop_tracks; ++n) {
            auto& l = out.loops[n];
            l.view = lp.view(n);
            l.meter = host.loop_meter(n);
            if (ui_.page == PageId::Looper) for (unsigned c = 0; c < looper::peak_columns; ++c) l.peaks[c] = lp.peak(n, c);
        }
    }
    for (unsigned t = 0; t < track_count; ++t) out.meters[t] = host.meter(t);
    // The voices of the track in view, placed where they are heard: the device frame heard when this frame reaches the
    // panel (the audio clock, at the device's own rate, less what the PCM holds queued, a draw and a push from now:
    // issue 128, the head trailed the sound) against the frame the taps stand at.
    host.watch_taps(int(ui_.track % track_count));
    if (!host.taps(out.taps) || out.taps.track != ui_.track % track_count) out.taps = TrackTaps {};
    out.tap_frames = 0;
    if (const auto& clock = host.audio_clock(); clock.known() && out.taps.track != 255) {
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() +
                  int64_t(screen_lead_us) * 1000;
        out.tap_frames = double(clock.frame_at(int64_t(ns))) - double(clock.latency_frames()) - double(out.taps.stamp);
    }
    trail.update(out.taps, out.tap_frames, now);
    { // roadmap P3, for remote checks: the voices heard now and their slots
        uint64_t slots = 0;
        unsigned heard = 0;
        for (unsigned n = 0; n < out.taps.count; ++n) {
            const auto& v = out.taps.voice[n];
            if (v.flags & (tap::Choked | tap::Waiting)) continue;
            ++heard;
            if (v.slot < 64) slots |= uint64_t(1) << v.slot;
        }
        voices_now.store(heard, std::memory_order_relaxed);
        voice_slots.store(slots, std::memory_order_relaxed);
    }
    out.heads = trail.heads();
    out.grains = trail.grains();
    out.compression = host.compression();
    out.main_volume = main_volume.load(std::memory_order_relaxed);
    {
        float level = -90, reduce = 0;
        host.compressor_activity(level, reduce);
        comp_trail.update(level, reduce, now);
        out.comp_trail = comp_trail.trail();
        for (unsigned n = 0; n < strip_channels; ++n) { const auto m = host.strip_meter(n); out.strips[n] = {m.left, m.right, m.reduction}; }
        const auto& own = out.strips[mixer_strip(ui_)]; // the mixer's channel in hand (its COMP block)
        const float peak = std::max(own.left, own.right);
        strip_trail.update(peak > 1e-5f ? 20 * std::log10(peak) : -90.0f, own.reduction, now);
        out.strip_trail = strip_trail.trail();
        // The mixer's EQ picture: the engine taps the channel in hand only while its EQ is in view.
        const int tap = ui_.page == PageId::Mixer && mixer_block_of(ui_, channel_kind(mixer_strip(ui_))) == block_eq ? int(mixer_strip(ui_)) : -1;
        if (tap != spectrum_tapped) { host.set_spectrum_tap(tap); spectrum_tapped = tap; spectrum_view.clear(); }
        if (tap >= 0) spectrum_view.update(host.spectrum(), dsp::sample_rate(), now);
        out.spectrum = spectrum_view.bands();
        comp_bar.update(level, reduce, out.ticks, project_->bar_ticks(), out.playing);
        out.comp_bar = comp_bar.bar(); out.comp_ghost = comp_bar.ghost(); out.comp_bar_at = comp_bar.at();
    }
    out.flex_playing = host.flex_playing();
    if (host.stock_comp_on()) for (unsigned n = 0; n < 5; ++n) out.stock_comp_meter[n] = host.stock_comp_meter(n);
    out.now = now;
}

std::string Shell::summary() const {
    uint32_t pt = page_track.load(std::memory_order_relaxed);
    uint32_t st = stage_bits.load(std::memory_order_relaxed);
    std::string key;
    { std::lock_guard<std::mutex> guard(text_lock); key = stage_key_text; }
    for (auto& ch : key) if (ch == ' ') ch = '_';
    return "melodee_page=" + std::to_string(pt & 0xff) + " melodee_track=" + std::to_string((pt >> 8) + 1) +
           " melodee_stage=" + std::to_string((st & 0xf) + 1) + "." + std::to_string(((st >> 4) & 0xf) + 1) + " melodee_stage_key=" + key +
           " melodee_stage_card=" + std::to_string(((st >> 8) & 0xf) + 1) + " melodee_preset_due=" + std::to_string((st >> 12) & 1) +
           " melodee_preset=" + std::to_string(((st >> 16) & 0x3ff) + 1) +
           " melodee_bank=" + std::string(1, char('A' + ((st >> 26) & 7))) +
           " melodee_pad_sample=" + std::to_string(int(pad_sample.load()) == 0xffff ? -1 : int(pad_sample.load())) +
           " melodee_pad_frames=" + std::to_string(pad_frames.load()) + " melodee_tempo=" + std::to_string(tempo_now.load()) +
           " melodee_punch=" + std::to_string(int(host.punching())) + " melodee_buttons=" + button_text() + " melodee_pads=" + lit_pads_text() + " melodee_meter=" + meter_text() + " melodee_meter_db=" + meter_db_text() +
           " melodee_rec=" + std::to_string(rec_state.load()) + " melodee_count_in=" + std::to_string(host.count_in()) +
           " melodee_position=" + std::to_string(host.position_of(pt >> 8)) +
           " melodee_timed=" + std::to_string(host.timed_kept()) + "/" + std::to_string(host.timed_missed()) + "/" +
           std::to_string(host.timed_worst_frames()) + // notes played by hand on their frame / after it / the latest by
           // Roadmap P1: ratchets' hits after their first; notes trig conditions let through / held back; Fill held.
           " melodee_hits=" + std::to_string(host.ratchet_hits()) + " melodee_trigs=" + std::to_string(host.trigs_kept()) + "/" +
           std::to_string(host.trigs_dropped()) + " melodee_fill=" + std::to_string(int(host.filling())) +
           " melodee_follows=" + std::to_string(follows_total()) + " melodee_stopped=" + std::to_string(host.stopped_tracks()) + // roadmap P5
           " melodee_capture=" + std::to_string(capture_kept.load()) +
           // A project load: the Loading sheet up (and its samples still to come), the audio thread's parks, the last build.
           " melodee_loading=" + std::to_string(loading_now.load() & 1) + "/" + std::to_string(loading_now.load() >> 1) +
           " melodee_parks=" + std::to_string(host.parks()) + " melodee_load_us=" + std::to_string(load_us_now.load()) +
           " melodee_pattern_ticks=" + std::to_string(pattern_ticks.load()) + " melodee_events=" + std::to_string(pattern_events.load()) +
           " melodee_q=" + std::to_string(pattern_q.load()) + " melodee_first_tick=" + std::to_string(first_tick.load()) +
           " melodee_signature=" + std::to_string(signature_now.load() / 100) + "/" + std::to_string(signature_now.load() % 100) +
           " melodee_step=" + std::to_string(step_now.load() + 1) + " melodee_event=" + std::to_string(event_now.load()) + "/" +
           std::to_string(step_events_now.load()) + " melodee_event_tick=" + std::to_string(event_tick.load()) +
           " melodee_ask=" + std::to_string(ask_now.load()) + " melodee_motion=" + std::to_string(motion_now.load()) +
           " melodee_roll_key=" + std::to_string(roll_key_now.load()) + " melodee_roll_focus=" + std::to_string(roll_focus_now.load()) +
           " melodee_roll_view=" + std::to_string(roll_view_now.load() + 1) + " melodee_roll_top=" + std::to_string(roll_top_now.load()) +
           " melodee_sheet=" + std::to_string(sheet_now.load()) + pad_summary() + sample_summary()
           + input_summary() + fx_summary() + midi_io.summary(host) + midi_config_summary() + phase10_summary() +
           // Phase 10b: SD card access (0 home, 1 lending, 2 lent, 3 returning; the note shell/card_access.h's CardNote).
           " melodee_card=" + std::to_string(card_link.state.load()) + " melodee_card_note=" + std::to_string(card_link.note.load()) +
           " melodee_card_ejected=" + std::to_string(int(card_link.ejected.load())) + " melodee_card_locked=" + std::to_string(int(card_link.locked.load())) +
           " " + looper_status(host.looper()) +
           " melodee_plugins=" + (context_.plugins ? context_.plugins->summary() : std::string("none")) +
           " melodee_screens=" + (context_.plugins ? context_.plugins->screens() : std::string("none")) + p4_summary(host);
}

// Phase 10: undo (depth, redo waiting, the last step's name), Seq held, the sampler map, a pot gesture open.
std::string Shell::phase10_summary() const {
    uint32_t b = phase10_bits.load(std::memory_order_relaxed);
    std::string what;
    { std::lock_guard<std::mutex> guard(text_lock); what = undo_text; }
    for (auto& ch : what) if (ch == ' ') ch = '_';
    return " melodee_undo=" + std::to_string(b & 0xff) + " melodee_redo=" + std::to_string((b >> 8) & 1) +
           " melodee_undo_last=" + (what.empty() ? std::string("none") : what) + " melodee_seq_held=" + std::to_string((b >> 9) & 1) +
           " melodee_map=" + std::to_string((b >> 10) & 1) +
           " melodee_gesture=" + std::to_string((b >> 12) & 1) + " melodee_song_clips=" + std::to_string((b >> 16) & 0xfff) +
           " melodee_engine=" + std::to_string(b >> 28) + jam_summary();
}

// Jam capture: the run's bars and whether it logs now, the jams kept, JAMS open, and the song's markers and tempo
// points (what TAKE adds).
std::string Shell::jam_summary() const {
    uint32_t j = jam_bits.load(std::memory_order_relaxed);
    return " melodee_jam=" + std::to_string(j & 0x3ff) + "," + std::to_string((j >> 10) & 1) + " melodee_jams=" + std::to_string((j >> 11) & 0xf) +
           " melodee_jam_sheet=" + std::to_string((j >> 15) & 1) + " melodee_song_markers=" + std::to_string((j >> 16) & 0x1f) +
           " melodee_song_tempo_points=" + std::to_string((j >> 21) & 0x7f);
}

// Phase 9: MIDI Config as set (the settings are the MIDI thread's; these are copies taken in lights()).
std::string Shell::midi_config_summary() const {
    uint32_t m = midi_bits.load(std::memory_order_relaxed);
    return " melodee_midi_port=" + std::to_string(m & 1) + " melodee_midi_in_ch=" + std::to_string((m >> 1) & 31)
         + " melodee_midi_out_ch=" + std::to_string((m >> 6) & 31) + " melodee_pad_in=" + std::to_string((m >> 11) & 1)
         + " melodee_pad_out=" + std::to_string((m >> 12) & 3) + " melodee_sync_in=" + std::to_string((m >> 14) & 3)
         + " melodee_sync_out=" + std::to_string((m >> 16) & 3) + " melodee_thru=" + std::to_string((m >> 18) & 1)
         + " melodee_program_change=" + std::to_string((m >> 19) & 3) + " melodee_cv_out=" + std::to_string((m >> 21) & 1)
         + " melodee_cv_ppqn=" + std::to_string((m >> 22) & 255) + " melodee_track_ch=" + std::to_string(track_channel.load(std::memory_order_relaxed))
         + " melodee_midi_row=" + std::to_string(midi_row.load(std::memory_order_relaxed));
}

// Phase 7: Knob FX and the master compressor.
std::string Shell::fx_summary() const {
    uint32_t k = knob_bits.load(std::memory_order_relaxed), targets = knob_targets.load(std::memory_order_relaxed);
    uint32_t c = comp_bits.load(std::memory_order_relaxed), side = comp_side.load(std::memory_order_relaxed);
    char text[48];
    std::snprintf(text, sizeof(text), "%.1f", double(host.compression()));
    return " melodee_knob=" + std::to_string(k & 1) + " melodee_knob_bypass=" + std::to_string((k >> 1) & 1)
         + " melodee_rec_fx=" + std::to_string((k >> 2) & 1) + " melodee_knob_edit=" + std::to_string((k >> 3) & 1) // Knob FX C: 0 A, 1 B
         + " melodee_knob_entry=" + std::to_string((k >> 8) & 0xff)
         + " melodee_knob_kind=" + std::to_string((k >> 16) & 0xff) + " melodee_knob_cursor=" + std::to_string(k >> 24)
         + " melodee_knob_tracks=" + std::to_string(targets & 0xffff) + " melodee_knob_pads=" + std::to_string(targets >> 16)
         + " melodee_comp=" + std::to_string(c & 1) + " melodee_comp_color=" + std::to_string((c >> 1) & 1)
         + " melodee_comp_boost=" + std::to_string((c >> 2) & 0x3f) + " melodee_comp_attack=" + std::to_string((c >> 8) & 0xff)
         + " melodee_comp_release=" + std::to_string((c >> 16) & 0xff) + " melodee_comp_amount=" + std::to_string(c >> 24)
         + " melodee_comp_sidechain=" + std::to_string(side & 1) + " melodee_comp_key=" + std::to_string(((side >> 1) & 0x7f) + 1)
         + " melodee_comp_key_pad=" + std::to_string(((side >> 8) & 0xff) == MasterComp::whole_kit ? 0u : ((side >> 8) & 0xff) + 1)
         + " melodee_comp_reduction=" + text + padfx_summary() + fader_summary();
}

// Phase 8: the fader. melodee_fader_job: 0 off, 1 the track's target, 2 the page's own job;
// melodee_fader_kind: the card it drives (Binding::Kind), melodee_fader_value its value; takeovers 0 Pickup, 1 Scaled, 2 Instant.
std::string Shell::fader_summary() const {
    uint32_t f = fader_bits.load(std::memory_order_relaxed), v = fader_value.load(std::memory_order_relaxed);
    return " melodee_fader_target=" + std::to_string(f & 0xf) + " melodee_fader_on=" + std::to_string((f >> 4) & 1)
         + " melodee_fader_learned=" + std::to_string((f >> 14) & 1) + " melodee_fader_pin=" + std::to_string((f >> 15) & 1) // fader C
         + " melodee_fader_lock=" + std::to_string((f >> 23) & 1)
         + " melodee_fader_job=" + std::to_string((f >> 5) & 3) + " melodee_fader_engaged=" + std::to_string((f >> 7) & 1)
         + " melodee_fader_kind=" + std::to_string(v >> 16) + " melodee_fader_value=" + std::to_string(int(int16_t(v & 0xffff)))
         + " melodee_fader_light=" + std::to_string((f >> 16) & 0x7f) + " melodee_wheel=" + std::to_string((f >> 24) & 0x7f)
         + " melodee_takeover=" + std::to_string((f >> 8) & 3) + "," + std::to_string((f >> 10) & 3) + "," + std::to_string((f >> 12) & 3)
         + " melodee_fader_at=" + std::to_string(fader_at.load(std::memory_order_relaxed));
}

// Phase 7b: Pad FX and Flex Beat.
std::string Shell::padfx_summary() const {
    uint32_t b = padfx_bits.load(std::memory_order_relaxed), slots = punch_slots_bits.load(std::memory_order_relaxed);
    std::string kinds;
    for (unsigned n = 0; n < 4; ++n) kinds += (n ? "," : "") + std::to_string(int((slots >> (8 * n)) & 0xff) - 1);
    return " melodee_punch_bank=" + std::to_string(b & 3) + " melodee_engaged=" + std::to_string((b >> 2) & 0x1f)
         + " melodee_latched=" + std::to_string((b >> 7) & 0x1f) + " melodee_punch_selected=" + std::to_string(int((b >> 12) & 0xff) - 1)
         + " melodee_punch_slots=" + kinds + " melodee_live=" + std::to_string(host.live_punches()) + " melodee_kept=" + std::to_string(host.kept_punches())
         + " melodee_flex=" + std::to_string(host.flex_playing()) + " melodee_flex_mode=" + std::to_string((b >> 20) & 1)
         + " melodee_flex_quantize=" + std::to_string((b >> 21) & 1) + " melodee_flex_mix=" + std::to_string((b >> 22) & 0x7f)
         + " melodee_punch_quantize=" + std::to_string((b >> 29) & 1);
}

// Phase 6: Input Config, Sample Record, Audio Recall and renders.
std::string Shell::input_summary() const {
    uint32_t r = record_bits.load(std::memory_order_relaxed);
    static const char* const renders[] {"idle", "cued", "running", "tail", "done", "cancelled", "failed"};
    return context_.live_play.summary() + " melodee_take=" + std::to_string(unsigned(host.recorder().state())) + " melodee_take_frames=" + std::to_string(host.recorder().frames())
         + " melodee_rec_pad=" + std::to_string((r >> 8) & 0xff) + " melodee_rec_cuts=" + std::to_string((r >> 16) & 0x1f)
         + " melodee_input=" + std::to_string(r & 0xf) + " melodee_input_engine=" + std::to_string(host.record_source())
         + " melodee_monitor=" + std::to_string((r >> 4) & 3) + " melodee_monitoring=" + std::to_string(int(host.monitoring()))
         + " melodee_threshold=" + std::to_string(int8_t(r >> 24)) + " melodee_speaker=" + std::to_string(input_ ? int(input_->speaker_on()) : -1)
         + " melodee_recall_frames=" + std::to_string(uint64_t(host.recall().filled()) * uint32_t(dsp::model_rate) / std::max(1u, host.recall().rate()))
         + " melodee_recall_seconds=" + std::to_string(host.recall().seconds())
         + " melodee_render=" + renders[unsigned(host.bounce().state()) % 7] + " melodee_render_frames=" + std::to_string(host.bounce().frames())
         + " melodee_rendering=" + std::to_string((r >> 21) & 3) + " melodee_resample_pick=" + std::to_string((r >> 23) & 1)
         // Stems (shell/stems.h): the job's percent done, or idle.
         + " melodee_stems=" + (library_ && library_->stems_progress().busy ? std::to_string(int(library_->stems_progress().fraction * 100)) : std::string("idle"))
         // Freeze plan F3: an audio track's take (its ring's state, frames at the device's rate, track) and its regions' runs.
         + " melodee_audio_take=" + renders[unsigned(host.audio_take().state()) % 7] + " melodee_audio_take_frames=" + std::to_string(host.audio_take().taken())
         + " melodee_audio_take_track=" + std::to_string(host.audio_take_track()) + " melodee_audio_underruns=" + std::to_string(host.audio_underruns())
         + " melodee_audio_waits=" + std::to_string(host.audio_waits());
}

// Phase 4: the last pad's Sample Mode values, for remote checks.
std::string Shell::pad_summary() const {
    uint32_t b = pad_bits.load(std::memory_order_relaxed);
    static const char* const kinds[] {"velocity", "scale", "tune", "filter", "chords", "zones", "-", "-"};
    return " melodee_last_pad=" + std::to_string(((b >> 8) & 0xff) + 1) + " melodee_pad_loop=" + std::to_string(b & 1) +
           " melodee_pad_lock=" + std::to_string((b >> 1) & 1) + " melodee_pad_note_on=" + std::to_string((b >> 2) & 1) +
           " melodee_pad_reverse=" + std::to_string((b >> 3) & 1) + " melodee_pad_mono=" + std::to_string((b >> 4) & 1) +
           " melodee_pad_filter=" + pad_filter_name(PadFilter((b >> 16) & 0xf)) + " melodee_pad_link=" + std::to_string((b >> 20) & 0x1f) +
           " melodee_pad_decay_from=" + ((b >> 25) & 1 ? "start" : "end") +
           " melodee_pad_gain=" + std::to_string(pad_gain.load(std::memory_order_relaxed)) +
           " melodee_levels=" + std::to_string((b >> 5) & 1) + " melodee_levels_kind=" + kinds[(b >> 26) & 7] + p3_summary();
}

// Roadmap P3: the last pad's layers and loop crossfade, the voices heard and their sample slots.
unsigned Shell::follows_total() const {
    unsigned n = 0;
    for (unsigned t = 0; t < track_count; ++t) n += host.follows_of(t);
    return n;
}

std::string Shell::p3_summary() const {
    uint32_t p = p3_bits.load(std::memory_order_relaxed);
    static const char* const plays[] {"velocity", "cycle", "random"};
    std::string slots;
    uint64_t mask = voice_slots.load(std::memory_order_relaxed);
    for (unsigned n = 0; n < 64; ++n) if ((mask >> n) & 1) slots += (slots.empty() ? "" : ",") + std::to_string(n);
    return " melodee_pad_layers=" + std::to_string(p & 15) + " melodee_layer_play=" + plays[((p >> 4) & 15) % 3] +
           " melodee_pad_xfade=" + std::to_string((p >> 8) & 0xff) + " melodee_pad_pong=" + std::to_string((p >> 18) & 1) + " melodee_pad_quantum=" + ((p >> 17) & 1 ? "held" : (p >> 16) & 1 ? "on" : "off") + " melodee_voices=" + std::to_string(voices_now.load(std::memory_order_relaxed)) +
           " melodee_voice_slots=" + (slots.empty() ? "-" : slots);
}

// Phase 5: Chop, the last pad's region and file, the browser.
std::string Shell::sample_summary() const {
    uint32_t c = chop_bits.load(std::memory_order_relaxed), f = files_bits.load(std::memory_order_relaxed);
    std::string name, folder;
    { std::lock_guard<std::mutex> guard(text_lock); name = pad_name_text; folder = folder_text; }
    for (auto& ch : name) if (ch == ' ') ch = '_';
    for (auto& ch : folder) if (ch == ' ') ch = '_';
    return " melodee_chop_type=" + std::string(chop_mode_name(ChopMode((c & 3) | (c >> 4 & 1) << 2))) + " melodee_chop_slices=" + std::to_string((c >> 8) & 0xff) +
           " melodee_chop_slice=" + std::to_string(((c >> 16) & 0xff) + 1) + " melodee_chop_armed=" + std::to_string((c >> 2) & 1) +
           " melodee_chop_taking=" + std::to_string((c >> 3) & 1) + " melodee_pad_slots=" + std::to_string(c >> 24) +
           " melodee_pad_start=" + std::to_string(pad_start_now.load()) + " melodee_pad_end=" + std::to_string(pad_end_now.load()) +
           " melodee_pad_name=" + (name.empty() ? "-" : name) + " melodee_pad_root=" + std::to_string(pad_root_now.load()) +
           " melodee_files=" + std::to_string(f & 0xffff) +
           " melodee_file_cursor=" + std::to_string(((f >> 16) & 0x3fff) + 1) + " melodee_drive=" + ((f >> 30) & 1 ? "internal" : "card") +
           " melodee_preview=" + std::to_string(f >> 31) + " melodee_folder=" + (folder.empty() ? "-" : folder);
}

// The lit pads by number, 1-16.
std::string Shell::lit_pads_text() const {
    uint64_t rungs = pad_rungs.load(std::memory_order_relaxed), hues = pad_hues.load(std::memory_order_relaxed);
    std::string out;
    for (unsigned n = 0; n < 16; ++n) { // pad:hue rung, as 3:t4 (shell/pad_light.h: rung 1 faint .. 4 full; hue t, l, w, r, o)
        unsigned rung = unsigned(rungs >> (4 * n)) & 15;
        if (!rung) continue;
        if (!out.empty()) out += ',';
        out += std::to_string(n + 1) + ':' + pad_light::hue_letter(pad_light::Hue(unsigned(hues >> (4 * n)) & 15)) + std::to_string(rung);
    }
    return out.empty() ? "none" : out;
}

// The meter lights beside the screen: left and right as masks (bit 0 the bottom LED), and what they show.
std::string Shell::meter_text() const {
    uint32_t bits = meter_bits.load(std::memory_order_relaxed);
    return std::to_string(bits & 0xff) + ',' + std::to_string(bits >> 8 & 0xff) + ',' + (bits >> 16 & 1 ? "in" : "out");
}

// The levels the meters show now, left and right, in dBFS (-99 for silence).
std::string Shell::meter_db_text() const {
    bool input = meter_bits.load(std::memory_order_relaxed) >> 16 & 1;
    std::string out;
    for (unsigned side = 0; side < surface_meter_lights; ++side) {
        float level = input ? host.in_level(side) : host.out_level(side);
        char text[16];
        std::snprintf(text, sizeof text, "%.1f", level > 0 ? std::max(-99.0f, 20 * std::log10(level)) : -99.0f);
        out += (side ? "," : "") + std::string(text);
    }
    return out;
}

// Each lit button as name:level (1 faint, 2 bright), in the surface's order.
std::string Shell::button_text() const {
    static const char* const names[] {"sample", "seq", "pad-fx", "knob-fx", "shift", "pad-bank", "erase", "note-repeat",
                                      "b1", "b2", "b3", "chop", "mute", "loop", "16-levels", "sample-select", "tap-tempo",
                                      "minus", "plus", "sample-record", "seq-record", "stop", "play", "wheel-push"};
    uint64_t levels = button_levels.load(std::memory_order_relaxed);
    std::string out;
    for (unsigned n = 0; n < sizeof(names) / sizeof(names[0]); ++n) {
        unsigned level = unsigned(levels >> (2 * n)) & 3;
        if (!level) continue;
        if (!out.empty()) out += ',';
        out += names[n]; out += ':'; out += char('0' + level);
    }
    return out.empty() ? "none" : out;
}

} // namespace melodee
