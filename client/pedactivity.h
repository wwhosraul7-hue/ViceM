// S5: Pedestrian activity sync (scenarios, phone use, conversations) via NODE_ACTIVITY (14).
// Scenario sync is always on. Handheld phone rendering is experimental until in-game validation.
// Ours: the game confirms the hash before it goes in the node, including scenarios asked by scripts. The most
// recent local resource request is only a fallback for when the active type cannot be read. An unknown type goes
// as kind 1 with hash 0, which a receiver leaves alone. Theirs: the copy plays it as a stance
// (animsync.h stanceRemote, stance 5), held while its player stays in it.
// Included by vimp.cpp inside its anonymous namespace.
// Log: "activity:" every 60 s with sent/applied/errors counters.
#pragma once

namespace pedactivity {

constexpr uint8_t NODE_ACTIVITY = 14;
constexpr uint8_t ACT_NONE = 0, ACT_SCENARIO = 1, ACT_PHONE = 2, ACT_CONVERSE = 3;
constexpr uint64_t kIsUsingAnyScenario = 0x7F07AEBCA854B5CFull;      // IS_PED_USING_ANY_SCENARIO
constexpr uint64_t kTaskStartScenarioHash = 0xEDD6EAB0ADB4ABC9ull;   // TASK_START_SCENARIO_IN_PLACE_HASH
// The type of the scenario a ped is in. _GET_SCENARIO_POINT_TYPE_PED_IS_USING(ped) (rage.tools, exe-ghidra-medium;
// checked here): its handler (game+0x445F1E0) calls game+0x4483250, which takes the ped's scenario task
// (game+0x4E23BB0), its type index (game+0x4FEB630), and returns the hash at +8 of that type in the scenario type
// registry, or kNoScenarioType. IS_PED_USING_SCENARIO_HASH (corroborated; game+0x445FCB0, game+0x4482C90) turns a hash
// into an index in the same registry and compares it with the same task's: so each reading is confirmed with it.
constexpr uint64_t kScenarioTypePedIsUsing = 0xAA78625DD2FA8E44ull;
constexpr uint64_t kIsUsingScenarioHash = 0xA837DD93CB2953EEull;    // IS_PED_USING_SCENARIO_HASH(ped, hash)
constexpr uint32_t kNoScenarioType = 0x6C8555B7u;                   // what the reading gives with no type

struct Rec {
    uint8_t kind = 0;
    uint32_t scenario = 0;
    uint16_t target = 0;
    uint8_t flags = 0;
    bool operator==(const Rec& o) const {
        return kind == o.kind && scenario == o.scenario && target == o.target && flags == o.flags;
    }
    bool operator!=(const Rec& o) const { return !(*this == o); }
};

struct State {
    bool broken = false, phoneReadFault = false, phoneWriteFault = false;
    std::map<uint16_t, Rec> sent;
    std::map<uint16_t, Rec> want;
    std::map<uint16_t, Rec> applied;
    uint64_t stepAt = 0, sumAt = 0, modelRequested = 0, retryModelAfter = 0;
    uint32_t sessionStartAskSeq = 0; // requests from a prior connection are not hints
    uint32_t txCount = 0, rxCount = 0, applyCount = 0, errCount = 0;
} g;

// Local test builds can opt in before the two-client lifecycle check.
#if defined(VIMP_EXPERIMENTAL_HANDHELD_PHONE) && VIMP_EXPERIMENTAL_HANDHELD_PHONE
constexpr bool kHandheldEnabled = true;
#else
constexpr bool kHandheldEnabled = false;
#endif
constexpr uint32_t kHandheldBuild = 1794606036u;  // 1.0.2.1
constexpr uint64_t kFreeRoamPhone = 0x27FF07A669B198F4ull;
inline void releaseModel() {
    if (!g.modelRequested) return;
    __try { vh::invoke<void>(0xD742B065B5269106ull, kFreeRoamPhone); } // SET_MODEL_AS_NO_LONGER_NEEDED
    __except (EXCEPTION_EXECUTE_HANDLER) { ++g.errCount; }
    g.modelRequested = 0;
}
inline void reset() {
    releaseModel();
    g.retryModelAfter = 0;
    g.sessionStartAskSeq = scripts::lastScenarioAsk().seq;
    g.phoneReadFault = g.phoneWriteFault = false;
    g.sent.clear();
    g.want.clear();
    g.applied.clear();
}

inline void forget(uint16_t net) {
    g.sent.erase(net);
    g.want.erase(net);
    g.applied.erase(net);
}

inline std::vector<uint8_t> encode(const Rec& r) {
    std::vector<uint8_t> d(8, 0);
    d[0] = r.kind;
    std::memcpy(d.data() + 1, &r.scenario, 4);
    std::memcpy(d.data() + 5, &r.target, 2);
    d[7] = r.flags;
    return d;
}

inline bool decode(const std::vector<uint8_t>& d, Rec& r) {
    if (d.size() < 8) return false;
    r.kind = d[0];
    std::memcpy(&r.scenario, d.data() + 1, 4);
    std::memcpy(&r.target, d.data() + 5, 2);
    r.flags = d[7];
    // Kind 2 was reserved. Ignore a legacy zero or malformed phone without
    // overwriting the last valid activity. Do not change other activity formats here.
    return r.kind != ACT_PHONE || (d.size() == 8 && r.scenario == 0 && r.target == 0 &&
                                  handheld::fromFlag(r.flags) != handheld::away);
}

inline void onNode(uint16_t net, const std::vector<uint8_t>& d) {
    Rec r;
    if (!decode(d, r)) return;
    g.want[net] = r;
    ++g.rxCount;
}

inline bool isUsingScenario(Ped ped, bool& usingIt) {
    __try {
        usingIt = vh::invoke<BOOL>(kIsUsingAnyScenario, ped, TRUE) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool usingScenarioHash(Ped me, uint32_t hash) {
    __try { return vh::invoke<BOOL>(kIsUsingScenarioHash, me, hash) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Read the active type, which may have been started by a resource or by the game. A fault or unknown type is 0.
inline uint32_t gameScenario(Ped me) {
    __try {
        uint32_t h = static_cast<uint32_t>(vh::invoke<int>(kScenarioTypePedIsUsing, me));
        if (!h || h == kNoScenarioType) return 0;
        return usingScenarioHash(me, h) ? h : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

inline bool startScenario(Ped ped, uint32_t hash) {
    __try {
        if (hash) {
            vh::invoke<void>(kTaskStartScenarioHash, ped, hash, -1, TRUE, 0u, 0.0f, FALSE);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The scenario a copy should play: the one its player's last ACTIVITY node names (0: none, or one we cannot play).
inline uint32_t scenarioFor(uint16_t net) {
    if (g.broken) return 0;
    auto it = g.want.find(net);
    return it != g.want.end() && it->second.kind == ACT_SCENARIO ? it->second.scenario : 0;
}

// Plays it on a copy (the stance's start). A fault turns this off for the session.
inline bool start(Ped copy, uint32_t hash) {
    if (startScenario(copy, hash)) {
        ++g.applyCount;
        return true;
    }
    g.broken = true;
    ++g.errCount;
    logf("activity: off: TASK_START_SCENARIO_IN_PLACE_HASH failed (guarded)");
    return false;
}

// These signatures exist in the shipped VI:MP native table. Their MOBILE
// meanings and the free-roam phone model were corroborated in FasterMP on
// player copies. The only data taken from the network is an allowed pose.
constexpr uint64_t kReadPhone = 0xA0567FFC02A30D36ull;
constexpr uint64_t kCreatePhone = 0x2EFDEBB5CEDC5AA1ull;
constexpr uint64_t kSetPhone = 0xC0E4642E65478112ull;
constexpr uint64_t kDestroyPhone = 0x90BBF18029130F9Dull;
constexpr uint64_t kPhoneModel = 0xC9C4698B309482AEull;
inline bool readPhone(Ped ped, int& out) {
    __try { out = vh::invoke<int>(kReadPhone, ped); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline bool readModel(Ped ped, uint64_t& out) {
    __try { out = vh::invoke<uint64_t>(kPhoneModel, ped); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline bool writePhone(Ped ped, handheld::Action act, int state) {
    __try {
        if (act == handheld::Action::Make)
            vh::invoke<void>(kCreatePhone, ped, FALSE, state, 0.0f, FALSE, kFreeRoamPhone, FALSE);
        else if (act == handheld::Action::Change) vh::invoke<void>(kSetPhone, ped, state);
        else if (act == handheld::Action::Drop) vh::invoke<void>(kDestroyPhone, ped, FALSE, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline void phoneFault(const char* step) {
    ++g.errCount; g.phoneWriteFault = true;
    logf("activity: remote phone %s failed; updates stopped for this session", step);
}
inline bool phoneEligible(const Remote& rm) {
    return kHandheldEnabled && rm.kind == ENTITY_PLAYER && getGameVersion() == kHandheldBuild &&
           rm.ped != PLAYER::PLAYER_PED_ID();
}
inline bool readCopyPhone(const Remote& rm, int& actual, bool& sameModel) {
    uint64_t model = 0;
    if (!readPhone(rm.ped, actual) || (rm.phoneCopy.ours && !readModel(rm.ped, model))) {
        phoneFault("state/model read");
        return false;
    }
    sameModel = model == kFreeRoamPhone;
    return true;
}
// Called only for an existing replica. On a retained corpse/seat, keep ownership
// until it is safe to clean up. Deletion separately always resets the record.
inline void releasePhone(Remote& rm, uint64_t now) {
    auto& c = rm.phoneCopy;
    c.desire(handheld::away);
    if (!c.ours || (now && now < c.next) || !phoneEligible(rm) || !pedOrdersOk(rm.ped)) return;
    int actual = handheld::away;
    bool sameModel = false;
    if (!readCopyPhone(rm, actual, sameModel)) { c = {}; return; }
    // Model attachment can lag a successful create. Recheck for up to 10 s on a
    // retained replica, but never guess or write if it still cannot be identified.
    if (now && actual == handheld::away && !c.confirmed && !sameModel) {
        if (!c.cleanupSince) c.cleanupSince = now;
        if (now - c.cleanupSince < 10000) { c.next = now + 500; return; }
    }
    if (c.decide(now, actual, sameModel) == handheld::Action::Drop &&
        !writePhone(rm.ped, handheld::Action::Drop, handheld::away)) phoneFault("cleanup");
    c = {};
}
inline void suspendPhone(uint16_t id, Remote& rm, uint64_t now) {
    // Don't re-open the last phone after death, loss of authority or boarding.
    // A later legitimate activity update can open it when the replica can move.
    if (!kHandheldEnabled || rm.kind != ENTITY_PLAYER) return;
    auto it = g.want.find(id);
    if (it != g.want.end() && it->second.kind == ACT_PHONE) g.want.erase(it);
    releasePhone(rm, now);
}
inline void phoneRemote(uint16_t id, Remote& rm, uint64_t now) {
    if (!kHandheldEnabled || rm.kind != ENTITY_PLAYER || id == kMirrorId || id == g_myId) return;
    // Called only after remoteOrdersOk and after verifying that the copy exists.
    const auto it = g.want.find(id);
    const auto want = it != g.want.end() && it->second.kind == ACT_PHONE
                    ? handheld::fromFlag(it->second.flags) : handheld::away;
    auto& c = rm.phoneCopy;
    if (want == handheld::away && !c.ours && c.desired == handheld::away) return;
    if (!phoneEligible(rm)) return;
    if (rm.owner != id || rm.left || rm.vehNet || PED::IS_PED_IN_ANY_VEHICLE(rm.ped, FALSE, FALSE, FALSE)
        || ENTITY::IS_ENTITY_DEAD(rm.ped) || g.phoneWriteFault) {
        suspendPhone(id, rm, now);
        return;
    }
    if (want == handheld::away) { releasePhone(rm, now); return; }
    c.desire(want);
    if (!c.due(now)) return;
    int actual = handheld::away;
    bool sameModel = false;
    if (!readCopyPhone(rm, actual, sameModel)) return;
    if (actual == handheld::away && !c.confirmed && !handheld::closing(c.desired) && c.attempts < 4) {
        bool loaded = false;
        if (!guardedHasModel(kFreeRoamPhone, loaded)) { g.phoneWriteFault = true; ++g.errCount; return; }
        if (!loaded) {
            if (!g.modelRequested && now >= g.retryModelAfter) {
                if (!guardedRequestModel(kFreeRoamPhone)) { g.phoneWriteFault = true; ++g.errCount; return; }
                g.modelRequested = now;
            }
            c.next = now + 500;
            return;
        }
    }
    const auto action = c.decide(now, actual, sameModel);
    if (action == handheld::Action::None) return;
    if (!writePhone(rm.ped, action, c.desired)) {
        phoneFault("update");
        return;
    }
    c.submitted(action, actual);
    if (action == handheld::Action::Make) releaseModel();
    ++g.applyCount;
}

inline void step(Ped me, uint64_t now) {
    if (g.modelRequested && now - g.modelRequested >= 10000) {
        releaseModel();
        g.retryModelAfter = now + 10000;
    }
    if (g.broken || g_myId < 0) return;
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && (g.txCount || g.rxCount || g.applyCount || g.errCount))
            logf("activity: sent %u, recv %u, applied %u, err %u", g.txCount, g.rxCount, g.applyCount, g.errCount);
        g.sumAt = now;
    }
    if (now - g.stepAt < 500) return;
    g.stepAt = now;
    // Check local player activity.
    bool usingScen = false;
    if (me.valid() && !isUsingScenario(me, usingScen)) {
        g.broken = true;
        ++g.errCount;
        logf("activity: off: IS_PED_USING_ANY_SCENARIO failed (guarded)");
        return;
    }
    const scripts::ScenarioAsk ask = scripts::lastScenarioAsk();
    const uint32_t hint = activity_choice::hint(ask.hash, ask.ped == me, ask.seq, g.sessionStartAskSeq);
    const auto scenario = activity_choice::choose(usingScen, hint, [&] { return gameScenario(me); },
                                                  [&](uint32_t hash) { return usingScenarioHash(me, hash); });
    Rec mine;
    if (usingScen) {
        mine.kind = ACT_SCENARIO;
        mine.scenario = scenario.hash;
    } else if (kHandheldEnabled && me.valid() && !g.phoneReadFault && getGameVersion() == kHandheldBuild
               && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
        int state = handheld::away;
        if (!readPhone(me, state)) {
            ++g.errCount; g.phoneReadFault = true;
            logf("activity: local phone state read failed; phone capture stopped for this session");
        } else if (handheld::known(state) != handheld::away) {
            mine.kind = ACT_PHONE;
            mine.flags = static_cast<uint8_t>(state + 1); // zero reserved for old/unspecified kind 2
        }
    }
    uint16_t myNet = static_cast<uint16_t>(g_myId);
    if (g.sent[myNet] != mine) {
        g.sent[myNet] = mine;
        pushNode(myNet, NODE_ACTIVITY, encode(mine));
        ++g.txCount;
        if (mine.scenario)
            logf("activity: ours: scenario 0x%08X (%s)", mine.scenario, scenario.usedHint ? "confirmed the resource request" : "read active type");
        else if (usingScen)
            logf("activity: ours: active type not confirmed: sent as hash 0");
    }
}

}  // namespace pedactivity
