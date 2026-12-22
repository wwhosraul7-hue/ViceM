// follow_test: replays a recording (testdata/rec-larp1.csv: our own walk, run, jump in Larp 1) through
// follow.h with a simple ped: a walk order makes it head for the goal at its gait's speed, reached
// with a limited acceleration (the game's animation); a set velocity holds for that frame only and
// the animation pulls back from it. Reports how far the ped stays from the pose, task vs blend.
#include "follow.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

struct Row {
    double t;
    float pos[3], heading, vel[3];
    int flags;
};

static std::vector<Row> load(const char* path) {
    std::vector<Row> rows;
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    while (std::getline(f, line)) {
        Row r{};
        std::stringstream ss(line);
        std::string c[10];
        for (auto& x : c) std::getline(ss, x, ',');
        r.t = std::atof(c[0].c_str());
        for (int i = 0; i < 3; ++i) r.pos[i] = static_cast<float>(std::atof(c[1 + i].c_str()));
        r.heading = static_cast<float>(std::atof(c[4].c_str()));
        for (int i = 0; i < 3; ++i) r.vel[i] = static_cast<float>(std::atof(c[5 + i].c_str()));
        r.flags = std::atoi(c[8].c_str());
        rows.push_back(r);
    }
    return rows;
}

static Row at(const std::vector<Row>& rows, double t) {
    size_t i = 1;
    while (i < rows.size() && rows[i].t < t) ++i;
    if (i >= rows.size()) return rows.back();
    const Row &a = rows[i - 1], &b = rows[i];
    double u = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0;
    Row r = a;
    for (int k = 0; k < 3; ++k) {
        r.pos[k] = static_cast<float>(a.pos[k] + (b.pos[k] - a.pos[k]) * u);
        r.vel[k] = static_cast<float>(a.vel[k] + (b.vel[k] - a.vel[k]) * u);
    }
    return r;
}

struct Result {
    double avg = 0, max = 0, avgRun = 0;
    int n = 0, nRun = 0, placed = 0;
    int nMoving = 0, slidMoving = 0;  // frames its player moved, and of them the ones the catch-up slid
    int skipped = 0, issued = 0, kills = 0, slowRetasks = 0;
    double legRun = 0, wantRun = 0;  // running: metres its legs ran (frames not placed) and its player's in the same frames
    int jumps = 0;  // placings under teleportM that moved the ped over 0.5 m at once (seen as a jump)
    int snaps = 0;  // snap: placings because a gap lasted
};

