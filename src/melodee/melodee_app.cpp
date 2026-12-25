// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/melodee_app.h"
#include "melodee/shell/card_paths.h"
#include "melodee/console/frame.h"
#include "melodee/console/words.h"
#include "melodee/crash_log.h"
#include "drivers/card_share.h"
#include "drivers/direct_monitor.h"
#include "drivers/mirror_stream.h"
#include "drivers/mixer.h"
#include "drivers/platform.h"
#include "surface/pads.h"
#include "drivers/power_button.h"
#include "drivers/sd_update.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/device_places.h"
#include "melodee/shell/stock_song.h"
#include "melodee/shell/track_colours.h"
#include "melodee/shell/update.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/stems_find.h"
#include "melodee/shell/voice.h"
#include "melodee/engine/dsp.h"
#include "melodee/pages/page.h"
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/move_screens.h"
#include "melodee/note_fx_screens/screens.h"
#include "melodee/net/adapter.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/ui/paint.h"
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <sched.h>
#include <sstream>
#include <string>
#include <thread>

extern char** environ;

namespace {
// Service thread: asks systemd to turn the MPC off. Only on the MPC itself
// (its stock binary is there), never on a computer running a host build. systemd stops this service first (the
// recovery script sees the system stopping and leaves the stock app off), then unmounts the card and powers down.
bool request_power_off() {
    if (access("/usr/bin/MPC Sample", F_OK) != 0) return false;
    sync(); // the project and settings on the card before anything stops
    char systemctl[] = "/bin/systemctl", no_block[] = "--no-block", poweroff[] = "poweroff";
    char* argv[] = {systemctl, no_block, poweroff, nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, systemctl, nullptr, nullptr, argv, environ) != 0) return false;
    int status = 0;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0; // --no-block: it only queues the job
}

// Service thread: stops the stock web server (Akai's updater, port 80) so the web page (web/web_app.h) takes port 80.
// Only on the MPC. The base's restore-stock.sh starts it again whenever Melodee stops, a crash too.
void stop_stock_web_server() {
    if (access("/usr/bin/MPC Sample", F_OK) != 0) return;
    char systemctl[] = "/bin/systemctl", stop[] = "stop", unit[] = "az0x-webserver.service";
    char* argv[] = {systemctl, stop, unit, nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, systemctl, nullptr, nullptr, argv, environ) != 0) return;
    int status = 0;
    waitpid(pid, &status, 0);
}
} // namespace


// Screen Mirror's thread is the runtime's: its rule (usb_lease()) reads what goes next.
MelodeeApp::~MelodeeApp() {
    shell.set_controller_filter({});
    controllers.shutdown();
    set_mirror_access({});
}

MelodeeApp::MelodeeApp()
    : shell(host), library(host), plugins(host), printer(&library), frame(std::make_unique<melodee::Snapshot>()) {
    melodee::fit_profile(melodee::app_profile()); // before the input and screen threads, which read it; the rack's and the print engine's run already and never read midi_fx
    melodee::crash_log::install(); // before the threads start, so a crash on any of them leaves a report on the card
    melodee::load_note_fx_font(); // before the rack's screen thread or the display's draws
    shell.set_library(&library);
    plugins.keep_index();
    shell.set_plugins(&plugins);
    if (schwung::device().on_card) { // GET MORE: where Melodee installs modules, and plug-ins, itself (the MPC)
        shell.set_modules(&modules);
        shell.set_plugin_store(&plugin_store);
    }
    shell.set_printer(&printer);
    printer.set_pager(&host.streams()); // freeze plan F2b: prints are read through the instruments' pager
    shell.set_store(&store);
    shell.set_input(&input_route);
    if (melodee::stock_flex_beat()) host.use_stock_flex(); // before the first block: it makes the shapes' history
    if (melodee::stock_pad_sound()) host.use_stock_pads(); // before the first block: its filters' tables
    if (melodee::stock_comp()) { // the master's end as the stock app's
        host.use_stock_comp(); // before the first block: its makeup's ring
        host.use_stock_output(); // no soft knee from -1 dBFS before the converter
    }
    if (melodee::stock_pad_fx()) host.use_stock_pad_fx(); // before the first block: its delay lines
    if (melodee::stock_sequencer()) { // the stock app's Note Repeat, metronome and RT Swing (shell/stock_seq.h), before the first block
        host.use_stock_repeat();
        host.use_stock_click();
        host.use_stock_sync();
        host.use_stock_launch();
        melodee::set_feel_grid(melodee::sixteenth_ticks);
    }
    if (melodee::stock_song()) host.use_stock_song_tail(melodee::stock_mixdown_tail); // the song's mixdown as the stock app's (shell/stock_song.h)
    // MIDI played by hand goes out as the audio thread emits it, not at the MIDI loop's next pass.
    host.set_hand_waker([](void* app) { static_cast<MelodeeApp*>(app)->session().wake_midi(); }, this);
    shell.context().live_wake = [this] { session().wake_midi(); };
    controllers.set_wake_midi([this] { session().wake_midi(); });
    shell.set_controller_filter([this](const MidiPortInfo& port, const MidiPacket& packet) {
        return controllers.on_midi(port, packet);
    });
    // The card's settings now, not first on the service thread: the runtime opens the audio device with
    // audio_format() as it starts, and Settings' rate from that first open spares a reopen moments later
    // (the codec powered down and up again, its mute shut a second, and the USB-C gadget rebound twice).
    const std::string projects = melodee::ProjectStore::projects_root(Platform().storage());
    const std::string own = melodee::ProjectStore::own_root(Platform().storage());
    if (!own.empty()) melodee::crash_log::set_folder(own + "/Crashes");
    shell.start_settings(melodee::ProjectStore::read_settings_file(projects).settings);
    shell.load_engine();
    // The tracks render on several cores (roadmap P2). Floating: a worker for each core beside the audio thread, every
    // one free to run anywhere. Pinned: the audio thread on core 1 and two workers on cores 2 and 3, the rest of Melodee
    // kept on core 0 (keep_rest_off()). $MELODEE_RENDER_THREADS: "pinned", or how many floating workers.
    unsigned cores = std::max(std::thread::hardware_concurrency(), 1u);
    bool pinned = render_pinned_default && cores >= 4;
    unsigned workers = pinned ? 2u : std::min(cores - 1, 3u);
    if (const char* own = std::getenv("MELODEE_RENDER_THREADS")) {
        pinned = std::string(own) == "pinned" && cores >= 4;
        workers = pinned ? 2u : unsigned(std::clamp(std::atoi(own), 0, 7));
    }
    host.set_render_threads(workers, 150000, pinned);
    host.set_overload_guard(true); // near a block's time, voices go before a dropout comes (roadmap P2)
    host.set_parking(true);        // a project load fades out and builds off the audio thread (Context::send_reload)
}

// A dropout (roadmap P2): the busiest track as it came, its share of a block (both held at their recent peak).
void MelodeeApp::note_dropout() {
    unsigned xruns = session().audio.xruns.load(std::memory_order_relaxed);
    if (xruns == xruns_seen) return;
    xruns_seen = xruns;
    int t = host.busiest_track();
    dropout_track.store(t >= 0 ? unsigned(t) + 1 : 0, std::memory_order_relaxed);
    dropout_load.store(t >= 0 ? unsigned(std::lround(host.track_load(unsigned(t)) * 1000)) : 0, std::memory_order_relaxed);
}

// Pinned (roadmap P2): every thread of Melodee's but the audio thread and the render workers onto core 0, those
// already running and, every two seconds, any started since (a thread starts where the one that made it was, so
// most are born there). Service thread.
void MelodeeApp::keep_rest_off() {
#if defined(__linux__)
    if (!host.render_pinned()) return;
    uint32_t now = now_ms();
    if (pinned_at && now - pinned_at < 2000) return;
    pinned_at = now ? now : 1;
    cpu_set_t first;
    CPU_ZERO(&first);
    CPU_SET(0, &first);
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/task", error)) {
        int tid = std::atoi(entry.path().filename().c_str());
        if (tid > 0 && !host.rendering_thread(tid)) sched_setaffinity(pid_t(tid), sizeof first, &first);
    }
#endif
}

// MIDI out and sync are timed on the device's own clock: its rate and the frames it keeps queued. A new rate
// silences the engine until the shell has sent the project again; USB-C in is converted to the rate.
void MelodeeApp::audio_opened(const AudioFormat& format) {
    host.set_audio_format(format.rate, format.latency_frames());
    input_route.set_device_rate(format.rate);
    host_out.set_device_rate(format.rate);
}

uint32_t MelodeeApp::now_ms() const {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count());
}

static_assert(usb_stem_count == melodee::track_count && usb_stem_frames == melodee::EngineHost::block && audio_frames <= usb_stem_frames,
              "one USB-C stem a track, a block at a time");

