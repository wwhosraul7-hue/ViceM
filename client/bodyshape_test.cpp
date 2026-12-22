// bodyshape_test: the body shape and the size held on peds (bodyshape.h) over a made-up ped, no game.
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>

#include "bodyshape.h"
#include "bodynames.h"

using namespace bodyshape;

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}
bool is(const char* got, const char* want) { return got && want ? !std::strcmp(got, want) : got == want; }

constexpr uint32_t kNeck = 0x334633C1u, kBelly = 0xEFC858C0u, kHead = 0x0B8484E2u;

struct World {
    struct Ped {
        std::map<uint32_t, float> controls;
        float size = 1.f;
        uint64_t object = 0, store = 0;
        int writes = 0;
    };
    std::map<uint64_t, Ped> peds;  // by the reference's first half
    bool ok = true;
    uint64_t now = 1000;
};

struct FakeBody : Body {
    FakeBody(World& w, uint64_t ref) : w(w), ref(ref), object(w.peds[ref].object) {}
    World::Ped& p() { return w.peds[ref]; }
    uint64_t ped() const override { return object; }
    bool alive() override { return w.peds.count(ref) && p().object == object; }
    uint64_t store() override { return p().store; }
    bool read(uint32_t id, float& v) override {
        const auto f = p().controls.find(id);
        if (f == p().controls.end()) return false;
        v = f->second;
        return true;
    }
    bool write(uint32_t id, float v) override {
        p().controls[id] = v;
        ++p().writes;
        return true;
    }
    void list(std::vector<Control>& out) override {
        for (auto& [id, v] : p().controls) out.push_back({id, v});
    }
    bool readSize(float& s) override { s = p().size; return s != 0.f; }
    bool writeSize(float s) override {
        if (p().size == 0.f) return false;
        p().size = s;
        return true;
    }
    World& w;
    uint64_t ref, object;
};
struct FakeEngine : Engine {
    explicit FakeEngine(World& w) : w(w) {}
    bool supported() override { return w.ok; }
    std::unique_ptr<Body> open(uint64_t a, uint64_t) override {
        if (!w.peds.count(a)) return nullptr;
        return std::make_unique<FakeBody>(w, a);
    }
    World& w;
};

struct Game {
    World w;
    FakeEngine engine{w};
    Peds peds{engine};
    Game() {
        w.peds[1] = {{{kNeck, 0.2f}, {kBelly, 1.4f}, {kHead, 0.f}}, 0.942f, 0x100, 0x900};
        w.peds[2] = {{{kNeck, 0.f}}, 1.f, 0x200, 0xA00};
    }
    void frame(uint64_t ms = 16) { peds.step(w.now += ms); }
    const char* shape(uint64_t ped, const std::vector<Control>& c, const char* res = "r") { return peds.setShape(ped, 0, c, res, w.now); }
    float at(uint64_t ped, uint32_t id) { return w.peds[ped].controls[id]; }
};

void ids() {
    uint32_t id = 0;
    check(parseId("334633c1", id) && id == kNeck, "an id as hex text");
    check(parseId("0x0B8484E2", id) && id == kHead, "with 0x, capitals");
    check(!parseId("", id) && !parseId("0x", id) && !parseId("334633c10", id) && !parseId("neck", id) && !parseId("0", id) && !parseId(nullptr, id),
          "no ids: empty, nine digits, words, zero");
}

// Names (bodynames.h): one control, or the two on either side of the ped's own value.
void names() {
    const bodynames::Name* neck = bodynames::find("neck_fat");
    check(neck && neck->more == kNeck, "neck_fat is the neck's control");
    std::vector<Control> out;
    bodynames::expand(*neck, 0.4f, out);
    check(out.size() == 2 && out[0].id == kNeck && same(out[0].value, 0.4f) && same(out[1].value, 0.f), "a positive value goes to more");
    out.clear();
    bodynames::expand(*neck, -0.3f, out);
    check(out.size() == 2 && same(out[0].value, 0.f) && out[1].id == neck->less && same(out[1].value, 0.3f), "a negative one to less, as a positive offset");
    out.clear();
    bodynames::expand(*bodynames::find("biceps"), -0.2f, out);
    check(out.size() == 1 && same(out[0].value, -0.2f), "a control with no less side takes the negative value");
    bool less = false;
    check(bodynames::of(neck->less, less) == neck && less && bodynames::of(kNeck, less) == neck && !less, "an id gives its name and side back");
    check(!bodynames::find("334633c1") && !bodynames::find(nullptr), "an id is not a name");
    uint32_t id = 0;
    for (const auto& n : bodynames::kNames) check(!parseId(n.key, id) && !never(n.more) && !never(n.less), "no name reads as an id or is never offered");
}

