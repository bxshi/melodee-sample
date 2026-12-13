// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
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

struct FindRow { std::string name, folder; }; // one in view on the sheet

// The projects whose name holds `text` (capitals and spaces around it do not matter), as places in `all`: names that
// start with it, then those with a word that does, then the rest; the newest first in each. No text: every project.
inline std::vector<uint32_t> find_projects(const std::vector<ProjectFound>& all, std::string_view text) {
    auto small = [](std::string_view s) {
        std::string out(s);
        for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    const std::string want = small(text);
    struct Hit { uint32_t at; unsigned rank; };
    std::vector<Hit> hits;
    for (uint32_t n = 0; n < all.size(); ++n) {
        const std::string name = small(all[n].name);
        unsigned rank = 3;
        for (size_t at = name.find(want); at != std::string::npos && rank; at = name.find(want, at + 1)) {
            const bool word = !at || !std::isalnum(static_cast<unsigned char>(name[at - 1]));
            rank = std::min(rank, !at ? 0u : word ? 1u : 2u);
        }
        if (rank < 3) hits.push_back({n, rank});
    }
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        return a.rank != b.rank ? a.rank < b.rank : all[a.at].modified > all[b.at].modified;
    });
    std::vector<uint32_t> out;
    for (const auto& h : hits) out.push_back(h.at);
    return out;
}

} // namespace melodee
