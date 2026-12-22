// Whose game makes the people (npcsync.h) and the cars (trafficsync.h) where two players' areas meet, with no game:
// npcowner_test.exe checks it.
//
// Each game makes its own people around its player, and on the same save two games make much the same ones. Shared
// as they were, each game showed its own people and the other's copies of theirs: everyone twice (22 people within
// 150 m became 42 when a second player came near, 2026-12-16). So one game makes the people of a place: of the players
// who share people, the one with the lowest id whose keep range (npc_radius + kMargin, how far a game keeps sharing
// its people) reaches the place. Every other game there removes its own people from it, shares none of them, and
// shows that player's copies instead: also a game whose own range does not reach the place (its people further off
// are its own, not shared, and would stand beside the copies). A place only we reach is ours, and the game fills it
// as usual.
// Who shares is told by the people themselves: a player owns a shared person (ENTITY_PED) within kForgetMs, so an
// older game that shares nothing is never yielded to.
#pragma once
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace npcowner {

constexpr float kMargin = 20.0f;      // npcsync keeps sharing a person up to npc_radius + 20 m from its player
constexpr uint64_t kForgetMs = 10000;

struct Sharer {
    uint16_t id = 0;
    float pos[3] = {};
};

inline bool reaches(const float from[3], const float at[3], float radius, float margin = kMargin) {
    const float keep = radius + margin;
    float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    return dx * dx + dy * dy + dz * dz <= keep * keep;
}

// Whether the people at `at` are another game's to make: a sharer keeps people there, and it has a lower id than
// `me` or our own keep range (from `mine`, where we are) does not reach the place. margin: how far past `radius` a
// game keeps sharing (20 m for people, 25 m for cars).
inline bool yields(int me, const float mine[3], const float at[3], const std::vector<Sharer>& others, float radius,
                   float margin = kMargin) {
    if (me < 0) return false;
    const bool ours = reaches(mine, at, radius, margin);
    for (const Sharer& s : others) {
        if (static_cast<int>(s.id) == me || !reaches(s.pos, at, radius, margin)) continue;
        if (!ours || static_cast<int>(s.id) < me) return true;
    }
    return false;
}

// Players seen owning a shared person lately.
struct Sharers {
    std::unordered_map<uint16_t, uint64_t> seen;
    void saw(uint16_t owner, uint64_t now) {
        if (owner) seen[owner] = now;
    }
    bool is(uint16_t id, uint64_t now) const {
        auto it = seen.find(id);
        return it != seen.end() && now - it->second <= kForgetMs;
    }
    void forget(uint64_t now) {
        for (auto it = seen.begin(); it != seen.end();)
            it = now - it->second > kForgetMs ? seen.erase(it) : std::next(it);
    }
};

}  // namespace npcowner
