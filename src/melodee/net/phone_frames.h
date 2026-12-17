// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// What an iPhone's tethering interface sends (tools/iphone/iphone_link.cpp), as Linux's drivers/net/usb/ipheth.c reads
// it: NCM blocks that each hold up to 22 Ethernet frames, or on an older phone one frame after two bytes. The bytes are
// not trusted: nothing outside the `size` received is read, whatever they say.
namespace melodee::net {

enum class PhoneBlock : uint8_t { Frames, Empty, Control, Bad };

inline constexpr size_t phone_frame_min = 14, phone_frame_max = 1518; // an Ethernet header; with a VLAN tag
inline constexpr size_t phone_block_head = 108;                       // NTH16 (12), NDP16 (8), 22 entries of 4
inline constexpr unsigned phone_block_frames = 22;

// take(const uint8_t* frame, size_t size) for each whole frame, in order, until something is wrong (Bad; those before it
// were given). Control: the four bytes a phone sends first, no frame.
template <class Take> PhoneBlock read_phone_block(const uint8_t* block, size_t size, bool ncm, Take&& take) {
    const auto word = [&](size_t at) { return size_t(block[at]) | size_t(block[at + 1]) << 8; };
    const auto whole = [](size_t length) { return length >= phone_frame_min && length <= phone_frame_max; };
    if (size == 0) return PhoneBlock::Empty;
    if (size == 4 && block[0] == 0 && block[1] == 1) return PhoneBlock::Control;
    if (!ncm) {
        if (size < 2 || !whole(size - 2)) return PhoneBlock::Bad;
        take(block + 2, size - 2);
        return PhoneBlock::Frames;
    }
    if (size < phone_block_head || std::memcmp(block, "NCMH", 4) != 0 || word(10) != 12 || std::memcmp(block + 12, "NCM0", 4) != 0)
        return PhoneBlock::Bad;
    for (unsigned n = 0; n < phone_block_frames; ++n) {
        const size_t at = word(20 + n * 4), length = word(22 + n * 4);
        if (at == 0 && length == 0) return n ? PhoneBlock::Frames : PhoneBlock::Empty;
        if (at < phone_block_head || at >= size || length > size - at || !whole(length)) return PhoneBlock::Bad;
        take(block + at, length);
    }
    return PhoneBlock::Frames;
}

} // namespace melodee::net
