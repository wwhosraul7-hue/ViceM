// Names for the body controls (SetPedBodyShape(ped, { neck_fat = 0.4 })): a name stands for one control, or for the
// two controls the game keeps on either side of a ped's own value ("more" and "less").
//
// The table comes from T0YY's VI:MP pull request #184 (rebased by BIGxMIGS in #282), a port of Kerosene's Body Shape
// (0.10.0, MIT, ACDevkit/Kerosene, src/bodyshape.cpp), which follows the Modmee Character Editor and the research of
// KLVS and Z-ROX; the names were worked out by SixNG (holdmysocks, GPL-3.0). See THIRD_PARTY.md.
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "bodyshape.h"

namespace bodynames {

// kind: 0 shape, 1 fat, 2 muscle. less 0: one control only (a negative value lowers it).
struct Name {
    const char* key;
    uint32_t more, less;
    int kind;
};
constexpr Name kNames[] = {
    {"chest_fat", 0xFBC18785u, 0x47164EB7u, 1},
    {"chest_muscle", 0xF8CA1901u, 0u, 2},
    {"breast_size", 0x377B0101u, 0x48F90678u, 0},
    {"breast_height", 0xF9BC636Eu, 0x12B6DD5Fu, 0},
    {"breast_spacing", 0xB3E7142Fu, 0x36C800C8u, 0},
    {"breast_round", 0x8A7D0C78u, 0xB2EFCB7Fu, 0},
    {"cleavage", 0xF9DC7B4Cu, 0xC7717EDFu, 0},
    {"chest_height", 0xA064C82Bu, 0x9B89A2B0u, 0},
    {"belly_fat", 0xEFC858C0u, 0x74A5940Eu, 1},
    {"belly_muscle", 0x860A629Au, 0u, 2},
    {"belly_round", 0xA1AEDE2Au, 0u, 0},
    {"love_handles", 0xB0C81E7Fu, 0x9FFEC641u, 1},
    {"love_handles_muscle", 0x3F088CD7u, 0u, 2},
    {"hip_fat", 0x0978BF99u, 0x596B89F1u, 1},
    {"hip_muscle", 0xFC1AAED3u, 0u, 2},
    {"hip_width", 0x6C83D62Bu, 0u, 0},
    {"hip_height", 0xA64A2B22u, 0xEE16A69Cu, 0},
    {"butt_fat", 0xB65F7951u, 0x1D70BFC2u, 1},
    {"butt_muscle", 0x2267FEEBu, 0u, 2},
    {"butt_size", 0x5A502AE2u, 0u, 0},
    {"thigh_fat", 0x525A6395u, 0x7636CA63u, 1},
    {"thigh_muscle", 0x9E37DC2Eu, 0u, 2},
    {"calf_fat", 0x4C92B04Au, 0xB3925C52u, 1},
    {"calf_muscle", 0x798AA11Fu, 0u, 2},
    {"shoulder_fat", 0x6D8264CAu, 0xFB039566u, 1},
    {"shoulder_muscle", 0xAB82DA7Bu, 0u, 2},
    {"upper_arm_fat", 0xC8A41369u, 0x5A7029E5u, 1},
    {"upper_arm_muscle", 0x37657A6Bu, 0u, 2},
    {"biceps", 0xC0FD5915u, 0u, 2},
    {"triceps", 0xA981E727u, 0u, 2},
    {"forearm_fat", 0x7E5F130Bu, 0x49C5AC98u, 1},
    {"forearm_muscle", 0x33C4E1EAu, 0u, 2},
    {"back_fat", 0x722B3991u, 0xE79422CFu, 1},
    {"back_muscle", 0x083E8443u, 0u, 2},
    {"neck_fat", 0x334633C1u, 0xEFC4DBFFu, 1},
    {"neck_muscle", 0x97D111CFu, 0u, 2},
};

inline const Name* find(const char* key) {
    if (!key) return nullptr;
    for (const Name& n : kNames)
        if (std::strcmp(n.key, key) == 0) return &n;
    return nullptr;
}
// The name of a control and whether it is the "less" side, or nullptr.
inline const Name* of(uint32_t id, bool& less) {
    for (const Name& n : kNames) {
        if (n.more == id) { less = false; return &n; }
        if (n.less && n.less == id) { less = true; return &n; }
    }
    return nullptr;
}
// The offsets a name stands for: with two controls, a positive value goes to "more" and a negative one, as a positive
// offset, to "less"; the other side gets 0 so it is given back.
inline void expand(const Name& n, float value, std::vector<bodyshape::Control>& out) {
    if (!n.less) {
        out.push_back({n.more, value});
        return;
    }
    out.push_back({n.more, value > 0.f ? value : 0.f});
    out.push_back({n.less, value < 0.f ? -value : 0.f});
}

}  // namespace bodynames
