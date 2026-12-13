// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Stems (src/melodee/shell/stems.h) with stand-ins for the separating program: shell scripts that take its
// arguments, print its lines and write its four files. A job copies the program into its work folder, gives it the
// model and the sample as a WAV file, writes what it made, or some of it mixed, to the paths asked for at the sample's
// length and leaves nothing else behind; a job cancelled, a program that fails, one that makes too little and one that is not there each say so
// and leave no file. A BEST job hands the program "best" after the file; the others hand it nothing more.
#include "melodee/shell/stems.h"
#include "melodee/engine/sample_data.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace melodee;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}

std::string script(const fs::path& folder, const char* name, const char* body) {
    const auto path = folder / name;
    std::ofstream(path) << "#!/bin/sh\n" << body;
    fs::permissions(path, fs::perms::owner_all);
    return path.string();
}

constexpr uint32_t frames = 88200; // 2 s

StemsJob job(const fs::path& folder, const std::string& engine, const char* name, uint32_t length = frames) {
    StemsJob j;
    j.engine = engine;
    j.model = (folder / "model.f16").string();
    j.work = (folder / "work").string();
    j.left.resize(length);
    j.right.resize(length);
    for (uint32_t n = 0; n < length; ++n) {
        j.left[n] = 0.5f * std::sin(float(n) * 0.05f);
        j.right[n] = 0.25f * std::sin(float(n) * 0.031f);
    }
    for (unsigned n = 0; n < stem_count; ++n) j.paths[n] = (folder / "Stems" / (std::string(name) + " " + stem_name(n) + ".wav")).string();
    return j;
}

