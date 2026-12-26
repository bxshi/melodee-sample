// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Drawn over any page: the tracks while Pad Bank is held (after a second), the Sequence
// sheet while Seq is held (after a moment), Note Repeat's
// rates, the Shift + K cards while Shift is held, and the Exit sheet after a
// short press of Power; and over all of them the place bar.
#include "melodee/pages/pages.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/fader_job.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/key_marks.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/shell/lesson.h"
#include "melodee/shell/sample_mode.h"
#include "melodee/engine/arp.h"
#include "melodee/pages/common.h"
#include "melodee/pages/note_fx_page.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/note_repeat.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/seq_layer.h"
#include "melodee/shell/update.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/pattern_name.h"
#include "melodee/shell/notice.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace melodee {
using namespace ui;

namespace {
// Update sheet (shell/update.h): the new version, a progress bar with four steps, the current step and, on its
// own line, the installed version. On failure: the reason, the installed version and B1 CLOSE.
void draw_update_sheet(Paint& p, const Snapshot& s) {
    const auto phase = UpdatePhase(s.ui.update.phase);
    const bool failed = phase == UpdatePhase::Failed;
    p.fill(0, 0, zone::width, zone::height, colour::bg);
    Header h = header_of(s);
    h.playing = false; h.recording = false;
    h.left.push_back(failed ? pill(Icon::Warn, "UPDATE FAILED", colour::rec) : pill(Icon::Card, "UPDATING", colour::amber));
    header(p, h);
    const float x = 24, w = zone::width - 2 * x;
    const juce::String to(s.ui.update.version);
    juce::String title = failed ? juce::String(update_error_text(UpdateError(s.ui.update.error))) : "Melodee " + to;
    p.text(title, x, zone::picture_y + 28, w, 28, p.fit(title, plain(colour::text, type::title, Weight::SemiBold), w, type::body),
           juce::Justification::centred);
    if (failed) {
        juce::String line = juce::String("Melodee ") + melodee_version() + " is still installed.";
        p.text(line, x, zone::picture_y + 64, w, 18, p.fit(line, plain(colour::sec, type::body), w, type::floor),
               juce::Justification::centred);
        SoftKeys keys {{"CLOSE", "", ""}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
        p.fill(0, zone::soft_y, zone::width, zone::soft_h, colour::bg);
        soft_keys(p, keys);
        return;
    }
    static const char* const steps[] = {"SAVING PROJECT", "CHECKING FILE", "COPYING TO CARD", "RESTARTING"};
    unsigned step = unsigned(std::clamp(int(phase) - int(UpdatePhase::Saving), 0, 3));
    gauge(p, x, zone::picture_y + 78, w, float(step + 1) / 4.0f, colour::amber, 4);
    icon(p, Icon::Card, x, zone::picture_y + 92, 14, colour::mid);
    p.text(steps[step], x + 20, zone::picture_y + 92, w - 20, 14, caps_text(colour::sec), juce::Justification::centredLeft);
    juce::String installed = juce::String("INSTALLED ") + melodee_version();
    p.text(installed, x, zone::picture_y + 116, w, 14, p.fit(installed, caps_text(colour::mid), w, type::floor),
           juce::Justification::centredLeft);
}
} // namespace

void draw_overlays(Paint& p, const Snapshot& s) {
    if (s.ui.update.phase) { draw_update_sheet(p, s); return; } // full screen until the app restarts or B1 closes it
    if (s.ui.loading) { draw_loading_sheet(p, s); return; } // it owns the screen and the controls until it is in
    bool tracks = track_overlay_shown(s.ui); // a track move or copy
    bool sheet = s.ui.name.open() || s.ui.exit_open;
    bool seq = !tracks && seq_sheet_shown(s.ui, s.now); // Seq held a moment: the Sequence sheet
    bool sound = !tracks && !seq && sample_sheet_shown(s.ui, s.now); // Sample held a moment: the track's pads
    if (!sheet && !tracks && !seq && !sound) draw_sampler_map(p, s); // under the notice and the cards
    if (tracks && !sheet) draw_track_overlay(p, s);
    if (seq && !sheet) draw_seq_sheet(p, s);
    if (sound && !sheet) { // Pads, or Keys, over a cleared screen; the cards stay what K1-K3 turn on the page beneath
        p.fill(0, 0, zone::width, zone::height, colour::bg);
        (s.track().engine == EngineKind::Sampler ? pads_page : keys_page).draw(p, s);
    }
    if (!sheet && s.ui.ask != UiState::Ask::None) draw_ask_sheet(p, s); // B1 Cancel / B3 Do it before an erase
    if (!sheet && s.ui.ask == UiState::Ask::None && !tracks && !seq && !sound) {
        draw_fader_header(p, s);
        draw_controller_knob_header(p, s);
    }
    // 16 Levels' FILE or SET (shell/levels_keys.h), or, while it is held with Chords on, what each pad plays.
    if (!sheet && !tracks && !seq && !sound && s.ui.ask == UiState::Ask::None && !s.ui.menu) {
        if (s.ui.colour_sheet) draw_colour_sheet(p, s);
        else if (s.ui.levels_sheet) draw_levels_sheet(p, s);
        else if (levels_held_cards(s.project, s.ui) && levels_chords_on(s.track()) && (s.ui.levels_used || s.now - s.ui.levels_down >= levels_hold_ms))
            draw_levels_chords(p, s);
    }
    draw_notice(p, s); // over the fader's line: a copy in hand or what an undo did comes first
    if (!sheet && s.ui.menu && s.ui.ask == UiState::Ask::None) draw_menu(p, s); // the MENU over the page (shell/menu.h)
    else if (!sheet && s.ui.history && s.ui.ask == UiState::Ask::None) draw_history(p, s); // the undo list (shell/history_list.h)
    else if (!sheet && s.ui.options != UiState::Options::None && s.ui.ask == UiState::Ask::None) draw_options(p, s); // a device's options
    else if (!sheet && !tracks && !seq && !sound && s.ui.ask == UiState::Ask::None && !s.ui.shift && s.now - s.ui.key_list_at < key_list_ms
             && !app_look().soft_keys) draw_key_list(p, s); // an app's own key row shows a key's pages its own way (ui/app_look.h)
    if (s.ui.name.open()) draw_name_sheet(p, s);
    if (s.ui.exit_open) draw_exit_sheet(p, s);
    else if (s.ui.shift && !s.ui.shift_used && !s.ui.name.open()) draw_shift_layer(p, s);
    if (!sheet && !tracks && !seq && !sound && repeat_keys(s.project, s.ui)) draw_repeat_keys(p, s);
    if (s.ui.lesson && !s.ui.menu && s.ui.ask == UiState::Ask::None && !s.ui.name.open()) draw_lesson(p, s);
    draw_place_bar(p, s); // over everything: where the music is stays in view
}

// A lesson's step on a control with no light (shell/lesson.h): its soft key, under the key itself, or its knob
// card, over the knob, pulses.
void draw_lesson(Paint& p, const Snapshot& s) {
    const auto ring = colour::text.withAlpha((s.now / 250) % 2 ? 1.0f : 0.3f);
    if (int key = lesson_soft_key(s.ui); key >= 0) {
        const float w = zone::width / 3.0f;
        p.ring(key * w + 1.5f, zone::soft_y + 1.5f, w - 3, zone::soft_h - 3, ring, 4, 2);
    }
    if (int card = lesson_knob_card(s.ui); card >= 0) {
        const float gap = 4, w = (zone::width - 2 * zone::pad - 2 * gap) / 3.0f;
        p.ring(zone::pad + card * (w + gap) - 1, zone::knobs_y + 1, w + 2, zone::knobs_h - 4, ring, 5, 2);
    }
}

// Note Repeat on: B1-B3 are its rate, 1/8, 1/16, 1/32, and with Shift held their triplets; B1 and B3 again 1/4 and
// 1/64 (dots under them, roadmap P1).
void draw_repeat_keys(Paint& p, const Snapshot& s) {
    const unsigned now = s.track().repeat_rate;
    auto row = [&](bool shift) {
        SoftKeys keys {{}, -1, colour_of(s)};
        for (int k = 0; k < 3; ++k) {
            unsigned rate = repeat_shown(now, k, shift);
            keys.labels[size_t(k)] = arp_rate_name(rate);
            if (now == rate) keys.active = k;
            if (repeat_other(k, shift) != repeat_rate(k, shift)) { // B1 and B3 again: 1/4 and 1/64 (roadmap P1)
                keys.dots[size_t(k)] = 2; keys.dot_at[size_t(k)] = uint8_t(now != rate ? no_dot : now == repeat_other(k, shift) ? 1 : 0);
            }
        }
        return keys;
    };
    p.fill(0, zone::soft_y, zone::width, zone::soft_h, colour::bg);
    soft_keys(p, key_rows(s, row(false), row(true)));
}

void draw_shift_layer(Paint& p, const Snapshot& s) {
    // The Shift jobs are printed on the MPC: the page stays as it is, and
    // the knob strip shows the cards Shift turns (Shift + K). With none, the
    // cards stay as they are, except under an app's own cards (Purist), which
    // dim.
    if (plugin_screen_shown(s) || plugin_screen_shown(s, 1) || (fx_chain_page(s.ui.page) && plugin_strip_shown(s, s.ui.plugin_panel.entry)))
        return; // a plug-in's own screen or strip, or a skin's strip down to the bottom: nothing over it
    if (note_fx_screen_shown(s)) return; // a MIDI FX's: it shows what Shift turns
    auto cards = cards_of(s);
    bool any = false;
    for (auto& card : cards) { if (card.shift == 2) any = true; else card.state = KnobCard::State::Idle; }
    if (any) knob_strip(p, cards);
    else if (app_look().knob_strip) p.dim_zone(zone::knobs_y, zone::knobs_h);
}

// The fader moved (parity phase 8) and drives a value none of K1-K3 shows
// here (round 3, fader readout B: a card that shows it says so itself,
// cards_of): for a moment the header says what and how much, where the
// notices go. A filled chip once the fader has the value, hollow until it
// reaches it (takeover). The Fader page says it on the page.
void draw_fader_header(Paint& p, const Snapshot& s) {
    if (app_look().header) return; // an app with a header row of its own (ui/app_look.h) has no line for it there
    if (!fader_moved(s) || fader_card(s) >= 0) return;
    auto shown = fader_shown(s);
    auto c = colour_of(s);
    Header h = header_of(s);
    if (shown.off) {
        h.left.push_back(pill(Icon::Fader, juce::String::fromUTF8("OFF \xc2\xb7 SHIFT + PAD 9")));
    } else if (!shown.value) {
        h.left.push_back(pill(Icon::Fader, shown.what));
    } else {
        h.left.push_back(shown.waiting ? pill(Icon::Fader, shown.what, c) : chip(Icon::Fader, shown.what, c));
        juce::String value = shown.card.value + (shown.card.unit.isNotEmpty() ? " " + shown.card.unit : juce::String());
        h.left.push_back(label(value, shown.waiting ? colour::mid : colour::text));
    }
    h.right.push_back(tag_of(s, s.ui.track));
    p.fill(0, zone::header_y, zone::width, zone::header_h, colour::bg);
    header(p, h);
}

// An external controller turned a parameter not shown on K1-K3 (matching draw_fader_header's off-strip rule):
// flash [K#] PARAM  VALUE + a 2 px fill/bipolar gauge along the header for 1500 ms.
void draw_controller_knob_header(Paint& p, const Snapshot& s) {
    if (app_look().header) return;
    if (!controller_knob_moved(s) || controller_knob_card(s) >= 0) return;
    // Do not overwrite a newer fader header readout.
    if (fader_moved(s) && fader_card(s) < 0 &&
        (s.now - s.ui.fader_moved_at) < (s.now - s.ui.controller_knob_at)) return;

    juce::String param;
    juce::String val;
    float fill = 0.0f;
    bool bipolar = false;

    if (s.ui.controller_knob_kind == uint16_t(Binding::Kind::PluginParam)) {
        if (const auto* card = plugin_card(s.ui.plugin_panel, s.ui.controller_knob_id)) {
            param = juce::String::fromUTF8(card->name);
            val = juce::String::fromUTF8(card->text);
            fill = std::clamp(float(card->value) / float(plugin_param_max), 0.0f, 1.0f);
            bipolar = false;
        } else if (s.ui.controller_knob_label[0]) {
            param = juce::String::fromUTF8(s.ui.controller_knob_label);
            val = juce::String::fromUTF8(s.ui.controller_knob_value);
            fill = std::clamp(s.ui.controller_knob_fill, 0.0f, 1.0f);
            bipolar = s.ui.controller_knob_bipolar;
        } else {
            return;
        }
    } else if (s.ui.controller_knob_label[0]) {
        param = juce::String::fromUTF8(s.ui.controller_knob_label);
        val = juce::String::fromUTF8(s.ui.controller_knob_value);
        fill = std::clamp(s.ui.controller_knob_fill, 0.0f, 1.0f);
        bipolar = s.ui.controller_knob_bipolar;
    } else {
        const unsigned tr = s.ui.track % track_count;
        if (s.ui.controller_knob_track >= 0 && unsigned(s.ui.controller_knob_track) != tr) return;
        if (s.ui.controller_knob_pad >= 0 &&
            unsigned(s.ui.controller_knob_pad) != (s.project.tracks[tr].last_pad % sampler_pads))
            return;
        Binding b {};
        const int idx = int(s.ui.controller_knob);
        if (const auto play = pad_play_knobs(s.project, s.ui); play.on && idx >= 0 && idx < 8) {
            b = play.knobs[size_t(idx)];
        } else if (idx >= 0 && idx < 6) {
            b = page_bindings(s.project, s.ui, s.pattern, idx >= 3)[size_t(idx % 3)];
        } else if (idx == 6) {
            b = fader_job(s.project, s.ui).binding;
        }
        if (!b.bound()) return;
        if (s.ui.controller_knob_kind != 0 &&
            (uint16_t(b.kind) != s.ui.controller_knob_kind || b.id != s.ui.controller_knob_id)) {
            return;
        }
        KnobCard card;
        card.fill = b.fraction();
        describe_card(s, b, card);
        param = card.label;
        val = card.value + (card.unit.isNotEmpty() ? " " + card.unit : juce::String());
        fill = std::clamp(card.fill, 0.0f, 1.0f);
        bipolar = card.bipolar;
    }

    const unsigned tag_track = (s.ui.controller_knob_track >= 0)
                                   ? (unsigned(s.ui.controller_knob_track) % track_count)
                                   : (s.ui.track % track_count);
    auto c = ui::track_colour(tag_track);
    Header h = header_of(s);
    h.left.clear();
    juce::String tag = "K" + juce::String(int(s.ui.controller_knob) + 1);
    if (param.isNotEmpty()) tag += " " + param.toUpperCase();
    auto knob = chip(Icon::Knob, tag, c);
    knob.shorter = "K" + juce::String(int(s.ui.controller_knob) + 1);
    h.left.push_back(knob);
    if (val.isNotEmpty()) h.left.push_back(label(val, colour::text));
    auto tr = tag_of(s, tag_track);
    tr.engine = {}; tr.text = {};
    h.right.push_back(tr);
    p.fill(0, zone::header_y, zone::width, zone::header_h, colour::bg);
    header(p, h);

    // Thin fill/bipolar gauge along the bottom edge of the header.
    const float bx = zone::pad;
    const float bw = zone::width - 2 * zone::pad;
    const float by = zone::header_y + zone::header_h - 2.0f;
    p.fill(bx, by, bw, 2.0f, colour::line, 1.0f);
    if (bipolar) {
        const float mid = bx + bw * 0.5f;
        const float at = bx + bw * fill;
        p.fill(std::min(mid, at), by, std::max(2.0f, std::abs(at - mid)), 2.0f, c, 1.0f);
    } else if (fill > 0.0f) {
        p.fill(bx, by, std::max(2.0f, bw * fill), 2.0f, c, 1.0f);
    }
}

// Over the header: copying a pad (until it is done), or for a moment what
// an undo, redo, delete or copy did.
// A soft key that steps through several pages: their names under the key for a moment after a press, the open
// one lit, so a press again is not a guess (the dots under the key only count them).
void draw_key_list(Paint& p, const Snapshot& s) {
    std::array<juce::String, 6> names {};
    unsigned at = 0, key = s.ui.key_list_key % 3, n = key_pages(s, key, names, at);
    if (!n) return;
    constexpr float row = 15;
    float column = zone::width / 3.0f, w = column - 8, x = key * column + 4, y = zone::header_y + 1, h = n * row + 6;
    auto c = colour_of(s);
    p.fill(x, y, w, h, colour::raised, 4);
    p.ring(x, y, w, h, colour::dim, 4, 1);
    for (unsigned k = 0; k < n; ++k) {
        float ry = y + 3 + k * row;
        if (k == at) p.fill(x + 2, ry, w - 4, row, c, 3);
        p.text(names[k], x + 8, ry, w - 12, row, p.fit(names[k], caps_text(k == at ? colour::bg : colour::sec), w - 12, type::floor));
    }
}

void draw_notice(Paint& p, const Snapshot& s) {
    if (app_look().header) return; // an app with a header row of its own (ui/app_look.h) shows notices its own way
    // N9-A: a notice is a glyph and one to three words on one line (shell/notice.h). Copy, Move, Capture and mute mode
    // say so the same way while they last, in the track's colour.
    juce::String text;
    Icon glyph = Icon::None;
    unsigned words = 0;
    bool mode = s.ui.copying != UiState::Copying::Off;
    if (!mode && s.ui.captured_at && s.now - s.ui.captured_at < 3000) { // Capture (capture C): what landed, and the undo keys
        p.fill(0, zone::header_y, zone::width, zone::header_h, colour::bg);
        Header h = header_of(s);
        h.left.push_back(chip(Icon::Check, juce::String(pattern_name(s.ui.captured_pattern)), colour_of(s)));
        if (s.ui.captured_tracks > 1) h.left.push_back(pill("+" + juce::String(s.ui.captured_tracks - 1), colour::text)); // roadmap P5: other tracks too
        h.left.push_back(pill(Icon::Undo, juce::String::fromUTF8("SHIFT \xe2\x88\x92")));
        h.right.push_back(tag_of(s, s.ui.track));
        header(p, h);
        return;
    }
    // Copy and Move: what is picked first, then where it goes.
    auto picking = [&](Icon g, const char* what, const juce::String& from) {
        glyph = g;
        text = s.ui.copy_from < 0 ? juce::String("Pick ") + what : from + juce::String::fromUTF8(" \xc2\xb7 pick");
    };
    const unsigned from = unsigned(std::max<int>(s.ui.copy_from, 0));
    if (s.ui.scene_capture && s.ui.page == PageId::Scenes) {
        glyph = Icon::Pads; text = "Capture to scene"; // Scenes' Shift + B2: a pad takes what plays
        mode = true;
    } else if (s.ui.copying == UiState::Copying::Pads) {
        char label[4]; pad_label(from, label);
        picking(Icon::Copy, "pad", label);
    } else if (s.ui.copying == UiState::Copying::Patterns) {
        picking(Icon::Copy, "clip", pattern_name(from));
    } else if (s.ui.copying == UiState::Copying::Scenes) {
        picking(Icon::Copy, "scene", "Scene " + juce::String(from + 1));
    } else if (s.ui.copying == UiState::Copying::Tracks) {
        picking(s.ui.moving ? Icon::Swap : Icon::Copy, "track", "T" + juce::String(from + 1));
    } else if (s.ui.copying == UiState::Copying::Keys) {
        picking(Icon::Copy, "key", key_label(s.track(), from));
    } else if (s.ui.copying == UiState::Copying::Steps) {
        picking(Icon::Copy, "step", "Step " + juce::String(from + 1));
    } else if (s.ui.notice[0] && s.ui.notice_undo != UiState::NoticeUndo::None && s.now - s.ui.notice_at < 3000) {
        // D1-A: what an erase or change took (an erase with the bin glyph), and the undo keys, as Capture shows them.
        p.fill(0, zone::header_y, zone::width, zone::header_h, colour::bg);
        Header h = header_of(s);
        h.left.clear(); // the header has room for two: what went and the undo keys
        const auto gone = juce::String::fromUTF8(s.ui.notice).toUpperCase();
        const Icon said_glyph = s.ui.notice_icon != Icon::None ? s.ui.notice_icon
                              : s.ui.notice_undo == UiState::NoticeUndo::Erased ? Icon::Trash : Icon::Check;
        h.left.push_back(chip(said_glyph, gone, colour::text));
        auto keys = pill(Icon::Undo, juce::String::fromUTF8("SHIFT \xe2\x88\x92"));
        keys.spare = true; // a long name (a plug-in's) keeps its room: the keys give way rather than run under the tag
        h.left.push_back(keys);
        auto tag = tag_of(s, s.ui.track);
        tag.engine = {}; tag.text = {};
        h.right.push_back(tag);
        if (s.ui.notice_words > notice_words_max)
            report_text_issue({gone, type::floor, float(s.ui.notice_words), float(notice_words_max), "notice over three words"});
        header(p, h);
        return;
    } else if (s.ui.notice[0] && s.now - s.ui.notice_at < 1500) {
        text = juce::String::fromUTF8(s.ui.notice); // notices may hold an en dash or a middle dot
        glyph = s.ui.notice_icon;
        words = s.ui.notice_words;
    } else if (s.ui.mute_mode() && !tracks_on_pads(s.ui)) { // mute mode: what the pads mute here
        const auto& t = s.track();
        bool kit = mute_on_kit(s.ui, t.engine == EngineKind::Sampler && !t.levels && pad_job(s.ui) == play_pad);
        glyph = Icon::SpeakerOff;
        text = kit ? "Mute pads" : mute_on_others(s.ui) ? "Mute submixes, buses" : "Mute tracks";
        mode = true; // in the track's colour, as a mode
    } else {
        return;
    }
    p.fill(0, zone::header_y, zone::width, zone::header_h, colour::bg);
    Header h = header_of(s);
    // The header shows two chips: the first state chip and the notice. The state chip is left out when the notice
    // needs its room; the notice itself always fits one line (the preview's text audit reports one that does not).
    if (h.left.size() > 1) h.left.erase(h.left.begin() + 1, h.left.end());
    for (auto& it : h.left) it.spare = true;
    const auto upper = text.toUpperCase();
    if (!words) words = notice_words(text.toStdString());
    h.left.push_back(chip(glyph, upper, mode ? colour_of(s) : colour::text));
    if (words > notice_words_max) report_text_issue({upper, type::floor, float(words), float(notice_words_max), "notice over three words"});
    auto tag = tag_of(s, s.ui.track);
    tag.engine = {}; tag.text = {}; // its number alone: notices one after another (a run of program changes, each
    h.right.push_back(tag);         // name its own width) never move it
    header(p, h);
}

// A project loading (Context::send_reload): its name, a bar of what is in, a row for its samples and one for its
// instruments' files with how many of each are in, and the name of the one being read.
void draw_loading_sheet(Paint& p, const Snapshot& s) {
    p.fill(0, 0, zone::width, zone::height, colour::bg); // the knob strip too: K1-K3 set nothing while it loads
    Header h = header_of(s);
    h.playing = false; h.recording = false;
    h.left.push_back(pill(Icon::File, "LOADING", colour::amber));
    header(p, h);
    const float x = 24, w = zone::width - 2 * x;
    juce::String name = juce::String::fromUTF8(s.project.name, int(strnlen(s.project.name, sizeof s.project.name)));
    if (name.isEmpty()) name = "NEW PROJECT";
    auto title = p.fit(name, plain(colour::text, type::title, Weight::SemiBold), w, type::body);
    p.text(name, x, zone::picture_y + 8, w, 28, title, juce::Justification::centred);
    const unsigned total = s.ui.loading_total;
    gauge(p, x, zone::picture_y + 46, w, total ? float(s.ui.loading_bar) / 1000.0f : 0.0f, colour::amber, 6);
    float y = zone::picture_y + 64;
    auto row = [&](Icon glyph, const char* label, unsigned in, unsigned of) {
        if (!of) return;
        const bool done = in >= of;
        icon(p, done ? Icon::Check : glyph, x, y + 2, 14, done ? colour::play : colour::mid);
        p.text(label, x + 22, y, w - 22, 18, caps_text(colour::sec));
        p.text(juce::String(std::min(in, of)) + " / " + juce::String(of), x, y, w, 18, caps_text(done ? colour::play : colour::text),
               juce::Justification::centredRight);
        y += 20;
    };
    row(Icon::Wav, "SAMPLES", s.ui.loading_samples_in, s.ui.loading_samples);
    row(Icon::Keyboard, "INSTRUMENT FILES", s.ui.loading_files_in, s.ui.loading_files);
    // The one being read now, by its name in the project.
    if (s.ui.loading_slot >= 0 && s.ui.loading_left) {
        const auto& ref = s.project.samples[unsigned(s.ui.loading_slot) % sample_slots];
        juce::String reading = juce::String::fromUTF8(ref.name, int(strnlen(ref.name, sizeof ref.name))).toUpperCase();
        if (reading.isNotEmpty()) p.text(reading, x, y + 6, w, 14, p.fit(reading, caps_text(colour::mid), w, type::floor), juce::Justification::centred);
    }
}

void draw_exit_sheet(Paint& p, const Snapshot& s) {
    p.fill(0, 0, zone::width, zone::knobs_y, colour::bg);
    p.dim_zone(zone::knobs_y, zone::knobs_h);
    // Soft keys: STAY under B1, POWER OFF under B2, the MPC app under B3; a tile under each says it again. The wheel
    // moves the highlight from tile to tile (STAY first), Push presses that key.
    SoftKeys keys {{"STAY", "POWER OFF", "MPC APP"}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    keys.bright = uint8_t(1u << (s.ui.exit_off ? 1 : s.ui.exit_pick % 3));
    keys.glyphs = {Icon::None, Icon::Power, Icon::Mpc};
    soft_keys(p, keys);

    // The header says what happens to the project: saved (a check), or no card to save it on.
    bool card = !s.projects.root.empty();
    bool lost = card && (!s.ui.settings.autosave || s.ui.exit_unsaved) && s.dirty; // Autosave Off (issue 18), or its save refused (task 8F): leaving does not save
    Header h = header_of(s);
    h.playing = false; h.recording = false;
    if (!card) h.left.push_back(pill(Icon::Card, "NO CARD", colour::amber));
    else if (lost) h.left.push_back(pill(Icon::Rec, "UNSAVED", colour::amber));
    else if (s.ui.exit_off && !s.ui.exit_saved) h.left.push_back(pill(Icon::Rec, "SAVING", colour::amber));
    else if (!s.ui.exit_off && s.dirty) h.left.push_back(pill(Icon::Rec, "UNSAVED", colour::amber)); // as Project says it: OFF and MPC APP save it first
    else h.left.push_back(pill(Icon::Check, s.project_path.empty() ? "SAVED AS NEW" : "SAVED", colour::play));
    h.right.push_back(label(s.project.name));
    header(p, h);
    if (s.ui.exit_off) { // POWER OFF chosen: the save on its way, then the MPC goes dark
        key_tiles(p, {KeyTile {}, word_tile(Icon::Power, s.ui.exit_saved || !card || !s.ui.settings.autosave ? "TURNING OFF" : "SAVING", true), KeyTile {}});
        return;
    }
    unsigned pick = s.ui.exit_pick % 3; // the wheel's tile, raised; Push presses its key
    if (lost) { key_tiles(p, {word_tile(Icon::Back, "STAY", pick == 0), word_sub_tile(Icon::Power, "POWER OFF", "DISCARDS", pick == 1),
                              word_sub_tile(Icon::Mpc, "MPC APP", "DISCARDS", pick == 2)}); return; }
    key_tiles(p, {word_tile(Icon::Back, "STAY", pick == 0), word_tile(Icon::Power, "POWER OFF", pick == 1), word_tile(Icon::Mpc, "MPC APP", pick == 2)});
}

} // namespace melodee
