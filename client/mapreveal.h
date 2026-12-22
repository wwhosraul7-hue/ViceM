// The whole map in freeroam: the M key opens the game's full map, and the fog over it is lifted everywhere.
//
// A freeroam game with no save stays in the prologue: the pause menu has no map tab, and the map is mostly
// covered. Two parts, both on game 1.0.2.1 only (PE timestamp 1794606036; any other build: neither, and the
// log says so). Method as shared in the community (2026-12-15); not tried in a game here.
//
// Both parts are off by default until they have been tried in a game (AGENTS.md); docs/ENGINE-ADDRESSES.md lists
// every address below. Before the first use, the build and the first bytes of each function are checked; any
// mismatch keeps both parts off.
//
// 1. big_map_key ("none" by default: off; M, or another key: on). The "map" UI app (joaat "map" = 0x8646B488) is still registered with
//    the game's UIAppManager, so it is launched and closed directly instead of through the pause menu:
//    the manager is the pointer at +0x999ABD8 (after +0x4EC8B40 makes sure the UI app system is up),
//    +0x4EC8A80 says whether the map is open, +0x2309DB0 fills the 32-byte launch parameters, +0x23098C0 launches
//    (manager, app, sub app, params, close existing, direct) and +0x2308A30 closes (manager, app, 0, 0).
//    Only while the game is in front and neither the chat, the menu, the F8 console nor a page has the keyboard.
//
// 2. map_reveal (0 by default: off; 1: on). The game uncovers its map volume by volume: every volume loaded is in one
//    open-addressing table (capacity, a power of two, at +0xAB5D228; the 16-byte entries at +0xAB5D230, the
//    volume's id at +0, 0: empty). After _SET_MINIMAP_FOW_SHOULD_UPDATE(1, map) (0x0815AC2C9CD55EF4) each id is
//    given to 0xD914996C71387FF6(id, map), map 0x36548962. 512 entries a frame (no hitch), 2 s after the screen
//    is up, and again every 5 minutes for volumes loaded since.
//
// A server switches both on for everyone, with nothing to change in vimp.ini: vimp_big_map_key (a key) and
// vimp_map_reveal (1 or 0) in its server.cfg. A key the player chose in vimp.ini stays theirs. Read once a second, so a
// change reaches the players already in; leaving the server goes back to vimp.ini.
//
// Every read and every call is guarded: a fault turns that part off for the session ("map:" lines in the log).
//
// Included inside vimp.cpp's namespace, after clearworld.h (it uses logf, iniString, keyByName, gameInFront).
#pragma once

namespace mapreveal {

constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1
// Part 1: the "map" UI app
constexpr uint32_t kMapAppHash = 0x8646B488u;
constexpr uint32_t kUiAppMgrPtrRva = 0x999ABD8u;
constexpr uint32_t kUiAppInitRva = 0x4EC8B40u;
constexpr uint32_t kIsMapActiveRva = 0x4EC8A80u;
constexpr uint32_t kParamsInitRva = 0x2309DB0u;
constexpr uint32_t kLaunchUiAppRva = 0x23098C0u;
constexpr uint32_t kCloseUiAppRva = 0x2308A30u;
// Part 2: the fog
constexpr uint32_t kCapAt = 0xAB5D228u;
constexpr uint32_t kTableAt = 0xAB5D230u;
constexpr uint32_t kMap = 0x36548962u;
constexpr uint64_t kRevealVolume = 0xD914996C71387FF6ull;  // (volume id, map)
constexpr uint64_t kShouldUpdate = 0x0815AC2C9CD55EF4ull;  // _SET_MINIMAP_FOW_SHOULD_UPDATE(bool, map)
constexpr uint32_t kPerPass = 512;

// The first bytes of each function called, as build 1.0.2.1 has them (docs/ENGINE-ADDRESSES.md).
struct Site {
    const char* name;
    uint32_t rva;
    uint8_t n;
    uint8_t bytes[24];
};
constexpr Site kSites[] = {
    {"UI_APP_INIT", kUiAppInitRva, 16, {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {"IS_MAP_ACTIVE", kIsMapActiveRva, 24, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0xB7, 0x00, 0x00, 0x00, 0xE8, 0xC2, 0x00,
                                            0x00, 0x00, 0x0F, 0xB7, 0x50, 0x28, 0x48, 0x8B, 0x48, 0x20, 0x41, 0xB8}},
    {"UI_APP_PARAMS_INIT", kParamsInitRva, 23, {0x48, 0x89, 0xC8, 0xC5, 0xF8, 0x57, 0xC0, 0x48, 0xC7, 0x41, 0x10, 0x00,
                                                0x00, 0x00, 0x00, 0xC5, 0xF8, 0x11, 0x01, 0x89, 0x51, 0x18, 0xC3}},
    {"LAUNCH_UI_APP", kLaunchUiAppRva, 24, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x89, 0xD0, 0x8A, 0x94, 0x24,
                                            0xB0, 0x00, 0x00, 0x00, 0x8A, 0x9C, 0x24, 0xB8, 0x00, 0x00, 0x00, 0x4D}},
    {"CLOSE_UI_APP", kCloseUiAppRva, 24, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x44, 0x89, 0xC8, 0x4C, 0x8D, 0x4C,
                                          0x24, 0x34, 0x48, 0x89, 0xCF, 0x48, 0x8D, 0x4C, 0x24, 0x20, 0x41, 0x89}},
};
constexpr uint64_t kAgainMs = 5 * 60 * 1000;

