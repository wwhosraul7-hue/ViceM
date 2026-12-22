// screenproj.h without the game: g++ -std=c++20 -I client client/screenproj_test.cpp && ./a.out
#include "screenproj.h"

#include <cmath>
#include <cstdio>

static int g_bad = 0;
#define CHECK(x) \
    do { \
        if (x) std::printf("ok   %s\n", #x); \
        else { std::printf("FAIL %s\n", #x); ++g_bad; } \
    } while (0)

int main() {
    using namespace screenproj;
    {
        Health h;  // answers at once: trusted, also when it then says "not on screen"
        CHECK(judge(h, true, 0.5f, 0.5f, true) && h.state == kAnswers);
        CHECK(judge(h, false, -1.0f, -1.0f, true) && h.state == kAnswers);
        CHECK(!judge(h, true, 3.0f, 0.5f, true) && h.state == kAnswers);
    }
    {
        Health h;  // never answers while our projection sees the point: given up after the limit
        for (int i = 0; i < kMissLimit - 1; ++i) judge(h, false, -1.0f, -1.0f, true);
        CHECK(h.state == kUntested);
        CHECK(!judge(h, false, -1.0f, -1.0f, true) && h.state == kOff);
        CHECK(!judge(h, true, 0.5f, 0.5f, true) && h.state == kOff);
    }
    {
        Health h;  // points we are not sure of do not count against it
        for (int i = 0; i < kMissLimit * 3; ++i) judge(h, false, -1.0f, -1.0f, false);
        CHECK(h.state == kUntested && h.misses == 0);
        for (int i = 0; i < kMissLimit - 1; ++i) judge(h, false, -1.0f, -1.0f, true);
        CHECK(judge(h, true, 0.2f, 0.9f, true) && h.misses == 0 && h.state == kAnswers);
    }
    CHECK(!inPicture(std::nanf(""), 0.5f) && inPicture(0.0f, 1.0f) && !inPicture(0.5f, 1.01f));
    CHECK(wellInside(true, 0.5f, 0.5f) && !wellInside(true, 0.1f, 0.5f) && !wellInside(false, 0.5f, 0.5f));
    std::printf(g_bad ? "%d failed\n" : "all passed\n", g_bad);
    return g_bad ? 1 : 0;
}
