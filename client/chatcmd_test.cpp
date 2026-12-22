// chatcmd_test: chatcmd.h (the chat's commands: words, coordinates, clock times, players, the server's list,
// where a line goes, Tab), no game.
#include "chatcmd.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using namespace chatcmd;
    check(word("/Help me") == "help" && word("/help") == "help" && word("hello") == "" && word("/") == "", "the command word");
    check(rest("/me waves  hi") == "waves  hi" && rest("/help") == "" && rest("/x   ") == "", "what follows it");
    {
        int h = -1, m = -1;
        check(clock("14", h, m) && h == 14 && m == 0, "an hour");
        check(clock("7:05", h, m) && h == 7 && m == 5, "an hour and minutes");
        check(clock("Night", h, m) && h == 0 && clock("atardecer", h, m) && h == 19, "named times");
        check(!clock("24", h, m) && !clock("12:60", h, m) && !clock("x", h, m) && !clock("", h, m), "not a time");
    }
    {
        ServerChat none = serverChat(R"({"resources":[],"server":"VI:MP 0.2.8","version":0})");
        check(!none.listed, "an older server lists nothing");
        ServerChat s = serverChat(R"({"server":"VI:MP 0.2.9","version":0,"vimpChat":{"commands":["passive","pvp","team","kick","Car"]}})");
        check(s.listed && s.commands.size() == 5 && s.commands[4] == "car", "the server's commands");
        ServerChat no = serverChat(R"({"vimpChat":{"commands":[],"tp":false}})");
        check(no.listed && no.commands.empty(), "none (an older server's \"tp\" is left aside)");

        check(route("help", none) == RUN_HERE && route("players", none) == RUN_HERE, "ours run here");
        check(route("tp", none) == TO_SERVER && route("tp", s) == UNKNOWN, "/tp is no longer ours: the server's (admin), if it has one");
        check(route("passive", none) == TO_SERVER && route("whatever", none) == TO_SERVER, "an older server gets the rest, as before");
        check(route("me", s) == TO_SERVER, "/me goes out as a line");
        check(route("passive", s) == TO_SERVER && route("car", s) == TO_SERVER, "the server's go to it");
        check(route("nope", s) == UNKNOWN, "a server that lists its commands: an unknown one stays here");
        ServerChat fallback = serverChat(R"({"vimpChat":{"commandFallback": true, "commands":["test"]}})");
        check(fallback.fallback && route("nope", fallback) == TO_FALLBACK, "unknown chat uses the private route only when advertised");
        check(route("test", fallback) == TO_SERVER && route("me", fallback) == TO_SERVER && route("help", fallback) == RUN_HERE,
              "the capability does not change local commands, ordinary actions or registered commands");
        check(!serverChat(R"({"vimpChat":{"commandFallback":false}})").fallback, "false does not request private fallback");
        check(!serverChat(R"({"vimpChat":{"commandFallback":"true"}})").fallback, "the capability must be a JSON boolean");
        auto request = fallbackRequest("/miss");
        check(request[0] == 28 && request[1] == 0 &&
              std::string(request.begin() + 2, request.end()) == "__vimp_internal:chatFallback/miss", "reliable private request bytes");
        ServerChat own = s;
        own.commands.push_back("time");
        check(route("time", own) == TO_SERVER, "a server command with our name wins");

        std::vector<Match> m = matches("p", s, false);
        bool players = false, passive = false, pvp = false;
        for (auto& x : m) {
            players = players || (x.name == "players" && !x.server);
            passive = passive || (x.name == "passive" && x.server);
            pvp = pvp || x.name == "pvp";
        }
        check(players && passive && pvp && m.size() == 5, "the commands that start with p: ours and the server's");
        check(matches("car", s, false).size() == 1 && matches("car", s, false)[0].server, "the server's /car, not our test one");
        check(matches("cle", none, false).size() == 1 && matches("cle", none, true).size() == 2, "test commands only when asked");
        check(complete("/pl", matches("pl", s, false)) == "/players ", "Tab: the one that fits");
        check(complete("/p", matches("p", s, false)) == "/p", "Tab: nothing in common past what is typed");
        check(complete("/pa", matches("pa", s, false)) == "/passive ", "Tab: passive");
        std::vector<Match> two = {{"banlist", "", "", true}, {"ban", "", "", true}};
        check(complete("/b", two) == "/ban", "Tab: the start they share");
        check(complete("/time 3", matches("time", s, false)) == "/time 3", "Tab after the command does nothing");
    }
    check(meAction("/me waves") == "waves" && meAction("/ME  sits") == "sits" && meAction("/me") == "" &&
              meAction("/meet") == "" && meAction("hello") == "",
          "/me lines");
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
