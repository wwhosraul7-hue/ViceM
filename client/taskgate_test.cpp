// taskgate_test: which copies are given no new order (taskgate.h), no game.
#include <cstdio>

#include "taskgate.h"

namespace {
int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}
}  // namespace

int main() {
    using namespace taskgate;
    check(block([](Cond) { return kNo; }) == nullptr, "a healthy standing ped is given orders");
    for (int c = 0; c < kConds; ++c) {
        bool only = block([c](Cond q) { return q == c ? kYes : kNo; }) != nullptr;
        check(only, "each condition blocks on its own");
        int calls = 0;
        block([&](Cond q) { ++calls; return q == c ? kYes : kNo; });
        check(calls == c + 1, "the checks stop at the first that blocks");
    }
    check(block([](Cond) { return kUnreadable; }) != nullptr, "an unreadable answer blocks");
    check(block([](Cond q) { return q == FALLING ? kYes : kNo; }, true) == nullptr, "fall_ok: a fall does not block");
    check(block([](Cond q) { return q == RAGDOLL ? kYes : kNo; }, true) != nullptr, "fall_ok: a ragdoll still does");
    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
