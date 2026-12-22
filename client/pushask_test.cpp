// pushask_test: when pushing a vehicle no one drives asks the server for it (pushask.h), no game.
#include <cstdio>
#include "pushask.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            ++g_failed;                                                \
            std::printf("FAILED line %d: %s\n", __LINE__, #c);         \
        }                                                              \
    } while (0)

using namespace pushask;

static In touching(float dist = 2.f) {
    In in;
    in.serverTakes = true;
    in.dist = dist;
    in.touching = true;
    return in;
}

int main() {
    Params k;
    {  // Touched, no one drives it, someone else's: asked for, then not again within a second.
        Asker a;
        CHECK(a.step(k, 7, touching(), 1000));
        CHECK(!a.step(k, 7, touching(), 1500));
        CHECK(a.step(k, 7, touching(), 2000));
        CHECK(a.step(k, 8, touching(), 2000));  // another vehicle: its own clock
        CHECK(a.asks == 3);
    }
    {  // What stops an ask.
        Asker a;
        In in = touching();
        in.serverTakes = false;  // an older server
        CHECK(!a.step(k, 7, in, 1000));
        in = touching();
        in.ours = true;
        CHECK(!a.step(k, 7, in, 1000));
        in = touching();
        in.driven = true;
        CHECK(!a.step(k, 7, in, 1000));
        in = touching();
        in.weSit = true;
        CHECK(!a.step(k, 7, in, 1000));
        in = touching(10.5f);  // too far to be read
        CHECK(!a.step(k, 7, in, 1000));
        CHECK(!worthTouch(k, in));
        in = touching();
        in.touching = false;
        CHECK(!a.step(k, 7, in, 1000));
        CHECK(worthTouch(k, in));  // near enough: the touch is read
        CHECK(!a.step(k, 0, touching(), 1000));  // a vehicle without an id
        CHECK(a.asks == 0 && a.lastAsk.empty());
    }
    {  // Old entries go.
        Asker a;
        a.step(k, 7, touching(), 1000);
        a.step(k, 8, touching(), 9000);
        a.forget(11000);
        CHECK(a.lastAsk.size() == 1 && a.lastAsk.count(8));
    }
    std::printf("pushask_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
