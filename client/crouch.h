// Crouching told by the crouch button (Toggle) and checked by how far the head is below where it stands (Head), with no
// game: the game side (the button's taps, reading the head bone) is vimp.cpp's duckWatch; crouch_test.exe checks this.
//
// Why: the two natives ViceHook's table names for it do not tell it in this build, and rage.tools names both
// otherwise. Read from the exe (2026-12-16, again 2026-12-18): GET_PED_CROUCH_MOVEMENT (0x294D59B6750719B8) takes the
// ped as its SECOND argument and returns an index, -1 when the ped is in none; rage.tools reads it as
// _GET_PED_CURRENT_FORMATION_INDEX (the ped's slot in the first argument's group). IS_PED_DUCKING
// (0x4A3A181499F79EF6) answers whether any value of a float array of the ped (+0x240 of one of its components) is
// above 0; rage.tools: _IS_PED_EFFECT_ACTIVE. In a session neither moved while the player crouched. The head does:
// crouched, the head bone is ~0.4 m lower over the ped's own position than standing.
//
// Standing height is learned per ped generation (it differs by model and outfit): the highest offset seen recently on foot,
// lowered only slowly while standing, never while crouched. Crouched once the head is kDropOn below it for kHoldMs;
// standing again once it is less than kDropOff below.
#pragma once
#include <cstdint>
#include <cmath>

namespace crouch {

constexpr float kDropOn = 0.28f;    // m below standing: crouched (duck_drop_m)
constexpr float kDropOff = 0.15f;   // m below standing: up again
constexpr uint64_t kHoldMs = 150;   // held this long before it counts (a stumble, a landing)
constexpr float kMinOff = 0.15f;    // an offset outside these is a bad read (no head bone, a ragdoll)
constexpr float kMaxOff = 1.6f;
constexpr float kSettle = 0.002f;   // how fast the standing height comes down a frame while standing
constexpr float kRiseCap = 0.10f;
constexpr uint64_t kRiseMs = 3000;

enum class Evidence { pending, lowered, unchanged };

struct Verify {
    unsigned lowered = 0, unchanged = 0;
    // An unreadable bone or an ambiguous height cannot fail the capability.
    // Require two consistent observations (the caller spaces them in time).
    Evidence step(bool known, float before, float after) {
        const float drop = before - after;
        if (!known || !std::isfinite(drop) || before < kMinOff || before > kMaxOff ||
            after < kMinOff || after > kMaxOff || (drop > 0.10f && drop < 0.20f)) {
            lowered = unchanged = 0;
            return Evidence::pending;
        }
        if (drop >= 0.20f) {
            unchanged = 0;
            return ++lowered >= 2 ? Evidence::lowered : Evidence::pending;
        }
        lowered = 0;
        return ++unchanged >= 2 ? Evidence::unchanged : Evidence::pending;
    }
};

struct Head {
    float stand = 0;      // the head's height over the ped's position, standing
    bool have = false;    // stand is known
    bool upright = false;
    bool on = false;      // crouched
    uint64_t lowSince = 0;
    float base = 0;
    float highLow = 0;
    uint64_t highSince = 0;

    void reset() { *this = Head{}; }

    // offset: the head bone's height over the ped's position this frame; onFoot: walking, standing or running (not in a
    // vehicle, jumping, falling, climbing, swimming or ragdoll). dropOn: duck_drop_m. Returns whether it crouches.
    bool step(float offset, bool onFoot, uint64_t now, float dropOn = kDropOn) {
        upright = false;
        if (!onFoot || offset < kMinOff || offset > kMaxOff) {
            on = false;
            lowSince = 0;
            highSince = 0;
            return false;
        }
        if (!have) {
            stand = base = offset;
            have = true;
            upright = true;
            return on = false;
        }
        if (offset > base + kRiseCap) {
            if (!highSince || offset < highLow) highLow = offset;
            if (!highSince) highSince = now ? now : 1;
            if (now - highSince >= kRiseMs) {
                base = highLow;
                highSince = 0;
            }
        } else {
            highSince = 0;
        }
        float top = base + kRiseCap, up = offset < top ? offset : top;
        if (up > stand) stand = up;
        float drop = stand - offset;
        upright = drop < kDropOff;
        if (on) {
            if (drop < kDropOff) {
                on = false;
                lowSince = 0;
            }
            return on;
        }
        if (drop >= dropOn) {
            if (!lowSince) lowSince = now ? now : 1;
            if (now - lowSince >= kHoldMs) on = true;
        } else {
            lowSince = 0;
            if (offset < stand) stand += (offset - stand) * kSettle;  // standing: follows a lower stance (an outfit, a slope) slowly
            if (stand < base) base = stand;
        }
        return on;
    }
};

// Crouching told by the crouch button (0.3.3-beta.8 logs: INPUT_DUCK is a tap of ~30 ms that turns
// the crouch on or off, as the game does; no flag, native or head bone of this build said it). A tap on foot turns it
// over; it ends when the ped stops being on foot (vehicle, jump, fall, climb, swim) or sprints off (the game stands it
// up: faster than kSprintUpMps with the sprint button held). When the head can be read, it has the last word: a crouch
// the head never showed (still up kHeadCheckMs after the tap) is dropped, and the head crouching counts on its own.
constexpr float kSprintUpMps = 3.0f;
constexpr uint64_t kHeadCheckMs = 900;

struct Toggle {
    bool on = false;
    uint64_t since = 0;
    int taps = 0, dropped = 0;

    // tapped: the crouch button went down this frame. headKnown/headLow: what the head says, when it can be read.
    // Returns whether it crouches.
    bool step(bool tapped, bool onFoot, bool sprintHeld, float speedMps, uint64_t now, bool headKnown = false, bool headLow = false) {
        if (!onFoot) {
            on = false;
            return false;
        }
        if (tapped) {
            ++taps;
            on = !on;
            since = now;
        }
        if (on && sprintHeld && speedMps > kSprintUpMps && headKnown && !headLow) on = false;
        if (headKnown) {
            if (headLow) return true;
            if (on && now - since >= kHeadCheckMs) {
                on = false;
                ++dropped;
            }
        }
        return on;
    }
};

}  // namespace crouch
