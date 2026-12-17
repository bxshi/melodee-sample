// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// GET MORE (docs/MELODEE.md, Schwung modules): Schwung's catalog on the MPC's own screen, opened from the Get more row
// ending the plug-in picker's Schwung folder, for the slot the picker was opened for: the synths for a PLUGIN track's
// instrument, the audio effects for a chain's slot, the MIDI effects for a MIDI FX slot, installed ones too, then what
// runs on no slot of Melodee's (Move only, and kinds it does not host), each saying why. The wheel moves; Push opens
// the module in hand (what it is, who made it, its version, what it needs, its sizes where known), and there the wheel
// scrolls its words. B3 installs it (UPDATE, INSTALL AGAIN where it says so) while the song plays, its row saying the
// step and, while it downloads, how much; other modules can be looked at and queued meanwhile, and leaving the page
// does not stop it (the header's job pill says it elsewhere). Once installed, B3 LOAD loads it into the picker's slot.
// B2 REMOVE asks first, and is refused while an installed module needs it. Offline, the catalog last fetched is listed
// and says so; INSTALL then says how the MPC goes online (through the computer, over the USB cable) with TRY AGAIN, as
// it does with no catalog at all. B1 goes back: out of the sheet, the module, then to the picker on Get more. The
// words are the web page's Get more tab's (shell/module_list.h).
// Ellic Studio's plug-in list (store/store.h) the same way, from the Get more row ending the main Plugins list
// (UiState::modules_source): its instruments, or its effects and then a folder for each group (GreasyCratez's), which
// Push or B3 OPEN opens and B1 leaves. A plug-in whose panel is missing is loaded by B3 in the list, and installed again
// by it once opened.
#include "melodee/pages/common.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/module_list.h"
#include "melodee/ui/widgets.h"
#include <algorithm>
#include <atomic>

