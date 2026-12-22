// The server's clock and weather (world_sync=1, with a server whose vimp_world is on; docs/PROTOCOL.md, KIND_WORLD).
// Included by vimp.cpp inside its anonymous namespace.
//
// The server says the time of day and how fast it runs (or that there is no clock: each game keeps its own), the
// weather and how long a change of it takes (KIND_WORLD: on joining, every 30 s and on each change). Once a second
// the game's clock is set when it is 2 minutes or more off (or the server's stands still) and the weather is said
// again (the game's own scripts change it now and then). A new weather comes in over the blend's seconds
// (SET_CURR_WEATHER_STATE, each frame), else at once. A resource that sets the time or weather itself
// (vimp-timeweather, the trainer) wins: while one did in the last 10 s, this sets nothing.
#pragma once

namespace wsync {

constexpr uint8_t KIND_HELLO_WORLD = 39, KIND_WORLD = 40;
constexpr uint64_t kYieldMs = 10000;
constexpr uint64_t kSetCurrWeatherState = 0x5E2192A205C1C357ull;

struct World {
    bool have = false;
    uint64_t at = 0;              // when it came (nowMs)
    double minute = 0;            // minute of the day then
    uint16_t msPerMinute = 2000;  // 0: stands still
    bool noClock = false;         // each game keeps its own clock
    uint32_t weather = 0;         // 0: the game's own
    uint16_t blendS = 0;
};
World g_w;
uint64_t g_appliedAt = 0;
bool g_yielded = false, g_broken = false, g_paused = false, g_force = true;
uint16_t g_scaleSet = 0;
// The weather we last put on (0: none yet), and a change coming in: from, to, since when, how long.
uint32_t g_shown = 0;
struct Blend {
    uint32_t from = 0, to = 0;
    uint64_t since = 0, ms = 0;
} g_blend;
// Counters for the minute's line.
uint64_t g_sumAt = 0;
int g_clockSets = 0, g_weatherChanges = 0, g_yields = 0;

void hello() {
    if (g_cfg.worldSync) sendBlob(KIND_HELLO_WORLD, {});
}

void unpause() {
    if (!g_paused) return;
    __try { vh::invoke<void>(0x6D40C881B2E5A6F3ull, FALSE, FALSE); } __except (EXCEPTION_EXECUTE_HANDLER) {}  // PAUSE_CLOCK
    g_paused = false;
}

// We join (again): nothing said yet; a clock we stopped runs again.
void reset() {
    unpause();
    g_w = World{};
    g_blend = Blend{};
    g_force = true;
}

bool onBlob(uint8_t kind, const std::vector<uint8_t>& b, uint64_t now) {
    if (kind != KIND_WORLD) return false;
    if (b.size() < 10 || b[0] > 23 || b[1] > 59 || b[2] > 59) return true;
    World w;
    w.have = true;
    w.at = now;
    w.minute = b[0] * 60.0 + b[1] + b[2] / 60.0;
    w.noClock = (b[3] & 2) != 0;
    w.msPerMinute = (b[3] & 1) ? 0 : static_cast<uint16_t>(b[4] | b[5] << 8);
    std::memcpy(&w.weather, b.data() + 6, 4);
    w.blendS = b.size() >= 12 ? static_cast<uint16_t>(b[10] | b[11] << 8) : 0;
    if (!g_w.have || w.weather != g_w.weather || w.msPerMinute != g_w.msPerMinute || w.noClock != g_w.noClock)
        logf("world: the server's clock %s, weather 0x%08X (a change takes %u s)%s",
             w.noClock ? "none (each game keeps its own)"
                       : (std::to_string(b[0]) + ":" + (b[1] < 10 ? "0" : "") + std::to_string(b[1]) +
                          (w.msPerMinute ? ", " + std::to_string(w.msPerMinute) + " ms a game minute" : ", stands still"))
                             .c_str(),
             w.weather, w.blendS, g_cfg.worldSync ? "" : " (world_sync=0: not applied)");
    g_w = w;
    g_appliedAt = 0;  // at once
    return true;
}

// The server's minute of the day at `now`.
double minuteNow(uint64_t now) {
    double m = g_w.minute;
    if (g_w.msPerMinute) m += static_cast<double>(now - g_w.at) / g_w.msPerMinute;
    return std::fmod(m, 1440.0);
}

bool applyClock(int h, int m, int s, bool setClock, bool frozen, uint16_t scale) {
    __try {
        if (scale && scale != g_scaleSet && nativeExists(0xB7253097FB1124C7ull)) {
            vh::invoke<void>(0xB7253097FB1124C7ull, static_cast<int>(scale));  // _SET_MILLISECONDS_PER_GAME_MINUTE
            g_scaleSet = scale;
        }
        if (setClock) vh::invoke<void>(0x04D21127C5AD3A60ull, h, m, s, FALSE);  // SET_CLOCK_TIME
        vh::invoke<void>(0x6D40C881B2E5A6F3ull, frozen ? TRUE : FALSE, FALSE);  // PAUSE_CLOCK
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool sayWeather(uint32_t weather) {
    __try {
        vh::invoke<void>(0x01F6A4A5A6E8B0E5ull, weather, TRUE, FALSE, TRUE, 0.0f, FALSE, FALSE);  // SET_WEATHER_TYPE
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool blendWeather(uint32_t from, uint32_t to, float share) {
    __try {
        vh::invoke<void>(kSetCurrWeatherState, from, to, share, TRUE);  // SET_CURR_WEATHER_STATE
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool clockNow(int& h, int& m) {
    __try {
        h = vh::invoke<int>(0x3D4E6E6637D30DF7ull);  // GET_CLOCK_HOURS
        m = vh::invoke<int>(0x47DC2440B1E9DDCEull);  // GET_CLOCK_MINUTES
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void off(const char* what) {
    g_broken = true;
    logf("world: off: %s failed (guarded)", what);
}

void summary(uint64_t now) {
    if (now - g_sumAt < 60000) return;
    if (g_sumAt && (g_clockSets || g_weatherChanges || g_yields))
        logf("world: last minute: clock set %d times, weather changed %d times, %s", g_clockSets, g_weatherChanges,
             g_yielded ? "a resource owns the world now" : g_yields ? "a resource took it and gave it back" : "the server's");
    g_sumAt = now;
    g_clockSets = g_weatherChanges = g_yields = 0;
}

// Every frame: a weather coming in moves on each frame; the rest once a second.
void step(uint64_t now) {
    if (!g_cfg.worldSync || !g_w.have || g_broken || g_myId < 0) return;
    summary(now);
    if (g_blend.to) {
        float share = g_blend.ms ? static_cast<float>(now - g_blend.since) / g_blend.ms : 1.f;
        if (share >= 1.f) {
            if (!sayWeather(g_blend.to)) return off("SET_WEATHER_TYPE");
            g_blend = Blend{};
        } else if (!blendWeather(g_blend.from, g_blend.to, share)) {
            logf("world: SET_CURR_WEATHER_STATE failed (guarded): weather changes at once from now on");
            g_w.blendS = 0;
            g_blend.ms = 0;
        }
    }
    if (g_appliedAt && now - g_appliedAt < 1000) return;
    g_appliedAt = now;
    if (scripts::worldTouchedAgoMs() < kYieldMs) {
        if (!g_yielded) {
            g_yielded = true;
            ++g_yields;
            g_blend = Blend{};
            logf("world: a resource sets the time or weather: it wins here (the server's clock waits)");
        }
        return;
    }
    if (g_yielded) {
        g_yielded = false;
        g_force = true;
        g_shown = 0;  // the resource put its own on: ours goes back at once
        logf("world: no resource set the time or weather for %llu s: the server's clock again", (unsigned long long)(kYieldMs / 1000));
    }
    if (g_w.noClock) {
        unpause();
    } else {
        double want = minuteNow(now);
        int h = static_cast<int>(want / 60) % 24, m = static_cast<int>(want) % 60;
        int s = static_cast<int>((want - std::floor(want)) * 60) % 60;
        int gh = 0, gm = 0;
        if (!clockNow(gh, gm)) return off("GET_CLOCK_HOURS");
        int diff = std::abs((gh * 60 + gm) - (h * 60 + m));
        if (diff > 720) diff = 1440 - diff;
        bool frozen = g_w.msPerMinute == 0;
        bool setClock = g_force || frozen || diff >= 2;
        if (!applyClock(h, m, s, setClock, frozen, g_w.msPerMinute)) return off("a clock native");
        if (setClock && !frozen) ++g_clockSets;
        if (setClock && !frozen && (g_force || diff >= 5)) logf("world: clock set to %02d:%02d (it was %02d:%02d)", h, m, gh, gm);
        g_paused = frozen;
    }
    g_force = false;
    if (!g_w.weather) return;
    if (g_w.weather != g_shown) {
        ++g_weatherChanges;
        bool blend = g_shown && g_w.blendS && nativeExists(kSetCurrWeatherState);
        logf("world: weather 0x%08X%s", g_w.weather, blend ? (" over " + std::to_string(g_w.blendS) + " s").c_str() : "");
        if (blend) {
            g_blend = Blend{g_shown, g_w.weather, now, static_cast<uint64_t>(g_w.blendS) * 1000};
            g_shown = g_w.weather;
            return;
        }
        g_shown = g_w.weather;
        g_blend = Blend{};
    }
    if (!g_blend.to && !sayWeather(g_w.weather)) off("SET_WEATHER_TYPE");
}

}  // namespace wsync