void MelodeeApp::render(const AudioBlock& input, AudioBlock& output) {
    usb_full = shell.usb_full_volume();
    const bool direct = shell.usb_direct_on();
    host.set_usb_direct(direct);
    host.set_usb_submixes(shell.usb_submixes_on());
    const float* usb = input_route.usb_block(audio_frames);
    // The input as Melodee hears it, where a Schwung module reads it, before anything renders (the MPC's; the Move's
    // own loop puts its input there itself).
    schwung::module_input_heard({input.data(), usb, host.record_source(), host.input_taken(), shell.input_gain(), unsigned(melodee::dsp::sample_rate())});
    host.render(output.data(), audio_frames, shell.volume(), input.data(), &stem_block.track[0][0], usb, usb_full ? usb_block.data() : nullptr);
    // The USB DEVICE page (a device on the port while it is a USB host): the main mix, after MAIN VOLUME, to the device
    // at OUT LEVEL when OUT TO is it or Both; the jacks go quiet when it is the device alone and the device plays.
    input_route.set_host_gain(shell.usb_dev_in_gain());
    if (host_out_live.load(std::memory_order_acquire)) {
        const unsigned out_to = shell.usb_dev_out();
        if (out_to != 0) {
            const float gain = shell.usb_dev_out_gain();
            int32_t top = 0;
            for (size_t i = 0; i < output.size(); ++i) {
                float v = std::clamp(float(output[i]) * gain, -2147483520.0f, 2147483520.0f);
                host_out_block[i] = int32_t(v);
                top = std::max(top, host_out_block[i] == INT32_MIN ? INT32_MAX : std::abs(host_out_block[i]));
            }
            host_out.push(host_out_block.data(), audio_frames);
            float peak = float(top) / 2147483648.0f;
            if (peak > host_out_peak.load(std::memory_order_relaxed)) host_out_peak.store(peak, std::memory_order_relaxed);
        }
        if (out_to == 1 && host_out.state() == UsbStreamState::Running) output.fill(0);
    }
    // Settings' USB-C in Direct: what a computer plays goes straight to the jacks, dry, while something here would
    // have played it, at the level it would have (before its effects), the direct level and the main volume, eased
    // (base's drivers/direct_monitor.h).
    const float gain = shell.volume() * shell.usb_direct_gain();
    direct_monitor().set(direct && host.usb_heard(), gain * host.usb_gain_left(), gain * host.usb_gain_right());
}

void MelodeeApp::surface(const SurfaceEvent& event) {
    // A remote tool's prompt owns the controls while it is shown.
    if (session().prompting.load() && event.input.kind == SurfaceInput::Kind::Button) return;
    // A press during the boot animation fades it out, and still counts.
    bool pressed = (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) ||
                   (event.pad >= 0 && (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0);
    if (pressed && !event.syncing) boot_skip.store(true, std::memory_order_relaxed);
    if (!event.syncing) touched.store(now_ms(), std::memory_order_relaxed); // any control: the screensaver goes, or waits
    shell.surface(event, now_ms());
}

void MelodeeApp::gamepad(const GamepadEvent& event) {
    // A remote tool's prompt owns the controls while it is shown; a key during the boot animation fades it out.
    if (session().prompting.load() && event.kind == GamepadEvent::Kind::Key) return;
    if (event.kind == GamepadEvent::Kind::Key && event.down) boot_skip.store(true, std::memory_order_relaxed);
    touched.store(now_ms(), std::memory_order_relaxed); // the screensaver goes, or waits
    console.gamepad(event, now_ms());
}

void MelodeeApp::move_input(const MoveInput& event) {
    // As gamepad(): a remote tool's prompt owns the controls, a press fades the boot animation out.
    const bool press = event.down && (event.kind == MoveInput::Kind::Pad || event.kind == MoveInput::Kind::Button ||
                                      event.kind == MoveInput::Kind::Step);
    if (session().prompting.load() && (press || event.kind == MoveInput::Kind::Button)) return;
    if (press) boot_skip.store(true, std::memory_order_relaxed);
    touched.store(now_ms(), std::memory_order_relaxed); // the screensaver goes, or waits
    move_layer.input(event, now_ms());
}

// The Move's pads in the cycle that read them (melodee/move/direct_pads.cpp): a plain note sounds in this block. Not
// while a remote tool's prompt owns the controls (move_input() drops the press then).
void MelodeeApp::move_now(const MoveInput& event) {
    move_now_seen.fetch_add(1, std::memory_order_relaxed);
    if (session().prompting.load(std::memory_order_relaxed)) return;
    move_layer.hand(event, host);
}

void MelodeeApp::midi(const MidiPortInfo& port, const MidiPacket& packet) {
    if (packet.size && packet.bytes[0] < 0xF8) touched.store(now_ms(), std::memory_order_relaxed); // notes, not the clock
    shell.midi(port, packet, now_ms());
}
void MelodeeApp::midi_lost() { shell.midi_lost(); }
void MelodeeApp::midi_output(MidiOutput& out, Clock::time_point now) {
    RemoteMidi injected;
    while (remote_midi.pop(injected)) {
        MidiPortInfo port;
        port.address = "remote"; port.name = "melodee-midi"; port.input = true;
        port.driver = injected.usb ? "MIDI Gadget" : "SerialMIDI";
        injected.packet.timestamp_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
        shell.midi(port, injected.packet, now_ms());
    }
    if (panic_asked.exchange(false)) shell.midi_panic(now_ms());
    if (auto done = melodee::UsbHost::Answer(usb_host_done.exchange(0))) shell.usb_host_answer(done, now_ms());
    if (unsigned serial = machine.usb_cards_serial.load(std::memory_order_acquire); serial != usb_cards_seen) { // the USB DEVICE page's list
        usb_cards_seen = serial;
        std::vector<std::string> names;
        { std::lock_guard<std::mutex> lock(machine.usb_lock); names = machine.usb_cards; }
        shell.usb_cards(names, now_ms());
    }
    controllers.pump_midi(shell, out, now_ms());
    shell.midi_output(out, now, now_ms());
}

void MelodeeApp::lights(SurfaceLights& lights, Clock::time_point) {
    auto remote_ns = [] { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count()); };
    melodee::LooperAsk looper_ask;
    while (remote_looper.pop(looper_ask)) shell.looper_ask(looper_ask, now_ms());
    melodee::Context::PrintAsk print_ask;
    while (remote_print.pop(print_ask)) shell.print(print_ask);
    std::array<char, 40> stems_name {};
    while (remote_stems.pop(stems_name)) { // the song's stems, named, as Song's export makes them
        auto& context = shell.context();
        const uint8_t kind = context.ui.export_kind;
        context.ui.export_kind = melodee::export_kinds::stems;
        context.mixdown(stems_name.data());
        context.ui.export_kind = kind;
    }
    Remote remote;
    while (presses.pop(remote)) {
        touched.store(now_ms(), std::memory_order_relaxed); // a remote press, as a hand's
        if (remote.kind == 1) { // the wheel
            SurfaceEvent event;
            event.input.kind = SurfaceInput::Kind::Control; event.input.index = uint8_t(SurfaceControl::Wheel); event.input.delta = remote.delta;
            shell.surface(event, now_ms());
            continue;
        }
        auto press = [&](uint8_t index, bool down) {
            SurfaceEvent event;
            event.input.kind = SurfaceInput::Kind::Button; event.input.index = index; event.input.pressed = down;
            shell.surface(event, now_ms());
        };
        if (remote.kind == 3) { // a pot moved to a position; the top bit holds Shift around it
            bool shifted = remote.index & 0x80;
            if (shifted) press(uint8_t(SurfaceButton::Shift), true);
            SurfaceEvent event;
            event.input.kind = SurfaceInput::Kind::Control; event.input.index = remote.index & 0x7f; event.input.value = uint8_t(remote.delta);
            shell.surface(event, now_ms());
            if (shifted) press(uint8_t(SurfaceButton::Shift), false);
            continue;
        }
        if (remote.kind == 4) { press(remote.index, remote.delta != 0); continue; } // hold-BUTTON, release-BUTTON
        if (remote.kind == 5) { // hold-padN, release-padN
            SurfaceEvent event;
            bool down = remote.delta != 0;
            event.pad = remote.index;
            event.timestamp_ns = remote_ns(); // timed as a hand's, to the frame
            event.midi = {uint8_t(down ? 0x99 : 0x89), surface_pad_notes[remote.index % 16], uint8_t(down ? 100 : 0)};
            shell.surface(event, now_ms());
            continue;
        }
        if (remote.kind == 2) { // a pad, struck and let go; delta - 1 is a button held around it (Shift, Erase, ...)
            int held = remote.delta - 1;
            auto hold = [&](bool down) {
                SurfaceEvent event;
                event.input.kind = SurfaceInput::Kind::Button; event.input.index = uint8_t(held); event.input.pressed = down;
                shell.surface(event, now_ms());
            };
            bool holding = held >= 0;
            if (holding) hold(true);
            for (bool down : {true, false}) {
                SurfaceEvent event;
                event.pad = remote.index;
                event.midi = {uint8_t(down ? 0x99 : 0x89), surface_pad_notes[remote.index % 16], uint8_t(down ? 100 : 0)};
                event.timestamp_ns = remote_ns();
                shell.surface(event, now_ms());
            }
            if (holding) hold(false);
            continue;
        }
        uint8_t button = remote.index;
        // A remote press, as if by hand: down, then up; the top bit holds Shift around it.
        auto send = [&](uint8_t index, bool down) {
            SurfaceEvent event;
            event.input.kind = SurfaceInput::Kind::Button; event.input.index = index; event.input.pressed = down;
            shell.surface(event, now_ms());
        };
        bool shifted = button & 0x80;
        if (shifted) send(uint8_t(SurfaceButton::Shift), true);
        send(button & 0x7f, true); send(button & 0x7f, false);
        if (shifted) send(uint8_t(SurfaceButton::Shift), false);
    }
    if (console_home.load(std::memory_order_relaxed) && console.home(now_ms())) console_home.store(false, std::memory_order_relaxed); // the Brick starts on Step Edit (D7)
    console.tick(now_ms()); // held keys repeat, held sticks scroll
    move_layer.tick(now_ms()); // the Move's holds that came due
    shell.lights(lights, now_ms());
    shell.view([&](const melodee::Context&) { controllers.publish_pads(shell.pads_lit()); return 0; });
}

