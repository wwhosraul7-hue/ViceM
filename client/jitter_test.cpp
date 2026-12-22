// jitter_test: the pure decisions of jitter.h (the adaptive playback delay and the clock slew), no game.
// A sender at 20 Hz, a server that ticks at 20 Hz, a network with delay and jitter, and a receiver drawing at 60 fps:
// how many frames are past the newest pose (drawn from a guess) with delay_ms alone and with the adaptive delay.
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <deque>
#include <random>
#include <utility>

#include "jitter.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(c)) {                                                               \
            ++g_failed;                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                         \
    } while (0)

using namespace jitter;

static void latenessTests() {
    Params k;
    Lateness l;
    CHECK(l.target(k) == k.minMs);  // nothing yet: delay_ms
    for (int i = 0; i < 60; ++i) l.add(20, 0, k.window);
    CHECK(l.target(k) == k.minMs);  // a LAN: 20 + 50 + 10 under 120, as before
    for (int i = 0; i < 60; ++i) l.add(150, 0, k.window);
    CHECK(l.target(k) == 150 + k.intervalMs + k.marginMs);
    for (int i = 0; i < 60; ++i) l.add(900, 0, k.window);
    CHECK(l.target(k) == k.maxMs);  // never over delay_max_ms
    // One stall in 60 (a pose 5 s late) moves nothing: the 90th percentile.
    Lateness s;
    for (int i = 0; i < 59; ++i) s.add(40, 0, k.window);
    s.add(5000, 0, k.window);
    CHECK(s.target(k) == k.minMs);
    CHECK(s.pct(1.0f) == 1000);  // capped
}

// Compare the exact target against a fully sorted reference after each mutation and on repeated reads of the
// same owner. Include overwrites with identical arrival times, changing windows, and replicas at different rates.
static void sharedLatenessTests() {
    std::mt19937 rng(41);
    Params k;
    Lateness owner;
    std::deque<int32_t> history;
    bool same = true;
    bool complete = true;
    for (unsigned step = 0; step < 2400; ++step) {
        const size_t windows[] = {60, 10, 4, 120, 0, 64};
        k.window = windows[(step / 170) % 6];
        const int32_t ms = static_cast<int32_t>(rng() % 2401) - 1200;
        owner.add(ms, step / 8, k.window);
        history.push_back(std::clamp<int32_t>(ms, -1000, 1000));
        while (history.size() > k.window) history.pop_front();
        std::vector<int32_t> sorted(history.begin(), history.end());
        std::sort(sorted.begin(), sorted.end());
        for (float q : {0.9f, 0.9f, 0.5f, 0.9f, 0.0f, 1.0f}) {
            k.pct = q;
            int32_t expected = INT32_MIN;
            if (sorted.size() >= 5)
                expected = sorted[static_cast<size_t>(q * static_cast<float>(sorted.size() - 1) + 0.5f)];
            same &= owner.pct(q) == expected;
            for (int interval : {8, 33, 50, 100}) {
                k.intervalMs = interval;
                k.marginMs = static_cast<int>(step % 15);
                k.minMs = 50 + static_cast<int>(step % 120);
                k.maxMs = 200 + static_cast<int>(step % 200);
                int want = expected == INT32_MIN ? k.minMs :
                    std::clamp(expected + interval + k.marginMs, k.minMs, k.maxMs);
                complete &= owner.target(k) == want;
            }
        }
    }
    CHECK(same);
    CHECK(complete);
}

static void delayTests() {
    Params k;
    Delay d;
    CHECK(d.step(200, 1000, k) == 200);  // starts at its target
    // Up: 0.15 ms a ms; never past the target.
    float v = d.step(300, 1100, k);
    CHECK(v > 214.9f && v < 215.1f);
    for (uint64_t t = 1100; t < 3000; t += 16) v = d.step(300, t, k);
    CHECK(v == 300);
    // Down: 0.03 ms a ms.
    v = d.step(120, 3100, k);
    CHECK(v > 296.9f && v < 297.1f);
    // A long frame (a stall) counts as 100 ms at most.
    v = d.step(120, 13100, k);
    CHECK(v > 293.9f && v < 294.1f);
}

static void slewTests() {
    ClockSlew c;
    c.step(5000, 100);
    CHECK(c.offset == 5000);  // the first: at once
    c.step(5010, 200);        // 10 ms more: 0.05 ms a ms, 5 ms in 100 ms
    CHECK(c.offset > 5004.9 && c.offset < 5005.1);
    c.step(5010, 300);
    CHECK(c.offset > 5009.9 && c.offset < 5010.1);
    c.step(9000, 400);        // a server restart: at once
    CHECK(c.offset == 9000);
    // Monotonic while it slews back: drawing never goes back in time.
    ClockSlew m;
    m.step(1000, 0);
    uint32_t prev = m.serverNow(0);
    bool mono = true;
    for (uint64_t t = 16; t < 2000; t += 16) {
        m.step(800, t);  // 200 ms less (under the snap)
        uint32_t s = m.serverNow(t);
        if (static_cast<int32_t>(s - prev) < 0) mono = false;
        prev = s;
    }
    CHECK(mono);
}

