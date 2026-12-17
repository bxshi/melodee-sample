// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/move_screens/common.h"
#include "melodee/pages/common.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/features.h"
#include "melodee/shell/stage_map.h"
#include <algorithm>
#include <cstdio>

namespace melodee::move_screens {

namespace {
struct Named { const char* tag; const char* name; };
// Each page by PageId's order (ui_state.h).
const Named names[] {
    {"PLAY", "Stage"}, {"KEYS", "Keys"}, {"SND", "Sounds"}, {"EDIT", "Edit"}, {"ROLL", "Roll"}, {"MOTN", "Motion"},
    {"CLIP", "Clips"}, {"SONG", "Song"}, {"IN", "Input"}, {"FX", "Effects"}, {"SEND", "Sends"}, {"BUS", "Bus"},
    {"MSTR", "Master"}, {"PADS", "Pads"}, {"SMP", "Samples"}, {"TRIM", "Trim"}, {"CHOP", "Chop"}, {"REC", "Record"},
    {"PROJ", "Projects"}, {"TMPO", "Tempo"}, {"PAD", "Pad"}, {"PLAY", "Play"}, {"AMP", "Amp Env"}, {"FILT", "Filter"},
    {"FLLW", "Follow"}, {"CLD", "Cloud"}, {"PNCH", "Punch"}, {"SETP", "Settings"}, {"SYS", "System"}, {"PFX", "Pad FX"},
    {"TC", "Time Correct"}, {"STEP", "Steps"}, {"MIX", "Pad Mix"}, {"FILT", "Pad Filter"}, {"FENV", "Filter Env"},
    {"KFX", "Knob FX"}, {"COMP", "Compressor"}, {"FLEX", "Flex Beat"}, {"FADR", "Fader"}, {"MIDI", "MIDI Config"},
    {"CARD", "Card Access"}, {"TRKS", "Tracks"}, {"LPR", "Looper"}, {"PLUG", "Plug-ins"}, {"PRST", "Presets"},
    {"LAYR", "Layers"}, {"MOD", "Modulators"}, {"PRNT", "Print"}, {"SCNE", "Scenes"}, {"AUTO", "Auto Sample"},
    {"STEM", "Stems"}, {"MIX", "Mixer"}, {"PROJ", "Set Overview"}, {"WORK", "Workflow"}, {"USB", "USB Device"}, {"MORE", "Get More"},
    {"NET", "Network"},
};
static_assert(sizeof(names) / sizeof(names[0]) == size_t(PageId::Count), "a name for every page");

std::string title_case(const juce::String& text) { return name_case(text).toStdString(); }
} // namespace

PageLook page_look(const Snapshot& s) {
    const auto page = unsigned(s.ui.page) < unsigned(PageId::Count) ? s.ui.page : PageId::Stage;
    PageLook look {names[unsigned(page)].tag, names[unsigned(page)].name};
    if (page == PageId::Stage && s.track().used()) { // Stage's page in view: PRESET, AMP ENV, FX
        const auto& p = stage_page_now(s.ui, s.track(), stage_skip(s.project, s.ui, s.track()));
        if (*p.key) look.name = title_case(p.key);
    }
    return look;
}

std::string engine_tag(const Project& p, const Track& t) {
    switch (t.engine) {
    case EngineKind::None: return "----";
    case EngineKind::Sampler: return "KIT";
    case EngineKind::Keygroup: return "KEYS";
    case EngineKind::Midi: return "MIDI";
    case EngineKind::Audio: return "AUD";
    case EngineKind::Plugin: { // the plug-in by its name, as the picker named it
        const auto& ref = p.plugins[t.plugin % max_plugins];
        return ref.used() && ref.name[0] ? fit_label(ref.name, rail_w) : "PLUG";
    }
    default: return shorten(engine_info(t.engine).name, 4);
    }
}

std::string track_name(const Snapshot& s, unsigned track) {
    const auto& t = s.project.tracks[track % track_count];
    if (!t.used()) return "Empty";
    return title_case(t.name);
}

std::string pad_label(unsigned pad) {
    char label[4];
    melodee::pad_label(pad, label);
    return label;
}

std::string kit_pad_name(const Snapshot& s, unsigned pad) {
    const auto name = melodee::pad_name(s, pad % sampler_pads);
    return name.isEmpty() ? pad_label(pad) : pad_label(pad) + " " + name.toStdString();
}

std::string bpm_text(unsigned tenths) {
    char text[16];
    if (tenths % 10) std::snprintf(text, sizeof text, "%u.%u", tenths / 10, tenths % 10);
    else std::snprintf(text, sizeof text, "%u", tenths / 10);
    return text;
}

std::string number(int n) { return std::to_string(n); }

void track_rail(Screen& s, const Snapshot& snap, std::string_view top) {
    rail(s, top, number(snap.ui.track % track_count + 1), engine_tag(snap.project, snap.track()));
}

std::string card_value(const ui::KnobCard& c) {
    std::string value = c.value.toStdString(), unit = upper(c.unit.toStdString());
    if (unit.empty() || value.empty()) return value;
    if (unit == "%" || unit == "MS" || unit == "DB" || unit == "HZ" || unit == "S" || unit == "ST" || unit == "X") return value + unit;
    if (unit == "KHZ") return value + "K";
    return value;
}

namespace {
Cell cell_of(const Snapshot& s, const Binding& b) {
    Cell c;
    if (!b.bound()) return c;
    ui::KnobCard card;
    card.fill = b.fraction();
    describe_card(s, b, card);
    c.bound = true;
    c.label = card.label.toStdString();
    c.value = card_value(card);
    c.fill = card.fill;
    c.bipolar = card.bipolar;
    return c;
}
bool turned(const Snapshot& s) { return s.ui.turning >= 0 && s.now - s.ui.turned_at < touched_ms; }
bool knob_turned(const Snapshot& s) { return s.ui.knob_turned >= 0 && s.now - s.ui.knob_turned_at < touched_ms; }
bool fader_turned(const Snapshot& s) { return s.ui.fader_moved_at && s.now - s.ui.fader_moved_at < touched_ms; }
} // namespace

std::array<Cell, 8> knob_cells(const Snapshot& s) {
    std::array<Cell, 8> out;
    if (const auto play = pad_play_knobs(s.project, s.ui); play.on) { // a value a knob, no cards
        for (unsigned n = 0; n < 8; ++n) out[n] = cell_of(s, play.knobs[n]);
        if (knob_turned(s)) out[size_t(s.ui.knob_turned) % 8].turning = true;
        return out;
    }
    const auto main = page_bindings(s.project, s.ui, s.pattern, false);
    const auto shifted = page_bindings(s.project, s.ui, s.pattern, true);
    for (unsigned n = 0; n < 3; ++n) {
        out[n] = cell_of(s, main[n]);
        // A knob 4-6 whose card has no Shift job turns the card itself: its cell stays empty.
        if (shifted[n].bound() && !(shifted[n].kind == main[n].kind && shifted[n].id == main[n].id)) out[n + 3] = cell_of(s, shifted[n]);
    }
    const auto f = fader_shown(s);
    if (f.value) {
        out[6].bound = true;
        out[6].label = f.what.toStdString();
        out[6].value = card_value(f.card);
        out[6].fill = f.card.fill;
        out[6].bipolar = f.card.bipolar;
    } else if (!f.off && f.what.isNotEmpty()) {
        out[6].bound = true;
        out[6].label = "FADER";
        out[6].value = f.what.toStdString();
    }
    if (turned(s)) {
        const unsigned n = unsigned(s.ui.turning) % 3;
        const bool second = s.ui.last_pot_shift && out[n + 3].bound;
        out[second ? n + 3 : n].turning = true;
    }
    if (fader_turned(s) && out[6].bound) out[6].turning = true;
    return out;
}

Touched touched(const Snapshot& s) {
    Touched t;
    if (const auto play = pad_play_knobs(s.project, s.ui); play.on) {
        if (!knob_turned(s)) return t;
        const auto& b = play.knobs[size_t(s.ui.knob_turned) % 8];
        if (!b.bound()) return t;
        t.knob = int(s.ui.knob_turned) % 8 + 1;
        t.card.fill = b.fraction();
        describe_card(s, b, t.card);
        return t;
    }
    const bool knob = turned(s), fader = fader_turned(s);
    if (fader && (!knob || s.ui.fader_moved_at >= s.ui.turned_at)) {
        const auto f = fader_shown(s);
        if (!f.value) return t;
        t.knob = 7;
        t.card = f.card;
        t.card.label = f.what;
        return t;
    }
    if (!knob) return t;
    const unsigned n = unsigned(s.ui.turning) % 3;
    const auto b = page_bindings(s.project, s.ui, s.pattern, s.ui.last_pot_shift)[n];
    if (!b.bound()) return t;
    t.knob = int(n) + (s.ui.last_pot_shift ? 4 : 1);
    t.card.fill = b.fraction();
    describe_card(s, b, t.card);
    return t;
}

bool knob_view(Screen& s, const Snapshot& snap, std::string_view bottom) {
    const auto t = touched(snap);
    if (!t.knob) return false;
    rail(s, "KNOB", number(t.knob), bottom);
    s.fill(rail_w, 0, width - rail_w, height, false);
    const std::string value = t.card.value.toStdString(), unit = upper(t.card.unit.toStdString());
    big_value(s, body_x, 1, body_w, height - 1, upper(t.card.label.toStdString()), value.empty() ? "-" : value, unit, t.card.fill,
              t.card.bipolar);
    return true;
}

bool own_picture(Screen& s, const Snapshot& snap) {
    if (!plugin_screen_shown(snap, 0)) return false;
    const auto& picture = *snap.plugin_picture;
    if (picture.width != width || picture.height != height || picture.pixels.size() < size_t(width) * height) return false;
    s.clear();
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const uint32_t c = picture.pixels[size_t(y) * width + size_t(x)];
            if (((c >> 16) & 0xff) + ((c >> 8) & 0xff) + (c & 0xff) >= 3 * 128) s.set(x, y);
        }
    return true;
}

} // namespace melodee::move_screens