// snap (catchup_mode=snap): the rules alone, on a pose that stands or moves at 4 m/s along x, the copy held where the
// test puts it. Placed only when the gap lasts; never slid.
static bool snapRules() {
    follow::Params k;
    k.snap = true;
    k.catchupRate = 3.0f;  // the server's: must not slide in snap mode
    k.leadGoalMinM = 5.0f;
    bool ok = true;
    auto stepAt = [&](follow::State& s, float behind, float speed, uint64_t t) {
        follow::Target tg{};
        tg.pos[0] = 100.0f, tg.vel[0] = speed, tg.gait = speed > 0.5f ? 2 : 0;
        float cur[3] = {100.0f - behind, 0, 0}, v[3] = {0, 0, 0};
        return follow::step(follow::LEAD, k, s, tg, cur, v, t);
    };
    auto expect = [&](bool c, const char* what) {
        if (!c) std::printf("  FAILED: snap: %s\n", what);
        ok = ok && c;
    };
    {  // moving, 6 m behind: not before 1.5 s, at the pose once it lasted
        follow::State s;
        bool early = false, slid = false;
        for (uint64_t t = 1000; t < 2400; t += 33) {
            follow::Step o = stepAt(s, 6.0f, 3.0f, t);
            early = early || o.place;
            slid = slid || o.caught;
        }
        follow::Step o = stepAt(s, 6.0f, 3.0f, 2520);
        expect(!early && !slid, "a moving copy 6 m behind was placed or slid before 1.5 s");
        expect(o.place && !o.caught && std::fabs(o.placePos[0] - 100.0f) < 0.01f && s.snaps == 1, "not placed at its pose after 1.5 s");
    }
    {  // a short gap does not count: 6 m for 1 s, back to 2 m, 6 m again for 1 s
        follow::State s;
        bool placed = false;
        for (uint64_t t = 1000; t < 2000; t += 33) placed = stepAt(s, 6.0f, 3.0f, t).place || placed;
        for (uint64_t t = 2000; t < 2300; t += 33) placed = stepAt(s, 2.0f, 3.0f, t).place || placed;
        for (uint64_t t = 2300; t < 3300; t += 33) placed = stepAt(s, 6.0f, 3.0f, t).place || placed;
        expect(!placed, "two short gaps of 1 s added up to a placing");
    }
    {  // moving 3 m behind (under 5 m) for 5 s: never placed, never slid
        follow::State s;
        bool any = false;
        for (uint64_t t = 1000; t < 6000; t += 33) {
            follow::Step o = stepAt(s, 3.0f, 3.0f, t);
            any = any || o.place;
        }
        expect(!any, "a copy 3 m behind its moving player was placed or slid");
    }
    {  // standing 1 m off its spot: placed after 3 s; 0.5 m off: never
        follow::State s, s2;
        bool early = false, near = false;
        for (uint64_t t = 1000; t < 3950; t += 33) {
            early = stepAt(s, 1.0f, 0.0f, t).place || early;
            near = stepAt(s2, 0.5f, 0.0f, t).place || near;
        }
        bool late = stepAt(s, 1.0f, 0.0f, 4050).place;
        for (uint64_t t = 3950; t < 9000; t += 33) near = stepAt(s2, 0.5f, 0.0f, t).place || near;
        expect(!early && late, "a standing copy 1 m off was not placed at 3 s (or placed before)");
        expect(!near, "a standing copy 0.5 m off was placed");
    }
    {  // running fast (6 m/s), 4.5 m behind: a copy that cannot keep up is placed after 0.75 s, before it reaches 8 m
        follow::State s;
        bool early = false;
        for (uint64_t t = 1000; t < 1700; t += 33) early = stepAt(s, 4.5f, 6.0f, t).place || early;
        follow::Step o = stepAt(s, 4.5f, 6.0f, 1790);
        expect(!early && o.place && !o.caught, "a copy 4.5 m behind a runner at 6 m/s was not placed at 0.75 s (or before)");
    }
    {  // walking (2 m/s), 4.5 m behind: under the moving gap, never placed
        follow::State s;
        bool any = false;
        for (uint64_t t = 1000; t < 6000; t += 33) any = stepAt(s, 4.5f, 2.0f, t).place || any;
        expect(!any, "a copy 4.5 m behind a walker was placed");
    }
    {  // 13-12, a player jumped out of a car at 13 m/s: his copy, placed at its pose by his car, was thrown 10 m away
       // again each frame and placed 349 times in 20 s. Far off for 1 s: placed at once, then at most every 250 ms.
        follow::Params k2 = k;
        k2.snap = false;
        follow::State s;
        int placed = 0;
        bool first = false;
        for (uint64_t t = 1000; t < 2000; t += 33) {
            follow::Target tg{};
            tg.pos[0] = 100.0f;
            float cur[3] = {90.0f, 0, 0}, v[3] = {0, 0, 0};
            follow::Step o = follow::step(follow::LEAD, k2, s, tg, cur, v, t);
            if (o.place) ++placed;
            if (t == 1000) first = o.place;
        }
        expect(first && placed >= 3 && placed <= 5, "a copy 10 m off for 1 s was not placed at once and then every 250 ms");
    }
    {  // teleport_m still places at once
        follow::State s;
        expect(stepAt(s, 9.0f, 4.0f, 1000).place, "9 m off was not placed at once");
    }
    std::printf("  snap rules: %s\n", ok ? "ok" : "FAILED");
    return ok;
}

// The point ahead the ped is sent to: `aheadMs` later on the path; with `adapt`, nearer where the path turns
// between now and there (as vimp.cpp's ahead_adapt).
static Row aheadOf(const std::vector<Row>& rows, const Row& r, double t, double aheadMs, bool adapt) {
    if (adapt) {
        Row f = at(rows, t + aheadMs);
        float v0 = std::hypot(r.vel[0], r.vel[1]), v1 = std::hypot(f.vel[0], f.vel[1]), turn = 0;
        if (v0 > 0.5f && v1 > 0.5f) {
            float c = (r.vel[0] * f.vel[0] + r.vel[1] * f.vel[1]) / (v0 * v1);
            turn = std::acos(c < -1 ? -1.f : (c > 1 ? 1.f : c));
        } else if (v1 <= 0.5f) {
            turn = 3.1416f;
        }
        float k = 1.0f - turn / 1.5708f;
        if (k < 0.2f) k = 0.2f;
        if (v0 < 2.0f && k > 0.6f) k = 0.6f;
        aheadMs *= k;
    }
    return at(rows, t + aheadMs);
}

static double g_aheadMs = 700;
static bool g_placeKills = false;   // a placed frame ends the walk order (the ped stands until the next one)
static float g_retaskSlow = 0.0f;   // follow::Params::retaskSlowShare
static float g_rateCap = 0.0f;      // follow::Params::rateCap
static bool g_gameRate = false;
static float g_blendGain = 0.0f;    // follow::Params::blendGain
// The ped's speed for a move blend ratio: walk 1.6, run 4.6, sprint 7.2 m/s, in between for a blend in between.
static float blendSpeed(float b) {
    if (b <= 1.f) return 1.6f;
    if (b <= 2.f) return 1.6f + (b - 1.f) * 3.0f;
    if (b <= 3.f) return 4.6f + (b - 2.f) * 2.6f;
    return 7.2f;
}     // a move rate above 1.15 is dropped, as the game does (0x4be35c0)
static bool g_adapt = false;
static float g_arriveSlowM = 0.0f;  // the ped slows down within this of its goal, as the game's do (0: never)
static float g_restart = 1.0f;      // a new walk order while walking keeps this share of its speed (the stride restarts)
static float g_goalMinM = 0.0f;     // follow::Params::leadGoalMinM
static bool g_snap = false;         // follow::Params::snap

