// Body shape held on peds by a resource (SetPedBodyShape, SetPedBodyScale): which value each body control and the size
// get, when the ped's own value goes back, when a control is left to the game, and what is let go when a ped or a
// resource is gone. No game in here: the ped is behind Body, the game behind Engine (pedbody.h is the real one,
// bodyshape_test.cpp has a fake).
//
// Adapted from Modmee Character Editor (GPL-3.0-or-later), source/src/plugin.cpp (do_shape, frame_set) and
// creator.inc (cg_pair_add, cc_never): the hold each frame, the limits of a control and of the size, leaving a control
// to the game after 45 rewrites in 3 s, the controls never offered. The body controls there come from Z-ROX
// (bodyshape.rs): credit KLVS and Z-ROX. What the controls are called was worked out by SixNG (holdmysocks, GPL-3.0).
// Changed: written anew for several peds and resources, as offsets on the ped's own value; each value is put back.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bodyshape {

constexpr float kMinControl = -0.5f, kMaxControl = 1.5f;  // Modmee's CC_MIN_CTL, CC_MAX_CTL
constexpr float kMaxOffset = kMaxControl - kMinControl;
constexpr float kMaxOwn = 16.f;  // a reading beyond this is no body control's value: not touched
// 0.942 is the smallest size the game itself gives a lead (Lucia), and Modmee's floor: nobody is made smaller. The game
// keeps the hips at the same height whatever the size, so a much bigger body walks on bent knees.
constexpr float kMinSize = 0.942f, kMaxSize = 1.15f;
constexpr size_t kMaxControls = 256;
constexpr size_t kMaxPeds = 128;
constexpr int kFights = 45;  // more rewrites than this within kFightMs: the game drives the control
constexpr uint64_t kFightMs = 3000;
constexpr uint64_t kSettleMs = 500;  // the game made the ped's controls anew: time for its own values to come in

struct Control {
    uint32_t id = 0;
    float value = 0;
};

// The head's size (three controls) and the game's age control are not offered, as in Modmee.
inline bool never(uint32_t id) {
    return id == 0x9C978205u || id == 0x5EBEBBE7u || id == 0x0B8484E2u || id == 0x976BDCABu;
}

// "0b8484e2" or "0x0b8484e2": 1 to 8 hex digits.
inline bool parseId(const char* s, uint32_t& id) {
    if (!s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    uint32_t v = 0;
    int n = 0;
    for (; *s; ++s, ++n) {
        const char c = *s;
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0 || n == 8) return false;
        v = v << 4 | static_cast<uint32_t>(d);
    }
    id = v;
    return n > 0 && v != 0;
}

inline bool same(float a, float b, float by = 1e-4f) { return std::fabs(a - b) <= by; }
inline bool sane(float v) { return std::isfinite(v) && std::fabs(v) <= kMaxOwn; }

// The ped's own value plus ours, within the limits; an own value outside them may stay where it is.
inline float controlFor(float own, float offset) {
    return std::clamp(own + offset, std::min(own, kMinControl), std::max(own, kMaxControl));
}
// The size of a ped whose own is `own` (1 = the model's full size) at `scale` times it.
inline float sizeFor(float own, float scale) {
    return std::clamp(own * scale, std::min(own, kMinSize), std::max(own, kMaxSize));
}

// "size - 1" out of an entity matrix: the spare slot of its second and of its third row, equal to each other.
inline bool sizePair(const float (&m)[16], float& less1) {
    if (!std::isfinite(m[7]) || !std::isfinite(m[11]) || std::fabs(m[7]) > 0.3f || std::fabs(m[7] - m[11]) > 1e-5f) return false;
    less1 = m[7];
    return true;
}
// Both matrices stand at the same place (within a metre on each axis).
inline bool samePlace(const float (&a)[16], const float (&b)[16]) {
    for (int i = 12; i < 15; ++i)
        if (!(std::fabs(a[i] - b[i]) <= 1.f)) return false;
    return true;
}

// One ped of the game.
struct Body {
    virtual ~Body() = default;
    virtual uint64_t ped() const = 0;  // which object it is: the same for two references to one ped
    virtual bool alive() = 0;          // still that ped; asked before anything below, each frame
    virtual uint64_t store() = 0;      // where its controls are now; 0: not readable
    virtual bool read(uint32_t id, float& value) = 0;  // false: the ped has no such control
    virtual bool write(uint32_t id, float value) = 0;
    virtual void list(std::vector<Control>& out) = 0;
    virtual bool readSize(float& size) = 0;
    virtual bool writeSize(float size) = 0;
};
struct Engine {
    virtual ~Engine() = default;
    virtual bool supported() = 0;  // false: this game is not the one we know, or a call into it failed
    virtual std::unique_ptr<Body> open(uint64_t a, uint64_t b) = 0;  // the entity's 16 bytes; null: no ped
};

// The controls held on one ped.
class Shape {
public:
    bool any() const { return !held_.empty(); }

