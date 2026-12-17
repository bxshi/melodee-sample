// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/python.h"
#include "melodee/schwung/archive.h"
#include "melodee/schwung/mpc_device.h"
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

extern char** environ;

namespace schwung {
namespace {

namespace fs = std::filesystem;

constexpr const char* release_name = "cpython-3.13.18+20261215-aarch64-unknown-linux-gnu-install_only_stripped.tar.gz";
// The module's folder names its Python by this file, written last: what this Melodee put there.
constexpr const char* stamp_file = "lib/python.melodee";
constexpr auto most_time = std::chrono::minutes(20); // the precompiling, at the most

std::string stamp() { return std::string("python-build-standalone ") + release_name + "\n"; }

// What is kept of the release: its binary and its standard library, without what no module's helper uses.
bool kept(std::string name) {
    while (name.rfind("./", 0) == 0) name.erase(0, 2);
    if (name == "python/bin/python3.13") return true;
    const std::string library = "python/lib/python3.13/";
    if (name.rfind(library, 0) != 0 || name.find("/__pycache__/") != std::string::npos) return false;
    const std::string rest = name.substr(library.size()), top = rest.substr(0, rest.find('/'));
    for (const char* dropped : {"test", "idlelib", "tkinter", "turtledemo", "ensurepip", "site-packages", "config-3.13-aarch64-linux-gnu"})
        if (top == dropped) return false;
    if (top == "lib-dynload") {
        const std::string file = rest.substr(top.size() + 1);
        for (const char* dropped : {"_tkinter", "_test", "_xx", "xx", "_ctypes_test"})
            if (file.rfind(dropped, 0) == 0) return false;
    }
    return true;
}

// Webstream 0.5.1 polls its helper's pipe after a buffered read: lines that come together are read late or never,
// and its search times out. Its helper's lines go out a moment apart (proved on the MPC, 2026-12-17).
constexpr const char* sitecustomize = R"PY(# Melodee: Webstream 0.5.1 polls its helper's pipe after a buffered read: lines that come together are read late or
# never, and its search times out. Its helper's lines go out a moment apart.
import sys
if any("yt_dlp_daemon.py" in a for a in getattr(sys, "orig_argv", [])):
    import time

    class Paced:
        def __init__(self, out):
            self._out = out

        def flush(self):
            self._out.flush()
            time.sleep(0.004)

        def __getattr__(self, name):
            return getattr(self._out, name)

    sys.stdout = Paced(sys.stdout)
)PY";

// Run by the release's own python3 (-I -S -B): the standard library at argv[1] into the zip argv[2], and the module's
// yt-dlp argv[3] (a zipapp; none, or not a zip: left as it is) into argv[4] with a start line of its own. Each .py
// precompiled (an unchecked hash: nothing is compared at a start), the rest as it is, stored (nothing to inflate).
// argv[5]: Melodee's pid, which it ends with; argv[6], argv[7]: the most files and bytes yt-dlp may hold, looked at
// before any of it is read (zipfile reads no more of an entry than it says it holds).
constexpr const char* precompile = R"PY(
import ctypes, importlib.util, os, sys, zipfile
from importlib._bootstrap_external import _code_to_hash_pyc

try:  # ended with Melodee (PR_SET_PDEATHSIG, SIGKILL), and not started after it
    ctypes.CDLL(None).prctl(1, 9, 0, 0, 0)
except (OSError, AttributeError):
    pass
if os.getppid() != int(sys.argv[5]):
    sys.exit("Melodee has gone")

def compiled(name, data):
    try:
        code = compile(data, name, "exec", dont_inherit=True)
    except (SyntaxError, ValueError):
        return name, data
    return name + "c", _code_to_hash_pyc(code, importlib.util.source_hash(data), False)

def pack(entries, out, head=b""):
    seen = set()
    with open(out, "wb") as f:
        f.write(head)
        with zipfile.ZipFile(f, "w", zipfile.ZIP_STORED) as z:
            for name, data in entries:
                name, data = compiled(name, data) if name.endswith(".py") else (name, data)
                if name not in seen:
                    seen.add(name)
                    z.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), data)

def tree(top):
    for folder, folders, files in os.walk(top):
        folders[:] = sorted(n for n in folders if n not in ("lib-dynload", "__pycache__"))
        for n in sorted(files):
            path = os.path.join(folder, n)
            with open(path, "rb") as f:
                yield os.path.relpath(path, top).replace(os.sep, "/"), f.read()

