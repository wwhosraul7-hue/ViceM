// paxleave_test: the pure decisions of paxleave.h (a passenger getting out of a car), no game.
#include <cstdio>

#include "paxleave.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            ++g_failed;                                                \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); \
        }                                                              \
    } while (0)

using namespace paxleave;

// A stand-in for the game: an order gets us out `takesMs` later, unless the game's own move to the wheel starts in
// between (every `pullEveryMs`, 0: never), which drops the order. A plain order does nothing in a moving car.
struct Game {
    uint64_t takesMs = 1000, pullEveryMs = 0;
    float speed = 0;
    bool deaf = false;  // no order but the last one works
    uint64_t orderAt = 0, nextPull = 0;
    bool ordered = false, pulling = false, in = true;
    int plain = 0, bail = 0, put = 0;

    void tick(uint64_t now) {
        if (pullEveryMs && now >= nextPull && in) {
            pulling = true;
            ordered = false;
            nextPull = now + pullEveryMs;
        }
        if (ordered && now - orderAt >= takesMs) in = false;
    }
    void order(int flags, uint64_t now) {
        if (flags == kFlagsPutOut) {
            ++put;
            in = false;
            return;
        }
        (flags == kFlagsBail ? bail : plain)++;
        if (deaf || pulling || (speed > kBailSpeed && flags != kFlagsBail)) return;
        ordered = true;
        orderAt = now;
    }
};

// How long until we are out (ms), or 0: never.
static uint64_t run(Game& g, Leave& l) {
    const uint64_t start = 100000;
    g.nextPull = start + g.pullEveryMs / 2;
    l.begin(start);
    for (uint64_t now = start; now < start + 20000; now += 16) {
        g.tick(now);
        Step s = l.step(g.in, g.pulling, g.speed, now);
        if (s.act == Act::Out) return now - start ? now - start : 1;
        if (s.act == Act::GiveUp) return 0;
        if (s.act == Act::StopAndOrder) g.pulling = false;
        if (s.act == Act::Order || s.act == Act::StopAndOrder) g.order(s.flags, now);
    }
    return 0;
}

int main() {
    {  // a parked car, nothing in the way: one order, not repeated over the animation
        Game g;
        Leave l;
        uint64_t t = run(g, l);
        CHECK(t >= 1000 && t < 1100);
        CHECK(g.plain == 1 && g.bail == 0 && g.put == 0);
        CHECK(!l.on);
    }
    {  // the game's move to the wheel starts after our order: ended, ordered again, out all the same
        Game g;
        g.pullEveryMs = 1300;
        Leave l;
        uint64_t t = run(g, l);
        CHECK(t > 0 && t < 2500);
        CHECK(l.stops >= 1 && g.plain >= 2 && g.put == 0);
    }
    {  // it starts every other frame: no order ever lasts, and we are put out
        Game g;
        g.pullEveryMs = 32;
        Leave l;
        uint64_t t = run(g, l);
        CHECK(t >= kPutOutMs && t < kPutOutMs + 100);
        CHECK(g.put == 1);
        CHECK(g.plain <= static_cast<int>(kPutOutMs / kPullGapMs) + 1);  // not an order a frame
    }
    {  // a moving car: jump out
        Game g;
        g.speed = 20;
        g.takesMs = 400;
        Leave l;
        uint64_t t = run(g, l);
        CHECK(t >= 400 && t < 500);
        CHECK(g.plain == 0 && g.bail == 1);
    }
    {  // orders that do nothing: put out
        Game g;
        g.deaf = true;
        Leave l;
        uint64_t t = run(g, l);
        CHECK(t >= kPutOutMs && t < kPutOutMs + 100);
        CHECK(g.plain == 3 && g.put == 1);
    }
    {  // nothing works at all: it ends, and can start over
        Leave l;
        l.begin(1000);
        Act a = Act::Wait;
        uint64_t now = 1000;
        for (; now < 20000 && a != Act::GiveUp; now += 16) a = l.step(true, false, 0, now).act;
        CHECK(a == Act::GiveUp && now - 1000 < kGiveUpMs + 50 && !l.on);
        CHECK(l.step(true, false, 0, now).act == Act::Wait);
        l.begin(now);
        CHECK(l.step(true, false, 0, now).act == Act::Order);
    }
    {  // not leaving: nothing
        Leave l;
        CHECK(l.step(true, true, 0, 5).act == Act::Wait);
        CHECK(l.step(false, false, 0, 5).act == Act::Wait);
    }
    std::printf("paxleave_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
