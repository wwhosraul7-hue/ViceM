// The game's pause menu (Escape) in a game with other players.
//
// What was seen (2026-12-12, Staging, our log and ViceHook.log): with the menu open our pass did not run for 4.7 s
// (no line at all, no other game script took over in ViceHook), then 321 packets came at once. Our pass runs inside
// a game script (ViceHook's tick, in the game script thread that calls PLAYER_PED_ID the most), and the pause stops
// game scripts with the world. So while one player looks at the menu, the others stand frozen in their game, and
// when the menu closes they jump to where they are now. GTA Online's menu does not pause the world; this game's
// single player one does.
//
// What this does, every pass (first thing in tickBody):
// - pause_keep_running=1 (default): SET_THIS_SCRIPT_CAN_BE_PAUSED(FALSE) in the game script thread our pass runs in,
//   again whenever ViceHook moves us to another one. That thread then runs under the menu, and our pass with it
//   (receiving, moving the copies). pause_keep_running=0 gives the thread its pause back (as before).
// - The pause told from the game's clock (pausecalc.h: GET_GAME_TIMER still while ours goes on). pause_world_runs=1
//   (default), once we are in a game with others and no loading screen is up: SET_GAME_PAUSED(FALSE) every pass
//   while the clock stands and 1 s after, so the world goes on under the menu as in GTA Online.
//   pause_world_runs=0: the world pauses under the menu (as before).
// Every native is looked up first and called under a guard; one that is missing or faults is not called again.
//
// pause_block=1 (default; game 1.0.2.1 only): the pause itself is not let in while we are in a game. Seen in the
// 12-12 test of 0.2.8-beta.1: under the menu the game ran no script at all (our pass stood 11 s and 55 s), so the two
// above could not act, and the world stood. Found in the game's code (offline, game_scarlett_master.exe 1.0.2.1):
// - Whatever wants the game paused (the menu among them) takes a pause request of a kind (1 or 2). Each frame the
//   clock's update counts them, and when a kind goes from none to some it sets that kind's bit in one byte
//   (game+0x7446278, `or [bits], cl; ret` at game+0x2226990); the clock stands while a bit is set.
// - SET_GAME_PAUSED(TRUE), and the game's own state machine, set the script pause instead (game+0x2226A50).
// While we are in a game (our id, our ped, no loading screen), kind 1's bit is masked out (the function becomes
// `and cl, 0xFE; or [bits], cl; ret`, in its own padding) and the script pause returns at once; out of a game, as the
// game made them. Both are checked byte for byte first: any other build, or other bytes, and nothing is touched.
// Losing the window (alt-tab) pauses another way, left as it is. pause_block=0: the game pauses as before.
//
// The log ("pause:"): the thread set, each pause the game's clock showed (and whether SET_GAME_PAUSED(FALSE) got it
// going again), and each time our pass stopped with the game anyway ("our pass did not run for N ms"): then
// pause_keep_running did not keep us running.
#pragma once

