// How fast a player goes, told from its buttons and its speed, and how a running copy is kept going; no game
// (gait_test.exe checks it). The game side is vimp.cpp (stateFlags, keepStraight, drive).
//
// Why (staging, 2026-12-16, 0.3.3-beta.7): a player sprinting at 5.2-5.6 m/s was sent as "run" (IS_PED_SPRINTING
// never said it), so its copy was given a run's pace (blend 2.5) and went 2-3.6 m/s, fell 2-4 m behind and was placed
// ahead every few seconds: "it stops, then a cut, then it is somewhere else". And at that speed the copy's go-straight
// order (8 m ahead, renewed past half way) was renewed every 1-1.5 s, each one restarting its stride.
// - input_gait (1): the sprint button held (INPUT_SPRINT, the joaat of V's name, as INPUT_VEH_EXIT already is) while
//   going over kSprintHeldMps, or going over kSprintMps whatever the buttons say, is a sprint.
// - run_horizon (1): a running copy's go-straight order looks kHorizonS of its speed ahead (at least 8 m) and is
//   renewed once less than kRenewPart of that is left, not at a fixed 4 m, or every 3 s.
// - The pace held on a running copy is the one that goes at its player's speed (blendFor), a sprint included. Before
//   (until 0.3.6-beta.5) a sprint's copy was always given blend 3, which goes 7.2 m/s, and anything over 4.8 m/s is a
//   sprint: a player running at 5.0 had a copy that wanted to go 7.2 and was moved back about 16 times a second. The
//   game loses the frame after each of those moves, so one frame in three stood still: "like 5 fps" (2026-12-20).
#pragma once
#include <cmath>
#include <cstdint>