// The network: `oneWayMs` each way plus up to `jitterMs`, the server's 20 Hz tick in between (it forwards each pose
// at its next tick), `lossPct` lost. Frames at 60 fps; the share of frames past the newest pose.
// instant: the server sends each pose on as it comes (vimp_relay instant), not at its next tick. minMs: delay_ms.
static double starvedShare(bool adaptive, int oneWayMs, int jitterMs, int lossPct, unsigned seed, float* meanDelay = nullptr,
                           bool instant = false, int minMs = 120) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> jit(0, jitterMs), loss(0, 99);
    Params k;
    k.minMs = minMs;
    std::deque<std::pair<uint64_t, uint32_t>> inFlight;  // (arrives at, pose time), in send order
    Lateness late;
    Delay d;
    uint32_t newest = 0;
    bool any = false;
    int frames = 0, starved = 0;
    double delaySum = 0;
    for (uint64_t now = 0; now < 30000; ++now) {
        if (now % 50 == 17) {  // the sender: not in step with the tick
            uint64_t atServer = now + static_cast<uint64_t>(oneWayMs + jit(rng));
            uint64_t tick = instant ? atServer : (atServer / 50 + 1) * 50;
            uint64_t arrive = tick + static_cast<uint64_t>(oneWayMs + jit(rng));
            if (loss(rng) >= lossPct) inFlight.push_back({arrive, static_cast<uint32_t>(now)});
        }
        for (auto it = inFlight.begin(); it != inFlight.end();) {
            if (it->first <= now) {
                if (!any || static_cast<int32_t>(it->second - newest) > 0) {
                    newest = it->second;
                    any = true;
                    late.add(static_cast<int32_t>(now - it->second), now, k.window);
                }
                it = inFlight.erase(it);
            } else {
                ++it;
            }
        }
        if (now % 16 == 0 && any && now > 3000) {
            float ms = adaptive ? d.step(static_cast<float>(late.target(k)), now, k) : static_cast<float>(k.minMs);
            uint32_t draw = static_cast<uint32_t>(now) - static_cast<uint32_t>(ms);
            ++frames;
            delaySum += ms;
            if (static_cast<int32_t>(draw - newest) > 0) ++starved;
        }
    }
    if (meanDelay) *meanDelay = static_cast<float>(delaySum / frames);
    return frames ? static_cast<double>(starved) / frames : 1.0;
}

static void networkTests() {
    // A LAN (5 ms each way, 5 of jitter): the adaptive delay stays at delay_ms and changes nothing.
    float lanDelay = 0;
    double lanFixed = starvedShare(false, 5, 5, 0, 1), lanAdaptive = starvedShare(true, 5, 5, 0, 1, &lanDelay);
    std::printf("lan: %.1f %% of frames past the newest pose with delay_ms, %.1f %% adaptive (delay %.0f ms)\n", lanFixed * 100,
                lanAdaptive * 100, lanDelay);
    CHECK(lanDelay < 121.f);
    CHECK(lanAdaptive <= lanFixed + 0.001);
    // Nearby players over the internet (25 ms each way, 20 of jitter, 1 % loss).
    float nearDelay = 0;
    double nearFixed = starvedShare(false, 25, 20, 1, 3), nearAdaptive = starvedShare(true, 25, 20, 1, 3, &nearDelay);
    std::printf("near: %.1f %% of frames past the newest pose with delay_ms, %.1f %% adaptive (delay %.0f ms)\n", nearFixed * 100,
                nearAdaptive * 100, nearDelay);
    CHECK(nearAdaptive <= nearFixed);
    CHECK(nearAdaptive < 0.05);
    // The internet (45 ms each way, 30 of jitter, 3 % loss): with 120 ms the copy runs dry often.
    float netDelay = 0;
    double netFixed = starvedShare(false, 45, 30, 3, 2), netAdaptive = starvedShare(true, 45, 30, 3, 2, &netDelay);
    std::printf("internet: %.1f %% of frames past the newest pose with delay_ms, %.1f %% adaptive (delay %.0f ms)\n",
                netFixed * 100, netAdaptive * 100, netDelay);
    CHECK(netFixed > 0.30);
    CHECK(netAdaptive < 0.05);
    CHECK(netDelay < 300.f);
    // vimp_relay instant (no wait for the server's tick) and delay_ms=70 (the new default): the copy is drawn closer to
    // now, and adaptive_delay still keeps it fed.
    struct Net { const char* name; int oneWay, jitter, loss; unsigned seed; } nets[] = {
        {"lan", 5, 5, 0, 1}, {"near", 25, 20, 1, 3}, {"internet", 45, 30, 3, 2}};
    for (auto& n : nets) {
        float before = 0, after = 0;
        double sBefore = starvedShare(true, n.oneWay, n.jitter, n.loss, n.seed, &before);
        double sAfter = starvedShare(true, n.oneWay, n.jitter, n.loss, n.seed, &after, true, 70);
        std::printf("%s, adaptive: tick + delay_ms 120: delay %.0f ms, %.1f %% past the newest pose; instant + 70: %.0f ms, %.1f %%\n",
                    n.name, before, sBefore * 100, after, sAfter * 100);
        CHECK(after + 15.f < before);
        CHECK(sAfter < 0.05);
    }
}

