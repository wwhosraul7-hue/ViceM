// lobby.h: VI:MP in a game that was not started on a server: offline, and the server list in the game.
//
// `vimp install` and `vimp play` leave the client in the layer's mods (cli/src/main.rs, stays_installed), so a game
// opened from the layer's own launcher (VODKA's, AmericasLauncher, larp.exe) loads VI:MP too. Such a game has no
// VIMP_SERVER (only `vimp play` sets it), and then the client is offline ("lobby"): it opens no socket and touches
// nothing of the world (no story scripts ended, no streets emptied, no time or weather), so the story plays as
// without the mod. All it draws is the badge, bottom left ("Offline · F2 servers"), and the F2 menu, which opens by
// itself on its Servers page once the world is up.
//
// The list comes from vimp.exe (`vimp servers --public --tsv`; serverlist.h reads it), found where `vimp install`
// and `vimp play` wrote it: nui_host in vimp.ini (VIMP_NUI_HOST wins, as for resource pages). Picking a server (Enter
// twice) has that vimp.exe check it can (`--dry-run`), then start the game again on it (`vimp play <server> --larp
// <this layer> --after-pid <us>`), and this game closes: the new one starts as Connect in the launcher starts one (freeroam in VI:MP's own data folder,
// the server's streamed files in place), so the player's story save is never played on by a server. The same works
// while connected: another server is a restart away. Joining without a restart is a later step.
//
// Included by vimp.cpp inside its anonymous namespace, after ui.h (it uses logf, iniString, ui::, kit::).
#pragma once

namespace lobby {

// Offline: the game was opened without a server (no VIMP_SERVER). Set once in scriptMain.
bool g_on = false;

std::mutex g_mu;
std::vector<serverlist::Server> g_list;  // the last list read, in the order shown
std::string g_error;                     // why the last read gave nothing
bool g_reading = false;
uint64_t g_readAt = 0;  // when the last read ended (0: never)

bool g_wantMenu = false;  // the menu opens on Servers at the next frame (settings.h)
bool g_autoOpened = false;
std::atomic<uint64_t> g_quitAt{0};  // keep this game if the launcher has already exited
std::atomic<HANDLE> g_switchProcess{nullptr};  // worker transfers this handle to the game thread
std::atomic<bool> g_starting{false};  // vimp.exe is checking that it can start the game on the server picked
std::mutex g_failMu;
std::string g_fail;  // why it could not (shown as a notice at the next frame)

// Confirming a pick: the row pressed once, and when.
std::string g_armed;
uint64_t g_armedAt = 0;

std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// The vimp.exe to ask: nui_host in vimp.ini (or VIMP_NUI_HOST), when that file is there.
std::wstring hostExe() {
    std::string h = iniString("nui_host", "");
    if (h.empty() || GetFileAttributesA(h.c_str()) == INVALID_FILE_ATTRIBUTES) return std::wstring();
    // The ANSI call gave the path in the Windows code page: back to UTF-16 the same way.
    int n = MultiByteToWideChar(CP_ACP, 0, h.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_ACP, 0, h.c_str(), -1, w.data(), n);
    return w;
}

// The layer's program this game runs in (larp.exe, vodka.exe...): `vimp play --larp` starts the same one.
std::wstring layerExe() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::wstring(path, n) : std::wstring();
}

// Runs `cmd` with no window and returns what it printed (20 s at most) and its exit code (-1: still running when
// given up on); false if it could not start.
bool capture(const std::wstring& cmd, std::string& out, int* exitCode = nullptr) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring line = cmd;
    BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return false;
    }
    const uint64_t until = GetTickCount64() + 20000;
    char buf[4096];
    while (GetTickCount64() < until) {
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;  // the pipe closed: it ended
        if (avail == 0) {
            if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
                if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            }
            continue;
        }
        DWORD got = 0;
        if (!ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &got, nullptr) || got == 0) break;
        out.append(buf, got);
        if (out.size() > (1u << 20)) break;
    }
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    else GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = static_cast<int>(code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return true;
}