void holdAndRestore() {
    Game g;
    check(is(g.shape(1, {{kNeck, 0.4f}, {kBelly, 0.4f}, {0x1234u, 1.f}}), nullptr), "a set is taken; a control the ped lacks is skipped");
    check(same(g.at(1, kNeck), 0.6f), "the offset goes on the ped's own value");
    check(same(g.at(1, kBelly), 1.5f), "the sum stops at 1.5");
    check(!g.w.peds[1].controls.count(0x1234u), "a control the ped lacks is never written");
    check(same(g.at(2, kNeck), 0.f), "the other ped is as it was");
    std::vector<Control> got;
    check(g.peds.controls(1, 0, got) == nullptr && got.size() == 2, "the list leaves the head's size out");
    bool own = true;
    for (auto& c : got) own = own && same(c.value, c.id == kNeck ? 0.2f : 1.4f);
    check(own, "the list gives the ped's own values while we hold it");
    got.clear();
    check(g.peds.shape(1, 0, got) && got.size() == 2 && same(got[0].value, 0.4f), "the offsets held, without the one it lacks");

    const int before = g.w.peds[1].writes;
    for (int i = 0; i < 100; ++i) g.frame();
    check(g.w.peds[1].writes == before, "nothing is written while the values stand");
    g.w.peds[1].controls[kNeck] = 0.2f;  // clothes changed: the game writes its own back
    g.frame();
    check(same(g.at(1, kNeck), 0.6f), "written again when the game puts its own back");

    check(is(g.shape(1, {{kNeck, -2.f}}), nullptr) && same(g.at(1, kNeck), -0.5f), "a new offset replaces, from the own value; -0.5 at least");
    check(same(g.at(1, kBelly), 1.4f), "a control dropped from the set gets its own value back");
    g.w.peds[1].controls[0x1234u] = 0.f;
    check(is(g.shape(1, {}), nullptr) && same(g.at(1, kNeck), 0.2f) && g.peds.count() == 0, "{} gives the own body back and lets the ped go");
    got.clear();
    check(!g.peds.shape(1, 0, got), "then nothing is held");

    g.w.peds[1].controls.erase(kBelly);
    g.shape(1, {{kNeck, 0.1f}, {kBelly, 0.1f}});
    g.w.peds[1].controls[kBelly] = 0.3f;
    g.frame();
    check(same(g.at(1, kBelly), 0.4f), "a control that comes later gets its offset then");
    g.w.peds[1].controls[kNeck] = 0.9f;
    g.peds.reset(1, 0);
    check(same(g.at(1, kNeck), 0.9f), "a value the game set since is not overwritten by the restore");

    g.w.peds[1].controls[kNeck] = 2.f;
    g.shape(1, {{kNeck, 0.5f}});
    check(same(g.at(1, kNeck), 2.f), "an own value above the limit is not pulled down by more");
}

