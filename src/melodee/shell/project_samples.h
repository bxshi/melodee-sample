// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include <atomic>
#include <cctype>
#include <cstdio>
#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

// Issue 90: a project keeps its own copy of every sample it plays, as the stock app does. Each save copies the sample
// files its pads play into "<name> Samples" beside the project file (as "<name> Loops" and "<name> Prints"), and the
// file names those copies, so a project still opens after its packs are moved, renamed or deleted. An instrument
// (.sfz, .xpm, .sf2 and the rest) stays where it is: it names other files of its own. Not the stock app's
// "<name>_[ProjectData]": an .xpj of the same name beside it keeps that folder to itself.
namespace melodee {

// The folder beside a project that holds its samples.
inline std::string project_samples_folder(const std::string& project_path) {
    const std::filesystem::path p(project_path);
    return (p.parent_path() / (p.stem().string() + " Samples")).string();
}
// The file a samples folder Melodee made holds: only such a folder has files taken out or is deleted with its project,
// never a folder of that name made by hand.
constexpr const char* samples_folder_mark = ".melodee-samples";
inline bool samples_folder_made(const std::string& folder) {
    std::error_code e;
    return std::filesystem::exists(std::filesystem::path(folder) / samples_folder_mark, e);
}

// The folders beside a project that are its own: its loops (docs/LOOPER.md), its prints (freeze plan F2a, model/print.h),
// its audio tracks' takes (freeze plan F3, model/audio_track.h) and its samples. They are not listed and go wherever
// the project goes.
constexpr std::array<const char*, 4> project_tails {" Loops", " Prints", " Audio", " Samples"};
inline std::filesystem::path project_folder_of(const std::filesystem::path& project, const char* tail) { return project.parent_path() / (project.stem().string() + tail); }
// A project's name is in use where its file is, or one of its folders without it: another project's files, or a folder
// made by hand, which nothing new of that name may write into.
inline bool project_there(const std::filesystem::path& project) {
    std::error_code e;
    if (std::filesystem::exists(project, e)) return true;
    if (project.extension() != ".mldp") return false;
    for (const char* tail : project_tails) if (std::filesystem::exists(project_folder_of(project, tail), e)) return true;
    return false;
}

// One sample slot's file and the copy the project names.
struct CollectedSample {
    unsigned slot = 0;
    std::string from, to; // the same when the file is already the project's own
};

// Where each used slot's file goes in `project_path`'s folder: its own name, numbered ("Kick 2.wav") when another
// file of that name is collected first. A slot `skip` says no to (a file still being written), an instrument, a path
// that is not absolute or a copy's path too long for the file keeps its path.
template <typename Skip>
std::vector<CollectedSample> plan_collect(const Project& project, const std::string& project_path, Skip skip) {
    namespace fs = std::filesystem;
    std::vector<CollectedSample> plan;
    if (project_path.empty()) return plan;
    const fs::path folder(project_samples_folder(project_path));
    std::unordered_map<std::string, std::string> taken; // a copy's name (lower case) and the file it is a copy of
    auto lower = [](std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; };
    // The project's own copies keep their names first, so a file from elsewhere never takes one.
    for (size_t n = 0; n < project.samples.size(); ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || ref.instrument() || ref.path[0] != '/' || skip(unsigned(n))) continue;
        const fs::path path(ref.path);
        if (path.parent_path() == folder) taken.emplace(lower(path.filename().string()), ref.path);
    }
    for (size_t n = 0; n < project.samples.size(); ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || ref.instrument() || ref.path[0] != '/' || skip(unsigned(n))) continue;
        const fs::path path(ref.path);
        if (path.parent_path() == folder) { plan.push_back({unsigned(n), ref.path, ref.path}); continue; }
        const std::string stem = path.stem().string(), ext = path.extension().string();
        std::string name = path.filename().string();
        for (unsigned k = 2; k < 1000; ++k) {
            auto at = taken.find(lower(name));
            if (at == taken.end() || at->second == ref.path) break; // free, or this file's copy already
            name = stem + " " + std::to_string(k) + ext;
        }
        const std::string to = (folder / name).string();
        if (to.size() >= sizeof(SampleRef::path)) continue;
        taken.emplace(lower(name), ref.path);
        plan.push_back({unsigned(n), ref.path, to});
    }
    return plan;
}

