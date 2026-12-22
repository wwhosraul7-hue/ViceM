// The game's pause, told from its clock (no game calls here: pausecalc_test.cpp checks it).
//
// GTA VI has no IS_PAUSE_MENU_ACTIVE. What a pause does is stop the game's clock (GET_GAME_TIMER) while the wall
// clock goes on. Two ways it shows in our pass:
// - We still run (pause_keep_running=1 worked): the game clock stands still over several of our passes. STOPPED
//   once it has stood still for stopMs, GOING when it moves again.
// - We stopped with it (the game paused the script our pass runs in): one pass comes after a long gap in which the
//   game clock moved far less than the wall clock. SLEPT, with both times, for the log.
#pragma once
#include <cstdint>

namespace pausecalc {

enum Event { NONE, STOPPED, GOING, SLEPT };

struct Watch {
    int stopMs = 300;     // the game clock still this long (our clock) while we run: paused
    int sleptMs = 1000;   // a gap between our passes this long, with the game clock moving under a quarter of it
    bool have = false;
    int64_t lastGame = 0;
    uint64_t lastWall = 0;
    uint64_t stillSince = 0;  // our clock when the game clock last stood still (0: it moved)
    bool paused = false;
    uint64_t pausedAt = 0;
    // The last SLEPT: our gap and how far the game clock moved in it.
    uint64_t gapMs = 0;
    int64_t gameMs = 0;

    // Every pass: our clock (ms) and GET_GAME_TIMER.
    Event feed(uint64_t wall, int64_t game) {
        if (!have) {
            have = true;
            lastGame = game;
            lastWall = wall;
            return NONE;
        }
        uint64_t dw = wall > lastWall ? wall - lastWall : 0;
        int64_t dg = game - lastGame;
        uint64_t before = lastWall;
        lastGame = game;
        lastWall = wall;
        if (dw == 0) return NONE;
        if (dw >= static_cast<uint64_t>(sleptMs) && dg * 4 < static_cast<int64_t>(dw)) {
            gapMs = dw;
            gameMs = dg;
            stillSince = 0;
            if (paused) paused = false;
            return SLEPT;
        }
        // Moving: more than a tenth of the wall clock (a slowed game, a long frame, still count as going).
        if (dg * 10 > static_cast<int64_t>(dw)) {
            stillSince = 0;
            if (paused) {
                paused = false;
                return GOING;
            }
            return NONE;
        }
        if (!stillSince) stillSince = before;
        if (!paused && wall - stillSince >= static_cast<uint64_t>(stopMs)) {
            paused = true;
            pausedAt = stillSince;
            return STOPPED;
        }
        return NONE;
    }
};

}  // namespace pausecalc
