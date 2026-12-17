// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

// Files on a card that may go at any moment, reached through the card's folders opened one in another, never by a path
// that may lead into the MPC's own storage once the card has gone: what Schwung's manager (manager.h) and the plug-in
// store (store/store.h) keep there.
namespace schwung {

// The file `name` in the folder `folder` (opened), at most `most` bytes, whole; false where it is not there, larger, or
// unreadable.
inline bool read_small_at(int folder, const char* name, uint64_t most, std::string& out, std::time_t* written = nullptr) {
    const int file = ::openat(folder, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0) return false;
    struct stat about {};
    bool ok = ::fstat(file, &about) == 0 && S_ISREG(about.st_mode) && uint64_t(about.st_size) <= most;
    out.assign(ok ? size_t(about.st_size) : 0, '\0');
    for (size_t at = 0; ok && at < out.size();) {
        const ssize_t got = ::read(file, &out[at], out.size() - at);
        if (got < 0 && errno == EINTR) continue;
        ok = got > 0;
        if (ok) at += size_t(got);
    }
    ::close(file);
    if (written) *written = about.st_mtime;
    return ok;
}

inline bool write_all(int file, const char* data, size_t n, int& error) {
    for (size_t at = 0; at < n;) {
        const ssize_t wrote = ::write(file, data + at, n - at);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) {
            error = wrote < 0 ? errno : ENOSPC;
            return false;
        }
        at += size_t(wrote);
    }
    return true;
}

// `text` as the file `name` in the folder `folder` (opened), whole or not at all: written beside, then renamed over it.
inline bool write_whole_at(int folder, const std::string& name, const std::string& text) {
    const std::string part = name + ".part";
    const int file = ::openat(folder, part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (file < 0) return false;
    int error = 0;
    const bool wrote = write_all(file, text.data(), text.size(), error);
    const bool closed = ::close(file) == 0; // once, whatever it says: its number may be another thread's file after
    if (wrote && closed && ::renameat(folder, part.c_str(), folder, name.c_str()) == 0) return true;
    ::unlinkat(folder, part.c_str(), 0);
    return false;
}

// Whether the folder `at` (opened) is the top of a mount of its own: a card's, not the folder it was mounted on, which
// is what is left there when the card goes (the MPC's own storage).
inline bool mount_of_its_own(int at) {
    struct stat self {}, above {};
    return ::fstat(at, &self) == 0 && ::fstatat(at, "..", &above, 0) == 0 && self.st_dev != above.st_dev;
}

// The folder `parts` lead to below the folder `at` (opened: the card's top `top`; closed here), opened; each made where
// it is not there yet (with `make`), one at a time, in the one opened before it, never a chain made by path: a card that
// goes meanwhile takes what is made with it. -1 with `why`.
inline int open_in(int at, const std::string& top, const std::vector<std::string>& parts, bool make, std::string& why) {
    for (size_t n = 0; n < parts.size(); ++n) {
        const char* name = parts[n].c_str();
        int next = ::openat(at, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0 && errno == ENOENT && make && (::mkdirat(at, name, 0755) == 0 || errno == EEXIST))
            next = ::openat(at, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) {
            const int error = errno;
            why = n == 0 && error == ENOENT ? "no card: " + top + " is no card's (it has no " + parts[0] + " folder)"
                                            : "the card cannot be written (" + parts[n] + "): " + std::strerror(error);
            ::close(at);
            return -1;
        }
        ::close(at);
        at = next;
    }
    return at;
}

} // namespace schwung
