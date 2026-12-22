// Where a player looks, for its copy's head (look_sync), with no game: look_test.exe checks it. The game side is
// lookat.h.
//
// A player looks where its camera points: a spot 60 m along the camera (aimPoint, as aiming and pointing use). It is
// sent (NODE_LOOK, 24: u8 1/0, then f32 x, y, z while 1; the server passes it on as any node, an older client ignores
// it) while the player is on foot and the spot is within kMaxDeg of where its body faces: further round, a head
// cannot turn that far and the copy looks ahead. A start or a stop at once; while looking, the spot when it moved
// kMoveM, at most every kSendMs, and every kAgainMs besides. The copy's head is turned to the spot with SET_IK_TARGET
// every frame while it is on: part 1 is the head in GTA V's numbering; the exe handles parts 3 and 4 as the arms
// (game+0x4BE2A80), as V does, and pointing already turns part 4, the right arm (gear.h).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace look {

constexpr uint8_t NODE_LOOK = 24;
constexpr float kMaxDeg = 100.0f;
constexpr uint64_t kSendMs = 200;
constexpr uint64_t kAgainMs = 3000;
constexpr float kMoveM = 2.5f;  // at 60 m, about 2.4 degrees
constexpr int kIkHead = 1;

// Whether a body at `pos` facing `headingDeg` (the game's heading: 0 north, counter-clockwise) can look at `at`.
inline bool canLook(const float pos[3], float headingDeg, const float at[3]) {
    float dx = at[0] - pos[0], dy = at[1] - pos[1];
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) return false;
    float h = headingDeg * 3.14159265f / 180.0f;
    float fx = -std::sin(h), fy = std::cos(h);
    float cosA = (dx * fx + dy * fy) / len;
    return cosA >= std::cos(kMaxDeg * 3.14159265f / 180.0f);
}

struct Sender {
    bool sentOn = false;
    float sentAt[3] = {};
    uint64_t sentWhen = 0;
    bool due(bool on, const float at[3], uint64_t now) const {
        if (on != sentOn) return true;
        if (!on || now - sentWhen < kSendMs) return false;
        if (now - sentWhen >= kAgainMs) return true;
        float dx = at[0] - sentAt[0], dy = at[1] - sentAt[1], dz = at[2] - sentAt[2];
        return dx * dx + dy * dy + dz * dz >= kMoveM * kMoveM;
    }
    void sent(bool on, const float at[3], uint64_t now) {
        sentOn = on;
        if (on) std::memcpy(sentAt, at, 12);
        sentWhen = now;
    }
};

inline std::vector<uint8_t> write(bool on, const float at[3]) {
    std::vector<uint8_t> d(on ? 13 : 1, 0);
    d[0] = on ? 1 : 0;
    if (on) std::memcpy(d.data() + 1, at, 12);
    return d;
}

inline bool read(const std::vector<uint8_t>& d, bool& on, float at[3]) {
    if (d.empty()) return false;
    on = (d[0] & 1) != 0;
    if (on && d.size() < 13) return false;
    if (on) {
        std::memcpy(at, d.data() + 1, 12);
        if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) return false;
    }
    return true;
}

}  // namespace look
