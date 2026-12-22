// mapper_test: mapper.h (map files of resources and the props they place by distance), against a fake game.
// No game, no server. The model key of the windsock is what GTA6 Mapper's MapLoader computes for that name.
#include "mapper.h"

#include <cstdio>
#include <functional>
#include <set>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

// What the game would do: every create works unless `refuse` holds the model; the game can drop a prop on its own.
struct FakeGame {
    uint64_t next = 1;
    std::set<uint64_t> alive;
    std::set<uint64_t> refuse;
    std::multiset<uint64_t> hidden;
    int creates = 0;
    std::set<uint64_t> loading;               // models that answer "not yet" once
    std::function<void()> during;             // runs inside create, as another fiber would while the game waits
    int create(const mapper::Item& it, mapper::Handle& h) {
        ++creates;
        if (during) {
            auto f = std::move(during);
            during = nullptr;
            f();
        }
        if (refuse.count(it.model)) return -1;
        if (loading.erase(it.model)) return 0;
        h.a = next++;
        h.b = it.model;
        alive.insert(h.a);
        return 1;
    }
    void remove(mapper::Handle& h) {
        alive.erase(h.a);
        h = {};
    }
    bool exists(const mapper::Handle& h) const { return alive.count(h.a) != 0; }
    void hide(const mapper::Hide& x) { hidden.insert(x.model); }
    void restore(const mapper::Hide& x) {
        auto f = hidden.find(x.model);
        if (f != hidden.end()) hidden.erase(f);
    }
};

static void run(mapper::Runtime& rt, FakeGame& g, const float me[3], int ticks, bool on = true) {
    for (int i = 0; i < ticks; ++i) rt.tick(g, me, on);
}