def members(path, most_files, most_bytes):
    z = zipfile.ZipFile(path)
    entries = [i for i in z.infolist() if not i.is_dir()]
    held = sum(i.file_size for i in entries)
    if len(entries) > most_files or held > most_bytes:
        sys.exit(f"the module's yt-dlp is larger than Melodee takes: {len(entries)} files, {held} bytes "
                 f"({most_files} files and {most_bytes >> 20} MB at the most)")
    return ((i.filename, z.read(i)) for i in entries)

stdlib, library, given, program = sys.argv[1:5]
zipped = given and os.path.isfile(given) and zipfile.is_zipfile(given)
tool = members(given, int(sys.argv[6]), int(sys.argv[7])) if zipped else None
pack(tree(stdlib), library)
if tool is not None:
    pack(tool, program, b'#!/bin/sh\nexec "${0%/*}/python3" "$0" "$@"\nexit 1\n')
    os.chmod(program, 0o755)
)PY";

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

struct Sha256 {
    std::array<uint32_t, 8> h {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64] {};
    size_t used = 0;
    uint64_t length = 0;

    static uint32_t rotate(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void compress() {
        static constexpr uint32_t k[64] {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(block[4 * i]) << 24 | uint32_t(block[4 * i + 1]) << 16 | uint32_t(block[4 * i + 2]) << 8 | block[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        auto v = h;
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = rotate(v[4], 6) ^ rotate(v[4], 11) ^ rotate(v[4], 25);
            const uint32_t t1 = v[7] + s1 + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t s0 = rotate(v[0], 2) ^ rotate(v[0], 13) ^ rotate(v[0], 22);
            const uint32_t t2 = s0 + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
        }
        for (int i = 0; i < 8; ++i) h[size_t(i)] += v[size_t(i)];
    }
    void add(const unsigned char* data, size_t n) {
        length += n;
        while (n) {
            const size_t take = std::min(n, sizeof block - used);
            std::memcpy(block + used, data, take);
            used += take;
            data += take;
            n -= take;
            if (used == sizeof block) {
                compress();
                used = 0;
            }
        }
    }
    std::string hex() {
        const uint64_t bits = length * 8;
        const unsigned char one = 0x80, zero = 0;
        add(&one, 1);
        while (used != 56) add(&zero, 1);
        for (int i = 7; i >= 0; --i) {
            const unsigned char b = (unsigned char)(bits >> (8 * i));
            add(&b, 1);
        }
        static const char digits[] = "0123456789abcdef";
        std::string out;
        for (const uint32_t word : h)
            for (int i = 28; i >= 0; i -= 4) out += digits[(word >> i) & 15];
        return out;
    }
};

// ---------------------------------------------------------------- adding it

// The folder `parts` lead to below `top`, made a level at a time where it is not there: never a chain made by path
// (where the card has gone, its mount point is the MPC's own storage, and `top` is not there).
bool make_below(const fs::path& top, const fs::path& parts) {
    fs::path at = top;
    for (const auto& part : parts) {
        at /= part;
        if (::mkdir(at.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    std::error_code error;
    return fs::is_directory(fs::symlink_status(at, error));
}

std::string tail_of(const fs::path& log) {
    std::ifstream in(log, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    const auto line = text.rfind('\n');
    text = line == std::string::npos ? text : text.substr(line + 1);
    return text.size() > 200 ? text.substr(0, 200) + "..." : text;
}

// The release's python3 run on `args` at the lowest priority, its output into `log`. False with why.
bool run_python(const fs::path& python, const std::vector<std::string>& args, const fs::path& log, const std::atomic<bool>* stop,
                std::string& why) {
    std::vector<char*> argv {const_cast<char*>(python.c_str())};
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&actions, 1, 2);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sched_param lowest {};
    lowest.sched_priority = 0;
    posix_spawnattr_setschedpolicy(&attributes, SCHED_IDLE);
    posix_spawnattr_setschedparam(&attributes, &lowest);
    sigset_t none, by_default;
    sigemptyset(&none);
    sigemptyset(&by_default);
    sigaddset(&by_default, SIGPIPE); // Melodee ignores it (mpc_device.cpp); its child must not
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &by_default);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSCHEDULER | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    const int spawned = posix_spawn(&pid, python.c_str(), &actions, &attributes, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    if (spawned != 0) {
        why = std::string("its Python could not be started: ") + std::strerror(spawned);
        return false;
    }
    // Limited as it starts (before its first read: its own start takes milliseconds), the second line behind the
    // script's own: what it may map and the largest file it may write.
    const rlimit space {most_address_space, most_address_space}, file {most_file, most_file};
    if (::prlimit(pid, RLIMIT_AS, &space, nullptr) != 0 || ::prlimit(pid, RLIMIT_FSIZE, &file, nullptr) != 0) {
        const int failed = errno;
        ::kill(pid, SIGKILL);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        why = std::string("its Python could not be limited: ") + std::strerror(failed);
        return false;
    }
    const auto began = std::chrono::steady_clock::now();
    int status = 0;
    for (;;) {
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) break;
        if (done < 0 && errno != EINTR) {
            why = std::string("its Python's end was not seen: ") + std::strerror(errno);
            return false;
        }
        const bool stopping = stop && stop->load();
        if (stopping || std::chrono::steady_clock::now() - began > most_time) {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            why = stopping ? "stopped" : "preparing its Python took more than 20 minutes";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        const auto said = tail_of(log);
        why = "its Python could not be prepared" + (said.empty() ? std::string() : ": " + said);
        return false;
    }
    return true;
}

} // namespace

PythonRelease python_release() {
    return {std::string("astral-sh/python-build-standalone/releases/download/20261215/") + "cpython-3.13.18%2B20261215-aarch64-unknown-linux-gnu-install_only_stripped.tar.gz",
            "6ba18019c976442543df14609e3c8d32943a85dff417900cea3fc9290a61748d", 27388148};
}

bool needs_python(const std::string& id) {
    // Webstream (charlesvestal/schwung-webstream): bin/yt_dlp_daemon.py and bin/yt-dlp for every search and play.
    for (const char* one : {"webstream"})
        if (id == one) return true;
    return false;
}

bool has_python(const std::string& folder) {
    std::ifstream in(fs::path(folder) / stamp_file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::error_code error;
    return text == stamp() && fs::is_regular_file(fs::path(folder) / "bin/python3", error)
        && fs::is_regular_file(fs::path(folder) / "lib/python313.zip", error);
}

std::string sha256_hex(const void* data, size_t n) {
    Sha256 sum;
    sum.add(static_cast<const unsigned char*>(data), n);
    return sum.hex();
}

std::string sha256_of(int fd, std::string& why) {
    Sha256 sum;
    std::vector<unsigned char> chunk(1 << 16);
    for (;;) {
        const ssize_t got = ::read(fd, chunk.data(), chunk.size());
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) {
            why = std::string("it cannot be read: ") + std::strerror(errno);
            return "";
        }
        if (got == 0) break;
        sum.add(chunk.data(), size_t(got));
    }
    return sum.hex();
}

bool add_python(const std::string& release, const PythonRelease& pinned, const std::string& module, const std::string& ram,
                const std::atomic<bool>* stop, std::string& why) {
    // What it takes in RAM, as for a module's copy: refused before anything is put there.
    if (!fits_in_memory(ram, python_in_ram)) {
        uintmax_t available = 0;
        why = "not enough memory to prepare its Python: it takes about " + std::to_string(python_in_ram >> 20) + " MB while Melodee keeps "
            + std::to_string(memory_reserve >> 20) + " MB free"
            + (memory_available(available) ? ", and " + std::to_string(available >> 20) + " MB are free" : std::string());
        return false;
    }
    static std::atomic<unsigned> made {0};
    std::error_code error;
    const fs::path work = fs::path(ram) / ("python-" + std::to_string(::getpid()) + "-" + std::to_string(++made));
    struct Gone { fs::path path; ~Gone() { std::error_code e; fs::remove_all(path, e); } } gone {work}; // RAM given back
    fs::remove_all(work, error);
    fs::create_directories(work, error);
    if (error) {
        why = "its Python has no room to be prepared in memory: " + error.message();
        return false;
    }
    // 1. The release copied into RAM through one open, its length and sum taken as it is copied: what is unpacked is
    // what was checked. Then the parts it keeps.
    const fs::path copy = work / "release.tar.gz";
    {
        const int in = ::open(release.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (in < 0) {
            why = std::string("its Python's download cannot be read: ") + std::strerror(errno);
            return false;
        }
        const int out = ::open(copy.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        Sha256 sum;
        uint64_t length = 0;
        std::vector<unsigned char> chunk(1 << 16);
        int failed = out < 0 ? errno : 0;
        bool wrote = out >= 0;
        while (wrote && length <= pinned.size) {
            if (stop && stop->load()) break;
            const ssize_t got = ::read(in, chunk.data(), chunk.size());
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) {
                failed = got < 0 ? errno : 0;
                break;
            }
            sum.add(chunk.data(), size_t(got));
            length += uint64_t(got);
            for (ssize_t at = 0; wrote && at < got;) {
                const ssize_t put = ::write(out, chunk.data() + at, size_t(got - at));
                if (put < 0 && errno == EINTR) continue;
                wrote = put > 0;
                failed = put > 0 ? 0 : errno;
                at += put > 0 ? put : 0;
            }
        }
        ::close(in);
        if (out >= 0) ::close(out);
        if (stop && stop->load()) {
            why = "stopped";
            return false;
        }
        if (!wrote || failed) {
            why = std::string(wrote ? "its Python's download cannot be read: " : "its Python has no room to be prepared in memory: ")
                + std::strerror(failed ? failed : ENOSPC);
            return false;
        }
        const std::string got = sum.hex();
        if (length != pinned.size || got != pinned.sha256) {
            why = "its Python's download is not the release Melodee knows (" + std::to_string(length) + (length > pinned.size ? "+" : "")
                + " bytes, SHA-256 " + got + "; expected " + std::to_string(pinned.size) + " bytes, " + pinned.sha256 + "): refused";
            return false;
        }
    }
    UnpackLimits limits;
    limits.stop = stop;
    limits.keep = kept;
    const fs::path unpacked = work / "release", python = unpacked / "python/bin/python3.13";
    const fs::path stdlib = unpacked / "python/lib/python3.13", dynload = stdlib / "lib-dynload";
    if (!unpack(copy.string(), unpacked.string(), limits, why)) {
        if (why != "stopped") why = "its Python could not be unpacked: " + why;
        return false;
    }
    fs::remove(copy, error); // its room given back before the program runs
    if (!fs::is_regular_file(python, error)) {
        why = "its Python's release holds no python/bin/python3.13";
        return false;
    }
    // 2. Precompiled there by itself, with what Webstream needs of it.
    {
        std::ofstream out(stdlib / "sitecustomize.py", std::ios::binary);
        out << sitecustomize;
        if (!out.flush()) {
            why = "its Python has no room to be prepared in memory";
            return false;
        }
    }
    const fs::path library = work / "python313.zip", program = work / "yt-dlp", given = fs::path(module) / "bin/yt-dlp";
    if (!run_python(python, {"-I", "-S", "-B", "-c", precompile, stdlib.string(), library.string(), given.string(), program.string(),
                             std::to_string(::getpid()), std::to_string(most_yt_dlp_files), std::to_string(most_yt_dlp)},
                    work / "log", stop, why))
        return false;

    // 3. Into the module's folder on the card, the name that says it is there last.
    struct Copy { fs::path from, to; };
    std::vector<Copy> copies;
    for (fs::directory_iterator it(dynload, error), end; !error && it != end; it.increment(error))
        if (it->is_regular_file(error)) copies.push_back({it->path(), fs::path("lib/python3.13/lib-dynload") / it->path().filename()});
    if (error) {
        why = "its Python's shared objects cannot be read: " + error.message();
        return false;
    }
    copies.push_back({python, "bin/python3"});
    copies.push_back({library, "lib/python313.zip"});
    if (fs::is_regular_file(program, error)) copies.push_back({program, "bin/yt-dlp"});
    uintmax_t bytes = 0;
    for (const auto& c : copies) bytes += fs::file_size(c.from, error);
    const auto room = fs::space(module, error);
    if (!error && room.available < bytes + unpack_reserve) {
        why = "not enough room on the card for its Python: " + std::to_string((bytes + unpack_reserve + (1u << 20) - 1) >> 20) + " MB needed, "
            + std::to_string(room.available >> 20) + " MB free";
        return false;
    }
    if (!make_below(module, "bin") || !make_below(module, "lib/python3.13/lib-dynload")) {
        why = "the card cannot be written: " + module;
        return false;
    }
    for (const auto& c : copies) {
        if (stop && stop->load()) {
            why = "stopped";
            return false;
        }
        fs::copy_file(c.from, fs::path(module) / c.to, fs::copy_options::overwrite_existing, error);
        if (error) {
            why = "the card cannot be written: " + c.to.string() + ": " + error.message();
            return false;
        }
    }
    const auto text = stamp();
    const int fd = ::open((fs::path(module) / stamp_file).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    const bool written = fd >= 0 && ::write(fd, text.data(), text.size()) == ssize_t(text.size());
    if (fd >= 0 && ::close(fd) != 0) error = std::error_code(errno, std::generic_category());
    if (!written || error) {
        why = "the card cannot be written: " + std::string(stamp_file);
        return false;
    }
    return true;
}

} // namespace schwung