namespace gait {

constexpr uint8_t STILL = 0, WALK = 1, RUN = 2, SPRINT = 3;
constexpr float kSprintMps = 4.8f;      // faster than this on foot is a sprint, whatever the game says
constexpr float kSprintHeldMps = 3.0f;  // with the sprint button held, faster than this is a sprint
constexpr float kRunMps = 2.4f;         // the game said walk but it goes faster than this: a run
// Seconds of its speed. An order renewed on the way is now and then (3 of about 130, 2026-12-21) not taken until the one
// before ends: at 3 s that end was 1.7 s off, and the copy braked there, stood and was placed 6 m. At 8 s the next
// renewals come (every 3 s) well before the end.
constexpr float kHorizonS = 8.0f;
constexpr float kMinHorizonM = 8.0f;
constexpr float kRenewPart = 0.4f;

// The gait to send: what the game said (0-3), raised by the speed and the sprint button (input_gait). Never lowered.
inline uint8_t fromInput(uint8_t said, float speedMps, bool sprintHeld, bool inputGait) {
    if (!inputGait || speedMps < 0.5f) return said;
    uint8_t g = said;
    if (speedMps > kSprintMps || (sprintHeld && speedMps > kSprintHeldMps)) g = SPRINT;
    else if (speedMps > kRunMps && g < RUN) g = RUN;
    return g > said ? g : said;
}

// run_horizon: how far ahead a go-straight order looks at this speed, and how much of it may be left before a new one.
inline float horizon(float speedMps, bool runHorizon) {
    return runHorizon ? std::fmax(kMinHorizonM, kHorizonS * speedMps) : std::fmax(kMinHorizonM, 2.0f * speedMps);
}
inline float renewWhenLeft(float horizonM, bool runHorizon) { return runHorizon ? kRenewPart * horizonM : 4.0f; }

// The move blend ratio that makes a copy go at a speed (m/s), as measured on 1.0.2.1 with the default model: a copy
// under a go-straight order held at each ratio for 6 s on a flat runway (2026-12-20). It is steep between 1.7 and 2 and
// nearly flat above. The move rate override (0.8 to 1.15) did not change the speed at 2 or 3.
inline float blendFor(float speedMps) {
    constexpr float kMps[] = {1.9f, 2.1f, 2.3f, 2.7f, 3.4f, 4.4f, 4.75f, 5.05f, 5.4f, 5.7f, 6.1f, 6.45f, 6.9f, 7.2f};
    constexpr float kBlend[] = {1.0f, 1.2f, 1.4f, 1.55f, 1.7f, 1.8f, 1.85f, 1.9f, 1.95f, 2.0f, 2.25f, 2.5f, 2.75f, 3.0f};
    constexpr int n = sizeof kMps / sizeof kMps[0];
    if (!(speedMps > 0.05f)) return 0.0f;
    if (speedMps <= kMps[0]) return std::fmax(0.3f, speedMps / kMps[0]);
    for (int i = 1; i < n; ++i)
        if (speedMps <= kMps[i])
            return kBlend[i - 1] + (kBlend[i] - kBlend[i - 1]) * (speedMps - kMps[i - 1]) / (kMps[i] - kMps[i - 1]);
    return 3.0f;
}

// A copy setting off into a run gets one order, at the top pace: its player's newest pose says it is a run from the first
// one (the gait is the stick's), while the speed takes a second to grow. Orders went out at the speed of the first poses
// (a go-to at a walk, a go-straight at a walk 0.2 s later, one at a run 0.2 s after that), and the copy often walked a
// second before it ran and fell 6-7 m behind.
constexpr float kStartShare = 0.6f;     // of its player's speed: slower than this, the copy is setting off
constexpr float kStartRunMps = 1.9f;    // a pose over this is no walk, whatever its gait says
inline bool startsRunning(float ownMps, float drawnMps, float newestMps, uint8_t newestGait) {
    return ownMps < kStartShare * std::fmax(drawnMps, 0.5f) && (newestGait >= RUN || newestMps > kStartRunMps);
}
// A walk sets off at a walk's pace at least: ordered at its player's first poses (0.4 m/s, blend 0.35) the copy stood for
// up to 2 s and was 4 m behind a walk that catches up 0.3 m a second.
constexpr float kWalkStart = 0.9f;
inline float walkStart(float blend, float ownMps, float drawnMps) {
    return drawnMps > 0.3f && ownMps < kStartShare * drawnMps ? std::fmax(blend, kWalkStart) : blend;
}
// A running copy well behind its player goes no faster than the game's own 7.2 m/s, so behind a sprint it took 5 s to
// catch up 3 m. From kPushFromM behind until kPushToM it is given a speed (not a place: a move costs the frame after it),
// a little over its player's: how fast it is to go, 0 for as its stride goes. Never before it runs: it would slide.
constexpr float kPushFromM = 0.8f, kPushToM = 0.3f, kPushShare = 0.35f, kPushMostMps = 2.5f;
inline float pushSpeed(float behindM, float ownMps, float playerMps, bool& pushing) {
    pushing = playerMps > 2.4f && ownMps > kPushShare * playerMps && behindM > (pushing ? kPushToM : kPushFromM);
    return pushing ? playerMps + std::fmin(kPushMostMps, 1.2f * behindM) : 0.0f;
}
// A copy that stands takes 0.5-1 s to get going, longer when it has to turn round first, and a new order starts that
// again: asked every 0.6 s (a run) or every 0.2 s (a go-to its spot) some never left. How long an order that has not
// moved the copy yet is left alone.
constexpr uint64_t kSetOffMs = 1300, kDeadOrderMs = 600;
inline bool orderDead(float ownMps, uint64_t sinceMs, bool starting) { return ownMps < 0.3f && sinceMs > (starting ? kSetOffMs : kDeadOrderMs); }
inline bool goToRepeats(uint64_t sinceMs, float movedGoalM) { return sinceMs < kSetOffMs && movedGoalM < 0.3f; }
// The pace written in a go-straight order; the one held every frame (blendFor) sets the speed. Once a copy goes, a
// running order says the pace it needs: one renewed at 3 made the copy surge to 7 m/s.
constexpr float kRunOrder = 1.55f;      // an order from here up is a run's: more pace is held, not ordered again
inline float orderPace(float blend, uint8_t gait, bool starting) {
    return starting ? 3.0f : gait >= RUN ? std::fmax(kRunOrder, blend) : blend;
}
inline bool orderTooSlow(float ordered, float wanted) { return ordered >= 0.0f && ordered < kRunOrder && wanted - ordered > 0.5f; }
inline float orderSpeed(float speed, uint8_t gait) {
    return gait == RUN ? std::fmax(speed, 4.0f) : gait == SPRINT ? std::fmax(speed, 6.5f) : speed;
}

// A player lets go of the stick about 1 s and 2.3 m before standing still, and its poses say so: the gait falls to STILL
// while it still goes 3.5-4 m/s. Its copy is to brake then, with the game's own brake, over the same way.
inline bool lettingGo(uint8_t newestGait, float newestMps, float brakeMps2) {
    return newestMps < 0.3f || newestGait == STILL || brakeMps2 > 3.0f;
}
inline float brakePath(float mps) { return 0.08f * mps * mps; }  // measured on a player: 1.9 m from 4.8 m/s, 0.8 from 2.9
// wayM: from the copy to where its player will stand (its newest pose and brakePath from there).
inline bool brakeNow(float ownMps, float wayM) { return ownMps > 2.4f && wayM <= brakePath(ownMps) + 0.1f * ownMps; }
// Its player goes on after all: over the slowest it went since. (Any single pose that slows less is not that.)
inline bool goesOn(float newestMps, float slowestMps) { return newestMps > slowestMps + 0.8f; }

// Close a standing jump's height error over about 100 ms. Limit the correction
// after missed poses and don't keep injecting upward speed at the apex.
inline float standingJumpVz(float heightError, float senderVz) {
    if (!std::isfinite(heightError) || !std::isfinite(senderVz)) return 0;
    const float correction = std::fmax(-3.5f, std::fmin(3.5f, heightError * 10.0f));
    return std::fmax(-8.0f, std::fmin(5.0f, senderVz + correction));
}

inline float standingJumpGain(float distance) {
    return distance > 0.15f ? 1.5f / distance : 10.0f;
}

}  // namespace gait
