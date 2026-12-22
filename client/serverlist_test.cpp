// serverlist_test: serverlist.h (the in-game server list as text), no game.
#include "serverlist.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using namespace serverlist;
    const std::string text =
        "saved\tHome\t127.0.0.1:7788\t1\tMy box\t2\t32\t3\t1\t0\t0\r\n"
        "public\tBig RP\t1.2.3.4:7788\t1\tBig RP\t40\t64\t80\t1\t1\t0\n"
        "public\tOfficial\t5.6.7.8:7788\t0\t\t0\t0\t0\t0\t0\t1\n"
        "public\tSmall\t9.9.9.9:7788\t1\tSmall\t1\t8\t20\t0\t0\t0\n"
        "garbage line\n"
        "public\tNo address\t\t1\n"
        "public\tOld vimp.exe\t4.4.4.4:7788\n";
    std::vector<Server> v = parse(text);
    check(v.size() == 5, "five servers read, the garbage and the one with no address skipped");
    check(v[0].group == "saved" && v[0].label == "Home" && v[0].online && v[0].players == 2 && v[0].max == 32 && v[0].ping == 3,
          "a saved server's fields");
    check(v[1].locked && !v[1].official && v[1].same, "password and protocol flags");
    check(!v[4].online && v[4].players == 0 && v[4].addr == "4.4.4.4:7788", "missing fields of an older vimp.exe count as 0");

    check(title(v[0]) == "My box", "a server that answered shows its own name");
    check(title(v[2]) == "Official", "one that did not shows its label");
    check(value(v[0]) == "2/32 · 3 ms", "players and ping");
    check(value(v[1]) == "40/64 · 80 ms · password", "a password says so");
    check(value(v[3]) == "1/8 · 20 ms · other version", "another protocol says so");
    check(value(v[2]) == "offline", "no answer is offline");

    order(v);
    check(v[0].label == "Home", "saved servers first");
    check(v[1].label == "Official", "then the official ones");
    check(v[2].label == "Big RP" && v[3].label == "Small", "then the ones that answer, fullest first");
    check(v[4].label == "Old vimp.exe", "the ones that do not answer last");

    check(quoteArg(L"C:\\Program Files\\VI-MP\\vimp.exe") == L"\"C:\\Program Files\\VI-MP\\vimp.exe\"", "a path is quoted");
    check(quoteArg(L"a\"b") == L"\"a\\\"b\"", "a quote is escaped");
    check(quoteArg(L"C:\\dir\\") == L"\"C:\\dir\\\\\"", "a trailing backslash is doubled");
    check(playCommand(L"C:\\v\\vimp.exe", L"1.2.3.4:7788", L"C:\\Vodka\\vodka.exe", 42) ==
              L"\"C:\\v\\vimp.exe\" play \"1.2.3.4:7788\" --larp \"C:\\Vodka\\vodka.exe\" --after-pid 42",
          "the command that starts the game on a server");
    check(listCommand(L"C:\\v\\vimp.exe") == L"\"C:\\v\\vimp.exe\" servers --public --tsv", "the command that lists them");

    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