// rateWorks=false: SET_PED_MOVE_RATE_OVERRIDE plays the animation faster but the ped covers no more ground (what the
// game showed: a copy 1.3 m behind at its sender's 1.9 m/s with the rate at 1.4). The game also takes its time to
// start a walk order (reactMs).
// catchupRate: lead's catch-up (follow.h). placeEatsStep: as in the game, a frame the ped is placed it does not walk
// (SET_ENTITY_COORDS drops that frame's root motion).
static Result run(const std::vector<Row>& rows, follow::Mode mode, bool rateWorks = true, double reactMs = 0,
                  float catchupRate = 0, bool placeEatsStep = false, float gaitFactor = 1.0f, float movingFromM = -1,
                  float movingToM = -1, float movingS = 0, int movingEvery = 1) {
    follow::Params k;
    k.catchupMovingS = movingS;
    k.catchupMovingEvery = movingEvery;
    k.retaskSlowShare = g_retaskSlow;
    k.rateCap = g_rateCap;
    k.blendGain = g_blendGain;
    k.leadGoalMinM = g_goalMinM;
    k.retaskTurnDeg = 12.0f;
    k.catchupRate = catchupRate;
    k.snap = g_snap;
    if (movingFromM >= 0) k.catchupMovingFromM = movingFromM;
    if (movingToM >= 0) k.catchupMovingToM = movingToM;
    double startAt = -1;
    follow::State s;
    const double dt = 1.0 / 30.0;  // larp's frame rate in these tests
    float pos[3], vel[3] = {0, 0, 0}, goal[3];
    float gaitSpeed = 0, baseSpeed = 0;
    bool walking = false;
    Row r0 = rows.front();
    for (int i = 0; i < 3; ++i) pos[i] = goal[i] = r0.pos[i];
    Result res;
    for (double t = rows.front().t; t < rows.back().t; t += dt * 1000) {
        Row r = at(rows, t);
        if (r.flags & 32) {  // in a car: another story
            for (int i = 0; i < 3; ++i) pos[i] = r.pos[i];
            continue;
        }
        follow::Target tg{};
        for (int i = 0; i < 3; ++i) {
            tg.pos[i] = r.pos[i];
            tg.vel[i] = r.vel[i];
        }
        tg.gait = r.flags & 3;
        Row ra = aheadOf(rows, r, t, g_aheadMs, g_adapt);
        tg.haveAhead = true;
        for (int i = 0; i < 3; ++i) tg.ahead[i] = ra.pos[i];
        follow::Step o = follow::step(mode, k, s, tg, pos, vel, static_cast<uint64_t>(t));
        bool placedNow = o.place;
        if (std::hypot(r.vel[0], r.vel[1]) > 0.5f && !(r.flags & 32)) {
            ++res.nMoving;
            if (o.place && o.caught) ++res.slidMoving;  // a frame with no walk or run shown
        }
        if (o.place) {
            float jx = o.placePos[0] - pos[0], jy = o.placePos[1] - pos[1];
            if (o.err <= k.teleportM && std::sqrt(jx * jx + jy * jy) > 0.5f) ++res.jumps;
            for (int i = 0; i < 3; ++i) pos[i] = o.placePos[i];
            if (o.err > k.teleportM) ++res.placed;
            if (g_placeKills && !o.task) {
                ++res.kills;
                walking = false;
                vel[0] = vel[1] = 0;
            }
        }
        if (o.task) {
            if (walking && g_restart < 1.0f)
                for (int i = 0; i < 2; ++i) vel[i] *= g_restart;
            for (int i = 0; i < 3; ++i) goal[i] = o.goal[i];
            gaitSpeed = (g_blendGain > 0 ? blendSpeed(o.blend) : (o.blend <= 1.f ? 1.6f : (o.blend <= 2.f ? 4.6f : 7.2f))) * gaitFactor;
            baseSpeed = gaitSpeed;
            if (!walking && startAt < 0) startAt = t + reactMs;
            walking = true;
        }
        if (o.stand) {
            walking = false;
            startAt = -1;
        }
        if (o.moveBlend > 0 && walking) baseSpeed = gaitSpeed = blendSpeed(o.moveBlend) * gaitFactor;  // held every frame
        if (o.moveRate > 0 && rateWorks && !(g_gameRate && o.moveRate > 1.15f)) gaitSpeed = baseSpeed * o.moveRate;
        else if (g_gameRate) gaitSpeed = baseSpeed;  // dropped: the ped keeps its own rate
        bool started = walking && (startAt < 0 || t >= startAt);
        // The animation: toward the goal at the gait's speed, 6 m/s² at most.
        float want[2] = {0, 0};
        if (started) {
            float gx = goal[0] - pos[0], gy = goal[1] - pos[1], g = std::sqrt(gx * gx + gy * gy);
            if (g > 0.3f) {
                float slow = g_arriveSlowM > 0 && g < g_arriveSlowM ? std::fmax(0.25f, g / g_arriveSlowM) : 1.0f;
                want[0] = gx / g * gaitSpeed * slow;
                want[1] = gy / g * gaitSpeed * slow;
            }
        }
        float base[2] = {vel[0], vel[1]};
        if (o.setVel) {
            base[0] = o.vel[0];
            base[1] = o.vel[1];
        }
        float step[2];
        for (int i = 0; i < 2; ++i) {
            float d = want[i] - base[i], lim = static_cast<float>(6.0 * dt);
            float moved = o.setVel ? base[i] : base[i] + (d > lim ? lim : (d < -lim ? -lim : d));
            step[i] = moved;
            vel[i] = base[i] + (d > lim ? lim : (d < -lim ? -lim : d));  // next frame, the animation pulls
        }
        if (!(placeEatsStep && placedNow))
            for (int i = 0; i < 2; ++i) pos[i] += static_cast<float>(step[i] * dt);
        pos[2] = r.pos[2];  // the ground
        float ex = r.pos[0] - pos[0], ey = r.pos[1] - pos[1], e = std::sqrt(ex * ex + ey * ey);
        res.avg += e;
        if (e > res.max) res.max = e;
        ++res.n;
        if ((r.flags & 3) >= 2) {
            res.avgRun += e;
            ++res.nRun;
            if (!placedNow) {  // what its own legs ran, against its player
                res.legRun += std::hypot(step[0], step[1]) * dt;
                res.wantRun += std::hypot(r.vel[0], r.vel[1]) * dt;
            }
        }
    }
    res.skipped = s.skipped;
    res.issued = s.issued;
    res.snaps = s.snaps;
    res.slowRetasks = s.slowRetasks;
    if (res.n) res.avg /= res.n;
    if (res.nRun) res.avgRun /= res.nRun;
    return res;
}

