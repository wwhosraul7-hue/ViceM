// A copy's corrections and its player's teleports, between games (blend_test.exe checks it, no game).
//
// - The error blend (error_blend_ms): the pose a copy follows is drawn on its player's timeline (interp.h). When a pose
//   comes late, the copy has been carried past the newest one by its velocity (poseAt), and the late pose then moves
//   where it should be at once: a jump back, or forward after a pause, that the copy followed as a turn or a slide.
//   GTA V's network blender hides most of these by easing the error out over a fixed time. Here the same: a step of
//   the followed point that its own motion does not explain is kept as an offset that goes to nothing in
//   error_blend_ms, whatever its size, so a 40 ms spike and a 400 ms one both show as a short ease. A step past
//   maxM (a teleport, a respawn) is not eased: the offset is dropped and the copy is placed as before.
// - The teleport mark (teleport_mark): a sender that moved more than kTeleportM between two of its poses faster than
//   any run, fall or car (kTeleportSpeed), or after a pause of a second (a loading screen), says so with an
//   EVENT_TELEPORT at that moment. A receiver then never draws the way between the two poses: the copy holds the
//   pose before until that moment, then is placed at the one after (vimp.cpp poseAt and drive).
#pragma once

#include <cmath>
#include <cstdint>

namespace blend {

constexpr float kTeleportM = 8.0f;        // a step shorter than this is never a teleport (drive's teleport_m too)
constexpr float kTeleportSpeed = 60.0f;   // m/s: faster than a run (7), a fall (55) or the poses of a car on foot
constexpr float kPauseS = 1.0f;           // a step after a pause this long (a loading screen) is one too
constexpr float kMinStepM = 0.3f;         // a step of the followed point under this is the curve's own wobble: left

// Whether our own step from `from` to `to` in `dtS` seconds is a teleport.
inline bool isTeleport(const float from[3], const float to[3], float dtS) {
    float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d <= kTeleportM) return false;
    if (dtS >= kPauseS || dtS <= 0.0f) return true;
    return d / dtS > kTeleportSpeed;
}

// Whether a teleport at `t` falls in the span from pose time `a` to `b` (a < t <= b, times that wrap).
inline bool inSpan(uint32_t a, uint32_t b, uint32_t t) {
    return static_cast<int32_t>(t - a) > 0 && static_cast<int32_t>(b - t) >= 0;
}

struct Offset {
    float off[3] = {};      // the offset at `at`, going to nothing over the blend time
    uint64_t at = 0;
    float prev[3] = {}, prevVel[3] = {};
    uint64_t prevT = 0;
    bool have = false;
    uint32_t blends = 0;    // steps eased (for the log)
    float largest = 0.0f;   // the largest step eased (m)
};

inline void reset(Offset& o) {
    uint32_t n = o.blends;
    float l = o.largest;
    o = Offset{};
    o.blends = n;
    o.largest = l;
}

// The offset left at `now`: linear from its value at `at` to nothing after `ms`.
inline void left(const Offset& o, uint64_t now, uint32_t ms, float out[3]) {
    float k = 0.0f;
    if (ms > 0 && now >= o.at && now - o.at < ms) k = 1.0f - static_cast<float>(now - o.at) / static_cast<float>(ms);
    for (int i = 0; i < 3; ++i) out[i] = o.off[i] * k;
}

// One frame: the followed point `pos` (moving at `vel`) at `now`; `out` is where to follow instead. ms 0: no blend.
inline void step(Offset& o, const float pos[3], const float vel[3], uint64_t now, uint32_t ms, float maxM, float out[3]) {
    float cur[3];
    left(o, now, ms, cur);
    if (ms == 0) {
        for (int i = 0; i < 3; ++i) out[i] = pos[i];
        reset(o);
        o.have = true;
    } else if (o.have && now > o.prevT) {
        float dt = static_cast<float>(now - o.prevT) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;  // a long frame: its motion is not trusted that far
        float jump[3], d2 = 0.0f;
        for (int i = 0; i < 3; ++i) {
            jump[i] = pos[i] - (o.prev[i] + o.prevVel[i] * dt);
            d2 += jump[i] * jump[i];
        }
        float d = std::sqrt(d2);
        if (d > maxM) {
            for (int i = 0; i < 3; ++i) cur[i] = 0.0f;
            o.at = 0;
            for (int i = 0; i < 3; ++i) o.off[i] = 0.0f;
        } else if (d > kMinStepM) {
            // What is left of the last ease plus this step, started again: the copy keeps on from where it was.
            float n2 = 0.0f;
            for (int i = 0; i < 3; ++i) {
                cur[i] -= jump[i];
                n2 += cur[i] * cur[i];
            }
            float n = std::sqrt(n2);
            if (n > maxM) for (int i = 0; i < 3; ++i) cur[i] *= maxM / n;
            for (int i = 0; i < 3; ++i) o.off[i] = cur[i];
            o.at = now;
            ++o.blends;
            if (d > o.largest) o.largest = d;
        }
    }
    for (int i = 0; i < 3; ++i) {
        out[i] = pos[i] + cur[i];
        o.prev[i] = pos[i];
        o.prevVel[i] = vel[i];
    }
    o.prevT = now;
    o.have = true;
}

}  // namespace blend
