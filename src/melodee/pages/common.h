// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/engine/effect_info.h"
#include "melodee/pages/page.h"
#include "melodee/shell/device_jobs.h"
#include "melodee/ui/chrome.h"
#include "melodee/ui/knobs.h"
#include "melodee/ui/widgets.h"
#include <array>
#include <functional>
#include <vector>

// Pieces most pages share: the standard header, the track tag, the knob
// cards built from the page's Bindings, the Play group's soft keys, and the
// default control behaviours.
namespace melodee {

ui::Header header_of(const Snapshot& s);
ui::HeaderItem tag_of(const Snapshot& s, unsigned track);
// The bank of patterns in view (UiState::pattern_bank): "BANK B" beside the pattern grids.
ui::HeaderItem bank_pill(const Snapshot& s);
ui::HeaderItem key_pill(const Snapshot& s);         // the project's key, read-only (D3: set on Keys and 16 Levels SCALE)
ui::HeaderItem edit_pattern_chip(const Snapshot& s); // "B4": the pattern edited; amber while another plays, "▶A1" beside it
ui::HeaderItem armed_chip(const Snapshot& s);        // Seq Record armed: "Q 1/16" (Rec Quantize), an audio track's "1 PASS"
// D13-B: a take on the audio track's pattern in hand grows it bar by bar (an empty Free pattern), or does now.
bool audio_take_free(const Snapshot& s);
std::array<ui::KnobCard, 3> cards_of(const Snapshot& s);
// A card's label, value and unit for one Binding (also the fader's card).
void describe_card(const Snapshot& s, const struct Binding& b, ui::KnobCard& c);
// What the fader does here (shell/fader_job.h), for the screen: "A01 VOLUME",
// "LEVEL", "NUDGE", "OFF"; its value as a card (label set to that), and
// whether it still has to reach the value (takeover) and where it sits.
struct FaderShown {
    juce::String what;
    ui::KnobCard card;
    bool value = false;   // there is a value (not off, a nudge or an empty pad)
    bool off = false;     // the track's target is off and the page has no job for it
    bool waiting = false; // takeover: the fader has not met the value yet
};
FaderShown fader_shown(const Snapshot& s);
// Round 3 (fader readout B): the fader moved in the last 1.5 s (not on the Fader page, which says it on the page),
// and the K card it moved (shell/fader_job.h fader_twin), or -1: none shows the value, or Shift is held.
bool fader_moved(const Snapshot& s);
int fader_card(const Snapshot& s);
// External controller knob moved in the last 1.5 s, and the visible K1-K3 card it matches (or -1 when off-strip).
bool controller_knob_moved(const Snapshot& s);
int controller_knob_card(const Snapshot& s);
// midi-track A (round 2): a MIDI track's route as Stage and Edit draw it in x, y, w, h: the track, its port and the
// instrument as glyphs on one line, notes travelling along it as they go out, the instrument's name, and the last
// notes sent as a roll underneath (four seconds, newest on the right). Port and channel are the cards'.
void midi_route(ui::Paint& p, const Snapshot& s, float x, float y, float w, float h);
ui::SoftKeys sound_keys(const Snapshot& s); // Stage's B1-B3 for the track (pages/stage_page.cpp): Pads and Keys, Sample held
juce::Colour colour_of(const Snapshot& s);              // the selected track's colour
// A mixer channel's knob shade by strip number (shell/mixer_channels.h): a track's, a submix's own, a bus's (the
// Looper's); the input ice and the master white on all three.
juce::Colour channel_shade(unsigned strip, unsigned knob);
juce::Colour load_colour(float load);                   // a load's: green, amber from 60 %, red from 85 % (of a block, a core)
// A kit pad's name: its sample's, or for pads sharing one sample (a chop),
// the last word of it and which slice ("Break 5"). Never shortened: a cell
// too narrow for it gives it two lines (cell_name).
juce::String pad_name(const Snapshot& s, unsigned kit);
juce::String pad_name(const Snapshot& s, const Track& track, unsigned kit); // another track's pad (Step Edit's sounds)
// A name at the foot of a pad's cell (x, w the room across it, bottom its last line's foot): one line where it fits,
// else broken at spaces over two, at the floor at least; returns the lines drawn.
int cell_name(ui::Paint& p, const juce::String& name, float x, float bottom, float w, ui::Paint::Text style);
// Stage on a kit pad holding an instrument (an SFZ, EXS, keygroup; round 3 "instrument C", pages/instrument_map.cpp):
// ZONES (Trim's place) the whole map; the envelopes, Tune and the filters a key strip over their own drawing; the
// rest the map.
enum class StageKind : uint8_t;
void instrument_picture(ui::Paint& p, const Snapshot& s, StageKind kind);
// The input source as Record and Input Config name it: "Rear", or a track's "Track 3 Prophet" (with_tap: "Track 3 Post").
// While the USB-C port is a USB host, the audio device on it by name ("" otherwise), and a source's name with it in
// place of USB (Input Config's USB socket and SOURCE card).
juce::String usb_device_name(const Snapshot& s);
juce::String source_name(const Snapshot& s, InputSource source);
juce::String input_name(const Snapshot& s, bool with_tap);
juce::String engine_word(EngineKind kind); // "Prophet", "FM6"
// The mic or the rear inputs while a loop or MIDI track has the ADC on the other one: silent, shown IN USE.
bool source_in_use(const Snapshot& s, InputSource source);
// Record: a take of Melodee's own sound runs, so the pads play the instrument (Context::record_keys()).
bool record_keys_shown(const Snapshot& s);

// The sixteen tracks as the pads sit, pad 1 bottom left, with the track in
// hand as a strip on the right, in the picture zone: the Tracks page, and the
// screen while Pad Bank is held.
void track_grid(ui::Paint& p, const Snapshot& s);
// An engine as a glyph: a saw for the Prophet, FM's operators, a chip for SID, pads for a kit, a DIN plug for MIDI.
ui::Icon engine_icon(EngineKind kind);
// Freeze plan F3: a region's take as a wave in x, y, w, h (its level, fades and direction in it), from the takes'
// overviews (Snapshot::audio_peaks); nothing while its take's overview is not in yet.
void region_wave(ui::Paint& p, const Snapshot& s, const AudioRegion& r, float x, float y, float w, float h, juce::Colour c);

// A sound, pad or track name as names are shown (words: capitals for labels, Title Case for names): a name stored
// in capitals ("BASS II") in Title Case ("Bass II"), roman numerals and acronyms as written.
juce::String name_case(const juce::String& name);
// A name in capitals ("BEAT REPEAT") for a narrow cell: as it is when it
// fits `w` in `style`, else in title case ("Beat Repeat"), which is narrower.
juce::String cell_name(const ui::Paint& p, const juce::String& name, const ui::Paint::Text& style, float w);
// A grid of such cells shares one case: capitals when every name fits `w` in `style`, else Title Case for all of
// them, so one grid never mixes "SHUFFLE" with "Pitch Down". Then cell_name(..., capitals) for each cell.
bool cells_in_capitals(const ui::Paint& p, const juce::StringArray& names, const ui::Paint::Text& style, float w);
juce::String cell_name(const juce::String& name, bool capitals);

// Effects (pages/fx_drawing.cpp): a family as its glyph; the six-slot strip of a chain (each slot its family's
// glyph and name, the one in hand lit, empty ones dots and the next a plus), Stage's FX and FX Select's alike;
// the effect in hand under it, its name and family and what it does to sound drawn from its own values: a tail
// for space, taps for time, a wave for motion, a curve for dirt, a response for tone, the gain curve for dynamics.
ui::Icon family_icon(Family f);
// Their parts, Stage's MIDI FX's too (pages/note_fx_page.cpp): a row of slots, `sign` drawing one's glyph round its
// middle; Push and a plus for an open slot; a name with its family beside it.
struct SlotCell { juce::String name; bool bypass = false; std::function<void(float x, float y, juce::Colour ink)> sign; };
void slot_row(ui::Paint& p, const std::vector<SlotCell>& used, unsigned size, unsigned cursor, juce::Colour c, float y);
void slot_hint(ui::Paint& p, float y, float bottom);
void slot_title(ui::Paint& p, const juce::String& name, const juce::String& family, bool bypass, float y);
// And the picker's (pages/chain_page.cpp): its panel, a family in the left column, an effect in the two on the right,
// or the card's Plugins folder there, one Push away.
void picker_panel(ui::Paint& p);
void picker_family(ui::Paint& p, unsigned row, ui::Icon glyph, const juce::String& name, const juce::String& count, bool on, bool focus, juce::Colour c);
void picker_effect(ui::Paint& p, unsigned n, const juce::String& name, bool built, bool on, juce::Colour c);
void picker_plugins(ui::Paint& p, bool on, juce::Colour c);
// A card of an effect's sheet (shell/device_jobs.h): `at` its slot of `count` in use.
ui::CardItem device_card(const Snapshot& s, DeviceJob job, int entry, bool bypass, unsigned at, unsigned count);
void fx_strip(ui::Paint& p, const Chain& chain, unsigned cursor, juce::Colour c, float y);
void fx_in_hand(ui::Paint& p, const Snapshot& s, const Chain& chain, unsigned cursor, juce::Colour c, float y, float bottom);
// A plug-in in hand, a chain's or a MIDI FX's: its own strip or its skin's down to the bottom, else its name, then its
// state or its page; `sound`: its sound as it plays too (a MIDI FX has none).
void plugin_in_hand(ui::Paint& p, const Snapshot& s, unsigned entry, bool bypass, bool sound, juce::Colour c, float y, float bottom);
// Why a plug-in does not play, in a word or two: NOT INSTALLED (its file not on the card: removed), STOPPED, else on its
// page (`page`, PANEL) MISSING LIBRARY or WON'T OPEN, in a slot's line WON'T OPEN. "": it plays, or is opening.
juce::String plugin_trouble(const PluginPanel& panel, bool page);
void effect_drawing(ui::Paint& p, const EffectSlot& slot, float x, float y, float w, float h, juce::Colour c);

// The plug-in picker's slot (pages/plugins_page.cpp), GET MORE's too: what it loads into, for the header
// ("INSTRUMENT", "TRACK FX 2", "MIDI FX 1"), and the plug-in the slot holds now (null none).
juce::String plugin_target_text(const Snapshot& s);
const PluginRef* plugin_target_ref(const Snapshot& s);

// Draws soft keys, header and knob strip; the page draws the picture.
void frame(ui::Paint& p, const Snapshot& s, const ui::SoftKeys& keys, const ui::Header& header);
void frame_keys(ui::Paint& p, const Snapshot& s, const ui::SoftKeys& keys); // B1-B3 alone (Pad Bank's and 16 Levels' held keys as frame() draws them)
// A page's B1-B3 from its own row and its Shift row: the one in use, with the Shift arrow on the keys that have a Shift
// job (shell/key_marks.h shift_jobs). A page without a Shift row as it stands does not call it.
ui::SoftKeys key_rows(const Snapshot& s, ui::SoftKeys now, ui::SoftKeys shift);
// A plug-in over the cards (pages/plugin_view.cpp): its name and format, then loading, why it failed, or its row of
// parameters out of how many; Edit for a PLUGIN track, the chain pages for a plug-in effect.
void draw_plugin_view(ui::Paint& p, const Snapshot& s, unsigned entry, float top);
// A plug-in's page under B1-B3 (docs/PLUGIN_PAGES_PLAN.md, picks 3 c and 4 a): the page line, then its rows of three
// as arcs over the pots, an envelope or filter on top where the page holds one; no header, no cards. Shown while the
// plug-in is open and the pots are its own (not Knob FX's): plugin_page_shown().
bool plugin_page_shown(const Snapshot& s, unsigned entry);
void draw_plugin_page(ui::Paint& p, const Snapshot& s, unsigned entry, const ui::SoftKeys& keys);
// A plug-in's own picture (plugin/plugin_screen.h) at x, y: its page, or an effect's strip.
// plugin_screen_shown(): the page in view is a plug-in's own screen (Edit on its track, Stage's EDIT), which Melodee
// draws nothing over but its MENU, notices and questions.
bool plugin_screen_shown(const Snapshot& s, uint8_t area = 0); // area 1: an effect's strip under its chain's slots
void draw_screen_picture(ui::Paint& p, const ScreenPicture& picture, float x, float y);
// A plug-in's own page under B1-B3 (plugin_screen_shown()): its picture; one drawn for a smaller screen shown twice as
// large at the top, and under it, where it takes its knobs three at a time, which three are in hand and their cards.
void draw_plugin_screen(ui::Paint& p, const Snapshot& s);
// B1 on such a page while it is below its top (shell/screen_view.h plugin_screen_below()): BACK, up a level of it.
void plugin_up_key(ui::SoftKeys& keys, const Snapshot& s);
int screen_picture_scale(const ScreenPicture& picture); // 2 for one drawn for a smaller screen than the MPC's
// Where an effect's strip under its chain's slots (a MIDI FX's under its slots too) shows the plug-in's own picture.
juce::Rectangle<float> screen_strip_box(const ScreenPicture& picture);
// The picture drawn into `box` (its pixels kept square).
void draw_screen_picture_in(ui::Paint& p, const ScreenPicture& picture, juce::Rectangle<float> box);
// An effect plug-in in a chain (pages/fx_drawing.cpp): its page line and its sound as it plays, from x, y over w x h.
void draw_plugin_sound(ui::Paint& p, const Snapshot& s, float x, float y, float w, float h);
// An effect's skin strip (docs/PLUGIN_PAGES.md, Skins) under the chain row, at x, y (320 x 92), where it has one and
// Settings > SCREEN > Plug-in screens is on.
bool plugin_strip_shown(const Snapshot& s, unsigned entry);
void draw_plugin_strip(ui::Paint& p, const Snapshot& s, float x, float y);
juce::String plugin_name(const Snapshot& s, unsigned entry); // its own name once open, else its file's
// The rows of three of the plug-in in view: `way` rows on, held at both ends; to the first of the page after or before.
void step_plugin_rows(Context& c, unsigned entry, int way);
void step_plugin_page(Context& c, unsigned entry, int way);

// Defaults: pads play the selected track, Minus / Plus move its octave.
void play_pad(Context& c, unsigned pad, uint8_t velocity, bool down);
void octave(Context& c, int way);
void no_wheel(Context&, int);
void no_push(Context&);
void play_soft(Context& c, int key); // B1-B3 open Stage on that section (Pads, Keys)
// The pages under a soft key that steps through several (Stage's groups, the mixer's SENDS and FX, Seq's B1):
// their names into `names`, the open one's place into `at`; 0 for a key of one page or of none.
unsigned key_pages(const Snapshot& s, unsigned key, std::array<juce::String, 6>& names, unsigned& at);
ui::SoftKeys mix_keys(const Snapshot& s); // the MIX hub's row (shell/mix_hub.h): TRACKS SENDS FX, the page's lit
void mix_soft(Context& c, int key);       // and where its keys go
void seq_hub_soft(Context& c, int key); // the SEQ hub's row: B1-B3 open SCENES, ROLL, MOTION
// The SEQ hub's row (shell/key_marks.h seq_row), the page's key lit; `held`: Seq held's own, none lit. In an app that
// draws the row itself B2 is ROLL always and only the page's own key has dots.
ui::SoftKeys seq_keys(const Snapshot& s, bool held = false);

} // namespace melodee
