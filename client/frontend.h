#pragma once

namespace frontend {

constexpr uint32_t kPauseApp = 0x01C46AD2u;
constexpr uint32_t kSettingsApp = 0x72417E17u;

struct State {
    uint32_t ask = 0;
    int ready = -1;
    int opened = 0;
};
State g;

const char* nameOf(uint32_t app) { return app == kSettingsApp ? "settings screen" : "pause menu"; }

bool ready() {
    if (g.ready < 0) {
        g.ready = 0;
        if (getGameVersion() != mapreveal::kBuild)
            logf("pause: this game build (%u) is not 1.0.2.1: ActivateFrontendMenu opens nothing", getGameVersion());
        else if (const char* bad = mapreveal::badSite(mapreveal::base()))
            logf("pause: %s is not what build 1.0.2.1 has there: ActivateFrontendMenu opens nothing", bad);
        else
            g.ready = 1;
    }
    return g.ready == 1;
}

bool guardedLaunch(uint8_t* b, uint32_t app, int& res) {
    res = -1;
    __try {
        reinterpret_cast<void (*)()>(b + mapreveal::kUiAppInitRva)();
        void* mgr = *reinterpret_cast<void**>(b + mapreveal::kUiAppMgrPtrRva);
        if (!mgr || reinterpret_cast<uintptr_t>(mgr) < 0x10000) return false;
        alignas(16) uint8_t params[32] = {};
        reinterpret_cast<void (*)(void*, uint32_t)>(b + mapreveal::kParamsInitRva)(params, 0u);
        using LaunchFn = int (*)(void*, uint32_t, uint32_t, void*, bool, bool);
        res = reinterpret_cast<LaunchFn>(b + mapreveal::kLaunchUiAppRva)(mgr, app, 0u, params, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void open(bool settings) { g.ask = settings ? kSettingsApp : kPauseApp; }

void step() {
    if (!g.ask) return;
    const uint32_t app = g.ask;
    g.ask = 0;
    if (!ready()) return;
    int res = -1;
    if (!guardedLaunch(mapreveal::base(), app, res)) {
        g.ready = 0;
        logf("pause: opening the game's %s faulted: ActivateFrontendMenu opens nothing from now on", nameOf(app));
        return;
    }
    if (++g.opened <= 3 || g.opened % 50 == 0)
        logf("pause: the game's %s asked to open (the game answered %d; %d so far)", nameOf(app), res, g.opened);
}

}
