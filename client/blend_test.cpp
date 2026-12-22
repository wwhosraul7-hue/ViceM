// blend_test: blend.h (the error blend and the teleport mark), no game.
#include <cmath>
#include <cstdio>
#include <cstdint>

#include "blend.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(c)) {                                                               \
            ++g_failed;                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                         \
    } while (0)

static float dist(const float a[3], const float b[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static void teleportTests() {
    float a[3] = {0, 0, 0};
    float walk[3] = {0.35f, 0, 0}, sprint[3] = {0.4f, 0, 0}, fall[3] = {0, 0, -2.75f}, car[3] = {5.0f, 0, 0};
    CHECK(!blend::isTeleport(a, walk, 0.05f));
    CHECK(!blend::isTeleport(a, sprint, 0.05f));
    CHECK(!blend::isTeleport(a, fall, 0.05f));    // a fall at 55 m/s
    CHECK(!blend::isTeleport(a, car, 0.05f));     // 100 m/s, but under 8 m
    float far[3] = {12, 0, 0}, map[3] = {3000, -2000, 40};
    CHECK(blend::isTeleport(a, far, 0.05f));      // 240 m/s
    CHECK(!blend::isTeleport(a, far, 0.5f));      // 24 m/s: a car's poses, not one
    CHECK(blend::isTeleport(a, far, 1.5f));       // after a loading screen
    CHECK(blend::isTeleport(a, map, 0.05f));
    CHECK(blend::isTeleport(a, map, 0.0f));
    // The span: after the pose before, up to and with the pose after; times that wrap.
    CHECK(blend::inSpan(1000, 1050, 1050));
    CHECK(blend::inSpan(1000, 1050, 1020));
    CHECK(!blend::inSpan(1000, 1050, 1000));
    CHECK(!blend::inSpan(1000, 1050, 1051));
    CHECK(blend::inSpan(0xFFFFFFF0u, 0x10u, 0x5u));
}

static void blendTests() {
    const uint32_t ms = 200;
    // A copy's point walking at 5 m/s, a frame every 16 ms: never eased, always where it is.
    {
        blend::Offset o;
        float pos[3] = {0, 0, 0}, vel[3] = {5, 0, 0}, out[3];
        uint64_t now = 1000;
        float worst = 0;
        for (int f = 0; f < 120; ++f, now += 16) {
            pos[0] = 5.0f * static_cast<float>(f) * 0.016f;
            blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
            worst = std::fmax(worst, dist(out, pos));
        }
        CHECK(o.blends == 0);
        CHECK(worst < 1e-4f);
    }
    // Run on past the newest pose, then the late pose puts the point 1.2 m back: the followed point does not jump; it
    // keeps on from where it was and comes to the pose within error_blend_ms.
    {
        blend::Offset o;
        float pos[3] = {0, 0, 0}, vel[3] = {5, 0, 0}, out[3], before[3];
        uint64_t now = 1000;
        for (int f = 0; f < 10; ++f, now += 16) {
            pos[0] = 5.0f * static_cast<float>(f) * 0.016f;
            blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        }
        before[0] = out[0], before[1] = out[1], before[2] = out[2];
        pos[0] -= 1.2f;  // the late pose: it had stopped earlier
        vel[0] = 0;
        blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        CHECK(o.blends == 1);
        CHECK(dist(out, before) < 0.15f);   // no jump back on this frame
        CHECK(dist(out, pos) > 1.0f);
        float prevGap = dist(out, pos);
        bool shrinking = true;
        for (int f = 0; f < 16; ++f) {
            now += 16;
            blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
            float gap = dist(out, pos);
            if (gap > prevGap + 1e-5f) shrinking = false;
            prevGap = gap;
        }
        CHECK(shrinking);
        CHECK(dist(out, pos) < 1e-4f);      // 256 ms later: at the pose
    }
    // A step past the teleport distance is not eased: at the new place at once.
    {
        blend::Offset o;
        float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0}, out[3];
        blend::step(o, pos, vel, 1000, ms, blend::kTeleportM, out);
        pos[0] = 50;
        blend::step(o, pos, vel, 1016, ms, blend::kTeleportM, out);
        CHECK(dist(out, pos) < 1e-4f);
        CHECK(o.blends == 0);
    }
    // error_blend_ms=0: as before, the point as it is.
    {
        blend::Offset o;
        float pos[3] = {0, 0, 0}, vel[3] = {5, 0, 0}, out[3];
        blend::step(o, pos, vel, 1000, 0, blend::kTeleportM, out);
        pos[0] = -2;
        blend::step(o, pos, vel, 1016, 0, blend::kTeleportM, out);
        CHECK(dist(out, pos) < 1e-4f);
    }
    // Two late poses in a row: the second ease starts from where the first had got to, never a jump.
    {
        blend::Offset o;
        float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0}, out[3], last[3];
        uint64_t now = 1000;
        blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        pos[0] = 1.0f;
        now += 16;
        blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        last[0] = out[0], last[1] = out[1], last[2] = out[2];
        now += 50;
        blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        last[0] = out[0], last[1] = out[1], last[2] = out[2];
        pos[0] = 2.0f;
        now += 16;
        blend::step(o, pos, vel, now, ms, blend::kTeleportM, out);
        CHECK(dist(out, last) < 0.1f);
        CHECK(o.blends == 2);
    }
}

int main() {
    teleportTests();
    blendTests();
    std::printf("blend_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
