// A copy that aims and fires like its player: the decisions that need no game (aim_test.exe). aimsync.h turns them
// into the game's weapon task and walk-while-aiming task.
//
// This game has no TASK_AIM_GUN_AT_COORD and no TASK_SHOOT_AT_COORD. What it has:
// - TASK_SHOOT_WITH_WEAPON(ped, &block): the weapon task. The block is 0x68 bytes: mode at +0x00 (0 aim and hold,
//   1 fire), the target point at +0x30 (x, y, z), the duration in ms at +0x40 (-1: until told otherwise), the firing
//   pattern at +0x44, flags at +0x4C and +0x4D for a fire task, 1.0 at +0x50 and 1 at +0x5C.
// - TASK_GO_TO_COORD_WHILE_AIMING_AT_COORD(ped, goal, aim, move blend, stop radius, 0, 0, 0, none): walks and aims,
//   without firing.
//
// Ported from gecko-vimp (https://github.com/Geckomacabre/vimp, commit c4a47fe), crates/vimp-asi/src/shoot.rs (the
// parameter block, `retask_due`, `ahead_of`, the constants) and crates/vimp-asi/src/game.rs (`ped_aim`, `fire_shot`),
// GPL-3.0-or-later, Copyright (c) the vimp contributors; the walk-while-aiming task's arguments are ReVIved-MP's
// (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182, docs/findings/a92-grey-areas.md), GPL-3.0-or-later,
// Copyright (c) the ReVIvedMP contributors.
// Changed: written in C++ for VI:MP's client; one decision per frame (decide) that also covers a copy that walks
// while it aims and one that fires without aiming first.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace aim {

constexpr uint32_t kModeAim = 0, kModeFire = 1;
constexpr uint32_t kSingleShot = 0x5D60E4E0u;  // joaat("FIRING_PATTERN_SINGLE_SHOT")
constexpr uint32_t kGunMuzzle = 0x614C6A44u;   // joaat("gun_muzzle"): the muzzle bone of a weapon model
constexpr int32_t kFireMs = 300;               // a fire task lasts this long (one shot)
constexpr uint64_t kFireHoldMs = 400;          // no aim order this long after a fire task
constexpr float kRetaskTurn = 0.05f;           // the aim order is given again when the aim turns this much (~3 deg)
constexpr uint64_t kRetaskEveryMs = 3000;      // ... or after this long
constexpr uint64_t kRetaskMinMs = 300;         // ... and never sooner than this
constexpr uint64_t kAimFreshMs = 1000;         // an aim point older than this no longer counts (10 a second come)
constexpr uint64_t kAimLingerMs = 600;         // the weapon stays up this long after its player stops aiming: the
                                               // sender's "aiming" flickers (7 ups and downs in 2 s, 2026-12-11)
constexpr uint64_t kShotAimMs = 800;           // a copy keeps its weapon up this long after a shot
constexpr size_t kBlockSize = 0x70;            // the game reads 0x68 bytes

// The weapon task's parameter block.
inline void params(uint8_t b[kBlockSize], uint32_t mode, const float at[3], int32_t durationMs, uint32_t pattern) {
    std::memset(b, 0, kBlockSize);
    const float one = 1.0f;
    const uint32_t u1 = 1;
    std::memcpy(b + 0x00, &mode, 4);
    std::memcpy(b + 0x30, at, 12);
    std::memcpy(b + 0x40, &durationMs, 4);
    std::memcpy(b + 0x44, &pattern, 4);
    if (mode == kModeFire) {  // as the game's own fire tasks at a point
        b[0x4C] = 1;
        b[0x4D] = 1;
    }
    std::memcpy(b + 0x50, &one, 4);
    std::memcpy(b + 0x5C, &u1, 4);
}

// Whether an aiming copy's order is given again: its aim turned by kRetaskTurn seen from `from` (the copy), or
// kRetaskEveryMs passed; never within kRetaskMinMs.
inline bool retaskDue(const float was[3], const float at[3], const float from[3], uint64_t sinceMs, float turnRad = kRetaskTurn,
                      uint64_t minMs = kRetaskMinMs) {
    if (sinceMs < minMs) return false;
    if (sinceMs >= kRetaskEveryMs) return true;
    float a[3], b[3], la = 0, lb = 0, dot = 0;
    for (int i = 0; i < 3; ++i) {
        a[i] = was[i] - from[i];
        b[i] = at[i] - from[i];
        la += a[i] * a[i];
        lb += b[i] * b[i];
        dot += a[i] * b[i];
    }
    la = std::sqrt(la);
    lb = std::sqrt(lb);
    if (la < 0.01f || lb < 0.01f) return true;
    float c = dot / (la * lb);
    c = c > 1.0f ? 1.0f : (c < -1.0f ? -1.0f : c);
    return std::acos(c) > turnRad;
}

