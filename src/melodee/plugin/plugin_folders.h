// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

// Held by what moves plug-in folders and companion screens into place on the card, or away: unzip_plugins()
// (plugin_files.h), and the plug-in store's installer (store/plugin_installer.h), whose change is of several renames that
// nothing may come between. Only for the moves, never while a zip is unpacked or fetched.
namespace melodee {

inline std::mutex plugin_folders;

// Holds it; false, not held, once `stop` (null: none) is set while another has it.
inline bool hold_plugin_folders(std::unique_lock<std::mutex>& held, const std::atomic<bool>* stop) {
    held = std::unique_lock<std::mutex>(plugin_folders, std::defer_lock);
    while (!held.try_lock()) {
        if (stop && stop->load()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

} // namespace melodee
