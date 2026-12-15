// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/note_program.h"
#include "melodee/shell/stems_find.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;

namespace melodee {
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr auto leaving = std::chrono::seconds(2);

std::string named(const char* variable, const std::string& otherwise) {
    const char* own = std::getenv(variable);
    return own && *own ? std::string(own) : otherwise;
}

std::string find_program(const std::string& card_top) {
    std::error_code error;
    const auto exe = fs::read_symlink("/proc/self/exe", error);
    return named("MELODEE_NOTES_PROGRAM", find_card_program("notes", "melodee-notes", card_top, error ? std::string() : release_sd_folder(exe.parent_path())));
}

// What it says, a line at a time.
struct Words {
    std::vector<NoteStart> starts;
    float done = 0;
    bool ended = false, wrong = false;
    bool line(const std::string& words) { // whether it got further
        const float had = done;
        const size_t count = starts.size();
        double at = 0, strength = 0;
        int key = 0, percent = 0, used = 0;
        if (words == "done") ended = true;
        else if (std::sscanf(words.c_str(), "progress %d", &percent) == 1) done = std::max(done, float(std::clamp(percent, 0, 100)) / 100);
        else if (words.rfind("start", 0) == 0) {
            const bool read = std::sscanf(words.c_str(), "start %lf %d %lf%n", &at, &key, &strength, &used) == 3 && size_t(used) == words.size();
            // A minute is the longest take; this many notes a second nobody plays.
            if (!read || !(at >= 0 && at <= 600) || key < 0 || key > 127 || !(strength > 0 && strength <= 100) || starts.size() >= 20000) wrong = true;
            else starts.push_back({at, uint8_t(key), float(strength)});
        }
        return ended || done > had || starts.size() > count;
    }
};

NoteProgramEnd run_copy(const std::string& program, const std::string& model, const std::string& sound, const NoteProgram& where,
                        std::vector<NoteStart>& out, HearStatus* status) {
    int ends[2];
#if defined(__linux__)
    if (pipe2(ends, O_CLOEXEC) != 0) return NoteProgramEnd::Failed; // another program started now must not hold it
#else
    if (pipe(ends) != 0) return NoteProgramEnd::Failed;
    for (int end : ends) fcntl(end, F_SETFD, FD_CLOEXEC);
#endif
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], 1);
    posix_spawn_file_actions_adddup2(&actions, ends[1], 2);
    posix_spawn_file_actions_addclose(&actions, ends[0]);
    posix_spawn_file_actions_addclose(&actions, ends[1]);
    const std::string cores = std::to_string(where.cores);
    const char* const args[] = {program.c_str(), model.c_str(), sound.c_str(), cores.c_str(), nullptr};
    pid_t pid = 0;
    const int spawned = posix_spawn(&pid, args[0], &actions, nullptr, const_cast<char* const*>(args), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    if (spawned != 0) { close(ends[0]); return NoteProgramEnd::Failed; }

    Words said;
    std::string line;
    auto heard = Clock::now();
    bool called_off = false, over = false;
    while (!over && !said.ended) {
        called_off = status && status->stop.load(std::memory_order_relaxed);
        if (called_off || said.wrong || std::chrono::duration<double>(Clock::now() - heard).count() > where.patience) break;
        pollfd waiting {ends[0], POLLIN, 0};
        if (poll(&waiting, 1, 50) <= 0) continue;
        char bytes[4096];
        const ssize_t got = read(ends[0], bytes, sizeof bytes);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        over = got <= 0;
        for (ssize_t n = 0; n < got; ++n) {
            if (bytes[n] != '\n') { if (line.size() < 256) line += bytes[n]; continue; }
            if (said.line(line)) heard = Clock::now();
            line.clear();
        }
        if (status) status->done.store(said.done, std::memory_order_relaxed);
    }
    close(ends[0]);
    // After its last word it is given a moment to leave. One that was cut off, or stopped talking, is not.
    int result = 0;
    pid_t left = 0;
    for (const auto since = Clock::now(); said.ended && !said.wrong && !left && Clock::now() - since < leaving;) {
        if (status && status->stop.load(std::memory_order_relaxed)) { called_off = true; break; }
        left = waitpid(pid, &result, WNOHANG);
        if (!left) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const bool cut = left != pid;
    if (cut) {
        kill(pid, SIGKILL);
        while (waitpid(pid, &result, 0) < 0 && errno == EINTR) {}
    }
    if (called_off) return NoteProgramEnd::Stopped;
    if (said.wrong || !said.ended || (!cut && (!WIFEXITED(result) || WEXITSTATUS(result) != 0))) return NoteProgramEnd::Failed;
    out = std::move(said.starts);
    if (status) status->done.store(1, std::memory_order_relaxed);
    return NoteProgramEnd::Done;
}
} // namespace

const char* note_network(NoteSound sound) {
    return sound == NoteSound::Guitar ? "guitar.onnx" : sound == NoteSound::Piano ? "piano.onnx" : nullptr;
}

NoteProgramEnd run_note_program(const NoteProgram& where, const std::vector<float>& sound16k, std::vector<NoteStart>& out, HearStatus* status) {
    out.clear();
    std::error_code error;
    const fs::path program = find_program(where.card_top), model = program.parent_path() / (where.network ? where.network : "");
    if (program.empty() || !fs::is_regular_file(program, error) || !fs::is_regular_file(model, error)) return NoteProgramEnd::NotThere;
    if (!where.room(note_program_memory)) return NoteProgramEnd::NoMemory;
    const fs::path work = named("MELODEE_NOTES_WORK", "/run/melodee-notes");
    fs::remove_all(work, error); // what one that was cut off left
    fs::create_directories(work, error);
    if (error) return NoteProgramEnd::Failed;
    auto end = NoteProgramEnd::Failed;
    const fs::path library = program.parent_path() / "libonnxruntime.so.1", copy = work / "melodee-notes", sound = work / "sound.f32";
    fs::copy_file(program, copy, fs::copy_options::overwrite_existing, error);
    if (!error && fs::status(library, error).type() == fs::file_type::not_found) error.clear(); // built into the program
    else if (!error) fs::copy_file(library, work / library.filename(), fs::copy_options::overwrite_existing, error);
    if (!error) fs::permissions(copy, fs::perms::owner_all, error);
    if (!error) {
        std::ofstream file(sound, std::ios::binary);
        file.write(reinterpret_cast<const char*>(sound16k.data()), std::streamsize(sound16k.size() * sizeof(float)));
        file.close();
        if (file) end = run_copy(copy.string(), model.string(), sound.string(), where, out, status);
    }
    fs::remove_all(work, error);
    return end;
}

} // namespace melodee