void MelodeeApp::move_lights(MoveLights& lights, Clock::time_point) { move_layer.lights(lights, now_ms()); }

std::string MelodeeApp::command(const std::string& action, const std::string& argument, Hardware&) {
    // USB-C in now, as UsbAudioInput::json(), and the round trip from a Note On played by hand to its sound back on it.
    if (action == "melodee-console") { // the right stick's gesture (D4): circling, or pushed and held
        if (argument == "circle" || argument == "hold")
            console.set_gesture(argument == "hold" ? melodee::console::Gesture::Hold : melodee::console::Gesture::Circle);
        else if (!argument.empty()) return "ERR use melodee-console [circle|hold]";
        const auto v = console.view();
        static const char* const zones[] {"soft", "picture", "cards"};
        return std::string("OK melodee-console layer=") + (v.layer == melodee::console::Layer::Live ? "live" : "nav") + " zone=" +
               zones[unsigned(v.zone) % 3] + " soft=" + std::to_string(v.soft + 1) + " card=" + std::to_string(v.card + 1) +
               " actions=" + std::to_string(int(v.actions)) + " gesture=" + (v.gesture == melodee::console::Gesture::Hold ? "hold" : "circle") +
               " home=" + std::to_string(int(console_home.load(std::memory_order_relaxed)));
    }
    if (action == "melodee-usb-input") { // and direct monitoring's counters (base's drivers/direct_monitor.h)
        const auto& d = direct_monitor();
        return "OK " + input_route.usb_json() + " loop=" + input_route.loop_json() + " direct={\"on\":" + std::to_string(int(d.on())) +
               ",\"attached\":" + std::to_string(int(d.attached())) + ",\"added\":" + std::to_string(d.added()) +
               ",\"slips\":" + std::to_string(d.slips()) + ",\"nudges\":" + std::to_string(d.nudges()) + ",\"short\":" + std::to_string(d.short_writes()) +
               ",\"lead\":" + std::to_string(d.lead()) + "}";
    }
    if (action == "melodee-render") { // melodee-render serial|parallel: the render workers left asleep or used again
        if (argument == "serial" || argument == "parallel") host.set_render_parallel(argument == "parallel");
        else if (!argument.empty()) return "ERR melodee-render serial|parallel";
        return std::string("OK melodee-render ") + (host.render_parallel() ? "parallel" : "serial");
    }
    if (action == "melodee-stems") { // melodee-stems NAME: the song's stems into Melodee/Stems/NAME (Song's export)
        if (argument.empty()) return "ERR melodee-stems NAME";
        std::array<char, 40> name {};
        std::snprintf(name.data(), name.size(), "%s", argument.c_str());
        return remote_stems.push(name) ? "OK melodee-stems " + argument : "ERR busy";
    }
    if (action == "melodee-unfreeze") { // freeze plan F2b: the track plays live again at once (its prints are kept)
        int track = std::atoi(argument.c_str());
        if (track < 1 || track > int(melodee::track_count)) return "ERR melodee-unfreeze TRACK";
        melodee::Context::PrintAsk ask;
        ask.track = uint8_t(track - 1);
        ask.mode = melodee::Context::PrintAsk::Unfreeze;
        return remote_print.push(ask) ? "OK melodee-unfreeze " + argument : "ERR busy";
    }
    if (action == "melodee-freeze" && (argument.empty() || argument == "status")) { // what is frozen, playing and asleep now
        auto bits = [](uint32_t b) {
            std::string out;
            for (unsigned t = 0; t < melodee::track_count; ++t) if ((b >> t) & 1) out += (out.empty() ? "" : ",") + std::to_string(t + 1);
            return out.empty() ? std::string("-") : out;
        };
        auto& ctx = shell.context(); // freeze plan F2d: its atomics only (this is not the MIDI thread)
        std::string s = "OK frozen=" + bits(host.frozen_tracks()) + " deep=" + bits(ctx.deep_now.load(std::memory_order_relaxed))
                      + " thawing=" + bits(ctx.thawing_now.load(std::memory_order_relaxed))
                      + " thaw_ms=" + std::to_string(ctx.thaw_took_now.load(std::memory_order_relaxed)) + " plugins=" + plugins.summary()
                      + " print_playing=" + bits(host.printing_tracks())
                      + " engine_asleep=" + bits(host.sleeping_tracks()) + " print_underruns=" + std::to_string(host.print_underruns())
                      + " print_waits=" + std::to_string(host.print_waits())
                      + " stream_underruns=" + std::to_string(const_cast<melodee::EngineHost&>(host).streams().underruns())
                      + " render_load=" + std::to_string(int(std::lround(host.render_load() * 1000))) + " track_load=";
        for (unsigned t = 0; t < melodee::track_count; ++t) s += (t ? "," : "") + std::to_string(int(std::lround(host.track_load(t) * 1000)));
        return s + " | " + printer.status();
    }
    if (action == "melodee-autosample") { // the auto sampler: melodee-autosample TRACK [LOW-HIGH] [step N] [layers auto|N] [hold S] [tail S] [pre|post] [loop|noloop] [raw] [check|auto]
        std::istringstream words(argument);
        int track = 0;
        const std::string usage = "ERR melodee-autosample TRACK [LOW-HIGH] [step N] [layers auto|1-8] [hold S] [tail S] [pre|post] [loop|noloop] [raw] [check|auto]";
        if (!(words >> track) || track < 1 || track > int(melodee::track_count)) return usage;
        melodee::Context::PrintAsk ask;
        ask.track = uint8_t(track - 1);
        ask.mode = melodee::Context::PrintAsk::AutoSample;
        auto& set = ask.sampling;
        std::string word;
        while (words >> word) {
            int low = 0, high = 0;
            if (std::sscanf(word.c_str(), "%d-%d", &low, &high) == 2 && low >= 0 && high <= 127 && low <= high) { set.low = uint8_t(low); set.high = uint8_t(high); continue; }
            if (word == "pre" || word == "post") { set.post_fx = word == "post"; continue; }
            if (word == "loop" || word == "noloop") { set.loop_auto = false; set.loop = word == "loop"; continue; } // else Auto
            if (word == "raw" || word == "peak") { set.normalize = word == "peak"; continue; } // the level as played (as it comes), or loudest at -1 dB
            if (word == "check") { ask.check = true; continue; }    // the check alone: what the plug-in is (melodee-print status)
            if (word == "auto") { ask.probe_first = true; continue; } // the check, then sampled as it heard
            std::string value;
            if (!(words >> value)) return usage;
            if (word == "step") set.step = uint8_t(std::clamp(std::atoi(value.c_str()), 1, 24));
            else if (word == "layers") set.layers = value == "auto" ? 0 : uint8_t(std::clamp(std::atoi(value.c_str()), 1, 8));
            else if (word == "hold") { set.hold_auto = false; set.hold = std::clamp(float(std::atof(value.c_str())), 0.05f, 30.0f); } // else Auto
            else if (word == "tail") set.tail = std::clamp(float(std::atof(value.c_str())), 0.0f, 30.0f);
            else return usage;
        }
        return remote_print.push(ask) ? "OK melodee-autosample " + argument : "ERR busy";
    }
    if (action == "melodee-print" || action == "melodee-freeze") { // freeze plan F2a / F2b: prints of one track's patterns, or the track frozen on them
        const bool freezing = action == "melodee-freeze";
        if (!freezing && (argument.empty() || argument == "status")) return "OK " + printer.status();
        if (!freezing && argument == "cancel") { printer.cancel(); return "OK melodee-print cancel"; }
        melodee::Context::PrintAsk ask;
        if (freezing) ask.mode = melodee::Context::PrintAsk::Freeze;
        std::istringstream words(argument);
        std::string word;
        int track = 0;
        if (!(words >> track) || track < 1 || track > int(melodee::track_count))
            return "ERR " + action + " TRACK [A1,B2..|1..128|all] [pre|post] [loop|ring|cut]" + (freezing ? " [deep]" : "");
        ask.track = uint8_t(track - 1);
        while (words >> word) {
            if (word == "deep" && freezing) ask.deep = true; // freeze plan F2d: every pattern with notes, its plug-ins let go
            else if (word == "pre" || word == "post") ask.tap = word == "pre" ? melodee::PrintTap::PreFx : melodee::PrintTap::PostFx;
            else if (word == "loop") ask.tail = melodee::PrintTail::Loop;
            else if (word == "ring") ask.tail = melodee::PrintTail::Ring;
            else if (word == "cut") ask.tail = melodee::PrintTail::Cut;
            else if (word == "all") ask.all = true;
            else {
                std::istringstream list(word);
                std::string one;
                while (std::getline(list, one, ',')) {
                    int p = -1;
                    if (one.size() >= 2 && std::toupper(static_cast<unsigned char>(one[0])) >= 'A' &&
                        std::toupper(static_cast<unsigned char>(one[0])) < 'A' + int(melodee::pattern_banks)) {
                        int pad = std::atoi(one.c_str() + 1);
                        if (pad >= 1 && pad <= int(melodee::pattern_pads)) p = (std::toupper(static_cast<unsigned char>(one[0])) - 'A') * int(melodee::pattern_pads) + pad - 1;
                    } else if (!one.empty() && std::isdigit(static_cast<unsigned char>(one[0]))) {
                        int n = std::atoi(one.c_str());
                        if (n >= 1 && n <= int(melodee::pattern_count)) p = n - 1;
                    }
                    if (p < 0) return "ERR " + action + ": no clip " + one;
                    ask.patterns[unsigned(p) / 64] |= uint64_t(1) << (unsigned(p) % 64);
                }
            }
        }
        return remote_print.push(ask) ? "OK " + action + " " + argument : "ERR busy";
    }
    if (action == "melodee-update") { // melodee-update [DIR|card]: check for an update now, in DIR instead of the card
        update_override = argument == "card" ? std::string() : argument;
        update_rescan = true;
        update_skip.clear();
        return "OK melodee-update " + (update_override.empty() ? std::string("card") : update_override);
    }
    if (action == "melodee-midi" && argument == "panic") { // MIDI Config's MIDI Panic (docs/MIDI_TRACKS.md)
        panic_asked.store(true);
        return "OK melodee-midi panic";
    }
    if (action == "melodee-usb-host") { // melodee-usb-host status|on|off: the USB-C port a USB host or a device
        if (argument.empty() || argument == "status") return shell.context().usb_host_status();
        if (argument != "on" && argument != "off")
            return "ERR melodee-usb-host status|on|off";
        shell.context().usb_port().want(argument == "on"); // switched on the service thread; the row follows its answer
        return "OK melodee-usb-host " + argument + " asked";
    }
    if (action == "melodee-midi") { // melodee-midi [usb] 90 3c 64
        RemoteMidi m;
        std::string rest = argument;
        if (rest.rfind("usb ", 0) == 0) { m.usb = true; rest = rest.substr(4); }
        size_t at = 0;
        while (at < rest.size() && m.packet.size < 32) {
            while (at < rest.size() && rest[at] == ' ') ++at;
            if (at >= rest.size()) break;
            char* end = nullptr;
            long byte = std::strtol(rest.c_str() + at, &end, 16);
            if (end == rest.c_str() + at || byte < 0 || byte > 255) return "ERR melodee-midi takes hex bytes: [usb] 90 3c 64";
            m.packet.bytes[m.packet.size++] = uint8_t(byte);
            at = size_t(end - rest.c_str());
        }
        if (!m.packet.size) return "ERR melodee-midi takes hex bytes: [usb] 90 3c 64";
        return remote_midi.push(m) ? "OK melodee-midi " + argument : "ERR busy";
    }
    if (action == "melodee-looper") { // docs/LOOPER.md: status straight from the engine; the rest on the MIDI thread
        if (argument.empty() || argument == "status") return "OK " + melodee::looper_status(host.looper());
        melodee::LooperAsk ask;
        std::string error;
        if (!melodee::parse_looper(argument, ask, error)) return "ERR " + error;
        return remote_looper.push(ask) ? "OK melodee-looper " + argument : "ERR busy";
    }
    if (action != "melodee-press") return {};
    if (argument.rfind("wheel", 0) == 0 && argument.size() > 6 && (argument[5] == '+' || argument[5] == '-') &&
        std::isdigit(static_cast<unsigned char>(argument[6]))) { // wheel+N, wheel-N (not wheel-push)
        int delta = std::atoi(argument.c_str() + 5);
        return presses.push({1, 0, int8_t(std::clamp(delta, -64, 63))}) ? "OK melodee-press " + argument : "ERR busy";
    }
    {   // k1=64, or shift+k3=64 (Shift held around the move: the card's second parameter)
        bool shift_pot = argument.rfind("shift+", 0) == 0;
        std::string pot_text = shift_pot ? argument.substr(6) : argument;
        if (pot_text.size() > 3 && pot_text[0] == 'k' && pot_text[1] >= '1' && pot_text[1] <= '3' && pot_text[2] == '=') {
            int value = std::clamp(std::atoi(pot_text.c_str() + 3), 0, 127);
            auto pot = unsigned(SurfaceControl::K1) + unsigned(pot_text[1] - '1');
            return presses.push({3, uint8_t(pot | (shift_pot ? 0x80 : 0)), int8_t(value)}) ? "OK melodee-press " + argument : "ERR busy";
        }
    }
    if (argument.rfind("fader=", 0) == 0 && argument.size() > 6) { // fader=V: the fader to V (0..127), as if moved there
        int value = std::clamp(std::atoi(argument.c_str() + 6), 0, 127);
        return presses.push({3, uint8_t(SurfaceControl::Fader), int8_t(value)}) ? "OK melodee-press " + argument : "ERR busy";
    }
    // power: a short press of Power (not on the surface port): the Exit sheet opens, nothing more
    if (argument == "power") { shell.power_pressed(); return "OK melodee-press power"; }
    auto button_named = [](const std::string& wanted) {
        for (unsigned n = 0; n < surface_buttons.size(); ++n) {
            std::string name = surface_buttons[n].name;
            for (auto& c : name) c = char(c == ' ' ? '-' : std::tolower(static_cast<unsigned char>(c)));
            if (name == wanted) return int(n);
        }
        return -1;
    };
    // pad5, or a button held around it: shift+pad5, erase+pad5, pad-bank+pad5 (not pad-fx)
    auto plus = argument.rfind("+pad");
    size_t at = plus == std::string::npos ? 3 : plus + 4;
    bool pad_press = (plus == std::string::npos ? argument.rfind("pad", 0) == 0 : true) &&
                     argument.size() > at && std::isdigit(static_cast<unsigned char>(argument[at]));
    if (pad_press) {
        int held = plus == std::string::npos ? -1 : button_named(argument.substr(0, plus));
        if (plus != std::string::npos && held < 0) return "ERR no button " + argument.substr(0, plus);
        int pad = std::atoi(argument.c_str() + at);
        if (pad < 1 || pad > 16) return "ERR pads are pad1 to pad16";
        return presses.push({2, uint8_t(pad - 1), int8_t(held + 1)}) ? "OK melodee-press " + argument : "ERR busy";
    }
    // hold-shift ... release-shift: a button (or hold-pad5: a pad) held down across other presses
    for (const char* verb : {"hold-", "release-"}) {
        std::string prefix = verb;
        if (argument.rfind(prefix, 0) != 0) continue;
        std::string what = argument.substr(prefix.size());
        if (what.rfind("pad", 0) == 0 && what.size() > 3 && std::isdigit(static_cast<unsigned char>(what[3]))) {
            int pad = std::atoi(what.c_str() + 3);
            if (pad < 1 || pad > 16) return "ERR pads are pad1 to pad16";
            return presses.push({5, uint8_t(pad - 1), int8_t(prefix == "hold-")}) ? "OK melodee-press " + argument : "ERR busy";
        }
        int n = button_named(what);
        if (n < 0) return "ERR no button " + argument.substr(prefix.size());
        return presses.push({4, uint8_t(n), int8_t(prefix == "hold-")}) ? "OK melodee-press " + argument : "ERR busy";
    }
    bool shifted = argument.rfind("shift+", 0) == 0;
    std::string wanted = shifted ? argument.substr(6) : argument;
    if (int n = button_named(wanted); n >= 0) return presses.push({0, uint8_t(n | (shifted ? 0x80 : 0)), 0}) ? "OK melodee-press " + argument : "ERR busy";
    return "ERR melodee-press takes a button, optionally shift+: sample, seq, play, stop, top-left, wheel-push, ...";
}

