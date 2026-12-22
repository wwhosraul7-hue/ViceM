// serverui_test: serverui.h (the parts of the built-in interface a server turns off), no game.
#include "serverui.h"

#include <cstdio>
#include <map>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

static serverui::Off with(const std::map<std::string, std::string>& convars) {
    return serverui::read([&](const char* name) {
        auto f = convars.find(name);
        return f == convars.end() ? std::string() : f->second;
    });
}

int main() {
    using namespace serverui;
    check(says("off") == 0 && says("0") == 0 && says("false") == 0 && says("no") == 0 && says(" OFF ") == 0, "the words for off");
    check(says("on") == 1 && says("1") == 1 && says("true") == 1 && says("Yes") == 1, "the words for on");
    check(says("") == -1 && says("maybe") == -1, "nothing set, or an unknown word, says nothing");

    check(!with({}).any(), "a server that sets nothing turns nothing off");
    {
        Off o = with({{"vimp_builtin_ui", "off"}});
        bool all = true;
        for (bool p : o.part) all = all && p;
        check(all, "vimp_builtin_ui off turns every part off");
        check(o.list() == "name tags, player list, notices, chat, badge, weapon tags, player blips", "the list for the log");
    }
    {
        Off o = with({{"vimp_ui_chat", "off"}});
        check(o.part[kChat] && !o.part[kTags] && !o.part[kPlayers] && !o.part[kNotices] && !o.part[kBadge] &&
                  !o.part[kDrops],
              "one part's convar turns off that part only");
    }
    {
        Off o = with({{"vimp_builtin_ui", "off"}, {"vimp_ui_badge", "on"}});
        check(!o.part[kBadge] && o.part[kTags] && o.part[kChat], "a part's own convar wins over vimp_builtin_ui");
    }
    {
        Off o = with({{"vimp_builtin_ui", "on"}, {"vimp_ui_tags", "0"}});
        check(o.part[kTags] && !o.part[kChat], "and turns a part off while the rest is on");
    }
    check(!with({{"vimp_builtin_ui", "sometimes"}, {"vimp_ui_chat", "?"}}).any(), "unknown words turn nothing off");
    check(with({{"vimp_ui_tags", "off"}}) != with({}) && with({}) == with({{"vimp_builtin_ui", "on"}}), "comparing two states");
    // The server's resources (vimp_features): a part whose resource does not run is off, whatever the convars say.
    {
        Off o = with({{"vimp_features", "chat,playerblips"}});
        check(!o.part[kChat] && !o.part[kBlips] && o.part[kTags] && o.part[kPlayers], "only the parts whose resource runs are on");
        check(!o.part[kNotices] && !o.part[kBadge] && !o.part[kDrops], "parts with no resource stay on");
        check(o.list() == "name tags, player list", "the list for the log names what is off");
    }
    {
        Off o = with({{"vimp_features", "none"}});
        check(o.part[kChat] && o.part[kBlips] && o.part[kTags] && o.part[kPlayers] && !o.part[kBadge], "none: all four are off");
    }
    check(!with({{"vimp_features", ""}}).any(), "a server that does not say (older) leaves everything on");
    check(with({{"vimp_features", " Chat , PlayerNames "}}).part[kPlayers] && !with({{"vimp_features", " Chat , PlayerNames "}}).part[kTags],
          "spaces and capitals do not matter");
    check(with({{"vimp_features", "none"}, {"vimp_ui_chat", "on"}}).part[kChat], "a convar cannot bring back a part whose resource does not run");
    check(with({{"vimp_features", "chat"}, {"vimp_ui_chat", "off"}}).part[kChat], "a convar still hides a part whose resource runs");
    check(with({{"vimp_features", "chatty,playerlist2"}}).part[kChat], "only the exact name counts");
    for (int i = 0; i < kParts; ++i) check(convarOf(i)[0] && labelOf(i)[0], "every part has a convar and a label");
    check(!convarOf(kParts)[0] && !convarOf(-1)[0], "no name past the last part");

    std::printf(g_fail ? "%d FAILED\n" : "all ok\n", g_fail);
    return g_fail ? 1 : 0;
}