// A copy that walks or runs while it aims is re-ordered as GotTwoApples does (crates/gottwoapples-game/src/ped/
// state.rs, AimStateMachine, GPL-3.0-or-later, https://github.com/TideOPL/GotTwoApples): three movement classes (still,
// walk, run), the order's blend ratio 1 (walk) or 2 (run), the wanted blend ratio held every frame (clamped 0..2) with no
// move rate override, and a new order only after 6 frames and a turn of ~20 degrees of the aim or ~25 of the way (or a
// change of class): every order restarts the walk-while-aiming task's stride. (The walk-while-aiming task keeps its own
// pace, ~2.2 m/s, whatever the blend ratio, so the blend ratio is what sets the speed.)
constexpr float kRunStillMps = 0.35f;    // under this: still
constexpr float kRunWalkMps = 2.4f;      // under this: a walk, above: a run
constexpr uint64_t kRunMinMs = 100;      // 6 frames at 60 fps
constexpr float kRunAimTurn = 0.349066f; // 20 degrees
constexpr float kRunMoveCos = 0.906308f; // cos 25 degrees
inline uint8_t moveClass(float speedMps) { return speedMps < kRunStillMps ? 0 : (speedMps < kRunWalkMps ? 1 : 2); }
inline float classBlend(uint8_t cls) { return cls == 0 ? 0.0f : (cls == 1 ? 1.0f : 2.0f); }
inline float heldBlend(float mbr) { return mbr < 0.0f ? 0.0f : (mbr > 2.0f ? 2.0f : mbr); }
// Whether the walking aim order is given again: after kRunMinMs, when the class changed, the way turned 25 degrees
// (`cosMove` is the cosine between the last order's way and now), its end is near, or 2.5 s passed.
inline bool runOrderDue(uint8_t cls, uint8_t lastCls, float cosMove, bool endNear, uint64_t sinceMs) {
    if (sinceMs < kRunMinMs) return false;
    return cls != lastCls || cosMove < kRunMoveCos || endNear || sinceMs > 2500;
}

// Where a bullet starts when the muzzle bone is not found: `back` m from the weapon's origin toward the target.
inline void aheadOf(const float origin[3], const float to[3], float back, float out[3]) {
    float d[3] = {to[0] - origin[0], to[1] - origin[1], to[2] - origin[2]};
    float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int i = 0; i < 3; ++i) out[i] = l < 0.01f ? origin[i] : origin[i] + d[i] / l * back;
}

// What a copy's player does with its weapon, as the copy knows it.
struct Input {
    bool armed = false;        // the copy holds a weapon
    bool aiming = false;       // its player aims (the WEAPON node)
    float aimAt[3] = {};       // where, and when that came (0: never)
    uint64_t aimAtWhen = 0;
    float shotAt[3] = {};      // where its last shot went, and when (0: never)
    uint64_t shotAtWhen = 0;
};

// Whether the copy should have its weapon up now, and at what point: its player's aim while that is fresh, else
// its last shot for a moment (a shot from the hip, or a bot that sends no aim point).
inline bool wants(const Input& in, uint64_t now, float at[3]) {
    if (!in.armed) return false;
    bool aimFresh = in.aimAtWhen && now - in.aimAtWhen < (in.aiming ? kAimFreshMs : kAimLingerMs);
    bool shotFresh = in.shotAtWhen && now - in.shotAtWhen < kShotAimMs;
    if (!aimFresh && !shotFresh) return false;
    // The newer of the two.
    const float* p = aimFresh && (!shotFresh || in.aimAtWhen >= in.shotAtWhen) ? in.aimAt : in.shotAt;
    for (int i = 0; i < 3; ++i) at[i] = p[i];
    return std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2]);
}

