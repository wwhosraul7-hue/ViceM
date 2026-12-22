// look_test: where a player looks (look.h), no game.
#include "look.h"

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
    using namespace look;
    float pos[3] = {0, 0, 0};
    float north[3] = {0, 60, 1}, east[3] = {60, 0, 0}, west[3] = {-60, 0, 0}, south[3] = {0, -60, 0};
    check(canLook(pos, 0, north), "facing north, looks north");
    check(canLook(pos, 0, west), "facing north, looks west (90 deg): yes");
    check(canLook(pos, 0, east), "facing north, looks east (90 deg): yes");
    check(!canLook(pos, 0, south), "facing north, looks south: no");
    check(canLook(pos, 180, south), "facing south, looks south");
    check(canLook(pos, 90, west), "heading 90 faces west");
    float here[3] = {0.1f, 0.1f, 0};
    check(!canLook(pos, 0, here), "a spot on top of it: no");

    Sender s;
    uint64_t t = 1000;
    check(s.due(true, north, t), "a start goes at once");
    s.sent(true, north, t);
    float near[3] = {1, 60, 1};
    check(!s.due(true, near, t + 300), "1 m off: not again");
    float moved[3] = {3, 60, 1};
    check(!s.due(true, moved, t + 100), "moved but too soon");
    check(s.due(true, moved, t + 300), "moved 3 m after 300 ms: goes");
    check(s.due(true, near, t + 3000), "every 3 s besides");
    check(s.due(false, north, t + 10), "a stop at once");
    s.sent(false, north, t + 10);
    check(!s.due(false, north, t + 5000), "stopped: nothing more");

    bool on = false;
    float at[3] = {};
    check(read(write(true, north), on, at) && on && at[1] == 60, "write/read on");
    check(read(write(false, north), on, at) && !on, "write/read off");
    std::vector<uint8_t> shortOne = {1, 0, 0};
    check(!read(shortOne, on, at), "too short: refused");
    std::printf("look_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
