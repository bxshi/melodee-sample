// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// THE NAME SHEET: typing a name, over any page. The pads are a phone's
// keypad (shell/name_entry.h), one tap a letter: the taps are read as words,
// the open one underlined with its place among the readings (shell/t9.h), and
// where no word fits the last letter alone, bright on its key. Pads 1 and 3
// walk the readings, a key held types its digit. Pad 8 is T9, bright while
// on; off, a key tapped again changes its letter. The wheel moves the
// cursor, Shift + wheel or K2 turns the character under it, Erase deletes
// (with Shift, everything), K1 fills in a ready name; a thin gauge under the
// name is how much of its room it takes. B1 cancels, B2 is Aa, B3 SAVE or
// Push keeps it. Opens for Save and Rename on Project, Shift +
// Push on a Song marker, Save sound, Save Sample and Save Bank (Shift +
// Sample Select).
#include "melodee/shell/project_store.h"
#include "melodee/engine/engine_info.h"
#include "melodee/pages/common.h"
#include "melodee/pages/page.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/pad_grid.h"
#include <iterator>
#include <cstring>

namespace melodee {
using namespace ui;

void draw_name_sheet(Paint& p, const Snapshot& s) {
    if (app_look().name_sheet && app_look().name_sheet(p, s)) return; // an app's own (ui/app_look.h)
    const auto& e = s.ui.name;
    bool sound = e.target == NameTarget::Sound || e.target == NameTarget::Sample || e.target == NameTarget::SampleAs || e.target == NameTarget::Bank || e.target == NameTarget::Kit;
    const bool find = e.target == NameTarget::ProjectFind; // what is found beside the pads
    auto accent = sound ? colour_of(s) : colour::text;
    p.fill(0, 0, zone::width, zone::knobs_y, colour::bg);
    const bool asked = e.target == NameTarget::Plugin; // a plug-in's page asked: the name goes back to it
    SoftKeys keys {{"CANCEL", e.caps_only ? "" : e.letter_case == LetterCase::Title ? "Abc" : e.letter_case == LetterCase::Capitals ? "ABC" : "abc", find ? "OPEN" : asked ? "OK" : "SAVE"}, -1, accent, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
    keys.bright = 4; // a Push does it too
    soft_keys(p, keys);

    juce::String what;
    switch (e.target) {
    case NameTarget::ProjectSave: what = "SAVE PROJECT AS"; break;
    case NameTarget::ProjectSaveAs: what = "SAVE AS NEW"; break;
    case NameTarget::ProjectRename: what = "RENAME PROJECT"; break;
    case NameTarget::Marker: what = "MARKER " + juce::String::fromUTF8("\xc2\xb7 BAR ") + juce::String(s.ui.song_cursor + 1); break;
    case NameTarget::Sound: what = "SAVE SOUND " + juce::String::fromUTF8("\xc2\xb7 ") + engine_info(s.track().engine).name; break;
    case NameTarget::Sample: what = "SAVE SAMPLE"; break;
    case NameTarget::SampleAs: what = "SAVE SAMPLE AS"; break;
    case NameTarget::Bank: { // the banks picked on the SAVE BANK sheet
        const uint8_t picked = s.ui.kit_sheet.save ? s.ui.kit_sheet.picked() : uint8_t(1u << s.track().bank % sampler_banks);
        juce::String letters;
        for (unsigned b = 0; b < sampler_banks; ++b) if (picked >> b & 1) letters += juce::String::charToString(juce::juce_wchar('A' + b));
        what = (letters.length() > 1 ? "SAVE BANKS " : "SAVE BANK ") + juce::String::fromUTF8("\xc2\xb7 ") + letters;
        break;
    }
    case NameTarget::Mixdown: { // what Song's Export makes (the wheel's choice)
        static const char* const made[] {"AUDIO MIXDOWN", "AUDIO MIXDOWN", "AUDIO MIXDOWN", "STEMS", "MIDI FILE", "MPC 3 PROJECT", "ABLETON LIVE SET"};
        static_assert(std::size(made) == export_kinds::count);
        what = made[s.ui.export_kind % export_kinds::count];
        break;
    }
    case NameTarget::Scene: what = "SCENE " + juce::String(s.project.scene % pattern_count + 1); break; // roadmap P5
    case NameTarget::Track: what = "TRACK " + juce::String(s.ui.track % track_count + 1); break;
    case NameTarget::ProjectFolder: what = "NEW FOLDER"; break;
    case NameTarget::ProjectFind: what = "FIND PROJECT"; break;
    case NameTarget::Kit: what = "SAVE KIT"; break;
    case NameTarget::Plugin: what = e.title[0] ? juce::String::fromUTF8(e.title).toUpperCase() : juce::String("NAME"); break;
    case NameTarget::None: break;
    }
    Header h = header_of(s);
    h.left.clear(); h.right.clear();
    h.left.push_back(pill(what, accent));
    if (find) h.right.push_back(label(s.ui.find.reading ? juce::String("READING") : juce::String(int(s.ui.find.count)) + " FOUND"));
    else if (e.picks_folder() && !e.new_folder() && s.save_folders.picked(e).find('/') != std::string::npos) // K3's card has the folder's own name alone
        h.right.push_back(label(juce::String::fromUTF8(s.save_folders.picked(e).c_str()).replace("/", juce::String::fromUTF8(" \xe2\x80\xba "))));
    header(p, h);

    // The field with the cursor, and how much of its room the name takes as a thin gauge under it.
    float fx = zone::pad, fy = zone::picture_y + 4, fw = zone::width - 2 * zone::pad, fh = 28;
    p.fill(fx, fy, fw, fh, colour::panel, 4);
    juce::String text = juce::String::fromUTF8(e.text, int(e.length));
    auto style = p.fit(text.isEmpty() ? "M" : text, plain(colour::text, type::title, Weight::SemiBold), fw - 20, type::floor);
    float tx = fx + 8, ty = fy + 3;
    p.text(text, tx, ty, fw - 16, 22, style);
    float cx = tx + p.width(text.substring(0, e.cursor), style);
    p.fill(cx + 1, fy + 5, 2, fh - 10, accent);
    // The open word, or the last character when it is no word: underlined, its place among the readings at the right.
    const unsigned word_from = e.word ? e.open_from() : e.cursor ? e.cursor - 1u : 0u;
    if (e.readings > 1 && word_from < e.cursor) {
        const float from = tx + p.width(text.substring(0, int(word_from)), style);
        p.fill(from, fy + fh - 4, cx - from, 2, accent, 1);
        if (e.reading < e.readings && cx < fx + fw - 56)
            p.text(juce::String(e.reading + 1) + "/" + juce::String(e.readings), fx + fw - 48, fy, 40, fh, plain(colour::sec, type::body, Weight::Medium), juce::Justification::centredRight);
    }
    if (e.tapping >= 0 && e.cursor) { // ABC: the character the same key still changes
        const float from = tx + p.width(text.substring(0, e.cursor - 1), style);
        p.fill(from, fy + fh - 4, cx - from, 2, accent, 1);
    }
    p.fill(fx, fy + fh + 3, fw, 2, colour::line, 1);
    p.fill(fx, fy + fh + 3, fw * e.length / std::max<float>(1, e.limit), 2, colour::sec, 1);

    // The pads as they sit, a phone's keypad: the digit, then the letters; the pad just hit lit, with a guessed letter
    // bright among its own. A pad with no job is not drawn. FIND's narrow keys have the letters alone; the column of
    // delete and digits gives them its room.
    constexpr float gx = 4, gy = 3, top = zone::picture_y + 42;
    const float grid_w = find ? 156.0f : zone::width - 2.0f * zone::pad;
    const float ch = (zone::knobs_y - 1 - top - 3 * gy) / 4, side = find ? 24.0f : (grid_w - 3 * gx) / 4, key_w = (grid_w - 3 * gx - side) / 3;
    const bool fresh = e.last_pad >= 0 && s.now - e.last_at < NameEntry::lit_ms;
    const PadGrid grid {zone::pad, top, key_w, ch, gx, gy};
    for (unsigned n = 0; n < 16; ++n) {
        if (!e.pad_on(n)) continue;
        const PadCell at = grid.at(n);
        const float x = at.x, y = at.y, mid = y + ch / 2, cw = n % 4 == 3 ? side : key_w;
        const bool lit = fresh && e.last_pad == int(n);
        p.fill(x, y, cw, ch, lit ? accent : colour::surf, 3);
        const auto ink = lit ? colour::bg : colour::text, faint = lit ? colour::bg.withAlpha(0.5f) : colour::mid;
        if (n == NameEntry::digits_pad) {
            p.text(e.digits ? "ABC" : "123", x, y, cw, ch, plain(colour::sec, find ? type::small : type::body, Weight::SemiBold), juce::Justification::centred);
            continue;
        }
        if (n == NameEntry::mode_pad) {
            p.text("T9", x, y, cw, ch, plain(e.abc ? colour::mid : colour::text, type::body, Weight::SemiBold), juce::Justification::centred);
            continue;
        }
        if (n == NameEntry::delete_pad) { icon(p, Icon::ArrowLeft, x + cw / 2 - 7, mid - 7, 14, colour::sec, 1.6f); continue; }
        if (n == NameEntry::before_pad || n == NameEntry::next_pad) { // bright while there is another reading, or in FIND another name
            const bool more = find ? s.ui.find.count > 1
                            : e.abc ? (n == NameEntry::before_pad ? e.cursor > 0 : e.cursor < e.length || e.tapping >= 0) : e.readings > 1;
            icon(p, n == NameEntry::next_pad ? Icon::ChevronRight : Icon::ChevronLeft, x + cw / 2 - 7, mid - 7, 14, more ? colour::text : colour::mid, 1.6f);
            continue;
        }
        const auto digit = juce::String::charToString(juce::juce_wchar(NameEntry::pad_digit(n)));
        if (e.digits) { p.text(digit, x, y, cw, ch, plain(ink, type::list, Weight::SemiBold), juce::Justification::centred); continue; }
        if (!find) p.text(digit, x + 7, y, 10, ch, plain(faint, type::body, Weight::Medium));
        const float lx = find ? x : x + 18, lw = find ? cw : cw - 22;
        const juce::String all = juce::String(NameEntry::keys[n]).dropLastCharacters(1); // the digit last
        if (all == " ") { icon(p, Icon::SpaceBar, lx + lw / 2 - 9, mid - 9, 18, ink, 1.5f); continue; }
        // One letter is the one typed: a guess, or a sign; a word's are all bright.
        const char typed = lit && (e.tapping >= 0 || (e.readings > 1 && !e.word)) && e.cursor ? NameEntry::upper(e.text[e.cursor - 1]) : char(0);
        auto style_of = [&](juce::juce_wchar c) {
            const bool on = !typed || c == juce::juce_wchar(typed);
            return plain(on ? ink : faint, find ? type::small : all.length() > 5 ? type::body : type::list, on ? Weight::SemiBold : Weight::Medium);
        };
        const float between = find ? 0.5f : 1.5f;
        float total = between * float(all.length() - 1);
        for (auto c : all) total += p.width(juce::String::charToString(c), style_of(c));
        float at_x = lx + (lw - total) / 2;
        for (auto c : all) {
            const auto one = juce::String::charToString(c);
            const float w = p.width(one, style_of(c));
            p.text(one, at_x, y, w + 2, ch, style_of(c));
            at_x += w + between;
        }
    }
    if (!find) return;
    // What is found, beside the pads: the project in hand raised; under them the folder it is in.
    const auto& f = s.ui.find;
    const float lx = zone::pad + grid_w + 8, lw = zone::width - zone::pad - lx, rh = (zone::knobs_y - 1 - top) / float(UiState::ProjectFind::shown);
    if (s.find_rows.empty() && !f.reading) icon(p, Icon::Ban, lx + lw / 2 - 12, top + 2 * rh, 24, colour::dim, 1.4f);
    if (f.cursor >= f.first && size_t(f.cursor - f.first) < s.find_rows.size()) {
        const auto& in = s.find_rows[f.cursor - f.first].folder;
        const auto way = in.empty() ? juce::String("Projects")
                       : on_internal(in) ? "Internal" + juce::String::fromUTF8(in.substr(std::strlen(internal_folder)).c_str()).replace("/", juce::String::fromUTF8(" \xe2\x80\xba "))
                       : juce::String::fromUTF8(in.c_str()).replace("/", juce::String::fromUTF8(" \xe2\x80\xba "));
        fact(p, zone::pad, zone::knobs_y + 6, zone::width - 2 * zone::pad, "FOLDER", way, {}, colour::sec);
    }
    for (unsigned n = 0; n < s.find_rows.size(); ++n) {
        const bool on = f.first + n == f.cursor;
        const float y = top + n * rh;
        if (on) { p.fill(lx, y, lw, rh - 1, colour::raised, 3); p.fill(lx, y, 2.5f, rh - 1, colour::text, 1); }
        const auto name = juce::String::fromUTF8(s.find_rows[n].name.c_str());
        const auto look = p.fit(name, plain(on ? colour::text : colour::sec, type::list, on ? Weight::Medium : Weight::Regular), lw - 12, type::floor);
        p.text(name, lx + 8, y, lw - 12, rh - 1, look);
        const auto& row = s.find_rows[n];
        if (row.length) { // what was found in it
            const auto upto = [&](size_t bytes) { return std::min(lw - 12, p.width(juce::String::fromUTF8(row.name.c_str(), int(std::min(bytes, row.name.size()))), look)); };
            const float from = upto(row.at), to = upto(row.at + row.length);
            p.fill(lx + 8 + from, y + rh - 5, to - from, 1.5f, on ? colour::text : colour::sec, 1);
        }
    }
}

} // namespace melodee
