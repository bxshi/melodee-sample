// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// SAMPLES (Sample Select on a sampler track): the MPC's sample browser.
// MPC drum programs (KIT) first, then instruments (XPM, XTY, SFZ), then folders, as categories, then the WAV files. The wheel and Minus /
// Plus move, Push opens a folder or loads the file onto the last pad hit
// (keeping the pad's settings; the whole file, Trim or Chop shape it), or a
// bank file (BANK, Samples/Banks) into the kit's bank in view, or an MPC drum
// program (KIT) into the kit: the LOAD KIT sheet asks which of its filled
// banks go into which of the track's banks (LOAD), or all of it as the
// track's kit, as Load Kit does (WHOLE KIT); or installs an MPC
// expansion (.xpn, INSTALL) onto the card and opens its folder; Shift +
// Sample Select here saves banks of the kit as a bank file (Save Bank): the
// SAVE BANK sheet picks which of its filled banks (SAVE), or all of them
// (WHOLE KIT), then the Name sheet names it. A bank file of several banks
// opens the LOAD KIT sheet, each of its banks into its own bank at first. B1
// goes back out, B2 PREVIEW hears each file as the cursor lands on it (B2 as on
// Chop: (b) step 7, shell/controls_rules.h), B3 picks the drive (the card, or the
// internal one: the factory categories and the stock app's samples, read only);
// the stock browser keeps the drive on B2 and PREVIEW on B3. Shift + pad loads the file onto the
// kit's next empty pad (here instead of the printed Shift + pad jobs). K1
// jumps. On an audio file a turn of K2 END raises the trim sheet over the
// list (shell/browse_trim.h), the whole file and a closer view round the end
// turned last; while it is up K1 is START, K2 END, K3 JUMP (as on TRIM). The
// wheel moves that end finer, Minus / Plus go on to the next file, Push and
// Shift + pad load it with START and END on the pad (the file on the card is
// not changed), B1 lowers it, Erase puts both ends back (Erase + K1 / K2:
// that one). The pads
// play the kit. Shift + B3 stars the file under the cursor;
// the card's Samples folder and its top lead with STARRED and RECENT, which
// Push opens as folders (shell/sample_lists.h). A file loaded here goes first
// on RECENT.
#include "melodee/shell/smf_jobs.h"
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/engine/dsp.h"
#include "melodee/shell/sample_library.h"
#include "melodee/shell/sample_lists.h"
#include "melodee/shell/new_track.h"
#include "melodee/shell/project_kits.h"
#include "melodee/shell/browse_trim.h"
#include "melodee/shell/packs.h"
#include "melodee/shell/app_profile.h"
#include "melodee/pages/sampler_common.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/covers.h"
#include "melodee/ui/waveform.h"
#include "melodee/ui/widgets.h"
#include <cstdio>
#include <filesystem>
#include <vector>

