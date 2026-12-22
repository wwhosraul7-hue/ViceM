// scriptpeds_test: whose the peds of CreatePed are and how many there may be (scriptpeds.h), no game.
#include "scriptpeds.h"

#include <algorithm>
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
    using namespace scriptpeds;
    using Peds = Registry<int>;
    {
        Peds p;
        check(p.ask(1, "shop") && p.wanted(1), "a ped asked for is wanted");
        check(p.slotOf(100) < 0, "not one of ours before it is made");
        check(p.made(1, 100) && p.slotOf(100) >= 0, "made: ours");
        check(p.ask(2, "bank") && p.made(2, 200), "another resource's");
        check(p.slotOf(100) != p.slotOf(200), "each has a place of its own");
        auto gone = p.stop("shop");
        check(gone.size() == 1 && gone[0] == 100, "a resource that stops gives its own ped to delete");
        check(p.slotOf(100) < 0 && p.slotOf(200) >= 0, "the other resource's ped stays");
        check(p.stop("shop").empty(), "nothing left to delete twice");
    }
    {
        Peds p;
        p.ask(1, "shop");
        check(p.stop("shop").empty(), "one still being made is not there to delete");
        check(!p.wanted(1) && !p.made(1, 100), "made after its resource stopped: the caller deletes it");
        check(p.slotOf(100) < 0, "and it is nobody's");
        p.ask(2, "shop");
        p.failed(2);
        check(!p.wanted(2), "one the game refused frees its place");
        check(!p.wanted(0) && !p.ask(0, "shop"), "0 is no ticket");
    }
    {
        Peds p;
        int t = 0;
        for (size_t i = 0; i < kPerResource; ++i) {
            check(p.ask(++t, "a"), "up to its limit");
            p.made(t, t);
        }
        check(p.refused("a") && !p.ask(++t, "a"), "a resource's limit");
        check(!p.refused("b"), "another resource still may");
        p.prune([](int ref) { return ref != 5; });  // the script deleted its fifth
        check(!p.refused("a") && p.slotOf(5) < 0, "a deleted ped frees its place");
        check(p.ask(++t, "a") && p.refused("a"), "one more, then full again (the one being made counts)");
        p.prune([](int) { return true; });
        check(p.wanted(t), "one being made is not taken for a deleted one");
        for (size_t i = kPerResource; i < kInAll; ++i) check(p.ask(++t, "b" + std::to_string(i)), "up to all of them");
        check(p.refused("c") && !p.ask(++t, "c"), "the limit of all together");
    }
    {
        auto near = [](float a, float b) { return std::fabs(a - b) < 0.001f; };
        check(near(heading(1.5f), 1.5f), "a heading in range stays");
        check(near(heading(-1.5f), 4.78319f), "a negative one goes round");
        check(near(heading(7.0f), 0.71681f), "one past a turn goes round");
        check(heading(6.28318531f) < 6.2831f && heading(-1e-9f) < 6.2832f, "never a whole turn");
    }
    {
        uint8_t b[kAnimBlock];
        std::memset(b, 0xCC, sizeof b);
        animParams(b, 0x11223344u, 0x55667788u, 1500);
        auto at = [&](size_t off) { uint32_t v; std::memcpy(&v, b + off, 4); return v; };
        check(at(0x08) == 0x11223344u && at(0x0C) == 0x55667788u, "dictionary and clip");
        check(at(0x18) == 0x3F800000u && at(0x1C) == 0x3F800000u && at(0x38) == 0x4000u, "the fixed fields");
        check(at(0x28) == 1500 && at(0) == 0 && at(kAnimBlock - 4) == 0, "duration, the rest zero");
        animParams(b, 1, 2, -1);
        check(at(0x28) == 0xFFFFFFFFu, "-1: until stopped");
    }
    std::printf("scriptpeds_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
