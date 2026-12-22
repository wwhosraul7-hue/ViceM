// Where a remote is drawn between two of its poses (always, since the interp=linear choice went): a cubic Hermite curve through
// both positions with the sender's own velocities as its tangents, timed by the sender's clock (the shared-clock
// time each pose was taken at, as poseAt already uses). A walk or a drive that turns between two poses follows the
// turn instead of cutting the corner on a straight line, and the speed changes smoothly at each pose instead of
// jumping. No game here: interp_test.exe checks it against a recorded walk.
//
// A velocity that does not fit the way the poses went (a sender's spike, a pose from before a teleport) would bend
// the curve away from both poses, so each tangent is checked against the straight way between them first and the
// straight way is used where it is off (`tangent`); a span too long to trust (lost poses, a pause) or a jump too far
// (a teleport) is drawn straight (`hermiteOk`).
//
// No code taken from another project: the Hermite basis is the textbook one. (elaaabozak's VI-MP, plugin/vimp_sync.cpp,
// `Sample`, draws the same kind of buffer on a straight line, as VI:MP did before 0.2.7.)
#pragma once
#include <cmath>
#include <cstdint>

namespace interp {

// A span longer than this (s) is drawn straight: poses were lost or the sender paused, the velocities are stale.
constexpr float kMaxSpanS = 0.4f;
// A step farther than this (m) between two poses is a teleport: straight (and drive() places the ped anyway).
constexpr float kMaxStepM = 8.0f;
// A sent velocity farther off the straight way than this (m/s) plus the straight way's own speed is not trusted (a
// right-angle turn within one span still fits; a spike does not).
constexpr float kTangentSlackMs = 3.0f;

// The tangent to use at one end: the sender's velocity, or the straight way when that velocity does not fit.
inline void tangent(const float vel[3], const float secant[3], float out[3]) {
    float d2 = 0, s2 = 0;
    for (int k = 0; k < 3; ++k) {
        float d = vel[k] - secant[k];
        d2 += d * d;
        s2 += secant[k] * secant[k];
    }
    float slack = kTangentSlackMs + std::sqrt(s2);
    bool ok = std::isfinite(d2) && d2 <= slack * slack;
    for (int k = 0; k < 3; ++k) out[k] = ok ? vel[k] : secant[k];
}

// Whether a span from p0 to p1 lasting `spanS` seconds may be drawn as a curve.
inline bool hermiteOk(const float p0[3], const float p1[3], float spanS) {
    if (!(spanS > 0.0f) || spanS > kMaxSpanS) return false;
    float d2 = 0;
    for (int k = 0; k < 3; ++k) d2 += (p1[k] - p0[k]) * (p1[k] - p0[k]);
    return d2 <= kMaxStepM * kMaxStepM;
}

// The point and velocity at fraction f (0..1) of a span of `spanS` seconds from (p0, v0) to (p1, v1). false: the span
// is not drawn as a curve (hermiteOk), out untouched.
inline bool hermite(const float p0[3], const float v0[3], const float p1[3], const float v1[3], float spanS, float f,
                    float pos[3], float vel[3]) {
    if (!hermiteOk(p0, p1, spanS)) return false;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    float secant[3], m0[3], m1[3];
    for (int k = 0; k < 3; ++k) secant[k] = (p1[k] - p0[k]) / spanS;
    tangent(v0, secant, m0);
    tangent(v1, secant, m1);
    float f2 = f * f, f3 = f2 * f;
    float h00 = 2 * f3 - 3 * f2 + 1, h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
    // Their derivatives over f; over time they are divided by the span.
    float d00 = 6 * f2 - 6 * f, d10 = 3 * f2 - 4 * f + 1, d01 = -6 * f2 + 6 * f, d11 = 3 * f2 - 2 * f;
    for (int k = 0; k < 3; ++k) {
        pos[k] = h00 * p0[k] + h10 * spanS * m0[k] + h01 * p1[k] + h11 * spanS * m1[k];
        vel[k] = (d00 * p0[k] + d10 * spanS * m0[k] + d01 * p1[k] + d11 * spanS * m1[k]) / spanS;
    }
    return true;
}

// Keep the original run-on during the first half, then brake to zero by
// the existing horizon. Position integrates the same velocity used by the task
// controller, so a stale pose cannot keep asking a ped to run at a frozen point.
inline void pedCarry(const float from[3], const float v[3], float dt, float horizon, float pos[3], float vel[3]) {
    float d = 0, speed = 0;
    if (horizon > 0.0f && dt >= 0.0f) {
        const float half = horizon * 0.5f;
        const float ease = dt < half ? 0.0f : (dt >= horizon ? 1.0f : (dt - half) / half);
        d = (dt < half ? dt : half) + half * ease * (1.0f - 0.5f * ease);
        speed = 1.0f - ease;
    }
    for (int k = 0; k < 3; ++k) {
        const float axis = std::isfinite(v[k]) ? v[k] : 0.0f;
        pos[k] = from[k] + d * axis;
        vel[k] = speed * axis;
    }
}

// Wrap-safe: t is at or after b within the short pose history window.
inline uint8_t playerFlags(uint8_t a, uint8_t b, float fraction, uint32_t t, uint32_t bAt) {
    constexpr uint8_t gait = 3;
    const uint8_t discrete = (t - bAt < 0x80000000u) ? b : a;
    return static_cast<uint8_t>((discrete & ~gait) | ((fraction < 0.5f ? a : b) & gait));
}

// ---- angles (a vehicle's pitch, roll and heading, radians) with its spin (their rates, rad/s, Pose::spin) ----
// Between two poses an angle was drawn on a straight line: a car through a bend turned at a steady rate from one pose
// to the next and changed rate with a jerk at each, and past its newest pose (carryOn) it held its heading while
// its velocity carried it on: it slid out of the bend, then snapped round when the next pose came. With the sender's
// spin the angle follows the same Hermite curve as the position, and runs on at its rate past the newest pose.

constexpr float kTwoPi = 6.2831853f;
// A sent rate farther off the straight way's than this (rad/s) plus the straight way's own is not trusted.
constexpr float kSpinSlackRs = 1.5f;
// An angle that moved more than this (rad) between two poses was put there (a reset, a car flipped back): straight.
constexpr float kMaxAngleStep = 1.5f;

// The angle and its rate at fraction f (0..1) of a span of `spanS` seconds from (a0, r0) to (a1, r1), the short way
// round. A span hermiteOk would not draw as a curve, or a step over kMaxAngleStep: the straight way (as angleLerp).
inline float hermiteAngle(float a0, float r0, float a1, float r1, float spanS, float f, float* rate) {
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    float d = std::remainder(a1 - a0, kTwoPi);
    bool curve = spanS > 0.0f && spanS <= kMaxSpanS && std::fabs(d) <= kMaxAngleStep;
    float sec = spanS > 0.0f ? d / spanS : 0.0f;
    if (!curve) {
        if (rate) *rate = sec;
        return a0 + d * f;
    }
    auto fit = [&](float r) { return std::isfinite(r) && std::fabs(r - sec) <= kSpinSlackRs + std::fabs(sec) ? r : sec; };
    float m0 = fit(r0), m1 = fit(r1);
    float f2 = f * f, f3 = f2 * f;
    float h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
    float d10 = 3 * f2 - 4 * f + 1, d01 = -6 * f2 + 6 * f, d11 = 3 * f2 - 2 * f;
    // From a0 (h00 + h01 = 1, so a0 drops out of the rest): a0 + h01 * d + the tangents' parts.
    if (rate) *rate = (d01 * d + d10 * spanS * m0 + d11 * spanS * m1) / spanS;
    return a0 + h01 * d + h10 * spanS * m0 + h11 * spanS * m1;
}

// The heading `dtS` seconds past a pose that turns at `rate` (rad/s), within the short way round.
inline float runOn(float heading, float rate, float dtS) {
    if (!std::isfinite(rate) || !(dtS > 0.0f)) return heading;
    return heading + std::remainder(rate * dtS, kTwoPi);
}

// ---- a car past its newest pose (drawn in the present: vimp.cpp carTime) ----
// A remote car is drawn where its driver is now, not where it was: past its newest pose by up to car_predict_ms (the
// pose's age), carried on by its velocity. Carried straight, a car in a bend leaves it outward (at 30 m/s and 0.5 rad/s,
// 0.3 m in 200 ms, 1.1 m in 400): its velocity is turned at its heading rate as it goes (a steady turn, an arc). Past
// that horizon its driver has gone quiet (poses lost, a pause): it brakes to a stop in kCarBrakeS instead of running on
// at speed. No code taken from another project: the steady-turn arc is the textbook one.
constexpr float kMaxTurnRate = 3.0f;  // rad/s: a sent heading rate past this is not trusted (a spin-out, a reset)
constexpr float kMaxTurn = 1.5f;      // rad: the most a car is turned past its newest pose
constexpr float kCarBrakeS = 0.5f;    // s: past the horizon, from its speed to a stop

// The point and velocity `dtS` seconds on from (pos, vel), its velocity turning at `rate` rad/s about up
// (counter-clockwise, as heading). A rate that is not a number or past kMaxTurnRate: straight.
inline void turnOn(const float pos[3], const float vel[3], float rate, float dtS, float outPos[3], float outVel[3]) {
    float t = dtS > 0.0f ? dtS : 0.0f;
    if (!std::isfinite(rate) || std::fabs(rate) > kMaxTurnRate) rate = 0.0f;
    if (std::fabs(rate * t) > kMaxTurn) rate = (rate > 0.0f ? kMaxTurn : -kMaxTurn) / t;
    float a = rate * t;
    float s, c1;  // the integrals of cos and sin of the turn over t: sin(a)/rate and (1 - cos(a))/rate
    if (std::fabs(a) < 1e-4f) {
        s = t;
        c1 = 0.5f * rate * t * t;
    } else {
        s = std::sin(a) / rate;
        c1 = (1.0f - std::cos(a)) / rate;
    }
    float vx = vel[0], vy = vel[1];
    outPos[0] = pos[0] + vx * s - vy * c1;
    outPos[1] = pos[1] + vx * c1 + vy * s;
    outPos[2] = pos[2] + vel[2] * t;
    float ca = std::cos(a), sa = std::sin(a);
    outVel[0] = vx * ca - vy * sa;
    outVel[1] = vx * sa + vy * ca;
    outVel[2] = vel[2];
}

// A car `dtS` seconds past its newest pose: turning on (turnOn) up to `horizonS`, then braking to a stop in kCarBrakeS
// on the way it was going. Returns how far into its braking it is (0: not braking, 1: stopped).
inline float carryOn(const float pos[3], const float vel[3], float rate, float dtS, float horizonS, float outPos[3],
                     float outVel[3]) {
    float h = horizonS > 0.0f ? horizonS : 0.0f;
    float t = dtS > 0.0f ? dtS : 0.0f;
    turnOn(pos, vel, rate, t < h ? t : h, outPos, outVel);
    if (t <= h) return 0.0f;
    float b = t - h;
    if (b > kCarBrakeS) b = kCarBrakeS;
    float along = b - b * b / (2.0f * kCarBrakeS);  // the distance a steady stop covers in b, per m/s
    float k = 1.0f - b / kCarBrakeS;
    for (int i = 0; i < 3; ++i) {
        outPos[i] += outVel[i] * along;
        outVel[i] *= k;
    }
    return b / kCarBrakeS;
}

// The angular velocity (rad/s) to give a copy so it turns at pitch, roll and heading rates `rates`, plus `pull` times
// how far its own angles are off its pose's (`off`, radians: pose minus copy), each pull term within ±maxPull.
// world: pitch turns about the car's right, roll about its forward, heading about up, for a car of heading `heading`
// (radians, 0 north, counter-clockwise: right = (cos, sin, 0), forward = (-sin, cos, 0)); near enough for a car that is
// not far off level. local: the rates as they are (the car's own x, y, z), for a game that takes it in its own axes.
inline void angularVelocity(float heading, const float rates[3], const float off[3], float pull, float maxPull, bool world,
                            float out[3]) {
    float w[3];
    for (int k = 0; k < 3; ++k) {
        float o = std::isfinite(off[k]) ? off[k] * pull : 0.0f;
        o = o < -maxPull ? -maxPull : o > maxPull ? maxPull : o;
        w[k] = (std::isfinite(rates[k]) ? rates[k] : 0.0f) + o;
    }
    if (!world) {
        for (int k = 0; k < 3; ++k) out[k] = w[k];
        return;
    }
    float c = std::cos(heading), s = std::sin(heading);
    out[0] = w[0] * c - w[1] * s;
    out[1] = w[0] * s + w[1] * c;
    out[2] = w[2];
}

}  // namespace interp
