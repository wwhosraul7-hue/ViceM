// What a player carries and does with their hands, in the game: every weapon they carry, shown on their copy's body
// (loadout_sync), what they do with a gadget (gadget_sync) and pointing (point_sync, point_key). The decisions and the
// nodes are gear.h's (see there for what each does, where it comes from and the nodes' layouts); this is the game side.
// All three are on by default; each one turns off in vimp.ini (=0) or in the settings.
//
// - The loadout is read from our ped's own inventory with weaponsync.h's reads, so it needs a build whose functions
//   match the dump; it is given to a copy with the inventory's own add, one
//   weapon every 200 ms, none put in its hand (the hand is weaponsync.h's). body_weapons=1 (with loadout_sync) then
//   shows the body attach points.
// - Gadgets: binoculars at the eyes go as aiming (vimp.cpp asks binocularsUp() beside IS_PLAYER_FREE_AIMING), so the
//   copy raises them with aim_sync. The flashlight's light and the rod's item state go in the GADGET node.
// - Pointing works offline too (our own character points); the others see it while we are connected.
//
// Included by vimp.cpp inside its namespace, after carry.h. Log lines start "gear:".
#pragma once

namespace gearsync {

// ---- guarded calls (no C++ objects in these frames: __try needs none) ----------------------------------------------
int callBoolPed(uint64_t h, Ped p) {  // 1 true, 0 false, -1 faulted
    __try {
        return vh::invoke<BOOL>(h, p) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool weaponObject(Ped p, Entity& out) {
    out = Entity{};
    __try {
        out = vh::invoke<Entity>(gear::kWeaponEntity, p, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int lightRead(Entity o) {
    __try {
        return vh::invoke<BOOL>(gear::kLightOn, o) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool lightWrite(Entity o, bool on) {
    __try {
        vh::invoke<void>(gear::kSetLight, o, on ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t itemState(Ped p) {
    __try {
        return vh::invoke<uint32_t>(gear::kItemState, p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int itemRunning(Ped p) {
    __try {
        return vh::invoke<BOOL>(gear::kItemRunning, p, FALSE) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool setItemState(Ped p, uint32_t state) {
    __try {
        vh::invoke<void>(gear::kSetItemState, p, static_cast<Hash>(state), gear::kItemBlend);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// GET_PED_WEAPON_GUID_AT_ATTACH_POINT (ped, out guid, point, which): read from the exe 2026-12-16, the handler takes an
// out pointer second (the native table types it int) and a bool last that picks one of the point's two slots. The
// mask of points that hold a weapon, for the log (gear: attach points ...): ours against a copy's.
bool guardedGuidAt(Ped p, int point, bool which, bool& has) {
    __try {
        alignas(16) uint8_t guid[32] = {};
        has = vh::invoke<BOOL>(0xA71ADD9A96D61DDEull, p, guid, point, which ? TRUE : FALSE) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool attachMask(Ped p, uint32_t& a, uint32_t& b) {
    a = b = 0;
    for (int i = 0; i < gear::kAttachPoints; ++i) {
        bool x = false, y = false;
        if (!guardedGuidAt(p, i, false, x) || !guardedGuidAt(p, i, true, y)) return false;
        if (x) a |= 1u << i;
        if (y) b |= 1u << i;
    }
    return true;
}
std::string maskText(uint32_t m) {
    std::string s;
    for (int i = 0; i < gear::kAttachPoints; ++i)
        if (m & (1u << i)) s += (s.empty() ? "" : ",") + std::to_string(i);
    return s.empty() ? "none" : s;
}

// Every 30 s, and when ours change: which attach points hold a weapon on us and on each player's copy, so a game shows
// whether a carried weapon is on the body here and missing on the copy (body_weapons).
void attachReport(Ped me, uint64_t now) {
    static uint64_t next = 0;
    static uint32_t lastA = ~0u, lastB = ~0u;
    static bool broken = false;
    static int lines = 0;
    if (broken || !g_cfg.bodyWeapons || lines >= 200) return;
    uint32_t a = 0, b = 0;
    static uint64_t readAt = 0;
    if (now - readAt < 1000) return;
    readAt = now;
    if (!attachMask(me, a, b)) {
        broken = true;
        logf("gear: GET_PED_WEAPON_GUID_AT_ATTACH_POINT failed (guarded): attach points not reported");
        return;
    }
    bool changed = a != lastA || b != lastB;
    if (!changed && now < next) return;
    next = now + 30000;
    lastA = a;
    lastB = b;
    ++lines;
    std::string theirs;
    for (auto& [id, rm] : g_remotes) {
        if (rm.kind != ENTITY_PLAYER || !rm.spawned || rm.stale || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        uint32_t ca = 0, cb = 0;
        if (!attachMask(rm.ped, ca, cb)) continue;
        theirs += "; " + rm.name + "'s copy " + maskText(ca) + " / " + maskText(cb);
    }
    logf("gear: attach points holding a weapon (slot 0 / slot 1): ours %s / %s%s", maskText(a).c_str(), maskText(b).c_str(),
         theirs.c_str());
}

bool showAttachPoint(Ped p, int point) {
    __try {
        vh::invoke<void>(0xA3F368F3981DE533ull, p, point, TRUE);  // _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool requestDict(Hash dict) {
    __try {
        vh::invoke<void>(gear::kRequestDict, dict);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool dictLoaded(Hash dict) {
    __try {
        return vh::invoke<BOOL>(gear::kDictLoaded, dict) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool playScripted(Ped p, uint8_t* block) {
    __try {
        vh::invoke<void>(gear::kPlayScripted, p, reinterpret_cast<Any>(block));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int playingAnim(Ped p, Hash dict, Hash clip) {
    __try {
        return vh::invoke<BOOL>(gear::kPlayingAnim, p, dict, clip, 1) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool stopAnim(Ped p, Hash dict, Hash clip) {
    __try {
        vh::invoke<void>(gear::kStopAnim, p, dict, clip, gear::kPointBlendOut);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// SET_IK_TARGET(ped, the right arm, no entity (the spot is the world's), bone -1, the spot, 0, blend in -1, blend
// out -1): the pointing arm reaches toward the spot, for this frame.
bool armAt(Ped p, float x, float y, float z) {
    __try {
        vh::invoke<void>(gear::kIkTarget, p, gear::kIkArmRight, Entity{}, -1, vec(x, y, z), 0, -1, -1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- state --------------------------------------------------------------------------------------------------------
struct Theirs {
    gear::Stow stow;
    gear::Copy gadget;
    bool haveGadget = false;
    gear::Pointing point;
    bool pointWanted = false, pointGaveUp = false;
    float pointAt[3] = {};
};
std::map<uint16_t, Theirs> g_theirs;

gear::Sender g_loadout;
gear::Use g_useSent;
bool g_useSentOnce = false;
uint64_t g_useReadAt = 0;
gear::PointSender g_pointSent;
gear::Pointing g_myPoint;
bool g_keyHeld = false;
int g_bodyOk = -1;            // _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY: -1 not looked up, 0 not in this game, 1 there
int g_gives = 0, g_giveRefused = 0, g_pointReplays = 0;
bool g_loadoutOffSaid = false, g_driftSaid = false, g_itemSaid = false, g_armFaultSaid = false;

bool loadoutOn() { return true; }
bool gadgetOn() { return true; }
bool pointOn() { return g_cfg.pointKey; }

// ---- the loadout --------------------------------------------------------------------------------------------------
// Our weapons: every item of our inventory this game defines as a weapon (not fists). false: not readable.
bool readCarried(Ped me, std::vector<uint32_t>& out) {
    out.clear();
    if (!wsync::on()) return false;
    uint64_t inv = wsync::inventoryOf(pedId(me));
    if (!inv) return false;
    return wsync::eachItem(inv, [&](uint64_t, uint32_t h) {
        if (arm::normalize(h) && wsync::weaponExists(h)) out.push_back(h);
        return true;
    });
}

std::string hashes(const std::vector<uint32_t>& w) {
    std::string s;
    char b[16];
    for (uint32_t h : w) {
        std::snprintf(b, sizeof b, "%s0x%08X", s.empty() ? "" : " ", h);
        s += b;
    }
    return s.empty() ? "none" : s;
}

void loadoutOurs(Ped me, uint64_t now, bool connected) {
    if (!connected || !g_loadout.due(now)) return;
    std::vector<uint32_t> w;
    bool ok = readCarried(me, w);
    if (!ok && !g_loadoutOffSaid) {
        g_loadoutOffSaid = true;
        logf("gear: our weapons cannot be read (this build's inventory is not the dump's): no LOADOUT sent");
    }
    if (!g_loadout.read(now, ok ? &w : nullptr)) return;
    pushNode(static_cast<uint16_t>(g_myId), gear::NODE_LOADOUT, gear::writeLoadout(g_loadout.last));
    logf("gear: we carry %zu weapons: %s; sent", g_loadout.last.size(), hashes(g_loadout.last).c_str());
}

void loadoutTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    if (!t.stow.gen || !wsync::on()) return;
    uint32_t pid = pedId(rm.ped);
    if (!pid) return;
    t.stow.copyIs(pid);
    uint64_t inv = wsync::inventoryOf(pid);
    if (!inv) return;
    size_t which = 0;
    auto has = [&](size_t i) { return wsync::findItem(inv, t.stow.want[i]) != 0; };
    switch (t.stow.step(now, has, &which)) {
    case gear::Stow::GIVE: {
        uint32_t h = t.stow.want[which];
        bool took = false;
        for (int k = 0; k < 3 && !took; ++k) took = wsync::addWeaponItem(inv, h, arm::kGiveAmmo[k]);
        ++g_gives;
        if (!took) ++g_giveRefused;
        if (csync::often(g_gives) || !took)
            logf("gear: player %u (%s): 0x%08X given to its copy to carry (%s; %d given, %d refused so far)", id, rm.name.c_str(), h,
                 took ? "the inventory took it" : "the inventory refused it", g_gives, g_giveRefused);
        break;
    }
    case gear::Stow::BODY: {
        if (!g_cfg.bodyWeapons) break;
        if (g_bodyOk < 0) {
            g_bodyOk = nativeExists(0xA3F368F3981DE533ull) ? 1 : 0;
            if (!g_bodyOk) logf("gear: _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY is not in this game: carried weapons are not shown on the body");
        }
        if (!g_bodyOk) break;
        int made = 0, calls = 0;
        if (g_cfg.bodyPointsAll)
            for (int p = 0; p < gear::kAttachPoints; ++p, ++calls) made += showAttachPoint(rm.ped, p) ? 1 : 0;
        else
            for (int p : gear::kBodyPoints) made += (++calls, showAttachPoint(rm.ped, p) ? 1 : 0);
        uint32_t a = 0, b = 0;
        bool read = attachMask(rm.ped, a, b);
        logf("gear: player %u (%s): its copy's body attach points shown (%d of %d calls made); points holding a weapon: %s / %s", id,
             rm.name.c_str(), made, calls, read ? maskText(a).c_str() : "?", read ? maskText(b).c_str() : "?");
        break;
    }
    case gear::Stow::DONE: {
        int failed = t.stow.failed();
        logf("gear: player %u (%s): its copy carries its %zu weapons%s", id, rm.name.c_str(), t.stow.want.size(),
             failed ? (" but " + std::to_string(failed) + " (the game would not take them)").c_str() : "");
        break;
    }
    default:
        break;
    }
}

// ---- gadgets ------------------------------------------------------------------------------------------------------
// Binoculars at the eyes: sent as aiming (vimp.cpp's WEAPON node), so the copy raises them.
bool binocularsUp(Ped me, uint64_t weapon) {
    return gadgetOn() && static_cast<uint32_t>(weapon) == gear::kBinoculars && callBoolPed(gear::kAimRaised, me) == 1;
}

void gadgetOurs(Ped me, uint64_t weapon, uint64_t now, bool connected) {
    if (!connected || now - g_useReadAt < gear::kGadgetReadMs) return;
    g_useReadAt = now;
    gear::Use u;
    u.weapon = static_cast<uint32_t>(weapon);
    if (u.weapon == gear::kFlashlight) {
        Entity o;
        if (weaponObject(me, o) && o.valid()) u.light = lightRead(o) == 1;
    }
    if (u.weapon == gear::kRod) u.itemState = itemState(me);
    u = gear::sendable(u);
    if (g_useSentOnce && u == g_useSent) return;
    pushNode(static_cast<uint16_t>(g_myId), gear::NODE_GADGET, gear::writeGadget(u));
    if (u.weapon || g_useSentOnce)
        logf("gear: our %s: %s%s, item state 0x%08X; sent", gear::gadgetName(u.weapon), u.weapon == gear::kFlashlight ? (u.light ? "lit" : "dark") : "",
             u.weapon == gear::kFlashlight ? "," : "", u.itemState);
    g_useSent = u;
    g_useSentOnce = true;
}

void gadgetTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    if (!t.haveGadget || !t.gadget.due(now)) return;
    t.gadget.checked = now;
    // Only while the copy holds what its player does (weaponsync.h drew it).
    if (arm::normalize(rm.weapon) != t.gadget.want.weapon) return;
    if (t.gadget.want.weapon == gear::kFlashlight) {
        Entity o;
        if (weaponObject(rm.ped, o) && o.valid()) {
            uint64_t key = static_cast<uint64_t>(resolveEntity(&o));
            int set = t.gadget.lightToSet(key);
            if (set < 0 && t.gadget.drifted(key, lightRead(o))) {
                set = t.gadget.want.light ? 1 : 0;
                if (!g_driftSaid) {
                    g_driftSaid = true;
                    logf("gear: the game turned a copy's flashlight back: set again (said once)");
                }
            }
            if (set >= 0 && lightWrite(o, set == 1)) {
                t.gadget.lightSet(key, set == 1);
                logf("gear: player %u (%s): its copy's flashlight %s", id, rm.name.c_str(), set ? "lit" : "put out");
            }
        }
    }
    if (t.gadget.itemPending(now) && itemRunning(rm.ped) == 1 && setItemState(rm.ped, t.gadget.want.itemState)) {
        t.gadget.itemApplied = t.gadget.want.itemState;
        logf("gear: player %u (%s): its copy's %s set to item state 0x%08X", id, rm.name.c_str(), gear::gadgetName(t.gadget.want.weapon),
             t.gadget.want.itemState);
    } else if (t.gadget.itemPending(now) && !g_itemSaid) {
        g_itemSaid = true;
        logf("gear: a copy holding the %s runs no item interaction: its stage (0x%08X) waits (no way is known to start one; said once)",
             gear::gadgetName(t.gadget.want.weapon), t.gadget.want.itemState);
    }
}

// ---- pointing -----------------------------------------------------------------------------------------------------
// One frame of a ped's gesture: asked for, played, kept playing, the arm turned to the spot; stopped when it ends.
// false: given up (its dictionary never loaded).
bool pointStep(Ped ped, gear::Pointing& p, uint64_t model, uint64_t now, const char* who) {
    uint32_t pid = ped.valid() ? pedId(ped) : 0;
    bool loaded = p.dict && dictLoaded(p.dict);
    switch (p.step(now, pid ? pid : 1, loaded)) {
    case gear::Pointing::REQUEST: {
        gear::Clip c = gear::pointClip(model, callBoolPed(gear::kIsMale, ped) != 0);
        p.dict = gear::joaat(c.dict);
        p.clip = gear::joaat(c.clip);
        requestDict(p.dict);
        break;
    }
    case gear::Pointing::PLAY: {
        alignas(16) static uint8_t block[gear::kPointBlock];
        gear::pointParams(block, p.dict, p.clip);
        playScripted(ped, block);
        logf("gear: %s points (gesture 0x%08X/0x%08X)", who, p.dict, p.clip);
        break;
    }
    case gear::Pointing::REPLAY_CHECK:
        if (playingAnim(ped, p.dict, p.clip) == 0) {
            alignas(16) static uint8_t block[gear::kPointBlock];
            gear::pointParams(block, p.dict, p.clip);
            playScripted(ped, block);
            if (++g_pointReplays == 1) logf("gear: a pointing gesture stopped playing (a walk order, a weapon): played again (said once)");
        }
        break;
    case gear::Pointing::STOP:
        stopAnim(ped, p.dict, p.clip);
        logf("gear: %s stops pointing", who);
        break;
    case gear::Pointing::GIVE_UP:
        logf("gear: the pointing gesture 0x%08X did not load in 8 s for %s: not played", p.dict, who);
        return false;
    default:
        break;
    }
    if (p.started && p.on && !armAt(ped, p.at[0], p.at[1], p.at[2]) && !g_armFaultSaid) {
        g_armFaultSaid = true;
        logf("gear: SET_IK_TARGET faulted (guarded): the pointing arm is not turned to the spot");
    }
    return true;
}

void pointOurs(Ped me, uint64_t now, bool connected) {
    if (!pointOn() && !g_myPoint.started && !g_pointSent.sentOn) return;
    bool key = pointOn() && gameInFront() && !ui::g_typing && !ui::g_menuOpen && (GetAsyncKeyState(g_cfg.pointKey) & 0x8000) != 0;
    // Pressed while nothing else had the keyboard, held since.
    g_keyHeld = key && (g_keyHeld || (!ui::g_typing && !ui::g_menuOpen));
    int player = vh::invoke<int>(0x26A8372BB81C7A4Full);  // GET_PLAYER_INDEX
    bool may = g_keyHeld && me.valid() && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) &&
               !PED::IS_PED_RAGDOLL(me) && !vh::invoke<BOOL>(0xB41E31626C906982ull, player);  // IS_PLAYER_FREE_AIMING
    float at[3] = {};
    if (may) aimPoint(at);
    if (!g_myPoint.on && !may && !g_myPoint.started && !g_pointSent.sentOn) return;
    g_myPoint.on = may;
    std::memcpy(g_myPoint.at, at, 12);
    if (!pointStep(me, g_myPoint, modelOf(me), now, "we")) g_myPoint.on = false;
    if (connected && g_pointSent.due(g_myPoint.on, at, now)) {
        pushNode(static_cast<uint16_t>(g_myId), gear::NODE_POINT, gear::writePoint(g_myPoint.on, at));
        g_pointSent.sent(g_myPoint.on, at, now);
    }
}

void pointTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    bool on = t.pointWanted && !t.pointGaveUp && !rm.vehNet && !rm.dead;
    if (!on && !t.point.started) {
        t.point.on = false;
        return;
    }
    t.point.on = on;
    std::memcpy(t.point.at, t.pointAt, 12);
    char who[48];
    std::snprintf(who, sizeof who, "player %u's copy", id);
    if (!pointStep(rm.ped, t.point, rm.model, now, who)) t.pointGaveUp = true;
}

// ---- nodes, steps -------------------------------------------------------------------------------------------------
// A LOADOUT, GADGET or POINT node from a player. false: not one of these.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != gear::NODE_LOADOUT && node != gear::NODE_GADGET && node != gear::NODE_POINT) return false;
    Theirs& t = g_theirs[from];
    if (node == gear::NODE_LOADOUT) {
        std::vector<uint32_t> w;
        if (gear::readLoadout(d, w) && t.stow.set(w))
            logf("gear: player %u carries %zu weapons: %s%s", from, w.size(), hashes(w).c_str(), loadoutOn() ? "" : " (loadout_sync=0: not given)");
    } else if (node == gear::NODE_GADGET) {
        gear::Use u;
        if (gear::readGadget(d, u)) {
            if (!t.haveGadget || u != t.gadget.want)
                if (u.weapon) logf("gear: player %u's %s: %s item state 0x%08X", from, gear::gadgetName(u.weapon), u.light ? "lit," : "", u.itemState);
            t.gadget.set(u, nowMs());
            t.haveGadget = true;
        }
    } else {
        bool on = false;
        float at[3] = {};
        if (gear::readPoint(d, on, at)) {
            if (on != t.pointWanted) t.pointGaveUp = false;
            t.pointWanted = on;
            if (on) std::memcpy(t.pointAt, at, 12);
        }
    }
    return true;
}

// Each frame: ours read and sent, theirs shown. `weapon` is what our WEAPON node says we hold (its item hash).
void step(Ped me, uint64_t weapon, uint64_t now) {
    bool connected = g_myId >= 0;
    if (loadoutOn()) loadoutOurs(me, now, connected);
    if (gadgetOn()) gadgetOurs(me, weapon, now, connected);
    pointOurs(me, now, connected);
    if (loadoutOn()) attachReport(me, now);
    for (auto it = g_theirs.begin(); it != g_theirs.end();) {
        auto r = g_remotes.find(it->first);
        if (r == g_remotes.end()) {  // the player left (or is out of range): what it sent comes again with it
            it = g_theirs.erase(it);
            continue;
        }
        Remote& rm = r->second;
        bool here = rm.kind == ENTITY_PLAYER && rm.spawned && !rm.stale && ENTITY::DOES_ENTITY_EXIST(rm.ped);
        if (here) {
            if (loadoutOn() && !rm.dead) loadoutTheirs(it->first, rm, it->second, now);
            if (gadgetOn() && !rm.dead && !rm.vehNet) gadgetTheirs(it->first, rm, it->second, now);
            pointTheirs(it->first, rm, it->second, now);  // also stops a gesture once point_sync is turned off
        }
        ++it;
    }
}

// After WELCOME: ours goes again to the new server, theirs comes again.
void hello() {
    g_loadout.reset();
    g_useSent = gear::Use{};
    g_useSentOnce = false;
    g_pointSent.reset();
    g_theirs.clear();
}

}  // namespace gearsync
