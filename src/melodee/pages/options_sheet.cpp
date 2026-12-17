// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A device's options over the page (shell/options_sheet.h): its rows as a list, the one in hand lit. B1 BACK, B3 DO.
#include "melodee/pages/common.h"
#include "melodee/pages/page.h"
#include "melodee/shell/options_sheet.h"
#include "melodee/ui/widgets.h"

namespace melodee {
using namespace ui;

void draw_options(Paint& p, const Snapshot& s) {
    const auto rows = option_rows(s.project, s.ui, &s.pattern);
    p.fill(0, 0, zone::width, zone::height, colour::bg);
    Header h = header_of(s);
    h.left.clear(); h.right.clear(); h.lead = 0;
    h.left.push_back(chip(juce::String(options_title(s.ui.options)).toUpperCase(), colour::text));
    h.right.push_back(tag_of(s, s.ui.track));
    SoftKeys keys {{"BACK", "", "DO"}, -1, colour_of(s), {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    frame(p, s, keys, h);
    constexpr unsigned shown = 5; // as many as fit, the one in hand among them
    const unsigned first = s.ui.options_row >= shown ? s.ui.options_row - shown + 1 : 0;
    for (unsigned n = first; n < rows.count && n < first + shown; ++n) {
        ListRow r;
        r.current = n == s.ui.options_row;
        r.name = juce::String(rows.names[n]);
        list_row(p, zone::pad, zone::picture_y + 0.5f + (n - first) * (list_row_h + list_row_gap), zone::width - 2 * zone::pad, r);
    }
}

} // namespace melodee
