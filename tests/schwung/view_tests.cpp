// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// show_at() (melodee/schwung/private_view.h) for tests/test_schwung_view.py:
//
//   view_tests VIEW PLACE [COMMAND ...]
//
// shows VIEW at PLACE as Melodee's main() does, prints "shown" or "not shown: <why>", then runs COMMAND in the mount
// namespace it is in now (the view's, or still the one it started in), as a program Melodee starts would.
#include "melodee/schwung/private_view.h"
#include <cstdio>
#include <string>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: view_tests VIEW PLACE [COMMAND ...]\n");
        return 2;
    }
    std::string why;
    const bool shown = schwung::show_at(argv[1], argv[2], why);
    if (shown) std::printf("shown\n");
    else std::printf("not shown: %s\n", why.c_str());
    std::fflush(stdout);
    if (argc > 3) {
        execvp(argv[3], argv + 3);
        std::perror(argv[3]);
        return 127;
    }
    return shown ? 0 : 1;
}
