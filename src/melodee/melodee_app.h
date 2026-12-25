// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/console/console.h"
#include "melodee/console/frame.h"
#include "melodee/controllers/controller_bridge.h"
#include "melodee/move/move_layer.h"
#include "melodee/shell/screen_reader.h"
#include "melodee/move_screens/screen.h"
#include "melodee/engine/engine_host.h"
#include "melodee/shell/input_route.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/card_warm.h"
#include "melodee/shell/sample_library.h"
#include "melodee/store/store.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/net/iphone_tether.h"
#include "melodee/net/page_access.h"
#include "melodee/net/usb_lease.h"
#include "melodee/schwung/manager.h"
#include "melodee/shell/print_engine.h"
#include "melodee/shell/looper_jobs.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/snapshot.h"
#include "melodee/ui/boot.h"
#include "melodee/ui/screensaver.h"
#include "melodee/web/web_app.h"
#include "drivers/platform.h"
#include "drivers/sd_update.h"
#include "drivers/usb_audio.h"
#include "runtime/app.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

// Melodee on sample-base (docs/MELODEE.md). This class only hands each
// runtime hook to its owner: the engine host renders, the shell takes the
// controls and lights, the pages draw a snapshot.
class MelodeeApp : public App {
public:
    MelodeeApp();
    ~MelodeeApp();
    void render(const AudioBlock& input, AudioBlock& output) override; // audio thread
    AudioFormat audio_format() const override { return {shell.audio_rate(), shell.audio_periods()}; } // any thread: Settings'
    void audio_opened(const AudioFormat& format) override;              // audio thread
    ScreenMirrorMode screen_mirror() const override { return shell.screen_mirror(); } // any thread: Settings' Screen Mirror
    FileSharing file_sharing() const override { return {shell.file_sharing(), "MELODEE"}; } // any thread: Settings' File sharing
    const UsbStems* stems() const override { return &stem_block; }    // audio thread
    const AudioBlock* usb_mix() const override { return usb_full ? &usb_block : nullptr; } // audio thread: Settings' USB volume
    void surface(const SurfaceEvent& event) override;                   // MIDI thread
    void gamepad(const GamepadEvent& event) override;                   // MIDI thread: the console layer (melodee/console/)
    void move_input(const MoveInput& event) override;                  // MIDI thread: the Move layer (melodee/move/)
    void move_now(const MoveInput& event) override;                    // audio thread: a Move pad straight to the sound
    void lights(SurfaceLights& lights, Clock::time_point now) override; // MIDI thread
    void move_lights(MoveLights& lights, Clock::time_point now) override; // MIDI thread: the Move's own (melodee/move/move_lights.h)
    void midi(const MidiPortInfo& port, const MidiPacket& packet) override; // MIDI thread: external MIDI in (parity phase 9)
    void midi_lost() override;                                             // MIDI thread
    void midi_output(MidiOutput& out, Clock::time_point now) override;   // MIDI thread: MIDI out and the sync jack, timed
    void draw(juce::Graphics& g) override;                              // screen thread
    void service(Hardware& hardware) override;                          // service thread
    void jack(const JackEvent& event, Hardware& hardware) override;     // service thread
    std::string command(const std::string& action, const std::string& argument, Hardware&) override;
    std::string command_names() const override { return "melodee-press, melodee-midi, melodee-update, melodee-print, melodee-freeze, melodee-unfreeze, melodee-autosample, melodee-usb-input, melodee-usb-host, melodee-console"; }
    std::string status() const override;
    bool claims_wheel_push() const override { return true; }
    bool finished() const override {
        if (!shell.leaving() && !power_off_failed.load()) return false;
        // Wait for service() to run controllers.shutdown() (with a 150 ms safety fallback).
        if (!controllers_stopped.load(std::memory_order_acquire)) {
            uint32_t expected = 0;
            const uint32_t now = now_ms() ? now_ms() : 1;
            exit_requested_at.compare_exchange_strong(expected, now, std::memory_order_acq_rel);
            const uint32_t requested = exit_requested_at.load(std::memory_order_acquire);
            return now_ms() - requested >= 150;
        }
        // Let the MIDI thread drain queued onDisconnect cleanup packets (up to 50 ms).
        if (controllers.has_pending_outbound() &&
            now_ms() - controllers_stopped_at.load(std::memory_order_acquire) < 50) return false;
        return true;
    }

private:
    uint32_t now_ms() const;
    void card_access(Hardware& hardware); // service thread: SD card access (parity phase 10b)
    Clock::time_point started = Clock::now();
    melodee::EngineHost host;
    UsbStems stem_block {}; // audio thread: each track's mono stem for USB-C
    AudioBlock usb_block {}; // audio thread: the main mix for USB-C at full main volume
    bool usb_full = false;   // audio thread: usb_block written this block
    melodee::Shell shell;
    melodee::console::Console console {shell}; // a game controller's NAV and LIVE (melodee/console/), on the shell
    melodee::move::MoveLayer move_layer {shell}; // Ableton Move's controls (melodee/move/), on the shell
    melodee::controllers::ControllerBridge controllers;
    std::atomic<bool> controllers_stopped {false};
    std::atomic<uint32_t> controllers_stopped_at {0};
    mutable std::atomic<uint32_t> exit_requested_at {0}; // external USB MIDI controller plugins (Melodee/Controllers/)
    std::atomic<bool> console_home {false};    // the screen found a panel with room: the MIDI thread opens the home once
    bool console_homed = false;                // screen thread: asked already
    melodee::SampleLibrary library; // service thread: files on the card
    melodee::ProjectStore store;    // service thread: projects on the card
    melodee::InputRoute input_route; // service thread: Input Config's source on the hardware, USB-C in, the speaker
    // While the USB-C port is a USB host, what the computer would record goes to the audio device on it instead
    // (base's UsbAudioOutput on "host"): started and stopped on the service thread, fed by the audio thread.
    UsbAudioOutput host_out;
    std::atomic<bool> host_out_live {false};
    std::atomic<float> host_out_peak {0.0f}; // audio thread: the loudest sample sent to the device since the screen looked
    std::array<int32_t, audio_frames * audio_channels> host_out_block {}; // audio thread: the block at OUT LEVEL
    // Service thread: the USB audio devices on the port (looked at every second while it is a host), the one opened
    // ("host:<card id>"; "" none) for USB in (InputRoute) and for host_out (only when it plays).
    std::vector<UsbHostCard> host_cards;
    uint32_t host_cards_at = 0;
    bool host_was = false;
    std::string host_target, host_out_target;
    void follow_usb_host(uint32_t now); // service thread
    unsigned usb_cards_seen = 0; // MIDI thread: the machine.usb_cards_serial last handed to the shell
    melodee::PluginRack plugins;     // its own thread: the plug-ins the project uses (freed before the engine host)
    melodee::PrintEngine printer;    // its own thread: prints (freeze plan F2a), stopped before the rack and library go
    // System (round 2): how the machine is doing, read on the service thread (each core every half second, the
    // card every five) and copied into the snapshot by the screen thread.
    struct MachineReadings {
        std::array<std::atomic<uint8_t>, 8> core_load {};
        std::atomic<uint8_t> cores {0}, plugins {0};
        std::atomic<float> plugins_load {0};
        std::atomic<bool> card {false};
        std::atomic<uint64_t> card_free {0}, card_total {0};
        std::atomic<unsigned> usb_devices {0};
        std::atomic<bool> network_online {false};    // a USB Ethernet adapter or an iPhone is online (net/adapter.h): the page asks for the PIN
        std::string network, network_pin;            // its words and the PIN (under usb_lock)
        std::mutex usb_lock; std::string usb_device; // the first device's name; the lock is never the audio thread's
        std::vector<std::string> usb_cards;          // the USB audio devices' names (under usb_lock)
        std::atomic<unsigned> usb_cards_serial {0};  // counts changes to usb_cards
        std::atomic<unsigned> usb_card_rate {0};
        std::atomic<bool> usb_card_in {false}, usb_card_out {false};
    } machine;
    std::vector<CpuTimes> cpu_before; // service thread: the last reading of each core
    uint32_t machine_at = 0, card_at = 0, usb_at = 0, network_at = 0; // service thread: when they were read
    void read_machine(Hardware& hardware); // service thread
    melodee::net::PhoneState follow_iphone(Hardware& hardware, bool host); // service thread
    // Roadmap P2: whether the render threads keep to cores 1-3 and the rest to core 0 unless $MELODEE_RENDER_THREADS
    // says otherwise (measured on the MPC, docs/ROADMAP.md); and the service thread's sweep that keeps the rest there.
    static constexpr bool render_pinned_default = false;
    void keep_rest_off();
    uint32_t pinned_at = 0; // service thread: the last sweep
    // Roadmap P2: at each dropout the busiest track then (0 none, else 1-16) and its share of a block, for status.
    unsigned xruns_seen = 0; // service thread
    std::atomic<unsigned> dropout_track {0}, dropout_load {0}; // tenths of a percent
    void note_dropout();     // service thread
    // Screen thread: the 320 x 240 screen, as the MPC shows it: what it shows (its snapshot taken), then painted.
    enum class Shows : uint8_t { Boot, Saver, Page };
    void draw_screen(juce::Graphics& g);
    Shows prepare_screen(uint32_t now);
    void speak(uint32_t now); // screen thread: a device's screen reader (shell/voice.h)
    void paint_screen(juce::Graphics& g, Shows shows, uint32_t now);
    melodee::console::Frame console_frame; // screen thread: the console's frame on a larger panel
    melodee::move_screens::Screen move_frame; // screen thread: Ableton Move's 128 x 64 (melodee/move_screens/)
    uint64_t console_presented = 0;        // screen thread: the frames presented when it last drew
    std::unique_ptr<melodee::Snapshot> frame; // screen thread
    melodee::ui::BootAnimation boot;          // screen thread: the logo, then the app
    std::atomic<bool> boot_skip {false};      // a button or pad pressed: the boot animation fades out now
    melodee::ui::Screensaver saver;           // screen thread: Settings' Screensaver (shell/screensaver.h)
    std::string saver_cover;                  // screen thread: the screensaver's Cover art this frame (prepare_screen())
    std::atomic<bool> saver_shows {false};    // the saver covers the screen: the service thread dims the backlight
    std::atomic<uint32_t> touched {0};        // now_ms() of the last control, remote press or MIDI note: the saver waits
    uint64_t power_presses = 0;               // service thread
    // `melodee-press [shift+]BUTTON|wheel+N|wheel-N|padN`: the service thread
    // queues, the MIDI thread acts it out as if by hand.
    struct Remote { uint8_t kind = 0, index = 0; int8_t delta = 0; }; // kind 0 button (index | 0x80 Shift), 1 wheel, 2 pad (delta: held button + 1), 3 pot (index | 0x80 Shift, delta: 0..127), 4 hold (delta 1) or release a button, 5 the same for a pad
    MidiQueue<16, Remote> presses;
    // `melodee-midi [usb] HEX...`: one message as if it came in on the External (or USB) port, for checks without a cable.
    struct RemoteMidi { bool usb = false; MidiPacket packet; };
    MidiQueue<16, RemoteMidi> remote_midi;
    MidiQueue<16, melodee::LooperAsk> remote_looper; // `melodee-looper`, parsed on arrival, done on the MIDI thread
    // `melodee-print TRACK [CLIPS|all] [pre|post] [loop|ring|cut]`, `status`, `cancel`; `melodee-freeze` with the
    // same words (freeze plan F2b; alone or `status`: what is frozen now) and `melodee-unfreeze TRACK`: parsed on
    // arrival, asked on the MIDI thread.
    MidiQueue<4, melodee::Context::PrintAsk> remote_print;
    MidiQueue<2, std::array<char, 40>> remote_stems; // `melodee-stems NAME`: STEMS from Song's export, as B2 there
    std::atomic<bool> panic_asked {false}; // `melodee-midi panic`
    std::atomic<uint8_t> usb_host_done {0}; // UsbHost::Answer of the last USB HOST switch, for the MIDI thread
    bool power_known = false;
    melodee::ScreenReader reader;                 // screen thread: what a device's voice says (speak())
    std::atomic<uint32_t> move_now_seen {0};      // the Move's controls the audio thread handed over (move_now())
    bool power_sheet_seen = false;           // service thread: the Exit sheet was open at the last pass
    bool power_off_asked = false;             // service thread: systemd asked to turn the MPC off
    std::atomic<bool> power_off_failed {false}; // it could not be asked (or this is not the MPC): leave for the stock app
    melodee::CardNote card_note = melodee::CardNote::None; // service thread: why the last lend did not start
    uint64_t card_returns = 0;
    // The card's folders read ahead of the kernel's driver (shell/card_warm.h): once when the card is found and again
    // when it comes back from being lent. Projects, samples and so the plug-ins wait for it, a few seconds at most.
    melodee::CardWarm card_warm;
    std::string card_warmed;  // service thread: the card it was last begun for ("" none)
    uint32_t card_warm_at = 0, card_looked_at = 0; // when it was begun, and when the mounts were last read (ms)
    static constexpr uint32_t card_warm_patience_ms = 5000;
    unsigned card_loads_seen = 0; // service thread: the project loads asked for when it was last begun
    bool warm_card(Hardware& hardware); // service thread: begins it when due; true while the card's readers should wait
    // Updates from the card (shell/update.h, base drivers/sd_update.h): service thread only.
    void card_update(Hardware& hardware);
    bool update_ready();                       // sd-update.sh is next to the binary and the key file is written
    sd_update::Setup update_setup;
    bool update_setup_tried = false;
    bool update_installing = false;            // an install started by this app is running
    bool update_settled = false;               // the status of an earlier install has been read
    bool update_rescan = false;                // `melodee-update`: check again now
    std::string update_card, update_zip, update_version; // folder checked, zip offered, its version
    std::string update_override;               // `melodee-update DIR`: folder to check instead of the card
    uint64_t update_returns = ~0ull;           // CardShareStatus::returns at the last check
    std::vector<std::string> update_skip;      // zips skipped (LATER or failed) until the card is returned
    uint32_t update_looked_at = 0, update_polled = 0, update_started = 0; // ms
    std::atomic<bool> update_offered {false};  // for status
    std::string update_note;                   // notice held until the boot animation has ended
    uint64_t update_scans = 0;                 // card checks done, for the web page
    std::string update_declined;               // the zip LATER was pressed on, no longer shown as asked on the web page
    unsigned screen_applied = 0; // the brightness % last set; 0: never touched (the runtime restores it on leaving)
    bool screen_dimmed = false;  // service thread: the backlight down for the screensaver
    long screen_lit = -1;        // the backlight step when it went down, for Settings that leave it as the MPC had it
    // Schwung's modules fetched and installed on the card (schwung/manager.h), on the manager's own thread, where the
    // device keeps them there (the MPC). Service thread: started once, given the card each pass.
    void modules_service(Hardware& hardware);
    bool modules_let_go(); // before the card is lent: true once nothing of the manager's or the plug-in store's is on it
    bool modules_tried = false;
    // The web page's PIN and sessions, for a device on a USB Ethernet adapter's network: before the page and the lease.
    melodee::net::PageAccess page_access;
    // The computer's internet (Device::shared_internet), asked by the manager and the page: before both, so it outlives
    // their threads. usb_lease(): made and started once, the page told who may ask first; null where there is none.
    melodee::net::UsbLease* usb_lease();
    std::unique_ptr<melodee::net::UsbLease> lease;
    // The iPhone's internet while the port is a USB host (net/iphone_tether.h); made with the first switch to it.
    std::unique_ptr<melodee::net::IphoneTether> iphone;
    melodee::net::PhoneState iphone_seen = melodee::net::PhoneState::None; // service thread: as last shown
    schwung::Manager modules; // before web: the page may use it until its own thread has stopped
    // Ellic Studio's plug-ins fetched and installed on the card (store/store.h), started, given the card and let go of
    // beside `modules`, and on the same lease.
    store::Store plugin_store;
    // The web page (web/web_app.h), on its own thread; the service thread tells it about the card and updates.
    void web_service(Hardware& hardware);
    std::string web_card;                      // service thread: the card's top folder while home
    uint32_t web_card_at = 0, web_tried_at = 0; // ms: the card last looked up, the port last tried
    bool web_running = false;
    melodee::web::WebApp web;                  // last: its thread stops first
};
