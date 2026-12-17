// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/queues.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// What reaches a Schwung module from outside its audio thread (module_plugin.cpp), as Schwung's contract
// wants one thread for a module: once the rack plays it, the audio thread alone calls it. Values set from the rack's,
// the screen's or the MIDI thread are queued and set at the top of its next block; a read (its pages' getParam, a
// preset's name, its state for the project) is answered by the next block, the caller waiting for it. While no
// block runs (before the rack offers it, asleep, a tool), the caller calls the module itself, the audio thread kept
// out meanwhile: a block that finds it so skips the module (silence) rather than wait.
//
// The audio thread never allocates, locks or waits here: fixed slots, buffers made beforehand, atomics.
namespace schwung {

class ModuleCalls {
public:
    static constexpr size_t key_size = 64, value_size = 256, long_size = 65536;
    static constexpr unsigned reads_a_block = 32; // keys answered in one block at most

    // Any thread but the audio thread. A value too long for a slot (a whole state) goes through a buffer of its own,
    // in its place among the others; a second such waits for the first to be set, 100 ms at most (false then).
    bool set(LoadedModule& module, const std::string& key, const std::string& value);
    // Any thread but the audio thread: each key's answer, by the next block (`wait` at most for each block's worth),
    // or asked here while no block runs. An answer missing (no answer in time): nullopt; "" the module said nothing,
    // or its answer was too long to take (over 64 KB, Schwung's own limit): then `too_long`, where given, says so.
    // `last`: nothing asked or waited for past it, whatever the keys (a state read by a time): those left missing.
    std::vector<std::optional<std::string>> get(LoadedModule& module, const std::vector<std::string>& keys, std::chrono::milliseconds wait,
                                                 std::vector<bool>* too_long = nullptr,
                                                 std::chrono::steady_clock::time_point last = std::chrono::steady_clock::time_point::max());
    std::optional<std::string> get(LoadedModule& module, const std::string& key, std::chrono::milliseconds wait, bool* too_long = nullptr,
                                   std::chrono::steady_clock::time_point last = std::chrono::steady_clock::time_point::max()) {
        std::vector<bool> longer;
        auto answer = get(module, std::vector<std::string> {key}, wait, too_long ? &longer : nullptr, last)[0];
        if (too_long) *too_long = !longer.empty() && longer[0];
        return answer;
    }
    bool pending() const; // a value or a read waits for the audio thread (its next block should run)

    // Audio thread, around each block's calls into the module. begin() false: a caller holds the module now (the
    // block leaves it out); end() only after a begin() that said true.
    bool begin(LoadedModule& module);
    void end();

private:
    struct Set { char key[key_size] {}; char value[value_size] {}; bool long_value = false; };
    void apply(LoadedModule& module, const Set& set);
    void answer(LoadedModule& module);
    bool rendering() const; // a block ran in the last 50 ms
    bool direct_begin();    // the caller holds the module (no block runs meanwhile); false: blocks run, queue instead
    void direct_end();

    std::mutex producers; // the callers, one at a time (the queues have one producer)
    SpscRing<Set, 256> sets;
    std::atomic<int> long_state {0}; // 0 free, 1 queued (the audio thread's until set)
    std::vector<char> long_value = std::vector<char>(long_size);
    // The read: 0 none, 1 asked, 2 being answered, 3 answered. The keys asked, "\n" between; the answers, each as
    // its length (4 bytes; ~0u none, too_long_answer one that did not fit) and its bytes.
    static constexpr uint32_t too_long_answer = ~1u;
    std::atomic<int> read_state {0};
    std::vector<char> read_keys = std::vector<char>(reads_a_block * key_size);
    size_t read_keys_length = 0;
    std::vector<char> read_answer = std::vector<char>(long_size + reads_a_block * 8);
    size_t read_answer_length = 0;
    std::vector<char> scratch = std::vector<char>(long_size); // the audio thread's: one get_param()'s answer
    std::atomic<bool> in_block {false}, direct {false};
    std::atomic<int64_t> rendered_at {0}; // steady_clock, nanoseconds
};

} // namespace schwung
