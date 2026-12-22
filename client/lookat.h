// look_sync (on by default): a player's copy turns its head where its player looks (look.h has the rules and the
// node; look_test.exe checks them). Ours: the camera's spot 60 m ahead (aimPoint), sent while on foot, not aiming
// and within 100 degrees of where we face. Theirs: SET_IK_TARGET on the copy's head every frame while it is on, and
// not while the copy aims, is in a vehicle or is dead (the aim and the seat turn the head their own way).
// The log ("look:"): the first start and stop of each player, and a failing SET_IK_TARGET.
#pragma once
#include "look.h"

namespace lookat {

struct Theirs {
    bool on = false;
    float at[3] = {};
    bool said = false;
};
std::unordered_map<uint16_t, Theirs> g_theirs;
look::Sender g_sent;
bool g_ikBroken = false;

bool headAt(Ped p, const float at[3]) {
    __try {
        PED::SET_IK_TARGET(p, look::kIkHead, Entity{}, -1, vec(at[0], at[1], at[2]), 0, -1, -1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void ours(Ped me, uint64_t now) {
    if (g_myId < 0) return;
    bool on = false;
    float at[3] = {};
    if (g_cfg.lookSync && ENTITY::DOES_ENTITY_EXIST(me) && !ENTITY::IS_ENTITY_DEAD(me) &&
        !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) && !PED::IS_PED_RAGDOLL(me) &&
        !vh::invoke<BOOL>(0xB41E31626C906982ull, vh::invoke<int>(0x26A8372BB81C7A4Full))) {  // IS_PLAYER_FREE_AIMING(GET_PLAYER_INDEX)
        aimPoint(at);
        Vector3 c = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        float pos[3] = {c.x, c.y, c.z};
        on = std::isfinite(at[0]) && look::canLook(pos, ENTITY::GET_ENTITY_HEADING(me), at);
    }
    if (g_sent.due(on, at, now)) {
        pushNode(static_cast<uint16_t>(g_myId), look::NODE_LOOK, look::write(on, at));
        g_sent.sent(on, at, now);
    }
}

void theirs() {
    for (auto it = g_theirs.begin(); it != g_theirs.end();) {
        auto r = g_remotes.find(it->first);
        if (r == g_remotes.end()) {
            it = g_theirs.erase(it);
            continue;
        }
        Remote& rm = r->second;
        Theirs& t = it->second;
        bool here = rm.kind == ENTITY_PLAYER && rm.spawned && !rm.stale && ENTITY::DOES_ENTITY_EXIST(rm.ped);
        if (g_cfg.lookSync && here && t.on && !rm.dead && !rm.vehNet && !rm.aiming && !g_ikBroken) {
            if (!headAt(rm.ped, t.at)) {
                g_ikBroken = true;
                logf("look: SET_IK_TARGET faulted (guarded): copies' heads are not turned");
            }
        }
        ++it;
    }
}

// Each frame.
void step(Ped me, uint64_t now) {
    ours(me, now);
    theirs();
}

// A LOOK node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != look::NODE_LOOK) return false;
    bool on = false;
    float at[3] = {};
    if (!look::read(d, on, at)) return true;
    Theirs& t = g_theirs[from];
    if (on != t.on && !t.said) {
        t.said = !on;  // the first start and the first stop of each player
        logf("look: player %u %s", from, on ? "looks where its camera points: its copy's head follows" : "looks ahead again");
    }
    t.on = on;
    if (on) std::memcpy(t.at, at, 12);
    return true;
}

// After WELCOME: ours goes again to the new server.
void hello() { g_sent = look::Sender{}; }

}  // namespace lookat
