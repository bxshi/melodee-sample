// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

// What a sample file sounds like, as a number: the same for a copy of it under another name or in another folder, so a
// print (model/print.h, PrintRecord::sound) stays good when a save copies the project's samples (issue 90).
namespace melodee {

// 0: not a file that can be read. A WAV by its format and its frames alone (Chop writes a sample's slices into the file,
// beside them), any other file whole. Of more than `whole` bytes, 256 pieces of 64 kB from end to end are read, and the length.
inline uint64_t sample_sound(const std::string& path, uint64_t whole = 16u << 20) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return 0;
    const std::streamoff end = file.tellg();
    if (end <= 0) return 0;
    const uint64_t size = uint64_t(end);
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](const char* bytes, size_t n) {
        size_t at = 0;
        for (; at + 8 <= n; at += 8) { uint64_t word; std::memcpy(&word, bytes + at, 8); h = (h ^ word) * 0x100000001b3ull; h ^= h >> 29; }
        for (; at < n; ++at) h = (h ^ uint8_t(bytes[at])) * 0x100000001b3ull;
    };
    auto read = [&](uint64_t at, char* to, size_t n) { file.clear(); file.seekg(std::streamoff(at)); return bool(file.read(to, std::streamsize(n))); };
    uint64_t from = 0, length = size;
    char head[12];
    if (size >= 12 && read(0, head, 12) && !std::memcmp(head, "RIFF", 4) && !std::memcmp(head + 8, "WAVE", 4)) {
        for (uint64_t at = 12; at + 8 <= size;) {
            uint8_t chunk[8];
            if (!read(at, reinterpret_cast<char*>(chunk), 8)) return 0;
            const uint64_t n = uint64_t(chunk[4]) | uint64_t(chunk[5]) << 8 | uint64_t(chunk[6]) << 16 | uint64_t(chunk[7]) << 24;
            at += 8;
            if (!std::memcmp(chunk, "data", 4)) { from = at; length = std::min(n, size - at); break; }
            if (!std::memcmp(chunk, "fmt ", 4)) {
                std::vector<char> format(size_t(std::min<uint64_t>(n, 64)));
                if (at + format.size() > size || !read(at, format.data(), format.size())) return 0;
                mix(format.data(), format.size());
            }
            at += n + (n & 1);
        }
    }
    mix(reinterpret_cast<const char*>(&length), sizeof(length));
    constexpr uint64_t piece = 64u << 10, pieces = 256;
    std::vector<char> bytes(piece);
    const bool all = length <= std::max(whole, piece);
    const uint64_t count = all ? (length + piece - 1) / piece : pieces;
    for (uint64_t k = 0; k < count; ++k) {
        const uint64_t at = all ? k * piece : (length - piece) * k / (pieces - 1);
        const size_t n = size_t(std::min(piece, length - at));
        if (!read(from + at, bytes.data(), n)) return 0;
        mix(bytes.data(), n);
    }
    return h ? h : 1;
}

} // namespace melodee
