// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/module_calls.h"
#include <algorithm>
#include <cstring>
#include <thread>

namespace schwung {

namespace {
using Clock = std::chrono::steady_clock;
int64_t now_ns() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }

void copy_into(char* to, size_t room, const std::string& from) {
    const size_t n = std::min(from.size(), room - 1);
    std::memcpy(to, from.data(), n);
    to[n] = 0;
}

void put_length(char* at, uint32_t length) { std::memcpy(at, &length, 4); }
uint32_t length_at(const char* at) {
    uint32_t length = 0;
    std::memcpy(&length, at, 4);
    return length;
}
} // namespace

bool ModuleCalls::rendering() const { return now_ns() - rendered_at.load(std::memory_order_acquire) < 50'000'000; }

// The caller's side of who calls the module (seq_cst both ways): it says it holds the module, then looks whether a
// block is in it or ran lately; the audio thread says it is in a block, then looks whether a caller holds it. One of
// the two always sees the other.
bool ModuleCalls::direct_begin() {
    direct.store(true);
    if (in_block.load() || rendering()) { direct.store(false); return false; }
    return true;
}
void ModuleCalls::direct_end() { direct.store(false); }

void ModuleCalls::apply(LoadedModule& module, const Set& set) {
    if (module.set_param) module.set_param(module.instance, set.key, set.long_value ? long_value.data() : set.value);
    if (set.long_value) long_state.store(0, std::memory_order_release);
}

void ModuleCalls::answer(LoadedModule& module) {
    int expected = 1;
    if (!read_state.compare_exchange_strong(expected, 2, std::memory_order_acq_rel)) return;
    auto call = module.get_param;
    size_t at = 0, written = 0;
    while (at < read_keys_length) {
        const char* key = read_keys.data() + at;
        const size_t length = std::strlen(key);
        at += length + 1;
        int n = call ? call(module.instance, key, scratch.data(), int(scratch.size())) : -1;
        const bool fits = n >= 0 && size_t(n) < scratch.size() && written + 4 + size_t(n) <= read_answer.size();
        if (written + 4 > read_answer.size()) break;
        put_length(read_answer.data() + written, fits ? uint32_t(n) : n >= 0 ? too_long_answer : ~0u);
        written += 4;
        if (fits) {
            std::memcpy(read_answer.data() + written, scratch.data(), size_t(n));
            written += size_t(n);
        }
    }
    read_answer_length = written;
    read_state.store(3, std::memory_order_release);
}

bool ModuleCalls::begin(LoadedModule& module) {
    in_block.store(true);
    if (direct.load()) { in_block.store(false); return false; }
    Set set;
    unsigned taken = 0;
    while (taken++ < 64 && sets.pop(set)) apply(module, set);
    answer(module);
    return true;
}

void ModuleCalls::end() {
    rendered_at.store(now_ns(), std::memory_order_release);
    in_block.store(false);
}

bool ModuleCalls::pending() const {
    return !sets.empty() || read_state.load(std::memory_order_acquire) == 1;
}

bool ModuleCalls::set(LoadedModule& module, const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> one(producers);
    Set made;
    copy_into(made.key, key_size, key);
    if (value.size() >= value_size) {
        if (value.size() >= long_size) return false;
        for (int waited = 0; long_state.load(std::memory_order_acquire) != 0; ++waited) {
            if (waited >= 100) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::memcpy(long_value.data(), value.data(), value.size());
        long_value[value.size()] = 0;
        long_state.store(1, std::memory_order_release);
        made.long_value = true;
    } else {
        copy_into(made.value, value_size, value);
    }
    if (!sets.push(made)) {
        if (made.long_value) long_state.store(0, std::memory_order_release);
        return false;
    }
    // No block to take it: set now, with what waited before it, the audio thread kept out.
    if (direct_begin()) {
        Set queued;
        while (sets.pop(queued)) apply(module, queued);
        direct_end();
    }
    return true;
}

std::vector<std::optional<std::string>> ModuleCalls::get(LoadedModule& module, const std::vector<std::string>& keys,
                                                         std::chrono::milliseconds wait, std::vector<bool>* too_long,
                                                         Clock::time_point last) {
    std::vector<std::optional<std::string>> out;
    out.reserve(keys.size());
    if (too_long) too_long->assign(keys.size(), false);
    std::lock_guard<std::mutex> one(producers);
    for (size_t first = 0; first < keys.size(); first += reads_a_block) {
        const size_t count = std::min<size_t>(reads_a_block, keys.size() - first);
        if (Clock::now() >= last) { // its time is up: the rest not asked
            out.resize(out.size() + count);
            continue;
        }
        read_keys_length = 0;
        for (size_t n = 0; n < count; ++n) {
            copy_into(read_keys.data() + read_keys_length, key_size, keys[first + n]);
            read_keys_length += std::strlen(read_keys.data() + read_keys_length) + 1;
        }
        bool answered = false;
        if (direct_begin()) { // no block runs: asked here, after what was set before it
            Set queued;
            while (sets.pop(queued)) apply(module, queued);
            read_state.store(1, std::memory_order_release);
            answer(module);
            direct_end();
            answered = true;
        } else {
            read_state.store(1, std::memory_order_release);
            const auto until = std::min(Clock::now() + wait, last);
            while (read_state.load(std::memory_order_acquire) != 3) {
                if (Clock::now() >= until) {
                    int expected = 1;
                    if (read_state.compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) break; // not taken: given up
                }
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            answered = read_state.load(std::memory_order_acquire) == 3;
        }
        size_t at = 0;
        for (size_t n = 0; n < count; ++n) {
            if (!answered || at + 4 > read_answer_length) { out.emplace_back(std::nullopt); continue; }
            const uint32_t length = length_at(read_answer.data() + at);
            at += 4;
            if (length == ~0u || length == too_long_answer) {
                if (too_long && length == too_long_answer) (*too_long)[first + n] = true;
                out.emplace_back(std::string());
                continue;
            }
            out.emplace_back(std::string(read_answer.data() + at, length));
            at += length;
        }
        read_state.store(0, std::memory_order_release);
    }
    return out;
}

} // namespace schwung
