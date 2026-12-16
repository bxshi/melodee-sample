// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// show_at() (melodee/schwung/private_view.h) for tests/test_schwung_view.py:
//
//   view_tests VIEW PLACE [--make FOLDER]... [--storage] [COMMAND ...]
//
// shows VIEW at PLACE as Melodee's main() does (VIEW "-": none shown, as Melodee is without one), prints "shown" or
// "not shown: <why>"; then makes each FOLDER as Melodee makes one (make_folders()), printing "make FOLDER: made",
// "there" or why not; prints the storage list as Melodee reads it (as_on_disk(Platform::storage())), a line a space;
// then runs COMMAND in the mount namespace it is in now (the view's, or still the one it started in), as a program
// Melodee starts would. Its umask is Melodee's.
#include "drivers/platform.h"
#include "melodee/schwung/private_view.h"
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <system_error>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: view_tests VIEW PLACE [--make FOLDER]... [--storage] [COMMAND ...]\n");
        return 2;
    }
    umask(0077); // as Melodee's main()
    bool shown = false;
    if (std::strcmp(argv[1], "-") != 0) {
        std::string why;
        shown = schwung::show_at(argv[1], argv[2], why);
        if (shown) std::printf("shown\n");
        else std::printf("not shown: %s\n", why.c_str());
    }
    int at = 3;
    for (; at < argc; ++at) {
        if (!std::strcmp(argv[at], "--make") && at + 1 < argc) {
            std::error_code error;
            const bool made = schwung::make_folders(argv[++at], error);
            std::printf("make %s: %s\n", argv[at], error ? error.message().c_str() : made ? "made" : "there");
        } else if (!std::strcmp(argv[at], "--storage")) {
            for (const auto& space : schwung::as_on_disk(Platform().storage()))
                std::printf("storage %s %s %s %s %llu %llu\n", space.device.c_str(), space.path.c_str(), space.type.c_str(),
                            space.read_only ? "ro" : "rw", (unsigned long long)space.free_bytes, (unsigned long long)space.total_bytes);
        } else {
            break;
        }
    }
    std::fflush(stdout);
    if (at < argc) {
        execvp(argv[at], argv + at);
        std::perror(argv[at]);
        return 127;
    }
    return shown || !std::strcmp(argv[1], "-") ? 0 : 1;
}
