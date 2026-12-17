// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// SETTINGS (Shift + Pad 8): Melodee's own settings, kept on the card next
//   to the projects, as eight doors (four by two): PADS (response, pressure,
//   Repeat velocity, the pad lights, their fade, the Tap Tempo light), SEQ
//   (Rec quantize, as Shift + Pad 10; Follow: Step Edit and Roll with the playhead; Mute quantize: mutes and solos on
//   the next step of Q while playing; what Double Seq puts in the
//   new half, how many bars Capture keeps and how it puts them on the grid),
//   KNOBS (how the knobs,
//   Knob FX and the fader take over a value: Pickup, Scaled, Instant),
//   SCREEN (palette, brightness, the screensaver, where the place bar sits, and Screen Mirror:
//   the screen as a USB webcam for a computer, on or off, its size and rate;
//   under the rows, while it is on, how it goes: ready, live, paused while
//   the card is shared), AUDIO (the
//   sample rate and the buffer: longer rides out a slow moment without a
//   crackle, shorter is heard sooner; USB volume: what a computer records
//   over USB-C at full main volume, or following the knob; USB-C in Direct,
//   straight to the jacks, or through Tracks; its direct level; File sharing: the card as a network drive for the
//   computer on USB-C), SAMPLING (how Audio Recall cuts the
//   ring and when a Free take ends on its own), MIDI (MIDI Config's page)
//   and SYSTEM. The wheel picks a door, Push or B3 opens it, B1 goes back.
//   Behind a door its rows, scrolling past six (a bar and arrows at the right edge): the wheel moves the cursor,
//   K1 sets the row under it (its card), Minus / Plus step it; Sample rate, Audio buffer and Screen Mirror's
//   rows wait for K1 to rest before they reopen the device; B1 back to the doors. The header of
//   the doors and of AUDIO says what the audio device runs at, and its
//   dropouts (amber) if any.
// SYSTEM (the seventh door; round 2, about C "how the machine is doing"): the
//   page to open when something crackles. A row each: RENDER (each core's
//   load as a meter, and the audio blocks' share of their time), AUDIO (the
//   rate and the buffer, its dropouts in amber), CARD (room on it, and the
//   times it could not stream a sample in time), PLUG-INS (how many, and
//   what they cost), USB HOST (the USB-C port a USB host, On, or a device,
//   Off at every start; the wheel picks the row, Minus / Plus switch it on
//   the service thread, shell/usb_host.h), DEVICES (how many are on the
//   port) and NETWORK (the address a USB Ethernet adapter or an iPhone's
//   internet gave, net/adapter.h; Push: the NETWORK page, with the web page's PIN). It opens on USB HOST. B3 again shows what this is and what it is
//   made of.
#include "drivers/audio.h"
#include "drivers/screen_mirror.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/punch.h"
#include "melodee/pages/common.h"
#include "melodee/pages/settings_rows.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/update.h"
#include "melodee/ui/widgets.h"
#include <algorithm>
#include <cmath>

