// S4: Broken and looted world objects synced across clients and persisted for late joiners (always on, negotiated with HELLO_OBJECTS).
// Included by vimp.cpp inside its anonymous namespace, after clearworld.h.
// Protocol: KIND_HELLO_OBJECTS (42), KIND_OBJ_STATE (43) (docs/PROTOCOL.md).
// Log: "objects:" every 60 s with tracked/sent/applied/errors counters.
//
// Broken means what HAS_OBJECT_BEEN_BROKEN(obj, FALSE) says (rage.tools; in the exe it reads the object's broken flag,
// bit 1 of its flags at +0xB0, and is false for a null object). Until this the client read
// GET_OBJECT_FRAGMENT_DAMAGE_HEALTH below 0.25, which is 0.0 for every object that does not break and for one that
// breaks but is at rest (no fragment cache entry): it reported benches and signs, and whole street lights and fences,
// as broken, and other games broke them. HELLO_OBJECTS now says so (OBJECTS_TRUE_BROKEN); the server ignores the
// reports of an older game.
// A broken object of another game's is broken here with _DAMAGE_OBJECT_FRAGMENT_BY_INDEX, and if that did not break
// it, with BREAK_ALL_OBJECT_FRAGMENT_BONES; again whenever the object is made anew (it streamed out and in).
#pragma once

