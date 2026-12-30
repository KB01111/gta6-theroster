#pragma once

#include "core/types.h"

#include <algorithm>
#include <span>

namespace shellco {

// ViceHook's twelve-byte asset key starts with the little-endian item hash.
inline std::uint32_t outfit_item(const OutfitKey& key) {
    return key[0] | (std::uint32_t{key[1]} << 8) | (std::uint32_t{key[2]} << 16) |
        (std::uint32_t{key[3]} << 24);
}

inline std::size_t missing_pieces(std::span<const OutfitKey> saved, std::span<const std::uint32_t> worn) {
    return std::ranges::count_if(saved, [&](const auto& key) {
        return std::ranges::find(worn, outfit_item(key)) == worn.end();
    });
}

}
