// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The overlays over a page on the Move, as the MPC's draw_overlays() (pages/overlays.cpp) picks them: the update and
// the loading sheets own the screen; the sixteen tracks, a question, TRACK COLOUR or 16 Levels' sheets over the page;
// a notice along the foot; the MENU, the undo list or a device's options; the Name sheet and the power sheet last.
// Shift held shows nothing more (Kerem), and the MPC's soft-key lists, lessons and place bar have no place here.
#include "melodee/move_screens/common.h"
#include "melodee/move_screens/move_screens.h"
#include "melodee/pages/ask_words.h"
#include "melodee/pages/common.h"
#include "melodee/shell/history_list.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/levels_keys.h"
#include "melodee/shell/menu.h"
#include "melodee/shell/mute_mode.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/track_colours.h"
#include "melodee/shell/update.h"
#include "melodee/ui/shades.h"
#include "melodee/shell/pattern_name.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace melodee::move_screens {

namespace {

std::string text_of(const juce::String& s) { return s.toStdString(); }

// The two answers along the foot, the one the wheel is on inverted (Push gives it, Back the first).
void choices(Screen& s, std::string_view no, std::string_view yes, bool on_yes) {
    const int w = body_w / 2;
    for (int n = 0; n < 2; ++n) {
        const int x = body_x + n * w;
        const bool picked = (n == 1) == on_yes;
        if (picked) s.fill(x, detail_y - 2, w - 1, 10);
        s.label(x + 1, detail_y, w - 3, n ? yes : no, Align::Centre, !picked);
    }
}

void update_sheet(Screen& s, const Snapshot& snap) {
    const auto phase = UpdatePhase(snap.ui.update.phase);
    rail(s, "UPDT", {}, "CARD");
    if (phase == UpdatePhase::Failed) {
        title(s, "Update failed");
        paragraph(s, body_x + 1, 12, body_w - 2, update_error_text(UpdateError(snap.ui.update.error)), 3);
        detail(s, std::string("Still ") + melodee_version(), "BACK");
        return;
    }
    title(s, std::string("Melodee ") + snap.ui.update.version);
    static const char* const steps[] {"Saving project", "Checking file", "Copying to card", "Restarting"};
    const unsigned step = unsigned(std::clamp(int(phase) - int(UpdatePhase::Saving), 0, 3));
    gauge(s, body_x + 1, 20, body_w - 2, 6, float(step + 1) / 4.0f);
    s.label(body_x + 1, 32, body_w - 2, steps[step]);
    detail(s, std::string("Now ") + melodee_version());
}

void loading_sheet(Screen& s, const Snapshot& snap) {
    rail(s, "LOAD", {}, "PROJ");
    std::string name(snap.project.name, strnlen(snap.project.name, sizeof snap.project.name));
    title(s, name.empty() ? "New project" : name);
    const unsigned total = snap.ui.loading_total;
    gauge(s, body_x + 1, 13, body_w - 2, 6, total ? float(snap.ui.loading_bar) / 1000.0f : 0.0f);
    int y = 24;
    auto row = [&](const char* label, unsigned in, unsigned of) {
        if (!of) return;
        s.label(body_x + 1, y, 60, label);
        s.label(body_x + 60, y, body_w - 61, number(int(std::min(in, of))) + "/" + number(int(of)), Align::Right);
        y += 10;
    };
    row("SAMPLES", snap.ui.loading_samples_in, snap.ui.loading_samples);
    row("FILES", snap.ui.loading_files_in, snap.ui.loading_files);
    if (snap.ui.loading_slot >= 0 && snap.ui.loading_left) {
        const auto& ref = snap.project.samples[unsigned(snap.ui.loading_slot) % sample_slots];
        detail(s, std::string(ref.name, strnlen(ref.name, sizeof ref.name)));
    }
}

// The sixteen tracks as the pads sit (pad 1 bottom left), the selected one inverted; while a move or a copy picks,
// the one it is from framed.
void track_overlay(Screen& s, const Snapshot& snap) {
    const bool picking = snap.ui.copying == UiState::Copying::Tracks;
    const unsigned selected = snap.ui.track % track_count;
    rail(s, picking ? (snap.ui.moving ? "MOVE" : "COPY") : "TRKS", number(int(selected) + 1), "/16");
    s.fill(rail_w, 0, width - rail_w, height, false);
    constexpr int cw = 25, ch = 12;
    for (unsigned t = 0; t < track_count; ++t) {
        const int row = 3 - int(t) / 4, col = int(t) % 4;
        const int x = body_x + col * (cw + 1), y = row * (ch + 1);
        const auto& track = snap.project.tracks[t];
        const bool on = t == selected;
        if (on) s.fill(x, y, cw, ch);
        else if (picking && int(t) == snap.ui.copy_from) s.frame(x, y, cw, ch);
        else if (track.used()) { s.hline(x, y + ch - 1, cw); }
        const std::string word = track.used() ? engine_tag(snap.project, track) : number(int(t) + 1);
        s.label(x, y + 3, cw, word, Align::Centre, !on);
    }
    detail(s, number(int(selected) + 1) + " " + track_name(snap, selected));
}

void ask_sheet(Screen& s, const Snapshot& snap) {
    AskWords words;
    if (!ask_words(snap, words)) return;
    s.clear();
    const std::string chip = text_of(words.sheet.chip), name = text_of(words.sheet.name);
    rail(s, "ASK", {}, chip.size() <= 4 ? chip : "");
    const int asked = paragraph(s, body_x + 1, 0, body_w - 1, text_of(words.sheet.title), 2);
    s.hline(body_x, asked * 9, body_w);
    // What goes and whether undo brings it back, as many lines as there is room for over the answers.
    std::string said;
    for (const auto& line : words.sheet.lines)
        if (line.isNotEmpty()) said += (said.empty() ? "" : " ") + text_of(line);
    const int top = asked * 9 + 3;
    paragraph(s, body_x + 1, top, body_w - 1, said, (detail_y - 2 - top) / 9);
    choices(s, upper(text_of(words.cancel)), upper(text_of(words.verb)), snap.ui.ask_pick == 2);
}

void colour_sheet(Screen& s, const Snapshot& snap) {
    const bool seq = snap.ui.colour_seq;
    const int slot = colour_sheet_slot(snap.project, snap.ui);
    rail(s, "CLR", seq ? "S" + number(snap.ui.colour_scene % pattern_count + 1) : number(snap.ui.colour_track % track_count + 1), seq ? "SCN" : "TRK");
    s.fill(rail_w, 0, width - rail_w, height, false);
    title(s, seq ? "Scene colour" : "Track colour");
    // The sixteen as the pads sit, the one picked inverted with a frame round it; the name beside them.
    constexpr int cell = 9;
    for (unsigned k = 0; k < 16; ++k) {
        const int row = 3 - int(k) / 4, col = int(k) % 4, x = body_x + 1 + col * (cell + 2), y = 12 + row * (cell + 2);
        if (int(k) == slot) { s.fill(x, y, cell, cell); s.frame(x - 1, y - 1, cell + 2, cell + 2); }
        else s.frame(x + 2, y + 2, cell - 4, cell - 4);
    }
    const int tx = body_x + 48, tw = width - tx;
    s.name(tx, 22, tw, slot >= 0 ? ui::track_colour_names[unsigned(slot) % 16] : "No colour");
    if (!seq) s.label(tx, 33, tw, snap.project.tracks[snap.ui.colour_track % track_count].colour ? "PICKED" : "DEFAULT");
    detail(s, "", "PUSH DONE");
}

void levels_sheet(Screen& s, const Snapshot& snap) {
    rail(s, "CHRD", number(snap.ui.track % track_count + 1), engine_tag(snap.project, snap.track()));
    s.fill(rail_w, 0, width - rail_w, height, false);
    if (snap.ui.levels_sheet == levels_sheet_files) {
        const std::string where = snap.ui.prog_folder_name[0] ? std::string(snap.ui.prog_folder_name) : "Files";
        title(s, where, number(int(snap.ui.prog_cursor) + 1) + "/" + number(int(snap.ui.prog_view_count)));
        std::vector<Row> rows;
        int cursor = 0;
        for (unsigned k = 0; k < snap.ui.prog_rows_count; ++k) {
            const unsigned at = snap.ui.prog_rows_first + k;
            Row r;
            r.text = snap.ui.prog_rows[k].data();
            r.folder = (snap.ui.prog_rows_folders >> k) & 1;
            r.mark = int(at) == snap.ui.prog_view_own;
            if (at == snap.ui.prog_cursor) cursor = int(k);
            rows.push_back(r);
        }
        list(s, body_x, 10, body_w, 45, rows, cursor);
        return;
    }
    if (snap.ui.levels_sheet == levels_sheet_pad) {
        title(s, "Set: tap a pad");
        paragraph(s, body_x + 1, 14, body_w - 2, "The chord goes on the pad you tap.", 3);
        return;
    }
    const unsigned index = snap.ui.chord_index % prog_chords;
    const auto name = prog_pad_name(snap.track(), index);
    title(s, "Pad " + number(int(index % 16) + 1));
    const std::string chord = name.chord + (name.bass.empty() ? "" : "/" + name.bass);
    if (!chord.empty()) s.text(body_x + 1, 16, chord, Face::Regular, text_width(chord, Face::Regular, 2) <= body_w - 2 ? 2 : 1);
    detail(s, "", "PUSH DONE");
}

// What waits on the foot: a copy or a move picking, a notice, what a capture made, mute mode's.
void notice_line(Screen& s, const Snapshot& snap) {
    std::string text;
    const auto& ui = snap.ui;
    if (ui.copying == UiState::Copying::Off && ui.captured_at && snap.now - ui.captured_at < 3000) {
        text = "Captured " + pattern_name(unsigned(ui.captured_pattern)) + (ui.captured_tracks > 1 ? " +" + number(ui.captured_tracks - 1) : "");
    } else if (ui.scene_capture && ui.page == PageId::Scenes) {
        text = "Capture: pick a scene";
    } else if (ui.copying == UiState::Copying::Pads) {
        text = ui.copy_from < 0 ? "Copy: pick a pad" : "Copy " + pad_label(unsigned(ui.copy_from)) + ": pick where";
    } else if (ui.copying == UiState::Copying::Patterns) {
        text = ui.copy_from < 0 ? "Copy: pick a clip" : "Copy " + pattern_name(unsigned(ui.copy_from)) + ": pick where";
    } else if (ui.copying == UiState::Copying::Scenes) {
        text = ui.copy_from < 0 ? "Copy: pick a scene" : "Copy scene " + number(ui.copy_from + 1) + ": pick where";
    } else if (ui.copying == UiState::Copying::Tracks) {
        return; // the tracks' own sheet says it
    } else if (ui.copying == UiState::Copying::Keys) {
        text = ui.copy_from < 0 ? "Copy: pick a key" : std::string("Copy ") + key_label(snap.track(), ui.copy_from) + ": pick where";
    } else if (ui.copying == UiState::Copying::Steps) {
        text = ui.copy_from < 0 ? "Copy: pick a step" : "Copy step " + number(ui.copy_from + 1) + ": pick where";
    } else if (ui.notice[0] && snap.now - ui.notice_at < 1500) {
        text = ui.notice;
    } else if (ui.mute_mode() && !tracks_on_pads(ui)) {
        const auto& t = snap.track();
        const bool kit = mute_on_kit(ui, t.engine == EngineKind::Sampler && !t.levels && pad_job(ui) == play_pad);
        text = kit ? "Mute: pads" : mute_on_others(ui) ? "Mute: submixes, buses" : "Mute: tracks";
    } else {
        return;
    }
    s.fill(0, height - 11, width, 11);
    s.name(2, height - 9, width - 4, text, Align::Left, false);
}

void menu_sheet(Screen& s, const Snapshot& snap) {
    s.clear();
    if (snap.ui.menu == 1) { // HERE: the page's jobs
        std::array<MenuItem, menu_here_max> items {};
        const unsigned count = menu_here(snap.project, snap.ui, items);
        rail(s, "MENU", {}, "HERE");
        std::vector<Row> rows;
        for (unsigned n = 0; n < count; ++n) rows.push_back({items[n].name, {}, false, false, false});
        title(s, menu_page_name(snap.ui.page));
        list(s, body_x, 10, body_w, 45, rows, int(snap.ui.menu_row));
        return;
    }
    // GO: the sixteen places, pad 1's first, the wheel's tile in hand.
    rail(s, "MENU", number(int(snap.ui.menu_tile % 16) + 1), "GO");
    const auto& places = menu_places();
    std::vector<Row> rows;
    int cursor = 0;
    for (unsigned k = 0; k < 16; ++k) {
        if (!*places[k].name) continue; // a pad with no place
        if (k == snap.ui.menu_tile % 16) cursor = int(rows.size());
        rows.push_back({places[k].name, number(int(k) + 1), false, false, false});
    }
    title(s, "Go to");
    list(s, body_x, 10, body_w, 45, rows, cursor);
}

void undo_list(Screen& s, const Snapshot& snap) {
    const unsigned redos = snap.history_redos, kept = unsigned(snap.history.size()) - std::min<unsigned>(redos, unsigned(snap.history.size()));
    const unsigned count = history_rows(redos, kept), cursor = std::min<unsigned>(snap.ui.history_row, count - 1);
    const int step = history_step(cursor, redos);
    s.clear();
    rail(s, "UNDO", step ? number(std::abs(step)) : "", number(int(redos + kept)) + " ST");
    constexpr int row_h = 9, visible = 6;
    const int first = std::clamp(int(cursor) - visible / 2, 0, std::max(0, int(count) - visible));
    for (int n = 0; n < visible && first + n < int(count); ++n) {
        const unsigned at = unsigned(first + n);
        const int y = n * row_h;
        const bool on = at == cursor;
        if (on) s.fill(body_x, y, body_w - 3, row_h);
        std::string left, right;
        if (at < snap.history.size()) {
            const auto& e = snap.history[at];
            left = number(int(e.track) + 1) + " " + e.what;
            right = history_age(snap.now, e.at);
        } else {
            left = "Start";
        }
        if (at == history_now(redos)) right = "NOW";
        const int rw = right.empty() ? 0 : text_width(right, Face::Narrow);
        if (rw) s.label(width - 4 - rw, y + 1, rw, right, Align::Right, !on);
        s.name(body_x + 2, y + 1, body_w - 8 - (rw ? rw + 3 : 0), left, Align::Left, !on);
        if (history_row_dim(at, cursor) && !on) s.hline(body_x + 2, y + 4, std::min(text_width(left), body_w - 8 - (rw ? rw + 3 : 0))); // struck: undone there
    }
    if (int(count) > visible) {
        const int track = visible * row_h, thumb = std::max(3, track * visible / int(count));
        s.fill(width - 1, (track - thumb) * first / std::max(1, int(count) - visible), 1, thumb);
    }
    if (step < 0) detail(s, "PUSH: UNDO " + number(-step), "BACK");
    else if (step > 0) detail(s, "PUSH: REDO " + number(step), "BACK");
    else detail(s, "Now", "BACK");
}

void options_sheet(Screen& s, const Snapshot& snap) {
    const auto rows = option_rows(snap.project, snap.ui, &snap.pattern);
    const auto which = snap.ui.options;
    using O = UiState::Options;
    const unsigned track = (which == O::Track ? snap.ui.options_track : snap.ui.track) % track_count;
    s.clear();
    const char* tag = which == O::Punch ? "PFX" : which == O::Slice ? "SLC" : which == O::Sample ? "PAD" : which == O::Device ? "DEV"
                    : which == O::KnobFx ? "KFX" : which == O::MixPages ? "MIX" : which == O::Track ? "TRK" : which == O::Clip ? "CLIP"
                    : which == O::Song ? "SONG" : "OPT";
    rail(s, tag, number(int(track) + 1), engine_tag(snap.project, snap.project.tracks[track]));
    title(s, options_title(which));
    std::vector<Row> list_rows;
    for (unsigned n = 0; n < rows.count; ++n) {
        Row r;
        const std::string& name = rows.names[n];
        // "QUANTIZE 1/16": a setting's value flush right.
        if (const unsigned at = rows.value_at[n]) { r.text = name.substr(0, at - 1); r.right = name.substr(at); }
        else r.text = name;
        list_rows.push_back(r);
    }
    list(s, body_x, 10, body_w, 45, list_rows, int(snap.ui.options_row));
    if (snap.ui.options_turning) detail(s, "TURN WHEEL", "PUSH OK");
    else detail(s, "", "PUSH DO");
}

void exit_sheet(Screen& s, const Snapshot& snap) {
    s.clear();
    const bool card = !snap.projects.root.empty();
    const bool lost = card && (!snap.ui.settings.autosave || snap.ui.exit_unsaved) && snap.dirty; // or its save refused (task 8F)
    rail(s, "PWR", {}, card ? (lost || snap.dirty ? "EDIT" : "SAVD") : "CARD");
    const std::string state = !card ? "No card" : lost ? "Unsaved: leaving discards it" : snap.ui.exit_off && !snap.ui.exit_saved ? "Saving"
                            : !snap.ui.exit_off && snap.dirty ? "Unsaved: saved first" : "Saved";
    title(s, snap.ui.exit_asked ? std::string("Shut down?") : std::string(snap.project.name[0] ? snap.project.name : "New project"));
    s.name(body_x + 1, 11, body_w - 1, state);
    if (snap.ui.exit_off) {
        s.label(body_x, 28, body_w, snap.ui.exit_saved || !card || !snap.ui.settings.autosave ? "TURNING OFF" : "SAVING", Align::Centre);
        return;
    }
    std::vector<Row> rows {{"Stay", {}, false, false, false}, {"Power off", {}, false, false, false}, {"Leave Melodee", {}, false, false, false}};
    list(s, body_x, 22, body_w, 27, rows, int(snap.ui.exit_pick % 3));
    if (snap.ui.exit_asked) detail(s, "BACK STAY", "PUSH");
    else detail(s, "", "PUSH");
}

// The Name sheet on the Move (NameEntry's typing strip): the name with its cursor, how much of its room it takes, and
// the strip the wheel walks (the characters, SPACE, DEL, OK) with the one in hand large in the middle.
void name_sheet(Screen& s, const Snapshot& snap) {
    const auto& e = snap.ui.name;
    s.clear();
    rail(s, "NAME", e.caps_only || e.letter_case == LetterCase::Capitals ? "AB" : e.letter_case == LetterCase::Small ? "ab" : "Ab", number(int(e.length)) + "/" + number(int(e.limit)));
    std::string what;
    switch (e.target) {
    case NameTarget::ProjectSave: what = "Save project as"; break;
    case NameTarget::ProjectSaveAs: what = "Save as new"; break;
    case NameTarget::ProjectRename: what = "Rename project"; break;
    case NameTarget::Marker: what = "Marker, bar " + number(int(snap.ui.song_cursor) + 1); break;
    case NameTarget::Sound: what = "Save sound"; break;
    case NameTarget::Sample: what = "Save sample"; break;
    case NameTarget::SampleAs: what = "Save sample as"; break;
    case NameTarget::Bank: what = std::string("Save bank ") + char('A' + snap.track().bank % sampler_banks); break;
    case NameTarget::Mixdown: what = "Export as"; break;
    case NameTarget::Scene: what = "Scene " + number(int(snap.project.scene % pattern_count) + 1); break;
    case NameTarget::Track: what = "Track " + number(snap.ui.track % track_count + 1); break;
    case NameTarget::ProjectFolder: what = "New folder"; break;
    case NameTarget::ProjectFind: what = "Find project"; break;
    case NameTarget::Kit: what = "Save kit"; break;
    case NameTarget::Plugin: what = e.title[0] ? e.title : "Name"; break;
    case NameTarget::None: break;
    }
    title(s, what);
    // The name, its end in view, the cursor a bar after the character it follows.
    const std::string text(e.text, e.length);
    const int field = body_w - 3;
    const int cursor_x = text_width(text.substr(0, e.cursor)) + (e.cursor ? 1 : 0);
    const int shift = std::max(0, cursor_x - field + 2);
    {
        Screen::Clip clip(s, body_x + 1, 10, field, 10);
        s.text(body_x + 1 - shift, 11, text);
        s.vline(body_x + 1 - shift + cursor_x, 10, 9);
    }
    s.dotted_h(body_x + 1, 21, field);
    s.hline(body_x + 1, 21, std::max(1, field * int(e.length) / std::max(1, int(e.limit))));
    // The strip: seven keys, the wheel's in the middle, large and inverted.
    constexpr int keys = 7, cell = 14, top = 25, tall = 22;
    const int left = body_x + (body_w - keys * cell) / 2;
    for (int n = 0; n < keys; ++n) {
        const int at = (int(e.strip) + n - keys / 2 + int(NameEntry::strip_count) * 4) % int(NameEntry::strip_count);
        const int x = left + n * cell;
        const bool on = n == keys / 2;
        if (on) s.fill(x, top, cell - 1, tall);
        std::string key;
        if (at < int(NameEntry::strip_chars)) {
            char c = NameEntry::charset[at + 1];
            if (e.letter_case != LetterCase::Small && !e.digits && c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
            key = std::string(1, c);
        } else {
            key = at == int(NameEntry::strip_chars) ? "SPC" : at == int(NameEntry::strip_chars) + 1 ? "DEL" : "OK";
        }
        const int mid = x + (cell - 1) / 2;
        if (key == "SPC") { // a space: an open bracket along the foot
            s.hline(mid - 4, top + 14, 9, !on); s.vline(mid - 4, top + 12, 2, !on); s.vline(mid + 4, top + 12, 2, !on);
        } else if (key == "DEL") { // a backspace: an arrow left
            sign(s, mid - 2, top + 7, Sign::Left, !on);
        } else if (key.size() == 1 && on) {
            s.text(x + (cell - 1 - text_width(key, Face::Regular, 2)) / 2, top + 4, key, Face::Regular, 2, false);
        } else {
            s.label(x, top + 8, cell - 1, key, Align::Centre, !on);
        }
    }
    detail(s, "PUSH TYPE", "BACK");
}

// The Volume knob touched, or turned or let go a moment ago (the Move's own shows its meter as it turns).
bool main_meter_shown(const Snapshot& snap) {
    return snap.ui.volume_touched || (snap.ui.volume_shown_at && snap.now - snap.ui.volume_shown_at < touched_ms);
}

// The main meter, as the Move's own: what goes out after the main volume, left and right, its peak in dB large,
// marks at -24, -12, -6, -3 and 0 dB, and the volume along the foot.
void main_meter(Screen& s, const Snapshot& snap) {
    const auto& out = snap.strips[master_chain];
    const float sides[2] {out.left * snap.main_volume, out.right * snap.main_volume};
    const float loudest = std::max(sides[0], sides[1]);
    auto fraction = [](float peak) { return peak <= 1e-5f ? 0.0f : std::clamp((20.0f * std::log10(peak) + 30.0f) / 30.0f, 0.0f, 1.0f); };
    rail(s, "OUT", {}, "DB");
    char text[16];
    if (loudest <= 1e-5f) std::snprintf(text, sizeof text, "-INF");
    else std::snprintf(text, sizeof text, "%.1f", double(20.0f * std::log10(loudest)));
    s.label(body_x, 2, body_w, text, Align::Centre, true, 2);
    const int w = body_w - 4;
    meter(s, body_x + 2, 22, w, 16, fraction(sides[0]), fraction(sides[1]));
    for (int db : {-24, -12, -6, -3, 0}) s.vline(body_x + 2 + (w - 1) * (db + 30) / 30, 39, 2);
    // The knob's place, 0-100, as the volume's square taper (surface/controls.h) puts it.
    const int place = int(std::lround(std::sqrt(std::max(snap.main_volume, 0.0f)) * 100.0f));
    detail(s, "Volume", number(place));
}

} // namespace

void draw_overlays(Screen& s, const Snapshot& snap) {
    const auto& ui = snap.ui;
    if (ui.update.phase) { s.clear(); update_sheet(s, snap); return; }
    if (ui.loading) { s.clear(); loading_sheet(s, snap); return; }
    const bool tracks = track_overlay_shown(ui);
    const bool sheet = ui.name.open() || ui.exit_open;
    const bool asked = ui.ask != UiState::Ask::None;
    if (!sheet && !asked && main_meter_shown(snap)) { // over the page and its sheets, as the Move's own
        s.clear();
        main_meter(s, snap);
        return;
    }
    if (tracks && !sheet) track_overlay(s, snap);
    if (!sheet && asked) ask_sheet(s, snap);
    if (!sheet && !tracks && !asked && !ui.menu) {
        if (ui.colour_sheet) colour_sheet(s, snap);
        else if (ui.levels_sheet) levels_sheet(s, snap);
    }
    if (!sheet && !asked) notice_line(s, snap);
    if (!sheet && ui.menu && !asked) menu_sheet(s, snap);
    else if (!sheet && ui.history && !asked) undo_list(s, snap);
    else if (!sheet && ui.options != UiState::Options::None && !asked) options_sheet(s, snap);
    if (ui.name.open()) name_sheet(s, snap);
    if (ui.exit_open) exit_sheet(s, snap);
}

} // namespace melodee::move_screens
