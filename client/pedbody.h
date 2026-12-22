// The body controls and the size of a ped in the game, for bodyshape.h (which says what is held and for how long).
// docs/ENGINE-ADDRESSES.md, "Body shape and size", has the addresses and offsets. Included by vimp.cpp inside its
// namespace, after pendingguard.h; log lines start "body shape:".
//
// Adapted from Modmee Character Editor (GPL-3.0-or-later), source/src/plugin.cpp: slot_of, store_of, dofs_of, set_param
// and frame_set. The chain to the body controls, its addresses and the setter come from Z-ROX (bodyshape.rs store_of,
// dofs_of, set_float_param): credit KLVS and Z-ROX. Changed: the build is checked, every index and pointer has a bound,
// a failed call turns the feature off, the list of controls is read in one go and kept while it stands.
#pragma once

namespace pedbody {

constexpr uint32_t kBuild = 1794606036u;  // 1.0.2.1
const GameFn kEntityFromId = {
    0x04D9FA40, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B}, "entity from id"};
const GameFn kSetFloatParam = {
    0x04F95310, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58}, "body control setter"};
constexpr uint32_t kType3Rva = 0x0ABC3B18, kType1Rva = 0x099A9FE8, kType2Rva = 0x0A95DF30;
constexpr uint32_t kBodyControl = 0x2DEEFADDu;
constexpr uint32_t kTypes = 22;  // of either table: what fits between it and the next field
constexpr uint8_t kNoSlot = 0x1E;
constexpr uint32_t kMaxListed = 50000;

int g_state = -1;  // -1 not checked, 0 off, 1 on
uintptr_t g_base = 0;

