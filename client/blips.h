// While the server runs its playerblips resource (serverui.h: vimp_features), every other player whose copy is
// here has a blip attached to that copy. When the server also opts into vimp_global_blips, far players get
// coordinate blips from the negotiated position stream. A coordinate blip is removed as soon as the nearby copy
// exists, so the two paths never draw duplicate markers.
//
// Neither kind of blip carries a name: this game names a blip only after one of its own players, and a copy is a
// ped, not a player of the game. The name tag over a nearby copy (ui.h) says who it is.
//
// Taken from vimp (gecko-vimp), https://github.com/Geckomacabre/vimp, commit c4a47fe,
// crates/vimp-asi/src/game.rs (`blip_entity`, `remove_blip`: BLIP_ADD_FOR_ENTITY with the style and arguments the
// game's scripts give an entity blip, REMOVE_BLIP by address), GPL-3.0-or-later, Copyright (c) the vimp contributors.
// Changed: written in C++ for VI:MP's client, run in the client itself instead of a resource, every call guarded.
//
// Included by vimp.cpp inside its namespace, after combatsync.h. Log lines start "blips:".
#pragma once

namespace pblips {

constexpr Hash kStyleBuddy = 0x811F9939;   // joaat "blip_style_buddy"
constexpr Hash kEntityBlip = 0xEA2BE367;   // the modifier the game's scripts give with an entity blip
constexpr uint64_t kAddForEntity = 0x2591839EDC08B3D0ull, kDoesBlipExist = 0xBF7F4C4E327D05E8ull;
constexpr uint64_t kAddForCoords = 0x09692FFDAAB262ACull, kSetBlipCoords = 0x1DC2B631B0098B0Aull;
constexpr uint64_t kRemoveBlip = 0xB8555AB50D3C3625ull;

int g_on = -1;      // -1 not checked, 0 off, 1 on
uint64_t g_next = 0;
uint32_t g_added = 0, g_failed = 0;
struct CoordBlip {
    int handle = 0;
    Vector3 pos{};
};
std::map<uint16_t, CoordBlip> g_coordBlips;
bool g_coordUnavailableLogged = false;
uint32_t g_coordAdded = 0, g_coordFailed = 0;

bool guardedAdd(Ped ped, int& out) {
    out = 0;
    __try {
        out = vh::invoke<int>(kAddForEntity, kStyleBuddy, ped, kEntityBlip, 0, Vector3{}, TRUE);  // BLIP_ADD_FOR_ENTITY
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedExists(int blip, bool& out) {
    out = false;
    __try {
        out = vh::invoke<BOOL>(kDoesBlipExist, blip) != 0;  // DOES_BLIP_EXIST
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedAddCoords(Vector3 pos, int& out) {
    out = 0;
    __try {
        out = MAP::BLIP_ADD_FOR_COORDS(kStyleBuddy, pos);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedSetCoords(int blip, Vector3 pos, bool& out) {
    out = false;
    __try {
        out = HUD::SET_BLIP_COORDS(blip, pos) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void guardedRemove(int blip) {
    if (!blip) return;
    guardedRemoveBlip(blip);
}

void clearGlobal() {
    for (const auto& [id, blip] : g_coordBlips) guardedRemove(blip.handle);
    g_coordBlips.clear();
    g_globalBlipPositions.reset();
}

bool coordNativesAvailable() {
    return nativeExists(kAddForCoords) && nativeExists(kSetBlipCoords) && nativeExists(kDoesBlipExist)
        && nativeExists(kRemoveBlip);
}

bool liveRemote(uint16_t id) {
    auto it = g_remotes.find(id);
    return it != g_remotes.end() && it->second.kind == ENTITY_PLAYER && !it->second.left && it->second.spawned
        && !it->second.stale && ENTITY::DOES_ENTITY_EXIST(it->second.ped);
}

void globalStep(uint64_t now) {
    if (!g_srvGlobalBlips) {
        clearGlobal();
        return;
    }
    if (!coordNativesAvailable()) {
        clearGlobal();
        if (!g_coordUnavailableLogged) {
            ++g_globalBlipsErrors;
            logf("blips: global coordinate blips are unavailable in this game build");
            g_coordUnavailableLogged = true;
        }
        return;
    }
    g_globalBlipPositions.expire(now);
    const auto outsideRange = g_globalBlipPositions.outsideRange(liveRemote);
    std::set<uint16_t> keep;
    for (const auto& p : outsideRange) {
        if (p.id == g_myId) continue;
        keep.insert(p.id);
        const Vector3 pos{p.x, p.y, p.z};
        auto it = g_coordBlips.find(p.id);
        if (it == g_coordBlips.end()) {
            int handle = 0;
            if (guardedAddCoords(pos, handle) && handle) {
                g_coordBlips.emplace(p.id, CoordBlip{handle, pos});
                if (++g_coordAdded <= 8 || (g_coordAdded & (g_coordAdded - 1)) == 0)
                    logf("blips: far player %u: coordinate blip %d (%u so far)", p.id, handle, g_coordAdded);
            } else {
                ++g_globalBlipsErrors;
                if (++g_coordFailed <= 8 || (g_coordFailed & (g_coordFailed - 1)) == 0)
                    logf("blips: far player %u: the game made no coordinate blip (%u so far)", p.id, g_coordFailed);
            }
            continue;
        }
        bool exists = false;
        if (!guardedExists(it->second.handle, exists) || !exists) {
            guardedRemove(it->second.handle);
            g_coordBlips.erase(it);
            continue;
        }
        if (pos.x == it->second.pos.x && pos.y == it->second.pos.y && pos.z == it->second.pos.z) continue;
        bool moved = false;
        if (!guardedSetCoords(it->second.handle, pos, moved) || !moved) {
            ++g_globalBlipsErrors;
            guardedRemove(it->second.handle);
            g_coordBlips.erase(it);
            continue;
        }
        it->second.pos = pos;
    }
    for (auto it = g_coordBlips.begin(); it != g_coordBlips.end();) {
        if (keep.find(it->first) == keep.end()) {
            guardedRemove(it->second.handle);
            it = g_coordBlips.erase(it);
        } else {
            ++it;
        }
    }
}

// The server's word (its playerblips resource, or setr vimp_ui_blips off), checked at every step: it may start or
// stop the resource while we play. With it off every blip goes.
bool on() {
    const bool want = !g_srvUi.part[serverui::kBlips] && nativeExists(kAddForEntity);
    if (g_on == (want ? 1 : 0)) return want;
    g_on = want ? 1 : 0;
    if (want) {
        logf("blips: on (the server runs playerblips): every other player's copy has a blip on the minimap and the map");
    } else {
        logf("blips: off (%s)", g_srvUi.part[serverui::kBlips] ? "the server does not run playerblips" : "BLIP_ADD_FOR_ENTITY is not in this game");
        for (auto& [id, rm] : g_remotes)
            if (rm.blip) dropBlip(rm);
        clearGlobal();
    }
    return want;
}

// Twice a second: a blip on every player copy that has none, and none left on a copy that is gone.
void step(uint64_t now) {
    if (now < g_next) return;
    g_next = now + 500;
    if (g_globalBlipsLogAt == 0) g_globalBlipsLogAt = now;
    if (now >= g_globalBlipsLogAt && now - g_globalBlipsLogAt >= 60'000) {
        if (g_globalBlipsSent || g_globalBlipsReceived || g_globalBlipsApplied || g_globalBlipsErrors) {
            logf("blips: global summary: sent %u, received %u, applied %u, errors %u", g_globalBlipsSent,
                 g_globalBlipsReceived, g_globalBlipsApplied, g_globalBlipsErrors);
        }
        g_globalBlipsSent = g_globalBlipsReceived = g_globalBlipsApplied = g_globalBlipsErrors = 0;
        g_globalBlipsLogAt = now;
    }
    if (!on()) return;
    globalStep(now);
    for (auto& [id, rm] : g_remotes) {
        if (id == kMirrorId || rm.kind != ENTITY_PLAYER) continue;
        bool alive = !rm.left && rm.spawned && !rm.stale && ENTITY::DOES_ENTITY_EXIST(rm.ped);
        if (rm.blip && (!alive || rm.blipPed != rm.ped)) dropBlip(rm);
        if (rm.blip) {
            bool exists = false;
            if (guardedExists(rm.blip, exists) && !exists) dropBlip(rm);  // the game took it away: made again
        }
        if (!alive || rm.blip) continue;
        int b = 0;
        if (guardedAdd(rm.ped, b) && b) {
            rm.blip = b;
            rm.blipPed = rm.ped;
            if (++g_added <= 8 || (g_added & (g_added - 1)) == 0)
                logf("blips: player %u (%s): blip %d on its copy (%u so far)", id, rm.name.c_str(), b, g_added);
        } else if (++g_failed <= 8 || (g_failed & (g_failed - 1)) == 0) {
            logf("blips: player %u (%s): the game made no blip (%u so far)", id, rm.name.c_str(), g_failed);
        }
    }
}

}  // namespace pblips
