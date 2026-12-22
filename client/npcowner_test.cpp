// npcowner_test: whose game makes the people where two players meet (npcowner.h), no game.
#include "npcowner.h"

#include <cstdio>
#include <iterator>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace npcowner;
    const float r = 120.0f;
    std::vector<Sharer> others = {Sharer{3, {0, 0, 0}}};
    float me[3] = {100, 0, 0};
    float near[3] = {50, 0, 0}, edge[3] = {135, 0, 0}, far[3] = {200, 0, 0};
    check(yields(5, me, near, others, r), "a lower id keeps the people near it: we yield");
    check(yields(5, me, edge, others, r), "within its keep range (radius + 20 m): still its");
    check(!yields(5, me, far, others, r), "beyond its keep range: ours");
    check(!yields(2, me, near, others, r), "a higher id never takes people we reach");
    check(!yields(3, me, near, others, r), "our own id is not another's");
    check(!yields(-1, me, near, others, r), "no id yet: nothing yielded");
    check(!yields(5, me, near, {}, r), "nobody else shares: ours");
    float high[3] = {0, 0, 150};
    check(!yields(5, me, high, others, r), "150 m above it: ours (distance is 3D, as npcsync's)");
    float afar[3] = {-500, 0, 0}, nearIt[3] = {-30, 0, 0};  // 30 m from it, 130 m from us
    check(yields(2, afar, nearIt, others, r), "a higher id far away: the people beside it are its, not our unshared own");
    check(!yields(2, me, nearIt, others, r), "the same place within our reach: ours (the lower id)");

    // Two players, ids 1 and 2: exactly one game makes each person, wherever it stands.
    float p1[3] = {0, 0, 0}, p2[3] = {100, 0, 0};
    std::vector<Sharer> one = {Sharer{1, {0, 0, 0}}}, two = {Sharer{2, {100, 0, 0}}};
    for (float x = -300; x <= 400; x += 25) {
        float at[3] = {x, 30, 0};
        bool by1 = reaches(p1, at, r) && !yields(1, p1, at, two, r), by2 = reaches(p2, at, r) && !yields(2, p2, at, one, r);
        if (reaches(p1, at, r) || reaches(p2, at, r)) check(by1 != by2, "one maker for a place either reaches");
    }
    // Cars: traffic_radius 150, kept to 175 m (trafficsync.h).
    const float cr = 150.0f, cm = 25.0f;
    float car[3] = {200, 0, 0};
    check(yields(5, me, car, others, cr, cm) == false, "a car 200 m from the lower id, 100 m from us: we reach it, it does not");
    float car2[3] = {-160, 0, 0};
    check(yields(5, me, car2, others, cr, cm), "a car 160 m from the lower id: within its 175 m, ours too far: its");
    for (float x = -400; x <= 500; x += 25) {
        float at[3] = {x, 40, 0};
        bool by1 = reaches(p1, at, cr, cm) && !yields(1, p1, at, two, cr, cm), by2 = reaches(p2, at, cr, cm) && !yields(2, p2, at, one, cr, cm);
        if (reaches(p1, at, cr, cm) || reaches(p2, at, cr, cm)) check(by1 != by2, "one maker for a car either reaches");
    }

    Sharers s;
    check(!s.is(4, 1000), "never seen: not a sharer");
    s.saw(4, 1000);
    check(s.is(4, 5000), "seen owning a person: a sharer");
    check(!s.is(4, 1000 + kForgetMs + 1), "forgotten after 10 s");
    s.saw(0, 1000);
    check(!s.is(0, 1000), "owner 0 (the server) is no sharer");
    s.forget(1000 + kForgetMs + 1);
    check(s.seen.empty(), "forget drops the old ones");

    std::printf("npcowner_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