// Reads the list again, on a thread of its own (masterlist and pings take a second or two).
void refresh() {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_reading) return;
        g_reading = true;
    }
    std::thread([] {
        std::wstring host = hostExe();
        std::string out, error;
        std::vector<serverlist::Server> list;
        if (host.empty())
            error = "vimp.exe was not found: open VI:MP once (Connect or `vimp install`)";
        else if (!capture(serverlist::listCommand(host), out))
            error = "vimp.exe did not start";
        else {
            list = serverlist::parse(out);
            serverlist::order(list);
            if (list.empty()) error = "no servers found";
        }
        logf("lobby: server list read: %zu servers%s%s", list.size(), error.empty() ? "" : ", ", error.c_str());
        std::lock_guard<std::mutex> lk(g_mu);
        g_list = std::move(list);
        g_error = std::move(error);
        g_reading = false;
        g_readAt = GetTickCount64();
    }).detach();
}

// Starts a process that outlives this game (vimp play), with no window. What it prints goes to `logPath`
// (vimp-switch.log beside vimp.asi): once this game has closed, nobody else sees why a start failed.
HANDLE startDetached(const std::wstring& cmd, const std::string& logPath, DWORD& error) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE log = CreateFileA(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    // Only the log is handed over (PROC_THREAD_ATTRIBUTE_HANDLE_LIST), never the game's other inheritable handles.
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si.StartupInfo;
    LPPROC_THREAD_ATTRIBUTE_LIST initialized = nullptr;
    std::vector<uint8_t> attrs;
    DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
    BOOL inherit = FALSE;
    if (log != INVALID_HANDLE_VALUE) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        attrs.resize(size);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
        if (InitializeProcThreadAttributeList(list, 1, 0, &size)) initialized = list;
        if (initialized && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &log, sizeof log, nullptr, nullptr)) {
            si.StartupInfo.cb = sizeof si;
            si.lpAttributeList = list;
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdOutput = log;
            si.StartupInfo.hStdError = log;
            flags |= EXTENDED_STARTUPINFO_PRESENT;
            inherit = TRUE;
        }
    }
    PROCESS_INFORMATION pi{};
    std::wstring line = cmd;
    auto* startup = reinterpret_cast<STARTUPINFOW*>(&si);
    BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, inherit, flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, startup, &pi);
    if (!ok) {
        line = cmd;
        ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, inherit, flags, nullptr, nullptr, startup, &pi);
    }
    error = ok ? ERROR_SUCCESS : GetLastError();
    if (initialized) DeleteProcThreadAttributeList(initialized);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

// What the menu shows under the title: the pick to confirm, a read in progress, or why there is nothing.
std::string status(uint64_t now) {
    if (g_quitAt) return "Restarting the game on the server...";
    if (g_starting) return "Checking that the game can start on it...";
    if (!g_armed.empty() && now - g_armedAt < 5000) return "Enter again: the game restarts on " + g_armed;
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_reading) return "Reading the server list...";
    return g_error;
}

