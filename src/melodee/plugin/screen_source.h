// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A hosted plug-in that may draw its own screen (sdk/sample-plugin-sdk/include/sample_screen.h), as the rack's screen thread
// calls it (plugin/plugin_rack.h): CLAP plug-ins (plugin/clap_instance.h) and VST2 ones (plugin/vst2_instance.h) each
// hand their screen over in their own format's way. screenDraw(), screenInput() and screenControls() run only while
// no other non-audio call into the plug-in does: false, and nothing done, while one does (try again a tick later).
#pragma once
#include "melodee/plugin/plugin_screen.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <string>

struct sample_screen_frame;
struct sample_screen_input;

namespace melodee {

// Issue 99: the 16 pad colours a plug-in set with pads() (sample_screen_host_2_t, SAMPLE_SCREEN_VST2_PADS), from any
// thread; read by the MIDI thread for the pad lights. A read may mix two sets for a tick: the next one is whole.
struct ScreenPads {
    std::array<std::atomic<uint32_t>, 16> colours {};
    std::atomic<bool> on { false };
    void set(const uint32_t* c) {
        if (!c) { on.store(false, std::memory_order_release); return; }
        for (unsigned i = 0; i < 16; ++i) colours[i].store(c[i] & 0xffffffu, std::memory_order_relaxed);
        on.store(true, std::memory_order_release);
    }
    bool get(std::array<uint32_t, 16>& out) const {
        if (!on.load(std::memory_order_acquire)) return false;
        for (unsigned i = 0; i < 16; ++i) out[i] = colours[i].load(std::memory_order_relaxed);
        return true;
    }
};

class ScreenSource {
public:
    virtual ~ScreenSource() = default;
    virtual bool hasScreen() const = 0;
    virtual bool screenDraw(const sample_screen_frame& frame, bool& changed) = 0;
    virtual bool screenInput(const sample_screen_input& input, bool& used) = 0;
    // The parameters K1-K3 turn, as getParameters() numbers them, -1 none.
    virtual bool screenControls(std::array<int, 3>& indices) = 0;
    // It asked for a draw since the last call (any thread).
    virtual bool takeRedraw() = 0;
    // The printed buttons its page takes now, as it last told (SAMPLE_SCREEN_KEY_ bits; any thread). 0: none, as
    // for a plug-in that never tells (melodee.screen-host/1, the 32-bit bridge).
    virtual uint32_t screenKeys() const { return 0; }
    // The picture it draws in `area` (SAMPLE_SCREEN_PAGE, _STRIP), at most picture_width x picture_rows_most. The
    // rack passes the view's size in (picture_width x ScreenView::rows, the app's) and keeps it by default; a device's
    // own kind may draw its device's size (a Schwung module: 128 x 64).
    virtual void screenSize(uint32_t area, uint32_t& width, uint32_t& height) const { (void)area; (void)width; (void)height; }
    // An input as the shell hands it (plugin/plugin_screen.h). By default the kinds sample_screen.h has, through
    // screenInput(); Back and Knob, which no plug-in of those formats takes, unused. A source of the app's own
    // (a device's kind) may take them all here.
    virtual bool screenEvent(const ScreenInput& input, bool& used);
    // Its page went out by itself since the last call (Back handed to it at its top, noticed on a later frame): the
    // shell leaves it, as for a Back unused. Asked after each input and each draw.
    virtual bool screenLeft() { return false; }
    // Its page's own lights now (ScreenLights; any thread): false, none at all (Melodee lights everything).
    virtual bool screenLights(ScreenLights&) const { return false; }
    // Its page's words for a screen reader, the latest (any thread): a number that changes with each, 0 none yet.
    virtual uint32_t screenSaid(std::string&) const { return 0; }
    // What its page asked of the host since the last call (ScreenAction), one at a time; false: nothing. Asked after
    // each input and each draw, on the rack's screen thread.
    virtual bool screenAction(ScreenAction&) { return false; }
    // Issue 99: the pads' colours it set last (pad 1 first, 0xRRGGBB, 0 dark); false while it leaves them to Melodee.
    virtual bool screenPads(std::array<uint32_t, 16>&) const { return false; }
    // Its page's knobs three at a time (ScreenKnobs), as it last told (any thread); false: its page has no more than
    // K1-K3, as screenControls() names them.
    virtual bool screenKnobs(ScreenKnobs&) const { return false; }
    // The answer to a name its page asked for (ScreenAction::Kind::Name): the text typed, or cancelled. The rack's
    // screen thread; false, nothing done, while another call holds it (handed again a tick later).
    virtual bool screenText(const std::string& text, bool cancelled) { (void)text; (void)cancelled; return true; }
    // Its next block should run although the rack let it sleep (plugin/idle_gate.h): it asked to be run (a screen
    // input its audio side takes; CLAP's request_process), or a value waits for it. Any thread.
    virtual bool wantsProcess() const = 0;
};

} // namespace melodee

#include <sample_screen.h>

inline bool melodee::ScreenSource::screenEvent(const ScreenInput& input, bool& used) {
    if (uint32_t(input.key) > SAMPLE_SCREEN_ERASE) { used = false; return true; }
    sample_screen_input_t raw {uint32_t(input.key), input.value, input.shift ? 1u : 0u};
    return screenInput(raw, used);
}