// delay_stall_ms: poses read in a pass that came after a hitch of our own are not lateness.
void stallTests() {
    jitter::Params k;
    k.minMs = 70;
    jitter::Lateness counted, skipped;
    uint64_t now = 0;
    for (int i = 0; i < 60; ++i) {
        now += 50;
        counted.add(5, now, k.window);
        skipped.add(5, now, k.window);
    }
    // A 1.7 s hitch: the 34 poses that waited are read at once, 0 to 1.7 s late.
    uint64_t gap = 1700;
    for (int i = 0; i < 34; ++i) {
        int32_t late = static_cast<int32_t>(gap) - 50 * i;
        counted.add(late, now + gap, k.window);
        if (!jitter::ownStall(gap, k)) skipped.add(late, now + gap, k.window);
    }
    CHECK(counted.target(k) == k.maxMs);
    CHECK(skipped.target(k) < 150);
    CHECK(!jitter::ownStall(33, k));       // a frame at 30 fps
    CHECK(jitter::ownStall(549, k));
    jitter::Params off = k;
    off.stallMs = 0;
    CHECK(!jitter::ownStall(5000, off));   // delay_stall_ms=0: as before
}

void intervalTests() {
    std::vector<uint32_t> t;
    for (uint32_t i = 0; i < 30; ++i) t.push_back(1000 + i * 50);
    CHECK(jitter::senderInterval(t.data(), t.size()) == 50);     // 20 Hz
    t.clear();
    for (uint32_t i = 0; i < 30; ++i) t.push_back(1000 + i * 33 + (i % 3 == 0 ? 1 : 0));
    CHECK(jitter::senderInterval(t.data(), t.size()) == 33 || jitter::senderInterval(t.data(), t.size()) == 34);  // 30 Hz
    CHECK(jitter::senderInterval(t.data(), 3) == 50);            // too few: the default
    t.clear();
    for (uint32_t i = 0; i < 30; ++i) t.push_back(1000 + (i * 1000) / 128);  // 128 Hz: 7 and 8 ms
    CHECK(jitter::senderInterval(t.data(), t.size()) == 8);
    t.clear();
    for (uint32_t i = 0; i < 30; ++i) t.push_back(1000 + i * 2);  // faster than any vimp_pose_hz: the floor
    CHECK(jitter::senderInterval(t.data(), t.size()) == 5);
    t.clear();
    for (uint32_t i = 0; i < 20; ++i) t.push_back(5000 + i * 50 + (i >= 10 ? 2000 : 0));  // a 2 s pause in the middle
    CHECK(jitter::senderInterval(t.data(), t.size()) == 50);     // the pause is not a rate
    t.clear();
    for (uint32_t i = 0; i < 20; ++i) t.push_back(0xFFFFFF00u + i * 50);  // the clock wraps
    CHECK(jitter::senderInterval(t.data(), t.size()) == 50);
}

// jitter::Interval: the sender's pose interval from the gaps between its poses, and the delay it needs over a player's.
static void gapTests() {
    jitter::Params k;
    jitter::Interval player, person;
    for (int i = 0; i < 20; ++i) player.add(i % 2 ? 44 : 56);  // 20 Hz from a game at 45 fps
    CHECK(player.ms >= 44 && player.ms <= 56);
    CHECK(player.extraMs(k) <= 6);
    int lost = 0;
    for (int i = 0; i < 20; ++i) lost += person.add(i == 10 ? 200 : 100) ? 1 : 0;  // npc_rate 10, one pose lost
    CHECK(person.ms == 100);
    CHECK(person.extraMs(k) == 50);
    CHECK(lost == 1);
    jitter::Interval p2;
    for (int i = 0; i < 20; ++i) p2.add(50);
    CHECK(!p2.add(60) && p2.add(100));  // a late pose is no loss; one missing is
    CHECK(!p2.add(0) && !p2.add(-5) && !p2.add(5000));  // a repeat, out of order, a stall: not counted
    jitter::Interval slow;
    for (int i = 0; i < 20; ++i) slow.add(1000);
    CHECK(slow.extraMs(k) == 200);  // capped
}

int main() {
    intervalTests();
    gapTests();
    stallTests();
    latenessTests();
    sharedLatenessTests();
    delayTests();
    slewTests();
    networkTests();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
