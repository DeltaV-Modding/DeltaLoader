// Byte signatures from the mapping.
//
// A signature is a sequence of hex bytes with placeholders, for example
// "48 89 5C 24 10 48 89 7C 24 18 55 48 8D 6C 24 A9". A "??" stands for a
// byte that is not checked. The signature is the first line of a function;
// at runtime it proves that the expected function is still at the expected
// RVA.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace sw {

struct BytePattern {
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> mask;  // 0 = placeholder, 1 = must match

    // "48 89 ?? 10" -> bytes + mask. Empty or invalid inputs yield
    // std::nullopt; the caller should then abort fail-closed.
    static std::optional<BytePattern> parse(std::string_view text);

    bool matches(const std::uint8_t* data, std::size_t size) const;
    std::size_t size() const { return bytes.size(); }
};

}  // namespace sw