    // The whole set. Null, or why not; then nothing of it is held.
    const char* set(Body& body, const std::vector<Control>& offsets, uint64_t now) {
        const uint64_t s = body.store();
        if (!s) return "not ready";
        bool here = offsets.empty();
        for (const Control& c : offsets) {
            float v = 0;
            here = here || body.read(c.id, v);
        }
        if (!here) {
            clear(body);
            return "none of the controls is on this ped";
        }
        for (auto h = held_.begin(); h != held_.end();) {
            const bool stays = std::any_of(offsets.begin(), offsets.end(), [&](const Control& c) { return c.id == h->id; });
            if (!stays) putBack(body, *h);
            h = stays ? std::next(h) : held_.erase(h);
        }
        for (const Control& c : offsets) {
            auto h = std::find_if(held_.begin(), held_.end(), [&](const Held& x) { return x.id == c.id; });
            if (h == held_.end()) {
                Held n;
                n.id = c.id;
                n.offset = c.value;
                held_.push_back(n);
            } else if (h->offset != c.value) {  // another value: the game is asked again
                h->offset = c.value;
                h->leftToGame = false;
                h->fights = 0;
            }
        }
        if (!store_) store_ = s;
        step(body, now);
        return nullptr;
    }

    void step(Body& body, uint64_t now) {
        if (held_.empty()) return;
        const uint64_t s = body.store();
        if (!s) return;
        if (s != store_) {
            store_ = s;
            settling_ = true;
            settled_ = now + kSettleMs;
        }
        if (settling_) {
            if (now < settled_) return;
            settling_ = false;
            for (Held& h : held_) {
                float cur = 0;
                // Our value came along: the own one is still the one we know. Else the game's is read again below.
                h.known = h.known && body.read(h.id, cur) && same(cur, h.ours);
                h.leftToGame = false;
                h.fights = 0;
            }
        }
        for (Held& h : held_) hold(body, h, now);
    }

    void clear(Body& body) {
        if (body.store())
            for (Held& h : held_) putBack(body, h);
        held_.clear();
        store_ = 0;
        settling_ = false;
    }

    // The offsets on the ped now: without the controls it lacks and those left to the game.
    void offsets(std::vector<Control>& out) const {
        for (const Held& h : held_)
            if (h.known && !h.leftToGame) out.push_back({h.id, h.offset});
    }
    // The own value of a control we hold.
    bool own(uint32_t id, float& value) const {
        for (const Held& h : held_)
            if (h.id == id && h.known && !h.leftToGame) {
                value = h.own;
                return true;
            }
        return false;
    }

private:
    struct Held {
        uint32_t id = 0;
        float offset = 0;
        float own = 0, ours = 0;  // the game's value before us, the one we wrote last
        bool known = false;       // own and ours are set: the ped has the control
        bool leftToGame = false;
        int fights = 0;
        uint64_t since = 0;
    };

    static void hold(Body& body, Held& h, uint64_t now) {
        float cur = 0;
        if (h.leftToGame || !body.read(h.id, cur) || !sane(cur)) return;
        if (!h.known) {
            h.own = h.ours = cur;
            h.known = true;
        }
        const float want = controlFor(h.own, h.offset);
        if (same(cur, want)) {
            h.ours = want;
            return;
        }
        if (!same(cur, h.ours)) {  // not what we left there: the game set it
            if (h.fights == 0 || now - h.since > kFightMs) {
                h.fights = 0;
                h.since = now;
            }
            if (++h.fights > kFights) {
                h.leftToGame = true;
                return;
            }
        }
        if (body.write(h.id, want)) h.ours = want;
    }
    static void putBack(Body& body, const Held& h) {
        float cur = 0;
        if (h.known && !h.leftToGame && body.read(h.id, cur) && same(cur, h.ours) && !same(cur, h.own)) body.write(h.id, h.own);
    }

    std::vector<Held> held_;
    uint64_t store_ = 0;
    bool settling_ = false;
    uint64_t settled_ = 0;
};

// The size held on one ped. The game copies its own back whenever it moves the ped, so there is no giving up here.
class Size {
public:
    bool any() const { return on_; }
    const char* set(Body& body, float scale) {
        if (!on_) {
            float cur = 0;
            if (!body.readSize(cur)) return "not ready";
            own_ = cur;
        }
        const float want = sizeFor(own_, scale);
        if (!body.writeSize(want)) return "not ready";
        want_ = want;
        on_ = !same(want, own_, 1e-5f);
        return nullptr;
    }
    void step(Body& body) {
        if (on_) body.writeSize(want_);
    }
    void clear(Body& body) {
        if (on_) body.writeSize(own_);
        on_ = false;
    }

private:
    bool on_ = false;
    float own_ = 1.f, want_ = 1.f;
};

// Every ped held, and for which resource.
class Peds {
public:
    explicit Peds(Engine& engine) : engine_(engine) {}

