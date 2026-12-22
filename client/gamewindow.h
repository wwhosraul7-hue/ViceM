// The game's window among the top-level windows of this process.
//
// Not simply "the largest visible one": larp also has `larp-backdrop`, a monitor-sized popup (no-activate,
// hidden most of the time). While it showed, it won over a windowed game, and whatever asked then (the pages
// window, the HUD's size) covered the whole monitor instead of the game. The game draws in a visible, unowned
// window that can be activated; larp's own class wins outright, otherwise the largest client area does.
// `cli/src/nui.rs` (game_window_rank) keeps the same rule.
#pragma once

#include <windows.h>

#include <cwchar>
#include <utility>

namespace gamewindow {

// How good a window is as the game's: 0 for one that never is, otherwise higher is better.
inline long long rank(const wchar_t* cls, bool visible, LONG exStyle, bool owned, long long area) {
    if (!visible || owned || area <= 0 || (exStyle & (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW))) return 0;
    if (wcscmp(cls, L"ViceHookOverlay") == 0 || wcscmp(cls, L"ConsoleWindowClass") == 0 || wcscmp(cls, L"larp-backdrop") == 0)
        return 0;
    return wcscmp(cls, L"sgaWindowClass") == 0 ? area + (1LL << 40) : area;
}

inline BOOL CALLBACK look(HWND w, LPARAM best) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, 64);
    RECT r{};
    GetClientRect(w, &r);
    long long area = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
    long long k = rank(cls, IsWindowVisible(w) != 0, GetWindowLongW(w, GWL_EXSTYLE), GetWindow(w, GW_OWNER) != nullptr, area);
    auto* b = reinterpret_cast<std::pair<HWND, long long>*>(best);
    if (k > b->second) *b = {w, k};
    return TRUE;
}

inline HWND find() {
    std::pair<HWND, long long> best{nullptr, 0};
    EnumWindows(look, reinterpret_cast<LPARAM>(&best));
    return best.first;
}

}  // namespace gamewindow
