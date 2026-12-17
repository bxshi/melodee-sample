// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include "melodee/shell/name_entry.h"
#include <array>

// K1 on the Name sheet: ready names for what is being named, the one made
// for it first (a free project name, the sound's own name, the marker's),
// then that with its number one up.
namespace melodee {

constexpr unsigned max_suggestions = 12;
inline unsigned name_suggestions(const NameEntry& e, std::array<const char*, max_suggestions>& out) {
    unsigned n = 0;
    if (e.first_suggestion[0]) out[n++] = e.first_suggestion;
    if (e.next_number[0]) out[n++] = e.next_number;
    static const char* const projects[] {"Sketch", "Demo", "Beat", "Jam", "Live set", "Idea"};
    static const char* const sounds[] {"BASS", "LEAD", "PAD", "KEYS", "PLUCK", "BRASS", "FX"};
    static const char* const banks[] {"DRUMS", "BREAK", "PERC", "CHOPS", "VOX", "FX"};
    static const char* const tracks[] {"DRUMS", "BASS", "KEYS", "LEAD", "PAD", "VOX", "GUITAR", "FX"};
    auto add = [&](const char* const* list, unsigned count) { for (unsigned k = 0; k < count && n < max_suggestions; ++k) out[n++] = list[k]; };
    switch (e.target) {
    case NameTarget::Marker: case NameTarget::Scene: add(Song::marker_names, Song::marker_name_count); break; // a scene: a part
    case NameTarget::Sound: add(sounds, 7); break;
    case NameTarget::Bank: case NameTarget::Kit: add(banks, 6); break;
    case NameTarget::Track: add(tracks, 8); break;
    case NameTarget::ProjectFolder: case NameTarget::ProjectFind: // a folder keeps its ready name
    case NameTarget::None: case NameTarget::Sample: case NameTarget::SampleAs: break; // a sample keeps its own name first
    case NameTarget::Plugin: break; // a plug-in's page: its own text alone
    default: add(projects, 6); break;
    }
    return n;
}

} // namespace melodee