namespace pausekeep {

constexpr uint64_t kCanBePaused = 0x860915E7CDEAC891ull;  // SET_THIS_SCRIPT_CAN_BE_PAUSED(BOOL)
constexpr uint64_t kSetGamePaused = 0xD74E21B50513F772ull;  // SET_GAME_PAUSED(BOOL)
constexpr uint64_t kThisThread = 0x9410969FAAADA3CBull;     // GET_ID_OF_THIS_THREAD()
constexpr uint64_t kGameTimer = 0x582C0998B0981713ull;      // GET_GAME_TIMER()

struct State {
    pausecalc::Watch watch;
    int thread = 0;  // the game script thread we set not to pause (0: none)
    bool keepBroken = false, unpauseBroken = false, timerBroken = false, checked = false;
    uint64_t holdUntil = 0;  // SET_GAME_PAUSED(FALSE) every pass until then
    int calls = 0;           // in this pause
    bool stuckSaid = false;
    int pauses = 0, slept = 0;
} g;

// ---- pause_block --------------------------------------------------------------------------------------------------
constexpr uint32_t kPauseBits = 0x2226990;    // `or byte [game+0x7446278], cl; ret`, then padding
constexpr uint32_t kScriptPause = 0x2226A50;  // `mov byte [..], 1; mov byte [..], 0; ret`
constexpr uint32_t kRequests = 0x74462F0;     // this frame's pause requests: u32 of kind 1, u32 of kind 2
constexpr uint8_t kBitsWas[10] = {0x08, 0x0D, 0xE2, 0xF8, 0x21, 0x05, 0xC3, 0xCC, 0xCC, 0xCC};
constexpr uint8_t kBitsNew[10] = {0x80, 0xE1, 0xFF, 0x08, 0x0D, 0xDF, 0xF8, 0x21, 0x05, 0xC3};  // and cl, MASK; or; ret
constexpr uint8_t kScriptWas[15] = {0xC6, 0x05, 0x23, 0xF8, 0x21, 0x05, 0x01, 0xC6, 0x05, 0x1D, 0xF8, 0x21, 0x05, 0x00, 0xC3};

struct Block {
    int state = 0;  // 0 not looked at, 1 ready, -1 not here
    bool on = false;
    uint8_t* base = nullptr;
    uint32_t asks = 0;        // pause requests of kind 1 that came while on
    bool asking = false;
    uint64_t askedAt = 0;
} b;

bool writeCode(uint8_t* at, const uint8_t* bytes, size_t n) {
    DWORD old = 0;
    if (!VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    __try {
        std::memcpy(at, bytes, n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        VirtualProtect(at, n, old, &old);
        return false;
    }
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
    return true;
}

bool sameBytes(const uint8_t* at, const uint8_t* want, size_t n) {
    __try {
        return std::memcmp(at, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Once: the two places checked, and the first one rewritten to its masked form with a mask that lets every bit in
// (the game's behaviour, until a game starts).
void prepareBlock() {
    b.state = -1;
    if (getGameVersion() != 1794606036u) {
        logf("pause: pause_block: not game build 1.0.2.1: the game's pause is left as it is");
        return;
    }
    b.base = static_cast<uint8_t*>(getGameBase());
    if (!b.base) {
        logf("pause: pause_block: no game image: the game's pause is left as it is");
        return;
    }
    bool bits = sameBytes(b.base + kPauseBits, kBitsWas, sizeof kBitsWas) || sameBytes(b.base + kPauseBits, kBitsNew, 2);
    if (!bits || !sameBytes(b.base + kScriptPause, kScriptWas, sizeof kScriptWas)) {
        logf("pause: pause_block: the game's pause code is not as expected (%s): left as it is", bits ? "script pause" : "pause bits");
        return;
    }
    if (!sameBytes(b.base + kPauseBits, kBitsNew, 2) && !writeCode(b.base + kPauseBits, kBitsNew, sizeof kBitsNew)) {
        logf("pause: pause_block: could not write the game's pause code: left as it is");
        return;
    }
    b.state = 1;
    logf("pause: pause_block: ready (the game's pause requests at game+0x%X, its script pause at game+0x%X)", kPauseBits,
         kScriptPause);
}

void setBlock(bool on) {
    if (b.state != 1 || on == b.on) return;
    uint8_t mask = on ? 0xFE : 0xFF, first = on ? 0xC3 : 0xC6;  // ret, or the mov it was
    if (!writeCode(b.base + kPauseBits + 2, &mask, 1) || !writeCode(b.base + kScriptPause, &first, 1)) {
        b.state = -1;
        logf("pause: pause_block: could not write the game's pause code: left as it is from now on");
        return;
    }
    b.on = on;
    logf(on ? "pause: in a game: the game's pause (the menu among it) no longer stops the world (pause_block)"
            : "pause: out of a game: the game pauses as it does on its own again");
}

// The game asks to pause now (the menu is up, Escape): what IsPauseMenuActive answers scripts. Only while
// pause_block holds the pause off; otherwise the game pauses, scripts with it, and nobody asks.
bool menuUp() { return b.state == 1 && b.on && b.asking; }

// How often the game asked for a pause while it was blocked (the menu opening, among others).
void watchBlock(uint64_t now) {
    if (b.state != 1 || !b.on) return;
    uint32_t kind1 = 0;
    __try {
        kind1 = *reinterpret_cast<volatile uint32_t*>(b.base + kRequests);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (kind1 && !b.asking) {
        b.asking = true;
        b.askedAt = now;
        ++b.asks;
        logf("pause: the game asked to pause (%u request(s); %u time(s) so far): not let in, the world goes on", kind1, b.asks);
    } else if (!kind1 && b.asking) {
        b.asking = false;
        logf("pause: the game's pause request ended after %llu ms", (unsigned long long)(now - b.askedAt));
    }
}

bool guardedSet(uint64_t hash, BOOL on) {
    __try {
        vh::invoke<void>(hash, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedInt(uint64_t hash, int& out) {
    __try {
        out = vh::invoke<int>(hash);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void keepRunning() {
    if (g.keepBroken) return;
    if (!g.checked) {
        g.checked = true;
        if (!nativeExists(kCanBePaused) || !nativeExists(kThisThread)) {
            g.keepBroken = true;
            logf("pause: SET_THIS_SCRIPT_CAN_BE_PAUSED or GET_ID_OF_THIS_THREAD is not in this game: our pass stops with "
                 "the game's pause");
            return;
        }
    }
    int th = 0;
    if (!guardedInt(kThisThread, th) || th <= 0) return;
    if (g_cfg.pauseKeepRunning && th != g.thread) {
        if (!guardedSet(kCanBePaused, FALSE)) {
            g.keepBroken = true;
            logf("pause: SET_THIS_SCRIPT_CAN_BE_PAUSED faulted (guarded): not called again; our pass stops with the "
                 "game's pause");
            return;
        }
        logf("pause: game script thread %d (the one our pass runs in) set not to pause with the game%s", th,
             g.thread ? " (ViceHook moved us from another one)" : "");
        g.thread = th;
    } else if (!g_cfg.pauseKeepRunning && g.thread && th == g.thread) {
        guardedSet(kCanBePaused, TRUE);
        logf("pause: pause_keep_running=0: game script thread %d pauses with the game again", th);
        g.thread = 0;
    }
}

void step(Ped me, uint64_t now) {
    keepRunning();
    if (g_cfg.pauseBlock && b.state == 0) prepareBlock();
    {
        bool inGame = g_myId >= 0 && me.valid() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE();
        setBlock(g_cfg.pauseBlock && inGame);
        watchBlock(now);
    }
    if (g.timerBroken) return;
    int game = 0;
    if (!guardedInt(kGameTimer, game)) {
        g.timerBroken = true;
        logf("pause: GET_GAME_TIMER faulted (guarded): the pause is not watched");
        return;
    }
    switch (g.watch.feed(now, game)) {
    case pausecalc::STOPPED:
        ++g.pauses;
        g.calls = 0;
        g.stuckSaid = false;
        logf("pause: the game's clock stopped %llu ms ago (paused, %d so far) and our pass still runs; %s",
             (unsigned long long)(now - g.watch.pausedAt), g.pauses,
             !g_cfg.pauseWorldRuns ? "the world stays paused (pause_world_runs=0)"
             : g.unpauseBroken     ? "SET_GAME_PAUSED does not work here: the world stays paused"
                                   : "SET_GAME_PAUSED(FALSE) to keep the world going");
        break;
    case pausecalc::GOING:
        logf("pause: the game's clock going again after %llu ms (%d calls of SET_GAME_PAUSED(FALSE))",
             (unsigned long long)(now - g.watch.pausedAt), g.calls);
        break;
    case pausecalc::SLEPT:
        ++g.slept;
        logf("pause: our pass did not run for %llu ms and the game's clock moved %lld ms: the game paused us with it "
             "(%d so far; pause_keep_running %d, thread set %d)",
             (unsigned long long)g.watch.gapMs, (long long)g.watch.gameMs, g.slept, (int)g_cfg.pauseKeepRunning, g.thread);
        break;
    default:
        break;
    }
    if (g.watch.paused) g.holdUntil = now + 1000;
    // In a game with others, the world up: the menu does not stop it.
    bool inGame = g_myId >= 0 && me.valid() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE();
    if (!g_cfg.pauseWorldRuns || g.unpauseBroken || !inGame || now >= g.holdUntil) return;
    if (!nativeExists(kSetGamePaused)) {
        g.unpauseBroken = true;
        logf("pause: SET_GAME_PAUSED is not in this game: the world stays paused under the menu");
        return;
    }
    if (!guardedSet(kSetGamePaused, FALSE)) {
        g.unpauseBroken = true;
        logf("pause: SET_GAME_PAUSED faulted (guarded): not called again; the world stays paused under the menu");
        return;
    }
    ++g.calls;
    if (g.watch.paused && !g.stuckSaid && now - g.watch.pausedAt > 3000) {
        g.stuckSaid = true;
        logf("pause: %d calls of SET_GAME_PAUSED(FALSE) and the game's clock still stands after 3 s: it does not "
             "unpause this game (pause_world_runs=0 stops trying)", g.calls);
    }
}

}  // namespace pausekeep
