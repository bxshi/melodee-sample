// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/canvas_page.h"
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A Schwung module's pages, shown by Schwung's own screen code (Kerem,
// 2026-11-21): from the push into a module until Back out, every screen is
// what Schwung's shadow UI draws, its code run from the device's Schwung
// (shadow/shadow_ui_param_pages.mjs, shadow_ui_presets.mjs, shared/...), the
// pages after the module's own (My Presets, Module) and the screens their
// rows open included. Melodee gives that code what Schwung's shadow UI gives
// it: its screen (schwung_display.h), the glue shadow_ui.js provides
// (host.js, carried in the binary and run as a CanvasPage), and the Move's
// controls as Schwung's shim forwards them; and what
// is Melodee's there: the modules a swap may pick and their loading, a
// module's removing, its Auto Sample, the user preset record kept with the
// project. screens/module_pages.cpp shows the screen and nothing else.
//
// Called as a CanvasPage is: under the app's lock, from the screen or MIDI
// thread, never the audio thread.
namespace schwung {

class SchwungPages {
public:
    // Where Schwung's shared code is: the device's code_root() shared/
    // (device.h). Empty when it is not there.
    static std::string shared_folder();

    struct Hooks {
        int slot = 0;                    // Melodee's track, Schwung's slot: its pages say "S2 > ..."
        std::string component = "synth"; // Schwung's component: "synth", "fx1" ...
        std::string module_id, module_name, module_abbrev, module_dir;
        std::function<bool()> shift;     // Shift held or locked
        std::function<bool()> reader;    // the screen reader on (Schwung's list layout then)
        std::function<void(const std::string&)> say; // Schwung's screen reader's words
        // The modules a Swap may pick, of the position's kind (JSON: [{id,
        // name, abbrev, component_type, subcategory}]).
        std::function<std::string()> modules;
        // What the trailing pages ask of Melodee: "swap <id>" (the module
        // loaded in its place), "remove", "auto_sample".
        std::function<void(const std::string&)> action;
        std::function<void()> changed;   // the user preset record changed: the project to save
        // Schwung's keyboard took the pads (its pad typing) or gave them
        // back: while they are its keys none reaches the module (Melodee's
        // audio thread plays none).
        std::function<void(bool)> pad_block;
        bool presets = false;            // My Presets offered (the module's state can be read: a synth's)
        bool instrument = false;         // Melodee's Auto Sample on its Module page
        std::string page_states;         // the drawn pages' kept state (JSON), from the project
        std::string preset_record;       // the user preset it is on (Schwung's {name, hash}), from the project
    };
    // `host` reaches the module (CanvasPage's). Null with `error` set when
    // it cannot start.
    static std::unique_ptr<SchwungPages> load(CanvasPage::Host host, Hooks hooks, std::string& error);

    // Entered from the Device View (or back from a sheet that changed the
    // module): Schwung's pages start over on the next frame, as Schwung's
    // host makes a new controller on every entry, landing on `page` by name
    // when given (its door open when `open`).
    void enter(const std::string& page = {}, bool open = false);
    // A frame: Schwung's ticks since the last, then its screen, all of it.
    void frame(juce::Graphics& g);
    // A Move control, raw, in Schwung's numbers, as the shim forwards it.
    void midi(uint8_t status, uint8_t number, uint8_t value);

    // Back at the top of the pages: out to the Device View. Cleared by enter().
    bool left() const { return exited; }
    // What is shown, for the status line and the tests.
    struct Status {
        std::string view, page, kind; // Schwung's view ("parampages" ...), the page's name and kind
        bool canvas = false, picker = false;
        bool typing = false;          // Schwung's keyboard up (over the view)
        bool warning = false;         // its warning card up
        std::string text;             // what the keyboard holds
        // A list screen's (option list, file browser, file list, module
        // picker, module lists, help topics)
        std::string title;
        int index = -1;               // and the row it is on
        std::vector<std::pair<std::string, std::string>> footer; // ("JOG", "PAGE"), ("CLK", "MENU") ...
        std::vector<std::pair<std::string, std::string>> drawn;  // the last footer drawn, in the device's words ("TURN", ...)
        std::string card;             // the footer a card printed over it (a confirm's "PUSH=Yes  B1=No"), the same
        // A menu page's rows: label, value; a list screen's: label, "*" on
        // the one set (the browser: the row's kind).
        std::vector<std::pair<std::string, std::string>> rows;
        std::string said;             // Schwung's screen reader's last words
        // Below the pages' top (Back goes up a level there, never out): the
        // section picker, an entered menu or list, a screen a row opened
        // (an option list, a file browser, a drawn page entered, presets,
        // module lists), the keyboard, a warning; or a name asked of the
        // device's naming screen (`asking`), not yet answered.
        bool deep = false, asking = false;
        std::string at;               // the view and page shown, as one name: another, another page
        // The knobs of what is shown, where the device takes them a set at a
        // time (Device::knob_sets): up to eight, holes empty. A value of the
        // module's (`key` one of its parameters), or a knob of the page's own
        // turned by detents (a list, a file list, a drawn page's).
        struct Knob {
            bool on = false;
            std::string key, name, value;
        };
        std::vector<Knob> knobs;
    };
    const Status& status() const { return shown; }
    // The knob rings Schwung's pages lit: its colour each, -1 where it left
    // the ring to Melodee.
    const std::array<int, 8>& knob_rings() const { return rings; }
    // While Schwung's keyboard has the pads: the pads go to it alone (their
    // notes and pressure, raw), lit in its colours, -1 where it lit none;
    // pad n is note 68 + n, as Schwung numbers them.
    bool pad_blocked() const { return blocked; }
    const std::array<int, 32>& pad_colours() const { return pads; }
    // The screen gone with the pads still the keyboard's: given back.
    void release_pads();
    // The answer to the name the pages asked of the device's naming screen
    // (CanvasPage::Host::text_entry, where Device::own_naming): the text,
    // or cancelled.
    void text_entered(const std::string& text, bool cancelled) { page->text_entered(text, cancelled); }
    void revalue() { page->revalue(); } // values set on the module from outside its pages: shown as it now has them
    // The drawn pages' state, to keep with the project (JSON; empty: none).
    const std::string& page_states() const { return states; }
    // The user preset the module is on, to keep with the project (Schwung's
    // {name, hash} as JSON; empty: none).
    const std::string& preset_record() const { return record; }
    const SchwungDisplay& screen() const { return page->screen(); }
    // Which pages these are: each load a new number (a screen tells a
    // swapped-in module's pages from the ones it entered).
    uint64_t serial() const { return number; }

private:
    SchwungPages() = default;
    void take_status(const std::string& json);
    std::unique_ptr<CanvasPage> page;
    Hooks hooks;
    std::string entry; // host.js reads it once as "melodee:entry"
    std::string states, record;
    uint64_t number = 0;
    Status shown;
    std::array<int, 8> rings {-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<int, 32> pads {};
    bool blocked = false;
    bool exited = false;
};

} // namespace schwung