// Fills in from a remote's weapon node (aim.h has no Remote type).
inline void inputFrom(bool armed, bool aiming, const float aimAt[3], uint64_t aimAtWhen, const float shotAt[3], uint64_t shotAtWhen,
                      Input& in) {
    in.armed = armed;
    in.aiming = aiming;
    in.aimAtWhen = aimAtWhen;
    in.shotAtWhen = shotAtWhen;
    for (int i = 0; i < 3; ++i) {
        in.aimAt[i] = aimAt[i];
        in.shotAt[i] = shotAt[i];
    }
}

// A receipt gap is not the capture gap: reliable delivery can bunch consecutive
// samples. Do not infer a faster rate than the configured aim cadence or
// project more than one observed step. A large change of ray (a snap/reversal,
// or a target changing depth very close to the ped) is a raw sample, not a
// trend. Use the existing walking aim re-order angle as the conservative
// ceiling for both the observed and projected angular step.
inline bool resolvedAt(const Input& in, const float prevAt[3], uint64_t prevWhen, uint64_t now, int extrapMs,
                       double aimEveryMs, const float origin[3], float at[3]) {
    if (!wants(in, now, at)) return false;
    if (extrapMs <= 0 || !in.aiming || !prevWhen || prevWhen >= in.aimAtWhen) return true;
    const uint64_t receivedGap = in.aimAtWhen - prevWhen;
    if (receivedGap >= kAimFreshMs || !std::isfinite(aimEveryMs) || aimEveryMs <= 0.0) return true;
    const double dt = std::fmax(static_cast<double>(receivedGap), aimEveryMs);
    const double age = static_cast<double>(now > in.aimAtWhen ? now - in.aimAtWhen : 0);
    const double t = std::fmin(1.0, std::fmin(age, static_cast<double>(extrapMs)) / dt);
    if (t <= 0.0 || (in.shotAtWhen && in.aimAtWhen < in.shotAtWhen)) return true;

    double raw[3], prev[3], next[3], point[3];
    for (int i = 0; i < 3; ++i) {
        raw[i] = static_cast<double>(in.aimAt[i]) - origin[i];
        prev[i] = static_cast<double>(prevAt[i]) - origin[i];
        point[i] = static_cast<double>(in.aimAt[i]) + (static_cast<double>(in.aimAt[i]) - prevAt[i]) * t;
        next[i] = point[i] - origin[i];
        if (!std::isfinite(point[i]) || std::fabs(point[i]) > std::numeric_limits<float>::max()) return true;
    }
    auto gradual = [&](const double ray[3]) {
        double dot = 0.0, a2 = 0.0, b2 = 0.0;
        for (int i = 0; i < 3; ++i) {
            dot += raw[i] * ray[i];
            a2 += raw[i] * raw[i];
            b2 += ray[i] * ray[i];
        }
        constexpr double kMinAimRaySquared = 0.0001;  // same 1 cm zero-ray guard as retaskDue
        return a2 > kMinAimRaySquared && b2 > kMinAimRaySquared &&
               dot >= std::cos(kRunAimTurn) * std::sqrt(a2 * b2);
    };
    if (gradual(prev) && gradual(next))
        for (int i = 0; i < 3; ++i) at[i] = static_cast<float>(point[i]);
    return true;  // retain the already validated raw point if the preview is unsafe
}

// A copy's reload (EVENT_RELOAD: TASK_RELOAD_WEAPON, which gives the ped task 163 in place of its aim task: game+0x44C7F90
// calls game+0x44DF610, the task giver game+0x1A5F680 with 0xA3). An aim order given again (its aim turned 3 degrees,
// or "the gun task is off": the reload is not the gun task) ended it at once. So a standing copy's aim orders wait while
// it reloads: kReloadCheckMs in any case, then while the game says it reloads (IS_PED_RELOADING), kReloadHoldMs at most.
// A walking copy is not held: its walk orders would stop.
constexpr uint64_t kReloadCheckMs = 400, kReloadHoldMs = 2500;
inline bool reloadHolds(uint64_t sinceMs, bool standing, bool reloading) {
    return standing && sinceMs < kReloadHoldMs && (sinceMs < kReloadCheckMs || reloading);
}

struct State {
    bool on = false;       // the copy has an aim order
    bool walking = false;  // ... the walking one
    float was[3] = {};     // where that order aims
    uint64_t given = 0;    // when it was given
    uint64_t fired = 0;    // when a fire task was given (0: none since the last aim order)
};

enum Action {
    NONE = 0,
    AIM_STAND,  // the weapon task in aim mode, held
    AIM_WALK,   // the walk-while-aiming task toward the walk goal
    END,        // aiming over: clear its tasks, the walk orders take over again
};