namespace melodee {
namespace {
using namespace ui;

// A door's rows, as many as it needs: past list_rows they scroll.
constexpr unsigned door_max = 13;
struct Door { Icon icon; const char* name; std::array<int8_t, door_max> rows; };
constexpr int8_t none = -1;
#define ROWS(...) {__VA_ARGS__, none}
const std::array<Door, 8> doors {{
    {Icon::Pads, "PADS", ROWS(Settings::PadResponse, Settings::PadPressure, Settings::RepeatVelocity, Settings::PadLights, Settings::PadColours, Settings::PadFade, Settings::SliceFade,
                              Settings::TapLight)},
    {Icon::Pattern, "SEQ", ROWS(Settings::Sequences, Settings::RecQuantize, Settings::SeqFollow, Settings::NotePreview, Settings::MuteKind, Settings::MuteQuantize, Settings::Launch,
                            Settings::SeqPads, Settings::DoubleSeq, Settings::MetronomeSound, Settings::CaptureBars, Settings::CaptureQuantize)}, // Autosave: Project's Shift + B2
    {Icon::Knob, "KNOBS", ROWS(Settings::KnobTakeover, Settings::KnobFxTakeover, Settings::FaderTakeover, Settings::FaderLock)},
    {Icon::Screen, "SCREEN", ROWS(Settings::Palette, Settings::Font, Settings::Screen, Settings::ScreensaverRow, Settings::ScreensaverArt, Settings::ShelfOrder, Settings::PlaceBarRow, Settings::PluginSkins, Settings::Mirror,
                                  Settings::MirrorSize, Settings::MirrorRate)},
    {Icon::Speaker, "AUDIO", ROWS(Settings::SampleRate, Settings::AudioBuffer, Settings::UsbVolume, Settings::UsbOut, Settings::UsbDirect, Settings::DirectLevel)},
    {Icon::Mic, "SAMPLING", ROWS(Settings::RecallLength, Settings::RecallGrabRow, Settings::RecallGap, Settings::RecallTrimEnd, Settings::TakeAutoEnd, Settings::AutoEndAfter,
                                 Settings::SilenceBelow)},
    {Icon::Din, "MIDI", {none}},  // MIDI Config's own page
    {Icon::Info, "SYSTEM", {none}}, // SYSTEM page
}};
// CONTROL, where a game controller drives Melodee (melodee/console/): MIDI's place, which it has no ports for.
const Door controller_door {Icon::Shift, "CONTROL", ROWS(Settings::StickGesture, Settings::KeyRepeat, Settings::HintBar)};
#undef ROWS
constexpr unsigned screen_door = 3, audio_door = 4, midi_door = 6, system_door = 7;
const Door& door_at(const UiState& ui, unsigned n) { return n == midi_door && ui.console ? controller_door : doors[n % doors.size()]; }
// File sharing and Reset factory settings live here (step 8): the machine's own rows, not a door's.
constexpr std::pair<Icon, const char*> system_rows[] {{Icon::Chip, "RENDER"}, {Icon::Speaker, "AUDIO"},
        {Icon::Card, "CARD"}, {Icon::Plug, "PLUG-INS"}, {Icon::Usb, "USB HOST"}, {Icon::Usb, "DEVICES"},
        {Icon::Plug, "NETWORK"}, {Icon::Folder, "FILE SHARING"}, {Icon::Undo, "RESET"}};
constexpr unsigned usb_host_row = 4, devices_row = 5, network_row = 6, sharing_row = 7, reset_row = 8;
void trouble(Paint& p, float right, float cy, unsigned count);

// Screen Mirror, under SCREEN's rows while it is on: how it goes (the runtime's state). Amber when it waits on the card or failed, and
// IN USE (a lock) while a change made in the rows waits for the computer to close the camera (never unplugged under
// an app showing it); the size offered only when a JPEG size fell back to 640 x 480 (no JPEG encoder), else the row
// above says it. Over the network (firmware 1.4, no webcam) it names the page instead: melodee.local/mirror.
void mirror_line(Paint& p, const Snapshot& s, float x, float y, float w) {
    float cy = y + list_row_h / 2, right = x + w - 9;
    auto state = MirrorState(s.mirror_state);
    const char* word = "OFF";
    juce::Colour c = colour::mid;
    switch (state) {
    case MirrorState::Off: break;
    case MirrorState::Starting: word = "STARTING"; break;
    case MirrorState::Waiting: word = "READY"; c = colour::text; break;
    case MirrorState::Streaming: word = "LIVE"; c = colour::play; break;
    case MirrorState::CardShared: word = "CARD MOUNTED"; c = colour::amber; break;
    case MirrorState::Failed: word = "FAILED"; c = colour::amber; break;
    }
    if (s.mirror_held) { word = "IN USE"; c = colour::amber; }
    bool trouble_now = state == MirrorState::CardShared || state == MirrorState::Failed;
    Icon glyph = s.mirror_held ? Icon::Lock : trouble_now ? Icon::Warn : Icon::Laptop;
    icon(p, glyph, x + 10, cy - 7, 14, trouble_now || s.mirror_held ? colour::amber : colour::sec, 1.4f);
    p.text(word, x + 30, y, 120, list_row_h, caps_text(c));
    if (s.mirror_network && (state == MirrorState::Waiting || state == MirrorState::Streaming)) { // where a browser, OBS or VLC finds it
        auto style = plain(colour::sec, type::body, Weight::SemiBold);
        juce::String where = "melodee.local/mirror";
        float ww = p.width(where, style);
        p.text(where, right - ww, y, ww + 1, list_row_h, style);
        return;
    }
    if (state == MirrorState::Off || state == MirrorState::Failed || !s.mirror_fallback) return;
    juce::String size = juce::String(s.mirror_width) + " x " + juce::String(s.mirror_height);
    auto style = plain(colour::amber, type::body, Weight::SemiBold);
    float sw = p.width(size, style);
    p.text(size, right - sw, y, sw + 1, list_row_h, style);
    icon(p, Icon::Warn, right - sw - 18, cy - 6, 12, colour::amber, 1.5f);
}

unsigned door_rows(const Door& d) { unsigned n = 0; while (n < d.rows.size() && d.rows[n] >= 0) ++n; return n; }
// The first row in view: the cursor kept on the third row once the rows scroll, as on the Sounds list.
unsigned first_row(unsigned place, unsigned count, unsigned visible) {
    return place < 2 ? 0 : std::min(place - 2, count > visible ? count - visible : 0u);
}
const Door& door_of(const UiState& ui) { return door_at(ui, ui.settings_door % doors.size()); }
// Where the row in hand sits behind its door (0 when it is not one of them).
unsigned place_of(const UiState& ui) {
    const auto& d = door_of(ui);
    for (unsigned n = 0; n < door_rows(d); ++n) if (unsigned(d.rows[n]) == ui.settings_cursor) return n;
    return 0;
}

Header settings_header(const Snapshot& s) {
    Header h = header_of(s);
    juce::String rate = s.audio_rate == 44100 ? "44.1" : juce::String(s.audio_rate / 1000);
    unsigned frames = 128 * s.audio_periods;
    h.right.push_back(pill(rate + " kHz" + juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(1000.0 * frames / std::max(1u, s.audio_rate), 1) + " ms"));
    if (s.audio_xruns) h.right.push_back(pill(Icon::Warn, juce::String(s.audio_xruns), colour::amber)); // dropouts so far
    return h;
}

void doors_draw(Paint& p, const Snapshot& s) {
    frame(p, s, SoftKeys {{"BACK", "", "OPEN"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}}.with_bright(2), settings_header(s));
    constexpr float gap = 4, w = (zone::width - 2 * zone::pad - 3 * gap) / 4, h = 66, top = zone::picture_y + 4;
    for (unsigned n = 0; n < doors.size(); ++n) {
        float x = zone::pad + (n % 4) * (w + gap), y = top + (n / 4) * (h + gap);
        bool on = n == s.ui.settings_door % doors.size();
        p.fill(x, y, w, h, on ? colour::raised : colour::surf, 5);
        if (on) p.fill(x, y, w, 2.5f, colour::text, 1);
        auto c = on ? colour::text : colour::mid;
        icon(p, door_at(s.ui, n).icon, x + w / 2 - 11, y + 12, 22, c, 1.5f);
        p.text(door_at(s.ui, n).name, x, y + 42, w, 14, caps_text(c), juce::Justification::centred);
    }
}

void rows_draw(Paint& p, const Snapshot& s) {
    const auto& d = door_of(s.ui);
    bool audio = s.ui.settings_door % doors.size() == audio_door;
    Header h = audio ? settings_header(s) : header_of(s); // what the device runs at: on AUDIO, the door it belongs to
    h.left.push_back(chip(d.icon, d.name, colour::text));
    frame(p, s, {{"BACK", "", ""}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}, h);
    const auto& set = s.ui.settings;
    float x = zone::pad, w = zone::width - 2 * zone::pad;
    // Everything stays above K1's card: SCREEN gives its sixth row to Screen Mirror's line while that shows, and
    // AUDIO keeps a row for its DSP line under the list, and one more for PDC's while that shows; the rest scroll.
    bool mirror = s.ui.settings_door % doors.size() == screen_door && (MirrorState(s.mirror_state) != MirrorState::Off || s.mirror_held);
    unsigned below = audio ? 1u + (s.machine.pdc_frames ? 1u : 0u) : 0u;
    unsigned visible = list_rows - (mirror ? 1u : 0u) - below;
    unsigned count = door_rows(d), first = first_row(place_of(s.ui), count, visible), shown = std::min(count - first, visible);
    for (unsigned k = 0; k < shown; ++k) {
        unsigned row = unsigned(d.rows[first + k]);
        float y = zone::picture_y + 1 + k * (list_row_h + list_row_gap);
        ListRow r;
        r.name = Settings::row_name(row);
        r.current = row == s.ui.settings_cursor;
        r.waits = s.ui.settings_wait_row == int(row); // K1 turned a row that waits for it to rest: that value, amber
        Settings shown = set;
        if (r.waits) shown.set_choice(row, s.ui.settings_wait_value);
        r.value = shown.value_text(row);
        const float facts = list_row(p, x, y, w, r);
        if (row == Settings::Palette) // the palette's first track colours
            for (unsigned t = 0; t < 4; ++t) p.fill(facts - 4 - (4 - t) * 9.5f, y + 8, 7, 7, slot_colour(t), 2);
    }
    if (count > shown) { // more rows than the screen: a bar in the right margin, an arrow where more waits
        float top = zone::picture_y + 1, height = shown * (list_row_h + list_row_gap) - list_row_gap;
        float bx = zone::width - 4, ty = top + 9, th = height - 18;
        p.fill(bx, ty, 2, th, colour::line, 1);
        p.fill(bx, ty + th * float(first) / float(count), 2, std::max(8.0f, th * float(shown) / float(count)), colour::text, 1);
        auto arrow = [&](float y, bool down) {
            juce::Path a;
            if (down) a.addTriangle(bx - 3, y, bx + 5, y, bx + 1, y + 5);
            else a.addTriangle(bx - 3, y + 5, bx + 5, y + 5, bx + 1, y);
            p.g.setColour(colour::text);
            p.g.fillPath(a);
        };
        if (first > 0) arrow(top, false);
        if (first + shown < count) arrow(top + height - 5, true);
    }
    if (s.ui.settings_door % doors.size() == screen_door) { // Screen Mirror, while it is on or a change waits: the sixth row
        if (mirror) mirror_line(p, s, x, zone::picture_y + 1 + visible * (list_row_h + list_row_gap), w);
        return;
    }
    if (s.ui.settings_door % doors.size() != audio_door) return;
    // AUDIO (roadmap P2): what the blocks take of their time, beside the dropouts (a check while there are none).
    // A short list leaves a gap above the lines; four rows or more close it up, so PDC's still ends above K1's card.
    float y = zone::picture_y + 1 + shown * (list_row_h + list_row_gap) + (shown > 3 ? 0 : 6), cy = y + list_row_h / 2, right = x + w - 9;
    float load = s.machine.render_load;
    icon(p, Icon::Chip, x + 10, cy - 7, 14, colour::sec, 1.4f);
    p.text("DSP", x + 30, y, 40, list_row_h, caps_text(colour::mid));
    p.fill(x + 70, cy - 2, 120, 4, colour::line, 2);
    p.fill(x + 70, cy - 2, 120 * std::clamp(load, 0.0f, 1.0f), 4, load_colour(load), 2);
    p.text(juce::String(int(std::lround(load * 100))) + " %", x + 196, y, 44, list_row_h, plain(load_colour(load), type::body, Weight::SemiBold));
    if (s.audio_xruns) trouble(p, right, cy, s.audio_xruns);
    else icon(p, Icon::Check, right - 14, cy - 7, 14, colour::play, 1.8f);
    // Roadmap P4: what plug-in delay compensation holds everything back by, while it holds anything.
    if (!s.machine.pdc_frames) return;
    float py = y + list_row_h, pcy = py + list_row_h / 2;
    float ms = float(s.machine.pdc_frames) * 1000.0f / float(std::max(s.audio_rate, 1u));
    icon(p, Icon::Clock, x + 10, pcy - 7, 14, colour::sec, 1.4f);
    p.text("PDC", x + 30, py, 40, list_row_h, caps_text(colour::mid));
    p.text(juce::String(ms, 1) + " ms", x + 70, py, 80, list_row_h, plain(colour::text, type::body, Weight::SemiBold));
}

// SCREEN's Palette and Font as cards over the rows: the screen is drawn in the one lit while the wheel turns, so
// each is seen on the real page; Push keeps it, BACK goes back to the one there was.
bool look_row(unsigned row) { return row == Settings::Palette || row == Settings::Font; }
void look_draw(Paint& p, const Snapshot& s) {
    bool palette = s.ui.settings_cursor == Settings::Palette;
    frame(p, s, SoftKeys {{"BACK", "", "KEEP"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}}.with_bright(2), header_of(s));
    CardSheet m;
    m.chip = "SCREEN";
    m.title = palette ? "Palette" : "Font";
    const auto& set = s.ui.settings;
    if (palette) {
        m.count = unsigned(palettes.size());
        m.current = set.palette % m.count;
        for (unsigned n = 0; n < m.count; ++n)
            m.items[n] = card_item(Icon::Screen, palettes[n].name, palettes[n].light ? "LIGHT" : "DARK", n == m.current);
    } else {
        m.count = face_choices;
        m.current = set.font % m.count;
        for (unsigned n = 0; n < m.count; ++n)
            m.items[n] = card_item(Icon::None, faces[n].name, faces[n].em > 0 ? "PIXEL" : "", n == m.current);
    }
    m.detail = juce::String(m.current + 1) + " / " + juce::String(m.count);
    m.accent = slot_colour(0);
    card_sheet(p, m);
}

void settings_draw(Paint& p, const Snapshot& s) {
    if (s.ui.settings_in && s.ui.settings_look && look_row(s.ui.settings_cursor)) look_draw(p, s);
    else if (s.ui.settings_in && door_rows(door_of(s.ui))) rows_draw(p, s);
    else doors_draw(p, s);
}

void open_door(Context& c) {
    auto& ui = c.ui;
    unsigned n = ui.settings_door % doors.size();
    if (n == midi_door && !ui.console) { c.open(PageId::MidiConfig); return; }
    if (n == system_door) { ui.system_view = 0; ui.system_cursor = usb_host_row; c.open(PageId::System); return; }
    ui.settings_in = true;
    ui.settings_cursor = uint8_t(door_at(ui, n).rows[0]);
}

void look_turn(Context& c, int delta) {
    bool palette = c.ui.settings_cursor == Settings::Palette;
    int count = palette ? int(palettes.size()) : int(face_choices), at = palette ? c.ui.settings.palette : c.ui.settings.font;
    c.set_look(c.ui.settings_cursor, unsigned(std::clamp(at + delta, 0, count - 1)));
}

void settings_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (ui.settings_in && ui.settings_look) { look_turn(c, delta); return; }
    if (!ui.settings_in) { ui.settings_door = uint8_t(std::clamp(int(ui.settings_door % doors.size()) + delta, 0, int(doors.size()) - 1)); return; }
    const auto& d = door_of(ui);
    unsigned at = unsigned(std::clamp(int(place_of(ui)) + delta, 0, int(door_rows(d)) - 1));
    ui.settings_cursor = uint8_t(d.rows[at]);
}
void settings_push(Context& c) {
    auto& ui = c.ui;
    if (!ui.settings_in) { open_door(c); return; }
    if (ui.settings_look) { ui.settings_look = false; return; } // kept: it was saved as it turned
    if (look_row(ui.settings_cursor)) { // the look's cards, the screen drawn in each as the wheel turns
        ui.settings_look = true;
        ui.settings_look_before = ui.settings_cursor == Settings::Palette ? ui.settings.palette : ui.settings.font;
    } // other rows: K1 or Minus / Plus
}
void settings_nudge(Context& c, int way) {
    if (!c.ui.settings_in) { settings_wheel(c, way); return; }
    if (c.ui.settings_look) { look_turn(c, way); return; }
    c.change_setting(c.ui.settings_cursor, way);
}
void settings_soft(Context& c, int key) {
    auto& ui = c.ui;
    if (ui.settings_in && ui.settings_look) { // BACK: the look there was; KEEP: this one
        if (key == 0) c.set_look(ui.settings_cursor, ui.settings_look_before);
        if (key == 0 || key == 2) ui.settings_look = false;
        return;
    }
    if (ui.settings_in) { if (key == 0) ui.settings_in = false; return; }
    if (key == 0) c.back();
    if (key == 2) open_door(c);
}

juce::String space_text(uint64_t bytes) { // 21.4 GB, 512 MB
    double gb = double(bytes) / 1e9;
    return gb >= 1 ? juce::String(gb, 1) + " GB" : juce::String(int(std::lround(double(bytes) / 1e6))) + " MB";
}

// An amber sign of trouble with how many times: a warning glyph and the count, its right edge at `right`.
void trouble(Paint& p, float right, float cy, unsigned count) {
    juce::String n(count);
    auto style = plain(colour::amber, type::body, Weight::SemiBold);
    float w = 22 + p.width(n, style);
    p.fill(right - w, cy - 9, w, 18, colour::raised, 9);
    icon(p, Icon::Warn, right - w + 5, cy - 6, 12, colour::amber, 1.5f);
    p.text(n, right - w + 19, cy - 9, w - 21, 18, style);
}

void machine_draw(Paint& p, const Snapshot& s) {
    const auto& m = s.machine;
    constexpr float lx = zone::pad + 6, vx = 132, right = zone::width - 12, row_h = 16, top = 2; // nine rows fit the picture zone: 2 + 9 * 16
    auto value = [&](float y, const juce::String& text, juce::Colour c) {
        p.text(text, right - 90, y - 2, 90, 18, plain(c, type::body, Weight::SemiBold), juce::Justification::centredRight);
    };
    auto bar = [&](float x, float y, float w, float fill, juce::Colour c) {
        p.fill(x, y, w, 4, colour::line, 2);
        p.fill(x, y, w * std::clamp(fill, 0.0f, 1.0f), 4, c, 2);
    };
    const unsigned n_rows = std::size(system_rows);
    for (unsigned r = 0; r < n_rows; ++r) {
        float y = zone::picture_y + top + r * row_h;
        bool cursor = r == s.ui.system_cursor;
        if (cursor) { p.fill(zone::pad, y, zone::width - 2 * zone::pad, row_h - 1, colour::raised, 4); p.fill(zone::pad, y, 2.5f, row_h - 1, colour::text, 1); }
        icon(p, system_rows[r].first, lx, y + 2, 14, cursor ? colour::text : colour::sec, 1.4f);
        p.text(system_rows[r].second, lx + 26, y + 2, 84, 14, caps_text(cursor ? colour::text : colour::mid));
    }
    // RENDER: each core's load as a meter, and the audio blocks' share of their time.
    float y = zone::picture_y + top;
    for (unsigned c = 0; c < m.cores; ++c) {
        float load = m.core_load[c] / 100.0f, x = vx + c * 12;
        p.fill(x, y + 2, 8, 14, colour::line, 2);
        p.fill(x, y + 2 + 14 * (1 - std::clamp(load, 0.0f, 1.0f)), 8, 14 * std::clamp(load, 0.0f, 1.0f), load_colour(load), 2);
    }
    value(y + 2, juce::String(int(std::lround(m.render_load * 100))) + " %", load_colour(m.render_load));
    // AUDIO: the rate and the buffer; its dropouts in amber, a check while there are none.
    y += row_h;
    juce::String rate = juce::String(s.audio_rate / 1000.0, s.audio_rate % 1000 ? 1 : 0) + " kHz" + juce::String::fromUTF8(" \xc2\xb7 ")
                      + juce::String(audio_frames * s.audio_periods);
    p.text(rate, vx, y, 120, 18, plain(colour::sec, type::body));
    if (s.audio_xruns) trouble(p, right, y + 9, s.audio_xruns);
    else icon(p, Icon::Check, right - 14, y + 2, 14, colour::play, 1.8f);
    // CARD: room on it; the times it could not stream a sample in time, in amber.
    y += row_h;
    if (!m.card || !m.card_total) {
        p.text("No card", vx, y, 120, 18, plain(colour::mid, type::body));
    } else {
        float used = 1 - float(double(m.card_free) / double(m.card_total));
        bar(vx, y + 7, m.stream_late ? 84 : 120, used, colour::sec);
        if (m.stream_late) trouble(p, vx + 124, y + 9, m.stream_late);
        value(y + 2, space_text(m.card_free), colour::text);
    }
    // PLUG-INS: how many, and their share of the audio time.
    y += row_h;
    if (!m.plugins) {
        p.text("None", vx, y, 120, 18, plain(colour::mid, type::body));
    } else {
        p.text(juce::String(m.plugins), vx, y, 16, 18, plain(colour::sec, type::body));
        bar(vx + 18, y + 7, 102, m.plugins_load, colour::sec);
        value(y + 2, juce::String(int(std::lround(m.plugins_load * 100))) + " %", load_colour(m.plugins_load));
    }
    // USB HOST: the USB-C port a host or a device, switched on the service thread (shell/usb_host.h).
    y += row_h;
    bool cursor = s.ui.system_cursor == usb_host_row;
    juce::String usb_host = juce::String(s.ui.settings.value_text(Settings::UsbPort));
    auto style = plain(cursor ? colour::text : colour::mid, type::body, Weight::SemiBold);
    p.text(usb_host, vx, y, 120, 18, style);
    p.text(cursor ? "<  >" : "", vx + 80, y, 60, 18, plain(colour::dim, type::small));
    // DEVICES: how many devices are on the port, hubs not counted
    y += row_h;
    // the first one's name, and how many more
    juce::String devices = m.usb_devices == 0 ? juce::String("None") : juce::String(m.usb_device);
    if (m.usb_devices > 1) devices += " +" + juce::String(m.usb_devices - 1);
    auto device_style = plain(m.usb_devices ? colour::text : colour::sec, type::body);
    float device_w = right - vx;
    p.text(devices, vx, y, device_w, 18, p.fit(devices, device_style, device_w, type::floor));
    // NETWORK: the USB Ethernet adapter's or the iPhone's address, or what it waits for.
    y += row_h;
    juce::String network = m.network.empty() ? juce::String("No adapter") : juce::String(m.network);
    p.text(network, vx, y, device_w, 18, p.fit(network, plain(m.network_online ? colour::text : colour::sec, type::body), device_w, type::floor));
    // FILE SHARING: the card shared on the network (Minus / Plus), as Settings' File sharing row was.
    y += row_h;
    cursor = s.ui.system_cursor == sharing_row;
    style = plain(cursor ? colour::text : colour::mid, type::body, Weight::SemiBold);
    p.text(juce::String(s.ui.settings.value_text(Settings::FileSharingRow)), vx, y, 120, 18, style);
    p.text(cursor ? "<  >" : "", vx + 80, y, 60, 18, plain(colour::dim, type::small));
    // RESET: every setting back to factory (Push asks first); projects stay.
    y += row_h;
    cursor = s.ui.system_cursor == reset_row;
    p.text(cursor ? "PUSH" : "Factory settings", vx, y, right - vx, 18, cursor ? caps_text(colour::rec) : plain(colour::mid, type::body));
}

void credits_draw(Paint& p) {
    float x = zone::pad + 6, w = zone::width - 2 * zone::pad - 12, y = zone::picture_y + 4;
    p.text("Melodee", x, y, w, 30, plain(colour::text, type::hero, Weight::SemiBold));
    juce::String version = juce::String("Version ") + melodee_version();
    p.text(version, x, y + 30, w, 14, p.fit(version, plain(colour::sec, type::small), w, type::floor));
    unsigned effects = effect_count(); // as the effect picker counts them: not None, not the plug-in slot
    juce::String juce_version = juce::String(JUCE_MAJOR_VERSION) + "." + juce::String(JUCE_MINOR_VERSION) + "." + juce::String(JUCE_BUILDNUMBER);
    const std::pair<const char*, juce::String> rows[] {
        {"ENGINES", "Sampler, plug-ins, MIDI"},
        {"EFFECTS", juce::String(effects) + " effects, " + juce::String(punch_count) + " punches"},
        {"TRACKS", juce::String(track_count) + " tracks, " + juce::String(pattern_count) + " clips each"},
        {"BUILT ON", "sample-base, JUCE " + juce_version},
        {"TYPE", "Rubik, SIL Open Font Licence"},
        {"LICENCE", "AGPL-3.0"},
    };
    float ry = y + 54;
    for (const auto& row : rows) {
        p.text(row.first, x, ry, 64, 13, caps_text(colour::mid));
        p.text(row.second, x + 66, ry, w - 66, 13, p.fit(row.second, plain(colour::text, type::small, Weight::Medium), w - 66, type::floor));
        ry += 14.5f;
    }
}

void system_draw(Paint& p, const Snapshot& s) {
    Header h = header_of(s);
    h.right.push_back(label(s.project.name));
    SoftKeys keys {{"BACK", "", "SYSTEM"}, 2, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    keys.dots[2] = 2; keys.dot_at[2] = uint8_t(s.ui.system_view % 2); // B3 again: the machine, then the credits
    frame(p, s, keys, h);
    if (s.ui.system_view % 2) credits_draw(p);
    else machine_draw(p, s);
}
void system_wheel(Context& c, int delta) { // the row in hand (the machine's rows, then the USB port)
    if (c.ui.system_view) return;
    c.ui.system_cursor = uint8_t(std::clamp(int(c.ui.system_cursor) + delta, 0, int(std::size(system_rows)) - 1));
}
void system_soft(Context& c, int key) {
    if (key == 0) c.back();
    else if (key == 2) c.ui.system_view = uint8_t((c.ui.system_view + 1) % 2);
}
void system_push(Context& c) { // Push on DEVICES: the USB DEVICE page; on NETWORK: the NETWORK page; on RESET: factory settings, asked first
    if (c.ui.system_view) return;
    if (c.ui.system_cursor == devices_row) c.open(PageId::UsbDevice);
    else if (c.ui.system_cursor == network_row) c.open(PageId::Network);
    else if (c.ui.system_cursor == reset_row) ask(c, UiState::Ask::ResetSettings, 0);
}
void system_nudge(Context& c, int way) { // Minus / Plus on USB HOST (asks for the switch) and SHARING
    if (c.ui.system_view) return;
    if (c.ui.system_cursor == usb_host_row) c.change_setting(Settings::UsbPort, way);
    else if (c.ui.system_cursor == sharing_row) c.change_setting(Settings::FileSharingRow, way);
}

// USB DEVICE (SYSTEM, DEVICES, Push): the USB audio device on the port while it is a USB host. Its name and rate, what
// comes in and what goes out to it as meters, where the main mix plays as lit pills; K1 OUT TO, K2 OUT LEVEL, K3 IN GAIN
// (Settings rows, kept per device). The wheel picks another device when there are two or more.
void usb_device_draw(Paint& p, const Snapshot& s) {
    Header h = header_of(s);
    h.left.push_back(chip(Icon::Usb, "USB DEVICE", colour::text));
    h.right.push_back(label(s.project.name));
    frame(p, s, SoftKeys {{"BACK", "", ""}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}.with_bright(0), h);
    const auto& m = s.machine;
    constexpr float x = zone::pad + 6, right = zone::width - 12;
    if (m.usb_cards.empty()) {
        icon(p, Icon::Usb, zone::width / 2 - 10, zone::picture_y + 40, 20, colour::mid, 1.4f);
        juce::String none = s.ui.settings.usb_port == 1 ? "No USB audio device" : "USB host is Off";
        p.text(none, 0, zone::picture_y + 70, zone::width, 18, plain(colour::sec, type::body), juce::Justification::centred);
        return;
    }
    unsigned at = std::min<unsigned>(s.ui.usb_card, unsigned(m.usb_cards.size()) - 1);
    float y = zone::picture_y + 6;
    juce::String name(m.usb_cards[at]);
    p.text(name, x, y, 190, 26, p.fit(name, plain(colour::text, type::title, Weight::SemiBold), 190, type::floor));
    juce::String side = m.usb_card_rate ? juce::String(m.usb_card_rate / 1000.0, m.usb_card_rate % 1000 ? 1 : 0) + " kHz" : juce::String();
    if (m.usb_cards.size() > 1) side = juce::String(at + 1) + " / " + juce::String(m.usb_cards.size()) + (side.isEmpty() ? "" : "  " + side);
    p.text(side, right - 110, y + 6, 110, 18, plain(colour::sec, type::body), juce::Justification::centredRight);
    // IN and OUT: twenty segments each, green to the last two (amber, then red past -1 dBFS); the card's value beside.
    auto meter = [&](float my, const char* word, float peak, const juce::String& value, bool live) {
        p.text(word, x, my, 30, 16, caps_text(colour::mid));
        constexpr unsigned segments = 20;
        float db = 20 * std::log10(std::max(peak, 1e-5f));
        unsigned lit = live ? unsigned(std::clamp((db + 48) / 48 * segments, 0.0f, float(segments))) : 0;
        for (unsigned n = 0; n < segments; ++n) {
            juce::Colour on = n >= segments - 1 ? colour::rec : n >= segments - 3 ? colour::amber : colour::play;
            p.fill(x + 38 + n * 9.0f, my + 3, 7, 10, n < lit ? on : colour::line, 1);
        }
        p.text(live ? value : juce::String::fromUTF8("â"), right - 60, my, 60, 16, plain(colour::text, type::body, Weight::SemiBold),
               juce::Justification::centredRight);
    };
    meter(zone::picture_y + 44, "IN", m.usb_in_peak, s.ui.settings.value_text(Settings::UsbDevGain), m.usb_card_in);
    meter(zone::picture_y + 72, "OUT", m.usb_out_peak, s.ui.settings.value_text(Settings::UsbDevLevel), m.usb_card_out);
    // Where the main mix plays: the jacks, the device, both; the ones it does not, dim.
    unsigned out = s.ui.settings.usb_dev_out % 3;
    float px = x + 38;
    auto place = [&](Icon i, const juce::String& word, bool lit) {
        auto style = caps_text(lit ? colour::text : colour::dim);
        float w = 26 + p.width(word, style);
        p.fill(px, zone::picture_y + 100, w, 18, lit ? colour::raised : colour::quiet, 9);
        icon(p, i, px + 6, zone::picture_y + 103, 12, lit ? colour::text : colour::dim, 1.2f);
        p.text(word, px + 21, zone::picture_y + 100, w - 21, 18, style);
        px += w + 6;
    };
    place(Icon::Speaker, "JACKS", out != 1);
    place(Icon::Usb, name.toUpperCase(), out != 0 && m.usb_card_out);
}
void usb_device_wheel(Context& c, int delta) { c.set_usb_card(unsigned(std::max(0, int(c.ui.usb_card) + delta))); }
void usb_device_soft(Context& c, int key) { if (key == 0) c.back(); }
void usb_device_nudge(Context& c, int way) { // Minus / Plus: the card turned last (OUT TO before any)
    unsigned card = c.ui.turning >= 0 && c.ui.turning < 3 ? unsigned(c.ui.turning) : 0;
    c.change_setting(Settings::UsbDevOut + card, way);
}

// NETWORK (SYSTEM, NETWORK, Push): where the web page is on the network of a USB Ethernet adapter or an iPhone, and the
// PIN it asks for (net/page_access.h), while that is online; else the one thing it waits for, with none the two ways. B3 another PIN, which signs every
// browser out.
void network_draw(Paint& p, const Snapshot& s) {
    const auto& m = s.machine;
    const bool online = m.network_online && m.network_pin.size() == 6;
    Header h = header_of(s);
    h.left.push_back(chip(Icon::Plug, "NETWORK", colour::text));
    h.right.push_back(label(s.project.name));
    SoftKeys keys {{"BACK", "", online ? "NEW PIN" : ""}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    keys.bright = online ? 1 | 4 : 1;
    frame(p, s, keys, h);
    if (!online) {
        icon(p, Icon::Plug, zone::width / 2 - 10, zone::picture_y + 40, 20, colour::mid, 1.4f);
        juce::String words = s.ui.settings.usb_port != 1 ? juce::String("USB host is Off")
                             : m.network.empty()         ? juce::String("No adapter") : juce::String(m.network);
        p.text(words, 0, zone::picture_y + 70, zone::width, 18, plain(colour::sec, type::body), juce::Justification::centred);
        if (words == "No adapter" || s.ui.settings.usb_port != 1)
            p.text("USB Ethernet adapter or iPhone, in a powered hub", 0, zone::picture_y + 90, zone::width, 16, plain(colour::mid, type::small), juce::Justification::centred);
        return;
    }
    constexpr float x = zone::pad + 6, vx = 88, w = zone::width - 12 - vx;
    auto word = [&](float y, const char* name) { p.text(name, x, y, vx - x, 24, caps_text(colour::mid)); };
    juce::String address(m.network), pin(m.network_pin);
    word(zone::picture_y + 10, "ADDRESS");
    p.text(address, vx, zone::picture_y + 10, w, 24, p.fit(address, plain(colour::text, type::title, Weight::SemiBold), w, type::floor));
    word(zone::picture_y + 38, "OR");
    p.text("melodee.local", vx, zone::picture_y + 38, w, 24, plain(colour::sec, type::list));
    p.text("PIN", x, zone::picture_y + 84, vx - x, 36, caps_text(colour::mid));
    p.text(pin.substring(0, 3) + " " + pin.substring(3), vx, zone::picture_y + 84, w, 36, plain(colour::text, type::hero, Weight::SemiBold));
}
void network_soft(Context& c, int key) {
    if (key == 0) c.back();
    else if (key == 2) c.new_network_pin();
}
} // namespace

const PageSpec system_page {system_draw, play_pad, system_wheel, system_push, system_soft, system_nudge};
const PageSpec network_page {network_draw, play_pad, no_wheel, no_push, network_soft, [](Context&, int) {}};
const PageSpec usb_device_page {usb_device_draw, play_pad, usb_device_wheel, no_push, usb_device_soft, usb_device_nudge};

unsigned settings_doors() { return unsigned(doors.size()); }
const char* settings_door_name(const UiState& ui, unsigned door) { return door_at(ui, door).name; }
std::vector<uint8_t> settings_door_rows(const UiState& ui, unsigned door) {
    std::vector<uint8_t> out;
    for (auto row : door_at(ui, door).rows) {
        if (row == none) break;
        out.push_back(uint8_t(row));
    }
    return out;
}

const PageSpec settings_page {settings_draw, play_pad, settings_wheel, settings_push, settings_soft, settings_nudge};
} // namespace melodee
