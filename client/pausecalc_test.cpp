// pausecalc_test: the game's pause told from its clock (pausecalc.h), no game.
#include "pausecalc.h"

#include <cstdio>

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

int main() {
    using namespace pausecalc;
    {
        Watch w;
        uint64_t t = 1000;
        int64_t g = 50000;
        check(w.feed(t, g) == NONE, "first pass: nothing");
        bool any = false;
        for (int i = 0; i < 100; ++i) any |= w.feed(t += 33, g += 33) != NONE;
        check(!any && !w.paused, "both clocks going: nothing");
        // A slowed game (time scale 0.2) is not a pause.
        for (int i = 0; i < 30; ++i) any |= w.feed(t += 33, g += 7) != NONE;
        check(!any, "the game clock at a fifth: not paused");
        // The pause: the game clock stands, we keep running.
        Event e = NONE;
        int passes = 0;
        uint64_t lastGoing = t;
        while (e == NONE && passes < 100) e = w.feed(t += 33, g), ++passes;
        check(e == STOPPED && w.paused, "the game clock still: STOPPED");
        check(passes * 33 >= 300 && passes * 33 < 400, "after about stop_ms");
        check(w.pausedAt == lastGoing, "paused since the last pass the clock moved");
        for (int i = 0; i < 60; ++i) any |= w.feed(t += 33, g) != NONE;
        check(!any && w.paused, "still paused: said once");
        check(w.feed(t += 33, g += 33) == GOING && !w.paused, "the clock moves again: GOING");
        check(w.feed(t += 33, g += 33) == NONE, "then nothing");
    }
    {
        // A short still spell (a long frame, a hitch) under stop_ms: nothing.
        Watch w;
        uint64_t t = 0;
        int64_t g = 0;
        w.feed(t, g);
        bool any = false;
        for (int i = 0; i < 5; ++i) any |= w.feed(t += 33, g) != NONE;
        any |= w.feed(t += 33, g += 33) != NONE;
        check(!any && !w.paused, "165 ms still: nothing");
    }
    {
        // We stopped with the game: one pass after 4.7 s, the game clock 30 ms on.
        Watch w;
        uint64_t t = 0;
        int64_t g = 0;
        w.feed(t, g);
        w.feed(t += 33, g += 33);
        check(w.feed(t += 4700, g += 30) == SLEPT && w.gapMs == 4700 && w.gameMs == 30, "a 4.7 s gap, the clock still: SLEPT");
        check(w.feed(t += 33, g += 33) == NONE, "then nothing");
        // A long pass with the game going (a model loading, the clock moved with it): not SLEPT.
        check(w.feed(t += 1500, g += 1500) == NONE, "a 1.5 s pass with the game clock 1.5 s on: nothing");
        // A pause we ran through, then a gap: SLEPT ends the pause too.
        for (int i = 0; i < 20; ++i) w.feed(t += 33, g);
        check(w.paused, "paused again");
        check(w.feed(t += 3000, g) == SLEPT && !w.paused, "a gap while paused: SLEPT, the pause over");
    }
    {
        // Our clock going back (it never should): nothing, no wrap.
        Watch w;
        w.feed(1000, 0);
        check(w.feed(900, 0) == NONE && w.feed(950, 0) == NONE, "our clock back: nothing");
    }
    std::printf("pausecalc_test: %d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed ? 1 : 0;
}
