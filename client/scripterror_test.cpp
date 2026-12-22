#include "scripterror.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

static void says(const char* what, const std::string& text, const std::string& message, const std::string& file, int line) {
    const scripterror::Info i = scripterror::parse(text);
    if (i.message == message && i.file == file && i.line == line) return;
    std::printf("FAIL: %s: \"%s\" in \"%s\" line %d\n", what, i.message.c_str(), i.file.c_str(), i.line);
    ++g_fail;
}

int main() {
    says("a Lua error", "hud/client/main.lua:12: boom\nstack traceback:\n\thud/client/main.lua:12: in function <hud/client/main.lua:10>",
         "boom", "hud/client/main.lua", 12);
    says("a Lua error with a colon in its text", "hud/main.lua:3: bad value: 4:5", "bad value: 4:5", "hud/main.lua", 3);
    says("a Lua error raised without its place", "no money\nstack traceback:\n\t[C]: in function 'error'\n\thud/main.lua:9: in function 'pay'",
         "no money", "hud/main.lua", 9);
    says("a Lua error from VI:MP's own Lua", "vimp/prelude.lua:95: bad\nstack traceback:\n\tvimp/prelude.lua:95: in function 'x'\n\tshop/a.lua:7: in function 'y'",
         "bad", "shop/a.lua", 7);
    says("a Lua syntax error", "hud/main.lua:2: syntax error near 'x'", "syntax error near 'x'", "hud/main.lua", 2);

    says("a JavaScript error", "TypeError: x is null\n    at pay (shop/client.js:8:15)\n    at shop/client.js:20:3", "TypeError: x is null",
         "shop/client.js", 8);
    says("a JavaScript error outside a function", "Error: boom\n    at shop/client.js:20:3", "Error: boom", "shop/client.js", 20);
    says("a JavaScript error under VI:MP's own script", "Error: boom\n    at guarded (vimp/js_api.js:437:14)\n    at Array.map (<anonymous>)\n    at shop/a.js:4:1",
         "Error: boom", "shop/a.js", 4);
    says("a JavaScript syntax error", "shop/client.js:5: SyntaxError: Unexpected token '}'", "SyntaxError: Unexpected token '}'", "shop/client.js", 5);
    says("a rejected promise", "unhandled promise rejection: Error: late\n    at later (shop/client.js:30:9)", "unhandled promise rejection: Error: late",
         "shop/client.js", 30);

    says("a C# error", "Shop tick: System.InvalidOperationException: empty\r\n   at Shop.Client.OnTick() in C:\\work\\Client.cs:line 42\r\n",
         "Shop tick: System.InvalidOperationException: empty", "C:\\work\\Client.cs", 42);
    says("a C# error without symbols", "System.Exception: empty\n   at Shop.Client.OnTick()", "System.Exception: empty", "", 0);

    says("a page's error", "Uncaught TypeError: a is not a function @ https://cfx-nui-hud/html/app.js:14\nTypeError: a is not a function\n    at https://cfx-nui-hud/html/app.js:14:3",
         "Uncaught TypeError: a is not a function", "hud/html/app.js", 14);
    says("a page's rejected promise", "unhandled rejection: Error: late\nError: late\n    at load (https://cfx-nui-hud/html/app.js?v=2:9:11)",
         "unhandled rejection: Error: late", "hud/html/app.js", 9);

    says("a text with numbers", "at 12:30: closed", "at 12:30: closed", "", 0);
    says("nothing", "", "", "", 0);
    says("only separators", ": : :1: \n:\nat :\nat ()", ": : :1: ", "", 0);

    check(scripterror::runtimeOf("lua", "shop/a.js") == "js" && scripterror::runtimeOf("lua", "C:\\work\\Client.cs") == "cs" &&
              scripterror::runtimeOf("lua", "shop/a.lua") == "lua" && scripterror::runtimeOf("nui", "shop/a.js") == "nui" &&
              scripterror::runtimeOf("lua", "") == "lua",
          "an error that came through Lua says whose it is");

    const scripterror::Info big = scripterror::parse("a/b.lua:1: " + std::string(9000, 'x'));
    check(big.message.size() == scripterror::kMaxMessage && big.stack.size() == scripterror::kMaxStack, "a long error is cut");
    check(scripterror::cut("ab\xc3\xa9", 3) == "ab", "a cut keeps whole letters");

    const std::string placed = scripterror::pack("hud", "lua", scripterror::parse("hud/a.lua:258: boom"), 3);
    check(placed.substr(0, 2) == "\x91\x87" && placed.find(std::string("\xda\x00\x04line\xce\x00\x00\x01\x02", 12)) != std::string::npos,
          "the event says the line");
    const std::string unplaced = scripterror::pack("hud", "lua", scripterror::parse("boom"), 1);
    check(unplaced.substr(0, 2) == "\x91\x85" && unplaced.find("line") == std::string::npos && unplaced.find("file") == std::string::npos,
          "the event leaves out a place it does not know");

    scripterror::Gate g;
    check(g.pass("a", 1000) == 1, "a first error is told");
    for (int i = 0; i < 600; ++i) check(g.pass("a", 1000 + i * 16) == 0, "the same one waits");
    check(g.pass("a", 11000) == 601, "it is told again with how many times it happened");
    check(!g.hidden("a"), "shown until a script hides it");
    g.hide("a", true);
    check(g.hidden("a") && !g.hidden("b"), "hidden alone");
    g.clear();
    int told = 0;
    for (int i = 0; i < 100; ++i) told += g.pass("e" + std::to_string(i), 50000) != 0;
    check(told == scripterror::Gate::kPerWindow, "a burst of different errors is limited");
    check(g.pass("later", 52000) == 1, "and goes on after it");
    for (int i = 0; i < 500; ++i) g.pass("m" + std::to_string(i), 60000 + i * 3000ull);
    check(g.pass("m499", 60000 + 499 * 3000ull) == 0 && g.pass("m0", 60000 + 600 * 3000ull) == 1, "old errors are forgotten");

    std::printf(g_fail ? "%d FAILED\n" : "scripterror: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