struct State {
    bool loaded = false;
    bool checked = false, buildOk = false;  // the game's build, looked at once something is asked for
    int iniKey = 0;           // big_map_key (0: off)
    bool iniReveal = false;   // map_reveal
    int key = 0;              // in force: big_map_key, else the server's vimp_big_map_key
    bool reveal = false;      // in force: the server's vimp_map_reveal, else map_reveal
    uint64_t askedAt = 0;     // when the server's two were last read
    bool keyBroken = false, revealBroken = false;
    bool hotkeyDown = false;
    uint64_t upSince = 0, lastRound = 0, table = 0;
    uint32_t cap = 0, next = 0, ids = 0;
    int rounds = 0, opened = 0;
};
State g;

uint8_t* base() { return static_cast<uint8_t*>(getGameBase()); }

bool guardedSame(const uint8_t* at, const uint8_t* want, size_t n) {
    __try {
        return std::memcmp(at, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The name of the first function whose bytes are not this build's; null if all match.
const char* badSite(const uint8_t* b) {
    for (const Site& s : kSites)
        if (!b || !guardedSame(b + s.rva, s.bytes, s.n)) return s.name;
    return nullptr;
}

// Whether this game is the one the addresses are from. Looked at once, and only when a part is asked for: until then no
// address is touched.
void checkBuild() {
    if (g.checked) return;
    g.checked = true;
    g.buildOk = getGameVersion() == kBuild;
    if (!g.buildOk) {
        logf("map: this game build (%u) is not 1.0.2.1: the M map and the map reveal stay off", getGameVersion());
        return;
    }
    if (const char* bad = badSite(base())) {
        g.buildOk = false;
        logf("map: %s is not what build 1.0.2.1 has there: the M map and the map reveal stay off", bad);
    }
}

// What is in force: vimp.ini's two, and the server's.
void settings(uint64_t now) {
    bool first = !g.loaded;
    if (first) {
        g.loaded = true;
        g.iniKey = keyByName(iniString("big_map_key", "none"));  // "none": no key
        g.iniReveal = iniString("map_reveal", "0") == "1";
    } else if (now - g.askedAt < 1000) {
        return;
    }
    g.askedAt = now;
    int srvKey = keyByName(scripts::serverConvar("vimp_big_map_key"));
    int srvReveal = parseConvarBool(scripts::serverConvar("vimp_map_reveal"));
    int key = g.iniKey ? g.iniKey : srvKey;
    bool reveal = srvReveal >= 0 ? srvReveal != 0 : g.iniReveal;
    if (!first && key == g.key && reveal == g.reveal) return;
    g.key = key;
    g.reveal = reveal;
    if (key || reveal) checkBuild();
    logf("map: big map key %s, fog reveal %s",
         !key ? "off" : g.iniKey ? "on (vimp.ini's big_map_key)" : "on (the server's vimp_big_map_key)",
         !reveal ? "off" : srvReveal >= 0 ? "on (the server's vimp_map_reveal)" : "on (vimp.ini's map_reveal)");
}

// ---- part 1 ---------------------------------------------------------------------------------------------------
bool guardedIsMapActive(uint8_t* b, bool& out) {
    out = false;
    __try {
        out = reinterpret_cast<bool (*)()>(b + kIsMapActiveRva)();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedLaunchMap(uint8_t* b, int& resOut, bool& hasMapOut) {
    resOut = -1;
    hasMapOut = false;
    __try {
        reinterpret_cast<void (*)()>(b + kUiAppInitRva)();
        void* mgr = *reinterpret_cast<void**>(b + kUiAppMgrPtrRva);
        if (!mgr || reinterpret_cast<uintptr_t>(mgr) < 0x10000) return false;
        // Is "map" registered? (logged only: the launch is tried either way)
        auto* m = reinterpret_cast<uint8_t*>(mgr);
        uint16_t count = *reinterpret_cast<uint16_t*>(m + 0x28);
        uintptr_t arr = *reinterpret_cast<uintptr_t*>(m + 0x20);
        if (arr >= 0x10000 && count <= 512)
            for (uint16_t i = 0; i < count; ++i)
                if (*reinterpret_cast<uint32_t*>(arr + static_cast<size_t>(i) * 16) == kMapAppHash) {
                    hasMapOut = true;
                    break;
                }
        alignas(16) uint8_t params[32] = {};
        reinterpret_cast<void (*)(void*, uint32_t)>(b + kParamsInitRva)(params, 0u);
        using LaunchFn = int (*)(void*, uint32_t, uint32_t, void*, bool, bool);
        resOut = reinterpret_cast<LaunchFn>(b + kLaunchUiAppRva)(mgr, kMapAppHash, 0u, params, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedCloseMap(uint8_t* b) {
    __try {
        reinterpret_cast<void (*)()>(b + kUiAppInitRva)();
        void* mgr = *reinterpret_cast<void**>(b + kUiAppMgrPtrRva);
        if (!mgr || reinterpret_cast<uintptr_t>(mgr) < 0x10000) return false;
        reinterpret_cast<void (*)(void*, uint32_t, bool, bool)>(b + kCloseUiAppRva)(mgr, kMapAppHash, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void hotkeyStep() {
    if (!g.key || g.keyBroken) return;
    bool canKey = gameInFront() && !ui::g_typing && !ui::g_menuOpen && !ui::g_consoleOpen && !nui::focused();
    bool down = canKey && (GetAsyncKeyState(g.key) & 0x8000) != 0;
    bool pressed = down && !g.hotkeyDown;
    g.hotkeyDown = down;
    if (!pressed) return;
    uint8_t* b = base();
    bool active = false;
    if (!b || !guardedIsMapActive(b, active)) {
        g.keyBroken = true;
        logf("map: the game's map state could not be read: the map key is off from now on");
        return;
    }
    if (active) {
        if (!guardedCloseMap(b)) {
            g.keyBroken = true;
            logf("map: closing the map faulted: the map key is off from now on");
        }
        return;
    }
    int res = -1;
    bool has = false;
    if (!guardedLaunchMap(b, res, has)) {
        g.keyBroken = true;
        logf("map: opening the map faulted: the map key is off from now on");
        return;
    }
    if (++g.opened <= 3 || g.opened % 50 == 0)
        logf("map: opened (launch said %d; \"map\" %s in the UI apps; %d times so far)", res, has ? "is" : "is not", g.opened);
}

// ---- part 2 ---------------------------------------------------------------------------------------------------
bool readTable(uint32_t& cap, uint64_t& table) {
    uint8_t* b = base();
    if (!b) return false;
    __try {
        cap = *reinterpret_cast<uint32_t*>(b + kCapAt);
        table = *reinterpret_cast<uint64_t*>(b + kTableAt);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return cap && cap <= (1u << 22) && (cap & (cap - 1)) == 0 && table >= 0x10000;
}

bool idAt(uint64_t table, uint32_t i, uint32_t& id) {
    __try {
        id = *reinterpret_cast<uint32_t*>(table + static_cast<uint64_t>(i) * 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool shouldUpdate() {
    __try {
        vh::invoke<void>(kShouldUpdate, 1, kMap);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool reveal(uint32_t id) {
    __try {
        vh::invoke<void>(kRevealVolume, id, kMap);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void revealStep(Ped me, uint64_t now) {
    if (!g.reveal || g.revealBroken) return;
    bool up = me.valid() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE() && CAM::IS_SCREEN_FADED_IN();
    if (!up) {
        g.upSince = 0;
        return;
    }
    if (!g.upSince) g.upSince = now;
    if (now - g.upSince < 2000) return;
    if (!g.table) {
        if (g.lastRound && now - g.lastRound < kAgainMs) return;
        if (!readTable(g.cap, g.table) || !shouldUpdate()) {
            g.revealBroken = true;
            g.table = 0;
            logf("map: the map's volume table could not be read: the map stays as the game left it");
            return;
        }
        g.next = 0;
        g.ids = 0;
    } else {
        uint32_t cap = 0;
        uint64_t table = 0;
        if (!readTable(cap, table)) {
            g.table = 0;
            g.lastRound = now;
            return;
        }
        if (cap != g.cap || table != g.table) {  // the game grew or moved the table: from the start
            g.cap = cap;
            g.table = table;
            g.next = 0;
            g.ids = 0;
        }
    }
    uint32_t end = g.next + kPerPass < g.cap ? g.next + kPerPass : g.cap;
    for (; g.next < end; ++g.next) {
        uint32_t id = 0;
        if (!idAt(g.table, g.next, id) || (id && !reveal(id))) {
            g.revealBroken = true;
            g.table = 0;
            logf("map: revealing faulted at entry %u: the rest of the map stays covered", g.next);
            return;
        }
        if (id) ++g.ids;
    }
    if (g.next >= g.cap) {
        if (++g.rounds <= 2 || g.rounds % 12 == 0)
            logf("map: fog lifted from %u volumes (table of %u; round %d, again in %llu min)", g.ids, g.cap, g.rounds,
                 (unsigned long long)(kAgainMs / 60000));
        g.table = 0;
        g.lastRound = now;
    }
}

void step(Ped me, uint64_t now) {
    settings(now);
    if (!g.buildOk) return;
    hotkeyStep();
    revealStep(me, now);
}

}  // namespace mapreveal
