// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/ui/chrome.h"
#include "melodee/shell/key_marks.h"
#include "melodee/ui/app_look.h"
#include "melodee/ui/knobs.h"
#include <algorithm>

namespace melodee::ui {
namespace {
constexpr float item_h = 15; // a pill or chip: capitals with 2 px above and below
constexpr float pill_edges = 8; // beside its text, both sides
constexpr float item_gap = 4, sides_gap = 2; // after each item; at least, between the left items and the right
constexpr float header_mid = zone::header_y + zone::header_h / 2.0f;

} // namespace

float glyph_width(Glyph g) { return g == Glyph::Duck ? 16 : g == Glyph::Push ? 10 : 8; }

void draw_glyph(Paint& p, Glyph g, float x, float cy, juce::Colour c) {
    switch (g) {
    case Glyph::Led: p.circle(x + 4, cy, 3.5f, c); break;
    case Glyph::LedOff: p.g.setColour(c); p.g.drawEllipse(x + 0.75f, cy - 3.25f, 6.5f, 6.5f, 1.3f); break;
    case Glyph::Duck: { // level at the top, a quick dip, a slow climb back
        juce::Path path;
        float top = cy - 4.5f, foot = cy + 4.5f;
        path.startNewSubPath(x, top); path.lineTo(x + 4, top); path.lineTo(x + 4.5f, foot);
        path.cubicTo(x + 7.5f, foot, x + 9, top + 1, x + 16, top); // the slow climb of a release
        p.g.setColour(c); p.g.strokePath(path, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        break;
    }
    case Glyph::Push: p.g.setColour(c); p.g.drawEllipse(x + 0.75f, cy - 4.25f, 8.5f, 8.5f, 1.3f); p.circle(x + 5, cy, 1.8f, c); break;
    }
}

namespace {
// Draws one header item with its left edge at x; returns its width.
float item(Paint& p, const HeaderItem& it, float x, bool measure_only) {
    using Kind = HeaderItem::Kind;
    float top = header_mid - item_h / 2;
    switch (it.kind) {
    case Kind::Pill:
    case Kind::Chip: {
        auto style = caps_text(it.kind == Kind::Pill ? it.colour : colour::bg);
        bool glyph = it.icon != Icon::None;
        float tw = it.text.isEmpty() ? 0 : p.width(it.text, style);
        float gw = glyph ? 10 + (tw > 0 ? 3 : 0) : 0;
        float w = gw + tw + pill_edges;
        // A chip's second part, 2 px after it: a play glyph and its text on its own fill.
        const bool then = it.kind == Kind::Chip && it.then.isNotEmpty();
        const float tw2 = then ? p.width(it.then, style) : 0, w2 = then ? 10 + 3 + tw2 + pill_edges : 0;
        if (!measure_only) {
            p.fill(x, top, w, item_h, it.kind == Kind::Pill ? colour::surf : it.colour, 3);
            if (glyph && it.icon == Icon::DeepSnow && it.kind == Kind::Chip) deep_snow(p, x + 4, header_mid - 5, 10, colour::bg, it.colour, 1.5f); // on the chip's fill
            else if (glyph) icon(p, it.icon, x + 4, header_mid - 5, 10, style.colour, 1.5f);
            if (tw > 0) p.text(it.text, x + 4 + gw, top, tw + 1, item_h, style);
            if (then) {
                const float x2 = x + w + 2;
                p.fill(x2, top, w2, item_h, it.then_colour, 3);
                icon(p, Icon::Play, x2 + 4, header_mid - 5, 10, style.colour, 1.5f);
                p.text(it.then, x2 + 4 + 13, top, tw2 + 1, item_h, style);
            }
        }
        return then ? w + 2 + w2 : w;
    }
    case Kind::Text: {
        auto style = plain(it.colour, type::body, Weight::Medium);
        float w = p.width(it.text, style);
        if (!measure_only) p.text(it.text, x, top, w + 1, item_h, style);
        return w;
    }
    case Kind::Tag: {
        auto number = juce::String(it.track);
        auto engine = caps_text(it.colour), name = plain(colour::text, type::body, Weight::Medium);
        float ew = it.engine.isEmpty() ? 0 : p.width(it.engine, engine), nw = p.width(it.text, name);
        auto digits = plain(colour::bg, type::small, Weight::Bold);
        float box = std::max(item_h, p.width(number, digits) + 6);
        float w = box + (ew > 0 ? 4 + ew : 0) + (nw > 0 ? 4 + nw : 0);
        if (!measure_only) {
            p.fill(x, top, box, item_h, it.colour, 3);
            p.text(number, x, top, box, item_h, digits, juce::Justification::centred);
            float at = x + box + 4;
            if (ew > 0) { p.text(it.engine, at, top, ew + 1, item_h, engine); at += ew + 4; }
            if (nw > 0) p.text(it.text, at, top, nw + 1, item_h, name);
        }
        return w;
    }
    case Kind::Sign:
        if (!measure_only) draw_glyph(p, it.glyph, x, header_mid, it.colour);
        return glyph_width(it.glyph);
    }
    return 0;
}

Paint::Text bpm_text() { return plain(colour::text, type::bpm, Weight::Medium); }
// Where the chips start: after the transport sign and the tempo.
float chips_x(Paint& p, const Header& h) { return zone::pad + 13 + p.width(h.bpm, bpm_text()) + 5; }
// The items' widths, the gap after each with them.
float row_width(Paint& p, const std::vector<HeaderItem>& items) {
    float total = 0;
    for (const auto& it : items) total += item(p, it, 0, true) + item_gap;
    return total;
}
float right_width(Paint& p, const std::vector<HeaderItem>& items) { return std::max(0.0f, row_width(p, items) - item_gap); } // none after the last
} // namespace

void soft_keys(Paint& p, const SoftKeys& keys) {
    if (auto* seen = controls_sink()) { // the preview's controls audit
        seen->keys_drawn = true;
        seen->keys = keys.labels;
        for (size_t k = 0; k < 3; ++k) seen->back[k] = keys.icons[k] == KeyIcon::Back;
        seen->active = keys.active; seen->dots = keys.dots; seen->dot_at = keys.dot_at; seen->toggles = keys.toggles; seen->lit = keys.lit;
        seen->shift = keys.shift;
    }
    if (const auto own = app_look().soft_keys) { own(p, keys); return; } // an app's own row (ui/app_look.h)
    float column = zone::width / 3.0f;
    // One baseline on every page: labels sit up to leave the page dots room, dots or none, so moving between a page
    // with dots and one without moves no label (issue 120).
    float label_y = zone::soft_y - 3.0f, mid = label_y + zone::soft_h / 2.0f;
    for (int n = 0; n < 3; ++n) {
        size_t k = size_t(n);
        bool toggle = (keys.toggles >> n) & 1, lit = (keys.lit >> n) & 1;
        bool on = n == keys.active || lit;
        float x = n * column, cx = x + column / 2;
        // The page's own key, or a lit key that is no toggle: a bar drawn from above the edge (only the lower corners
        // show). A toggle that is the page's own key (Stage's FOLLOW, ARP) has both, its bar and its LED.
        if (n == keys.active || (lit && !toggle)) p.fill(cx - 15, -2, 30, 4, keys.accent, 1.5f);
        const auto& text = keys.labels[k];
        auto tint = keys.tints[k];
        const bool bright = on || ((keys.bright >> n) & 1), arrow = (keys.shift >> n) & 1;
        auto style = caps_text(!tint.isTransparent() ? tint : bright ? colour::text : colour::mid, type::soft);
        // The glyph: Back and Check from the key's icon, else any glyph the page gives it.
        Icon glyph = keys.icons[k] == KeyIcon::Back ? Icon::Back : keys.icons[k] == KeyIcon::Check ? Icon::Check : keys.glyphs[k];
        bool has_glyph = glyph != Icon::None;
        float tw = text.isEmpty() ? 0 : p.width(text, style);
        bool has_after = keys.after[k] != Icon::None;
        float gw = has_glyph ? 10.5f + (tw > 0 ? 3.5f : 0) : 0, lw = toggle ? 4 + 6 : 0, aw = has_after ? 3.5f + 10.5f : 0;
        float sw = arrow ? 7 + (gw + tw + aw + lw > 0 ? 4 : 0) : 0; // the Shift arrow, alone on a key with no other job
        if (has_glyph && tw > 0 && gw + tw + aw + lw + sw > key_group_max) { has_glyph = false; gw = 0; } // too wide: the glyph goes, never the label
        const float group = gw + tw + aw + lw + sw, left = cx - group / 2;
        if (auto* seen = controls_sink()) seen->group[k] = group;
        if (has_glyph) icon(p, glyph, left, mid - 5.5f, 10.5f, style.colour, 1.5f);
        if (tw > 0) p.text(text, left + gw, label_y, tw + 1, zone::soft_h, style);
        if (has_after) icon(p, keys.after[k], left + gw + tw + 3.5f, mid - 5.5f, 10.5f, style.colour, 1.5f);
        if (toggle) { // the LED: lit in its colour while on, a ring while off
            float lx = left + gw + tw + aw + 4 + 3;
            if (lit) p.circle(lx, mid, 3, keys.leds[k]);
            else { p.g.setColour(colour::dim); p.g.drawEllipse(lx - 2.6f, mid - 2.6f, 5.2f, 5.2f, 1.1f); }
        }
        if (arrow) shift_mark(p, left + group - 7, mid - 4, keys.shift_held ? keys.accent : colour::mid, keys.shift_held);
        unsigned dots = keys.dots[k];
        if (dots > 1) { // 3 px dots, 3 px apart; the page in view 7 px wide, in the accent on a bright key
            const unsigned at = keys.dot_at[k]; // no_dot: none of its pages is in view
            float dw = dots * 3.0f + (dots - 1) * 3.0f + (at < dots ? 4 : 0), dx = cx - dw / 2;
            for (unsigned d = 0; d < dots; ++d) {
                const float w = d == at ? 7 : 3;
                auto c = d == at ? (bright ? keys.accent : colour::mid) : bright ? colour::mid : colour::dim;
                p.fill(dx, zone::soft_h - 6.0f, w, 3, c, 1.5f);
                dx += w + 3;
            }
        }
    }
}

void header(Paint& p, const Header& h) {
    if (const auto own = app_look().header) { own(p, h); return; } // an app's own row (ui/app_look.h)
    auto tempo = bpm_text();
    // Two chips at most: the state chips come first (header_of), a page's own after them.
    std::vector<HeaderItem> left(h.left.begin(), h.left.begin() + std::min<size_t>(h.left.size(), 2));
    float start = chips_x(p, h);
    auto left_width = [&] { return row_width(p, left); };
    auto right_items = h.right;
    float right = zone::width - zone::pad, total = right_width(p, right_items);
    auto fits = [&] { return start + left_width() + sides_gap <= right - total; };
    // When both sides do not fit, the track tag gives up its engine name
    // first, then its sound name; its numbered box always stays.
    if (!fits())
        for (auto& it : right_items) if (it.kind == HeaderItem::Kind::Tag) it.engine = {};
    total = right_width(p, right_items);
    if (!fits())
        for (auto& it : right_items) if (it.kind == HeaderItem::Kind::Tag) it.text = {};
    total = right_width(p, right_items);
    // Still too wide (a long folder, sample or track name): an item its page marked spare is left out, the right
    // side's first, then the left's, last first, rather than run under the tag; what is shown is never cut.
    for (size_t n = right_items.size(); n-- > 0 && !fits();)
        if (right_items[n].spare) { right_items.erase(right_items.begin() + std::ptrdiff_t(n)); total = right_width(p, right_items); }
    for (size_t n = left.size(); n-- > 0 && !fits();)
        if (left[n].spare) left.erase(left.begin() + std::ptrdiff_t(n));
    for (auto& it : left) // and a pill with a shorter way to say it says that ("Velvet Organs" without its count)
        if (!fits() && it.shorter.isNotEmpty()) it.text = it.shorter;
    if (!fits()) // nothing is cut: the row that does not fit is said, by its last chip (a notice)
        report_text_issue({left.empty() ? juce::String("header") : left.back().text, type::floor, start + left_width() + total, right - zone::pad, "header row"});
    float x = zone::pad;
    { // transport: the red dot while recording (no word), a red ring while armed, a play triangle, a stop square
        if (h.recording) {
            p.circle(x + 4, header_mid, 3.6f, colour::rec);
        } else if (h.armed) {
            p.g.setColour(colour::rec);
            p.g.drawEllipse(x + 0.6f, header_mid - 3.4f, 6.8f, 6.8f, 1.5f);
        } else if (h.playing) {
            juce::Path tri;
            tri.addTriangle(x + 1, header_mid - 3.75f, x + 1, header_mid + 3.75f, x + 7.5f, header_mid);
            p.g.setColour(colour::text); p.g.fillPath(tri);
        } else {
            p.fill(x + 1, header_mid - 3, 6, 6, colour::mid, 1);
        }
        p.text(h.bpm, x + 13, zone::header_y, 50, zone::header_h, tempo);
    }
    x = start;
    for (const auto& it : left) x += item(p, it, x, false) + item_gap;
    float at = right - total;
    for (const auto& it : right_items) at += item(p, it, at, false) + item_gap;
}

float header_room(Paint& p, const Header& h) {
    auto right = h.right;
    for (auto& it : right) if (it.kind == HeaderItem::Kind::Tag) { it.engine = {}; it.text = {}; }
    return zone::width - zone::pad - right_width(p, right) - chips_x(p, h) - row_width(p, h.left) - (pill_edges + item_gap) - sides_gap;
}

} // namespace melodee::ui