// One frame of a copy on foot. `want`/`at` from wants(); `moving`: the copy follows walk orders now (not standing);
// `walkOrder`: this frame would give a walk order (it must become the walking aim order, or the weapon comes down).
inline Action decide(State& s, bool want, const float at[3], bool moving, bool walkOrder, const float from[3], uint64_t now,
                     float aimTurn = kRetaskTurn, uint64_t minMs = kRetaskMinMs) {
    if (!want) {
        if (!s.on) return NONE;
        s = State{};
        return END;
    }
    if (s.fired) {
        if (now - s.fired < kFireHoldMs) return NONE;  // let the shot play
        s.fired = 0;
        s.given = 0;  // the fire task replaced the aim: given again now
    }
    bool give = !s.on || s.walking != moving || !s.given || (moving && walkOrder) || retaskDue(s.was, at, from, now - s.given, aimTurn, minMs);
    if (!give) return NONE;
    s.on = true;
    s.walking = moving;
    for (int i = 0; i < 3; ++i) s.was[i] = at[i];
    s.given = now;
    return moving ? AIM_WALK : AIM_STAND;
}

// Our own aim flag as it is sent. The game's "free aiming" drops for a frame or two several times a second while
// the aim button is held (seen 2026-12-11: 50 ms off every 300 ms); sent as it is, every drop is a reliable node and
// the copies lower and raise their weapon. It is held on until it has been off for kAimReleaseMs.
constexpr uint64_t kAimReleaseMs = 250;
struct OwnAim {
    bool out = false;       // what is sent
    bool raw = false;       // what the game said last
    uint64_t lastOn = 0;
    uint32_t blips = 0;     // drops held over (the flag came back in time)

    bool step(bool now_raw, uint64_t now) {
        if (now_raw) {
            if (out && !raw) ++blips;
            lastOn = now;
            out = true;
        } else if (out && now - lastOn >= kAimReleaseMs) {
            out = false;
        }
        raw = now_raw;
        return out;
    }
    // No weapon in hand: off at once.
    void drop() { out = raw = false; }
};

// Our own weapon as it is sent. As a passenger the game's current weapon can flip between the gun and nothing every
// frame (seen 2026-12-17 in a car flown at 90 m/s: the server logged ~20 changes a second for 2 minutes): sent as it
// is, every flip is a reliable node, a script event and a server log line, and the copies draw and holster. A new
// value is sent once the game has said it for kWeaponSettleMs in a row; a value that comes back before is a flip.
constexpr uint64_t kWeaponSettleMs = 200;
constexpr uint64_t kWeaponAimGraceMs = 500;
constexpr uint64_t kWeaponAimBit = uint64_t{1} << 63;
constexpr uint64_t kNoSentWeapon = ~uint64_t{0};

struct WeaponUpdate {
    bool send;
    uint64_t packed;
};

// Unknown/pending must never update the held item or start/refresh aim. A STOP
// can use the last published item, either on explicit release or once it ages out.
constexpr WeaponUpdate weaponUpdate(bool confirmed, bool recent, uint64_t held, bool aiming,
                                    bool aimDue, uint64_t lastSent) {
    if (confirmed) {
        const uint64_t packed = (held & ~kWeaponAimBit) | (aiming ? kWeaponAimBit : 0);
        return {packed != lastSent || (aiming && aimDue), packed};
    }
    if (lastSent != kNoSentWeapon && (lastSent & kWeaponAimBit) && (!aiming || !recent))
        return {true, lastSent & ~kWeaponAimBit};
    return {false, lastSent};
}
struct OwnWeapon {
    uint64_t out = 0;       // what is sent
    uint64_t cand = 0;      // what the game says now, waiting to settle
    uint64_t since = 0;     // when the game first said cand
    uint32_t flips = 0;     // values that did not last kWeaponSettleMs

    // A failed sample interrupts settling; an unreadable hand is not an empty hand.
    void unknown() { cand = out; }

    uint64_t step(uint64_t raw, uint64_t now) {
        if (raw == out) {
            if (cand != out) ++flips;
            cand = out;
            return out;
        }
        if (raw != cand) {
            if (cand != out) ++flips;
            cand = raw;
            since = now;
        }
        if (now - since >= kWeaponSettleMs) out = cand;
        return out;
    }
};

}  // namespace aim
