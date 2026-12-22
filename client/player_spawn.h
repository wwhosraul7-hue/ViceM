// Identity for work yielding across game frames. No engine or wire dependencies.
#pragma once
#include <cstdint>
#include <array>

namespace player_spawn {
struct Stamp {
    uint64_t occurrence = 0;
    uint64_t appearance = 0;
    uint64_t life = 0;
    unsigned timeouts = 0;  // local retry policy, not part of identity

    void begin(uint64_t id) { *this = {id, 0, 0}; }
    void newAppearance() { ++appearance; timeouts = 0; }
    void revived() { ++life; }
    void timeout() { if (timeouts < 4) ++timeouts; }
    bool useFallback() const { return timeouts >= 4; }
};

enum class Outcome { waiting, adopt, discard };

inline Outcome complete(Stamp asked, Stamp current, bool present, bool done) {
    if (!done) return Outcome::waiting;
    if (!present || !asked.occurrence || asked.occurrence != current.occurrence ||
        asked.appearance != current.appearance || asked.life != current.life)
        return Outcome::discard;
    return Outcome::adopt;
}

enum class Load { ready, queued, retry };

// A small number of actively requested player models; a ready model never
// waits behind them. Consulted on the game thread, before reserving spawnWorker.
class Models {
    struct Slot { uint64_t model = 0, since = 0, asked = 0; };
    std::array<Slot, 4> slots_{};
    static constexpr uint64_t waitMs = 15000;
    static constexpr uint64_t askAgainMs = 1000;

public:
    template<typename Request>
    Load poll(uint64_t model, bool ready, uint64_t now, Request request) {
        Slot* free = nullptr;
        for (Slot& s : slots_) {
            if (s.model == model && s.model) {
                if (ready) { s = {}; return Load::ready; }
                if (now - s.since >= waitMs) { s = {}; return Load::retry; }
                if (now - s.asked >= askAgainMs) {
                    s.asked = now;
                    request(model);
                }
                return Load::queued;
            }
            // Reclaim requests abandoned by a departure or appearance change.
            if (!s.model || now - s.since >= waitMs) free = &s;
        }
        if (ready) return Load::ready;
        if (free && model) {
            *free = {model, now, now};
            request(model);
        }
        return Load::queued;
    }
};
}  // namespace player_spawn