int main() {
    using namespace mapper;
    check(name64("prop_barrier_windsock_01a") == 7093332492623251408ull, "name64 of the windsock");
    check(name64("PROP_Barrier_Windsock_01A") == name64("prop_barrier_windsock_01a"), "name64 ignores case");
    check(name64("") != name64("a"), "name64 of nothing and of a");

    // .rmp, every version and line kind.
    const char* rmp =
        "MAPLOADER_WORLD 3\n"
        "A 1 7093332492623251408 10 20 30 90 0 prop_barrier_windsock_01a\n"
        "A 2 123 1 2 3 0 1 some_car\n"
        "P 3 456 100 0 0 45 0 prop_a 0 1 80\n"
        "H 4 prop_bin_01a 5 5 5 0.5\n"
        "R 5 prop_bench_01a 7 7 7 0.4 0 7 7 7 180 0 prop_bench_01a\n"
        "X nonsense\n"
        "A 6 nan 1 1 1 0 0 bad\n";
    Map m = parseRmp(rmp);
    check(m.items.size() == 3, "rmp: three props (A, P, and the R's own)");
    check(m.vehicles == 1, "rmp: the vehicle is left out");
    check(m.hides.size() == 2, "rmp: two hides (H and R)");
    check(!m.error.empty(), "rmp: bad lines are counted");
    if (m.items.size() == 3) {
        check(m.items[0].model == 7093332492623251408ull && m.items[0].pos[0] == 10 && m.items[0].rot[2] == 90, "rmp: A line");
        check(m.items[1].model == 456 && !m.items[1].collision && m.items[1].lod == 80, "rmp: P line settings");
        check(m.items[2].model == name64("prop_bench_01a") && m.items[2].rot[2] == 180, "rmp: R with 0 puts the same model");
    }
    if (m.hides.size() == 2) {
        check(m.hides[0].model == name64("prop_bin_01a") && m.hides[0].radius == 0.5f, "rmp: H line");
    }
    check(parseRmp("hello\nA 1 1 0 0 0 0 0 x\n").items.empty(), "rmp: no header, nothing");

    // IMZ XML.
    const char* imz =
        "<IMZMap version=\"1\">\n"
        "  <Item kind=\"prop\" model=\"prop_a\" key=\"0x1F\" x=\"1\" y=\"2\" z=\"3\" pitch=\"10\" roll=\"0\" yaw=\"270\" frozen=\"false\" collision=\"true\" visible=\"true\" invincible=\"false\"/>\n"
        "  <Item kind=\"vehicle\" key=\"0x20\" x=\"0\" y=\"0\" z=\"0\"/>\n"
        "  <Hide model=\"x\" key=\"0x30\" x=\"4\" y=\"5\" z=\"6\" radius=\"0.7\"/>\n"
        "</IMZMap>\n";
    Map x = parse("maps/a.xml", imz);
    check(x.items.size() == 1 && x.vehicles == 1 && x.hides.size() == 1, "imz: one prop, one vehicle out, one hide");
    if (x.items.size() == 1) {
        check(x.items[0].model == 0x1F && x.items[0].rot[0] == 10 && x.items[0].rot[2] == 270, "imz: key and angles");
        check(!x.items[0].frozen && !x.items[0].invincible && x.items[0].collision, "imz: flags");
    }
    check(!parse("maps/a.json", "{}").error.empty(), "unknown format");
    check(parse("maps/a.txt", rmp).items.size() == 3, "format by content");

    // Runtime: a line of props every 10 m along x, from 0 to 990.
    Map line;
    for (int i = 0; i < 100; ++i) {
        Item it;
        it.model = 1000 + i;
        it.pos[0] = float(i * 10);
        line.items.push_back(it);
    }
    Hide hd;
    hd.model = 77;
    hd.pos[0] = 0;
    line.hides.push_back(hd);

    Runtime rt;
    FakeGame g;
    std::string why;
    check(rt.load("res", "maps/line.rmp", line, &why), "load");
    check(rt.maps() == 1 && rt.items() == 100, "one map, 100 props");
    float me[3] = {0, 0, 0};
    run(rt, g, me, 1);
    check(g.alive.size() + g.hidden.size() <= rt.set.opsPerTick, "at most opsPerTick a tick");
    run(rt, g, me, 50);
    // Within 150 m of 0: x = 0..140 (15 props).
    check(g.alive.size() == 15, "props within 150 m are made");
    check(g.hidden.count(77) == 1, "the hide near us is on");

    // Walk to x = 500: 360..640 inside 150 m makes 29 at most; those < 300 (further than 200 m) go.
    me[0] = 500;
    run(rt, g, me, 100);
    check(g.alive.size() == 29, "after walking: the 29 props within 150 m");
    check(g.hidden.empty(), "the hide far behind is restored");

    // Hysteresis: at 170 m a made prop stays, a new one is not made.
    {
        Runtime r2;
        FakeGame g2;
        Map one;
        Item it;
        it.model = 5;
        one.items.push_back(it);
        r2.load("r", "f", one);
        float p[3] = {100, 0, 0};
        run(r2, g2, p, 3);
        check(g2.alive.size() == 1, "made at 100 m");
        p[0] = 170;
        run(r2, g2, p, 3);
        check(g2.alive.size() == 1, "kept at 170 m");
        p[0] = 210;
        run(r2, g2, p, 3);
        check(g2.alive.empty(), "removed past 200 m");
        p[0] = 170;
        run(r2, g2, p, 3);
        check(g2.alive.empty(), "not made again at 170 m");
        // The game drops it: made again.
        p[0] = 0;
        run(r2, g2, p, 3);
        check(g2.alive.size() == 1, "made again near");
        g2.alive.clear();
        run(r2, g2, p, 3);
        check(g2.alive.size() == 1, "made again after the game dropped it");
    }

    // The cap: near props displace far ones.
    {
        Runtime r3;
        r3.set.maxLive = 5;
        FakeGame g3;
        r3.load("r", "f", line);
        float p[3] = {0, 0, 0};
        run(r3, g3, p, 20);
        check(g3.alive.size() == 5, "never over maxLive");
        check(r3.count.displaced == 0, "nothing displaced while standing");
        p[0] = 60;  // 10..140 m away: the ones at 0 and 10 are further than new ones at 70..100
        run(r3, g3, p, 40);
        check(g3.alive.size() == 5, "still maxLive after moving");
        check(r3.count.displaced > 0, "near props took the place of far ones");
    }

    // Refused models wait before trying again.
    {
        Runtime r4;
        FakeGame g4;
        Map one;
        Item it;
        it.model = 9;
        one.items.push_back(it);
        g4.refuse.insert(9);
        r4.load("r", "f", one);
        float p[3] = {0, 0, 0};
        run(r4, g4, p, 30);
        check(g4.creates == 1, "a refused model is not asked again every tick");
        run(r4, g4, p, 600);
        check(g4.creates == 2, "it is asked again later");
        // A model still loading is asked again soon, and is no failure.
        Runtime r5;
        FakeGame g5;
        Map two;
        it.model = 11;
        two.items.push_back(it);
        g5.loading.insert(11);
        r5.load("r", "f", two);
        run(r5, g5, p, 15);
        check(g5.alive.size() == 1 && r5.count.failed == 0 && r5.count.loading == 1, "a loading model is made a few ticks later");
        // A resource stopped while the game is making one of its props: done at the next tick, nothing left.
        Runtime r6;
        FakeGame g6;
        r6.load("r", "f", line);
        g6.during = [&] { r6.unload("r"); };
        run(r6, g6, p, 1);
        check(r6.maps() == 1 && r6.waiting() == 1, "the unload waits for the tick to end");
        run(r6, g6, p, 20);
        check(r6.maps() == 0 && g6.alive.empty(), "then everything goes");
    }

    // Unload and off: everything goes, the hide comes back.
    me[0] = 0;
    run(rt, g, me, 100);
    check(!g.alive.empty() && g.hidden.size() == 1, "back at the start");
    run(rt, g, me, 50, false);
    check(g.alive.empty() && g.hidden.empty(), "off: all removed and restored");
    run(rt, g, me, 50);
    rt.unload("res");
    check(rt.maps() == 0, "unloaded");
    run(rt, g, me, 50);
    check(g.alive.empty() && g.hidden.empty(), "unload: all removed and restored");
    check(rt.live() == 0, "nothing live");

    // Nothing to place, and too many.
    Map empty;
    check(!rt.load("r", "f", empty, &why) && !why.empty(), "an empty map is refused");

    if (g_fail) {
        std::printf("%d failed\n", g_fail);
        return 1;
    }
    std::printf("mapper_test: ok\n");
    return 0;
}
