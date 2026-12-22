// Local inspection only. Layout from Kerosene src/metaped.cpp (MIT), game 1.0.2.1.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace outfit {
using Snapshot = std::vector<std::array<uint32_t, 3>>;  // item, variant (outfit only), category

// Each block contains three entries. Never return a prefix as a complete outfit.
template <class Read32, class Read64>
bool components(uintptr_t meta, Snapshot& out, Read32 read32, Read64 read64) {
    out.clear();
    uint32_t count = 0;
    if (!meta || !read32(meta + 0x160, count) || count > 512) return false;
    Snapshot rows;
    rows.reserve(count);
    uint64_t block = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (i % 3 == 0 && (!read64(meta + 0x168 + 8 * (i / 3), block) || !block)) return false;
        uint64_t def = 0;
        uint32_t item = 0, slot = 0;
        if (!read64(block + 0x28 * (i % 3), def) || !def || !read32(def + 0x50, item) || !read32(def + 0x54, slot))
            return false;
        rows.push_back({item, 0, slot});
    }
    uint32_t end = 0;
    if (!read32(meta + 0x160, end) || end != count) return false;
    out.swap(rows);
    return true;
}
}  // namespace outfit
