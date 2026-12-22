// roster_test: roster.h (the server's list of every player, and the player list made of it and the players in
// range), no game.
#include <windows.h>  // first, as in vimp.cpp: its empty near and far macros must not touch roster.h

#include "roster.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

// Ids as plain ints in the cases below (a brace list of uint16_t pairs warns at /W4).
static std::map<uint16_t, std::string> names(const std::vector<std::pair<int, std::string>>& list) {
    std::map<uint16_t, std::string> m;
    for (auto& [id, name] : list) m[static_cast<uint16_t>(id)] = name;
    return m;
}

static std::vector<uint8_t> players(const std::vector<std::pair<int, std::string>>& list) {
    std::vector<uint8_t> b{static_cast<uint8_t>(list.size()), static_cast<uint8_t>(list.size() >> 8)};
    for (auto& [id, name] : list) {
        b.push_back(static_cast<uint8_t>(id));
        b.push_back(static_cast<uint8_t>(id >> 8));
        b.push_back(static_cast<uint8_t>(name.size()));
        b.push_back(static_cast<uint8_t>(name.size() >> 8));
        b.insert(b.end(), name.begin(), name.end());
    }
    return b;
}

int main() {
    using namespace roster;
    {
        std::map<uint16_t, std::string> all;
        // As the server writes it (proto/src/blob.rs, players_round_trip_and_layout).
        std::vector<uint8_t> b = players({{1, "Ana"}, {7, "Lucía"}});
        check(b.size() == 2 + 7 + 4 + 6 && b[0] == 2 && b[2] == 1 && b[4] == 3 && b[6] == 'A', "the layout");
        check(parse(b, all) && all.size() == 2 && all[1] == "Ana" && all[7] == "Lucía", "read back");
        b.pop_back();
        check(!parse(b, all) && all.size() == 2, "cut short: refused, the list kept");
        check(!parse({1}, all) && all.size() == 2, "no count: refused");
        check(parse(players({}), all) && all.empty(), "an empty server (cannot happen: we are in it)");
    }
    {
        // We are 1. Beto (2) is 40 m away, Carla (3) is in range with no copy yet, Dani (4) and ana (5) are far.
        std::map<uint16_t, std::string> all = names({{1, "Me"}, {2, "Beto"}, {3, "Carla"}, {4, "Dani"}, {5, "ana"}});
        std::vector<Entry> seen{{3, "", -1, false}, {2, "Beto", 40.0f, false}};
        std::vector<Entry> l = merge(seen, all, 1);
        check(l.size() == 4, "everyone but us");
        check(l[0].id == 2 && l[0].inRange && l[0].dist == 40.0f, "the nearest first");
        check(l[1].id == 3 && l[1].inRange && l[1].name == "Carla", "in range with no copy yet, its name from the list");
        check(l[2].id == 5 && !l[2].inRange && l[2].dist < 0, "then the far ones by name, case aside: ana");
        check(l[3].id == 4 && !l[3].inRange, "and Dani");
    }
    {
        // An older server (no list): only the players in range, as before; one with no name shows its id.
        std::vector<Entry> seen{{9, "", -1, false}, {2, "Beto", 120.0f, false}, {6, "Eva", 15.5f, false}};
        std::vector<Entry> l = merge(seen, {}, 1);
        check(l.size() == 3 && l[0].id == 6 && l[1].id == 2 && l[2].name == "#9", "the players in range, nearest first");
    }
    {
        // The list came before the newcomer's entity, or the entity before the list: each player once.
        std::map<uint16_t, std::string> all = names({{1, "Me"}, {2, "Beto"}});
        std::vector<Entry> seen{{2, "Beto", 10.0f, false}, {8, "Fede", 30.0f, false}};
        std::vector<Entry> l = merge(seen, all, 1);
        check(l.size() == 2 && l[0].id == 2 && l[1].id == 8 && l[1].inRange, "a player in range not yet in the list stays");
    }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
