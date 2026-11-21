// net_blocks.hpp - the blocks that DeltaLoader puts behind a bundle of the connection (REPORT 3.230, 3.232).
//
// A game without DeltaLoader stops reading after the last message of a bundle, so everything behind it is ours. More than one
// library writes there (the mod handshake, the peer messages); each reader looks at ALL blocks from the cursor on and takes its
// own, and no reader moves the cursor (nothing reads after it). Two frame layouts exist:
//   "DLMH" (handshake, 3.230): magic u32, format u16, flags u16, payload length u32, payload, FNV-1a u32  -> 16 + length bytes
//   every later block:         magic u32, total length u32 (header and checksum included), payload, FNV-1a u32 of the payload
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sw::net_blocks {

inline constexpr std::uint32_t kMagicHandshake = 0x484d4c44;   // "DLMH"
inline constexpr std::uint32_t kMagicPeer = 0x4d504c44;        // "DLPM"
inline constexpr std::size_t kMaxBlock = 512 * 1024;

inline std::uint32_t fnv1a(const std::uint8_t* p, std::size_t n) {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

inline std::uint32_t rd32(const std::uint8_t* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// The block that starts at data[at]: its magic and full size. False when no block of a known layout starts there.
inline bool frame(const std::uint8_t* data, std::size_t size, std::size_t at, std::uint32_t& magic, std::size_t& length) {
    if (at + 8 > size) return false;
    magic = rd32(data + at);
    if (magic == kMagicHandshake) {
        if (at + 12 > size) return false;
        const std::size_t payload = rd32(data + at + 8);
        if (payload > kMaxBlock) return false;
        length = 16 + payload;
    } else if (magic == kMagicPeer) {
        length = rd32(data + at + 4);
        if (length < 12 || length > kMaxBlock) return false;
    } else {
        return false;
    }
    return at + length <= size;
}

// Finds the first block with `want` from data[0] on, walking over the other known blocks. offset/length of the block.
inline bool find(const std::uint8_t* data, std::size_t size, std::uint32_t want, std::size_t& offset, std::size_t& length) {
    std::size_t at = 0;
    std::uint32_t magic = 0;
    std::size_t len = 0;
    while (frame(data, size, at, magic, len)) {
        if (magic == want) {
            offset = at;
            length = len;
            return true;
        }
        at += len;
    }
    return false;
}

}  // namespace sw::net_blocks