// Enter on a server row: once arms it, twice (within 5 s) starts the game on it (vimp.exe checks first).
void press(const serverlist::Server& s, uint64_t now) {
    const std::string name = serverlist::title(s);
    if (!lobby::g_on && s.addr == g_cfg.server) {
        g_armed.clear();
        ui::notice("Servers", "You are on this server", kit::kAqua);
        return;
    }
    if (s.locked) {
        ui::notice("Servers", name + " has a password: join it from the VI:MP window", kit::kWarn);
        return;
    }
    if (g_armed != name || now - g_armedAt >= 5000) {
        g_armed = name;
        g_armedAt = now;
        return;
    }
    g_armed.clear();
    if (g_starting || g_quitAt) return;
    std::wstring host = hostExe();
    if (host.empty()) {
        ui::notice("Servers", "vimp.exe was not found", kit::kDanger);
        return;
    }
    // This game closes only once vimp.exe says it can start the next one (`--dry-run`: the layer and the game are
    // found, the server's address is good); else the player stays here and reads why.
    g_starting = true;
    std::wstring cmd = serverlist::playCommand(host, widen(s.addr), layerExe(), GetCurrentProcessId());
    std::string addr = s.addr;
    std::thread([cmd, addr] {
        std::string out, why;
        int code = -1;
        DWORD error = ERROR_SUCCESS;
        HANDLE process = nullptr;
        if (!capture(cmd + L" --dry-run", out, &code))
            why = "vimp.exe did not start";
        else if (code != 0) {
            // Its last line that says what is wrong ("vimp: ...").
            for (const std::string& l : serverlist::split(out, '\n'))
                if (l.rfind("vimp: ", 0) == 0) why = l.substr(6);
            if (!why.empty() && why.back() == '\r') why.pop_back();
            if (why.empty()) why = "vimp.exe cannot start the game (code " + std::to_string(code) + ")";
        } else if (!(process = startDetached(cmd, g_dir + "vimp-switch.log", error))) {
            why = "Could not start vimp.exe (Windows error " + std::to_string(error) + ")";
        }
        if (process) {
            logf("lobby: %s picked: launcher started; check vimp-switch.log for its next steps", addr.c_str());
            g_switchProcess.store(process);
            g_quitAt = GetTickCount64() + 1500;
        } else {
            logf("lobby: cannot start the game on %s: %s", addr.c_str(), why.c_str());
            std::lock_guard<std::mutex> lk(g_failMu);
            g_fail = why;
        }
        g_starting = false;
    }).detach();
}

// Every frame while offline, and while connected for a pick that closes the game.
void step(bool worldUp, uint64_t now) {
    {
        std::lock_guard<std::mutex> lk(g_failMu);
        if (!g_fail.empty()) {
            ui::notice("Servers", g_fail, kit::kDanger);
            g_fail.clear();
        }
    }
    const uint64_t quitAt = g_quitAt;
    if (quitAt && now >= quitAt) {
        HANDLE process = g_switchProcess.exchange(nullptr);
        g_quitAt = 0;
        const DWORD state = process ? WaitForSingleObject(process, 0) : WAIT_FAILED;
        if (state == WAIT_TIMEOUT) {
            CloseHandle(process);
            logf("%s", crashlog::switchCloseMessage);
            markServerSwitchIntent();
            if (!TerminateProcess(GetCurrentProcess(), 0)) {
                const DWORD error = GetLastError();
                logf("lobby: server-switch close failed (Windows error %lu); see vimp-switch.log", error);
                ui::notice("Servers", "Could not close this game. See vimp-switch.log.", kit::kDanger);
            }
        } else {
            DWORD code = 0;
            if (state == WAIT_OBJECT_0 && GetExitCodeProcess(process, &code))
                logf("lobby: launcher exited before the switch (code %lu); see vimp-switch.log", code);
            else
                logf("lobby: could not confirm the launcher was still running; see vimp-switch.log");
            if (process) CloseHandle(process);
            ui::notice("Servers", "The restart did not start. See vimp-switch.log beside vimp.asi.", kit::kDanger);
        }
    }
    if (!g_on) return;
    if (!g_readAt && !g_reading) refresh();
    if (worldUp && !g_autoOpened) {
        g_autoOpened = true;
        g_wantMenu = true;
        logf("lobby: the world is up, offline: the server list opens (F2)");
    }
}

// Offline, the badge says so: no join screen, no "Connecting".
void draw(bool paused) {
    if (paused) return;
    kit::notices();
    kit::BadgeView v;
    v.link = 5;
    v.name = g_cfg.name;
    v.ver = std::string("v") + VIMP_VERSION_STR;
    v.reason = iniString("menu_key", "F2");  // the key that opens the list
    kit::badge(v);
}

}  // namespace lobby
