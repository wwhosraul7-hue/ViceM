// Pushing a vehicle no one drives (V14): our ped, or the car we drive, touches the copy of a vehicle that is someone
// else's (or the server's) and that no one drives. Its copy is drawn where its owner's game has it, so it does not
// give way. We ask the server for it (blob KIND_PUSH, only to a server whose HELLO_VEHICLES answer has VEHICLES_PUSH):
// once it is ours, our game moves it, and the others see it pushed. The decisions that need no game are here;
// vimp.cpp reads the game. pushask_test.exe checks them.
#pragma once
#include <cstdint>
#include <map>

namespace pushask {

struct Params {
    uint32_t againMs = 1000;  // at most one ask for a vehicle a second, while it is touched
    float nearM = 10.f;       // the touch is read only this close (a bus is 12 m long: its middle is within 10 m)
};

struct In {
    bool serverTakes = false;  // the server's HELLO_VEHICLES answer had VEHICLES_PUSH
    bool ours = false;         // the server says it is ours already
    bool driven = false;       // someone sits at its wheel (the server's seats, or our game's)
    bool weSit = false;        // we sit in some vehicle and do not drive it (a passenger pushes nothing)
    float dist = 1e9f;         // from our ped to it, in metres
    bool touching = false;     // IS_ENTITY_TOUCHING_ENTITY, read only when worthTouch says so
};

// Whether the touch is worth reading at all: the cheap checks first.
inline bool worthTouch(const Params& k, const In& in) {
    return in.serverTakes && !in.ours && !in.driven && !in.weSit && in.dist <= k.nearM;
}

struct Asker {
    std::map<uint16_t, uint64_t> lastAsk;  // vehicle -> when we last asked for it
    int asks = 0;                          // for the log

    // True: send KIND_PUSH for `net` now.
    bool step(const Params& k, uint16_t net, const In& in, uint64_t now) {
        if (!net || !worthTouch(k, in) || !in.touching) return false;
        auto f = lastAsk.find(net);
        if (f != lastAsk.end() && now - f->second < k.againMs) return false;
        lastAsk[net] = now;
        ++asks;
        return true;
    }

    // Vehicles not asked for in a while are forgotten, so the map stays small.
    void forget(uint64_t now, uint64_t afterMs = 10000) {
        for (auto it = lastAsk.begin(); it != lastAsk.end();)
            it = now - it->second >= afterMs ? lastAsk.erase(it) : ++it;
    }
};

}  // namespace pushask
