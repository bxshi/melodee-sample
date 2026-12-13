// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// THE NAME SHEET: typing a name, over any page. The pads type like phone
// keys (two letters a pad, a second tap within 0.6 s for the other; pad 14
// space, pad 15 digits and signs, pad 16 delete): each pad shows both, the
// one a tap gives now bright, swapping as you tap. The wheel moves the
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
    bool sound = e.target == NameTarget::Sound || e.target == NameTarget::Sample || e.target == NameTarget::Bank || e.target == NameTarget::Kit;
    const bool find = e.target == NameTarget::ProjectFind; // what is found beside the pads
    auto accent = sound ? colour_of(s) : colour::text;
    p.fill(0, 0, zone::width, zone::knobs_y, colour::bg);
    SoftKeys keys {{"CANCEL", e.caps_only ? "" : "Aa", find ? "OPEN" : "SAVE"}, -1, accent, {KeyIcon::Back, KeyIcon::None, KeyIcon::Check}};
    keys.bright = 4; // a Push does it too
    if (!e.caps_only && own_marks()) { keys.toggles = 2; keys.lit = e.lower ? 2 : 0; } // Aa: its LED lit while the pads write small letters
    soft_keys(p, keys);

    juce::String what;
    switch (e.target) {
    case NameTarget::ProjectSave: what = "SAVE PROJECT AS"; break;
    case NameTarget::ProjectSaveAs: what = "SAVE AS NEW"; break;
    case NameTarget::ProjectRename: what = "RENAME PROJECT"; break;
    case NameTarget::Marker: what = "MARKER " + juce::String::fromUTF8("\xc2\xb7 BAR ") + juce::String(s.ui.song_cursor + 1); break;
    case NameTarget::Sound: what = "SAVE SOUND " + juce::String::fromUTF8("\xc2\xb7 ") + engine_info(s.track().engine).name; break;
    case NameTarget::Sample: what = "SAVE SAMPLE"; break;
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
    p.fill(fx, fy + fh + 3, fw, 2, colour::line, 1);
    p.fill(fx, fy + fh + 3, fw * e.length / std::max<float>(1, e.limit), 2, colour::sec, 1);

    // The pads as they sit: both letters, the one a tap gives now bright; the pad just hit lit.
    constexpr float gx = 4, gy = 3, top = zone::picture_y + 42;
    const float grid_w = find ? 148.0f : zone::width - 2.0f * zone::pad;
    float cw = (grid_w - 3 * gx) / 4, ch = (zone::knobs_y - 1 - top - 3 * gy) / 4;
    bool fresh = e.last_pad >= 0 && s.now - e.last_at < NameEntry::retap_ms;
    const PadGrid grid {zone::pad, top, cw, ch, gx, gy};
    for (unsigned n = 0; n < 16; ++n) {
        const PadCell at = grid.at(n);
        const float x = at.x, y = at.y, mid = y + ch / 2;
        bool lit = fresh && e.last_pad == int(n);
        p.fill(x, y, cw, ch, lit ? accent : colour::surf, 3);
        auto ink = lit ? colour::bg : colour::text, faint = lit ? colour::bg.withAlpha(0.5f) : colour::mid;
        if (n < 13) {
            unsigned choices = e.pad_choices(n), next = lit && choices > 1 ? (e.taps + 1u) % choices : 0;
            auto letter = [&](unsigned k) { return juce::String::charToString(juce::juce_wchar(e.pad_char(n, k))); };
            if (choices < 2) { p.text(letter(0), x, y, cw, ch, plain(ink, type::list, Weight::SemiBold), juce::Justification::centred); continue; }
            const float half = std::min(18.0f, cw / 2);
            for (unsigned k = 0; k < 2; ++k)
                p.text(letter(k), x + cw / 2 - half + k * half, y, half, ch, plain(k == next ? ink : faint, type::list, k == next ? Weight::SemiBold : Weight::Medium),
                       juce::Justification::centred);
        } else if (n == 13) {
            icon(p, Icon::SpaceBar, x + cw / 2 - 9, mid - 9, 18, lit ? ink : colour::sec, 1.5f);
        } else if (n == 14) {
            p.text(e.digits ? "ABC" : "123", x, y, cw, ch, plain(lit ? ink : colour::sec, type::body, Weight::SemiBold), juce::Justification::centred);
        } else {
            icon(p, Icon::ArrowLeft, x + cw / 2 - 7, mid - 7, 14, lit ? ink : colour::sec, 1.6f);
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
        p.text(name, lx + 8, y, lw - 12, rh - 1, p.fit(name, plain(on ? colour::text : colour::sec, type::list, on ? Weight::Medium : Weight::Regular), lw - 12, type::floor));
    }
}

} // namespace melodee
