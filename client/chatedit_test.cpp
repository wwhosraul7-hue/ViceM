// chatedit_test: chatedit.h (the chat's entry line: cursor, selection, words, paste, history), no game.
#include "chatedit.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using namespace chatedit;
    {
        Line l;
        l.insert("hola", 150);
        l.left(false, false);
        l.left(false, false);
        l.insert("XY", 150);
        check(l.text == "hoXYla" && l.cur == 4, "typing in the middle, where the cursor is");
        l.home(false);
        l.del(false);
        check(l.text == "oXYla" && l.cur == 0, "Home, then Delete takes the first character");
        l.end(false);
        l.backspace(false);
        check(l.text == "oXYl" && l.cur == 4, "End, then Backspace takes the last one");
    }
    {
        // "ñ" and "é" are two bytes: the cursor steps over whole characters.
        Line l;
        l.insert("año é", 150);
        check(count(l.text) == 5 && l.text.size() == 7, "characters, not bytes");
        l.left(false, false);
        check(l.cur == 5, "Left over a two-byte character");
        l.left(false, false);
        l.left(false, false);
        l.left(false, false);
        check(l.cur == 1, "and over another");
        l.backspace(false);
        check(l.text == "ño é" && l.cur == 0, "Backspace takes a whole character");
    }
    {
        Line l;
        l.insert("meet at the port", 150);
        l.left(false, true);
        check(l.cur == 12, "Ctrl+Left: to the start of the last word");
        l.left(false, true);
        check(l.cur == 8, "and to the one before");
        l.right(false, true);
        check(l.cur == 11, "Ctrl+Right: past the end of the word");
        l.end(false);
        l.backspace(true);
        check(l.text == "meet at the " && l.cur == 12, "Ctrl+Backspace takes the word before");
        l.home(false);
        l.del(true);
        check(l.text == " at the ", "Ctrl+Delete takes the word after");
    }
    {
        Line l;
        l.insert("one two three", 150);
        l.left(true, true);
        check(l.hasSel() && l.selected() == "three", "Shift+Ctrl+Left selects a word");
        l.insert("four", 150);
        check(l.text == "one two four" && !l.hasSel(), "typing replaces the selection");
        l.selectAll();
        check(l.selected() == "one two four", "Ctrl+A selects everything");
        l.left(false, false);
        check(!l.hasSel() && l.cur == 0, "Left over a selection goes to its start");
        l.right(true, false);
        l.right(true, false);
        l.left(true, false);
        check(l.selected() == "o", "Shift+Right twice, Shift+Left once: one character");
        l.backspace(false);
        check(l.text == "ne two four" && l.cur == 0, "Backspace takes the selection only");
        l.end(true);
        l.home(true);
        check(!l.hasSel(), "a selection back to where it began is none");
    }
    {
        Line l;
        l.insert("abc", 5);
        size_t n = l.insert("defgh", 5);
        check(n == 2 && l.text == "abcde", "a paste stops at the limit");
        l.selectAll();
        l.insert("x\r\ny\tz\x01", 150);
        check(l.text == "x y z", "pasted lines become one, control characters go");
        check(clean("ab\xC3") == "ab", "a character cut in two at the end goes");
        check(clean("\xE2\x82\xAC!") == "\xE2\x82\xAC!", "a whole three-byte character stays");
    }
    {
        Line l;
        History h;
        h.push("first");
        h.push("second");
        h.push("second");
        check(h.items.size() == 2, "the same line twice in a row is kept once");
        l.insert("draft", 150);
        check(h.up(l) && l.text == "second", "Up: the last line sent");
        check(h.up(l) && l.text == "first", "Up again: the one before");
        check(!h.up(l) && l.text == "first", "no further than the first");
        check(h.down(l) && l.text == "second", "Down: forward");
        check(h.down(l) && l.text == "draft" && l.cur == 5, "past the newest, the line being written comes back");
        check(!h.down(l), "and Down does nothing more");
        History small;
        small.max = 2;
        small.push("a");
        small.push("b");
        small.push("c");
        check(small.items.size() == 2 && small.items[0] == "b", "the oldest go past the limit");
    }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
