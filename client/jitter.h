// How far behind the shared clock remote entities are drawn, and the clock they are drawn on: pure decisions, no game
// calls, so jitter_test.exe can check them without the game. vimp.cpp feeds them (vimp.ini adaptive_delay=, delay_ms=,
// delay_max_ms=).
//
//   - Lateness : how late the newest pose of a sender comes (the shared clock when it arrived minus its time). It is
//                its way to the server, the wait for the server's tick (up to 50 ms) and the way to us.
//   - target   : the delay that sender needs so that the pose after the moment we draw is (nearly) always here: its
//                lateness (90th percentile of the last ~3 s) plus one pose interval and a margin, never under delay_ms
//                (a LAN plays exactly as before) nor over delay_max_ms. With delay_ms=120 a player with a 60 ms ping
//                and another with 80 ms (one way 30 + 40, the tick 0-50) ran past their newest pose often: it was
//                carried forward by its velocity, then pulled back when the next one came (the copy shook).
//   - Delay    : one remote's delay, moved toward its sender's target a little each frame: up at 0.15 ms a ms (the
//                copy plays at 0.85x for a moment), down at 0.03 (1.03x). A step would make it jump.
//   - ClockSlew: the clock offset used to draw and to stamp what we send, moved toward the PING/PONG estimate at
//                0.05 ms a ms. A new quickest round trip moves the estimate a few ms at once: every remote jumped with
//                it (a car at 30 m/s: 15 cm for 5 ms). Past 250 ms off (the first PONG, a server restart) it is taken
//                at once.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

namespace jitter {

struct Params {
    int minMs = 120;          // delay_ms
    int maxMs = 400;          // delay_max_ms
    int intervalMs = 50;      // the senders' pose interval (20 Hz)
    int marginMs = 10;
    float pct = 0.9f;         // of the last `window` latenesses
    size_t window = 60;       // ~3 s of poses at 20 Hz
    float riseRate = 0.15f;   // ms of delay per ms while it goes up
    float fallRate = 0.03f;   // and while it comes down
    int stallMs = 150;        // delay_stall_ms: see ownStall (0: every pose counts, as before)
};

// Our own pass came `passGapMs` after the one before (the game stood still: loading, a hitch). What it reads waited for
// us, not on the network: it is not counted as lateness. Counted, one 1.7 s hitch of ours took the delay of a sender on
// a 2 ms ping to 400 ms, and it took ~10 s to come down (12-12, while the game loaded).
inline bool ownStall(uint64_t passGapMs, const Params& k) {
    return k.stallMs > 0 && passGapMs > static_cast<uint64_t>(k.stallMs);
}

struct Lateness {
private:
    std::deque<int32_t> late;  // ms, newest last
    // Only the order statistic is shared across an owner's replicas: each replica still has its own interval and delay.
    // Owned by the game thread. Size scratch on receive; percentile reads never allocate, even after a window change.
    mutable std::vector<int32_t> scratch;
    mutable size_t cachedRank = static_cast<size_t>(-1);
    mutable int32_t cachedValue = 0;

public:
    uint64_t lastAt = 0;       // when the newest came (our clock)

    void add(int32_t ms, uint64_t now, size_t window) {
        // A pose from a stalled sender (seconds late) says nothing of the network: capped, so one stall does not
        // hold the delay at its maximum for the next 3 s.
        late.push_back(std::max<int32_t>(-1000, std::min<int32_t>(ms, 1000)));
        while (late.size() > window) late.pop_front();
        if (scratch.size() < late.size()) scratch.resize(late.size());
        cachedRank = static_cast<size_t>(-1);  // two packets can have the same local timestamp
        lastAt = now;
    }

    // A percentile (0..1) of the last latenesses, for the log; INT32_MIN with fewer than 5.
    int32_t pct(float q) const {
        if (late.size() < 5) return INT32_MIN;
        const size_t i = static_cast<size_t>(q * static_cast<float>(late.size() - 1) + 0.5f);
        if (i != cachedRank) {
            auto end = std::copy(late.begin(), late.end(), scratch.begin());
            std::nth_element(scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(i), end);
            cachedValue = scratch[i];
            cachedRank = i;
        }
        return cachedValue;
    }

