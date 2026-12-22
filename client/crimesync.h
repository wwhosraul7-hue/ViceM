// S17-S21: Wanted level sync (NODE_WANTED), armed/police NPC combat sync, store robberies, registers, safes and alarms.
// Behind wanted_sync=0, npc_combat_sync=0, robbery_sync=0, alarm_sync=0 in vimp.ini (all off by default).
// Included by vimp.cpp inside its anonymous namespace.
// Log: "crime:" every 60 s with wanted/alarm/robbery counters.
#pragma once

namespace crimesync {

constexpr uint8_t KIND_HELLO_CRIME = 47, KIND_CRIME_EVENT = 48;
constexpr uint8_t NODE_WANTED = 17;
constexpr uint8_t CRIME_ROBBERY_START = 1, CRIME_ROBBERY_PROGRESS = 2, CRIME_ROBBERY_END = 3;
constexpr uint8_t CRIME_REGISTER_LOOTED = 4, CRIME_SAFE_CRACKED = 5, CRIME_ALARM = 6;
constexpr uint64_t kGetWantedScore = 0xB7E09B7422A029FEull;         // GET_WANTED_SCORE
constexpr uint64_t kIsVehAlarmActive = 0xBADBA0A62170658Bull;       // IS_VEHICLE_ALARM_ACTIVATED
constexpr uint64_t kSetVehAlarm = 0xAF1B44ADE11A2AB3ull;            // SET_VEHICLE_ALARM

struct WantedInfo {
    uint8_t stars = 0;
    uint32_t score = 0;
    float pos[3] = {};
    uint8_t flags = 0;
};

struct State {
    bool active = false, broken = false;
    uint32_t sentScore = 0;
    std::map<uint16_t, WantedInfo> remoteWanted;
    std::map<uint32_t, uint8_t> crimeStates;  // loc_hash -> state
    std::unordered_set<uint16_t> alarmSent;
    uint64_t stepAt = 0, sumAt = 0;
    uint32_t wantedTx = 0, wantedRx = 0, eventsTx = 0, eventsRx = 0, alarmsApplied = 0;
} g;

inline void reset() {
    g.active = false;
    g.sentScore = 0;
    g.remoteWanted.clear();
    g.crimeStates.clear();
    g.alarmSent.clear();
}

// Wanted level, robberies and alarms are always on once the server answered HELLO_CRIME (an older server never
// does, and then nothing is sent).
inline bool wantedOn() { return g.active; }
inline bool robberyOn() { return g.active; }
inline bool alarmOn() { return g.active; }

inline void hello() {
    reset();
    sendBlob(KIND_HELLO_CRIME, {});
}

inline bool guardedGetWanted(Ped me, int& score) {
    __try {
        score = vh::invoke<int>(kGetWantedScore, me);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool guardedIsAlarm(Vehicle v, bool& on) {
    __try {
        on = vh::invoke<BOOL>(kIsVehAlarmActive, v) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool guardedSetAlarm(Vehicle v, bool on) {
    __try {
        vh::invoke<void>(kSetVehAlarm, v, on ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool onBlob(uint8_t kind, const std::vector<uint8_t>& b) {
    if (kind == KIND_HELLO_CRIME) {
        g.active = true;
        logf("crime: server syncs wanted/crime/alarms");
        return true;
    }
    if (kind != KIND_CRIME_EVENT || b.size() < 20) return false;
    uint8_t ckind = b[0];
    uint32_t loc = 0;
    float pos[3] = {};
    std::memcpy(&loc, b.data() + 1, 4);
    std::memcpy(pos, b.data() + 5, 12);
    uint8_t st = b[17];
    g.crimeStates[loc] = st;
    ++g.eventsRx;
    if (ckind == CRIME_ALARM && alarmOn()) {
        // Apply alarm state to matching nearby remote vehicle copy if any.
        for (auto& [net, rm] : g_remotes) {
            if (rm.kind != ENTITY_VEHICLE || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
            Vector3 at = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE);
            float dx = at.x - pos[0], dy = at.y - pos[1], dz = at.z - pos[2];
            if (dx * dx + dy * dy + dz * dz <= 9.0f) {
                if (guardedSetAlarm(rm.ped, st != 0)) ++g.alarmsApplied;
            }
        }
    }
    return true;
}

inline void onWantedNode(uint16_t net, const std::vector<uint8_t>& d) {
    if (d.size() < 18) return;
    WantedInfo w;
    w.stars = d[0];
    std::memcpy(&w.score, d.data() + 1, 4);
    std::memcpy(w.pos, d.data() + 5, 12);
    w.flags = d[17];
    g.remoteWanted[net] = w;
    ++g.wantedRx;
}

inline void reportCrime(uint8_t ckind, uint32_t locHash, float x, float y, float z, uint8_t state) {
    if (!g.active || g_myId < 0) return;
    std::vector<uint8_t> b(20, 0);
    b[0] = ckind;
    std::memcpy(b.data() + 1, &locHash, 4);
    float pos[3] = {x, y, z};
    std::memcpy(b.data() + 5, pos, 12);
    b[17] = state;
    uint16_t meId = static_cast<uint16_t>(g_myId);
    std::memcpy(b.data() + 18, &meId, 2);
    sendBlob(KIND_CRIME_EVENT, b);
    ++g.eventsTx;
}

inline void step(Ped me, uint64_t now) {
    if (g.broken || g_myId < 0 || !me.valid()) return;
    bool wOn = wantedOn(), aOn = alarmOn(), rOn = robberyOn();
    if (!wOn && !aOn && !rOn) return;
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && (g.wantedTx || g.wantedRx || g.eventsTx || g.eventsRx || g.alarmsApplied))
            logf("crime: wanted tx %u rx %u, events tx %u rx %u, alarms %u", g.wantedTx, g.wantedRx, g.eventsTx, g.eventsRx, g.alarmsApplied);
        g.sumAt = now;
    }
    if (now - g.stepAt < 500) return;
    g.stepAt = now;
    if (wOn) {
        int score = 0;
        if (!guardedGetWanted(me, score)) {
            g.broken = true;
            logf("crime: off: GET_WANTED_SCORE failed (guarded)");
            return;
        }
        uint32_t u = score > 0 ? static_cast<uint32_t>(score) : 0;
        if (u != g.sentScore) {
            g.sentScore = u;
            uint8_t stars = u == 0 ? 0 : u < 100 ? 1 : u < 300 ? 2 : u < 600 ? 3 : u < 1000 ? 4 : 5;
            Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
            std::vector<uint8_t> d(18, 0);
            d[0] = stars;
            std::memcpy(d.data() + 1, &u, 4);
            float pos[3] = {at.x, at.y, at.z};
            std::memcpy(d.data() + 5, pos, 12);
            pushNode(static_cast<uint16_t>(g_myId), NODE_WANTED, d);
            ++g.wantedTx;
        }
    }
    if (aOn && g.active) {
        for (auto& [loc, mv] : g_myVehicles) {
            if (!mv.net || !ENTITY::DOES_ENTITY_EXIST(mv.veh)) continue;
            bool on = false;
            if (!guardedIsAlarm(mv.veh, on)) continue;
            bool was = g.alarmSent.count(mv.net) != 0;
            if (on != was) {
                if (on) g.alarmSent.insert(mv.net); else g.alarmSent.erase(mv.net);
                Vector3 at = ENTITY::GET_ENTITY_COORDS(mv.veh, FALSE);
                reportCrime(CRIME_ALARM, static_cast<uint32_t>(mv.net) | 0xA1A00000u, at.x, at.y, at.z, on ? 1 : 0);
            }
        }
    }
}

}  // namespace crimesync