// Issue 185: a slot no pad plays, kept for an undo alone (`played` says no), is left out of the plan, so an earlier trim
// is not copied; its name in the folder stays its own (plan_collect gave it one), so no other file is taken for its
// copy. One whose file is in the project's folder already stays there while an undo could play it.
inline void leave_unplayed(std::vector<CollectedSample>& plan, const std::array<bool, sample_slots>& played) {
    plan.erase(std::remove_if(plan.begin(), plan.end(), [&](const CollectedSample& c) { return c.from != c.to && !played[c.slot % sample_slots]; }), plan.end());
}

// The slots `played` says no to emptied while the project's file is written, so it names no file only an undo needs;
// give_back() puts them back in the open project.
struct UnplayedSample {
    unsigned slot = 0;
    SampleRef ref;
    SampleChop chop;
};
inline std::vector<UnplayedSample> take_unplayed(Project& project, const std::array<bool, sample_slots>& played) {
    std::vector<UnplayedSample> left;
    for (unsigned n = 0; n < sample_slots; ++n) {
        if (played[n] || !project.samples[n].used()) continue;
        left.push_back({n, project.samples[n], project.chops[n]});
        project.samples.edit(n) = SampleRef {};
        if (project.chops[n].used()) project.chops.edit(n) = SampleChop {};
    }
    return left;
}
inline void give_back(Project& project, const std::vector<UnplayedSample>& left) {
    for (const auto& u : left) {
        project.samples.edit(u.slot) = u.ref;
        if (u.chop.used()) project.chops.edit(u.slot) = u.chop;
    }
}

// The project's slots set to the copies in `plan`; with `back`, set back to the files they were copied from.
inline void name_copies(Project& project, const std::vector<CollectedSample>& plan, bool back = false) {
    for (const auto& c : plan) {
        const std::string& path = back ? c.from : c.to;
        std::snprintf(project.samples.edit(c.slot).path, sizeof(SampleRef::path), "%s", path.c_str());
    }
}

// A project opened from `project_path`: a sample whose file is not where the project names it, but whose name is in
// the project's own folder (the project moved or renamed with it, or opened from a copy), played from there. True
// when one was. A file not saved since it was renamed or copied names the old folder throughout: its own copies are
// played then too when another project has that folder now, with a sample of the same name.
inline bool samples_in_project_now(Project& project, const std::string& project_path) {
    namespace fs = std::filesystem;
    if (project_path.empty()) return false;
    const fs::path folder(project_samples_folder(project_path));
    std::error_code e;
    if (!fs::is_directory(folder, e)) return false;
    bool saved_here = !samples_folder_made(folder.string()), moved = false;
    for (size_t n = 0; n < project.samples.size() && !saved_here; ++n)
        saved_here = project.samples[n].used() && fs::path(project.samples[n].path).parent_path() == folder;
    for (size_t n = 0; n < project.samples.size(); ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || ref.instrument() || ref.path[0] != '/') continue;
        const fs::path path(ref.path);
        if (path.parent_path() == folder) continue;
        if (fs::exists(path, e) && (saved_here || !samples_folder_made(path.parent_path().string()))) continue;
        const fs::path here = folder / path.filename();
        if (here.string().size() >= sizeof(SampleRef::path) || !fs::exists(here, e)) continue;
        std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "%s", here.string().c_str());
        moved = true;
    }
    return moved;
}