    // The delay this sender needs (ms). No poses yet: delay_ms.
    int target(const Params& k) const {
        const int32_t lateness = pct(k.pct);
        if (lateness == INT32_MIN) return k.minMs;
        int want = lateness + k.intervalMs + k.marginMs;
        return std::max(k.minMs, std::min(want, k.maxMs));
    }
};

// A sender's pose interval: the median of the last 15 gaps between its poses as they come (only a pose newer than all
// before it counts). 50 ms for a player at 20 Hz, 100 for a person shared at npc_rate 10. One lost pose makes one gap
// of 100, which the median does not follow.
//   add() also tells when poses were lost (the sync: log). With adaptive_delay off a person shared at 10 Hz drawn with
//   a player's delay_ms ran past its newest pose half the time (carried forward by its velocity, then pulled back when
//   the next came: it shook); extraMs() is the delay it needs on top (the adaptive delay uses senderInterval instead).
struct Interval {
    static constexpr int kKept = 15;
    uint16_t ring[kKept] = {};
    int n = 0, at = 0;
    int ms = 50;

    // The newest pose came `gapMs` after the one before; true: poses were lost between them (over 1.5x the interval).
    bool add(int32_t gapMs) {
        if (gapMs <= 0 || gapMs > 2000) return false;
        ring[at] = static_cast<uint16_t>(gapMs);
        at = (at + 1) % kKept;
        if (n < kKept) ++n;
        if (n >= 5) {
            uint16_t v[kKept];
            std::copy(ring, ring + n, v);
            std::nth_element(v, v + n / 2, v + n);
            ms = v[n / 2];
        }
        return n >= 5 && gapMs * 2 > ms * 3 + 20;  // not before the interval is known (a 10 Hz sender's first gaps)
    }

    int extraMs(const Params& k) const {
        int e = ms - k.intervalMs;
        return e < 0 ? 0 : e > 200 ? 200 : e;
    }
};

struct Delay {
    float ms = -1;      // -1: not set yet
    uint64_t at = 0;

    // Once a frame; returns the delay to draw with now.
    float step(float target, uint64_t now, const Params& k) {
        if (ms < 0) {
            ms = target;  // a new remote starts where its sender needs it
        } else {
            float dt = at && now > at ? static_cast<float>(std::min<uint64_t>(now - at, 100)) : 0.f;
            if (target > ms) ms = std::min(target, ms + dt * k.riseRate);
            else ms = std::max(target, ms - dt * k.fallRate);
        }
        at = now;
        return ms;
    }
};

struct ClockSlew {
    double offset = 0;  // ms, added to our clock
    bool have = false;
    uint64_t at = 0;
    double rate = 0.05;    // ms per ms
    double snapMs = 250;   // further off than this: taken at once

    // Once a frame, with the estimate as it is now (wire::ClockSync::offset).
    void step(int64_t want, uint64_t now) {
        double w = static_cast<double>(want);
        if (!have || std::fabs(w - offset) > snapMs) {
            offset = w;
        } else {
            double dt = at && now > at ? static_cast<double>(std::min<uint64_t>(now - at, 100)) : 0.0;
            double d = w - offset, most = dt * rate;
            offset += d > most ? most : d < -most ? -most : d;
        }
        have = true;
        at = now;
    }

    uint32_t serverNow(uint64_t now) const {
        return static_cast<uint32_t>(static_cast<int64_t>(now) + static_cast<int64_t>(std::llround(offset)));
    }
};

// How often a sender really sends (ms), from the times on its last poses (its clock, oldest first): the median gap
// of the last ~20, gaps of 500 ms or more (a pause) left out, 5..100 (vimp_pose_hz goes up to 128, 7.8 ms; 20 was the
// floor up to 60 Hz and drew a 128 Hz sender 12 ms further back than it is). Too few poses: 50 (20 Hz, the default).
// On a server with vimp_pose_hz 30 a player on an older client still sends every 50 ms; using our own 33 ms for it
// drew it 17 ms too close to its newest pose.
inline int senderInterval(const uint32_t* times, size_t n) {
    if (n < 6) return 50;
    int gaps[24];
    int m = 0;
    for (size_t i = n - std::min<size_t>(n, 21) + 1; i < n && m < 24; ++i) {
        int32_t d = static_cast<int32_t>(times[i] - times[i - 1]);
        if (d > 0 && d < 500) gaps[m++] = d;
    }
    if (m < 4) return 50;
    std::nth_element(gaps, gaps + m / 2, gaps + m);
    return std::max(5, std::min(gaps[m / 2], 100));
}

}  // namespace jitter