namespace melodee {
namespace {
using namespace ui;
using schwung::ManagerState;
using schwung::ModuleState;
using schwung::Support;
constexpr unsigned visible = list_rows;
constexpr float text_x = zone::pad + 4, text_w = zone::width - 2 * zone::pad - 8;
// The module opened: how far down its words the wheel may go, as last drawn (the screen's thread writes it).
std::atomic<int> scroll_most {0};

juce::String u8(const std::string& text) { return juce::String::fromUTF8(text.c_str()); }

// `text` in lines no wider than `w` in `style`: broken at spaces, and a word wider than a line (a folder's path) after
// its slashes, else between letters. Never shrunk, never cut.
juce::StringArray lines_of(const Paint& p, const juce::String& text, const Paint::Text& style, float w) {
    struct Piece { juce::String text; bool space; }; // space: a space before it
    std::vector<Piece> pieces;
    juce::StringArray words;
    words.addTokens(text, " ", "");
    words.removeEmptyStrings();
    for (const auto& word : words) {
        if (p.width(word, style) <= w) { pieces.push_back({word, true}); continue; }
        juce::String part;
        bool first = true;
        for (int n = 0; n < word.length(); ++n) {
            const juce::juce_wchar ch = word[n];
            if (part.isNotEmpty() && p.width(part + juce::String::charToString(ch), style) > w) { pieces.push_back({part, first}); first = false; part.clear(); }
            part += juce::String::charToString(ch);
            if (ch == '/' && n + 1 < word.length()) { pieces.push_back({part, first}); first = false; part.clear(); }
        }
        if (part.isNotEmpty()) pieces.push_back({part, first});
    }
    juce::StringArray out;
    for (const auto& piece : pieces) {
        if (out.isEmpty()) { out.add(piece.text); continue; }
        const juce::String joined = out[out.size() - 1] + (piece.space ? " " : "") + piece.text;
        if (p.width(joined, style) <= w) out.set(out.size() - 1, joined);
        else out.add(piece.text);
    }
    return out;
}

// A block of words from y down, each line `h` high; returns the y under it.
float block(Paint& p, const juce::String& text, const Paint::Text& style, float y, float h, float x = text_x, float w = text_w) {
    for (const auto& line : lines_of(p, text, style, w)) { p.text(line, x, y, w, h, style); y += h; }
    return y;
}

SoftKeys keys_of(const Snapshot& s, juce::Colour c) {
    SoftKeys keys {{"BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    if (!s.modules) return keys;
    const auto& st = *s.modules;
    const auto rows = module_rows(st, s.ui.modules_kind, s.ui.modules_group);
    const auto folders = module_folders(st, s.ui.modules_kind, s.ui.modules_group);
    const bool none = !st.live && !st.catalog_at && rows.empty() && folders.empty() && !st.refreshing(); // no catalog at all
    if (s.ui.modules_offline || none) {
        if (!st.refreshing()) { keys.labels[2] = "TRY AGAIN"; keys.glyphs[2] = Icon::Redo; }
        return keys;
    }
    if (s.ui.modules_cursor >= rows.size()) { // a group's folder
        if (s.ui.modules_cursor < rows.size() + folders.size()) { keys.labels[2] = "OPEN"; keys.icons[2] = KeyIcon::Check; }
        return keys;
    }
    const auto& m = st.modules[rows[s.ui.modules_cursor]];
    if (module_removable(st, m)) { keys.labels[1] = "REMOVE"; keys.glyphs[1] = Icon::Trash; }
    const ModuleKey key = module_key(st, m, s.ui.modules_open);
    keys.labels[2] = module_key_name(key);
    if (key == ModuleKey::Load) keys.icons[2] = KeyIcon::Check;
    else if (key != ModuleKey::None) keys.glyphs[2] = key == ModuleKey::Update ? Icon::ArrowUp : Icon::ArrowDown;
    return keys;
}

// The catalog's line, where the cards would be: how fresh the list is, or why nothing can be installed.
void draw_status(Paint& p, const ManagerState& st) {
    const float y = zone::knobs_y + 5;
    const bool offline = modules_offline(st) && !st.refreshing();
    p.text(st.card.empty() ? juce::String("NO CARD") : offline ? juce::String("OFFLINE") : juce::String(catalog_words(st.plugin_list).list).toUpperCase(), text_x, y, text_w, 13,
           caps_text(st.card.empty() || offline ? colour::amber : colour::mid));
    float ly = y + 15;
    for (const auto& line : lines_of(p, u8(module_catalog_words(st)), plain(colour::sec, type::body), text_w)) {
        if (ly > zone::height - 14) break;
        p.text(line, text_x, ly, text_w, 15, plain(colour::sec, type::body));
        ly += 15;
    }
}

// What stands in place of the list: the MPC offline (with no catalog, or INSTALL pressed), or no catalog at all.
void draw_offline(Paint& p, const ManagerState& st, bool sheet, bool tried) {
    float y = zone::picture_y + 4;
    const bool offline = modules_offline(st) || sheet;
    const juce::String list = catalog_words(st.plugin_list).list;
    const juce::String title = offline ? juce::String(offline_title) : "No " + list + " yet";
    icon(p, offline ? Icon::Usb : Icon::Cloud, text_x, y + 2, 14, colour::amber, 1.5f);
    y = block(p, title, plain(colour::text, type::list, Weight::Medium), y, 19, text_x + 20, text_w - 20) + 3;
    const juce::String why = offline ? juce::String(offline_steps) : u8(module_sentence(st.catalog_error));
    y = block(p, why, plain(colour::sec, type::body), y, 15) + 3;
    if (st.refreshing()) block(p, "Checking the " + list, plain(colour::mid, type::body, Weight::Medium), y, 15);
    else if (tried) block(p, "Still no answer. Check the steps above, then try again.", plain(colour::amber, type::body), y, 15);
}

// The module opened: its parts, wrapped, from where the wheel left them.
void draw_module(Paint& p, const Snapshot& s, const ManagerState& st, const ModuleState& m, juce::Colour c) {
    using Kind = ModuleLine::Kind;
    struct Line { juce::String text; Paint::Text style; float h; Kind kind; bool gap; };
    std::vector<Line> lines;
    const float w = text_w - 8; // room for the scroll mark at the right
    Kind before = Kind::Name;
    for (const auto& part : module_lines(st, m)) {
        Paint::Text style = plain(colour::text, type::body);
        float h = 15;
        switch (part.kind) {
        case Kind::Name: style = plain(colour::text, type::title, Weight::Medium); h = 23; break;
        case Kind::Author: style = plain(colour::mid, type::small, Weight::Medium); h = 14; break;
        case Kind::Fact: style = plain(colour::sec, type::small, Weight::Medium); h = 14; break;
        case Kind::Job: style = plain(c, type::body, Weight::SemiBold); h = 15; break;
        case Kind::Why: style = plain(colour::amber, type::body); break;
        case Kind::Note: style = plain(colour::sec, type::body); break;
        case Kind::Text: break;
        }
        bool first = true;
        for (const auto& line : lines_of(p, u8(part.text), style, w)) {
            // A space above each part but the byline and version under the name.
            const bool under_name = part.kind == Kind::Author || (part.kind == Kind::Fact && (before == Kind::Name || before == Kind::Author));
            lines.push_back({line, style, h, part.kind, first && !lines.empty() && !under_name});
            first = false;
        }
        before = part.kind;
    }
    const float top = zone::picture_y + 2, bottom = float(zone::height) - 4;
    // How many lines fit from each place: the wheel goes as far as shows the last line.
    const float room = bottom - top;
    float below = 0;
    int most = 0;
    for (int n = int(lines.size()) - 1; n >= 0; --n) {
        below += lines[size_t(n)].h + (lines[size_t(n)].gap ? 4 : 0);
        if (below > room) { most = n + 1; break; }
    }
    scroll_most.store(most, std::memory_order_relaxed);
    const int from = std::clamp(int(s.ui.modules_scroll), 0, most);
    p.g.saveState();
    p.g.reduceClipRegion(0, int(top), zone::width, int(bottom - top));
    float y = top;
    for (size_t n = size_t(from); n < lines.size() && y < bottom; ++n) {
        const auto& line = lines[n];
        if (line.gap && n != size_t(from)) y += 4;
        if (y + line.h > bottom + 0.5f) break;
        p.text(line.text, text_x, y, w, line.h, line.style);
        y += line.h;
        if (line.kind == Kind::Job) { // its download as a bar under its words
            const float fill = module_progress(st, m);
            if (fill >= 0) { gauge(p, text_x, y + 1, w, fill, c, 3); y += 6; }
        }
    }
    p.g.restoreState();
    if (most > 0) { // where it is in its words: a bar as long as the share in view
        const float track = bottom - top - 4, x = zone::width - zone::pad - 3;
        const float total = float(lines.size()), shown = track * (total - float(most)) / total;
        p.fill(x, top + 2, 2, track, colour::line, 1);
        p.fill(x, top + 2 + (track - shown) * float(from) / float(most), 2, shown, c, 1);
    }
}

void draw(Paint& p, const Snapshot& s) {
    const bool track = s.ui.plugin_target != UiState::PluginTarget::Effect;
    const auto c = track ? colour_of(s) : colour::text;
    const auto* st = s.modules.get();
    const auto rows = st ? module_rows(*st, s.ui.modules_kind, s.ui.modules_group) : std::vector<unsigned> {};
    const auto folders = st ? module_folders(*st, s.ui.modules_kind, s.ui.modules_group) : std::vector<ModuleFolder> {}; // after them
    const unsigned count = unsigned(rows.size() + folders.size());
    const auto groups = st ? module_groups(*st) : std::vector<std::string> {};
    const juce::String where = s.ui.modules_group && s.ui.modules_group <= groups.size() ? u8(groups[s.ui.modules_group - 1]) : juce::String("Get more");
    Header h = header_of(s);
    h.left.push_back(chip(plugin_target_text(s), c));
    h.left.push_back(pill(count ? where + juce::String::fromUTF8(" \xc2\xb7 ") + juce::String(int(count)) : where, c));
    if (track) h.right.push_back(tag_of(s, s.ui.track));
    frame(p, s, keys_of(s, c), h);
    if (!st) { // not looked at yet
        const float mid = zone::width / 2.0f, y = zone::picture_y + 40;
        icon(p, Icon::Clock, mid - 14, y, 28, colour::dim, 1.4f);
        p.text("LOOKING", 0, y + 36, zone::width, 14, caps_text(colour::dim), juce::Justification::centred);
        return;
    }
    const bool none = !st->live && !st->catalog_at && !count; // no catalog at all
    if (s.ui.modules_offline || (none && !st->refreshing())) {
        draw_offline(p, *st, s.ui.modules_offline, s.ui.modules_trying == 2);
        draw_status(p, *st);
        return;
    }
    if (!count) { // its first catalog on its way, or none of this kind
        const float mid = zone::width / 2.0f, y = zone::picture_y + 40;
        icon(p, none ? Icon::Clock : Icon::Folder, mid - 14, y, 28, colour::dim, 1.4f);
        p.text(none ? juce::String("CHECKING") : "NO " + juce::String(catalog_words(st->plugin_list).things).toUpperCase(), 0, y + 36, zone::width, 14, caps_text(colour::dim), juce::Justification::centred);
        draw_status(p, *st);
        return;
    }
    const unsigned cursor = std::min<unsigned>(s.ui.modules_cursor, count - 1);
    if (s.ui.modules_open && cursor < rows.size()) {
        draw_module(p, s, *st, st->modules[rows[cursor]], c);
        return;
    }
    const PluginRef* ref = plugin_target_ref(s); // the plug-in in the slot now, so its module can say so
    const unsigned first = cursor < 2 ? 0 : std::min(cursor - 2, count > visible ? count - visible : 0);
    for (unsigned row = 0; row < visible && first + row < count; ++row) {
        ListRow r;
        r.accent = c;
        r.current = first + row == cursor;
        const float x = zone::pad, w = zone::width - 2 * zone::pad, y = zone::picture_y + 0.5f + row * (list_row_h + list_row_gap);
        if (first + row >= rows.size()) { // a group's folder, as the picker draws one, and how many it holds
            const auto& folder = folders[first + row - rows.size()];
            r.name = u8(folder.name); r.icon = Icon::Folder; r.fact = juce::String(int(folder.holds)); r.chevron = true;
            list_row(p, x, y, w, r);
            continue;
        }
        const auto& m = st->modules[rows[first + row]];
        r.name = u8(m.name.empty() ? m.id : m.name);
        bool dim = false;
        r.fact = u8(module_fact(*st, m, dim));
        r.dim = dim;
        r.icon = m.support == Support::Yes || m.installed ? Icon::Plug : Icon::PlugBroken;
        if (ref && !m.folder.empty() && ref->path == m.folder) r.fact_icon = Icon::Check; // the one in the slot
        r.played = module_progress(*st, m);
        // A long name beside a download: its step's word goes, then its sizes (the bar under the row says how far).
        const float name_room = w - 9 - 18 - 7 - 6 - (r.fact_icon != Icon::None ? 18 : 0);
        const auto fact_style = plain(colour::sec, type::small, Weight::SemiBold);
        const auto name_style = plain(colour::text, type::floor, Weight::Medium);
        if (r.played >= 0 && r.fact.startsWith("Downloading ") && p.width(r.name, name_style) > name_room - p.width(r.fact, fact_style))
            r.fact = r.fact.fromFirstOccurrenceOf("Downloading ", false, false);
        if (r.played >= 0 && p.width(r.name, name_style) > name_room - p.width(r.fact, fact_style))
            r.fact = juce::String(int(r.played * 100 + 0.5f)) + "%";
        p.g.saveState();
        list_row(p, x, y, w, r);
        p.g.restoreState();
    }
    draw_status(p, *st);
}

void wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (ui.modules_offline) return;
    if (ui.modules_open) { ui.modules_scroll = uint16_t(std::clamp(int(ui.modules_scroll) + delta, 0, scroll_most.load(std::memory_order_relaxed))); return; }
    ui.modules_cursor = uint16_t(std::clamp<int>(ui.modules_cursor + delta, 0, std::max(int(ui.modules_count) - 1, 0)));
}

void push(Context& c) {
    auto& ui = c.ui;
    if (ui.modules_offline) return;
    if (!c.module_in_hand()) { c.open_folder_in_hand(); return; } // a group's
    ui.modules_open = !ui.modules_open; // the module in hand, and back to the list
    ui.modules_scroll = 0;
}

void soft(Context& c, int key) {
    auto& ui = c.ui;
    if (key == 0) {
        if (ui.modules_offline) { ui.modules_offline = false; ui.modules_trying = 0; } // the list as it is
        else if (ui.modules_open) ui.modules_open = false;
        else if (ui.modules_group) c.open_module_group(0); // out of the group's folder, onto its row
        else c.close_modules();
    } else if (key == 1) {
        c.module_remove();
    } else if (key == 2) {
        c.module_b3();
    }
}
} // namespace

const PageSpec modules_page {draw, play_pad, wheel, push, soft, wheel}; // Minus / Plus move the list, as the picker's

} // namespace melodee
