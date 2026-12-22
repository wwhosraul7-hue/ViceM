// grime_test: wet and bloody clothes (grime.h), no game.
#include "grime.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace grime;
    check(wetStep(0) == 0 && wetStep(-0.4f) == 0 && wetStep(NAN) == 0, "dry, negative and NaN are step 0");
    check(wetStep(1.0f) == kWetSteps && wetStep(2.5f) == kWetSteps, "soaked and over 1 are the top step");
    check(wetStep(0.5f) == 8 && wetStep(0.02f) == 0, "half wet is step 8; a trace is dry");

    State s{7, true}, r;
    check(read(write(s), r) && r == s, "write/read");
    check(!read(std::vector<uint8_t>{3}, r), "too short: refused");
    check(read(std::vector<uint8_t>{200, 0xFE}, r) && r.wet == kWetSteps && !r.bloody, "out of range wet clamped, other flags ignored");

    Sender snd;
    check(snd.due(State{}, 1000), "the first one goes at once");
    snd.done(State{}, 1000);
    check(!snd.due(State{}, 1200), "unchanged: nothing");
    check(!snd.due(State{3, false}, 1200), "changed but too soon");
    check(snd.due(State{3, false}, 1500), "changed after 500 ms: goes");
    check(snd.due(State{}, 11000), "every 10 s besides");

    check(wetFix(0.0f, 0) == WetDo::None, "dry and dry: nothing");
    check(wetFix(0.5f, 0) == WetDo::Clear, "player dry, copy wet: cleared");
    check(wetFix(0.05f, 0) == WetDo::None, "player dry, copy almost dry: left");
    check(wetFix(0.0f, 15) == WetDo::Set, "player soaked, copy dry: set");
    check(wetFix(0.95f, 15) == WetDo::None, "both nearly soaked: left drying");
    check(wetFix(1.0f, 5) == WetDo::Set, "copy far wetter than its player: set down");

    Blood b;
    check(b.step(false, 1000) == BloodDo::None, "never bloody: nothing");
    b.told(true);
    check(b.step(false, 1000) == BloodDo::Apply, "turns bloody: the pack");
    check(b.step(false, 2000) == BloodDo::None, "not again before 5 s");
    check(b.step(false, 6000) == BloodDo::Apply, "a second try after 5 s");
    check(b.step(false, 20000) == BloodDo::None, "no third try");
    b.told(true);
    check(b.step(false, 30000) == BloodDo::None, "still bloody: no new turn");
    b.told(false);
    check(b.step(true, 31000) == BloodDo::Clear, "washed: the copy's blood goes");
    check(b.step(true, 32000) == BloodDo::None, "cleared once only: a hit seen here keeps its blood");
    b.told(true);
    check(b.step(true, 33000) == BloodDo::None, "bloody again but the copy is already: nothing");
    b.fresh();
    check(b.step(false, 34000) == BloodDo::Apply, "a new copy gets its player's blood again");
    Blood w;
    w.told(false);
    check(w.step(true, 1000) == BloodDo::None, "a copy hit here, its player never bloody: kept");

    std::printf("grime_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
