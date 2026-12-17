// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/iphone_tether.h"
#include "melodee/net/child.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace melodee::net {
namespace fs = std::filesystem;

namespace {
std::string first_line(const fs::path& path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    return line;
}

// A record just written survives the power being cut.
void keep(const std::string& folder) {
#if defined(__linux__)
    const int fd = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (fd < 0) return;
    ::syncfs(fd);
    ::close(fd);
#else
    (void) folder;
#endif
}
} // namespace

bool private_folder(const std::string& path) {
    if (::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) return false;
    struct stat is {};
    if (::lstat(path.c_str(), &is) != 0 || !S_ISDIR(is.st_mode) || is.st_uid != ::geteuid()) return false;
    return (is.st_mode & 07777) == 0700 || ::chmod(path.c_str(), 0700) == 0;
}

IphoneTether::IphoneTether(TetherSetup given) : setup(std::move(given)) {}

IphoneTether::~IphoneTether() {
    {
        std::lock_guard<std::mutex> hold(lock);
        stopping = true;
    }
    if (thread.joinable()) {
        (void) !::write(wake[1], "", 1);
        thread.join();
    }
    for (int fd : wake) if (fd >= 0) ::close(fd);
}

void IphoneTether::want(bool host, const std::string& top) {
    {
        std::lock_guard<std::mutex> hold(lock);
        if (host == wanted && top == card) return;
        wanted = host;
        card = top;
    }
    if (!thread.joinable()) {
        if (!host || (wake[0] < 0 && !closing_pipe(wake))) return;
        thread = std::thread([this] { run(); });
    }
    (void) !::write(wake[1], "", 1);
}

// It waits for a word from the link program, for want(), and while the port is a host for the next look.
void IphoneTether::run() {
#if defined(__linux__)
    sched_param normal {};
    ::sched_setscheduler(0, SCHED_OTHER, &normal);
#endif
    for (;;) {
        bool host = false;
        {
            std::lock_guard<std::mutex> hold(lock);
            if (stopping) break;
            host = wanted;
        }
        if (host) look();
        else end_all();
        pollfd wait[] {{wake[0], POLLIN, 0}, {words, POLLIN, 0}};
        ::poll(wait, 2, host ? int(setup.look_ms) : -1);
        char bytes[64];
        while (::read(wake[0], bytes, sizeof bytes) > 0) {}
        hear(false);
    }
    end_all();
}

bool IphoneTether::phone_there() const {
    std::error_code error;
    for (fs::directory_iterator entry(setup.devices, error), last; !error && entry != last; entry.increment(error)) {
        const std::string product = first_line(entry->path() / "idProduct"); // phones, iPads and iPods
        if (product.size() == 4 && product.compare(0, 2, "12") == 0 && first_line(entry->path() / "idVendor") == "05ac") return true;
    }
    return false;
}

bool IphoneTether::prepare() {
    std::string top;
    {
        std::lock_guard<std::mutex> hold(lock);
        top = card;
    }
    const std::string from = setup.programs ? setup.programs(top) : std::string();
    if (from.empty()) return false; // an install without them
    std::error_code error;
    fs::remove_all(setup.run, error); // what an earlier run left
    bool done = private_folder(setup.records) && private_folder(setup.run);
    for (const char* name : {mux_program, link_program}) {
        const fs::path copy = fs::path(setup.run) / name;
        done = done && fs::copy_file(fs::path(from) / name, copy, error) && ::chmod(copy.c_str(), 0700) == 0;
    }
    if (!done) std::fprintf(stderr, "melodee: iPhone: its folders or programs could not be made ready\n");
    return done;
}

