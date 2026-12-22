#pragma once
#include <cstddef>
#include <cstdint>
#include "arm.h"

namespace reloadsync {

// A valid S22 identifies the actual copy's weapon, not merely the advertised node.
// A legacy sender may supply a weapon-info hash; the caller maps that through
// the copy's own inventory before deciding. No anonymous fallback to the node.
inline uint32_t decode(const uint8_t* data, std::size_t size) {
    if (size != 8) return 0;
    uint64_t hash = 0;
    for (unsigned i = 0; i < 8; ++i) hash |= uint64_t(data[i]) << (i * 8);
    if ((hash >> 32) != 0) return 0; // canonical and old native hashes are 32-bit
    return arm::normalize(hash);
}

constexpr int kMaxLatenessMs = 500;
inline bool mayPlay(int late, bool ready, uint32_t wanted, uint32_t held) {
    return late >= 0 && late <= kMaxLatenessMs && ready && wanted && held == wanted;
}
}