// The job's result, waited for at most `seconds`.
bool finished(StemSeparator& separator, StemsResult& out, unsigned seconds) {
    for (unsigned n = 0; n < seconds * 100; ++n) {
        if (separator.take(out)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

// The stems of the stand-in whose stems differ: each a sine of its own, left and right. Together they pass full scale.
// MUSIC ends early: the rest of it is silence.
constexpr uint32_t music_frames = frames - 1000;
float stem_at(unsigned stem, unsigned side, uint32_t f) {
    static constexpr float level[stem_count] = {0.5f, 0.4f, 0.35f, 0.3f}, step[stem_count] = {0.05f, 0.013f, 0.031f, 0.11f};
    if (stem == 2 && f >= music_frames) return 0;
    return level[stem] * std::sin(float(f) * step[stem] + (side ? 0.7f : 0.0f));
}

// A job for one make: its files named as the library names them, the paths past them `beyond`.
StemsJob make_job(const fs::path& folder, const std::string& engine, const char* name, StemsMake make, const std::string& beyond = {}) {
    auto j = job(folder, engine, name);
    j.parts = stems_parts(make);
    for (unsigned n = 0; n < stem_count; ++n)
        j.paths[n] = n < j.parts.count ? (folder / "Stems" / (std::string(name) + " " + stems_part_suffix(j.parts.sums[n]) + ".wav")).string() : beyond;
    return j;
}

// The files in Stems whose names start with `name`.
unsigned files_named(const fs::path& folder, const std::string& name) {
    unsigned count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(folder / "Stems", error)) count += entry.path().filename().string().rfind(name + " ", 0) == 0;
    return count;
}

bool none_left(const StemsResult& r) {
    for (const auto& path : r.paths) if (fs::exists(path)) return false;
    return true;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path folder = argv[1];
    // The program's arguments are the model, its threads and the file, then "best" for BEST; it prints how far it is.
    std::ofstream(folder / "model.f16") << "MLST";
    const char* lines = "[ -f \"$1\" ] && [ \"$2\" = 3 ] || exit 9\n"
                        "[ $# = 3 ] || [ $# = 4 -a \"$4\" = best ] || exit 7\n"
                        "echo 'progress 5'\n"
                        "echo 'progress 50'\n";
    const auto good = script(folder, "good.sh", (std::string(lines) + "for stem in Drums Bass Music Vocals; do cp \"$3\" \"$3_$stem.wav\" || exit 8; done\n").c_str());
    const auto slow = script(folder, "slow.sh", (std::string(lines) + "sleep 30\n").c_str());
    const auto failing = script(folder, "failing.sh", "echo 'melodee-stems: cannot read the file' >&2\nexit 1\n");
    const auto half = script(folder, "half.sh", (std::string(lines) + "cp \"$3\" \"$3_Drums.wav\"\n").c_str());
    const auto best = script(folder, "best.sh", (std::string(lines) + "[ \"$4\" = best ] || exit 6\n"
                                                 "for stem in Drums Bass Music Vocals; do cp \"$3\" \"$3_$stem.wav\" || exit 8; done\n").c_str());

    check(stems_memory(60 * 44100, false) > uint64_t(656 + 100) << 20 && stems_memory(13 * 44100, false) > uint64_t(478 + 22) << 20, "a job counts the memory measured and its files in RAM");
    check(stems_memory(60 * 44100, true) > uint64_t(841 + 100) << 20 && stems_memory(13 * 44100, true) > uint64_t(655 + 22) << 20, "BEST counts its own");
    check(stems_seconds(60 * 44100, false) > stems_seconds(13 * 44100, false), "a longer sample takes longer");
    check(stems_seconds(13 * 44100, true) > 2 * stems_seconds(13 * 44100, false) && stems_seconds(60 * 44100, true) > 2 * stems_seconds(60 * 44100, false), "BEST takes over twice as long");

    StemSeparator separator;
    StemsResult result;
    {
        check(separator.start(job(folder, good, "LOOP")), "a job starts");
        check(!separator.start(job(folder, good, "OTHER")), "one job at a time");
        check(finished(separator, result, 20), "the job ends");
        check(result.error.empty(), "the job has no error");
        check(!separator.busy() && separator.progress().fraction > 0.999f, "it is done, all of it");
        for (unsigned n = 0; n < stem_count; ++n) {
            SampleData stem;
            check(read_wav(result.paths[n], stem).empty(), "a stem's file reads");
            check(stem.frames == frames, "a stem is as long as the sample, to the frame");
            bool same = stem.frames == frames;
            for (uint32_t f = 0; same && f < frames; f += 97)
                same = std::fabs(stem.left[f] - 0.5f * std::sin(float(f) * 0.05f)) < 1e-4f && std::fabs(stem.right[f] - 0.25f * std::sin(float(f) * 0.031f)) < 1e-4f;
            check(same, "a stem holds what the program made, each side its own");
        }
        check(fs::path(result.paths[0]).filename() == "LOOP DRUMS.wav" && fs::path(result.paths[1]).filename() == "LOOP BASS.wav"
              && fs::path(result.paths[2]).filename() == "LOOP MUSIC.wav" && fs::path(result.paths[3]).filename() == "LOOP VOCALS.wav", "the files are the ones asked for");
        check(!fs::exists(folder / "work"), "the work folder is gone");
    }
    {
        auto asked = job(folder, best, "BEST");
        asked.best = true;
        check(separator.start(std::move(asked)), "a BEST job starts");
        check(finished(separator, result, 20) && result.error.empty(), "the program is told best, and the job ends");
        check(fs::path(result.paths[3]).filename() == "BEST VOCALS.wav" && fs::exists(result.paths[3]), "its files are written");
        check(separator.start(job(folder, best, "NOTBEST")), "a job that is not BEST starts");
        check(finished(separator, result, 20) && result.error == "program failed", "the program is not told best");
        check(none_left(result), "and it leaves nothing");
    }
    {
        check(separator.start(job(folder, slow, "CUT")), "a second job starts once the first is taken");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        check(separator.busy() && separator.progress().busy, "it runs");
        separator.cancel();
        check(finished(separator, result, 5), "a cancelled job ends at once");
        check(result.error == "stopped", "a cancelled job says stopped");
        check(none_left(result) && !fs::exists(folder / "work"), "a cancelled job leaves nothing");
    }
    {
        check(separator.start(job(folder, failing, "BAD")), "a job with a failing program starts");
        check(finished(separator, result, 20) && result.error == "program failed", "a failing program is named");
        check(none_left(result) && !fs::exists(folder / "work"), "a failed job leaves nothing");
    }
    {
        check(separator.start(job(folder, half, "HALF")), "a job with a program that makes one file starts");
        check(finished(separator, result, 20) && result.error == "no BASS made", "the missing stem is named");
        check(none_left(result), "the stem that was written goes too");
    }
    // What a job makes of the four (StemsMake): the stems asked for and the mixes of them, and no other file.
    {
        struct Case { StemsMake make; const char* name; std::vector<std::string> words; std::vector<std::string> files; std::vector<uint8_t> sums; };
        const std::vector<Case> cases {
            {StemsMake::Four, "FOUR", {"DRUMS", "BASS", "MUSIC", "VOCALS"}, {"FOUR DRUMS.wav", "FOUR BASS.wav", "FOUR MUSIC.wav", "FOUR VOCALS.wav"}, {1, 2, 4, 8}},
            {StemsMake::VocalsRest, "VREST", {"VOCALS", "INSTRUMENTAL"}, {"VREST VOCALS.wav", "VREST INSTR.wav"}, {8, 7}},
            {StemsMake::Vocals, "VOX", {"VOCALS"}, {"VOX VOCALS.wav"}, {8}},
            {StemsMake::Instrumental, "INST", {"INSTRUMENTAL"}, {"INST INSTR.wav"}, {7}},
            {StemsMake::DrumsRest, "DREST", {"DRUMS", "REST"}, {"DREST DRUMS.wav", "DREST REST.wav"}, {1, 14}},
        };
        check(cases.size() == size_t(StemsMake::Count), "every make is tried");
        fs::create_directories(folder / "raw");
        const char* const raw[stem_count] = {"Drums", "Bass", "Music", "Vocals"};
        for (unsigned stem = 0; stem < stem_count; ++stem) {
            SampleData made;
            made.frames = stem == 2 ? music_frames : frames;
            for (uint32_t f = 0; f < made.frames; ++f) { made.left.push_back(stem_at(stem, 0, f)); made.right.push_back(stem_at(stem, 1, f)); }
            check(write_wav((folder / "raw" / (std::string(raw[stem]) + ".wav")).string(), made).empty(), "a stand-in's stem is written");
        }
        const std::string copy = "cp \"" + (folder / "raw").string() + "/$stem.wav\" \"$3_$stem.wav\" || exit 8; done\n";
        const auto differ = script(folder, "differ.sh", (std::string(lines) + "for stem in Drums Bass Music Vocals; do " + copy).c_str());
        const auto no_bass = script(folder, "nobass.sh", (std::string(lines) + "for stem in Drums Music Vocals; do " + copy).c_str());
        for (const auto& c : cases) {
            const std::string at = std::string(c.name) + ": ";
            auto say = [&](bool ok, const char* what) { check(ok, (at + what).c_str()); };
            const auto parts = stems_parts(c.make);
            say(parts.count == c.sums.size(), "as many files as asked for");
            if (parts.count != c.sums.size()) continue;
            check(separator.start(make_job(folder, differ, c.name, c.make)), "a job starts for each make");
            const auto going = separator.progress();
            say(going.parts.count == parts.count && going.parts.sums == parts.sums, "the progress says what the job makes");
            say(finished(separator, result, 20) && result.error.empty(), "the job ends with no error");
            say(result.parts.count == parts.count && result.parts.sums == parts.sums, "the result says what was made");
            say(files_named(folder, c.name) == parts.count, "only the files asked for are written");
            say(!fs::exists(folder / "work") && separator.progress().fraction > 0.999f, "it is done and the work folder is gone");
            for (unsigned n = 0; n < parts.count; ++n) {
                say(parts.sums[n] == c.sums[n] && c.words[n] == stems_part_name(parts.sums[n]), "the stems in order, by their names");
                say(fs::path(result.paths[n]).filename() == c.files[n], "the files in order, by their names");
                SampleData stem;
                say(read_wav(result.paths[n], stem).empty() && stem.frames == frames, "a file reads, as long as the sample to the frame");
                if (stem.frames != frames) continue;
                float off = 0, most = 0;
                for (uint32_t f = 0; f < frames; ++f) {
                    float left = 0, right = 0;
                    for (unsigned k = 0; k < stem_count; ++k) if ((c.sums[n] >> k) & 1) { left += stem_at(k, 0, f); right += stem_at(k, 1, f); }
                    off = std::max({off, std::fabs(stem.left[f] - left), std::fabs(stem.right[f] - right)});
                    most = std::max({most, std::fabs(stem.left[f]), std::fabs(stem.right[f])});
                }
                say(off < 1e-5f, "a file is the sum of its stems, sample by sample");
                if (c.sums[n] == 7 || c.sums[n] == 14) say(most > 1.0f, "a mix past full scale is kept whole, not clipped");
            }
        }
        // A job for two files that fails after the first, with a path past the two that is another's file: that one stays.
        const auto other = (folder / "Stems" / "OTHER.wav").string();
        std::ofstream(other) << "another's";
        check(separator.start(make_job(folder, no_bass, "LACK", StemsMake::VocalsRest, other)), "a mix with a stem missing starts");
        check(finished(separator, result, 20) && result.error == "no BASS made", "the stem a mix lacks is named");
        check(files_named(folder, "LACK") == 0 && !fs::exists(folder / "work"), "the file written before it goes too");
        check(fs::exists(other), "a file the job was not asked for is left alone");
        check(separator.start(make_job(folder, no_bass, "SPARE", StemsMake::Vocals)), "VOCALS alone starts");
        check(finished(separator, result, 20) && result.error.empty() && files_named(folder, "SPARE") == 1, "VOCALS alone needs no other stem");
        check(separator.start(make_job(folder, slow, "CALLED", StemsMake::DrumsRest, other)), "a mix job to call off starts");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        separator.cancel();
        check(finished(separator, result, 5) && result.error == "stopped", "a mix job called off says stopped");
        check(files_named(folder, "CALLED") == 0 && !fs::exists(folder / "work") && fs::exists(other), "and leaves nothing of its own");
    }
    {
        check(separator.start(job(folder, (folder / "none").string(), "NONE")), "a job without the program starts");
        check(finished(separator, result, 20) && result.error == "no program on the card", "the missing program is named");
        check(separator.start(job(folder, good, "TINY", stems_least_frames - 1)), "a job with too short a sample starts");
        check(finished(separator, result, 20) && result.error == "too short", "too short a sample is refused");
        fs::remove(folder / "model.f16");
        check(separator.start(job(folder, good, "BARE")), "a job without the model starts");
        check(finished(separator, result, 20) && result.error == "no model on the card", "the missing model is named");
    }
    if (failures) return 1;
    std::printf("stems ok\n");
    return 0;
}