void MelodeeApp::draw(juce::Graphics& g) {
    const DisplayCanvas& canvas = session().canvas;
    if (canvas.screen_only()) { draw_screen(g); return; } // the MPC
    if (canvas.smaller()) { // Ableton Move's 128 x 64, one colour: its own drawings (melodee/move_screens/)
        const uint32_t now = now_ms();
        const Shows shows = prepare_screen(now);
        if (shows == Shows::Boot) melodee::move_screens::draw_boot(move_frame, now);
        else if (shows == Shows::Saver) move_frame.clear();
        else melodee::move_screens::draw(move_frame, *frame);
        move_frame.paint(g);
        return;
    }
    // A larger panel (the Brick): the screen at its place, the console's hint bar and margins round it, redrawn at
    // the panel's scale only where the frame changed (console/frame.h). The runtime keeps the image between frames;
    // another frame presented since this one's last (the remote prompt) needs the whole of it again.
    if (!console_homed) { console_homed = true; console_home.store(true, std::memory_order_relaxed); } // the first frame: home
    const uint64_t presented = session().screen.presented.load(std::memory_order_relaxed);
    const bool whole = presented != console_presented + 1;
    console_presented = presented;
    const uint32_t now = now_ms();
    const Shows shows = prepare_screen(now);
    if (shows == Shows::Page && frame->ui.notice[0]) { // the notice in the console's keys (console/words.h)
        const std::string words = melodee::console::brick_words(frame->ui.notice);
        std::snprintf(frame->ui.notice, sizeof(frame->ui.notice), "%s", words.c_str());
    }
    const auto master = host.strip_meter(melodee::master_chain);
    auto view = console.view();
    view.used = true; // the hint bar from the first frame
    const auto row = console_frame.draw(g, canvas, *frame, view, {master.left, master.right},
                                        [&](juce::Graphics& page) { paint_screen(page, shows, now); }, shows == Shows::Page, whole);
    console.soft_row(row);
}