void refuses() {
    Game g;
    check(is(g.shape(9, {{kNeck, 0.1f}}), "no ped"), "no such ped");
    check(is(g.peds.setShape(0, 0, {{kNeck, 0.1f}}, "r", 0), "no ped"), "no entity");
    check(is(g.shape(1, {{kNeck, std::numeric_limits<float>::quiet_NaN()}}), "bad value"), "not a number");
    check(is(g.shape(1, {{kNeck, std::numeric_limits<float>::infinity()}}), "bad value"), "infinite");
    check(is(g.shape(1, std::vector<Control>(kMaxControls + 1, {kNeck, 0.1f})), "too many controls"), "too many controls");
    check(g.shape(1, {{0x1234u, 0.1f}}) != nullptr, "none of the controls is on the ped");
    check(g.shape(1, {{kHead, 0.5f}}) != nullptr && same(g.at(1, kHead), 0.f), "the head's size is not offered");
    check(never(0x976BDCABu), "nor the game's age control");
    g.w.peds[1].store = 0;
    check(is(g.shape(1, {{kNeck, 0.1f}}), "not ready"), "the ped's controls are not there yet");
    check(g.w.peds[1].writes == 0 && g.peds.count() == 0, "none of these wrote or kept anything");
    g.w.peds[1].store = 0x900;
    g.w.peds[1].controls[kNeck] = std::numeric_limits<float>::quiet_NaN();
    g.w.peds[1].controls[kBelly] = 1e20f;
    g.shape(1, {{kNeck, 0.1f}, {kBelly, 0.1f}});
    g.frame();
    check(g.w.peds[1].writes == 0, "a reading that is no body value is not touched");

    Game off;
    off.shape(1, {{kNeck, 0.1f}});
    off.w.ok = false;
    const int before = off.w.peds[1].writes;
    std::vector<Control> got;
    check(is(off.shape(1, {{kNeck, 0.3f}}), "unsupported") && is(off.peds.setScale(1, 0, 1.1f, "r"), "unsupported") &&
              is(off.peds.controls(1, 0, got), "unsupported") && is(off.peds.reset(1, 0), "unsupported") && !off.peds.shape(1, 0, got),
          "another game build: unsupported, all of them");
    off.frame();
    off.peds.resourceStopped("r");
    off.peds.clear();
    check(off.w.peds[1].writes == before, "and nothing is written any more");
}

void fights() {
    Game g;
    g.shape(1, {{kNeck, 0.4f}, {kBelly, -0.4f}});
    for (int i = 0; i < 60; ++i) {
        g.w.peds[1].controls[kNeck] = 0.01f * static_cast<float>(i % 7);
        g.frame();
    }
    check(g.at(1, kNeck) < 0.1f, "a control the game animates is left to it");
    check(same(g.at(1, kBelly), 1.f), "the others stay held");
    std::vector<Control> got;
    check(g.peds.shape(1, 0, got) && got.size() == 1 && got[0].id == kBelly, "and it is no longer among the held");
    g.shape(1, {{kNeck, 0.4f}, {kBelly, -0.4f}});
    check(g.at(1, kNeck) < 0.1f, "the same set again does not start the fight anew");
    g.shape(1, {{kNeck, 0.5f}, {kBelly, -0.4f}});
    check(same(g.at(1, kNeck), 0.7f), "another value does, from the own value known");

    Game slow;
    slow.shape(1, {{kNeck, 0.4f}});
    for (int i = 0; i < 200; ++i) {
        slow.w.peds[1].controls[kNeck] = 0.2f;
        slow.frame(200);  // clothes put on again and again: 5 a second
    }
    check(same(slow.at(1, kNeck), 0.6f), "45 rewrites spread over more than 3 s are no fight");
}

void madeAnew() {
    Game g;
    g.shape(1, {{kNeck, 0.4f}});
    g.w.peds[1].store = 0x901;  // same ped, its controls made anew, our value with them
    g.frame();
    g.frame(600);
    check(same(g.at(1, kNeck), 0.6f), "our value that came along is not taken for the ped's own");
    g.w.peds[1].store = 0x902;
    g.w.peds[1].controls[kNeck] = 0.f;
    g.frame();
    g.w.peds[1].controls[kNeck] = 0.1f;  // its own value comes in a little later
    g.frame();
    check(same(g.at(1, kNeck), 0.1f), "nothing is written while the new controls settle");
    g.frame(600);
    check(same(g.at(1, kNeck), 0.5f), "then the offset goes on the new own value");
    g.peds.reset(1, 0);
    check(same(g.at(1, kNeck), 0.1f), "which is what comes back");
}

