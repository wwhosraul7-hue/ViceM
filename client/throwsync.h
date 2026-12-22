// C9, C10: a grenade, molotov, sticky bomb or rocket another player throws or fires is seen flying. The decisions only,
// with no game (throwsync_test.exe checks them); the game side is polishsync.h (the thrower's launch, the stand-in).
//
// The thrower's game: _GET_PROJECTILE_LAUNCHED_BY_PED (rage.tools; its handler at game+0x4A857D0 looks through the
// projectiles for the one whose owner is the ped and whose launch frame is the last one, game+0x2568890) is asked
// every frame. A projectile found is read at once (where, how fast, its model) and again kMeasureMs later (how fast
// it falls: a thrown grenade falls, a rocket does not), and sent as EVENT_PROJECTILE at the moment it was launched.
//
// The other games: a stand-in of the same model, with no collision, no physics and nothing that can go off, flies
// from that point on the same curve (its starting speed, and the fall measured), comes to rest on the ground, and is
// removed when an explosion is shown near it (the blast itself comes as EVENT_EXPLOSION, boom.h) or after
// kFlyMaxMs / kRestMaxMs. So nothing is hurt or blown up twice.
//
// A copy never keeps a projectile of its own: one it launches here (a copy firing its weapon for its player's shot
// with a grenade or a launcher in hand) is removed in the next frame with _REMOVE_ALL_PROJECTILES_OWNED_BY_PED.
//
// EVENT_PROJECTILE (9) was in the protocol already (S30) with u32 weapon, f32 x, y, z, f32 vx, vy, vz: 28 bytes, that
// older games sent for any projectile near them, with their own position and no speed, and only counted. The model
// (u64) and the fall (f32) are added at the end (40 bytes); a message without them is counted and not shown.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace throwsync {

constexpr size_t kOldSize = 28, kSize = 40;
constexpr uint64_t kMeasureMs = 150;    // the second look at the projectile, for its fall
constexpr float kGravityMin = -20.0f;   // a fall faster than this is a bad read (a bounce in those 150 ms)
constexpr float kMaxSpeed = 250.0f;     // m/s: faster is not a projectile
constexpr uint64_t kFlyMaxMs = 8000;    // a stand-in still flying this long is removed
constexpr uint64_t kRestMaxMs = 15000;  // one that came to rest (a sticky bomb waits for its player): removed then
constexpr float kBoomRadius = 6.0f;     // an explosion shown this near a stand-in ends it
constexpr float kRestAbove = 0.05f;     // a stand-in at rest sits this far over the ground
constexpr int kMaxFlights = 8;          // stand-ins shown at once; more are counted and not shown

struct Launch {
    uint32_t weapon = 0;
    float pos[3] = {0, 0, 0};
    float vel[3] = {0, 0, 0};
    uint64_t model = 0;
    float az = 0;  // m/s2, the measured fall (0: none, a rocket)
};

inline std::vector<uint8_t> encode(const Launch& l) {
    std::vector<uint8_t> d(kSize, 0);
    std::memcpy(d.data(), &l.weapon, 4);
    std::memcpy(d.data() + 4, l.pos, 12);
    std::memcpy(d.data() + 16, l.vel, 12);
    std::memcpy(d.data() + 28, &l.model, 8);
    std::memcpy(d.data() + 36, &l.az, 4);
    return d;
}

// false for the older 28-byte message (no model) and for values that are not a projectile's.
inline bool decode(const std::vector<uint8_t>& d, Launch& l) {
    if (d.size() < kSize) return false;
    std::memcpy(&l.weapon, d.data(), 4);
    std::memcpy(l.pos, d.data() + 4, 12);
    std::memcpy(l.vel, d.data() + 16, 12);
    std::memcpy(&l.model, d.data() + 28, 8);
    std::memcpy(&l.az, d.data() + 36, 4);
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(l.pos[i]) || !std::isfinite(l.vel[i])) return false;
    if (!std::isfinite(l.az) || l.az > 0 || l.az < kGravityMin) return false;
    if (std::sqrt(l.vel[0] * l.vel[0] + l.vel[1] * l.vel[1] + l.vel[2] * l.vel[2]) > kMaxSpeed) return false;
    return l.model != 0;
}

