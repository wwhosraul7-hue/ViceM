// interp_test: interp.h, no game. The basis (ends, tangents, the fallbacks), then a recorded walk and drive
// (testdata/rec-larp1.csv, our own poses at ~16 Hz in Larp 1): every other pose is left out and drawn from its
// neighbours, straight and on the curve, and compared with where it really was. The curve must not be worse.
//   interp_test [testdata/rec-larp1.csv]
#include "interp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}
static bool near3(const float a[3], const float b[3], float eps) {
    for (int k = 0; k < 3; ++k)
        if (std::fabs(a[k] - b[k]) > eps) return false;
    return true;
}

struct Row {
    double t;
    float pos[3], vel[3];
    float heading;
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
        for (int i = 0; i < 3; ++i) r.vel[i] = static_cast<float>(std::atof(c[5 + i].c_str()));
        r.heading = static_cast<float>(std::atof(c[4].c_str()));
        r.flags = std::atoi(c[8].c_str());
        rows.push_back(r);
    }
    return rows;
}

// ---- a car drawn in the present against one drawn behind it (vimp.cpp carTime), no game ----
// A drive scripted through a straight, a long bend, hard braking, a sharp turn and a pull away. Its driver sends a pose
// every 50 ms (its velocity and its spin, measured since its pose before); each one comes `lat` ms later plus up to
// `jit` ms. Every 16 ms the receiver works out the point its copy follows, the old way and the new, and how far that is
// from where the car really is at that moment, and how far that point jumps when a pose comes (what error_blend_ms
// eases in). The copy's physics and its pull add their own lag to both; this is the point it follows.
struct SimPose {
    double t;
    float pos[3], vel[3], heading, spin;
};
struct SimCar {
    double t = 0;
    float pos[3] = {0, 0, 0}, heading = 0, speed = 30;
};
static void simStep(SimCar& c, double dt) {
    double t = c.t;
    float w = 0, a = 0;
    if (t >= 2 && t < 5) w = 0.4f;                 // a long bend
    else if (t >= 6 && t < 8) a = -8;              // hard braking, 30 -> 14 m/s
    else if (t >= 8 && t < 10) w = -0.8f;          // a sharp turn the other way
    else if (t >= 10 && t < 12) a = 4;             // pulling away
    c.speed += a * static_cast<float>(dt);
    c.heading += w * static_cast<float>(dt);
    c.pos[0] += -std::sin(c.heading) * c.speed * static_cast<float>(dt);
    c.pos[1] += std::cos(c.heading) * c.speed * static_cast<float>(dt);
    c.t += dt;
}
static void simVel(const SimCar& c, float v[3]) {
    v[0] = -std::sin(c.heading) * c.speed;
    v[1] = std::cos(c.heading) * c.speed;
    v[2] = 0;
}
// The point at time t from the poses known (sorted): on the curve between two, or carried on past the newest
// (turning: carryOn as the new way, straight for at most 250 ms as the old one).
static void simPoint(const std::vector<SimPose>& known, double t, bool present, bool turn, float out[3]) {
    const SimPose& last = known.back();
    if (t >= last.t) {
        float dt = static_cast<float>((t - last.t) / 1000.0), v[3];
        if (present) {
            interp::carryOn(last.pos, last.vel, turn ? last.spin : 0.0f, dt, 0.3f, out, v);
        } else {
            if (dt > 0.25f) dt = 0.25f;
            for (int k = 0; k < 3; ++k) out[k] = last.pos[k] + last.vel[k] * dt;
        }
        return;
    }
    for (size_t i = known.size() - 1; i > 0; --i) {
        const SimPose &a = known[i - 1], &b = known[i];
        if (t >= a.t) {
            float span = static_cast<float>((b.t - a.t) / 1000.0), f = static_cast<float>((t - a.t) / (b.t - a.t)), v[3];
            if (!interp::hermite(a.pos, a.vel, b.pos, b.vel, span, f, out, v))
                for (int k = 0; k < 3; ++k) out[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
            return;
        }
    }
    for (int k = 0; k < 3; ++k) out[k] = known.front().pos[k];
}
struct SimResult {
    double meanOff = 0, worstOff = 0, meanJump = 0, worstJump = 0;
};
// way 0: the old (80 ms past the shown time, at most 60 past the newest pose), 1: the present, straight past the
// newest pose, 2: the present, turning at its spin.
static SimResult simulate(int lat, int jit, int way) {
    std::vector<SimCar> truth;  // every ms
    SimCar c;
    for (int i = 0; i <= 13000; ++i) {
        truth.push_back(c);
        simStep(c, 0.001);
    }
    std::vector<SimPose> sent;
    std::vector<double> arrives;
    unsigned seed = 12345u;
    for (int ms = 0; ms <= 13000; ms += 50) {
        const SimCar& s = truth[ms];
        SimPose p{};
        p.t = ms;
        for (int k = 0; k < 3; ++k) p.pos[k] = s.pos[k];
        simVel(s, p.vel);
        p.heading = s.heading;
        p.spin = ms >= 50 ? (s.heading - truth[ms - 50].heading) / 0.05f : 0.0f;
        sent.push_back(p);
        seed = seed * 1103515245u + 12345u;
        arrives.push_back(ms + lat + static_cast<double>((seed >> 16) % (jit + 1)));
    }
    int delay = lat + jit + 50;  // what the adaptive delay settles at: the poses' lateness and one interval
    if (delay < 70) delay = 70;
    SimResult r;
    int n = 0, jumps = 0;
    float prev[3] = {}, prevVel[3] = {};
    bool have = false;
    size_t knownN = 0;
    for (double now = 1000; now <= 12000; now += 16) {
        size_t before = knownN;
        std::vector<SimPose> known;
        for (size_t i = 0; i < sent.size(); ++i)
            if (arrives[i] <= now) known.push_back(sent[i]);
        std::sort(known.begin(), known.end(), [](const SimPose& a, const SimPose& b) { return a.t < b.t; });
        knownN = known.size();
        double rt = now - delay, t;
        if (way == 0) t = std::max(rt, std::min(rt + 80, known.back().t + 60));
        else t = std::max(rt, std::min(now, known.back().t + 300));
        float pt[3];
        simPoint(known, t, way != 0, way == 2, pt);
        const SimCar& real = truth[static_cast<size_t>(now)];
        double off = std::hypot(pt[0] - real.pos[0], pt[1] - real.pos[1]);
        r.meanOff += off;
        r.worstOff = std::max(r.worstOff, off);
        ++n;
        // The jump: where it is against where its motion since last frame would have put it, on frames a pose came.
        if (have && knownN != before) {
            double j = std::hypot(pt[0] - (prev[0] + prevVel[0] * 0.016f), pt[1] - (prev[1] + prevVel[1] * 0.016f));
            r.meanJump += j;
            r.worstJump = std::max(r.worstJump, j);
            ++jumps;
        }
        // Its motion: from the truth's speed and heading at that time (near enough for the point it follows).
        const SimCar& at = truth[static_cast<size_t>(std::max(0.0, std::min(t, 13000.0)))];
        for (int k = 0; k < 3; ++k) prev[k] = pt[k];
        simVel(at, prevVel);
        have = true;
    }
    r.meanOff /= n;
    r.meanJump /= jumps ? jumps : 1;
    return r;
}

int main(int argc, char** argv) {
    {
        float at[3] = {3.0f, -2.0f, 6.0f}, v[3] = {4.0f, 2.0f, -1.0f};
        float p[3], w[3], next[3], nextV[3];
        interp::pedCarry(at, v, 0.05f, 0.15f, p, w);
        check(std::fabs(p[0] - 3.2f) < 1e-5f && w[0] == 4.0f, "ped carries normally before braking");
        interp::pedCarry(at, v, 0.11f, 0.15f, p, w);
        interp::pedCarry(at, v, 0.1101f, 0.15f, next, nextV);
        check(w[0] < v[0] && std::fabs((next[0] - p[0]) / 0.0001f - w[0]) < 0.01f,
              "ped velocity is the derivative of position while braking");
        interp::pedCarry(at, v, 0.15f, 0.15f, p, w);
        interp::pedCarry(at, v, 0.8f, 0.15f, next, nextV);
        check(near3(p, next, 1e-5f) && w[0] == 0 && w[1] == 0 && w[2] == 0 &&
              nextV[0] == 0 && p[0] < at[0] + v[0] * 0.15f, "ped stops at a bounded point and stays there");
        interp::pedCarry(at, v, 0.1f, 0.0f, p, w);
        check(near3(p, at, 1e-5f) && w[0] == 0, "zero prediction does not move");
        check(interp::playerFlags(0x21, 0x06, 0.99f, 99, 100) == 0x22,
              "the next gait does not also release the current vehicle or start a jump");
        check(interp::playerFlags(0x21, 0x06, 1.0f, 100, 100) == 0x06,
              "discrete changes take place at the second sample");
        check(interp::playerFlags(0x21, 0x06, 0.99f, UINT32_MAX, 1) == 0x22 &&
              interp::playerFlags(0x21, 0x06, 1.0f, 1, 1) == 0x06,
              "discrete timing handles the shared clock wrapping");
    }
    // The ends and a straight, steady move: the curve is the line.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 0, 0}, v[3] = {10, 0, 0}, pos[3], vel[3];
        check(interp::hermite(p0, v, p1, v, 0.1f, 0.0f, pos, vel) && near3(pos, p0, 1e-5f), "f=0 is the first pose");
        check(interp::hermite(p0, v, p1, v, 0.1f, 1.0f, pos, vel) && near3(pos, p1, 1e-5f), "f=1 is the second pose");
        float mid[3] = {0.5f, 0, 0};
        check(interp::hermite(p0, v, p1, v, 0.1f, 0.5f, pos, vel) && near3(pos, mid, 1e-5f) && near3(vel, v, 1e-3f),
              "a steady move: the middle of the line, at its speed");
    }
    // A turn: going east, then north. The curve bulges toward the corner the poses went round.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 1, 0}, v0[3] = {10, 0, 0}, v1[3] = {0, 10, 0}, pos[3], vel[3];
        check(interp::hermite(p0, v0, p1, v1, 0.141f, 0.5f, pos, vel) && pos[0] > 0.5f && pos[1] < 0.5f,
              "a turn: the middle is on the corner's side of the straight line");
    }
    // A velocity that does not fit: the straight way instead.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 0, 0}, v0[3] = {0, 80, 0}, v1[3] = {10, 0, 0}, sec[3] = {10, 0, 0}, m[3];
        interp::tangent(v0, sec, m);
        check(near3(m, sec, 1e-6f), "a spike in the sent velocity: the tangent is the straight way");
        float pos[3], vel[3];
        check(interp::hermite(p0, v0, p1, v1, 0.1f, 0.5f, pos, vel) && std::fabs(pos[1]) < 1e-4f,
              "a spike does not throw the copy sideways");
        float nan[3] = {NAN, 0, 0};
        interp::tangent(nan, sec, m);
        check(near3(m, sec, 1e-6f), "a velocity that is not a number: the straight way");
    }
    // Spans not drawn as a curve.
    {
        float p0[3] = {0, 0, 0}, far[3] = {20, 0, 0}, p1[3] = {1, 0, 0}, v[3] = {1, 0, 0}, pos[3], vel[3];
        check(!interp::hermite(p0, v, far, v, 0.1f, 0.5f, pos, vel), "a teleport: straight");
        check(!interp::hermite(p0, v, p1, v, 1.0f, 0.5f, pos, vel), "a span of 1 s (poses lost): straight");
        check(!interp::hermite(p0, v, p1, v, 0.0f, 0.5f, pos, vel), "a span of 0: straight");
    }

    // Angles with their spin (a car's pitch, roll and heading).
    {
        float rate = 0;
        float a = interp::hermiteAngle(0.0f, 1.0f, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f && std::fabs(rate - 1.0f) < 1e-3f, "a steady turn: half way, at its rate");
        a = interp::hermiteAngle(3.1f, 0.832f, -3.1f, 0.832f, 0.1f, 0.5f, &rate);
        check(std::fabs(std::remainder(a - 3.14159265f, interp::kTwoPi)) < 1e-3f && std::fabs(rate - 0.832f) < 1e-2f,
              "a turn across pi: the short way round");
        a = interp::hermiteAngle(0.0f, 0.0f, 0.1f, 2.0f, 0.1f, 0.5f, &rate);
        float end = 0;
        interp::hermiteAngle(0.0f, 0.0f, 0.1f, 2.0f, 0.1f, 1.0f, &end);
        check(a < 0.05f && a > 0.0f && std::fabs(end - 2.0f) < 1e-3f, "a turn that starts: slow at first, at the sent rate at the end");
        a = interp::hermiteAngle(0.0f, 50.0f, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a spike in the sent spin: the straight way");
        a = interp::hermiteAngle(0.0f, NAN, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a spin that is not a number: the straight way");
        a = interp::hermiteAngle(0.0f, 20.0f, 2.0f, 20.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 1.0f) < 1e-5f, "an angle put 2 rad away: straight");
        a = interp::hermiteAngle(0.0f, 1.0f, 0.1f, 1.0f, 1.0f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a span of 1 s: straight");
        check(std::fabs(interp::runOn(0.5f, 1.0f, 0.25f) - 0.75f) < 1e-6f && interp::runOn(0.5f, NAN, 0.25f) == 0.5f &&
                  interp::runOn(0.5f, 1.0f, 0.0f) == 0.5f,
              "past the newest pose: on at its rate");
        float rates[3] = {1, 0, 2}, none[3] = {0, 0, 0}, w[3];
        interp::angularVelocity(0.0f, rates, none, 4.0f, 2.0f, true, w);
        float e0[3] = {1, 0, 2};
        check(near3(w, e0, 1e-5f), "heading north: pitch about x, heading about z");
        interp::angularVelocity(1.5707963f, rates, none, 4.0f, 2.0f, true, w);
        float e1[3] = {0, 1, 2};
        check(near3(w, e1, 1e-5f), "heading west: the car's right is world y, pitch turns about it");
        interp::angularVelocity(1.5707963f, rates, none, 4.0f, 2.0f, false, w);
        check(near3(w, e0, 1e-5f), "local: the rates as they are");
        float off[3] = {0, 0.1f, 10.0f};
        interp::angularVelocity(0.0f, none, off, 4.0f, 2.0f, true, w);
        float e2[3] = {0, 0.4f, 2.0f};
        check(near3(w, e2, 1e-5f), "the pull toward the pose's angles, held within its most");
    }
    // A car past its newest pose: turning at its spin, then braking to a stop.
    {
        float p0[3] = {0, 0, 0}, v[3] = {0, 30, 0}, pos[3], vel[3];
        interp::turnOn(p0, v, 0.0f, 0.2f, pos, vel);
        float e0[3] = {0, 6, 0};
        check(near3(pos, e0, 1e-4f) && near3(vel, v, 1e-4f), "no spin: straight on");
        // One radian left (counter-clockwise) at 30 m/s: on the arc of radius 30 m about (-30, 0).
        interp::turnOn(p0, v, 1.0f, 1.0f, pos, vel);
        float e1[3] = {-30.0f * (1.0f - std::cos(1.0f)), 30.0f * std::sin(1.0f), 0},
              ev1[3] = {-30.0f * std::sin(1.0f), 30.0f * std::cos(1.0f), 0};
        check(near3(pos, e1, 1e-3f) && near3(vel, ev1, 1e-3f), "a radian left: on the arc, turned a radian");
        interp::turnOn(p0, v, NAN, 0.2f, pos, vel);
        check(near3(pos, e0, 1e-4f), "a spin that is not a number: straight");
        interp::turnOn(p0, v, 5.0f, 0.2f, pos, vel);
        check(near3(pos, e0, 1e-4f), "a spin past 3 rad/s (a spin-out): straight");
        interp::turnOn(p0, v, 2.0f, 2.0f, pos, vel);
        float speed = std::hypot(vel[0], vel[1]), turned = std::atan2(-vel[0], vel[1]);
        check(std::fabs(speed - 30.0f) < 1e-3f && std::fabs(turned - interp::kMaxTurn) < 1e-3f,
              "turned no further than kMaxTurn, at its speed");
        float b = interp::carryOn(p0, v, 0.0f, 0.2f, 0.3f, pos, vel);
        check(b == 0.0f && near3(pos, e0, 1e-4f), "within the horizon: carried on, not braking");
        b = interp::carryOn(p0, v, 0.0f, 0.55f, 0.3f, pos, vel);
        // 0.3 s at 30 m/s, then 0.25 s of a 0.5 s stop: 30 * (0.25 - 0.0625) = 5.625 m more, at 15 m/s.
        check(std::fabs(b - 0.5f) < 1e-4f && std::fabs(pos[1] - 14.625f) < 1e-3f && std::fabs(vel[1] - 15.0f) < 1e-3f,
              "past the horizon: braking (half way, at half its speed)");
        interp::carryOn(p0, v, 0.0f, 5.0f, 0.3f, pos, vel);
        check(std::fabs(pos[1] - 16.5f) < 1e-3f && std::fabs(vel[1]) < 1e-6f, "long past it: stopped 7.5 m on, not running on");
    }
    // A car drawn in the present against behind it, on a scripted drive (simulate).
    {
        std::printf("a scripted drive, the point a remote car follows against where it really is (m):\n");
        std::printf("  %-22s %-22s %-22s %-22s\n", "line", "old (80 / 60 ms)", "present, straight", "present, turning");
        const int lines[3][2] = {{20, 10}, {60, 30}, {120, 60}};
        const char* names[3] = {"LAN (20 + 10 ms)", "near (60 + 30 ms)", "internet (120 + 60 ms)"};
        bool better = true, turnBetter = true, jumpsOk = true;
        for (int l = 0; l < 3; ++l) {
            SimResult o = simulate(lines[l][0], lines[l][1], 0), s = simulate(lines[l][0], lines[l][1], 1),
                      tr = simulate(lines[l][0], lines[l][1], 2);
            std::printf("  %-22s off %.2f (worst %.2f)  off %.2f (worst %.2f)  off %.2f (worst %.2f)\n", names[l], o.meanOff,
                        o.worstOff, s.meanOff, s.worstOff, tr.meanOff, tr.worstOff);
            std::printf("  %-22s jump %.2f (worst %.2f) jump %.2f (worst %.2f) jump %.2f (worst %.2f)\n", "", o.meanJump,
                        o.worstJump, s.meanJump, s.worstJump, tr.meanJump, tr.worstJump);
            better = better && tr.meanOff < o.meanOff * 0.5;
            // Its worst is where a turn ends (the spin sent still turns it for a pose): about the straight way's.
            turnBetter = turnBetter && tr.meanOff <= s.meanOff && tr.worstOff <= s.worstOff * 1.1 + 0.01;
            jumpsOk = jumpsOk && tr.worstJump < 15.0;  // under car_snap: eased in, never put back
        }
        check(better, "drawn in the present, a car is less than half as far from where it really is, on every line");
        check(turnBetter, "turning at its spin past the newest pose is nearer than straight on average, its worst no worse");
        check(jumpsOk, "the steps a new pose makes stay under car_snap (eased in, not put back at once)");
    }

    // The recording: every other pose drawn from its neighbours.
    const char* path = argc > 1 ? argv[1] : "testdata/rec-larp1.csv";
    std::vector<Row> rows = load(path);
    if (rows.size() < 100) {
        std::printf("FAIL %s: %zu rows\n", path, rows.size());
        return 1;
    }
    double linSum = 0, herSum = 0, linMax = 0, herMax = 0;
    int n = 0, curved = 0;
    for (size_t i = 1; i + 1 < rows.size(); i += 2) {
        const Row &a = rows[i - 1], &m = rows[i], &b = rows[i + 1];
        float span = static_cast<float>((b.t - a.t) / 1000.0);
        if (!(span > 0)) continue;
        float f = static_cast<float>((m.t - a.t) / (b.t - a.t));
        float lin[3], her[3], vel[3];
        for (int k = 0; k < 3; ++k) lin[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
        bool c = interp::hermite(a.pos, a.vel, b.pos, b.vel, span, f, her, vel);
        if (!c)
            for (int k = 0; k < 3; ++k) her[k] = lin[k];
        curved += c;
        auto err = [&](const float p[3]) {
            float d = 0;
            for (int k = 0; k < 3; ++k) d += (p[k] - m.pos[k]) * (p[k] - m.pos[k]);
            return std::sqrt(d);
        };
        double el = err(lin), eh = err(her);
        linSum += el, herSum += eh;
        linMax = el > linMax ? el : linMax;
        herMax = eh > herMax ? eh : herMax;
        ++n;
    }
    std::printf("recording %s: %d poses drawn from their neighbours (%d on the curve)\n", path, n, curved);
    std::printf("  straight: mean %.3f m, worst %.3f m\n", linSum / n, linMax);
    std::printf("  hermite:  mean %.3f m, worst %.3f m\n", herSum / n, herMax);
    check(n > 500 && curved > n / 2, "most spans of the recording are drawn as a curve");
    check(herSum <= linSum, "the curve is nearer to where the player was than the straight line, on average");
    check(herMax <= linMax * 1.25 + 0.05, "the curve's worst is not much worse than the line's");

    // The car's heading in the recording (driving, flags F_VEHICLE): each spin as its sender measures it (since its
    // pose before, rad/s). Every other heading drawn from its neighbours, and each one guessed 1 pose ahead from the
    // one before (past the newest: a car drawn in the present): with the spin against without.
    {
        auto spinAt = [&](size_t i) {
            double dt = (rows[i].t - rows[i - 1].t) / 1000.0;
            return dt > 0 ? static_cast<float>(std::remainder(rows[i].heading - rows[i - 1].heading, interp::kTwoPi) / dt) : 0.0f;
        };
        auto car = [&](size_t i) { return (rows[i].flags & 32) != 0; };
        double linH = 0, herH = 0, holdH = 0, runH = 0;
        int nh = 0, ne = 0;
        for (size_t i = 2; i + 1 < rows.size(); i += 2) {
            const Row &a = rows[i - 1], &m = rows[i], &b = rows[i + 1];
            if (!car(i - 2) || !car(i - 1) || !car(i) || !car(i + 1)) continue;
            float span = static_cast<float>((b.t - a.t) / 1000.0), f = static_cast<float>((m.t - a.t) / (b.t - a.t));
            float d = std::remainder(b.heading - a.heading, interp::kTwoPi);
            float lin = a.heading + d * f;
            // b's spin is measured from the pose left out (its sender had it); a's from the one before a.
            float her = interp::hermiteAngle(a.heading, spinAt(i - 1), b.heading, spinAt(i + 1), span, f, nullptr);
            linH += std::fabs(std::remainder(lin - m.heading, interp::kTwoPi));
            herH += std::fabs(std::remainder(her - m.heading, interp::kTwoPi));
            ++nh;
        }
        for (size_t i = 2; i + 1 < rows.size(); ++i) {
            if (!car(i - 1) || !car(i) || !car(i + 1)) continue;
            float dt = static_cast<float>((rows[i + 1].t - rows[i].t) / 1000.0);
            holdH += std::fabs(std::remainder(rows[i].heading - rows[i + 1].heading, interp::kTwoPi));
            runH += std::fabs(std::remainder(interp::runOn(rows[i].heading, spinAt(i), dt) - rows[i + 1].heading, interp::kTwoPi));
            ++ne;
        }
        std::printf("  heading between poses (%d driving): straight %.4f rad, with spin %.4f rad\n", nh, linH / (nh ? nh : 1),
                    herH / (nh ? nh : 1));
        std::printf("  heading 1 pose ahead (%d): held %.4f rad, run on at its spin %.4f rad\n", ne, holdH / (ne ? ne : 1),
                    runH / (ne ? ne : 1));
        check(nh >= 30 && ne >= 60, "the recording has a drive (65 poses at the wheel)");
        check(herH <= linH * 1.05, "between poses, the heading with its spin is not worse than the straight line");
        check(runH < holdH, "past the newest pose, running on at its spin is nearer than holding the heading");
    }
    std::printf("%s\n", g_fail ? "SOME CHECKS FAILED" : "all checks passed");
    return g_fail ? 1 : 0;
}