void size() {
    Game g;
    check(is(g.peds.setScale(2, 0, 1.04f, "r"), nullptr) && same(g.w.peds[2].size, 1.04f), "4 % taller");
    g.w.peds[2].size = 1.f;
    g.frame();
    check(same(g.w.peds[2].size, 1.04f), "held when the game copies its own back");
    for (int i = 0; i < 500; ++i) {
        g.w.peds[2].size = 1.f;
        g.frame();
    }
    check(same(g.w.peds[2].size, 1.04f), "for as long as it does");
    g.peds.setScale(2, 0, 0.95f, "r");
    check(same(g.w.peds[2].size, 0.95f), "another scale counts from the own size; below 1 works");
    g.peds.setScale(2, 0, 0.5f, "r");
    check(same(g.w.peds[2].size, kMinSize), "never below the smallest size the game gives a lead");
    g.peds.setScale(2, 0, 9.f, "r");
    check(same(g.w.peds[2].size, kMaxSize), "nor above the largest");
    g.peds.setScale(2, 0, 1.f, "r");
    check(same(g.w.peds[2].size, 1.f) && g.peds.count() == 0, "1.0 is the own size and lets go");
    g.peds.setScale(1, 0, 0.9f, "r");
    check(same(g.w.peds[1].size, 0.942f), "one who is at the smallest size stays there");
    check(is(g.peds.setScale(2, 0, 0.f, "r"), "bad value") && is(g.peds.setScale(2, 0, std::numeric_limits<float>::quiet_NaN(), "r"), "bad value"),
          "zero and not a number are refused");
    g.w.peds[2].size = 0.f;
    check(is(g.peds.setScale(2, 0, 1.1f, "r"), "not ready"), "a ped whose size cannot be read");

    const float m[16] = {1, 0, 0, 0, 0, 1, 0, -0.058f, 0, 0, 1, -0.058f, 5, 6, 7, 0};
    float n[16], less1 = 0;
    std::memcpy(n, m, sizeof n);
    check(sizePair(m, less1) && same(less1, -0.058f) && samePlace(m, n), "the size pair of a matrix");
    n[11] = 0.f;
    n[12] = 7.f;
    check(!sizePair(n, less1) && !samePlace(m, n), "two different spare slots, another place: not it");
    n[7] = n[11] = 1.f;
    check(!sizePair(n, less1), "nor a pair out of range");
}

void owners() {
    Game g;
    g.shape(1, {{kNeck, 0.4f}}, "clothes");
    g.peds.setScale(1, 0, 1.05f, "creator");
    g.shape(2, {{kNeck, 0.3f}}, "creator");
    g.peds.resourceStopped("creator");
    check(same(g.at(1, kNeck), 0.6f) && same(g.w.peds[1].size, 0.942f) && same(g.at(2, kNeck), 0.f), "a resource that stops takes back only its own");
    check(g.peds.count() == 1, "and the peds it alone held are let go");
    g.shape(2, {{kNeck, 0.3f}});
    g.peds.clear();
    check(same(g.at(1, kNeck), 0.2f) && same(g.at(2, kNeck), 0.f) && g.peds.count() == 0, "all of it goes back at the end");

    g.shape(2, {{kNeck, 0.3f}});
    g.w.peds[2].object = 0x201;  // the reference is another ped now
    g.w.peds[2].controls[kNeck] = 0.05f;
    g.frame();
    check(same(g.at(2, kNeck), 0.05f) && g.peds.count() == 0, "a ped replaced: let go, the new one not written");
    g.shape(2, {{kNeck, 0.3f}});
    g.w.peds.erase(2);
    g.frame();
    check(g.peds.count() == 0 && !g.w.peds.count(2), "a ped gone: let go");

    g.w.peds[3] = g.w.peds[1];  // two references to one ped
    g.shape(1, {{kNeck, 0.1f}});
    g.shape(3, {{kNeck, 0.1f}});
    check(g.peds.count() == 1, "two references to one ped are one hold");

    Game many;
    for (uint64_t i = 10; i < 10 + kMaxPeds; ++i) {
        many.w.peds[i] = {{{kNeck, 0.f}}, 1.f, 0x1000 + i, 0x900};
        many.shape(i, {{kNeck, 0.1f}});
    }
    check(many.peds.count() == kMaxPeds && is(many.shape(1, {{kNeck, 0.1f}}), "too many peds"), "a bound on the peds held");
    many.w.peds.erase(10);
    many.frame();
    check(is(many.shape(1, {{kNeck, 0.1f}}), nullptr), "room again when one is gone");
}

}  // namespace

int main() {
    ids();
    names();
    holdAndRestore();
    refuses();
    fights();
    madeAnew();
    size();
    owners();
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails ? 1 : 0;
}