    const char* setShape(uint64_t a, uint64_t b, const std::vector<Control>& asked, const std::string& owner, uint64_t now) {
        if (asked.size() > kMaxControls) return "too many controls";
        std::vector<Control> offsets;
        for (const Control& c : asked) {
            if (!std::isfinite(c.value)) return "bad value";
            if (c.value != 0.f && !never(c.id)) offsets.push_back({c.id, std::clamp(c.value, -kMaxOffset, kMaxOffset)});
        }
        const char* why = nullptr;
        Entry* e = entry(a, b, why);
        if (!e) return why;
        if (offsets.empty() && std::any_of(asked.begin(), asked.end(), [](const Control& c) { return never(c.id); })) {
            e->shape.clear(*e->body);
            why = "none of the controls is on this ped";
        } else if (offsets.empty()) {
            e->shape.clear(*e->body);
        } else {
            why = e->shape.set(*e->body, offsets, now);
            if (!why) e->shapeOwner = owner;
        }
        if (!engine_.supported()) why = "unsupported";
        dropIdle();
        return why;
    }
    const char* setScale(uint64_t a, uint64_t b, float scale, const std::string& owner) {
        if (!std::isfinite(scale) || scale <= 0.f) return "bad value";
        const char* why = nullptr;
        Entry* e = entry(a, b, why);
        if (!e) return why;
        why = e->size.set(*e->body, scale);
        if (!why) e->sizeOwner = owner;
        dropIdle();
        return why;
    }
    const char* reset(uint64_t a, uint64_t b) {
        const char* why = nullptr;
        Entry* e = entry(a, b, why);
        if (!e) return why;
        e->shape.clear(*e->body);
        e->size.clear(*e->body);
        dropIdle();
        return engine_.supported() ? nullptr : "unsupported";
    }
    // False: nothing is held on it.
    bool shape(uint64_t a, uint64_t b, std::vector<Control>& out) {
        const char* why = nullptr;
        if (Entry* e = entry(a, b, why)) e->shape.offsets(out);
        dropIdle();
        return !out.empty();
    }
    // The controls of the ped with its own values.
    const char* controls(uint64_t a, uint64_t b, std::vector<Control>& out) {
        const char* why = nullptr;
        Entry* e = entry(a, b, why);
        if (!e) return why;
        if (!e->body->store()) why = "not ready";
        else e->body->list(out);
        out.erase(std::remove_if(out.begin(), out.end(), [](const Control& c) { return never(c.id) || !sane(c.value); }), out.end());
        for (Control& c : out) e->shape.own(c.id, c.value);
        if (!engine_.supported()) why = "unsupported";
        dropIdle();
        if (!why && out.empty()) why = "not ready";
        return why;
    }

    // Every frame, on the script's thread.
    void step(uint64_t now) {
        for (auto e = held_.begin(); e != held_.end();) {
            if (!engine_.supported()) {
                held_.clear();
                return;
            }
            if (!(*e)->body->alive()) {  // gone, or another ped: nothing to put back
                e = held_.erase(e);
                continue;
            }
            (*e)->shape.step(*(*e)->body, now);
            (*e)->size.step(*(*e)->body);
            ++e;
        }
    }
    void resourceStopped(const std::string& name) {
        for (auto& e : held_) {
            if (!engine_.supported() || !e->body->alive()) continue;
            if (e->shape.any() && e->shapeOwner == name) e->shape.clear(*e->body);
            if (e->size.any() && e->sizeOwner == name) e->size.clear(*e->body);
        }
        dropIdle();
    }
    void clear() {
        for (auto& e : held_) {
            if (!engine_.supported() || !e->body->alive()) continue;
            e->shape.clear(*e->body);
            e->size.clear(*e->body);
        }
        held_.clear();
    }
    size_t count() const { return held_.size(); }

private:
    struct Entry {
        std::unique_ptr<Body> body;
        Shape shape;
        Size size;
        std::string shapeOwner, sizeOwner;
    };
    Entry* entry(uint64_t a, uint64_t b, const char*& why) {
        if (!engine_.supported()) {
            why = "unsupported";
            return nullptr;
        }
        std::unique_ptr<Body> body = a || b ? engine_.open(a, b) : nullptr;
        if (!body || !body->alive()) {
            why = engine_.supported() ? "no ped" : "unsupported";
            return nullptr;
        }
        for (auto e = held_.begin(); e != held_.end(); ++e)
            if ((*e)->body->ped() == body->ped()) {
                if ((*e)->body->alive()) return e->get();
                held_.erase(e);
                break;
            }
        if (held_.size() >= kMaxPeds) {
            why = "too many peds";
            return nullptr;
        }
        held_.push_back(std::make_unique<Entry>());
        held_.back()->body = std::move(body);
        return held_.back().get();
    }
    void dropIdle() {
        held_.erase(std::remove_if(held_.begin(), held_.end(), [](const auto& e) { return !e->shape.any() && !e->size.any(); }), held_.end());
    }

    Engine& engine_;
    std::vector<std::unique_ptr<Entry>> held_;
};

}  // namespace bodyshape
