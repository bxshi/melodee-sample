// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The view (melodee/schwung/private_view.h) for tests/test_schwung_view.py:
//
//   view_tests --start VIEW CODE        lays the view out as Melodee does when it starts (make_view())
//   view_tests --card VIEW CODE [CARD]  links the view to a card's Schwung folder, or to none, as set_card() does
//                                       (show_card()); prints "not whole" where it could not lay it all out
//   view_tests --module CARD            makes the card's folders as loading a module from it does
//                                       (make_card_folders()); prints "no card folders: <why>" where one is not made
//   view_tests VIEW PLACE [--make FOLDER | --storage | --names SERVERS RESOLVER OWN | --cat FILE | --sh SCRIPT]...
//                         [COMMAND ...]
//
// The last shows VIEW at PLACE as Melodee's main() does (VIEW "-": none shown, as Melodee is without one), prints
// "shown" or "not shown: <why>"; then, in order, makes each FOLDER as Melodee makes one (make_folders()), printing
// "make FOLDER: made", "there" or why not; prints the storage list as Melodee reads it (as_on_disk(Platform::storage())),
// a line a space; shows SERVERS ("a,b", "" none) in place of the file RESOLVER leads to, through OWN
// (show_name_servers()), printing "names: shown" or "names: not shown: <why>"; prints "cat FILE: " and FILE's lines
// joined by "; " (or "none"); runs SCRIPT with sh; then runs COMMAND in the mount namespace it is in now (the view's,
// or still the one it started in), as a program Melodee starts would. Its umask is Melodee's. The others run outside
// it, as they change only the view in RAM, which is the same folder on both sides.
#include "drivers/platform.h"
#include "melodee/schwung/private_view.h"
#include <sys/stat.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: view_tests --start VIEW CODE | --card VIEW CODE [CARD] | --module CARD\n"
                             "       view_tests VIEW PLACE [--make FOLDER | --storage | --names SERVERS RESOLVER OWN | --cat FILE |"
                             " --sh SCRIPT]... [COMMAND ...]\n");
        return 2;
    }
    umask(0077); // as Melodee's main()
    if (!std::strcmp(argv[1], "--start") && argc == 4) {
        std::string why;
        if (schwung::make_view(argv[2], argv[3], why)) return 0;
        std::printf("not made: %s\n", why.c_str());
        return 1;
    }
    if (!std::strcmp(argv[1], "--card") && argc >= 4 && argc <= 5) {
        if (!schwung::show_card(argv[2], argc == 5 ? argv[4] : "", argv[3])) std::printf("not whole\n");
        return 0;
    }
    if (!std::strcmp(argv[1], "--module") && argc == 3) {
        std::error_code error;
        if (schwung::make_card_folders(argv[2], error)) return 0;
        std::printf("no card folders: %s\n", error.message().c_str());
        return 1;
    }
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
        } else if (!std::strcmp(argv[at], "--names") && at + 3 < argc) {
            std::string why;
            if (schwung::show_name_servers(argv[at + 1], why, argv[at + 2], argv[at + 3])) std::printf("names: shown\n");
            else std::printf("names: not shown: %s\n", why.c_str());
            at += 3;
        } else if (!std::strcmp(argv[at], "--cat") && at + 1 < argc) {
            std::ifstream in(argv[++at]);
            std::string line, all;
            while (std::getline(in, line)) all += (all.empty() ? "" : "; ") + line;
            std::printf("cat %s: %s\n", argv[at], in.eof() || !all.empty() ? all.c_str() : "none");
        } else if (!std::strcmp(argv[at], "--sh") && at + 1 < argc) {
            std::fflush(stdout);
            const std::string script = argv[++at];
            if (std::system(script.c_str()) != 0) std::printf("sh failed: %s\n", script.c_str());
        } else {
            break;
        }
        std::fflush(stdout);
    }
    std::fflush(stdout);
    if (at < argc) {
        execvp(argv[at], argv + at);
        std::perror(argv[at]);
        return 127;
    }
    return shown || !std::strcmp(argv[1], "-") ? 0 : 1;
}
