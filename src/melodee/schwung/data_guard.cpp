// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#undef _FORTIFY_SOURCE // the C library's inline open() would stand in for the definitions below
#include "melodee/schwung/data_guard.h"
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace schwung {
namespace {

std::atomic<bool> guarding {false};
std::atomic<unsigned> refusals {0};

} // namespace

void guard_user_data(bool on) { guarding = on; }

unsigned user_data_refusals() { return refusals.load(); }

bool in_user_data(const char* path) {
    if (!path || path[0] != '/') return false;
    // The first two parts kept, and how deep the path is: ".." past them takes one away.
    const char* first[2] {};
    size_t length[2] {};
    size_t depth = 0;
    for (const char* at = path; *at;) {
        while (*at == '/') ++at;
        const char* start = at;
        while (*at && *at != '/') ++at;
        const size_t size = size_t(at - start);
        if (size == 0 || (size == 1 && start[0] == '.')) continue;
        if (size == 2 && start[0] == '.' && start[1] == '.') {
            if (depth) --depth;
            continue;
        }
        if (depth < 2) { first[depth] = start; length[depth] = size; }
        ++depth;
    }
    return depth >= 2 && length[0] == 4 && std::memcmp(first[0], "data", 4) == 0 && length[1] == 8
           && std::memcmp(first[1], "UserData", 8) == 0;
}

} // namespace schwung

#if defined(__linux__)
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