// The device's screen reader (shell/voice.h, shell/screen_reader.h; Ableton Move: Schwung's): what the screen shows,
// from the frame's snapshot, said once it has been still a moment. Screen thread; nothing where the device has no voice.
void MelodeeApp::speak(uint32_t now) {
    using namespace melodee;
    const auto& voice = device_voice();
    if (!voice.enabled || !voice.say || !voice.enabled()) return;
    const auto& snap = *frame;
    const auto& ui = snap.ui;
    ScreenReader::View view;
    if (ui.exit_open) view.view = ui.exit_asked ? "Shut down? Push to shut down, Back to stay" : "Power";
    else if (ui.name.open()) view.view = "Text entry";
    else if (ui.ask != UiState::Ask::None) view.view = "Question";
    else if (ui.menu) view.view = "Menu";
    else view.view = ScreenReader::page_name(ui.page);
    const auto& t = snap.project.tracks[ui.track % track_count];
    const char* kind = t.engine == EngineKind::Sampler ? "kit" : t.engine == EngineKind::Plugin ? "plug-in" : t.engine == EngineKind::Midi ? "MIDI"
                     : t.engine == EngineKind::Keygroup ? "keygroup" : t.engine == EngineKind::Audio ? "audio" : "empty";
    view.track = "Track " + std::to_string(ui.track % track_count + 1) + ", " + kind;
    if (const auto knob = move_screens::touched(snap); knob.knob)
        view.knob = knob.card.label.toStdString() + ", " + knob.card.value.toStdString() + (knob.card.unit.isEmpty() ? "" : " " + knob.card.unit.toStdString());
    if (ui.notice[0] && now - ui.notice_at < 1500) view.message = ui.notice;
    // A plug-in's own page that speaks for itself (a Schwung module's: Schwung's screen reader's words, as its pages
    // say them): its latest words in the knob's place, said once still.
    if (const auto at = plugin_screen_place(snap.project, ui); at.entry >= 0 && at.area == 0 && ui.plugin_panel.said_serial && ui.plugin_panel.said[0])
        view.knob = ui.plugin_panel.said;
    if (auto text = reader.next(view, now, voice.quit_hint); !text.empty()) voice.say(text);
}

void MelodeeApp::draw_screen(juce::Graphics& g) {
    const uint32_t now = now_ms();
    paint_screen(g, prepare_screen(now), now);
}

MelodeeApp::Shows MelodeeApp::prepare_screen(uint32_t now) {
    using namespace melodee;
    const bool booting = app_profile().boot_animation;
    if (boot_skip.exchange(false, std::memory_order_relaxed) && booting) boot.skip(now);
    if (booting && boot.covers(now)) return Shows::Boot; // the app starts drawing as the animation fades out
    shell.set_screen_lead(session().screen.draw_us.load(std::memory_order_relaxed) +
                          session().screen.last_push_us.load(std::memory_order_relaxed)); // issue 128
    shell.snapshot(*frame, now);
    speak(now); // a device's screen reader (shell/voice.h): what this frame shows
    { // Settings' Screensaver (shell/screensaver.h): not while the sequencer plays, a take waits or records, or a render runs
        using Take = TakeRecorder::State;
        const Take take = Take(frame->take.state);
        const Bounce::State render = Bounce::State(frame->render_state);
        const bool busy = frame->playing || take == Take::Armed || take == Take::Recording || take == Take::Cued ||
                          render == Bounce::State::Cued || render == Bounce::State::Running || render == Bounce::State::Tail;
        const bool shows = saver.shows(frame->ui.settings.screensaver, now, touched.load(std::memory_order_relaxed), busy);
        saver_shows.store(shows, std::memory_order_relaxed); // the service thread dims the backlight
        if (shows) {
            ui::use_palette(frame->ui.settings.palette);
            // Screensaver art on Cover: the selected track's cover, found from its first sample or instrument.
            saver_cover.clear();
            if (frame->ui.settings.saver_cover) {
                const auto& track = frame->project.tracks[frame->ui.track % track_count];
                for (unsigned k = 0; k < sampler_pads && saver_cover.empty() && (track.engine == EngineKind::Sampler || track.engine == EngineKind::Keygroup); ++k)
                    for (unsigned l = 0; l < pad_layers && saver_cover.empty(); ++l) {
                        const PadLayer layer = track.pads[k].layer(l);
                        if (layer.used() && layer.sample < frame->project.samples.size()) saver_cover = frame->project.samples[layer.sample].path;
                    }
            }
            return Shows::Saver;
        }
    }
    frame->audio_rate = session().audio.rate.load(std::memory_order_relaxed);
    frame->audio_periods = session().audio.periods.load(std::memory_order_relaxed);
    frame->audio_xruns = session().audio.xruns.load(std::memory_order_relaxed);
    frame->mirror_state = session().mirror.state.load(std::memory_order_relaxed);
    frame->mirror_width = session().mirror.width.load(std::memory_order_relaxed);
    frame->mirror_height = session().mirror.height.load(std::memory_order_relaxed);
    frame->mirror_fallback = session().mirror.fallback.load(std::memory_order_relaxed);
    frame->mirror_held = session().mirror.held.load(std::memory_order_relaxed);
    frame->mirror_network = session().mirror.network.load(std::memory_order_relaxed);
    { // System: how the machine is doing
        auto& m = frame->machine;
        m.cores = machine.cores.load(std::memory_order_relaxed);
        for (unsigned c = 0; c < m.core_load.size(); ++c) m.core_load[c] = machine.core_load[c].load(std::memory_order_relaxed);
        m.render_load = host.render_load();
        for (unsigned t = 0; t < melodee::track_count; ++t) m.track_load[t] = host.track_load(t);
        m.pdc_frames = host.compensation();
        for (unsigned n = 0; n < melodee::modulator_count; ++n) frame->mod_values[n] = host.modulator_value(n); // roadmap P4
        m.card = machine.card.load(std::memory_order_relaxed);
        m.card_free = machine.card_free.load(std::memory_order_relaxed);
        m.card_total = machine.card_total.load(std::memory_order_relaxed);
        m.stream_late = host.streams().underruns();
        m.plugins = machine.plugins.load(std::memory_order_relaxed);
        m.plugins_load = machine.plugins_load.load(std::memory_order_relaxed);
        m.usb_devices = machine.usb_devices.load(std::memory_order_relaxed);
        { std::lock_guard<std::mutex> lock(machine.usb_lock); m.usb_device = machine.usb_device; m.usb_cards = machine.usb_cards; }
        { std::lock_guard<std::mutex> lock(machine.usb_lock); m.network = machine.network; m.network_pin = machine.network_pin; }
        m.network_online = machine.network_online.load(std::memory_order_relaxed);
        m.usb_card_rate = machine.usb_card_rate.load(std::memory_order_relaxed);
        m.usb_card_in = machine.usb_card_in.load(std::memory_order_relaxed);
        m.usb_card_out = machine.usb_card_out.load(std::memory_order_relaxed);
        m.usb_in_peak = input_route.take_host_peak();
        m.usb_out_peak = host_out_peak.exchange(0, std::memory_order_relaxed);
    }
    show_track_colours(frame->project); // issue 69: the colour each track shows, as this frame's project has them
    controllers.publish_snapshot(*frame, now);
    ui::use_palette(frame->ui.settings.palette); // Settings > SCREEN: the colours and the face this frame is drawn in
    ui::use_face(ui::palette().face >= 0 ? unsigned(ui::palette().face) : frame->ui.settings.font); // LCD sets its own
    return Shows::Page;
}

void MelodeeApp::paint_screen(juce::Graphics& g, Shows shows, uint32_t now) {
    using namespace melodee;
    if (shows == Shows::Boot) { boot.draw(g, now); return; }
    if (shows == Shows::Saver) { saver.draw(g, now, saver_cover); return; }
    const bool booting = app_profile().boot_animation;
    ui::Paint p(g);
    g.fillAll(ui::colour::bg);
    if (!booting && frame->ui.starting) return; // the start project not in yet: no page of the empty one (ui_state.h)
    page_spec(frame->ui.page).draw(p, *frame);
    draw_overlays(p, *frame);
    if (booting) boot.draw(g, now); // its fade out, over the app; nothing once it has ended
}

// The speaker plays while neither headphones nor line out is plugged in (and
// not while the mic is monitored). The runtime leaves it as the stock app
// did, which is often off.
void MelodeeApp::jack(const JackEvent&, Hardware& hardware) {
    bool plugged = session().plugged(Jack::Headphones) == 1 || session().plugged(Jack::LineOut) == 1;
    input_route.service(hardware, plugged, host_target);
}

