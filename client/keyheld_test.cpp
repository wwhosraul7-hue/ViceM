#include <cstdio>

#include "keyheld.h"

static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using keyheld::down;
    using keyheld::steady;
    bool stale = false;
    check(!down(false, true, stale) && !stale, "nothing held: nothing");
    check(down(true, true, stale), "pressed in the game: down");
    check(!down(false, true, stale), "released: up");

    check(!down(true, false, stale) && stale, "pressed while the chat has the keyboard: not down");
    check(!down(true, true, stale), "still held after the chat closed: not a new press");
    check(!down(false, true, stale) && !stale, "released: forgotten");
    check(down(true, true, stale), "pressed again in the game: down");

    check(!down(true, false, stale), "held when the console opens: up");
    check(!down(true, true, stale), "still held when it closes: stays up");
    check(!down(false, false, stale) && stale, "released while away: not known, ViceHook shows every key up then");
    check(!down(false, true, stale) && down(true, true, stale), "back in the game, released, pressed: down");

    check(!down(false, false, stale), "a page has the keyboard: every key reads up");
    check(!down(true, true, stale), "the Escape that closed it still held: not a new press");
    check(!down(false, true, stale) && !stale, "released: forgotten");
    check(down(true, true, stale), "pressed again: down");

    bool was = false;
    check(!steady(true, was), "keyboard back: not yet, the game's block lasts one more frame");
    check(steady(true, was), "the frame after: back");
    check(!steady(false, was) && !steady(true, was), "taken for one frame: away one more");
    check(steady(true, was), "then back");

    std::printf(g_fail ? "%d FAILED\n" : "all ok\n", g_fail);
    return g_fail ? 1 : 0;
}
