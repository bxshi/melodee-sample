// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A plug-in's own screen (sdk/sample-plugin-sdk/include/sample_screen.h, docs/PLUGIN_SCREENS_PLAN.md) as the shell and the
// pages see it: the picture it drew last, what the page in view tells it, and the inputs handed to it. The rack's
// screen thread does the drawing (plugin/plugin_rack.h); the snapshot carries the newest picture to the pages, shared,
// never in UiState (plain values only). No JUCE here.
#pragma once
#include "melodee/model/limits.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace melodee {

// The picture's width, and the most rows it can have: an area's own rows come with the view (ScreenView::rows, the
// app's: shell/app_profile.h plugin_page_rows and plugin_strip_rows). A plug-in made for a smaller screen (a Schwung
// module's 128 x 64, one colour) draws at its own size (ScreenSource::screenSize()); each device shows it as it can
// (the MPC twice as large, the Move as it is).
constexpr unsigned picture_width = 320, picture_rows_most = 240;

struct ScreenPicture {
    uint8_t entry = no_plugin;     // whose (Project::plugins)
    uint8_t area = 0;              // 0 the page, 1 a strip (SAMPLE_SCREEN_PAGE, _STRIP)
    uint32_t serial = 0;           // a new number each new picture
    uint16_t width = picture_width, height = 0;
    std::vector<uint32_t> pixels;  // width x height, 0xffRRGGBB
};
using ScreenPicturePtr = std::shared_ptr<const ScreenPicture>;

// The page in view, as the shell tells the rack each tick: which entry's screen it shows (no_plugin none) and what the
// plug-in is told about it.
struct ScreenView {
    uint8_t entry = no_plugin;
    uint8_t area = 0;
    bool shift = false, playing = false;
    uint32_t colour = 0x808080;                 // the track's colour, 0xRRGGBB
    std::array<int16_t, 3> pots {-1, -1, -1};   // K1-K3: where each pot sits, 0..127, -1 not known
    std::array<uint8_t, 3> live {};             // and whether it drives its value yet
    uint16_t rows = 218;                        // the area's rows, the app's (shell/app_profile.h), at most picture_rows_most
    uint8_t bank = 0;                           // issue 99: the pad bank in view, 1 = A; 0 a track without banks
    bool operator==(const ScreenView& o) const {
        return entry == o.entry && area == o.area && shift == o.shift && playing == o.playing && colour == o.colour
            && pots == o.pots && live == o.live && rows == o.rows && bank == o.bank;
    }
    bool operator!=(const ScreenView& o) const { return !(*this == o); }
};

// An input on the page, numbered as SAMPLE_SCREEN_WHEEL, _PUSH, _STEP, _MUTE and _ERASE are. Back and the rest are
// Melodee's own, never handed to a plug-in through sample_screen.h: only a source that takes them (screenKeys()
// with screen_key_back, screen_key_knobs) gets them, through ScreenSource::screenEvent().
//   Back      the device's way up (the Move's Back): unused, the page is at its top and the shell leaves it
//   Knob      a knob turned on the page: `index` 0-2 the page's K1-K3, 3-5 their Shift cards, 6-7 the Move's
//             last two; `value` detents
//   Touch     a knob touched (`value` 1) or let go (0): `index` the device's knob, 0-7 on the Move
//   Pad       a pad pressed (`value` its velocity, 1-127) or let go (0): `index` the device's pad, 0-31 on the Move
//             (bottom left first, rows of eight); they play the track too, unless the page takes them (screen_key_pads)
//   Pressure  a pad pressed harder: `index` the pad, `value` 0-127
//   Up        a device's key that goes up a level of the page and never out of it (the MPC's B1 while the page says
//             it is below its top, screen_key_up): at its top, nothing
//   Pot       a pot over the page's knobs, three at a time (ScreenKnobs): `index` the pot, 0-2, of the set in hand;
//             `value` detents for a knob that is no parameter of the plug-in's, 0 for one turned as a parameter (its
//             value set through the rack): the page sees the knob touched while the pot moves
// Touch, Pad and Pressure go to a page that takes the knobs (a device's own page, a Schwung module's).
enum class ScreenKey : uint8_t { Wheel = 0, Push = 1, Step = 2, Mute = 3, Erase = 4, Back = 5, Knob = 6, Touch = 7, Pad = 8, Pressure = 9,
                                 Up = 10, Pot = 11 };
