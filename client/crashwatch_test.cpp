// crashwatch_test: the crash filter and the hang watch (crashwatch.h) for real, no game. The test starts itself
// again as a child that stands still 2.5 s on its "script thread" and then writes through a null pointer; the child's
// log must then hold the hang (with the stack of where it stood), its end, and the crash (code, place, step, stack).
#include <winsock2.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

// What crashwatch.h takes from vimp.cpp.
FILE* g_log = nullptr;
const char* g_step = "";
std::atomic<bool> g_keepAlive{true};
uint64_t nowMs() { return GetTickCount64(); }
bool gameInFront() { return true; }
bool logServerTime(uint32_t&) { return false; }
void logf(const char* fmt, ...) {
    char line[2048];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    if (g_log) {
        std::fprintf(g_log, "%s\n", line);
        std::fflush(g_log);
    }
}

#include "crashwatch.h"

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

__declspec(noinline) void standStill() {
    g_step = "standing still on purpose";
    Sleep(2500);
}

__declspec(noinline) void crashHere() {
    g_step = "crashing on purpose";
    *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(0x10)) = 1;
}

static int child(const char* path) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    g_log = _fsopen(path, "w", _SH_DENYNO);
    crashwatch::start(true, 1000);
    for (int i = 0; i < 6; ++i) {
        crashwatch::beat(nowMs());
        Sleep(50);
    }
    standStill();
    crashwatch::beat(nowMs());
    Sleep(600);  // the watch sees the pass again
    crashHere();
    return 0;
}

// Two copies of vimp.asi, each keeping the other's filter as the one before it, are a loop: here onCrash is the
// filter before itself. It must come back, not recurse until the stack runs out.
static void filterLoop() {
    EXCEPTION_RECORD r = {};
    r.ExceptionCode = 0xC0000005u;
    CONTEXT ctx = {};
    EXCEPTION_POINTERS e = {&r, &ctx};
    LPTOP_LEVEL_EXCEPTION_FILTER was = crashwatch::g_prev;
    LONG crashed = crashwatch::g_crashed;
    crashwatch::g_prev = crashwatch::onCrash;
    crashwatch::g_crashed = 1;  // writes nothing: only the chain is tested
    check(crashwatch::onCrash(&e) == EXCEPTION_CONTINUE_SEARCH, "a filter chain that loops back to ours ends");
    check(crashwatch::onCrash(&e) == EXCEPTION_CONTINUE_SEARCH, "and the filter still runs after that");
    crashwatch::g_prev = was;
    crashwatch::g_crashed = crashed;
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "child") == 0) return child(argv[2]);
    filterLoop();

    char self[MAX_PATH], tmp[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    GetTempPathA(MAX_PATH, tmp);
    snprintf(path, sizeof path, "%scrashwatch_test_%lu.log", tmp, GetCurrentProcessId());
    std::string cmd = std::string("\"") + self + "\" child \"" + path + "\"";
    STARTUPINFOA si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("FAILED: cannot start the child\n");
        return 1;
    }
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::string log;
    if (FILE* f = std::fopen(path, "rb")) {
        char b[4096];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0) log.append(b, n);
        std::fclose(f);
    }
    DeleteFileA(path);
    std::printf("--- the child's log ---\n%s--- end ---\n", log.c_str());
    auto has = [&](const char* s) { return log.find(s) != std::string::npos; };

    check(code == 0xC0000005u, "the child ended by its access violation");
    check(has("crash: crash_log=1"), "the crash filter said it is on");
    check(has("hang: hang_log_ms=1000"), "the hang watch said it is on");
    check(has("hang: our pass has not run for"), "the stand-still was seen");
    check(has("our step standing still on purpose"), "the hang line has our step");
    check(has("crashwatch_test.exe+0x"), "the hang line has where the script thread stood");
    check(has("hang: over: our pass ran again after"), "its end was seen");
    check(has("crash: the game is closing: EXCEPTION_ACCESS_VIOLATION (0xC0000005) at crashwatch_test.exe+0x"),
          "the crash: its code and place");
    check(has("writing 0x10"), "what it touched");
    check(has("our script thread"), "on which thread");
    check(has("our step crashing on purpose"), "the crash line has our step");
    check(has("crash: stack: crashwatch_test.exe+0x"), "the crash's stack");
    std::printf("crashwatch_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
