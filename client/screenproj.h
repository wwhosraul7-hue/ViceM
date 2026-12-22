// Whether the game's own GET_SCREEN_COORD_FROM_WORLD_COORD can be trusted for the name tags.
//
// The native answers in this build (seen in the game, 2026-12-15: a point 5 m in front of the camera gives
// 0.49997, 0.49931; a point behind it gives false and -1, -1). An older note said it "never answers", so the
// camera reading found by calibration stays as the fallback: until the native has answered once, a "not on
// screen" for a point our own projection puts well inside the picture counts as a miss, and after enough
// misses in a row the native is left alone for the session.
//
// No game and no Windows here, so it is tested without them (screenproj_test.cpp).
#pragma once

#include <cmath>
#include <cstdint>

namespace screenproj {

constexpr uint64_t kScreenCoord = 0x3374F13934AF2850ull;  // GET_SCREEN_COORD_FROM_WORLD_COORD(Vector3, float*, float*) -> BOOL
constexpr uint32_t kBuild = 1794606036u;                  // the build it was seen answering in
constexpr int kMissLimit = 120;                           // about 2 s of frames with a tag in view

enum State { kUntested = 0, kAnswers = 1, kOff = -1 };

struct Health {
    int state = kUntested;
    int misses = 0;
};

inline bool inPicture(float x, float y) {
    return std::isfinite(x) && std::isfinite(y) && x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f;
}

// One answer of the native for a point. `on`, `x`, `y`: what it said. `ownInside`: our own projection puts
// the point well inside the picture. True: use the native's answer (also its "not on screen"); false: use our
// own projection. Sets h.state to kOff, once, when the native is given up on.
inline bool judge(Health& h, bool on, float x, float y, bool ownInside) {
    if (h.state == kOff) return false;
    if (on && inPicture(x, y)) {
        h.state = kAnswers;
        h.misses = 0;
        return true;
    }
    if (h.state == kAnswers) return !on;  // "on screen" with values outside the picture: ours for this frame
    if (ownInside && ++h.misses >= kMissLimit) h.state = kOff;
    return false;
}

// Our projection is sure enough of a point to hold the native to it (away from the edges).
inline bool wellInside(bool on, float x, float y) { return on && x > 0.15f && x < 0.85f && y > 0.15f && y < 0.85f; }

}  // namespace screenproj