// Each call below is defined under the C library's own name (an asm label: the C++ names differ, so the headers'
// declarations stay as they are) and exported (Makefile), so a module's library binds to it; the C library's own is
// found with dlsym(RTLD_NEXT), once.
namespace {

template <class F>
F real(const char* name) {
    return reinterpret_cast<F>(dlsym(RTLD_NEXT, name));
}

// A path refused: EACCES, and said on stderr with the library that asked (write(), no allocation: a module's child
// may call it between fork() and exec()).
bool refused(const char* call, const char* path, void* caller) {
    if (!schwung::guarding.load(std::memory_order_relaxed) || !schwung::in_user_data(path)) return false;
    if (schwung::refusals.fetch_add(1) < 64) {
        Dl_info info {};
        const char* from = dladdr(caller, &info) && info.dli_fname ? info.dli_fname : "?";
        char line[640];
        const int n = std::snprintf(line, sizeof line, "melodee: refused %s(%s) from %s: internal storage\n", call, path, from);
        if (n > 0) (void)!write(2, line, size_t(n) < sizeof line ? size_t(n) : sizeof line - 1);
    }
    errno = EACCES;
    return true;
}

#define CALLER __builtin_return_address(0)
// The C library's `name`, or `fail` with ENOSYS where it has none.
#define REAL(type, name, fail)                                \
    static const auto real_##name = real<type>(#name);       \
    if (!real_##name) { errno = ENOSYS; return fail; }

mode_t mode_of(int flags, va_list& rest) {
#ifdef O_TMPFILE
    const bool with_mode = (flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE;
#else
    const bool with_mode = flags & O_CREAT;
#endif
    return with_mode ? mode_t(va_arg(rest, unsigned)) : 0;
}

} // namespace

extern "C" {
int guarded_open(const char* path, int flags, ...) __asm__("open");
int guarded_open64(const char* path, int flags, ...) __asm__("open64");
int guarded_open_2(const char* path, int flags) __asm__("__open_2");
int guarded_open64_2(const char* path, int flags) __asm__("__open64_2");
int guarded_openat(int dir, const char* path, int flags, ...) __asm__("openat");
int guarded_openat64(int dir, const char* path, int flags, ...) __asm__("openat64");
int guarded_openat_2(int dir, const char* path, int flags) __asm__("__openat_2");
int guarded_openat64_2(int dir, const char* path, int flags) __asm__("__openat64_2");
int guarded_creat(const char* path, mode_t mode) __asm__("creat");
int guarded_creat64(const char* path, mode_t mode) __asm__("creat64");
FILE* guarded_fopen(const char* path, const char* mode) __asm__("fopen");
FILE* guarded_fopen64(const char* path, const char* mode) __asm__("fopen64");
FILE* guarded_freopen(const char* path, const char* mode, FILE* file) __asm__("freopen");
FILE* guarded_freopen64(const char* path, const char* mode, FILE* file) __asm__("freopen64");
DIR* guarded_opendir(const char* path) __asm__("opendir");
int guarded_mkdir(const char* path, mode_t mode) __asm__("mkdir");
int guarded_mkdirat(int dir, const char* path, mode_t mode) __asm__("mkdirat");
int guarded_rmdir(const char* path) __asm__("rmdir");
int guarded_unlink(const char* path) __asm__("unlink");
int guarded_unlinkat(int dir, const char* path, int flags) __asm__("unlinkat");
int guarded_rename(const char* from, const char* to) __asm__("rename");
int guarded_renameat(int a, const char* from, int b, const char* to) __asm__("renameat");
int guarded_renameat2(int a, const char* from, int b, const char* to, unsigned flags) __asm__("renameat2");
int guarded_symlink(const char* to, const char* path) __asm__("symlink");
int guarded_symlinkat(const char* to, int dir, const char* path) __asm__("symlinkat");
int guarded_link(const char* from, const char* to) __asm__("link");
int guarded_linkat(int a, const char* from, int b, const char* to, int flags) __asm__("linkat");
int guarded_truncate(const char* path, off_t length) __asm__("truncate");
int guarded_chdir(const char* path) __asm__("chdir");
}

using OpenV = int (*)(const char*, int, ...);
using OpenAtV = int (*)(int, const char*, int, ...);
using Open2 = int (*)(const char*, int);
using OpenAt2 = int (*)(int, const char*, int);
using Creat = int (*)(const char*, mode_t);
using FOpen = FILE* (*)(const char*, const char*);
using FReopen = FILE* (*)(const char*, const char*, FILE*);
using OpenDir = DIR* (*)(const char*);
using MkdirAt = int (*)(int, const char*, mode_t);
using Path1 = int (*)(const char*);
using UnlinkAt = int (*)(int, const char*, int);
using Path2 = int (*)(const char*, const char*);
using RenameAt = int (*)(int, const char*, int, const char*);
using RenameAt2 = int (*)(int, const char*, int, const char*, unsigned);
using SymlinkAt = int (*)(const char*, int, const char*);
using LinkAt = int (*)(int, const char*, int, const char*, int);
using Truncate = int (*)(const char*, off_t);

int guarded_open(const char* path, int flags, ...) {
    va_list rest;
    va_start(rest, flags);
    const mode_t mode = mode_of(flags, rest);
    va_end(rest);
    if (refused("open", path, CALLER)) return -1;
    REAL(OpenV, open, -1);
    return real_open(path, flags, mode);
}
int guarded_open64(const char* path, int flags, ...) {
    va_list rest;
    va_start(rest, flags);
    const mode_t mode = mode_of(flags, rest);
    va_end(rest);
    if (refused("open64", path, CALLER)) return -1;
    REAL(OpenV, open64, -1);
    return real_open64(path, flags, mode);
}
int guarded_open_2(const char* path, int flags) {
    if (refused("open", path, CALLER)) return -1;
    REAL(Open2, __open_2, -1);
    return real___open_2(path, flags);
}
int guarded_open64_2(const char* path, int flags) {
    if (refused("open64", path, CALLER)) return -1;
    REAL(Open2, __open64_2, -1);
    return real___open64_2(path, flags);
}
int guarded_openat(int dir, const char* path, int flags, ...) {
    va_list rest;
    va_start(rest, flags);
    const mode_t mode = mode_of(flags, rest);
    va_end(rest);
    if (refused("openat", path, CALLER)) return -1;
    REAL(OpenAtV, openat, -1);
    return real_openat(dir, path, flags, mode);
}
int guarded_openat64(int dir, const char* path, int flags, ...) {
    va_list rest;
    va_start(rest, flags);
    const mode_t mode = mode_of(flags, rest);
    va_end(rest);
    if (refused("openat64", path, CALLER)) return -1;
    REAL(OpenAtV, openat64, -1);
    return real_openat64(dir, path, flags, mode);
}
int guarded_openat_2(int dir, const char* path, int flags) {
    if (refused("openat", path, CALLER)) return -1;
    REAL(OpenAt2, __openat_2, -1);
    return real___openat_2(dir, path, flags);
}
int guarded_openat64_2(int dir, const char* path, int flags) {
    if (refused("openat64", path, CALLER)) return -1;
    REAL(OpenAt2, __openat64_2, -1);
    return real___openat64_2(dir, path, flags);
}
int guarded_creat(const char* path, mode_t mode) {
    if (refused("creat", path, CALLER)) return -1;
    REAL(Creat, creat, -1);
    return real_creat(path, mode);
}
int guarded_creat64(const char* path, mode_t mode) {
    if (refused("creat64", path, CALLER)) return -1;
    REAL(Creat, creat64, -1);
    return real_creat64(path, mode);
}
FILE* guarded_fopen(const char* path, const char* mode) {
    if (refused("fopen", path, CALLER)) return nullptr;
    REAL(FOpen, fopen, nullptr);
    return real_fopen(path, mode);
}
FILE* guarded_fopen64(const char* path, const char* mode) {
    if (refused("fopen64", path, CALLER)) return nullptr;
    REAL(FOpen, fopen64, nullptr);
    return real_fopen64(path, mode);
}
FILE* guarded_freopen(const char* path, const char* mode, FILE* file) {
    if (refused("freopen", path, CALLER)) return nullptr;
    REAL(FReopen, freopen, nullptr);
    return real_freopen(path, mode, file);
}
FILE* guarded_freopen64(const char* path, const char* mode, FILE* file) {
    if (refused("freopen64", path, CALLER)) return nullptr;
    REAL(FReopen, freopen64, nullptr);
    return real_freopen64(path, mode, file);
}
DIR* guarded_opendir(const char* path) {
    if (refused("opendir", path, CALLER)) return nullptr;
    REAL(OpenDir, opendir, nullptr);
    return real_opendir(path);
}
int guarded_mkdir(const char* path, mode_t mode) {
    if (refused("mkdir", path, CALLER)) return -1;
    REAL(Creat, mkdir, -1);
    return real_mkdir(path, mode);
}
int guarded_mkdirat(int dir, const char* path, mode_t mode) {
    if (refused("mkdirat", path, CALLER)) return -1;
    REAL(MkdirAt, mkdirat, -1);
    return real_mkdirat(dir, path, mode);
}
int guarded_rmdir(const char* path) {
    if (refused("rmdir", path, CALLER)) return -1;
    REAL(Path1, rmdir, -1);
    return real_rmdir(path);
}
int guarded_unlink(const char* path) {
    if (refused("unlink", path, CALLER)) return -1;
    REAL(Path1, unlink, -1);
    return real_unlink(path);
}
int guarded_unlinkat(int dir, const char* path, int flags) {
    if (refused("unlinkat", path, CALLER)) return -1;
    REAL(UnlinkAt, unlinkat, -1);
    return real_unlinkat(dir, path, flags);
}
int guarded_rename(const char* from, const char* to) {
    if (refused("rename", from, CALLER) || refused("rename", to, CALLER)) return -1;
    REAL(Path2, rename, -1);
    return real_rename(from, to);
}
int guarded_renameat(int a, const char* from, int b, const char* to) {
    if (refused("renameat", from, CALLER) || refused("renameat", to, CALLER)) return -1;
    REAL(RenameAt, renameat, -1);
    return real_renameat(a, from, b, to);
}
int guarded_renameat2(int a, const char* from, int b, const char* to, unsigned flags) {
    if (refused("renameat2", from, CALLER) || refused("renameat2", to, CALLER)) return -1;
    REAL(RenameAt2, renameat2, -1);
    return real_renameat2(a, from, b, to, flags);
}
// A link refused where it is made, and where it leads: through it /data/UserData would be reached by another name.
int guarded_symlink(const char* to, const char* path) {
    if (refused("symlink", path, CALLER) || refused("symlink", to, CALLER)) return -1;
    REAL(Path2, symlink, -1);
    return real_symlink(to, path);
}
int guarded_symlinkat(const char* to, int dir, const char* path) {
    if (refused("symlinkat", path, CALLER) || refused("symlinkat", to, CALLER)) return -1;
    REAL(SymlinkAt, symlinkat, -1);
    return real_symlinkat(to, dir, path);
}
int guarded_link(const char* from, const char* to) {
    if (refused("link", from, CALLER) || refused("link", to, CALLER)) return -1;
    REAL(Path2, link, -1);
    return real_link(from, to);
}
int guarded_linkat(int a, const char* from, int b, const char* to, int flags) {
    if (refused("linkat", from, CALLER) || refused("linkat", to, CALLER)) return -1;
    REAL(LinkAt, linkat, -1);
    return real_linkat(a, from, b, to, flags);
}
int guarded_truncate(const char* path, off_t length) {
    if (refused("truncate", path, CALLER)) return -1;
    REAL(Truncate, truncate, -1);
    return real_truncate(path, length);
}
int guarded_chdir(const char* path) {
    if (refused("chdir", path, CALLER)) return -1;
    REAL(Path1, chdir, -1);
    return real_chdir(path);
}
#endif
