// How a remote ped follows its pose timeline: pure decisions, no game calls, so follow_test.exe
// can replay a recording through it with a simple ped model. vimp.cpp turns the decisions into
// natives. Two ways (vimp.ini move=):
//   task  : walk orders toward a point a little ahead (TASK_GO_TO_COORD_ANY_MEANS), placed only
//           when 8 m off. The animation is the game's, but the ped lags when running and turning.
//   blend : the same walk orders for the animation, and every frame the ped's velocity is set to
//           the sender's plus a correction toward where it should be; past 1.5 m it is also slid
//           part of the way. Stopping, it is nudged onto the spot.
//   set   : placed every frame (no walk animation).
//   lead  : walk orders only, never a velocity: the goal is put further ahead the more the ped is
//           behind, and the walk animation plays faster (SET_PED_MOVE_RATE_OVERRIDE, 0.8 to 1.4)
//           while it catches up. Placed part of the way only past 3 m. In the game the velocity of
//           blend broke the gait (12-24 % matched) and the ped still lagged 1.4 m.
#pragma once
#include <cmath>
#include <cstdint>

namespace follow {

enum Mode { TASK = 0, BLEND = 1, SET = 2, LEAD = 3 };

struct Params {
    float teleportM = 8.0f;   // further than this: placed
    uint32_t farPlaceEveryMs = 250;  // ...at most this often while it stays that far
    float slideFromM = 1.5f;  // blend: further than this, slid part of the way each frame
    float slidePart = 0.15f;  // blend: the part
    float gain = 2.5f;        // blend: correction m/s per m off
    float maxFix = 4.0f;      // blend: at most this much m/s of correction
    float aheadS = 0.6f;      // walk orders aim this far ahead of the pose
    float leadAheadS = 1.0f;  // lead: further, so the ped never slows down for its goal
    float maxRate = 1.4f;     // lead: the walk animation at most this fast while behind
    float minRate = 0.8f;     // lead: and at least this fast while ahead
    // lead: catching up without jumps (vimp.ini catchup_rate, 12-12 test): a copy further behind than catchupFromM
    // is slid this part of its gap a second (a few cm a frame, the walk animation goes on) until it is within
    // catchupToM; then it walks on its own again. In place of the half-way placing past 3 m, which a player saw as
    // the copy running in place and jumping 1.5 m (1.2-1.3 times a second running, 0.9-1.3 m off). 0: off (the
    // half-way placing, as in 0.2.7).
    float catchupRate = 0.0f;
    float catchupFromM = 1.0f;
    float catchupToM = 0.4f;
    // ...while its player moves (vimp.ini catchup_moving_from_m / _to_m): a frame the copy is slid it plays no walk
    // or run (12-12 test of 0.2.8-beta.1: with 1.0 / 0.4 m a walking copy, 0.5-1.2 m behind by nature, was slid on
    // 60-100 % of its frames and was seen gliding without legs). Only a copy well behind is slid, and only back to
    // its usual lag. 1.0 / 0.4: as in 0.2.8-beta.1.
    float catchupMovingFromM = 2.5f;
    float catchupMovingToM = 1.5f;
    // ...and further for a fast one (vimp.ini catchup_moving_s): its gap grows with its speed (the game takes ~0.3 s to
    // answer a walk order, and a running copy is 1-2 m behind by nature: 12-12 test of 0.2.8-beta.3, a running copy
    // slid on 20-34 of ~30 frames a second with the 2.5 / 1.5 m gaps). The gaps are at least speed x this (from) and
    // 0.6 x that (to). 0: the fixed gaps, as in 0.2.8-beta.2.
    float catchupMovingS = 0.0f;
    // ...and slid only one frame in this many while its player moves (vimp.ini catchup_moving_every; issue #25: a frame
    // placed plays no run, so the frames between keep the animation going), the part of the gap for the time since
    // the last slide. 1: every frame, as before.
    int catchupMovingEvery = 1;
    // lead: trim (vimp.ini trim_max_m, the server's vimp_trim_max_m; 0: off, as before). Every frame a moving copy
    // that animates (its own speed >= 0.25 m/s) and whose walk order is not new this frame is set this much at most
    // toward its pose (trimGain of the gap per 60 Hz frame, at most half of it), with SET_ENTITY_COORDS_NO_OFFSET:
    // a few cm keep the run animation (GotTwoApples docs/research/loco2, Cause 2: that call does not clear tasks),
    // where the catch-up's part-of-the-gap slides (10-25 cm a frame at 2 m) were seen gliding with no legs. Past
    // catchupMovingFromM the catch-up still takes over.
    float trimMaxM = 0.0f;
    float trimGain = 0.12f;
    uint32_t taskEveryMs = 200;
    // lead: a new walk order only when it changes something (each one restarts the ped's stride):
    // the gait changed, the way turned more than this, the ped is near the last goal, or this long passed. 0: always.
    float retaskTurnDeg = 0.0f;
    uint32_t retaskMaxMs = 1200;
    // ...but never while the copy goes slower than this share of its player's speed (vimp.ini retask_slow; 12-12
    // test of 0.2.8-beta.4: a sprinting copy whose order was held back stood still between orders, 1.4 m/s one
    // second and placed 3 m on the next, while a walking one was fine). 0: held back whatever its speed, as beta.4.
    float retaskSlowShare = 0.0f;
    // lead: the walk animation's rate is kept at or under this (vimp.ini rate_cap). The game drops a
    // SET_PED_MOVE_RATE_OVERRIDE above 1.15 altogether (0x4be35c0: `if (rate < 0 || rate > 1.15) return`), so a copy
    // behind, asked for up to 1.4, ran at 1.0 and was slid the rest (12-12 test of 0.2.8-beta.5: legs at 52-82 % of
    // its player, "no legs" seen). 0: not capped, as before.
    float rateCap = 0.0f;
    // lead: the walk order's goal at least this far from the copy while its player moves (vimp.ini lead_goal_min_m),
    // along the way to the goal it had. The game slows a ped down as it nears its goal, and lead's goal was 1-2 m
    // ahead: the 12-13 logs of 0.2.8-beta.8 (three players, ~4500 s) had copies at 48-74 % of their player's speed
    // walking, 60-69 % running, 1.4-1.9 m behind and slid in 60-75 % of the running seconds, the rate at its cap. A
    // far goal also lets retask_deg hold orders back (it holds none while the last goal is within 2 m), so the stride
    // restarts less. The stand order still comes the frame its player stops. 0: the goal as before.
    float leadGoalMinM = 0.0f;
    // lead: the copy's pace between walk, run and sprint, fitted to its player's speed (vimp.ini blend_gain). A copy's
    // walk and run are slower than a player's: in the 12-13 test of 0.2.9-beta.1 its own legs covered 56-73 % of its
    // player's way and slides the rest, so it never looked like walking or running. The move blend ratio (1 walk,
    // 2 run, 3 sprint, any value between) rises while the copy's own speed (its velocity, slides left out) is under its
    // player's, and falls when over; it is held every frame, so no new order and no restarted stride. This much
    // blend a second per share of speed missing. 0: the sender's gait only, as before.
    float blendGain = 0.0f;
    float blendMaxUp = 1.0f;    // at most this much over the sender's gait (walk 1 to 2: a fast walk to a jog)
    float blendMaxDown = 0.4f;  // and at most this much under
    // lead: no catch-up slides at all (vimp.ini catchup_mode=snap, server vimp_catchup_mode). A slid frame plays no
    // walk or run (issue #25, "gliding without legs"); the pace (blendGain) and the far goal keep the copy up instead,
    // and it is placed at its pose only when the gap lasts: more than snapBehindM off for snapBehindMs while its player
    // moves, or more than snapStandM off for snapStandMs once it stands (a copy stuck on something). teleportM still
    // places at once. As VI-MP (elaaabozak) does: 5 m for 1.5 s, 0.6 m for 3 s.
    bool snap = false;
    float snapBehindM = 5.0f;
    uint32_t snapBehindMs = 1500;
    float snapStandM = 0.6f;
    uint32_t snapStandMs = 3000;
    // ...and sooner behind a fast runner (13-12 Riviera logs of rp-sync-v2: a copy's sprint is slower than its
    // player's, 42-81 %, so it fell from 5 to 8 m in under 1.5 s and was placed 8 m at once). Its player faster than
    // snapFastSpeed: placed past snapFastM for snapFastMs, a 4 m jump instead of an 8 m one.
    float snapFastSpeed = 3.5f;
    float snapFastM = 4.0f;
    uint32_t snapFastMs = 750;
};

struct Target {
    float pos[3], vel[3], heading;
    int gait;  // 0 unknown, 1 walk, 2 run, 3 sprint
    // lead: where the timeline says it will be a little later (the path itself, corners included),
    // when the timeline has it. Better than pos + vel * t, which cuts no corner.
    bool haveAhead = false;
    float ahead[3] = {};
};

struct State {
    uint64_t lastStep = 0;
    uint64_t lastTask = 0;
    bool standing = false;
    uint64_t lastIssued = 0;
    float lastGoal[2] = {};
    float lastBlend = 0;
    int skipped = 0, issued = 0;  // lead: orders held back and given (for the log)
    bool catching = false;        // lead with catchupRate: sliding toward the pose now
    int catchFrames = 0;          // catchupMovingEvery: frames since the last slide
    float lastCur[2] = {};        // retaskSlowShare: where the copy was, to measure its own speed
    uint64_t lastCurAt = 0;
    float ownSpeed = 0;
    int slowRetasks = 0;          // orders given again because the copy went too slow (for the log)
    uint64_t lastSlide = 0;
    float blendAdj = 0;           // blendGain: over or under the sender's gait now
    uint64_t farSince = 0;        // snap: since when the moving copy is more than snapBehindM off (0: it is not)
    uint64_t offSince = 0;        // snap: since when the standing copy is more than snapStandM off
    int snaps = 0;                // snap: placings because a gap lasted (for the log)
    uint64_t lastFarPlace = 0;    // when it was last placed from further than teleportM
};

struct Step {
    bool place = false;    // SET_ENTITY_COORDS to placePos, heading
    bool caught = false;   // lead: this place is the catch-up (a few cm toward the pose), not a placing
    bool trim = false;     // lead: this catch-up is a trim (at most trimMaxM, the walk order goes on)
    float placePos[3] = {};
    bool setVel = false;   // SET_ENTITY_VELOCITY to vel
    float vel[3] = {};
    bool task = false;     // walk order to goal with blend (1 walk, 2 run, 3 sprint)
    float goal[3] = {};
    float blend = 1.0f;
    float arrive = 2.0f;   // the walk order's arrived radius (lead: 0.2, so it does not slow down early)
    bool stand = false;    // stop and stand, facing heading
    bool heading = false;  // set the heading
    float moveRate = 0;    // lead: SET_PED_MOVE_RATE_OVERRIDE (0: leave it)
    float moveBlend = 0;   // lead with blendGain: SET_PED_DESIRED_MOVE_BLEND_RATIO every frame (0: leave it)
    float behind = 0;      // how far behind the pose along its motion (+ behind)
    float err = 0;
};

inline Step step(Mode mode, const Params& k, State& s, const Target& t, const float cur[3], const float curVel[3],
                 uint64_t now) {
    Step o;
    float dx = t.pos[0] - cur[0], dy = t.pos[1] - cur[1], dz = t.pos[2] - cur[2];
    o.err = std::sqrt(dx * dx + dy * dy + dz * dz);
    float herr = std::sqrt(dx * dx + dy * dy);
    float speed = std::sqrt(t.vel[0] * t.vel[0] + t.vel[1] * t.vel[1]);
    if (s.lastCurAt && now > s.lastCurAt) {
        float sdt = static_cast<float>(now - s.lastCurAt) / 1000.0f;
        if (sdt >= 0.1f) {  // measured over a tenth of a second at least, smoothed
            float m = std::sqrt((cur[0] - s.lastCur[0]) * (cur[0] - s.lastCur[0]) + (cur[1] - s.lastCur[1]) * (cur[1] - s.lastCur[1])) / sdt;
            s.ownSpeed = s.ownSpeed * 0.5f + m * 0.5f;
            s.lastCur[0] = cur[0], s.lastCur[1] = cur[1];
            s.lastCurAt = now;
        }
    } else {
        s.lastCur[0] = cur[0], s.lastCur[1] = cur[1];
        s.lastCurAt = now;
    }
    auto place = [&](const float* at) {
        o.place = true;
        for (int i = 0; i < 3; ++i) o.placePos[i] = at[i];
        o.heading = true;
        s.lastTask = 0;
        s.standing = false;
    };
    if (mode == SET) {
        place(t.pos);
        return o;
    }
    if (o.err > k.teleportM) {
        // Placed at once, then at most every farPlaceEveryMs while it stays far (13-12: a copy placed by its player's
        // car, still going 13 m/s, was thrown 10 m off again each frame and placed 349 times in 20 s).
        if (!s.lastFarPlace || now - s.lastFarPlace >= k.farPlaceEveryMs) {
            s.lastFarPlace = now;
            place(t.pos);
        }
        return o;
    }
    if (speed > 0.5f) o.behind = (dx * t.vel[0] + dy * t.vel[1]) / speed;
    if (mode == LEAD && k.snap) {
        // snap: placed only when the gap lasts (see Params::snap); never slid.
        bool goes = speed > 0.5f;
        // (not `far`: a macro of windef.h)
        bool fast = speed > k.snapFastSpeed;
        float gapM = fast ? k.snapFastM : k.snapBehindM;
        uint32_t gapMs = fast ? k.snapFastMs : k.snapBehindMs;
        bool gapMoving = goes && herr > gapM, gapStanding = !goes && herr > k.snapStandM;
        s.farSince = gapMoving ? (s.farSince ? s.farSince : now) : 0;
        s.offSince = gapStanding ? (s.offSince ? s.offSince : now) : 0;
        if ((gapMoving && now - s.farSince >= gapMs) || (gapStanding && now - s.offSince >= k.snapStandMs)) {
            place(t.pos);
            s.farSince = s.offSince = 0;
            ++s.snaps;
        }
    } else if (mode == LEAD && k.catchupRate <= 0 && herr > 3.0f) {  // far: part of the way, once in a while
        if (now - s.lastTask >= k.taskEveryMs) {
            float at[3] = {cur[0] + dx * 0.5f, cur[1] + dy * 0.5f, t.pos[2]};
            place(at);
            o.heading = false;
        }
    }
    bool moving = speed > 0.3f || herr > (mode == BLEND || mode == LEAD ? 0.6f : 1.5f);
    if (moving) {
        if (now - s.lastTask >= k.taskEveryMs) {
            float ahead = mode == LEAD ? k.leadAheadS : k.aheadS;
            if (mode == LEAD && speed > 0.5f) ahead += std::fmin(std::fmax(o.behind / speed, 0.0f), 1.5f);
            for (int i = 0; i < 2; ++i) o.goal[i] = t.pos[i] + t.vel[i] * ahead;
            if (mode == LEAD && t.haveAhead) {
                // The path ahead, and a little more past it while behind.
                float extra = std::fmin(std::fmax(o.behind / std::fmax(speed, 0.5f), 0.0f), 1.0f);
                for (int i = 0; i < 2; ++i) o.goal[i] = t.ahead[i] + t.vel[i] * extra;
            }
            if (mode == LEAD && k.leadGoalMinM > 0 && speed > 0.5f) {
                // Far enough that the copy never starts to slow down for it (see leadGoalMinM).
                float gx = o.goal[0] - cur[0], gy = o.goal[1] - cur[1], gl = std::sqrt(gx * gx + gy * gy);
                if (gl < k.leadGoalMinM) {
                    float ux = gl > 0.05f ? gx / gl : t.vel[0] / speed, uy = gl > 0.05f ? gy / gl : t.vel[1] / speed;
                    o.goal[0] = cur[0] + ux * k.leadGoalMinM;
                    o.goal[1] = cur[1] + uy * k.leadGoalMinM;
                }
            }
            o.goal[2] = t.pos[2];
            o.blend = t.gait ? static_cast<float>(t.gait) : (speed < 2.2f ? 1.0f : (speed < 4.5f ? 2.0f : 3.0f));
            o.task = true;
            if (mode == LEAD && k.retaskTurnDeg > 0 && s.lastIssued && s.lastBlend == o.blend && now - s.lastIssued < k.retaskMaxMs) {
                float ox = s.lastGoal[0] - cur[0], oy = s.lastGoal[1] - cur[1], nx = o.goal[0] - cur[0], ny = o.goal[1] - cur[1];
                float ol = std::sqrt(ox * ox + oy * oy), nl = std::sqrt(nx * nx + ny * ny);
                float cosA = (ol > 0.01f && nl > 0.01f) ? (ox * nx + oy * ny) / (ol * nl) : -1.0f;
                bool slow = k.retaskSlowShare > 0 && speed > 0.5f && s.ownSpeed < speed * k.retaskSlowShare;
                if (slow && ol > 2.0f) ++s.slowRetasks;
                if (!slow && ol > 2.0f && cosA > std::cos(k.retaskTurnDeg * 0.01745329252f)) {
                    o.task = false;  // same way, same gait, still far from the last goal: let the stride run on
                    ++s.skipped;
                }
            }
            if (o.task) {
                s.lastGoal[0] = o.goal[0];
                s.lastGoal[1] = o.goal[1];
                s.lastBlend = o.blend;
                s.lastIssued = now;
                ++s.issued;
            }
            if (mode == LEAD) {
                o.arrive = 0.2f;
                // Tried in game: a gait above the sender's while behind (walk to 1.6, run to 2.6) did not
                // close the gap (-1.7 m) and broke the gait match (7-39 %). Not used.
            }
            s.lastTask = now;
            s.standing = false;
        }
    } else if (!s.standing) {
        o.stand = true;
        o.heading = true;
        s.standing = true;
    }
    // No "nudge" (a few cm placed toward the pose every frame, 0.2.7-beta.5 to beta.9): in the game a ped placed every
    // frame does not walk, its walk animation played in place and the copy slid along (12-12).
    // The catch-up slides only a copy that is well behind (catchupFromM), and only until it is near (catchupToM): near
    // its pose it walks on its own, and a copy that fell behind slides back instead of jumping half the way.
    bool trimmed = false;
    if (mode == LEAD && k.trimMaxM > 0 && moving && !o.task && !o.place && s.lastIssued && herr > 0.05f &&
        herr <= k.catchupMovingFromM && s.lastStep && now > s.lastStep) {
        float cs = std::sqrt(curVel[0] * curVel[0] + curVel[1] * curVel[1]);
        if (cs >= 0.25f) {
            float dt = std::fmin(static_cast<float>(now - s.lastStep) / 1000.0f, 0.1f);
            float scale = std::fmin(std::fmax(dt * 60.0f, 0.25f), 2.0f);
            float st = std::fmin(std::fmin(herr * k.trimGain * scale, k.trimMaxM), herr * 0.5f);
            float f = st / herr;
            o.place = true;
            o.caught = true;
            o.trim = true;
            o.placePos[0] = cur[0] + dx * f;
            o.placePos[1] = cur[1] + dy * f;
            o.placePos[2] = cur[2] + (std::fabs(dz) >= 0.25f ? dz * f : 0.0f);  // small height errors: the game's
            s.catching = false;
            trimmed = true;
        }
    }
    if (mode == LEAD && k.catchupRate > 0 && !trimmed && !k.snap) {
        bool goes = speed > 0.5f;
        float from = goes ? k.catchupMovingFromM : k.catchupFromM, to = goes ? k.catchupMovingToM : k.catchupToM;
        if (goes && k.catchupMovingS > 0) {
            from = std::fmax(from, speed * k.catchupMovingS);
            to = std::fmax(to, speed * k.catchupMovingS * 0.6f);
        }
        s.catching = s.catching ? herr > to : herr > from;
        bool skip = false;
        uint64_t since = s.lastStep;
        if (s.catching && goes && k.catchupMovingEvery > 1) {
            skip = ++s.catchFrames < k.catchupMovingEvery;
            if (!skip) {
                s.catchFrames = 0;
                if (s.lastSlide && since - s.lastSlide < 1000) since = s.lastSlide;
            }
        }
        if (!s.catching) s.catchFrames = 0;
        if (s.catching && !skip && !o.place && s.lastStep && now > since) {
            float dt = std::fmin(static_cast<float>(now - since) / 1000.0f, 0.1f * static_cast<float>(k.catchupMovingEvery > 1 ? k.catchupMovingEvery : 1));
            s.lastSlide = now;
            float part = 1.0f - std::exp(-k.catchupRate * dt);
            // One slide every few frames: at most 0.3 m, or a copy far behind would hop.
            if (goes && k.catchupMovingEvery > 1 && herr * part > 0.3f) part = 0.3f / herr;
            o.place = true;
            o.caught = true;
            o.placePos[0] = cur[0] + dx * part;
            o.placePos[1] = cur[1] + dy * part;
            o.placePos[2] = cur[2];
        }
    }
    uint64_t prevStep = s.lastStep;
    s.lastStep = now;
    if (mode == LEAD && k.blendGain > 0) {
        if (moving && speed > 0.5f) {
            float dt = prevStep && now > prevStep ? std::fmin(static_cast<float>(now - prevStep) / 1000.0f, 0.1f) : 0.0f;
            float own = std::sqrt(curVel[0] * curVel[0] + curVel[1] * curVel[1]);
            // Its own speed against its player's, and a little more while it is behind.
            float miss = (speed - own) / speed + 0.25f * o.behind / std::fmax(speed, 1.0f);
            s.blendAdj += k.blendGain * miss * dt;
            if (s.blendAdj > k.blendMaxUp) s.blendAdj = k.blendMaxUp;
            if (s.blendAdj < -k.blendMaxDown) s.blendAdj = -k.blendMaxDown;
            float g = t.gait ? static_cast<float>(t.gait) : (speed < 2.2f ? 1.0f : (speed < 4.5f ? 2.0f : 3.0f));
            float b = g + s.blendAdj;
            o.moveBlend = b < 1.0f ? 1.0f : (b > 3.0f ? 3.0f : b);
            if (o.task) o.blend = o.moveBlend;  // the order itself at that pace too
        } else {
            s.blendAdj *= 0.5f;  // stopping: back toward the gait it will start with
        }
    }
    if (mode == LEAD) {
        o.moveRate = moving && speed > 0.5f ? std::fmin(std::fmax(1.0f + 0.3f * o.behind, k.minRate), k.maxRate) : 1.0f;
        if (k.rateCap > 0 && o.moveRate > k.rateCap) o.moveRate = k.rateCap;
        return o;
    }
    if (mode != BLEND) return o;
    if (herr > k.slideFromM) {
        float at[3] = {cur[0] + dx * k.slidePart, cur[1] + dy * k.slidePart, t.pos[2]};
        o.place = true;
        for (int i = 0; i < 3; ++i) o.placePos[i] = at[i];
    }
    if (moving || herr > 0.25f) {
        float fx = dx * k.gain, fy = dy * k.gain;
        float f = std::sqrt(fx * fx + fy * fy);
        if (f > k.maxFix) {
            fx *= k.maxFix / f;
            fy *= k.maxFix / f;
        }
        o.setVel = true;
        o.vel[0] = (moving ? t.vel[0] : 0.f) + fx;
        o.vel[1] = (moving ? t.vel[1] : 0.f) + fy;
        o.vel[2] = curVel[2];  // gravity and slopes stay the game's
    }
    return o;
}

// A copy left with no stand-still task drifts a little (its go-straight order ends within ~0.5 m of
// the spot). While it stands (no animation to break) it is moved a fraction of the way to its player's pose each
// frame, slowly (sixm's soft_converge, mods/sixm/src/walk.rs, GPL-3.0-or-later): nothing inside `deadM`, at most
// `maxMps` and never more than half the gap, so it never visibly slides. false: leave it where it is.
inline bool standConverge(const float cur[3], const float pose[3], float dtS, float out[3], float deadM = 0.12f, float gain = 4.0f,
                          float maxMps = 0.5f) {
    float dx = pose[0] - cur[0], dy = pose[1] - cur[1];
    float err = std::sqrt(dx * dx + dy * dy);
    if (!std::isfinite(err) || err <= deadM || !(dtS > 0.0f)) return false;
    if (dtS > 0.1f) dtS = 0.1f;
    float step = std::fmin(std::fmin(err * gain * dtS, maxMps * dtS), err * 0.5f);
    if (step <= 1e-4f) return false;
    float f = step / err;
    out[0] = cur[0] + dx * f;
    out[1] = cur[1] + dy * f;
    out[2] = cur[2];  // the height stays the game's (ground, slopes)
    return true;
}

// stand_heading_deg: a standing copy's heading is touched only when it is more than `minDeg` off its target, and then
// until it is within 1 degree (a heading set every frame for any tiny difference also kept TASK_JUMP from taking, jump
// way 23). `turning` is the copy's state. minDeg <= 0: always (as before). `diffRad` is target minus heading.
inline bool headingGate(float diffRad, float minDeg, bool& turning) {
    if (!(minDeg > 0.0f)) return true;
    float d = std::fabs(std::remainder(diffRad, 6.2831853f)) * 57.29578f;
    if (!std::isfinite(d)) return false;
    if (d > minDeg) turning = true;
    else if (d < 1.0f) turning = false;
    return turning;
}

// order_budget: at most this many walk/stand orders a frame across all copies; the rest wait for the next frame (sixm,
// mods/sixm/src/walk.rs, "orders per frame", GPL-3.0-or-later: 16). cap <= 0: no limit.
struct OrderBudget {
    int left = 0;
    bool unlimited = true;
    uint32_t deferred = 0;  // orders put off, for the log
    void reset(int cap) {
        unlimited = cap <= 0;
        left = cap;
    }
    bool take() {
        if (unlimited) return true;
        if (left <= 0) {
            ++deferred;
            return false;
        }
        --left;
        return true;
    }
};

inline const char* name(Mode m) { return m == TASK ? "task" : (m == BLEND ? "blend" : (m == LEAD ? "lead" : "set")); }

}  // namespace follow
