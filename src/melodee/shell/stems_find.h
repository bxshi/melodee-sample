// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <filesystem>
#include <fstream>
#include <string>

// Where the stem separator (shell/stems.h) is on the card, and the note program (shell/note_program.h) in the same way:
// in the stems folder (the notes folder) of the card folder the running app was
// copied from, which the base's sd-worker.sh writes to sd-folder beside the app's copy in RAM. That is
// autorun/melodee for a release, autorun/sample-base for `device.py install-sd`, and wherever a boot menu keeps the
// release (SampleBoot: autorun/mods/<name>/melodee). Without it (an app started by `device.py start`), the fixed
// folders: autorun/melodee, autorun/sample-base, then sample-base at the card's top for an install from before.
namespace melodee {

inline constexpr const char* stems_program_name = "melodee-stems";

// The path of `name` in `folder`/`own`, empty when it is not there.
inline std::string program_in(const std::filesystem::path& folder, const char* own, const char* name) {
    std::error_code error;
    const auto path = folder / own / name;
    return std::filesystem::is_regular_file(path, error) ? path.string() : std::string();
}

// The card folder the app in `app_folder` was copied from (install/sd-worker.sh), empty when it was not.
inline std::string release_sd_folder(const std::filesystem::path& app_folder) {
    std::ifstream in(app_folder / "sd-folder");
    std::string folder;
    if (!std::getline(in, folder) || folder.empty() || folder[0] != '/') return {};
    return folder;
}

// `own`: the program's own folder there; `card_top`: the card's top folder; `sd_folder`: the card folder the app was
// copied from (empty: not known). Empty when the program is in neither.
inline std::string find_card_program(const char* own, const char* name, const std::string& card_top, const std::string& sd_folder = {}) {
    namespace fs = std::filesystem;
    if (!sd_folder.empty())
        if (auto path = program_in(sd_folder, own, name); !path.empty()) return path;
    if (card_top.empty()) return {};
    for (const char* folder : {"autorun/melodee", "autorun/sample-base", "sample-base"})
        if (auto path = program_in(fs::path(card_top) / folder, own, name); !path.empty()) return path;
    return {};
}
inline std::string find_stems_program(const std::string& card_top, const std::string& sd_folder = {}) {
    return find_card_program("stems", stems_program_name, card_top, sd_folder);
}

} // namespace melodee
