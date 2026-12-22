// roster.h: every player in the server, for the player list (ui.h). The list was built from the players in range
// only, so a friend 300 m away dropped out of it and came back with "left" and "is near" notices while they never
// left the server (2026-12-12). The server now sends the whole list (KIND_PLAYERS, the answer to our
// KIND_HELLO_PLAYERS) at once and at every join and leave; the players in range keep their distance and state, the
// others are listed as far. An older server never answers: the list has the players in range, as before.
//
// No game here (roster_test.exe): ui.h keeps the list and draws it, vimp.cpp sends the hello and hands over the blob.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace roster {

constexpr uint8_t KIND_HELLO_PLAYERS = 30, KIND_PLAYERS = 31;

// KIND_PLAYERS: u16 count, then per player u16 id, u16 length and the name (UTF-8). False, and `out` untouched, for a
// body cut short.
inline bool parse(const std::vector<uint8_t>& b, std::map<uint16_t, std::string>& out) {
    auto u16 = [&](size_t at) { return static_cast<uint16_t>(b[at] | (b[at + 1] << 8)); };
    if (b.size() < 2) return false;
    size_t n = u16(0), at = 2;
    std::map<uint16_t, std::string> got;
    for (size_t i = 0; i < n; ++i) {
        if (at + 4 > b.size()) return false;
        uint16_t id = u16(at);
        size_t len = u16(at + 2);
        at += 4;
        if (at + len > b.size()) return false;
        got[id] = std::string(reinterpret_cast<const char*>(b.data() + at), len);
        at += len;
    }
    out.swap(got);
    return true;
}

// One line of the list. `dist` < 0: no distance (its copy is not made yet, or it is far); `inRange`: the game knows
// it. (Not `near`/`far`: windows.h makes both words empty macros.)
struct Entry {
    uint16_t id = 0;
    std::string name;
    float dist = -1;
    bool inRange = false;
};

inline std::string lower(const std::string& s) {
    std::string out;
    for (char c : s) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The list: the players in range (`seen`, as the game knows them), then everyone else in `all` but ourselves (`me`)
// as far. A near one with no name yet takes its name from `all`. Nearest first, then the near ones with no distance,
// then the far ones by name.
inline std::vector<Entry> merge(std::vector<Entry> seen, const std::map<uint16_t, std::string>& all, int me) {
    for (Entry& e : seen) {
        e.inRange = true;
        auto f = all.find(e.id);
        if (e.name.empty() && f != all.end()) e.name = f->second;
        if (e.name.empty()) e.name = "#" + std::to_string(e.id);
    }
    std::vector<Entry> out = std::move(seen);
    for (auto& [id, name] : all) {
        if (static_cast<int>(id) == me) continue;
        bool listed = false;
        for (const Entry& e : out) listed = listed || e.id == id;
        if (listed) continue;
        Entry e;
        e.id = id;
        e.name = name.empty() ? "#" + std::to_string(id) : name;
        out.push_back(e);
    }
    auto rank = [](const Entry& e) { return e.inRange ? (e.dist >= 0 ? 0 : 1) : 2; };
    std::stable_sort(out.begin(), out.end(), [&](const Entry& a, const Entry& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (rank(a) == 0) return a.dist < b.dist;
        if (rank(a) == 2) {
            std::string la = lower(a.name), lb = lower(b.name);
            if (la != lb) return la < lb;
        }
        return a.id < b.id;
    });
    return out;
}

}  // namespace roster
