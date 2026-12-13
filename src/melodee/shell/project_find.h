// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/name_entry.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// FIND in the project list (issue 94): every project on the drive in view, in folders too, by a part of its name.
namespace melodee {

struct ProjectFound {
    std::string path;
    std::string folder; // as the project list names it (ProjectStore::list)
    std::string name;
    int64_t modified = 0;
};

struct FindRow { std::string name, folder; unsigned at = 0, length = 0; }; // `at`, `length`: what was found in the name; one in view on the sheet

// What is asked for: the text, and for each character the key it was typed with (NameEntry::by; empty: none was). A
// key asks for any of its characters, so one tap a letter finds a name (3 7: DRIVE, ERASE).
struct FindQuery {
    std::string text, by;
    unsigned lead = 0; // spaces taken off the front
    FindQuery(std::string_view typed, std::string_view keys = {}) : text(typed), by(keys) {
        by.resize(text.size());
        while (!text.empty() && text.back() == ' ') { text.pop_back(); by.pop_back(); }
        while (lead < text.size() && text[lead] == ' ') ++lead;
        text.erase(0, lead); by.erase(0, lead);
        for (char& c : text) c = NameEntry::upper(c);
    }
    bool is(size_t n, char c) const {
        c = NameEntry::upper(c);
        const unsigned key = uint8_t(by[n]) & NameEntry::by_pad;
        return key ? c && std::strchr(NameEntry::keys[(key - 1) % 16], c) != nullptr : c == text[n];
    }
};
struct FindMatch { unsigned rank = 3; size_t at = 0; }; // 0 the name starts with it, 1 a word does, 2 elsewhere, 3 not found

// Two keys or fewer find the starts of words alone: elsewhere they fit nearly every name.
inline FindMatch find_in(std::string_view name, const FindQuery& want) {
    size_t keys = 0;
    for (char k : want.by) keys += k != 0;
    const unsigned worst = keys && want.text.size() < 3 ? 1 : 2;
    FindMatch best;
    for (size_t at = 0; at + want.text.size() <= name.size() && best.rank; ++at) {
        size_t n = 0;
        while (n < want.text.size() && want.is(n, name[at + n])) ++n;
        if (n < want.text.size()) continue;
        const unsigned rank = !at ? 0 : !std::isalnum(static_cast<unsigned char>(name[at - 1])) ? 1 : 2;
        if (rank <= worst && rank < best.rank) best = {rank, at};
    }
    return best;
}

// The projects whose name holds it (capitals and spaces around it do not matter), as places in `all`: names that
// start with it, then those with a word that does, then the rest; the newest first in each. No text: every project.
inline std::vector<uint32_t> find_projects(const std::vector<ProjectFound>& all, const FindQuery& want) {
    struct Hit { uint32_t at; unsigned rank; };
    std::vector<Hit> hits;
    for (uint32_t n = 0; n < all.size(); ++n)
        if (const auto match = find_in(all[n].name, want); match.rank < 3) hits.push_back({n, match.rank});
    // By keys, inside a word only when none starts with them: the list gets shorter with each tap.
    const bool keys = std::any_of(want.by.begin(), want.by.end(), [](char k) { return k != 0; });
    if (keys && std::any_of(hits.begin(), hits.end(), [](const Hit& h) { return h.rank < 2; }))
        hits.erase(std::remove_if(hits.begin(), hits.end(), [](const Hit& h) { return h.rank == 2; }), hits.end());
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        return a.rank != b.rank ? a.rank < b.rank : all[a.at].modified > all[b.at].modified;
    });
    std::vector<uint32_t> out;
    for (const auto& h : hits) out.push_back(h.at);
    return out;
}
inline std::vector<uint32_t> find_projects(const std::vector<ProjectFound>& all, std::string_view text) { return find_projects(all, FindQuery(text)); }

// What FIND's sheet asks for, and that as a mark: the same whichever of its letters a key shows.
inline FindQuery asked(const NameEntry& e) { return {{e.text, e.length}, {reinterpret_cast<const char*>(e.by), e.length}}; }
inline std::string asked_mark(const NameEntry& e) {
    std::string mark;
    for (unsigned n = 0; n < e.length; ++n) { const uint8_t key = e.by[n] & NameEntry::by_pad; mark += key ? char(key) : e.text[n]; }
    return mark;
}
// The keys' letters as the best match has them.
inline void show_letters(NameEntry& e, std::string_view name) {
    const FindQuery want = asked(e);
    const auto match = find_in(name, want);
    if (match.rank > 2) return;
    for (size_t n = 0; n < want.text.size(); ++n) if (want.by[n]) e.text[want.lead + n] = NameEntry::upper(name[match.at + n]);
}

} // namespace melodee