// The open project renamed or moved from `from` to `to`: its samples in its own folder named where that folder went.
inline void samples_follow_project(Project& project, const std::string& from, const std::string& to) {
    namespace fs = std::filesystem;
    if (from.empty() || to.empty() || from == to) return;
    const fs::path before(project_samples_folder(from)), after(project_samples_folder(to));
    for (size_t n = 0; n < project.samples.size(); ++n) {
        const auto& ref = project.samples[n];
        if (!ref.used() || fs::path(ref.path).parent_path() != before) continue;
        const std::string now = (after / fs::path(ref.path).filename()).string();
        if (now.size() < sizeof(SampleRef::path)) std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "%s", now.c_str());
    }
}

// Issue 90: a project opened with samples not where it names them, nor in its own folder (moved before it kept
// copies): the files of those names looked for on the card. Each found file replaces the missing one.
struct RelinkedSample {
    std::string from, to;
};

// Whether a sample's file is not where it is named: plain files only (an instrument names files of its own).
inline bool sample_missing(const SampleRef& ref) {
    std::error_code e;
    return ref.used() && !ref.instrument() && ref.path[0] == '/' && !std::filesystem::exists(ref.path, e);
}

// The sample files `project` names that are not on the card.
inline std::vector<std::string> missing_samples(const Project& project) {
    std::vector<std::string> missing;
    for (size_t n = 0; n < project.samples.size(); ++n) {
        const auto& ref = project.samples[n];
        if (!sample_missing(ref)) continue;
        if (std::find(missing.begin(), missing.end(), ref.path) == missing.end()) missing.emplace_back(ref.path);
    }
    return missing;
}

// Each of `missing` looked for under `top` by its name, in any case. Of several files of that name, the one whose
// folders match most of the missing file's last folders wins ("Packs/X/Kick.wav" moved to "User/X/Kick.wav": X
// matches), then the shorter path. Dot folders and the system's own are not looked in; `stop` ends the walk early,
// and it ends after `limit` entries.
inline std::vector<RelinkedSample> find_moved_samples(const std::string& top, const std::vector<std::string>& missing,
                                                     const std::atomic<bool>* stop = nullptr, size_t limit = 500000) {
    namespace fs = std::filesystem;
    auto lower = [](std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; };
    std::unordered_map<std::string, std::vector<std::string>> found; // a wanted name (lower case): files of that name
    for (const auto& m : missing) found.emplace(lower(fs::path(m).filename().string()), std::vector<std::string> {});
    std::vector<RelinkedSample> out;
    if (top.empty() || found.empty()) return out;
    std::error_code e;
    fs::recursive_directory_iterator walk(top, fs::directory_options::skip_permission_denied, e), end;
    size_t seen = 0;
    for (; !e && walk != end && seen < limit; walk.increment(e), ++seen) {
        if (stop && stop->load(std::memory_order_relaxed)) return out;
        const auto& path = walk->path();
        const std::string name = path.filename().string();
        std::error_code d;
        if (walk->is_directory(d)) {
            if (name.empty() || name[0] == '.' || name == "System Volume Information" || name == "LOST.DIR" || name == "$RECYCLE.BIN")
                walk.disable_recursion_pending();
            continue;
        }
        if (auto at = found.find(lower(name)); at != found.end() && path.string().size() < sizeof(SampleRef::path)) at->second.push_back(path.string());
    }
    for (const auto& m : missing) {
        const fs::path gone(m);
        const auto& files = found[lower(gone.filename().string())];
        int best_score = -1;
        std::string best;
        for (const auto& f : files) {
            int score = 0;
            fs::path a = gone.parent_path(), b = fs::path(f).parent_path();
            for (int k = 0; k < 4 && !a.filename().empty() && !b.filename().empty() && lower(a.filename().string()) == lower(b.filename().string()); ++k) {
                ++score;
                a = a.parent_path();
                b = b.parent_path();
            }
            if (score > best_score || (score == best_score && f.size() < best.size())) { best_score = score; best = f; }
        }
        if (!best.empty()) out.push_back({m, best});
    }
    return out;
}

} // namespace melodee