namespace melodee {
namespace {
// The key PREVIEW is on: B2, as on Chop ((b) step 7); the stock browser's B3. The drive is on the other one.
int preview_key() { return stock_browser() ? 2 : 1; }
using namespace ui;
constexpr unsigned visible = list_rows;

juce::String folder_title(const Snapshot& s) {
    if (s.files_folder == starred_list) return "STARRED";
    if (s.files_folder == recent_list) return "RECENT";
    if (s.ui.files_drive == unsigned(Drive::Internal) && s.files_top) return "CATEGORIES";
    if (s.files_folder.empty()) return "NO CARD";
    return juce::String(std::filesystem::path(s.files_folder).filename().string());
}

// What Shift + B3 can star: a file (a sample, an instrument, a kit, a bank, a MIDI file), not a folder, a list, an
// expansion or a preset inside an .sf2. A '#' in a file's own name ("KeysPh G#m90.wav") is no preset (shell/sample_lists.h).
bool starrable(const SampleFile& f) { return !f.folder && !f.list && !f.expansion && !part_of_file(f.path); }

// The trim sheet's rise (0 down .. 1 up), eased out over sheet_rise_ms from when it opened.
constexpr uint32_t sheet_rise_ms = 180;
float sheet_rise(const Snapshot& s) {
    if (!s.ui.browse.up()) return 0;
    const int32_t gone = int32_t(s.now - s.ui.browse.opened_at);
    const float t = std::clamp(float(gone) / float(sheet_rise_ms), 0.0f, 1.0f);
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

// The format a program or instrument file names: XPM, XTY, SFZ...
juce::String format_of(const juce::String& path) {
    return path.endsWithIgnoreCase(".xpm") ? "XPM" : path.endsWithIgnoreCase(".xty") ? "XTY" : path.endsWithIgnoreCase(".xtd") ? "XTD" : path.endsWithIgnoreCase(".exs") ? "EXS"
         : path.endsWithIgnoreCase(".xpn") ? "XPN" : path.endsWithIgnoreCase(".sf2") || path.contains(".sf2#") || path.contains(".SF2#") ? "SF2"
         : path.endsWithIgnoreCase(".dspreset") ? "DS" : "SFZ";
}
// A pack's title as it calls itself, else its folder's or file's own name (not the list's capitals, which stop at 26).
juce::String title_of(const SampleFile& file, const std::optional<packs::Pack>& pack) {
    if (pack && !pack->title.empty()) return juce::String::fromUTF8(pack->title.c_str());
    const juce::File f(juce::String::fromUTF8(file.path.c_str()));
    return file.folder ? f.getFileName() : f.getFileNameWithoutExtension();
}
juce::String size_text(uint64_t bytes) {
    char text[24];
    if (bytes >= 1000000) std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / 1e6);
    else std::snprintf(text, sizeof(text), "%u KB", unsigned((bytes + 999) / 1000));
    return text;
}
// A pack's programs by kind: the pads glyph and its kits, the keys glyph and its keygroups. Returns the x after them.
float draw_kinds(Paint& p, const packs::Pack& pack, float x, float y, juce::Colour ink) {
    auto one = [&](Icon glyph, unsigned n) {
        const auto style = plain(ink, type::body, Weight::Medium);
        const juce::String number(n);
        icon(p, glyph, x, y + 1, 12, ink, 1.4f);
        p.text(number, x + 16, y, p.width(number, style) + 1, 14, style);
        x += 16 + p.width(number, style) + 10;
    };
    if (pack.kits) one(Icon::Pads, pack.kits);
    if (pack.keygroups) one(Icon::Keyboard, pack.keygroups);
    return x;
}
// A pack's maker in capitals, on two lines if it needs them ("PAD PIMPS & MPC-SAMPLES"). Returns the y under it.
float draw_maker(Paint& p, const std::optional<packs::Pack>& pack, float x, float y, float w) {
    if (!pack || pack->maker.empty()) return y - 4;
    auto style = caps_text(colour::mid);
    for (const auto& line : p.wrap(juce::String::fromUTF8(pack->maker.c_str()).toUpperCase(), style, w, 2)) {
        p.text(line, x, y, w, 14, style);
        y += 15;
    }
    return y;
}
// A cover, else what stands for it: a pack's monogram once it is known to have no picture, a plain panel while it is
// read, a glyph for a file that is no pack.
void draw_tile(Paint& p, const SampleFile& file, const std::optional<packs::Pack>& pack, const juce::String& title, float x, float y, float size) {
    if (draw_cover(p, file.path, x, y, size, size, 4)) return;
    if (pack && pack->art.empty()) { draw_monogram(p, title, x, y, size, 4); return; }
    p.fill(x, y, size, size, colour::panel, 4);
    if (!pack) icon(p, file.folder ? Icon::Folder : file.expansion ? Icon::ArrowDown : file.kit ? Icon::Pads : file.instrument ? Icon::Keyboard : Icon::Wav,
                    x + size / 2 - 16, y + size / 2 - 16, 32, colour::dim, 1.4f);
}

// The Expansions folder (mock 1C): a cover at a time, the one under the cursor large on the left with its title,
// maker and programs by kind beside it, dots for where it is among them. A pack without a picture shows its monogram,
// an .xpn its own cover with the install arrow, anything else its glyph.
void draw_shelf(Paint& p, const Snapshot& s, juce::Colour c, unsigned cursor) {
    const auto& file = s.files[cursor];
    const auto pack = packs::known(file.path);
    const juce::String title = title_of(file, pack);
    constexpr float size = 136, x = zone::pad, y = zone::picture_y + 4;
    draw_tile(p, file, pack, title, x, y, size);
    const float tx = x + size + 12, tw = zone::width - zone::pad - tx;
    auto style = plain(colour::text, type::list, Weight::Medium);
    const auto lines = p.wrap(title, style, tw, 3);
    float ty = y - 1;
    for (const auto& line : lines) { p.text(line, tx, ty, tw, 20, style); ty += 20; }
    ty += 4;
    ty = draw_maker(p, pack, tx, ty, tw) + 6;
    float fx = tx;
    if (file.expansion) { // not installed yet: Push installs it
        icon(p, Icon::ArrowDown, fx, ty + 1, 12, c, 1.6f);
        p.text("XPN", fx + 16, ty, 40, 14, caps_text(colour::sec));
        fx += 54;
    }
    if (pack) draw_kinds(p, *pack, fx, ty, colour::sec);
    if (s.files.size() <= 16) page_dots(p, tx, y + size - 3, int(s.files.size()), int(cursor), c);
}

// An .xpn under the cursor (mock 3A): what Push installs, on a sheet under its row: its cover, title, maker, programs
// by kind and size, read from inside the zip.
void draw_xpn_sheet(Paint& p, const SampleFile& file) {
    const float top = zone::picture_y + 0.5f + list_row_h + list_row_gap + 2, bottom = float(zone::knobs_y);
    p.g.saveState();
    p.g.reduceClipRegion(0, zone::picture_y, zone::width, int(bottom) - zone::picture_y);
    p.fill(0, top, float(zone::width), bottom - top + 10, colour::panel, 8);
    p.fill(8, top, float(zone::width) - 16, 1, colour::line);
    const auto pack = packs::known(file.path);
    const juce::String title = title_of(file, pack);
    constexpr float size = 106;
    const float x = zone::pad + 6, y = top + 6;
    draw_tile(p, file, pack, title, x, y, size);
    const float tx = x + size + 10, tw = zone::width - zone::pad - 2 - tx;
    auto style = plain(colour::text, type::list, Weight::Medium);
    const auto lines = p.wrap(title, style, tw, 3);
    float ty = y - 2;
    for (const auto& line : lines) { p.text(line, tx, ty, tw, 20, style); ty += 20; }
    ty += 3;
    ty = draw_maker(p, pack, tx, ty, tw) + 5;
    if (pack) { draw_kinds(p, *pack, tx, ty, colour::sec); ty += 21; }
    p.text(size_text(file.bytes), tx, ty, tw, 14, plain(colour::sec, type::body, Weight::Medium));
    p.g.restoreState();
}

void draw_list(Paint& p, const Snapshot& s) {
    const auto& track = s.track();
    auto c = colour_of(s);
    Header h = header_of(s);
    Drive drive = Drive(s.ui.files_drive);
    auto drive_chip = chip(drive_name(drive), c);
    drive_chip.spare = true; // a long folder name keeps its room: B2 names the other drive
    h.left.push_back(drive_chip);
    // The folder alone: K1 JUMP counts the rows. The count only where JUMP cannot say it all (a list cut at
    // browse_rows_most, its "+") or the stock app's cardless list.
    const bool counted = stock_browser() || s.files.size() >= browse_rows_most;
    auto place = pill(counted ? folder_title(s) + juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(browse_count(s.files.size())) : folder_title(s), c);
    place.shorter = folder_title(s); // a long name keeps its room
    h.left.push_back(place);
    if (track.engine == EngineKind::Sampler) { // a kit: the pad Push loads onto, the last one hit
        char label[8];
        pad_label(track.last_pad % sampler_pads, label);
        auto target = pill(Icon::ArrowRight, juce::String(label), c); // an arrow: the rows' pad glyph marks files already on a pad
        target.spare = true; // a long folder name keeps its room (an expansion's): the pad shows again in a shorter one
        h.right.push_back(target);
    }
    h.right.push_back(tag_of(s, s.ui.track));
    juce::String other = drive == Drive::Card ? "INTERNAL" : "CARD";
    // The file under the cursor as it previews (mock 7): its row fills as it plays; PREVIEW lit while there is sound.
    PreviewPlace heard = s.ui.settings.preview ? preview_place(s.heads, int(sampler_pads), uint16_t(preview_slot), dsp::model_rate) : PreviewPlace {};
    const int listen = preview_key(), drives = 3 - listen;
    SoftKeys keys {{s.files_top ? "CANCEL" : "BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    keys.labels[size_t(listen)] = "PREVIEW"; keys.labels[size_t(drives)] = other;
    keys.glyphs[size_t(drives)] = Icon::ArrowRight; // the other drive
    keys.toggles = uint8_t(1 << listen); // PREVIEW names a thing that is on or off: its LED, never ON / OFF (the row fills while it sounds)
    keys.lit = s.ui.settings.preview ? keys.toggles : 0;
    if (s.ui.browse.up()) keys.labels[0] = "BACK", keys.tints[size_t(drives)] = colour::dim; // the trim sheet: B1 lowers it, the drive key waits
    if (s.ui.sheet_open) { // LOAD KIT's cards
        const auto& kit = s.ui.kit_sheet;
        keys = {{"BACK", kit.carries ? "SEND FX" : "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
        if (kit.carries) { keys.toggles = 2; keys.lit = kit.effects ? 2 : 0; } // issue 109: its buses and submixes come with it
    }
    else { // Shift + B3 stars the file under the cursor: its LED says whether it is starred
        const SampleFile* at = s.files.empty() ? nullptr : &s.files[std::min<size_t>(s.ui.files_cursor, s.files.size() - 1)];
        SoftKeys shift = keys; // B1 and B2 as they are
        shift.labels[2] = at && starrable(*at) ? "STAR" : "";
        shift.glyphs[2] = shift.labels[2].isEmpty() ? Icon::None : Icon::Star;
        shift.toggles |= 4;
        shift.lit = uint8_t((shift.lit & ~4) | (at && at->starred ? 4 : 0));
        if (own_marks()) {
            shift.tints[2] = {}; // over the trim sheet too: STAR does not wait
            if (shift.labels[2].isEmpty()) { shift.toggles &= 3; shift.lit &= 3; } // nothing to star: no LED on the empty key
        }
        keys = key_rows(s, std::move(keys), std::move(shift));
    }
    frame(p, s, keys, h);
    if (s.files.empty()) { // a glyph and two words: no card, or nothing here
        bool no_card = drive == Drive::Card && s.sample_root.empty();
        icon(p, no_card ? Icon::Card : Icon::Folder, zone::width / 2.0f - 14, zone::picture_y + 40, 28, colour::dim, 1.4f);
        p.text(no_card ? "NO CARD" : "EMPTY", 0, zone::picture_y + 76, zone::width, 14, caps_text(colour::dim), juce::Justification::centred);
        return;
    }
    const bool in_list = list_folder(s.files_folder);
    unsigned count = unsigned(s.files.size()), cursor = std::min<unsigned>(s.ui.files_cursor, count - 1);
    unsigned xpns = 0, rows = 0; // STARRED and RECENT, at the card's top, are not the folder's
    for (const auto& f : s.files) { xpns += f.expansion; rows += !f.list; }
    if (!in_list && packs::shelf_folder(s.files_folder, xpns, rows)) { draw_shelf(p, s, c, cursor); return; }
    // An .xpn under the cursor: its sheet under its row, the list up so that row is the top one (as the trim sheet).
    const bool xpn = s.files[cursor].expansion && !s.ui.sheet_open && !s.ui.browse.up();
    // A folder with a cover (an expansion, a folder in one, a library's own picture; mock 2B): a band of it over the
    // list, two rows' room; it goes up out of view as the trim sheet rises.
    const auto here = in_list || xpn ? std::nullopt : packs::known(s.files_folder);
    const bool band = here && !here->art.empty();
    constexpr float band_h = 44, band_gap = 3;
    const unsigned shown = band ? visible - 2 : visible;
    unsigned first = cursor < 2 ? 0 : std::min(cursor - 2, count > shown ? count - shown : 0);
    // The trim sheet rising: the list goes up with it until the file's row is the top one.
    const float rise = sheet_rise(s), pitch = list_row_h + list_row_gap;
    const float lift = (xpn ? 1.0f : rise) * float(cursor - first) * pitch;
    const float top = zone::picture_y + 0.5f + (band ? (band_h + band_gap) * (1 - rise) : 0);
    p.g.saveState();
    p.g.reduceClipRegion(0, zone::picture_y, zone::width, zone::picture_h);
    if (band) {
        const float by = zone::picture_y + 0.5f - (band_h + band_gap) * rise;
        if (!draw_cover(p, s.files_folder, zone::pad, by, zone::width - 2 * zone::pad, band_h, 4)) p.fill(zone::pad, by, zone::width - 2 * zone::pad, band_h, colour::panel, 4);
    }
    for (unsigned row = 0; row < shown + 6 && first + row < count; ++row) {
        if (row >= shown && lift <= 0) break;
        const auto& file = s.files[first + row];
        ListRow r;
        r.name = name_case(juce::String(file.name)); r.accent = c; r.current = first + row == cursor;
        const juce::String path(file.path);
        const juce::String format = format_of(path);
        r.starred = file.starred && s.files_folder != starred_list; // on STARRED every row is
        if (file.list) { r.icon = file.list == 1 ? Icon::Star : Icon::Clock; r.fact = juce::String(file.where); }
        else if (file.folder) { r.icon = Icon::Folder; r.chevron = true; }
        else if (file.bank) r.icon = Icon::Layers;
        else if (file.kit) { r.icon = Icon::Pads; r.fact = format; }
        else if (file.expansion) { r.icon = Icon::ArrowDown; r.fact = format; } // Push installs it
        else if (file.instrument) { r.icon = Icon::Keyboard; r.fact = format; }
        else if (file.midi) { r.icon = Icon::Note; r.fact = "MIDI"; } // roadmap P4: Push lays it on the pattern
        else {
            r.icon = Icon::Wav;
            if (path.endsWithIgnoreCase(".mp3")) r.fact = "MP3";
            else if (path.endsWithIgnoreCase(".flac")) r.fact = "FLAC";
            else if (path.endsWithIgnoreCase(".ogg") || path.endsWithIgnoreCase(".oga")) r.fact = "OGG";
            else if (path.endsWithIgnoreCase(".aif") || path.endsWithIgnoreCase(".aiff")) r.fact = "AIFF";
            for (unsigned k = 0; k < sampler_pads && r.pad.isEmpty(); ++k) // which pad of this kit plays it, on any layer
                for (unsigned l = 0; l < pad_layers; ++l) {
                    const PadLayer layer = track.pads[k].layer(l);
                    if (!layer.used() || file.path != s.project.samples[layer.sample].path) continue;
                    char label[4]; pad_label(k, label); r.pad = juce::String(label);
                    break;
                }
        }
        // On STARRED and RECENT the folder it is in; or its cover (mock 5C), which says where it is from, and then
        // what it is: KIT, a format, the sample's own.
        // (A folder's name over 14 characters is left out: an expansion's always is, its cover is not.)
        if (in_list) {
            const auto art = packs::known_art(file.path);
            if (art && !art->empty()) {
                r.picture = file.path;
                if (file.kit) r.fact = "KIT";
                else if (r.fact.isEmpty() && !file.folder) r.fact = file.instrument ? format : juce::String("WAV");
            } else if (!file.where.empty()) r.fact = name_case(juce::String(file.where));
        }
        if (r.current && heard.shown && !file.folder && !file.bank) { // the time heard of its length
            char now[16], of[24];
            std::snprintf(now, sizeof(now), "%.1f", heard.heard);
            std::snprintf(of, sizeof(of), " / %.1f s", heard.length);
            r.tag_lead = now; r.tag = of; r.fact = {};
            r.played = heard.through; r.played_wake = heard.wake; r.played_head = heard.strength;
        }
        p.g.saveState();
        list_row(p, zone::pad, top + row * pitch - lift, zone::width - 2 * zone::pad, r);
        p.g.restoreState();
    }
    p.g.restoreState();
    if (xpn) draw_xpn_sheet(p, s.files[cursor]);
}

// The trim sheet (shell/browse_trim.h), under the file's row: the whole file with the part kept tinted and a box on
// the closer view; the closer view round the end turned last, its ends flagged in their cards' colours (K1, K2); the
// zoom, the time kept (or heard of it) and the file's length. It rises from the cards as it opens.
void draw_sheet(Paint& p, const Snapshot& s) {
    const float rise = sheet_rise(s);
    if (rise <= 0) return;
    const float top = zone::picture_y + 0.5f + list_row_h + list_row_gap + 2, bottom = float(zone::knobs_y);
    const float y = std::round(bottom - (bottom - top) * rise);
    const auto c = colour_of(s), sc = knob_shade(s.ui.track, 0), ec = knob_shade(s.ui.track, 1);
    p.g.saveState();
    p.g.reduceClipRegion(0, zone::picture_y, zone::width, int(bottom) - zone::picture_y);
    for (int n = 1; n <= 4; ++n) p.fill(0, y - float(n), float(zone::width), 1, colour::bg.withAlpha(0.5f - 0.1f * float(n))); // its shadow
    p.fill(0, y, float(zone::width), bottom - y + 10, colour::panel, 8);
    p.fill(8, y, float(zone::width) - 16, 1, colour::line);
    const float x = float(zone::pad) + 6, w = float(zone::width) - 2 * x;
    const float oy = y + 7, oh = 19;      // the whole file
    const float wy = y + 46, wh = 52;     // the closer view, its flags above it
    const float iy = y + 102;             // the row of facts
    const auto h = browse_handles(s.project, s.ui.browse);
    const uint32_t frames = h.frames && s.sample.ready && s.sample.frames == h.frames ? h.frames : 0;
    if (!frames) { // still reading, or it could not be read
        const bool failed = !s.sample.error.empty();
        const juce::String why = failed ? juce::String(s.sample.error) : juce::String("LOADING");
        p.text(why, x, y + 48, w, 16, p.fit(why, failed ? plain(colour::amber, type::body, Weight::Medium) : caps_text(colour::mid, type::body), w, type::floor),
               juce::Justification::centred);
        p.g.restoreState();
        return;
    }
    const FrameView view = browse_view(s.project, s.ui.browse);
    const float kf = float(h.start) / float(frames), kt = float(h.end) / float(frames);
    PadSound probe; // the sheet's audition voice (Context::browse_tick), as Stage finds a pad's
    probe.sample = uint16_t(s.ui.browse.slot);
    WaveHead head;
    const PlayHead* heard = pad_head(s, sampler_pads, probe, frames, head);
    const unsigned heads = heard ? 1 : 0;

    p.fill(x + kf * w, oy, (kt - kf) * w, oh, c.withAlpha(0.12f));
    waveform(p, x, oy, w, oh, s.sample.overview, 0, 1, kf, kt, c, &head, heads, 1.0f);
    p.fill(x + kf * w - 0.75f, oy, 1.5f, oh, sc);
    p.fill(x + kt * w - 0.75f, oy, 1.5f, oh, ec);
    const float bx0 = x + float(view.from) / float(frames) * w, bx1 = x + float(view.to) / float(frames) * w;
    p.ring(bx0 - 2, oy - 2, std::max(4.0f, bx1 - bx0 + 4), oh + 4, colour::text.withAlpha(0.85f), 2, 1);

    const float from = float(view.from) / float(frames), to = std::max(float(view.to) / float(frames), from + 1e-6f);
    WaveDetail detail;
    if (s.detail_to > s.detail_from) detail = {&s.detail, float(s.detail_from) / float(frames), float(s.detail_to) / float(frames)};
    auto x_of = [&](float at) { return x + (at - from) / (to - from) * w; };
    const float sx = x_of(kf), ex = x_of(kt);
    p.g.saveState();
    p.g.reduceClipRegion(int(x), int(wy) - 1, int(w) + 1, int(wh) + 2);
    p.fill(sx, wy, ex - sx, wh, c.withAlpha(0.12f));
    waveform(p, x, wy, w, wh, s.sample.overview, from, to, kf, kt, c, &head, heads, detail);
    p.fill(sx - 0.75f, wy, 1.5f, wh, sc);
    p.fill(ex - 0.75f, wy, 1.5f, wh, ec);
    p.g.restoreState();
    draw_heads(p, x, wy, w, wh, from, to, &head, heads);
    if (sx >= x - 1 && sx <= x + w + 1) icon(p, Icon::Flag, sx - 2, wy - 14, 12, sc, 1.5f);
    if (ex >= x - 1 && ex <= x + w + 1) icon(p, Icon::Flag, ex - 2, wy - 14, 12, ec, 1.5f);

    const double times = double(frames) / std::max(1u, view.width());
    if (times >= 1.05) zoom_readout(p, times, x, iy, 60, 14, c);
    auto secs = [](uint32_t f) { char text[24]; std::snprintf(text, sizeof(text), "%.3f s", f / double(dsp::model_rate)); return juce::String(text); };
    const auto lead = plain(colour::text, type::small, Weight::SemiBold), rest = plain(colour::mid, type::small, Weight::SemiBold),
               dim = plain(colour::dim, type::small, Weight::SemiBold);
    // The file's length, dim; playing, the time heard. The length kept (END less START) only while Shift's zoom
    // row hides the START and END cards.
    const juce::String whole = secs(frames), kept = s.ui.shift ? secs(h.end - h.start) : juce::String();
    juce::String now, of;
    if (heard && heard->at >= h.start) { now = secs(uint32_t(std::min<double>(heard->at - h.start, h.end - h.start))); if (kept.isNotEmpty()) of = " OF " + kept; }
    else now = kept;
    float rx = x + w - p.width(whole, dim);
    p.text(whole, rx, iy, p.width(whole, dim) + 1, 14, dim);
    rx -= 10;
    if (of.isNotEmpty()) { rx -= p.width(of, rest); p.text(of, rx, iy, p.width(of, rest) + 1, 14, rest); }
    rx -= p.width(now, lead);
    p.text(now, rx, iy, p.width(now, lead) + 1, 14, lead);
    p.g.restoreState();
}

// LOAD KIT's cards: LOAD (the banks picked), WHOLE KIT, then the track's banks A-H, each with the kit's bank going in.
// SAVE BANK's: SAVE (the banks picked), WHOLE KIT (every filled bank), then the track's banks A-H, picked or not.
constexpr unsigned kit_cards = 2 + sampler_banks;

juce::String pads_text(unsigned n) { return juce::String(n) + (n == 1 ? " pad" : " pads"); }

void draw_save_sheet(Paint& p, const Snapshot& s) {
    const auto& sheet = s.ui.kit_sheet;
    auto c = colour_of(s);
    CardSheet m;
    m.chip = "SAVE BANK"; m.chip_colour = c; m.accent = c;
    m.title = sheet.name[0] ? name_case(juce::String(sheet.name)) : juce::String("Kit");
    unsigned picked = 0, pads = 0, filled = 0;
    juce::String banks;
    for (unsigned b = 0; b < sampler_banks; ++b) {
        filled += sheet.pads[b] > 0;
        if (sheet.into[b] < 0) continue;
        ++picked; pads += sheet.pads[b];
        banks += juce::String::fromUTF8(" \xc2\xb7 ") + juce::String::charToString(juce::juce_wchar('A' + b));
    }
    m.detail = pads_text(pads) + banks;
    m.items[0] = card_item(Icon::Save, "SAVE", picked == 1 ? "1 bank" : juce::String(picked) + " banks", false, false, !picked);
    m.items[1] = card_item(Icon::Pads, "WHOLE KIT", juce::String(filled) + (filled == 1 ? " bank" : " banks"));
    for (unsigned b = 0; b < sampler_banks; ++b) {
        const juce::String bank = juce::String::charToString(juce::juce_wchar('A' + b));
        m.items[2 + b] = card_item(Icon::Pads, "BANK " + bank, sheet.pads[b] ? pads_text(sheet.pads[b]) : juce::String("empty"),
                                   sheet.into[b] >= 0, false, !sheet.pads[b]);
    }
    m.count = kit_cards; m.current = s.ui.sheet_row % kit_cards;
    card_sheet(p, m);
}

void draw_kit_sheet(Paint& p, const Snapshot& s) {
    const auto& sheet = s.ui.kit_sheet;
    if (sheet.save) { draw_save_sheet(p, s); return; }
    const auto& track = s.track();
    auto c = colour_of(s);
    const auto have = kit_bank_pads(track);
    CardSheet m;
    m.chip = "LOAD KIT"; m.chip_colour = c; m.accent = c;
    m.title = name_case(juce::String(sheet.name));
    if (!s.files.empty()) { // the kit's cover (mock 5A), the file under the cursor
        const auto& file = s.files[std::min<size_t>(s.ui.files_cursor, s.files.size() - 1)];
        if (file.kit || file.bank) m.picture = file.path;
    }
    unsigned kit_pads = 0;
    juce::String banks;
    for (unsigned b = 0; b < sampler_banks; ++b) {
        if (!sheet.pads[b]) continue;
        kit_pads += sheet.pads[b];
        banks += juce::String::fromUTF8(" \xc2\xb7 ") + juce::String::charToString(juce::juce_wchar('A' + b)) + " " + juce::String(sheet.pads[b]);
    }
    m.detail = pads_text(kit_pads) + banks;
    unsigned picked = 0;
    for (unsigned b = 0; b < sampler_banks; ++b) if (sheet.into[b] >= 0) ++picked;
    m.items[0] = card_item(Icon::ArrowDown, "LOAD", picked == 1 ? "1 bank" : juce::String(picked) + " banks", false, false, !picked);
    bool any = false;
    for (auto n : have) any |= n > 0;
    m.items[1] = card_item(Icon::Pads, "WHOLE KIT", "all banks", false, any);
    for (unsigned b = 0; b < sampler_banks; ++b) {
        const juce::String bank = juce::String::charToString(juce::juce_wchar('A' + b));
        const int from = sheet.into[b];
        juce::String sub = from >= 0 ? "from " + juce::String::charToString(juce::juce_wchar('A' + from)) + juce::String::fromUTF8(" \xc2\xb7 ") + pads_text(sheet.pads[unsigned(from)])
                         : have[b] ? pads_text(have[b]) : juce::String("empty");
        m.items[2 + b] = card_item(Icon::Pads, "BANK " + bank, sub, from >= 0, from >= 0 && have[b] > 0);
    }
    m.count = kit_cards; m.current = s.ui.sheet_row % kit_cards;
    card_sheet(p, m);
}

void draw(Paint& p, const Snapshot& s) {
    draw_list(p, s);
    if (s.ui.browse.up() && !s.ui.sheet_open) draw_sheet(p, s);
    if (s.ui.sheet_open) draw_kit_sheet(p, s);
}

// Minus / Plus: the list; on the trim sheet the next file (the sheet goes down).
void nudge(Context& c, int delta) {
    if (c.ui.sheet_open) { c.ui.sheet_row = uint8_t(std::clamp<int>(c.ui.sheet_row + delta, 0, int(kit_cards) - 1)); return; }
    int was = c.ui.files_cursor;
    c.ui.files_cursor = uint16_t(std::clamp<int>(c.ui.files_cursor + delta, 0, std::max(int(c.ui.files_count) - 1, 0)));
    if (c.ui.files_cursor != was) c.preview_cursor();
}

void wheel(Context& c, int delta) {
    if (c.ui.browse.up() && !c.ui.sheet_open) { // the trim sheet: the end turned last, finer (as on Trim)
        const auto cards = browse_cards(c.project, c.ui.browse);
        c.fine_edit(cards[c.ui.browse.focus % 2], delta);
        return;
    }
    if (c.ui.sheet_open) { c.ui.sheet_row = uint8_t(std::clamp<int>(c.ui.sheet_row + delta, 0, int(kit_cards) - 1)); return; }
    int was = c.ui.files_cursor;
    c.ui.files_cursor = uint16_t(std::clamp<int>(c.ui.files_cursor + delta, 0, std::max(int(c.ui.files_count) - 1, 0)));
    if (c.ui.files_cursor != was) c.preview_cursor();
}

void push(Context& c) {
    if (c.ui.sheet_open && c.ui.kit_sheet.save) { // SAVE BANK's cards
        unsigned card = c.ui.sheet_row % kit_cards;
        if (card < 2) c.save_bank_name(card == 1);
        else c.save_bank_pick(card - 2);
        return;
    }
    if (c.ui.sheet_open) { // LOAD KIT's cards
        unsigned card = c.ui.sheet_row % kit_cards;
        if (card == 0) c.load_kit_banks();
        else if (card == 1) {
            if (c.banks_held) { c.load_kit_banks(true); return; } // a bank file's banks, each into its own
            c.ui.sheet_open = false;
            if (auto from = std::move(c.kit_held)) c.load_kit(*from, c.ui.kit_sheet.name, c.ui.kit_sheet.effects);
        } else c.kit_sheet_step(card - 2);
        return;
    }
    if (!c.library) return;
    auto files = c.library->files();
    if (c.ui.files_cursor >= files.size()) return;
    const auto& file = files[c.ui.files_cursor];
    if (file.list) c.library->browse(Drive::Card, file.path); // STARRED or RECENT
    else if (file.folder) c.library->browse(Drive(c.ui.files_drive), file.path);
    else if (file.bank) c.load_bank_file(file.path, file.name);
    else if (file.kit) c.load_kit_file(file.path, file.name, c.track().engine == EngineKind::Sampler); // a kit: LOAD KIT asks which banks
    else if (file.expansion) c.library->install(file.path);
    else if (file.midi) import_midi(c, file.path); // roadmap P4: its notes onto the track's pattern
    else if (c.ui.browse.up() && c.browse_path == file.path) { // the trim sheet's START and END onto the pad
        const auto h = browse_handles(c.project, c.ui.browse);
        c.load_file(file.path, file.name, false, h.start, h.end < h.frames ? h.end : 0);
        c.browse_close();
    }
    else c.load_file(file.path, file.name, false);
    if (!file.folder && !file.expansion && !file.midi) c.library->used(file.path); // first on RECENT
}

// PREVIEW (B2; the stock browser's B3): its LED says which; kept with the settings, as it was left.
void soft_preview(Context& c) {
    c.ui.settings.preview = !c.ui.settings.preview;
    if (c.store) c.store->save_settings(c.ui.settings.text());
    if (!c.ui.browse.up()) c.preview_cursor();
    else if (!c.ui.settings.preview) c.stop_preview(); // the sheet's audition stops; turned on, the next move is heard
}

void soft(Context& c, int key) {
    auto& ui = c.ui;
    if (ui.sheet_open) { // LOAD KIT's or SAVE BANK's cards: B1 BACK, B2 SEND FX where the kit has any
        if (key == 0) { c.kit_held.reset(); c.banks_held.reset(); c.back(); }
        if (key == 1 && ui.kit_sheet.carries) ui.kit_sheet.effects = !ui.kit_sheet.effects;
        return;
    }
    if (!c.library) return;
    const int listen = preview_key();
    if (ui.browse.up() && !(ui.shift && key == 2)) { // the trim sheet: B1 lowers it, PREVIEW, the drive key waits (Shift + B3: STAR)
        if (!ui.shift && key == 0) c.browse_close();
        if (!ui.shift && key == listen) soft_preview(c);
        return;
    }
    if (key == 0) { if (c.library->top()) samples_cancel(c); else c.library->browse_up(); } // at the top: CANCEL
    if (key == 3 - listen && !(ui.shift && key == 2)) { // the other drive, where it was left
        unsigned from = ui.files_drive % unsigned(Drive::Count), to = (from + 1) % unsigned(Drive::Count);
        const unsigned kind = c.files_kind >= 0 ? unsigned(c.files_kind) : c.browse_kind();
        c.files_places[kind][from] = {c.library->folder(), ui.files_cursor, true};
        c.files_drives[kind] = uint8_t(to);
        const auto& back = c.files_places[kind][to];
        c.files_row_wanted = back.set ? back.row : -1;
        ui.files_drive = uint8_t(to);
        c.library->browse(Drive(to), back.set ? back.folder : std::string());
    }
    if (key == 2 && ui.shift) { // Shift + B3: the file under the cursor starred, or no longer
        auto files = c.library->files();
        if (ui.files_cursor < files.size() && starrable(files[ui.files_cursor])) c.library->star(files[ui.files_cursor].path);
        else c.notice(ui::Icon::Ban, "Files only");
        return;
    }
    if (key == listen) soft_preview(c);
}
} // namespace

// Shift + pad on the browser: the file under the cursor onto the next empty pad.
bool samples_shift_pad(Context& c) {
    if (c.ui.page != PageId::Samples || !c.library || c.track().engine != EngineKind::Sampler) return false;
    auto files = c.library->files();
    if (c.ui.files_cursor >= files.size() || files[c.ui.files_cursor].folder) { c.notice(ui::Icon::Ban, "Not a file"); return true; }
    const auto& file = files[c.ui.files_cursor];
    if (file.bank) { c.notice(ui::Icon::Push, "Loads bank"); return true; }
    if (file.kit) { c.notice(ui::Icon::Push, "Loads kit"); return true; }
    if (file.expansion) { c.notice(ui::Icon::Push, "Installs it"); return true; }
    if (file.midi) { c.notice(ui::Icon::Push, "Lays on clip"); return true; }
    if (c.ui.browse.up() && c.browse_path == file.path) { // the trim sheet's START and END onto the next empty pad
        const auto h = browse_handles(c.project, c.ui.browse);
        c.load_file(file.path, file.name, true, h.start, h.end < h.frames ? h.end : 0);
        c.browse_close();
    } else c.load_file(file.path, file.name, true);
    c.library->used(file.path); // first on RECENT
    return true;
}

namespace {
// A pad: with the trim sheet up, the kept part on the pad Push loads onto (issue 150); else the pad.
void sheet_pad(Context& c, unsigned n, uint8_t velocity, bool down) {
    if (down && c.browse_pad(n, velocity)) return;
    play_pad(c, n, velocity, down);
}
} // namespace

const PageSpec samples_page {draw, sheet_pad, wheel, push, soft, nudge}; // Minus / Plus move the list

} // namespace melodee
