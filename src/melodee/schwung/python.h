// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

// A Python of a module's own, for the modules whose library runs Python programs (Webstream: every search and every
// play goes through bin/yt_dlp_daemon.py and bin/yt-dlp). The MPC has none. It comes with the module, one install as
// the musician sees it (manager.h): python-build-standalone's release, pinned below by its sum, fetched by the manager
// with the module's archive, then trimmed and precompiled into the module's unpacked folder before the installer marks
// it (installer.h install_archive()'s `add`), so both are put in place together or not at all, and removing the module
// removes its Python. Nothing of it is in Melodee's build or release.
//
// In the module's folder, few files (the card's clusters make many small ones large): bin/python3, lib/python313.zip
// (the standard library precompiled, without tkinter, idlelib, the tests, ensurepip, pip and turtledemo; Python finds
// it beside its binary), the standard library's shared objects in lib/python3.13/lib-dynload, and lib/python.melodee
// naming the release. A sitecustomize in the zip sends Webstream's helper's lines 4 ms apart (Webstream 0.5.1 polls
// its helper's pipe after a buffered read: lines that come together time each search out). The module's bin/yt-dlp
// (a zipapp, run as a program with PATH=/usr/local/bin:/usr/bin:/bin, where no python3 is) gets a start line that
// runs the Python beside it, and is precompiled the same way. A later Webstream that does both right works with
// both. Melodee runs the module's programs from RAM (the card is noexec: mpc_device.h), Python's among them.
namespace schwung {

struct PythonRelease {
    std::string path;   // below GitHub's address (manager.h ManagerSources::github)
    std::string sha256; // the file's, lower-case hex
    uint64_t size = 0;  // its bytes: what is fetched
};
// cpython 3.13.18, python-build-standalone 20261215, aarch64-unknown-linux-gnu, install_only_stripped.
PythonRelease python_release();
// What it adds to the module's folder, for the page. Measured with Webstream 0.5.1: python3 14,978,008 bytes, the zip
// 10,845,388, 60 shared objects 9,136,280, the stamp 104; yt-dlp precompiled 11,022,236 against its 3,022,494.
constexpr uint64_t python_on_card = 42'959'522;

// The modules that get one, by id.
bool needs_python(const std::string& id);
// Whether `folder` (a module's) holds the Python this Melodee puts there.
bool has_python(const std::string& folder);

// SHA-256, lower-case hex: of `n` bytes; of what the open file `fd` holds from where it is (empty, with `why`, where it
// cannot be read).
std::string sha256_hex(const void* data, size_t n);
std::string sha256_of(int fd, std::string& why);

// The Python release file `release` (its sum checked) added to `module`, an unpacked module's folder on the card. The
// manager's thread. The release's parts it keeps are unpacked into a folder of its own in `ram` (made there, removed
// after; the card is noexec), its own python3 run from there at the lowest priority there is (SCHED_IDLE) to precompile
// the standard library and the module's bin/yt-dlp, and the results copied into `module`. `stop` set: the program is
// ended, false with "stopped". False with `why`.
bool add_python(const std::string& release, const std::string& module, const std::string& ram, const std::atomic<bool>* stop,
                std::string& why);

} // namespace schwung
