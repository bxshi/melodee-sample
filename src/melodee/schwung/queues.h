// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <array>
#include <atomic>
#include <cstddef>

// Lock-free hand-offs between the threads that call a module and the rest,
// for the audio thread, which may not lock, allocate or wait. melodee-move's
// SPI cycle uses the same ring (its move/queues.h).
namespace schwung {

// One producer thread, one consumer thread. Holds Size - 1 items.
template <class T, size_t Size> class SpscRing {
    static_assert(Size >= 2 && (Size & (Size - 1)) == 0, "Size must be a power of two");
public:
    bool push(const T& item) {
        size_t head = write.load(std::memory_order_relaxed), next = (head + 1) & (Size - 1);
        if (next == read.load(std::memory_order_acquire)) return false;
        items[head] = item;
        write.store(next, std::memory_order_release);
        return true;
    }
    bool pop(T& item) {
        size_t tail = read.load(std::memory_order_relaxed);
        if (tail == write.load(std::memory_order_acquire)) return false;
        item = items[tail];
        read.store((tail + 1) & (Size - 1), std::memory_order_release);
        return true;
    }
    // Producer: how many more items push() takes now (at least; the
    // consumer may free more meanwhile).
    size_t room() const {
        size_t head = write.load(std::memory_order_relaxed), tail = read.load(std::memory_order_acquire);
        return Size - 1 - ((head - tail) & (Size - 1));
    }
    bool empty() const { return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire); }

private:
    std::array<T, Size> items {};
    std::atomic<size_t> write {0}, read {0};
};

} // namespace schwung