template <typename T> bool rd(uintptr_t a, T& v) { return a > 0x10000 && readBytes(a, &v, sizeof v); }
bool rdPtr(uintptr_t a, uintptr_t& p) {
    uint64_t v = 0;
    if (!rd(a, v) || !plausiblePtr(v)) return false;
    p = static_cast<uintptr_t>(v);
    return true;
}
bool writeFloat(uintptr_t a, float v) {
    __try {
        *reinterpret_cast<volatile float*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool callEntityFromId(uint32_t id, uintptr_t& out) {
    __try {
        out = reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + kEntityFromId.rva)(id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool callSetFloatParam(uintptr_t store, uint32_t id, float v) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_base + kSetFloatParam.rva)(store, id, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool supported() {
    if (g_state >= 0) return g_state == 1;
    g_state = 0;
    g_base = reinterpret_cast<uintptr_t>(getGameBase());
    if (!g_base || getGameVersion() != kBuild) {
        logf("body shape: off: only game build 1.0.2.1 is known");
        return false;
    }
    for (const GameFn* f : {&kObjectFromRef, &kEntityFromId, &kSetFloatParam})
        if (!headMatches(g_base, *f)) {
            logf("body shape: off: the %s at +0x%X is not what the dump has (%s)", f->what, f->rva, headText(g_base, f->rva).c_str());
            return false;
        }
    g_state = 1;
    logf("body shape: on (the three functions match the dump)");
    return true;
}
void fault(const char* what) {
    if (g_state == 1) logf("body shape: off: the %s failed", what);
    g_state = 0;
}

// The part of type t of an object: its slot out of the table at +0x18, the part out of the array at +0xA0.
bool partOf(uintptr_t object, uint8_t t, uintptr_t& part) {
    uint8_t slots[6];
    if (t >= kTypes || !readBytes(object + 0x18 + size_t(t) * 6, slots, sizeof slots)) return false;
    for (uint8_t s : slots)
        if (s != kNoSlot) return s < 0x40 && rdPtr(object + 0xA0 + size_t(s) * 8, part);
    return false;
}

// Set while the plugin goes away (DllMain): no call into the game any more, only what was found before.
bool g_leaving = false;

class GameBody final : public bodyshape::Body {
public:
    GameBody(Entity e, uintptr_t ped, uint32_t id) : e_(e), ped_(ped), id_(id) {}

    uint64_t ped() const override { return ped_; }
    bool alive() override {
        uint32_t id = 0;
        return (g_leaving || resolveEntity(&e_) == ped_) && rd(ped_ + 0x9C, id) && id == id_;
    }
    uint64_t store() override {
        if (!g_leaving) {
            store_ = 0;
            if (!findStore(store_)) return 0;
        }
        uintptr_t list = 0, values = 0;
        uint32_t n = 0;
        if (!store_ || !rdPtr(store_ + 0x68, values) || !rd(store_ + 0x50, n) || !n || n > kMaxListed) return store_ = 0;
        uint64_t l = 0;
        if (!rd(store_ + 0x20, l) || l < 0x10000 || l >= 0x7FFFFFFFFFFFull || (l & 3)) return store_ = 0;
        list = static_cast<uintptr_t>(l);
        values_ = values;
        if (store_ != listStore_ || list != list_ || n != listed_) {
            if (g_leaving || !readList(list, n)) return store_ = 0;
            listStore_ = store_;
            list_ = list;
            listed_ = n;
        }
        return store_;
    }
    bool read(uint32_t id, float& value) override {
        uintptr_t at = 0;
        return valueAt(id, at) && rd(at, value) && std::isfinite(value);
    }
    bool write(uint32_t id, float value) override {
        uintptr_t at = 0;
        if (!std::isfinite(value) || !valueAt(id, at)) return false;
        if (g_leaving) return writeFloat(at, value);
        if (g_state != 1) return false;
        if (callSetFloatParam(store_, id, value)) return true;
        fault("body control setter");
        return false;
    }
    void list(std::vector<bodyshape::Control>& out) override {
        for (const auto& [id, k] : index_) {
            bodyshape::Control c;
            c.id = id;
            if (read(id, c.value)) out.push_back(c);
        }
    }
    bool readSize(float& size) override {
        float m[16], less1 = 0;
        if (!readBytes(ped_ + 0x40, m, sizeof m) || !bodyshape::sizePair(m, less1)) return false;
        size = 1.f + less1;
        return true;
    }
    // The ped's own matrix, and the three copies the game gives it its size back from.
    bool writeSize(float size) override {
        float own[16], less1 = 0;
        if (!std::isfinite(size) || std::fabs(size - 1.f) > 0.3f || !readBytes(ped_ + 0x40, own, sizeof own) || !bodyshape::sizePair(own, less1)) return false;
        uintptr_t a = 0, b = 0;
        rdPtr(ped_ + 0x28, a);
        rdPtr(ped_ + 0x38, b);
        const uintptr_t at[4] = {ped_ + 0x40, a ? a + 0x160 : 0, a ? a + 0x1E0 : 0, b ? b + 0x50 : 0};
        const float want = size - 1.f;
        bool ok = true;
        for (int i = 0; i < 4; ++i) {
            float m[16];
            if (!at[i] || !readBytes(at[i], m, sizeof m) || !bodyshape::sizePair(m, less1) || !bodyshape::samePlace(m, own)) continue;
            if (std::fabs(less1 - want) < 1e-5f) continue;
            const bool wrote = writeFloat(at[i] + 7 * 4, want) && writeFloat(at[i] + 11 * 4, want);
            if (i == 0) ok = wrote;
        }
        return ok;
    }

private:
#pragma pack(push, 1)
    struct Listed {  // 12 bytes in the store's list
        uint32_t id, type;
        uint16_t other, slot;
    };
#pragma pack(pop)
    static_assert(sizeof(Listed) == 12);

    bool findStore(uintptr_t& store) {
        uintptr_t object = 0, part = 0, inner = 0, controls = 0;
        if (!callEntityFromId(id_, object)) {
            fault("entity from id");
            return false;
        }
        uint8_t t1 = 0, t2 = 0, t3 = 0, i = 0xFF;
        return plausiblePtr(object) && rd(g_base + kType3Rva, t3) && rd(g_base + kType1Rva, t1) && rd(g_base + kType2Rva, t2) &&
               partOf(object, t3, part) && rdPtr(part + 8, inner) && partOf(inner, t1, part) && rdPtr(part + 0x18, controls) &&
               rd(controls + 0xC0 + t2, i) && i < kTypes && rdPtr(controls + 0x10 + size_t(i) * 8, store);
    }
    bool readList(uintptr_t list, uint32_t n) {
        index_.clear();
        listStore_ = 0;
        Listed some[256];
        for (uint32_t k = 0; k < n;) {
            const uint32_t take = std::min<uint32_t>(n - k, 256);
            if (!readBytes(list + size_t(k) * sizeof(Listed), some, take * sizeof(Listed))) return false;
            for (uint32_t j = 0; j < take; ++j)
                if (some[j].type == kBodyControl && some[j].id) index_[some[j].id] = k + j;
            k += take;
        }
        return !index_.empty();
    }
    bool valueAt(uint32_t id, uintptr_t& at) {
        const auto f = store_ ? index_.find(id) : index_.end();
        Listed l{};
        if (f == index_.end()) return false;
        if (!rd(list_ + size_t(f->second) * sizeof(Listed), l) || l.id != id || l.type != kBodyControl) {
            listStore_ = 0;  // the list is another one now: read again the next time
            return false;
        }
        at = values_ + size_t(l.slot) * 4;
        return true;
    }

    Entity e_;
    uintptr_t ped_;
    uint32_t id_;
    uintptr_t store_ = 0, values_ = 0;
    uintptr_t listStore_ = 0, list_ = 0;
    uint32_t listed_ = 0;
    std::map<uint32_t, uint32_t> index_;  // body control -> its place in the list
};

class GameEngine final : public bodyshape::Engine {
public:
    bool supported() override { return g_leaving ? g_state == 1 : pedbody::supported(); }
    std::unique_ptr<bodyshape::Body> open(uint64_t a, uint64_t b) override {
        Entity e{};
        e.a = a;
        e.b = b;
        const uintptr_t p = e.valid() ? resolveEntity(&e) : 0;
        uint32_t id = 0;
        if (!plausiblePtr(p) || !rd(p + 0x9C, id) || (id & 0x3E0000) != 0x60000) return nullptr;
        return std::make_unique<GameBody>(e, p, id);
    }
};

GameEngine g_engine;
bodyshape::Peds g_peds(g_engine);

void leave() {
    g_leaving = true;
    g_peds.clear();
}

}  // namespace pedbody