namespace objsync {

constexpr uint8_t KIND_HELLO_OBJECTS = 42, KIND_OBJ_STATE = 43;
constexpr uint8_t OBJ_BROKEN = 1, OBJ_LOOTED = 2, OBJ_FRAG = 4;
constexpr uint8_t OBJECTS_TRUE_BROKEN = 1;  // HELLO_OBJECTS flags: our reports come from HAS_OBJECT_BEEN_BROKEN
constexpr uint64_t kHasBeenBroken = 0xB633BC1D754048F3ull;      // HAS_OBJECT_BEEN_BROKEN(Object, BOOL)
constexpr uint64_t kDamageObjFrag = 0x406466F555530CC3ull;      // _DAMAGE_OBJECT_FRAGMENT_BY_INDEX(Object, int)
constexpr uint64_t kBreakAllBones = 0xBE5AA4907B9D41DCull;      // BREAK_ALL_OBJECT_FRAGMENT_BONES(Object)
constexpr int kApplyTries = 2;  // a made object: by index, then all its bones

struct Rec {
    uint32_t model = 0;
    float pos[3] = {};
    uint8_t state = 0;
    uint8_t fragIdx = 0;
    uint16_t flags = 0;
    uintptr_t on = 0;  // the object it was last applied to; a new one (streamed in again) is broken again
    uint8_t tries = 0;
    bool shown = false;  // counted in `applied` for `on`
};

struct State {
    bool active = false, broken = false;
    std::vector<Rec> remote;
    std::unordered_set<uint64_t> sentKeys;
    uint64_t scanAt = 0, applyAt = 0, sumAt = 0;
    uint32_t sent = 0, received = 0, applied = 0, errors = 0;
} g;

inline uint64_t objKey(uint32_t model, float x, float y, float z) {
    uint64_t h = model;
    auto mix = [&](int32_t v) { h = (h * 0x100000001B3ull) ^ static_cast<uint32_t>(v); };
    mix(static_cast<int32_t>(std::lround(x * 2.0f)));
    mix(static_cast<int32_t>(std::lround(y * 2.0f)));
    mix(static_cast<int32_t>(std::lround(z * 2.0f)));
    return h;
}

inline void reset() {
    g.active = false;
    g.remote.clear();
    g.sentKeys.clear();
}

inline void hello() {
    reset();
    sendBlob(KIND_HELLO_OBJECTS, {OBJECTS_TRUE_BROKEN});
}

inline bool onBlob(uint8_t kind, const std::vector<uint8_t>& b) {
    if (kind == KIND_HELLO_OBJECTS) {
        g.active = true;
        logf("objects: server shares broken/looted world objects");
        return true;
    }
    if (kind != KIND_OBJ_STATE) return false;
    if (b.size() < 20) return true;
    Rec r;
    std::memcpy(&r.model, b.data(), 4);
    std::memcpy(r.pos, b.data() + 4, 12);
    r.state = b[16];
    r.fragIdx = b[17];
    std::memcpy(&r.flags, b.data() + 18, 2);
    if (!std::isfinite(r.pos[0]) || !std::isfinite(r.pos[1]) || !std::isfinite(r.pos[2])) return true;
    uint64_t k = objKey(r.model, r.pos[0], r.pos[1], r.pos[2]);
    g.sentKeys.insert(k);
    bool updated = false;
    for (auto& e : g.remote) {
        if (objKey(e.model, e.pos[0], e.pos[1], e.pos[2]) == k) {
            e.state |= r.state;
            e.fragIdx = r.fragIdx;
            e.flags |= r.flags;
            e.on = 0;
            e.tries = 0;
            e.shown = false;
            updated = true;
            break;
        }
    }
    if (!updated && g.remote.size() < 2048) g.remote.push_back(r);
    ++g.received;
    return true;
}

inline bool readBroken(Entity e, bool& out) {
    __try {
        out = vh::invoke<BOOL>(kHasBeenBroken, e, FALSE) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// try 1: the fragment the sender broke (by index); try 2: every bone, for an object the first did not break.
inline bool applyDamage(Entity e, uint8_t fragIdx, int tryNo) {
    __try {
        if (tryNo <= 1) vh::invoke<void>(kDamageObjFrag, e, static_cast<int>(fragIdx));
        else vh::invoke<void>(kBreakAllBones, e);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline void step(Ped me, uint64_t now) {
    if (!g.active || g.broken || g_myId < 0) return;
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && (g.sent || g.received || g.applied || g.errors))
            logf("objects: tracked %zu, sent %u, recv %u, applied %u, err %u", g.remote.size(), g.sent, g.received, g.applied, g.errors);
        g.sumAt = now;
    }
    if (population::g.posAt < 0) return;
    // Every 500 ms: scan nearby objects in object pool (pool 4) for newly broken fragments or incoming damage to apply.
    if (now - g.scanAt < 500) return;
    g.scanAt = now;
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const float r2 = 80.f * 80.f;
    // The other games' broken objects near us (a few metres past the scan, for where an object stands).
    std::vector<Rec*> nearby;
    for (auto& rec : g.remote) {
        float dx = rec.pos[0] - at.x, dy = rec.pos[1] - at.y, dz = rec.pos[2] - at.z;
        if (dx * dx + dy * dy + dz * dz <= 85.f * 85.f) nearby.push_back(&rec);
    }
    for (uintptr_t p : poolEntries(4, 2048)) {
        float x = 0, y = 0, z = 0;
        if (!population::entityPos(p, x, y, z)) continue;
        float d2 = (x - at.x) * (x - at.x) + (y - at.y) * (y - at.y) + (z - at.z) * (z - at.z);
        if (d2 > r2) continue;
        Entity ref;
        if (!clearworld::refOf(p, ref) || !ENTITY::DOES_ENTITY_EXIST(ref)) continue;
        uint32_t model = static_cast<uint32_t>(modelOf(ref));
        if (!model) continue;
        uint64_t k = objKey(model, x, y, z);
        bool isBroken = false;
        if (!readBroken(ref, isBroken)) {
            ++g.errors;
            g.broken = true;
            logf("objects: off: HAS_OBJECT_BEEN_BROKEN failed (guarded)");
            return;
        }
        // Another game's broken object: broken here too, on each object the game makes for it.
        for (Rec* rec : nearby) {
            if (rec->model != model) continue;
            float dx = rec->pos[0] - x, dy = rec->pos[1] - y, dz = rec->pos[2] - z;
            if (dx * dx + dy * dy + dz * dz > 2.25f) continue;
            g.sentKeys.insert(k);  // ours, where our game has it: not reported back
            if (rec->on != p) {
                rec->on = p;
                rec->tries = 0;
                rec->shown = false;
            }
            if (isBroken) {
                if (!rec->shown && rec->tries) ++g.applied;
                rec->shown = true;
                continue;
            }
            if (rec->tries >= kApplyTries) continue;
            ++rec->tries;
            if (!applyDamage(ref, rec->fragIdx, rec->tries)) {
                ++g.errors;
                g.broken = true;
                logf("objects: off: breaking an object failed (try %d, guarded)", rec->tries);
                return;
            }
        }
        // Check if this local object was newly broken.
        if (g.sentKeys.count(k)) continue;
        if (isBroken) {
            g.sentKeys.insert(k);
            std::vector<uint8_t> body(20, 0);
            std::memcpy(body.data(), &model, 4);
            float pos[3] = {x, y, z};
            std::memcpy(body.data() + 4, pos, 12);
            body[16] = OBJ_BROKEN | OBJ_FRAG;
            body[17] = 0;
            sendBlob(KIND_OBJ_STATE, body);
            ++g.sent;
        }
    }
}

}  // namespace objsync
