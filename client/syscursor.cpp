// The hooks of syscursor.h: user32's cursor functions as the game's and its layer's modules import them.
#include "syscursor.h"

#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "importhook.h"

namespace syscursor {
namespace {

Api g_api;
Hold g_hold;
void (*g_log)(const char*) = nullptr;
std::vector<HMODULE> g_done;  // modules already looked at
uint64_t g_nextLook = 0;
int g_looks = 0;

HCURSOR WINAPI hookSetCursor(HCURSOR c) { return g_hold.setCursor(g_api, c); }
int WINAPI hookShowCursor(BOOL show) { return g_hold.showCursor(g_api, show); }
BOOL WINAPI hookSetCursorPos(int x, int y) { return g_hold.setCursorPos(g_api, x, y); }
BOOL WINAPI hookClipCursor(const RECT* r) { return g_hold.clipCursor(g_api, r); }

struct Entry {
    const char* name;
    ULONG_PTR real, hook;
};

std::vector<Entry> entries() {
    const auto at = [](auto f) { return reinterpret_cast<ULONG_PTR>(f); };
    return {{"SetCursor", at(g_api.setCursor), at(&hookSetCursor)},
            {"ShowCursor", at(g_api.showCursor), at(&hookShowCursor)},
            {"SetCursorPos", at(g_api.setCursorPos), at(&hookSetCursorPos)},
            {"ClipCursor", at(g_api.clipCursor), at(&hookClipCursor)}};
}

bool resolve() {
    if (g_api.setCursor) return true;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (!u) return false;
    Api a;
    const auto get = [&](auto& f, const char* name) {
        f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(GetProcAddress(u, name));
        return f != nullptr;
    };
    if (!get(a.setCursor, "SetCursor") || !get(a.getCursor, "GetCursor") || !get(a.showCursor, "ShowCursor") ||
        !get(a.setCursorPos, "SetCursorPos") || !get(a.clipCursor, "ClipCursor") || !get(a.getClipCursor, "GetClipCursor"))
        return false;
    g_api = a;
    return true;
}

// Points a module's imports of the functions at the hooks, also those an older vimp.asi took (importhook.h), or
// (`back`) at user32 again. Returns the imports changed.
int repoint(HMODULE m, const Entry* list, size_t n, bool back, HMODULE self) {
    __try {
        auto base = reinterpret_cast<uint8_t*>(m);
        auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
        auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
        auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!dir.VirtualAddress) return 0;
        int changed = 0;
        for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
            for (auto t = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk); t->u1.Function; ++t) {
                for (size_t i = 0; i < n; ++i) {
                    const Entry& e = list[i];
                    if (back ? t->u1.Function != e.hook : !importhook::takes(base, *d, t, e.real, e.name, self)) continue;
                    DWORD old = 0;
                    if (!VirtualProtect(&t->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old)) break;
                    t->u1.Function = back ? e.real : e.hook;
                    VirtualProtect(&t->u1.Function, sizeof(ULONG_PTR), old, &old);
                    ++changed;
                    break;
                }
            }
        }
        return changed;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

// The layer's and the game's modules: not Windows' own, not ViceHook's, not ours (as mouseblock.cpp).
void look() {
    if (!resolve()) return;
    HMODULE self = nullptr, vh = GetModuleHandleW(L"ViceHook.dll");
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&hookSetCursor), &self);
    wchar_t win[MAX_PATH] = {};
    const UINT wl = GetWindowsDirectoryW(win, MAX_PATH);
    HMODULE mods[1024];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &bytes)) return;
    const std::vector<Entry> list = entries();
    for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 1024; ++i) {
        HMODULE m = mods[i];
        if (m == self || m == vh || std::find(g_done.begin(), g_done.end(), m) != g_done.end()) continue;
        g_done.push_back(m);
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(m, path, MAX_PATH);
        if ((wl && _wcsnicmp(path, win, wl) == 0) || importhook::isClientName(path)) continue;
        const int n = repoint(m, list.data(), list.size(), false, self);
        if (!n || !g_log) continue;
        const wchar_t* name = wcsrchr(path, L'\\');
        char line[512];
        snprintf(line, sizeof line, "cursor: a page with the cursor gets Windows' own from %ls (%d import(s))",
                 name ? name + 1 : path, n);
        g_log(line);
    }
}

}  // namespace

void init(void (*log)(const char*)) { g_log = log; }

void step(uint64_t now) {
    if (now < g_nextLook) return;
    g_nextLook = now + (++g_looks < 30 ? 2000 : 30000);  // a layer may load more modules
    look();
}

bool held() { return g_hold.held(); }

void sync(bool want, HWND game, int x, int y) {
    if (want == g_hold.held() || !g_api.setCursor) return;
    if (!want) {
        g_hold.leave(g_api, GetForegroundWindow() == game);
        return;
    }
    RECT client{}, screen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    screen.right = screen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    screen.bottom = screen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    GetClientRect(game, &client);
    MapWindowPoints(game, nullptr, reinterpret_cast<POINT*>(&client), 2);
    // A game that fills its monitor keeps the cursor on it: a click on the next monitor would leave the game.
    MONITORINFO mi{sizeof mi};
    const bool fills = GetMonitorInfoW(MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &mi) &&
                       EqualRect(&client, &mi.rcMonitor);
    if (!g_hold.enter(g_api, LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)), screen, fills ? &client : nullptr))
        return;  // 32512: IDC_ARROW
    const DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    POINT p{x, y};
    if (ClientToScreen(game, &p)) g_api.setCursorPos(p.x, p.y);
    if (old) SetThreadDpiAwarenessContext(old);
}

void refresh() { g_hold.refresh(g_api); }

void restore() {
    if (!g_api.setCursor) return;
    g_hold.leave(g_api, true);
    const std::vector<Entry> list = entries();
    for (HMODULE m : g_done) repoint(m, list.data(), list.size(), true, nullptr);
}

}  // namespace syscursor