// The printed buttons a plug-in's page takes (its keys(), as SAMPLE_SCREEN_KEY_MUTE and _ERASE are), and Melodee's
// own: Back, and the knobs as turns (its page shows and moves its own values) instead of K1-K3 on its controls; the
// pads as its own keys while it says so (Schwung's keyboard typing on them): they play nothing then. `up`: the page
// is below its top now (a menu, a list, a picker, its keyboard open), so a device's key for Up goes up a level.
// `sets`: it takes its knobs three at a time (ScreenKnobs, Pot), and Shift with the encoder's push and the pots
// reaches it as without (the shell's own Shift jobs there wait).
constexpr uint8_t screen_key_mute = 1, screen_key_erase = 2, screen_key_back = 4, screen_key_knobs = 8, screen_key_pads = 16,
                  screen_key_up = 32, screen_key_sets = 64;
// The keys a VST2 or CLAP plug-in's page may take: those its SDK defines (SAMPLE_SCREEN_KEY_MUTE, _ERASE); the others
// are Melodee's own screens'.
constexpr uint32_t sdk_screen_keys(uint32_t keys) { return keys & (screen_key_mute | screen_key_erase); }
static_assert(sdk_screen_keys(0xffffffffu) == 3u && sdk_screen_keys(screen_key_up | screen_key_sets | screen_key_back) == 0u);
struct ScreenInput {
    ScreenKey key = ScreenKey::Wheel;
    int32_t value = 0;
    bool shift = false;
    uint8_t index = 0; // Knob, Touch, Pad, Pressure: which
};

// A page's own lights (a Schwung module's pages light the knobs' rings, and the pads while its keyboard has them), as
// 0xRRGGBB, `none` where it leaves the light to Melodee. Sized for the largest device that shows them (the Move's 32
// pads and 8 knobs).
struct ScreenLights {
    static constexpr uint32_t none = 0xffffffffu;
    std::array<uint32_t, 32> pads;
    std::array<uint32_t, 8> knobs;
    ScreenLights() { pads.fill(none); knobs.fill(none); }
};

// What a page asks of the host that is not its own to do (a Schwung module's Module page: Swap Module, Remove Module,
// Auto Sample; a name it asks for): the shell does it to the plug-in whose page it is. Name: the app's naming screen
// opened with `title` and `text`, its answer handed back (ScreenSource::screenText()).
// A name a page asks for (ScreenAction::Kind::Name) is typed on the app's naming screen when it is printable ASCII and
// no longer than this; any other text stays with the page's own keyboard, as the naming screen would change it.
constexpr unsigned screen_name_most = 31;
struct ScreenAction {
    enum class Kind : uint8_t { None, Swap, Remove, Sample, Name } kind = Kind::None;
    std::string path; // Swap: the plug-in file loaded in its place
    std::string title, text; // Name: what is asked, and the text to start from
};

// A page with more knobs than the device has pots (a Schwung module's eight, on the MPC's K1-K3), three at a time: the
// three in hand, `set` of `sets` (0 sets: the page has none now). A cell is empty, a parameter of the plug-in's
// (screenControls() names it: the pot sets it as any card's), or a knob of the page's own turned by detents
// (ScreenKey::Pot), with what the page calls it and shows of it. Plain values: the shell keeps it in its panel.
struct ScreenKnobs {
    enum Kind : uint8_t { empty = 0, param = 1, turn = 2 };
    struct Cell {
        uint8_t kind = empty;
        char name[24] {};
        char value[24] {};
    };
    std::array<Cell, 3> cells {};
    char page[24] {}; // the page shown, by its name, where it has one (for the tests and the catalogue's walk)
    uint8_t set = 0, sets = 0;
    uint8_t count = 0; // the page's knobs, its holes among them (8 the most): set n holds 3n + 1 to 3n + 3 of them
    uint8_t on = 0;    // and of them, those that are a value or turn (no hole): the catalogue's walk finds each in hand
};

} // namespace melodee
