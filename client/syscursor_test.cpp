// syscursor_test: Windows' cursor lent to a page and given back (syscursor.h), with a user32 of the test's own.
#include "syscursor.h"

#include <cstdio>
#include <thread>

using syscursor::Api;
using syscursor::Hold;

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

static const HCURSOR kArrow = reinterpret_cast<HCURSOR>(1), kHand = reinterpret_cast<HCURSOR>(2);
static const RECT kScreen{0, 0, 2560, 1440}, kPin{1280, 720, 1281, 721};

static struct User32 {
    HCURSOR cursor = kArrow;
    int count = 0, moves = 0;
    RECT clip = kScreen;
} u;
static HCURSOR WINAPI setCursor(HCURSOR c) {
    const HCURSOR before = u.cursor;
    u.cursor = c;
    return before;
}
static HCURSOR WINAPI getCursor() { return u.cursor; }
static int WINAPI showCursor(BOOL show) { return u.count += show ? 1 : -1; }
static BOOL WINAPI setCursorPos(int, int) { return ++u.moves, TRUE; }
static BOOL WINAPI clipCursor(const RECT* r) { return u.clip = r ? *r : kScreen, TRUE; }
static BOOL WINAPI getClipCursor(LPRECT r) { return *r = u.clip, TRUE; }
static const Api api{setCursor, getCursor, showCursor, setCursorPos, clipCursor, getClipCursor};

static bool visible() { return u.cursor && u.count >= 0; }
static bool same(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != 0; }

int main() {
    {
        // VODKA: no cursor, clipped to one pixel in the middle.
        u = {nullptr, 0, 0, kPin};
        Hold h;
        check(h.enter(api, kArrow, kScreen, nullptr), "a pinned cursor was hidden");
        check(h.held() && u.cursor == kArrow && visible() && same(u.clip, kScreen), "the page has it: the arrow, free");
        check(h.setCursor(api, nullptr) == nullptr && u.cursor == kArrow, "the game's hiding is kept back");
        check(h.setCursorPos(api, 5, 5) && u.moves == 0, "the game does not move it");
        check(h.clipCursor(api, &kPin) && same(u.clip, kScreen), "nor pins it");
        u.cursor = nullptr;  // hidden past us
        h.refresh(api);
        check(u.cursor == kArrow, "a mouse move shows the arrow again");
        h.leave(api, true);
        check(!h.held() && !u.cursor && u.count == 0 && same(u.clip, kPin), "the game has it as it was");
        check(h.setCursor(api, kHand) == nullptr && u.cursor == kHand && h.setCursorPos(api, 1, 1) && u.moves == 1,
              "with no page the game's calls go through");
    }
    {
        // A game that hides it with ShowCursor, and loops until it is so.
        u = {kArrow, -2, 0, kScreen};
        Hold h;
        check(h.enter(api, kArrow, kScreen, nullptr) && visible() && u.count == 0, "ShowCursor's count is raised to 0");
        int n = 0;
        while (h.showCursor(api, TRUE) < 0 && n < 10) ++n;
        check(n == 1 && u.count == 0, "the game's own loop to show it ends, seeing its own count");
        while (h.showCursor(api, FALSE) >= 0 && n < 20) ++n;
        check(n < 20 && u.count == 0 && visible(), "and the one to hide it, with the cursor still there");
        h.leave(api, true);
        check(u.count == -1, "the count the game left");
    }
    {
        // A menu: the cursor is shown.
        u = {kHand, 0, 0, kScreen};
        Hold h;
        check(!h.enter(api, kArrow, kScreen, &kScreen) && u.count == 0, "a cursor the game shows stays where it is");
        check(h.clipCursor(api, &kPin) && h.clipCursor(api, nullptr), "pinned and let go meanwhile");
        h.leave(api, true);
        check(u.cursor == kHand && u.count == 0 && same(u.clip, kScreen), "nothing is pinned after");
    }
    {
        // Alt+Tab with the page open: another program's clip is not touched.
        u = {nullptr, 0, 0, kPin};
        Hold h;
        h.enter(api, kArrow, kScreen, nullptr);
        const RECT other{10, 10, 500, 500};
        u.clip = other;
        h.leave(api, false);
        check(same(u.clip, other) && !u.cursor, "the clip of the program in front stays");
    }
    {
        // The other threads of the game have cursors of their own; the unloading thread can end it too.
        u = {nullptr, 0, 0, kPin};
        Hold h;
        h.enter(api, kArrow, kScreen, nullptr);
        std::thread([&] {
            h.setCursor(api, kHand);
            check(u.cursor == kHand, "another thread's SetCursor is its own");
            u.cursor = kArrow;
            h.leave(api, true);
        }).join();
        check(!h.held() && same(u.clip, kPin), "let go from another thread: the clip is back");
    }
    std::printf("syscursor_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