// trim (vimp.ini trim_max_m / the server's vimp_trim_max_m): a moving copy that animates is trimmed toward its pose by
// at most trimMaxM a frame, every frame, instead of the catch-up's part-of-the-gap slides once it is well behind
// (GotTwoApples docs/research/loco2: a few cm with SET_ENTITY_COORDS_NO_OFFSET keep the run animation).
static int trimChecks() {
    int bad = 0;
    auto chk = [&](bool c, const char* what) { if (!c) { std::printf("  FAILED trim: %s\n", what); ++bad; } };
    follow::Params k;
    k.catchupRate = 3.0f;
    k.trimMaxM = 0.05f;
    follow::Target tg{};
    tg.pos[0] = 10.0f; tg.vel[0] = 5.0f; tg.gait = 2;      // running east at 5 m/s
    float cur[3] = {9.4f, 0.0f, 0.0f};                      // 0.6 m behind
    float runVel[3] = {4.6f, 0.0f, 0.0f}, still[3] = {0, 0, 0};
    // a copy that walks under an order given 33 ms ago (each check starts from this state, one frame later)
    auto base = [] { follow::State b; b.lastIssued = 1000; b.lastTask = 1000; b.lastStep = 1000; b.lastGoal[0] = 30.0f; b.lastBlend = 2.0f; return b; };
    follow::State s = base();
    k.retaskTurnDeg = 20.0f;                                // the last order still holds: no new one this frame
    follow::Step o = follow::step(follow::LEAD, k, s, tg, cur, runVel, 1033);
    chk(o.place && o.caught && o.trim, "an animating runner 0.6 m behind is trimmed");
    float moved = std::sqrt((o.placePos[0] - cur[0]) * (o.placePos[0] - cur[0]) + (o.placePos[1] - cur[1]) * (o.placePos[1] - cur[1]));
    chk(moved > 0.0f && moved <= 0.05f + 1e-4f, "by at most 5 cm");
    chk(o.placePos[0] > cur[0], "toward its pose");
    follow::State s2 = base();
    o = follow::step(follow::LEAD, k, s2, tg, cur, still, 1033);
    chk(!o.trim, "a copy that does not move (no animation) is not trimmed");
    follow::Params off = k;
    off.trimMaxM = 0.0f;
    follow::State s3 = base();
    o = follow::step(follow::LEAD, off, s3, tg, cur, runVel, 1033);
    chk(!o.trim && !o.place, "trim_max_m 0 (the default): as before, 0.6 m is left alone");
    follow::State s4;                                       // no order yet: this frame gives one
    o = follow::step(follow::LEAD, k, s4, tg, cur, runVel, 1033);
    chk(o.task && !o.trim, "not on the frame a new walk order goes");
    float far[3] = {6.0f, 0.0f, 0.0f};                      // 4 m behind: past catchup_moving_from_m
    follow::State s5 = base();
    o = follow::step(follow::LEAD, k, s5, tg, far, runVel, 1033);
    chk(o.place && o.caught && !o.trim, "far behind: the catch-up as before");
    float near[3] = {9.97f, 0.0f, 0.0f};                    // 3 cm: left to the walk
    follow::State s6 = base();
    o = follow::step(follow::LEAD, k, s6, tg, near, runVel, 1033);
    chk(!o.trim, "within 5 cm: nothing");
    std::printf("  trim checks: %s\n", bad ? "FAILED" : "all ok");
    return bad;
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "testdata/rec-larp1.csv";
    if (argc > 2) g_aheadMs = std::atof(argv[2]);       // follow_test <rec.csv> [ahead ms] [adapt]
    if (argc > 3) g_adapt = std::atoi(argv[3]) != 0;
    int trimBad = trimChecks();
    auto rows = load(path);
    if (rows.size() < 10) {
        std::printf("follow_test: no recording at %s\n", path);
        return 2;
    }
    std::printf("follow_test: %zu poses, %.0f s\n", rows.size(), (rows.back().t - rows.front().t) / 1000);
    Result task = run(rows, follow::TASK), blend = run(rows, follow::BLEND), lead = run(rows, follow::LEAD);
    for (auto [n, r] : {std::pair{"task ", task}, std::pair{"blend", blend}, std::pair{"lead ", lead}})
        std::printf("  %s: off avg %.2f m, max %.2f m, running avg %.2f m, placed %d times\n", n, r.avg, r.max, r.avgRun,
                    r.placed);
    // The ped the game showed: the rate gives no ground, a walk order starts 300 ms late.
    Result leadGame = run(rows, follow::LEAD, false, 300);
    std::printf("  lead, game-like ped (no ground from the rate, 300 ms to start): off avg %.2f m, max %.2f m, running %.2f m, placed %d\n",
                leadGame.avg, leadGame.max, leadGame.avgRun, leadGame.placed);
    // 12-12: the copy running in place and jumping. The game-like ped, a placed frame not walking: lead as in 0.2.7
    // (half way past 3 m) against lead with the catch-up (catchup_rate 1.5).
    Result half = run(rows, follow::LEAD, false, 300, 0.0f, true), slid = run(rows, follow::LEAD, false, 300, 1.5f, true);
    bool catchupOk = slid.jumps == 0 && slid.avgRun <= half.avgRun + 0.01 && slid.avg < half.avg;
    std::printf("  lead, game-like, placed frames do not walk: half-way placing: off avg %.2f m, running %.2f m, %d jumps; "
                "catch-up 1.5: off avg %.2f m, running %.2f m, %d jumps\n",
                half.avg, half.avgRun, half.jumps, slid.avg, slid.avgRun, slid.jumps);
    // As in the 12-12 test (a copy shown at 2.7 m/s for a sender's 4.5): a ped whose gaits are 25 % slower.
    Result halfSlow = run(rows, follow::LEAD, false, 300, 0.0f, true, 0.75f), slidSlow = run(rows, follow::LEAD, false, 300, 1.5f, true, 0.75f);
    std::printf("  lead, game-like, gaits 25 %% slow: half-way placing: off avg %.2f m, running %.2f m, %d jumps; "
                "catch-up 1.5: off avg %.2f m, running %.2f m, %d jumps\n",
                halfSlow.avg, halfSlow.avgRun, halfSlow.jumps, slidSlow.avg, slidSlow.avgRun, slidSlow.jumps);
    catchupOk = catchupOk && slidSlow.jumps == 0 && slidSlow.avg < halfSlow.avg && slidSlow.avgRun <= halfSlow.avgRun + 0.01 && halfSlow.jumps > 0;
    if (!catchupOk) std::printf("  FAILED: the catch-up should follow as close or closer, with no jumps\n");
    // 12-12 test of 0.2.8-beta.1: slid on most frames while its player moved, a copy glided with no legs. With the
    // moving gaps (2.5 / 1.5 m) it should be slid on far fewer of them than with beta.1's 1.0 / 0.4 m, still with no
    // jumps, and follow a runner as close.
    auto share = [](const Result& r) { return r.nMoving ? 100.0 * r.slidMoving / r.nMoving : 0.0; };
    Result b1 = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, 1.0f, 0.4f),
           b1Slow = run(rows, follow::LEAD, false, 300, 1.5f, true, 0.75f, 1.0f, 0.4f);
    std::printf("  frames slid while moving (no legs): beta.1 gaps %.0f %% (25 %% slow %.0f %%), now %.0f %% (25 %% slow %.0f %%); "
                "running off %.2f m (slow %.2f m) against beta.1's %.2f m (%.2f m), jumps %d %d\n",
                share(b1), share(b1Slow), share(slid), share(slidSlow), slid.avgRun, slidSlow.avgRun, b1.avgRun, b1Slow.avgRun,
                slid.jumps, slidSlow.jumps);
    // (This recording has stretches its copy cannot keep up with at all, 3-8 m: those are still slid. In the game the
    // lag of a walking or running copy was 0.5-1.3 m, under the moving gaps.)
    bool legsOk = share(slid) < share(b1) * 0.75 && share(slidSlow) < share(b1Slow) * 0.75 && slid.jumps == 0 &&
                  slidSlow.jumps == 0 && slid.avgRun <= b1.avgRun + 0.05 && slidSlow.avgRun <= b1Slow.avgRun + 0.05;
    if (!legsOk) std::printf("  FAILED: a moving copy should be slid on few frames, with no jumps\n");
    catchupOk = catchupOk && legsOk;
    // 12-12 test of 0.2.8-beta.3: a running copy still slid on most frames. Gaps that grow with speed (catchup_moving_s
    // 0.6): fewer frames slid than beta.2's fixed gaps, no jumps, and a runner followed within 0.25 m more than beta.2.
    Result sp = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, -1, -1, 0.6f),
           spSlow = run(rows, follow::LEAD, false, 300, 1.5f, true, 0.75f, -1, -1, 0.6f);
    std::printf("  gaps growing with speed (0.6 s): slid while moving %.0f %% (25 %% slow %.0f %%) against beta.2's %.0f %% (%.0f %%); "
                "running off %.2f m (slow %.2f m), jumps %d %d\n",
                share(sp), share(spSlow), share(slid), share(slidSlow), sp.avgRun, spSlow.avgRun, sp.jumps, spSlow.jumps);
    bool speedOk = share(sp) <= share(slid) && share(spSlow) <= share(slidSlow) && sp.jumps == 0 && spSlow.jumps == 0 &&
                   sp.avgRun <= slid.avgRun + 0.25 && spSlow.avgRun <= slidSlow.avgRun + 0.25;
    if (!speedOk) std::printf("  FAILED: gaps growing with speed should slide no more, with no jumps\n");
    catchupOk = catchupOk && speedOk;
    // Issue #25's idea: a moving copy slid only one frame in 4 (the frames between keep the run). Fewer frames slid,
    // no jump past 0.5 m, a runner followed within 0.25 m more.
    Result ev = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4),
           evSlow = run(rows, follow::LEAD, false, 300, 1.5f, true, 0.75f, -1, -1, 0.6f, 4);
    std::printf("  ...and slid one frame in 4: slid while moving %.0f %% (25 %% slow %.0f %%); running off %.2f m (slow %.2f m), jumps %d %d\n",
                share(ev), share(evSlow), ev.avgRun, evSlow.avgRun, ev.jumps, evSlow.jumps);
    bool everyOk = share(ev) < share(sp) && share(evSlow) < share(spSlow) && ev.jumps == 0 && evSlow.jumps == 0 &&
                   ev.avgRun <= sp.avgRun + 0.25 && evSlow.avgRun <= spSlow.avgRun + 0.25;
    if (!everyOk) std::printf("  FAILED: sliding one frame in 4 should slide on fewer frames, with no jumps\n");
    catchupOk = catchupOk && everyOk;
    // 12-12 test of 0.2.8-beta.4: a sprinting copy stood still between orders. A ped whose order ends when it is slid:
    // with orders held back whatever its speed (beta.4) against given again while it goes under 60 % (retask_slow).
    g_placeKills = true;
    Result held = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_retaskSlow = 0.6f;
    Result again = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_placeKills = false;
    Result calm = run(rows, follow::LEAD, false, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_retaskSlow = 0.0f;
    std::printf("  a slide ends the order: held back (beta.4) running off %.2f m, placed %d, slid %.0f %%; given again under 60 %% "
                "%.2f m, placed %d, slid %.0f %% (orders kept: %.2f m against %.2f m)\n",
                held.avgRun, held.placed, share(held), again.avgRun, again.placed, share(again), calm.avgRun, ev.avgRun);
    // (This simulation's ped barely loses ground when its order ends: it only shows the change does no harm here.)
    bool slowOk = again.avgRun <= held.avgRun + 0.01 && again.placed <= held.placed && again.jumps == 0 && calm.avgRun <= ev.avgRun + 0.05;
    std::printf("    orders: held %d given %d held back, %d kills; again %d given %d held back %d for slowness, %d kills\n", held.issued,
                held.skipped, held.kills, again.issued, again.skipped, again.slowRetasks, again.kills);
    if (!slowOk) std::printf("  FAILED: an order given again while the copy is slow should do no harm\n");
    catchupOk = catchupOk && slowOk;
    // 12-12 test of 0.2.8-beta.5/6: running copies still slid, legs at 52-82 % of their player. The game drops any move
    // rate above 1.15 (RE): a ped as the game's, a rate above 1.15 ignored, at or under it applied. Asked for up to 1.4
    // (as before) against capped at 1.15 (rate_cap).
    auto legs = [](const Result& r) { return r.wantRun > 0 ? 100.0 * r.legRun / r.wantRun : 0.0; };
    g_gameRate = true;
    Result r14 = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4),
           r14Slow = run(rows, follow::LEAD, true, 300, 1.5f, true, 0.85f, -1, -1, 0.6f, 4);
    g_rateCap = 1.15f;
    Result cap = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4),
           capSlow = run(rows, follow::LEAD, true, 300, 1.5f, true, 0.85f, -1, -1, 0.6f, 4);
    g_rateCap = 0.0f;
    g_gameRate = false;
    std::printf("  rates over 1.15 dropped, as the game does: asked up to 1.4: legs %.0f %% of its player, running off %.2f m, slid %.0f %% "
                "(15 %% slow: %.0f %%, %.2f m, slid %.0f %%); capped at 1.15: %.0f %%, %.2f m, slid %.0f %% (%.0f %%, %.2f m, slid %.0f %%), jumps %d %d\n",
                legs(r14), r14.avgRun, share(r14), legs(r14Slow), r14Slow.avgRun, share(r14Slow), legs(cap), cap.avgRun, share(cap),
                legs(capSlow), capSlow.avgRun, share(capSlow), cap.jumps, capSlow.jumps);
    bool capOk = legs(cap) > legs(r14) && legs(capSlow) > legs(r14Slow) && share(cap) <= share(r14) && share(capSlow) < share(r14Slow) &&
                 cap.avgRun <= r14.avgRun + 0.01 && capSlow.avgRun <= r14Slow.avgRun + 0.01 && cap.jumps == 0 && capSlow.jumps == 0;
    if (!capOk) std::printf("  FAILED: a rate kept under 1.15 should run more on its own legs and be slid less\n");
    catchupOk = catchupOk && capOk;
    // 12-13 logs of 0.2.8-beta.8: copies at 50-70 % of their player's speed, walking too, the rate at its cap. A ped as
    // the game's that also slows down within 3 m of its goal and loses a fifth of its speed on each new order: the goal
    // as before (1-2 m ahead) against at least 5 m away (lead_goal_min_m). Its legs should cover more of its player's
    // way, slid less, as close or closer, with fewer orders and no jumps. And with the plain ped, no harm.
    g_gameRate = true;
    g_rateCap = 1.15f;
    g_arriveSlowM = 3.0f;
    g_restart = 0.8f;
    Result nearGoal = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_goalMinM = 5.0f;
    Result farGoal = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_arriveSlowM = 0.0f;
    g_restart = 1.0f;
    Result farPlain = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_goalMinM = 0.0f;
    g_rateCap = 0.0f;
    g_gameRate = false;
    std::printf("  a ped that slows near its goal: goal 1-2 m ahead: legs %.0f %%, running off %.2f m, off %.2f m, slid %.0f %%, %d orders; "
                "goal 5 m+: legs %.0f %%, running off %.2f m, off %.2f m, slid %.0f %%, %d orders, jumps %d; plain ped, goal 5 m+: "
                "running off %.2f m against %.2f m\n",
                legs(nearGoal), nearGoal.avgRun, nearGoal.avg, share(nearGoal), nearGoal.issued, legs(farGoal), farGoal.avgRun,
                farGoal.avg, share(farGoal), farGoal.issued, farGoal.jumps, farPlain.avgRun, cap.avgRun);
    bool goalOk = legs(farGoal) > legs(nearGoal) && share(farGoal) < share(nearGoal) && farGoal.avgRun < nearGoal.avgRun &&
                  farGoal.avg <= nearGoal.avg + 0.05 && farGoal.issued < nearGoal.issued && farGoal.jumps == 0 &&
                  farPlain.avgRun <= cap.avgRun + 0.1;
    if (!goalOk) std::printf("  FAILED: a far goal should keep a slowing ped running on its own legs, closer\n");
    catchupOk = catchupOk && goalOk;
    // 12-13 test of 0.2.9-beta.1: copies' own legs covered 56-73 % of their player's way. A ped whose gaits are slower
    // than its player's (25 % here, as in the game), rates over 1.15 dropped: the sender's gait only, against a pace
    // fitted to its player's speed (blend_gain 2).
    g_gameRate = true;
    g_rateCap = 1.15f;
    Result gaitOnly = run(rows, follow::LEAD, true, 300, 1.5f, true, 0.75f, -1, -1, 0.6f, 4);
    Result gaitOnlyN = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_blendGain = 2.0f;
    Result fitted = run(rows, follow::LEAD, true, 300, 1.5f, true, 0.75f, -1, -1, 0.6f, 4);
    Result fittedN = run(rows, follow::LEAD, true, 300, 1.5f, true, 1.0f, -1, -1, 0.6f, 4);
    g_blendGain = 0.0f;
    g_rateCap = 0.0f;
    g_gameRate = false;
    std::printf("  pace fitted to its player (gaits 25 %% slow): gait only legs %.0f %%, running off %.2f m, slid %.0f %%; fitted %.0f %%, "
                "%.2f m, slid %.0f %%, jumps %d (gaits as fast: %.0f %% %.2f m slid %.0f %% against fitted %.0f %% %.2f m slid %.0f %%)\n",
                legs(gaitOnly), gaitOnly.avgRun, share(gaitOnly), legs(fitted), fitted.avgRun, share(fitted), fitted.jumps, legs(gaitOnlyN),
                gaitOnlyN.avgRun, share(gaitOnlyN), legs(fittedN), fittedN.avgRun, share(fittedN));
    // (legs here counts the player's recorded speed, which this ped never matches in a 300 ms start: it barely moves;
    // what shows the pace is that nothing is left to slide.)
    bool fitOk = legs(fitted) >= legs(gaitOnly) && share(fitted) < share(gaitOnly) && share(fittedN) <= share(gaitOnlyN) && fitted.avgRun <= gaitOnly.avgRun + 0.01 &&
                 fitted.jumps == 0 && fittedN.avgRun <= gaitOnlyN.avgRun + 0.05 && fittedN.jumps == 0;
    if (!fitOk) std::printf("  FAILED: a pace fitted to its player should run more on its own legs and be slid less\n");
    catchupOk = catchupOk && fitOk;
    // rp-sync-v2: catchup_mode=snap against the slides as Riviera runs them (catchup_rate 3, the server's), both with
    // 0.2.9's pace and far goal, a ped as the game's (rates over 1.15 dropped, slows near its goal, a new order costs a
    // fifth of its speed, 300 ms to start), gaits as fast and 25 % slow. Snap slides on no frame (legs on every frame its
    // player moves), places rarely, and the copy is not much further off running.
    g_gameRate = true;
    g_rateCap = 1.15f;
    g_blendGain = 2.0f;
    g_goalMinM = 5.0f;
    g_arriveSlowM = 3.0f;
    g_restart = 0.8f;
    Result slides = run(rows, follow::LEAD, true, 300, 3.0f, true, 1.0f, -1, -1, 0.6f, 4),
           slidesSlow = run(rows, follow::LEAD, true, 300, 3.0f, true, 0.75f, -1, -1, 0.6f, 4);
    g_snap = true;
    Result snapR = run(rows, follow::LEAD, true, 300, 3.0f, true, 1.0f, -1, -1, 0.6f, 4),
           snapSlow = run(rows, follow::LEAD, true, 300, 3.0f, true, 0.75f, -1, -1, 0.6f, 4);
    g_snap = false;
    g_gameRate = false;
    g_rateCap = 0.0f;
    g_blendGain = 0.0f;
    g_goalMinM = 0.0f;
    g_arriveSlowM = 0.0f;
    g_restart = 1.0f;
    std::printf("  slides (catchup 3) against snap: slid while moving %.0f %% / %.0f %% (25 %% slow %.0f %% / %.0f %%); legs %.0f %% / %.0f %% "
                "(%.0f %% / %.0f %%); running off %.2f / %.2f m (%.2f / %.2f m); off %.2f / %.2f m; snaps %d (%d), placed %d / %d\n",
                share(slides), share(snapR), share(slidesSlow), share(snapSlow), legs(slides), legs(snapR), legs(slidesSlow), legs(snapSlow),
                slides.avgRun, snapR.avgRun, slidesSlow.avgRun, snapSlow.avgRun, slides.avg, snapR.avg, snapR.snaps, snapSlow.snaps, slides.placed,
                snapR.placed);
    bool snapOk = snapRules() && share(snapR) == 0 && share(snapSlow) == 0 && legs(snapR) >= legs(slides) && legs(snapSlow) >= legs(slidesSlow) &&
                  snapR.avgRun <= slides.avgRun + 0.75 && snapSlow.avgRun <= slidesSlow.avgRun + 0.75 && snapR.placed <= slides.placed + 2;
    if (!snapOk) std::printf("  FAILED: snap should slide on no frame, run on its own legs, and stay near\n");
    catchupOk = catchupOk && snapOk;
    bool ok = catchupOk && blend.avg < task.avg && blend.avgRun < task.avgRun && blend.avg < 0.5 && blend.placed <= task.placed &&
              lead.avg < task.avg;
    ok = ok && trimBad == 0;
    {
        // A copy left with no stand-still task: the drift of a standing copy is closed gently.
        float cur[3] = {0, 0, 5}, pose[3] = {0.5f, 0, 5}, out[3];
        bool fine = follow::standConverge(cur, pose, 0.016f, out) && out[0] > 0 && out[0] < 0.01f && out[2] == 5.0f;
        float near[3] = {0.05f, 0, 5};
        fine = fine && !follow::standConverge(cur, near, 0.016f, out);        // inside the dead band: untouched
        float far[3] = {40.0f, 0, 5};
        fine = fine && follow::standConverge(cur, far, 0.016f, out) && out[0] < 0.01f;  // never a jump, however far
        float nan[3] = {NAN, 0, 5};
        fine = fine && !follow::standConverge(cur, nan, 0.016f, out) && !follow::standConverge(cur, pose, 0.0f, out);
        std::printf("  %s stand converge: slow, dead band, finite\n", fine ? "ok  " : "FAIL");
        ok = ok && fine;
    }
    {
        bool turning = false;
        bool fine = follow::headingGate(0.01f, 0.0f, turning);                          // off: always
        fine = fine && !follow::headingGate(0.05f, 6.0f, turning);                      // 2.9 degrees: left alone
        fine = fine && follow::headingGate(0.15f, 6.0f, turning) && turning;            // 8.6 degrees: it turns
        fine = fine && follow::headingGate(0.05f, 6.0f, turning);                       // and goes on until within 1 degree
        fine = fine && !follow::headingGate(0.01f, 6.0f, turning) && !turning;
        fine = fine && follow::headingGate(6.2831853f - 0.2f, 6.0f, turning);          // the short way round
        std::printf("  %s heading gate: dead band, hysteresis, wrap\n", fine ? "ok  " : "FAIL");
        ok = ok && fine;
    }
    {
        follow::OrderBudget b;
        b.reset(3);
        int got = 0;
        for (int i = 0; i < 5; ++i) got += b.take();
        bool fine = got == 3 && b.deferred == 2;
        b.reset(3);
        fine = fine && b.take();  // a new frame, a new budget
        b.reset(0);
        for (int i = 0; i < 100; ++i) fine = fine && b.take();
        std::printf("  %s order budget: capped per frame, reset each frame, 0 is unlimited\n", fine ? "ok  " : "FAIL");
        ok = ok && fine;
    }
    std::printf("follow_test: %s\n", ok ? "all ok (blend and lead follow closer than task)" : "FAILED");
    return ok ? 0 : 1;
}