void IphoneTether::look() {
    reap(mux);
    reap(link);
    if (!phone_there()) { end_all(); return; }
    const auto at = Clock::now();
    if (!ready) {
        if (at < prepare_next) return;
        ready = prepare();
        if (!ready) { prepare_next = at + std::chrono::milliseconds(setup.pause_most_ms); return; }
    }
    if (mux.pid < 0 && at >= mux.next) start(mux);
    if (link.pid < 0 && at >= link.next) start(link);
    if (state() == PhoneState::None) show(PhoneState::Starting);
}

void IphoneTether::start(Program& program) {
    const std::string path = setup.run + "/" + program.name, socket = setup.run + "/mux";
    int ends[2] = {-1, -1};
    const bool speaks = &program == &link;
    if (!speaks) program.pid = launch({path, "-C", setup.records + "/lockdown", "-S", socket, "-P", "NONE"}, -1, false, true, {"USBMUXD_SOCKET_ADDRESS=UNIX:" + socket});
    else if (closing_pipe(ends)) {
        program.pid = launch({path, phone_interface}, ends[1], false, true, {"USBMUXD_SOCKET_ADDRESS=UNIX:" + socket});
        ::close(ends[1]);
        if (words >= 0) ::close(words);
        words = ends[0];
        line.clear();
    }
    program.started = Clock::now();
    if (program.pid < 0) {
        std::fprintf(stderr, "melodee: iPhone: %s would not start\n", program.name);
        program.pause = std::clamp(program.pause * 2, setup.pause_ms, setup.pause_most_ms);
        program.next = program.started + std::chrono::milliseconds(program.pause);
    }
}

// The link program ends well when its phone has gone, so it is started again at once for the next one. What fails waits,
// longer each time, until it has run for a minute.
void IphoneTether::reap(Program& program) {
    int status = 0;
    if (program.pid < 0 || ::waitpid(program.pid, &status, WNOHANG) != program.pid) return;
    program.pid = -1;
    const auto at = Clock::now();
    if (&program == &link) {
        hear(true);
        show(PhoneState::Starting);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            program.pause = 0;
            program.next = at + std::chrono::milliseconds(setup.look_ms);
            return;
        }
    }
    if (at - program.started >= std::chrono::milliseconds(setup.pause_most_ms)) program.pause = 0;
    program.pause = std::clamp(program.pause * 2, setup.pause_ms, setup.pause_most_ms);
    program.next = at + std::chrono::milliseconds(program.pause);
    std::fprintf(stderr, "melodee: iPhone: %s ended (%s %d), again in %u s\n", program.name, WIFEXITED(status) ? "exit" : "signal",
                 WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status), program.pause / 1000);
}

void IphoneTether::end(Program& program) {
    if (program.pid >= 0) {
        ::kill(program.pid, SIGTERM);
        finish(program.pid, setup.end_ms);
    }
    program = Program {program.name};
}

void IphoneTether::end_all() {
    prepare_next = {};
    if (!ready && state() == PhoneState::None) return;
    end(link); // first: it holds the interface
    end(mux);
    hear(true);
    ready = false;
    std::error_code error;
    fs::remove_all(setup.run, error);
    show(PhoneState::None);
}

void IphoneTether::hear(bool last) {
    if (words < 0) return;
    char bytes[256];
    ssize_t got = 0;
    while ((got = ::read(words, bytes, sizeof bytes)) > 0 || (got < 0 && errno == EINTR))
        for (ssize_t n = 0; n < got; ++n) {
            if (bytes[n] != '\n') { if (line.size() < 32) line += bytes[n]; continue; }
            PhoneState said = state();
            if (read_phone_line(line, said)) show(said);
            line.clear();
        }
    if (last || got == 0) { // its end closed: reap() finds how it went
        ::close(words);
        words = -1;
    }
}

void IphoneTether::show(PhoneState next) {
    const PhoneState before = now.exchange(next, std::memory_order_relaxed);
    if (before == next) return;
    std::fprintf(stderr, "melodee: iPhone: %s\n", phone_line(next));
    if (before == PhoneState::Trust) keep(setup.records);
}

} // namespace melodee::net
