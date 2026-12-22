// Wet and bloody clothes (L14), with no game: grime_test.exe checks it. The game side is grimesync.h.
//
// A player's own game says how wet it is (_GET_PED_WETNESS_AMOUNT: 0 dry, 1 soaked; it dries by itself, about 0.026 a
// second) and whether it counts as bloody (_IS_BLOODY: its blood marks weighed against the game's threshold). Both go
// in NODE_GRIME (25: u8 wet in steps 0..kWetSteps, u8 flags, bit 0 bloody; the server passes it on as any node, an
// older client ignores it): when they change, at most every kSendMs, and every kAgainMs besides.
//
// The copy:
// - Wet: set to its player's (SET_PED_WETNESS_HEIGHT 1.0, then _SET_PED_WETNESS_AMOUNT, as the game's scripts soak a
//   ped) when the two are more than kSlack apart, at most every kFixMs; it then dries by itself as its player does. A
//   dry player (step 0) clears the copy's wetness (CLEAR_PED_WETNESS).
// - Blood: when its player turns bloody, the copy gets the game's blood damage pack (APPLY_PED_DAMAGE_PACK), unless
//   it is bloody already (a hit seen here), at most kBloodTries times kBloodTryMs apart. When its player is washed
//   (bloody, then not), the copy's blood goes (CLEAR_PED_BLOOD_DAMAGE). Only those two turns act on blood: a copy hit
//   here keeps its blood until its player's own game says the same.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace grime {

constexpr uint8_t NODE_GRIME = 25;
constexpr uint8_t kBloody = 1;  // flags bit 0
constexpr int kWetSteps = 15;
constexpr uint64_t kSendMs = 500;
constexpr uint64_t kAgainMs = 10000;
constexpr float kSlack = 1.5f / kWetSteps;  // a copy this close to its player's wetness is left drying by itself
constexpr uint64_t kFixMs = 1000;
constexpr uint64_t kBloodTryMs = 5000;
constexpr int kBloodTries = 2;

struct State {
    uint8_t wet = 0;  // 0..kWetSteps
    bool bloody = false;
    bool operator==(const State& o) const { return wet == o.wet && bloody == o.bloody; }
    bool operator!=(const State& o) const { return !(*this == o); }
};

// A wetness amount (any float the game gives) in steps.
inline uint8_t wetStep(float amount) {
    if (!std::isfinite(amount) || amount <= 0) return 0;
    return static_cast<uint8_t>(std::lround(std::min(amount, 1.0f) * kWetSteps));
}

inline float wetAmount(uint8_t step) { return static_cast<float>(std::min<int>(step, kWetSteps)) / kWetSteps; }

inline std::vector<uint8_t> write(const State& s) {
    return {static_cast<uint8_t>(std::min<int>(s.wet, kWetSteps)), static_cast<uint8_t>(s.bloody ? kBloody : 0)};
}

inline bool read(const std::vector<uint8_t>& d, State& s) {
    if (d.size() < 2) return false;
    s.wet = static_cast<uint8_t>(std::min<int>(d[0], kWetSteps));
    s.bloody = (d[1] & kBloody) != 0;
    return true;
}

struct Sender {
    bool sentOnce = false;
    State sent;
    uint64_t sentWhen = 0;
    bool due(const State& now, uint64_t ms) const {
        if (!sentOnce) return true;
        if (ms - sentWhen < kSendMs) return false;
        return now != sent || ms - sentWhen >= kAgainMs;
    }
    void done(const State& s, uint64_t ms) {
        sentOnce = true;
        sent = s;
        sentWhen = ms;
    }
};

// What to do to a copy's wetness.
enum class WetDo { None, Set, Clear };
inline WetDo wetFix(float copyAmount, uint8_t want) {
    if (!std::isfinite(copyAmount)) copyAmount = 0;
    if (want == 0) return copyAmount > kSlack ? WetDo::Clear : WetDo::None;
    return std::fabs(copyAmount - wetAmount(want)) > kSlack ? WetDo::Set : WetDo::None;
}

// A copy's blood, moved only by its player's turns.
enum class BloodDo { None, Apply, Clear };
struct Blood {
    bool want = false;   // its player is bloody
    bool clear = false;  // its player was just washed
    int tries = 0;
    uint64_t triedAt = 0;
    void told(bool bloody) {
        if (bloody && !want) {
            tries = 0;
            triedAt = 0;
            clear = false;
        } else if (!bloody && want) {
            clear = true;
        }
        want = bloody;
    }
    // A new copy (respawned, streamed in again): its player's blood is put on it again.
    void fresh() {
        tries = 0;
        triedAt = 0;
        clear = false;
    }
    BloodDo step(bool copyBloody, uint64_t ms) {
        if (clear) {
            clear = false;
            return copyBloody ? BloodDo::Clear : BloodDo::None;
        }
        if (!want || tries >= kBloodTries) return BloodDo::None;
        if (copyBloody) {
            tries = kBloodTries;  // bloody already: nothing more to add
            return BloodDo::None;
        }
        if (triedAt && ms - triedAt < kBloodTryMs) return BloodDo::None;
        ++tries;
        triedAt = ms ? ms : 1;
        return BloodDo::Apply;
    }
};

}  // namespace grime