// The fall between two reads of the up speed dtMs apart, kept between kGravityMin and 0.
inline float gravityFrom(float vz0, float vz1, uint64_t dtMs) {
    if (dtMs == 0) return 0;
    float a = (vz1 - vz0) * 1000.0f / static_cast<float>(dtMs);
    if (!std::isfinite(a) || a > 0) return 0;
    return a < kGravityMin ? kGravityMin : a;
}

// The thrower's side: one launch read now, measured again kMeasureMs later.
struct Measure {
    bool on = false;
    uint64_t at = 0;  // when it was launched
    float vz0 = 0;
    Launch l;

    void start(const Launch& launch, uint64_t now) {
        on = true;
        at = now;
        l = launch;
        vz0 = launch.vel[2];
    }
    bool due(uint64_t now) const { return on && now - at >= kMeasureMs; }
    // alive: the projectile is still there (a rocket that hit something within kMeasureMs is not: no fall then).
    Launch finish(bool alive, float vz1, uint64_t now) {
        on = false;
        l.az = alive ? gravityFrom(vz0, vz1, now - at) : 0;
        return l;
    }
};

// The other games' side: where a stand-in is, from its launch.
struct Flight {
    Launch l;
    uint64_t start = 0;  // when it was shown first
    bool resting = false;
    uint64_t restAt = 0;
    float rest[3] = {0, 0, 0};

    float seconds(uint64_t now) const { return now > start ? static_cast<float>(now - start) / 1000.0f : 0; }
    void where(uint64_t now, float out[3]) const {
        if (resting) {
            std::memcpy(out, rest, sizeof rest);
            return;
        }
        float t = seconds(now);
        out[0] = l.pos[0] + l.vel[0] * t;
        out[1] = l.pos[1] + l.vel[1] * t;
        out[2] = l.pos[2] + l.vel[2] * t + 0.5f * l.az * t * t;
    }
    void velocity(uint64_t now, float out[3]) const {
        float t = resting ? 0 : seconds(now);
        out[0] = resting ? 0 : l.vel[0];
        out[1] = resting ? 0 : l.vel[1];
        out[2] = resting ? 0 : l.vel[2] + l.az * t;
    }
    // ground: the ground's height under where it is now (known: it was read). Falling to it, it rests there.
    void land(uint64_t now, bool known, float ground) {
        if (resting || !known) return;
        float p[3], v[3];
        where(now, p);
        velocity(now, v);
        if (v[2] < 0 && p[2] <= ground + kRestAbove) {
            resting = true;
            restAt = now;
            rest[0] = p[0];
            rest[1] = p[1];
            rest[2] = ground + kRestAbove;
        }
    }
    bool expired(uint64_t now) const {
        return resting ? now - restAt >= kRestMaxMs : now - start >= kFlyMaxMs;
    }
    bool nearBoom(const float boom[3], uint64_t now) const {
        float p[3];
        where(now, p);
        float dx = p[0] - boom[0], dy = p[1] - boom[1], dz = p[2] - boom[2];
        return dx * dx + dy * dy + dz * dz <= kBoomRadius * kBoomRadius;
    }
};

// Its heading and pitch along its way, radians, as SET_ENTITY_ROTATION takes them here (order 2): a rocket points
// where it flies. Heading as the game's: 0 along +y, growing to the left.
inline void facing(const float v[3], float& pitch, float& heading) {
    float flat = std::sqrt(v[0] * v[0] + v[1] * v[1]);
    heading = std::atan2(-v[0], v[1]);
    pitch = std::atan2(v[2], flat);
}

}  // namespace throwsync