// System (round 2): each core's load and the plug-ins' every half second, the card's space every five (statvfs()
// can wait on a slow card, so not more often, and only while the card is Melodee's).
void MelodeeApp::read_machine(Hardware& hardware) {
    uint32_t now = now_ms();
    const uint32_t dt = now - machine_at;
    if (!machine_at || dt >= 500) {
        machine_at = now ? now : 1;
        auto times = hardware.platform.cpu_times(); // the whole machine first, then each core
        unsigned cores = times.size() > 1 ? unsigned(std::min<size_t>(times.size() - 1, machine.core_load.size())) : 0;
        if (cpu_before.size() == times.size())
            for (unsigned c = 0; c < cores; ++c)
                machine.core_load[c].store(uint8_t(std::lround(cpu_load(cpu_before[c + 1], times[c + 1]) * 100)), std::memory_order_relaxed);
        machine.cores.store(uint8_t(cores), std::memory_order_relaxed);
        cpu_before = std::move(times);
        auto use = plugins.usage();
        machine.plugins.store(uint8_t(std::min(255u, use.loaded)), std::memory_order_relaxed);
        machine.plugins_load.store(use.load, std::memory_order_relaxed);
    }
    // Read the USB devices only every 5 seconds, or in the case now == 0
    if (!usb_at || now - usb_at >= 5000) {
        usb_at = now ? now : 1;
        auto devices = shell.context().usb_connected_devices();
        machine.usb_devices.store(unsigned(devices.size()), std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(machine.usb_lock);
        machine.usb_device = devices.empty() ? std::string() : devices.front();
    }
    // The USB Ethernet adapter or the iPhone, every two seconds while the port is a USB host; NEW PIN, and what the
    // iPhone waits for, at once. The address shows with the PIN in force.
    const bool host = shell.context().usb_port().host(), new_pin = shell.context().take_new_network_pin();
    if (new_pin) page_access.renew();
    const melodee::net::PhoneState phone = follow_iphone(hardware, host);
    const bool phone_changed = phone != iphone_seen;
    iphone_seen = phone;
    if (!network_at || new_pin || phone_changed || now - network_at >= 2000 || (!host && machine.network_online.load(std::memory_order_relaxed))) {
        network_at = now ? now : 1;
        const melodee::net::Adapter adapter = host ? melodee::net::find_adapter() : melodee::net::Adapter {};
        {
            std::lock_guard<std::mutex> lock(machine.usb_lock);
            machine.network = melodee::net::network_words(adapter, phone);
            machine.network_pin = page_access.pin();
        }
        machine.network_online.store(adapter.state == melodee::net::AdapterState::Online, std::memory_order_relaxed);
    }
    if (hardware.card.status().state != CardShareState::Home) { machine.card.store(false, std::memory_order_relaxed); card_at = 0; return; }
    if (card_at && now - card_at < 5000) return;
    card_at = now ? now : 1;
    const StorageSpace* card = nullptr; // the first card among the mounts, as ProjectStore picks it
    auto storage = hardware.platform.storage();
    for (const auto& space : storage) if (melodee::card_mount(space.path)) { card = &space; break; }
    machine.card.store(card != nullptr, std::memory_order_relaxed);
    machine.card_free.store(card ? card->free_bytes : 0, std::memory_order_relaxed);
    machine.card_total.store(card ? card->total_bytes : 0, std::memory_order_relaxed);
}

// The iPhone's programs run while the port is a USB host. They are beside the app in RAM or on the card.
melodee::net::PhoneState MelodeeApp::follow_iphone(Hardware& hardware, bool host) {
    if (!host && !iphone) return melodee::net::PhoneState::None;
    if (!iphone) {
        melodee::net::TetherSetup setup;
        setup.programs = [](const std::string& top) {
            std::error_code error;
            const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
            return melodee::find_iphone_programs(error ? std::filesystem::path() : exe.parent_path(), top);
        };
        iphone = std::make_unique<melodee::net::IphoneTether>(std::move(setup));
    }
    iphone->want(host, hardware.card.status().state == CardShareState::Home ? library.card() : std::string());
    return host ? iphone->state() : melodee::net::PhoneState::None;
}

// The audio device on the USB-C port while it is a USB host (an FM-1, say: audio and MIDI in one device; its MIDI ports
// come in by themselves, base's drivers/hardware_midi.cpp): it plays the mix a computer would record. Input Config's
// USB source reads it (InputRoute::service).
void MelodeeApp::follow_usb_host(uint32_t now) {
    bool on = shell.context().usb_port().host();
    if (on != host_was || (on && now - host_cards_at >= 1000)) {
        host_was = on;
        host_cards_at = now;
        auto cards = on ? list_usb_host_cards() : std::vector<UsbHostCard> {};
        bool same = cards.size() == host_cards.size();
        for (size_t i = 0; same && i < cards.size(); ++i) same = cards[i].id == host_cards[i].id && cards[i].name == host_cards[i].name;
        if (!same) {
            host_cards = cards;
            std::vector<std::string> names;
            for (const auto& c : cards) names.push_back(c.name);
            { std::lock_guard<std::mutex> lock(machine.usb_lock); machine.usb_cards = names; }
            machine.usb_cards_serial.fetch_add(1, std::memory_order_release);
        }
    }
    const UsbHostCard* card = nullptr;
    if (on && !host_cards.empty()) card = &host_cards[std::min<size_t>(shell.context().usb_card_in_use(), host_cards.size() - 1)];
    host_target = card ? "host:" + card->id : std::string();
    std::string out_target = card && card->playback ? host_target : std::string();
    if (out_target != host_out_target) {
        host_out_target = out_target;
        host_out_live.store(false, std::memory_order_release);
        host_out.stop();
        if (!out_target.empty()) {
            host_out.set_device_rate(session().audio.rate.load());
            host_out.start(out_target);
            host_out_live.store(true, std::memory_order_release);
        }
    }
    machine.usb_card_in.store(card && card->capture, std::memory_order_relaxed);
    machine.usb_card_out.store(card && card->playback, std::memory_order_relaxed);
    unsigned rate = host_out.rate() ? host_out.rate() : input_route.usb_state() == UsbStreamState::Running ? input_route.usb_rate() : 0;
    machine.usb_card_rate.store(card ? rate : 0, std::memory_order_relaxed);
}

void MelodeeApp::service(Hardware& hardware) {
    keep_rest_off();
    note_dropout();
    read_machine(hardware);
    // Settings' USB HOST row or `melodee-usb-host`: the port switched here, up to a few seconds, never on the MIDI thread.
    if (auto done = shell.context().usb_port().service()) usb_host_done.store(uint8_t(done));
    follow_usb_host(now_ms());
    input_route.service(hardware, session().plugged(Jack::Headphones) == 1 || session().plugged(Jack::LineOut) == 1, host_target);
    host.looper().service(); // the Looper's memory in and out, its fits (docs/LOOPER.md)
    card_access(hardware);
    if (melodee::app_profile().card_updates) card_update(hardware);
    if (melodee::app_profile().web_page) web_service(hardware);
    // The card is Melodee's only while the base has it home: nothing reads or writes it meanwhile.
    if (hardware.card.status().state == CardShareState::Home && !warm_card(hardware)) {
        library.service(hardware);
        store.service(hardware);
    }
    modules_service(hardware);
    if (shell.leaving() || shell.powering_off()) {
        if (!controllers_stopped.load(std::memory_order_acquire)) {
            controllers.shutdown();
            controllers_stopped_at.store(now_ms(), std::memory_order_release);
            controllers_stopped.store(true, std::memory_order_release);
            session().wake_midi();
        }
    } else {
        controllers.service(hardware, library.card(), now_ms());
    }
    // POWER OFF on the Exit sheet, once the project is saved; if the MPC will not turn off, the stock app instead. A
    // device whose power key asks (Ableton Move) is answered yes, and turns itself off.
    if (shell.powering_off() && !power_off_asked) {
        power_off_asked = true;
        std::string why;
        if (hardware.power.asks() ? !hardware.power.answer(true, why) : !request_power_off()) {
            if (!why.empty()) std::cerr << "melodee: not turned off: " << why << '\n';
            power_off_failed.store(true);
        }
    }
    // A short press of Power opens the Exit sheet (a device that asks: its question).
    uint64_t presses = hardware.power.presses();
    if (power_known && presses > power_presses && !hardware.power.pressed()) shell.power_pressed(hardware.power.asks() && hardware.power.asking());
    if (!hardware.power.pressed()) { power_presses = presses; power_known = true; }
    // The sheet let go without POWER OFF while the device still asks: no, it stays on.
    const bool sheet = shell.exit_shown();
    if (power_sheet_seen && !sheet && hardware.power.asking() && !shell.powering_off() && !shell.leaving()) {
        std::string why;
        hardware.power.answer(false, why);
    }
    power_sheet_seen = sheet;
    // Settings' Screen row: the backlight, as a share of its range (0: as the MPC had it). While the screensaver
    // shows, its second step, if that is lower (shell/screensaver.h).
    const unsigned screen = shell.screen();
    const bool dim = saver_shows.load(std::memory_order_relaxed);
    if ((screen && screen != screen_applied) || dim != screen_dimmed) {
        auto backlight = hardware.platform.backlight();
        if (backlight.maximum > 0) {
            if (dim && !screen_dimmed) screen_lit = backlight.brightness; // what it comes back to when Settings leave it
            long level = screen ? std::max(1L, backlight.maximum * long(screen) / 100) : screen_lit;
            level = melodee::screensaver::backlight(level, backlight.maximum, dim);
            if (level >= 0 && level != backlight.brightness) hardware.platform.brightness(unsigned(level));
        }
        screen_applied = screen;
        screen_dimmed = dim;
    }
}

// The card's folders read into memory before anything else walks them (shell/card_warm.h). On the MPC's card that
// is a second or two, and it saves the minute the first walk of a plug-in's data folder otherwise costs every reader.
bool MelodeeApp::warm_card(Hardware& hardware) {
    const uint32_t now = now_ms();
    if (!card_looked_at || now - card_looked_at >= 2000 || card_warmed.empty()) { // the mounts read every two seconds, at once after a return
        if (card_warmed.empty() && card_looked_at && now - card_looked_at < 250) return false; // no card: looked for four times a second
        card_looked_at = now ? now : 1;
        std::string card;
        for (const auto& space : hardware.platform.storage())
            if (melodee::card_mount(space.path)) { card = space.path; break; }
        if (card != card_warmed) { // a card found, another one, or the same one back
            card_warmed = card;
            card_warm_at = now;
            if (!card.empty()) card_warm.start(card);
        }
    }
    // And before each project is loaded: a tenth of a second when its folders are still in memory, and the whole
    // read again when the system has let them go since (it does when memory runs short).
    if (unsigned loads = store.loads_asked(); loads != card_loads_seen) {
        card_loads_seen = loads;
        if (!card_warmed.empty() && !card_warm.running()) { card_warm_at = now; card_warm.start(card_warmed); }
    }
    return card_warm.running() && now - card_warm_at < card_warm_patience_ms;
}

// Schwung's modules (schwung/mpc_device.h): the card's folder linked into their view while the card is home, let go
// of while it is lent. Where they are kept on the card (Device::on_card: the MPC), Melodee's manager fetches and
// installs them (schwung/manager.h), and takes the card up on its own thread, which shows it to modules too: a card
// that comes shown to them before the manager uses it, one that goes let go of by the manager first, and a card not
// read whole read again every few seconds there rather than at each pass here. Elsewhere, or if its thread would not
// start, the view is given the card here, as before. Where the device names an interface a computer may share its
// internet on (Device::shared_internet: the MPC's usb0), a lease is asked there (net/usb_lease.h) on its own thread,
// and by the manager when a fetch finds no network; its name servers are shown to modules while it is held
// (schwung::give_name_servers()). The plug-in store (store/store.h) is started, given the card and lent the internet
// beside the manager.
void MelodeeApp::modules_service(Hardware& hardware) {
    const std::string top = hardware.card.status().state == CardShareState::Home ? library.card() : std::string();
    if (!modules_tried && schwung::device().on_card) {
        modules_tried = true;
        modules.set_view([](const std::string& card) {
            schwung::set_card(card);
            return card.empty() ? std::string() : schwung::card_folder();
        });
        // Twenty seconds at the most: the router asked (three seconds), or a patient ask (three DISCOVERs two seconds
        // apart), ends well before.
        if (melodee::net::UsbLease* asked = usb_lease()) {
            const auto internet = [this, asked](const std::atomic<bool>& stop) {
                return machine.network_online.load(std::memory_order_relaxed) || asked->need(20000, stop); // an adapter's network needs no computer's
            };
            modules.set_network(internet);
            plugin_store.set_network(internet);
        }
        web.use_manager(&modules); // the page's Get more tab: only here, where the modules are Melodee's to manage
        web.use_store(&plugin_store);
        modules.start(); // here, after keep_rest_off(): its thread starts where this one is kept
        plugin_store.start();
    }
    if (modules.running()) modules.set_card(top);
    else schwung::set_card(top);
    if (plugin_store.running()) plugin_store.set_card(top);
    if (lease) schwung::give_name_servers(lease->dns()); // the lease's names, for modules that look names up themselves
    const bool modules_changed = modules.take_changed(), store_changed = plugin_store.take_changed(); // both taken
    if (modules_changed || store_changed) plugins.card_changed(); // one installed, updated or removed: the rack looks again
}

// Lending waits for nothing of the card's own (a take or a render still writing refuses it): the manager's job on the
// card ends instead, within a second (a wait for the network at once; a module's archive coming in removed, one half
// unpacked finished or undone when the card is back), and the card is lent once nothing of the manager's is open on
// it and modules no longer see it. Only here is it waited for: a card pulled is handed over without waiting
// (modules_service()), and let go of on the manager's thread. The plug-in store lets go at the same time, and both are
// waited for within the one time.
bool MelodeeApp::modules_let_go() {
    constexpr uint32_t most_ms = 10000;
    const uint32_t start = now_ms();
    if (plugin_store.running()) plugin_store.release_card(0); // told, not waited for yet
    const bool modules_off = !modules.running() || modules.release_card(most_ms);
    const uint32_t waited = std::min(now_ms() - start, most_ms);
    const bool store_off = !plugin_store.running() || plugin_store.release_card(most_ms - waited);
    return modules_off && store_off;
}

// SD card access (shell/card_access.h): what the shell asked, done through the
// base's CardShare, and what came of it copied back for the shell.
void MelodeeApp::card_access(Hardware& hardware) {
    using melodee::CardNote;
    using melodee::CardRequest;
    auto& link = shell.card();
    auto& card = hardware.card;
    const auto asked = CardRequest(link.request.exchange(0));
    switch (asked) {
    case CardRequest::Lend:
        card_note = CardNote::None;
        card_warm.stop(); // nothing of Melodee's reads the card's device while it is lent
        if (gadget_mirror_live()) card_note = CardNote::Camera; // nothing let go: the camera would be unplugged under the computer
        else if (library.busy()) card_note = CardNote::Writing; // a take or a render still writes to it
        else if (!library.release_instruments()) card_note = CardNote::Failed;
        else if (!modules_let_go()) card_note = CardNote::InUse; // the manager or the plug-in store not off the card within 10 s
        else if (!card.lend()) card_note = card.status().message == "no card" ? CardNote::NoCard
                                         : card.status().message == card_network_in_use ? CardNote::Network : CardNote::Failed;
        break;
    case CardRequest::Return: card.take_back(false); break;
    case CardRequest::Force: card.take_back(true); break;
    default: break;
    }
    const auto& now = card.status();
    const bool over = now.state == CardShareState::Home && (asked == CardRequest::Lend || now.returns != card_returns); // refused, or back
    if (now.state == CardShareState::Home && library.instruments_away()) library.restore_instruments(); // back, or never lent
    if (now.returns != card_returns) { // back: its projects and samples read again
        card_returns = now.returns;
        card_warmed.clear(); // and its folders read ahead again: the cache went with the mount
        card_looked_at = 0;
        library.rescan();
        const uint64_t sgen = store.settings_generation();
        store.rescan();
        shell.notify_card_returned(sgen);
    }
    CardNote note = card_note;
    if (note == CardNote::None && !now.message.empty()) {
        const auto& m = now.message;
        note = m == "no card" ? CardNote::NoCard : m == mirror_in_use ? CardNote::Camera : m == card_network_in_use ? CardNote::Network
             : m == "the card is in use" || m == "the card is still mounted" ? CardNote::InUse
             : m == "the card came back with nothing to mount" ? CardNote::Empty : now.locked ? CardNote::Locked : CardNote::Failed;
    }
    if (now.state != CardShareState::Home) card_note = CardNote::None; // a note of Melodee's own lasts until the next try
    link.state.store(uint8_t(now.state));
    link.connected.store(now.connected);
    link.ejected.store(now.ejected);
    link.locked.store(now.locked);
    link.note.store(uint8_t(note));
    link.returns.store(now.returns);
    if (over) link.answers.fetch_add(1); // after the rest: the shell makes its takes and prints again
}

std::string MelodeeApp::status() const {
    return "melodee_playing=" + std::to_string(host.playing()) + " melodee_dropped=" + std::to_string(host.dropped())
         + " melodee_stream_underruns=" + std::to_string(const_cast<melodee::EngineHost&>(host).streams().underruns())
         + " melodee_render_threads=" + std::to_string(host.render_threads())
         + " melodee_render_load=" + std::to_string(int(std::lround(host.render_load() * 1000))) // tenths of a percent, the recent peak
         + " melodee_render_parallel=" + std::to_string(host.render_parallel_blocks())
         + " melodee_dropout_track=" + std::to_string(dropout_track.load(std::memory_order_relaxed)) // the busiest at the last dropout
         + " melodee_dropout_load=" + std::to_string(dropout_load.load(std::memory_order_relaxed))   // its share then, tenths of a percent
         + " melodee_guard=" + std::to_string(host.guard_steals()) + "/" + std::to_string(host.guard_blocks()) // voices stolen / blocks eased
         + " melodee_update=" + std::to_string(int(const_cast<melodee::Shell&>(shell).updates().phase())) // UpdatePhase
         + " melodee_update_offer=" + std::to_string(int(update_offered.load()))
         // The Move layer (melodee/move/): the last job it did, and the table's jobs it does not do yet.
         + " melodee_move_job=" + move_layer.last_job() + " melodee_move_missing=" + std::to_string(move_layer.jobs_missing())
         + " melodee_move_missing_last=" + move_layer.last_missing() + " melodee_move_bank=" + std::to_string(move_layer.bank()) + " melodee_exit=" + (shell.exit_shown() ? "1" : "0") + " melodee_voice=" + std::string(melodee::device_voice().state ? melodee::device_voice().state() : "none") + "/" + std::to_string(melodee::device_voice().said ? melodee::device_voice().said() : 0u) + " melodee_move_now=" + std::to_string(move_now_seen.load()) + " melodee_move_direct=" + std::to_string(host.notes_handed()) + "/" + std::to_string(host.handed_matched())
         + " " + controllers.status() + " " + shell.summary();
}

// Updates from the card (shell/update.h), using the base's drivers/sd_update.h and install/sd-update.sh.
// Checks the card's top folder for a newer release when the card is mounted or returned, handles LATER and
// INSTALL from the shell, and reads the install's status file until the install stops this app or fails. At
// start, reads the status of an earlier install and shows "Updated to <version>" if it installed this one.
void MelodeeApp::card_update(Hardware& hardware) {
    using melodee::UpdateError;
    using melodee::UpdatePhase;
    auto& link = shell.updates();
    const uint32_t now = now_ms();
    if (web.take_rescan()) { // a zip sent from the web page: check now, skipped ones too, and forget an old failure
        update_rescan = true;
        update_skip.clear();
        update_declined.clear();
        if (!update_installing) link.progress(UpdatePhase::None, UpdateError::None);
    }
    // Show the notice after the boot animation (ui/boot.h), with a second for the first frame to appear.
    constexpr uint32_t boot_ms = melodee::ui::BootAnimation::out_at + melodee::ui::BootAnimation::out_ms + 1000;
    if (!update_note.empty() && now >= boot_ms) {
        link.note(update_note);
        update_note.clear();
    }
    std::string zip;
    switch (link.take_request(zip)) {
    case 1: // LATER
        if (!zip.empty()) update_skip.push_back(zip);
        update_declined = zip;
        break;
    case 2: { // INSTALL, after the project was saved
        std::string error = "the offer went away";
        std::remove(sd_update::status_path); // remove an earlier install's status
        sd_update::Offer offer {zip, update_version, 0};
        if (!zip.empty() && zip == update_zip && update_ready() && sd_update::start(update_setup, offer, update_card, error)) {
            update_installing = true;
            update_started = now ? now : 1;
            update_polled = 0;
            link.progress(UpdatePhase::Checking, UpdateError::None);
        } else {
            std::fprintf(stderr, "melodee: update not started: %s\n", error.c_str());
            link.progress(UpdatePhase::Failed, UpdateError::Busy);
        }
        break;
    }
    default: break;
    }
    if ((update_installing || !update_settled) && now - update_polled >= 250) {
        update_polled = now;
        auto status = sd_update::read_status();
        if (update_installing) {
            if (status.state == "checking") link.progress(UpdatePhase::Checking, UpdateError::None);
            else if (status.state == "writing") link.progress(UpdatePhase::Writing, UpdateError::None);
            else if (status.state == "starting") link.progress(UpdatePhase::Starting, UpdateError::None);
            else if (status.state == "failed" || (status.state.empty() && now - update_started > 15000)) {
                link.progress(UpdatePhase::Failed, status.state.empty() ? UpdateError::Other : melodee::update_error(status.error));
                update_installing = false;
                update_skip.push_back(update_zip); // do not offer it again until the card is returned
                update_zip.clear();
                update_version.clear();
                update_offered.store(false);
                link.offer({}, {});
                std::remove(sd_update::status_path);
            }
        } else if (!status.running()) { // no status, done or failed; if still running, it is starting this app
            update_settled = true;
            if (status.state == "done" && sd_update::compare_versions(status.version, melodee::melodee_version()) == 0)
                update_note = "Updated to " + status.version;
            else if (status.state == "failed" && !status.version.empty())
                update_note = "Update failed"; // N9-A: three words at most; the version is in the update log
            if (!status.state.empty()) std::remove(sd_update::status_path);
        }
    }
    // Every 2 seconds, while the card is mounted here: check again if the card changed or was returned.
    if (update_installing || !update_settled || hardware.card.status().state != CardShareState::Home) return;
    if (update_looked_at && now - update_looked_at < 2000 && !update_rescan) return;
    update_looked_at = now ? now : 1;
    std::string card = update_override;
    if (card.empty())
        for (const auto& space : hardware.platform.storage())
            if (melodee::card_mount(space.path)) { card = space.path; break; }
    const uint64_t returns = hardware.card.status().returns;
    if (card == update_card && returns == update_returns && !update_rescan) return;
    if (returns != update_returns) update_skip.clear(); // card returned from a computer: offer skipped zips again
    update_card = card;
    update_returns = returns;
    update_rescan = false;
    sd_update::Offer offer;
    if (!card.empty() && update_ready()) offer = sd_update::find(update_setup, card, melodee::melodee_version(), update_skip);
    ++update_scans;
    update_zip = offer.zip;
    update_version = offer.version;
    update_offered.store(!offer.empty());
    link.offer(offer.zip, offer.version);
}

bool MelodeeApp::update_ready() {
    if (!update_setup_tried) {
        update_setup_tried = true;
        std::error_code error;
        auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
        if (!error) update_setup.script = (exe.parent_path() / "sd-update.sh").string();
        const auto& profile = melodee::app_profile();
        update_setup.package = profile.update_package;
        update_setup.app = profile.update_app;
        update_setup.key = "/run/" + update_setup.package + "-release-key.pem";
        std::ofstream out(update_setup.key, std::ios::trunc);
        out << (profile.release_key ? profile.release_key : melodee::release_key_pem);
        out.close();
        if (!out) update_setup.key.clear();
    }
    std::error_code error;
    return !update_setup.key.empty() && std::filesystem::is_regular_file(update_setup.script, error);
}

// The computer's internet (Device::shared_internet: the MPC's usb0, net/usb_lease.h), made and started at the first
// pass that asks, on the service thread after keep_rest_off() (its thread starts where this one is kept). The page is
// told who may ask first, and before it opens (web_service()): the computer joined by the cable alone, whatever address
// others on the computer's shared network may reach it at (the lease's, or one an earlier run left, until the lease's
// first look takes it away). While the port is a USB host everyone is asked for the PIN instead, on the page and on
// Screen Mirror (web_app.h asker_for()). The lease outlives the page.
melodee::net::UsbLease* MelodeeApp::usb_lease() {
    if (!lease)
        if (const char* shared = schwung::device().shared_internet) {
            lease = std::make_unique<melodee::net::UsbLease>(shared);
            melodee::net::UsbLease* asked = lease.get();
            const auto who = [this, asked](uint32_t from) {
                const bool network = shell.context().usb_port().host() || machine.network_online.load(std::memory_order_relaxed);
                return melodee::web::asker_for(from, network, [asked](uint32_t peer) {
                    const melodee::net::Peer answer = asked->may_ask(peer);
                    return answer == melodee::net::Peer::Yes        ? melodee::web::Asker::Yes
                           : answer == melodee::net::Peer::Checking ? melodee::web::Asker::Checking
                                                                    : melodee::web::Asker::No;
                });
            };
            web.only_from(who);
            web.use_access(&page_access);
            set_mirror_access([this, who](uint32_t peer, const std::string& cookies) {
                const melodee::web::Asker asker = who(peer);
                return asker == melodee::web::Asker::Yes || (asker == melodee::web::Asker::Pin && page_access.known(cookies));
            });
            lease->start();
        }
    return lease.get();
}

// The web page (web/web_app.h): started with the first pass (every ten seconds again while the port will not open),
// then told each pass what it shows. The card's folder is looked up once a second, and only while the card is home.
void MelodeeApp::web_service(Hardware& hardware) {
    const uint32_t now = now_ms();
    if (!web_running && (!web_tried_at || now - web_tried_at >= 10000)) {
        usb_lease(); // who may ask, before the page opens
        if (!web_tried_at) stop_stock_web_server();
        web_tried_at = now ? now : 1;
        std::string error;
        web_running = web.start(error);
        if (!web_running) std::fprintf(stderr, "melodee: web page not started on port %u or %u: %s\n", unsigned(melodee::web::port),
                                       unsigned(melodee::web::spare_port), error.c_str());
    }
    if (!web_running) return;
    if (!web_card_at || now - web_card_at >= 1000) {
        web_card_at = now ? now : 1;
        web_card.clear();
        if (hardware.card.status().state == CardShareState::Home)
            for (const auto& space : hardware.platform.storage())
                if (melodee::card_mount(space.path)) { web_card = space.path; break; }
    }
    auto& link = shell.updates();
    melodee::web::Facts facts;
    facts.version = melodee::melodee_version();
    facts.card = web_card;
    if (!update_zip.empty() && update_zip != update_declined) {
        facts.offer_zip = update_zip;
        facts.offer_version = update_version;
    }
    facts.phase = uint8_t(link.phase());
    facts.error = uint8_t(link.error());
    facts.scans = update_scans;
    facts.card_free = machine.card_free.load(std::memory_order_relaxed);
    facts.card_total = machine.card_total.load(std::memory_order_relaxed);
    facts.file_sharing = FileShareState(session().file_share.load()) == FileShareState::Serving
                         && !shell.context().usb_port().host(); // on the computer's cable alone, never on an adapter's network
    facts.card_lent = hardware.card.status().state != CardShareState::Home;
    auto mirror_state = MirrorState(session().mirror.state.load());
    if (session().mirror.network.load() && (mirror_state == MirrorState::Waiting || mirror_state == MirrorState::Streaming))
        facts.mirror_port = session().mirror.port.load();
    web.publish(facts);
    std::string note;
    if (web.take_note(note)) link.note(note);
    if (web.take_files_changed()) { // the page added or deleted something: the browser, projects and plug-ins look again
        library.rescan();
        const uint64_t sgen = store.settings_generation();
        store.rescan();
        shell.notify_card_returned(sgen);
        plugins.card_changed();
    }
}
