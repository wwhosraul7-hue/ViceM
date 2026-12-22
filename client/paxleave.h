// Getting out of a car we ride in (passenger.h): what to do each frame between the exit control and being out. Pure
// decisions, no game calls, so paxleave_test.exe can check them without the game.
//
// The order to get out used to go once, and the passenger guard (which ends the game's own move to the wheel, about
// every frame) stood aside for 5 s. The game's move went on meanwhile: started after our order, it takes the order's
// place, and our ped stayed in the car. After the 5 s the guard was back, and the exit control had to be pressed again,
// with the same end. A car that moves has the same outcome: the plain order waits for it to stand still.
// So now, until we are out:
//   - the game's move to the wheel is still ended when it starts, and the order is given again after it;
//   - the order is given again when nothing came of it in kAgainMs;
//   - in a car faster than kBailSpeed the order is the one to jump out;
//   - after kPutOutMs we are put out beside the car, so that a passenger is never held in it.
#pragma once
#include <cstdint>

namespace paxleave {

constexpr uint64_t kAgainMs = 1500;    // the getting out itself takes about a second: not again before that
constexpr uint64_t kPullGapMs = 250;   // at most one order this often when the game's move keeps starting
constexpr uint64_t kPutOutMs = 4000;
constexpr uint64_t kGiveUpMs = 7000;   // not even that worked: the guard comes back, a new press starts over
constexpr float kBailSpeed = 4.0f;     // m/s

// TASK_LEAVE_VEHICLE's flags, as in GTA V: 0 gets out and shuts the door, 4160 jumps out of a moving car, 16 is put
// beside it at once.
constexpr int kFlagsNormal = 0, kFlagsBail = 4160, kFlagsPutOut = 16;

enum class Act {
    Wait,           // nothing this frame
    Order,          // give the order with `flags`
    StopAndOrder,   // end the game's move first, then give the order
    Out,            // we are out
    GiveUp,         // stop trying
};

struct Step {
    Act act = Act::Wait;
    int flags = kFlagsNormal;
};

struct Leave {
    bool on = false;
    uint64_t since = 0, orderedAt = 0;
    int orders = 0, stops = 0;
    bool putOut = false;

    void begin(uint64_t now) {
        *this = Leave{};
        on = true;
        since = now;
    }

    // Once a frame. inCar: we are still in it; pulling: the game is moving us to the wheel (or pulling its driver out);
    // speed: the car's, m/s.
    Step step(bool inCar, bool pulling, float speed, uint64_t now) {
        if (!on) return {};
        if (!inCar) {
            on = false;
            return {Act::Out, 0};
        }
        uint64_t t = now - since;
        if (t >= kGiveUpMs) {
            on = false;
            return {Act::GiveUp, 0};
        }
        bool last = t >= kPutOutMs;
        uint64_t sinceOrder = now - orderedAt;
        bool due = !orders || sinceOrder >= kAgainMs || (last && !putOut) || (pulling && sinceOrder >= kPullGapMs);
        if (!due) return {};
        ++orders;
        orderedAt = now;
        if (pulling) ++stops;
        if (last) putOut = true;
        int flags = last ? kFlagsPutOut : speed > kBailSpeed ? kFlagsBail : kFlagsNormal;
        return {pulling ? Act::StopAndOrder : Act::Order, flags};
    }
};

}  // namespace paxleave
