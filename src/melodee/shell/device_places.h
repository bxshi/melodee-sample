// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/app_profile.h"
#include "melodee/shell/drum_rack.h"
#include <string>
#include <vector>

// Folders off the card that a device has sounds in, as rows at the card's top in the sample browser, after STARRED and
// RECENT: on Ableton Move its User Library, its Core Library and its user data, with the Drum Rack presets in them
// listed as kits (melodee-move names them, before the app starts). The MPC and the Brick have none; what the MPC has
// off the card is its internal drive (Drive in sample_library.h).
namespace melodee {

struct DevicePlace {
    std::string name;      // the row, in capitals
    std::string path;      // the folder, with no slash at its end
    bool writable = false; // Erase deletes in it and Chop writes its slices into its files
};
struct DevicePlaces {
    std::vector<DevicePlace> rows; // in the browser's order
    AbletonLibraries ableton;      // where a Drum Rack preset's samples are; empty: no preset is listed
    bool kits() const { return !ableton.core.empty() || !ableton.user.empty(); }
};

inline DevicePlaces& device_places() {
    static DevicePlaces places;
    return places;
}
// The device's, set once before the app starts (a static initializer of its driver).
inline void set_device_places(const DevicePlaces& places) { device_places() = places; }
// The profile on this device: Ableton Move, the one with Ableton's libraries, has no drawing of the MIDI FX page
// (move_screens/). Called once, as the app starts (MelodeeApp): before the input and screen threads. The plug-in
// rack's and the print engine's run already; neither reads midi_fx.
inline void fit_profile(AppProfile& profile) { if (device_places().kits()) profile.midi_fx = profile.record_notes = false; }

// `path` is `folder` or lies in it.
inline bool path_within(const std::string& path, const std::string& folder) {
    if (folder.empty() || path.size() < folder.size() || path.compare(0, folder.size(), folder)) return false;
    return path.size() == folder.size() || path[folder.size()] == '/' || folder.back() == '/';
}
// The same on a card, whose names are the same in other letters (A to Z).
inline std::string card_letters(std::string path) {
    for (auto& c : path) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return path;
}
inline bool same_on_card(const std::string& a, const std::string& b) { return a.size() == b.size() && card_letters(a) == card_letters(b); }
inline bool within_on_card(const std::string& path, const std::string& folder) { return path_within(card_letters(path), card_letters(folder)); }
// The place `path` is in, the innermost where one holds another; nullptr: in none.
inline const DevicePlace* place_of(const std::string& path) {
    const DevicePlace* found = nullptr;
    for (const auto& place : device_places().rows)
        if (path_within(path, place.path) && (!found || place.path.size() > found->path.size())) found = &place;
    return found;
}
// In a place Melodee only reads. The card's own files are never, though a place may hold the card's folder.
inline bool in_read_only_place(const std::string& path, const std::string& card_top) {
    if (path_within(path, card_top)) return false;
    const DevicePlace* place = place_of(path);
    return place && !place->writable;
}

} // namespace melodee
