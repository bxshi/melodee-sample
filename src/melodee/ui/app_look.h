// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/ui/chrome.h"
#include "melodee/ui/knobs.h"
#include "melodee/ui/widgets.h"
#include <array>

namespace melodee { struct Snapshot; }

// An app built from Melodee's code with a screen frame of its own (sample-purist's Purist) sets these once, before
// anything is drawn: each one set draws that piece in place of Melodee's, on every page. Melodee sets none.
namespace melodee::ui {

struct AppLook {
    void (*soft_keys)(Paint&, const SoftKeys&) = nullptr;                   // the B1-B3 row
    void (*header)(Paint&, const Header&) = nullptr;                        // the row under it
    void (*knob_strip)(Paint&, const std::array<KnobCard, 3>&) = nullptr;   // the K1-K3 cards
    void (*confirm_sheet)(Paint&, const ConfirmSheet&) = nullptr;           // a question before a loss
    bool (*name_sheet)(Paint&, const melodee::Snapshot&) = nullptr;         // the Name sheet, where it returns true
};

inline AppLook& app_look() {
    static AppLook look;
    return look;
}
// Melodee's own key row, with its marks: false in an app that draws the row itself.
inline bool own_marks() { return !app_look().soft_keys; }

} // namespace melodee::ui
