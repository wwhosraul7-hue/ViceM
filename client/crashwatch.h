// Crashes and hangs of the game, written into our log (vimp-<name>.log), so a game that closes or stands still
// leaves its reason in it (the beta.8 test: inuckles's game stopped writing at 12:29:14 and the server only said
// "lost connection"; nothing said why). Included by vimp.cpp; the part with no game in it is crashlog.h.
//
// - crash_log=1 (the default): a filter for exceptions nobody handles. It writes the code, where (module+offset),
//   what an access violation touched, which thread, our step (g_step) and the stack, then hands the exception on to
//   the filter that was there before (the game's own crash handling goes on as before). Written with WriteFile on
//   the log's own handle, not fprintf: the thread that crashed may hold the C runtime's lock on the file. Checked
//   again every 5 s: a filter set after ours (the game's) stays, behind ours.
// - hang_log_ms=5000 (the default; 0: off): a thread of its own sees when our pass last started. When it is that
//   old it writes "hang:" with where the script thread is (its stack, read while it is held for a moment), again
//   every 15 s while it stays, and "hang: over" when a pass runs again. A loading screen also stops our pass: those
//   lines then say so (the game not in front, or a long load), nothing is done about it.
//
// Log lines start "crash:" and "hang:". VI:MP's own.
#pragma once

#include "crashlog.h"

#include <io.h>

namespace crashwatch {

std::atomic<uint64_t> g_beat{0};        // when our pass last started (nowMs)
std::atomic<DWORD> g_scriptThread{0};   // the thread tick() runs on
HANDLE g_out = INVALID_HANDLE_VALUE;    // our log's handle, for the crash lines
LPTOP_LEVEL_EXCEPTION_FILTER g_prev = nullptr;
volatile LONG g_crashed = 0;

// Where an address is: "module+0xOFFSET", or the bare address in no module.
void where(uint64_t addr, char* out, size_t n) {
    HMODULE m = nullptr;
    char path[MAX_PATH] = "";
    if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(addr), &m) &&
        m && GetModuleFileNameA(m, path, MAX_PATH)) {
        const char* base = path;
        for (const char* p = path; *p; ++p)
            if (*p == '\\' || *p == '/') base = p + 1;
        snprintf(out, n, "%s+0x%llX", base, static_cast<unsigned long long>(addr - reinterpret_cast<uint64_t>(m)));
    } else {
        snprintf(out, n, "0x%llX", static_cast<unsigned long long>(addr));
    }
}

// Up to `max` return addresses from a thread's context (x64 unwind data); a bad frame ends it.
// (A reference: a CONTEXT is 16-aligned and cannot be passed by value.)
int walk(const CONTEXT& from, uint64_t* out, int max) {
    int n = 0;
    CONTEXT ctx = from;
    __try {
        while (n < max && ctx.Rip) {
            out[n++] = ctx.Rip;
            DWORD64 image = 0;
            PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image, nullptr);
            if (!fn) {  // a leaf function: its return address is on top of the stack
                ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
                ctx.Rsp += 8;
            } else {
                void* data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx.Rip, fn, &ctx, &data, &frame, nullptr);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// "a <- b <- c": the addresses by module.
void stackText(const uint64_t* at, int n, char* out, size_t size) {
    size_t used = 0;
    out[0] = 0;
    for (int i = 0; i < n && used + 48 < size; ++i) {
        char w[96];
        where(at[i], w, sizeof w);
        int k = snprintf(out + used, size - used, "%s%s", i ? " <- " : "", w);
        if (k < 0) break;
        used += static_cast<size_t>(k);
    }
}

// A line into our log through its own handle (the crash lines), timed as logf times them, ended as its text mode
// ends them (\r\n).
void rawLine(const char* fmt, ...) {
    if (g_out == INVALID_HANDLE_VALUE) return;
    char body[1536], line[1700];
    va_list a;
    va_start(a, fmt);
    vsnprintf(body, sizeof body, fmt, a);
    va_end(a);
    SYSTEMTIME t;
    GetLocalTime(&t);
    uint32_t srv = 0;
    int n = logServerTime(srv)
                ? snprintf(line, sizeof line, "[%02d:%02d:%02d.%03d s%u.%03u] %s\r\n", t.wHour, t.wMinute, t.wSecond,
                           t.wMilliseconds, srv / 1000, srv % 1000, body)
                : snprintf(line, sizeof line, "[%02d:%02d:%02d.%03d] %s\r\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                           body);
    if (n <= 0) return;
    DWORD wrote = 0;
    WriteFile(g_out, line, static_cast<DWORD>(std::min<size_t>(static_cast<size_t>(n), sizeof line - 1)), &wrote, nullptr);
    FlushFileBuffers(g_out);
}

// True while this thread is in onCrash. After ViceHook reloads its plugins (`reload` in its console), the old vimp.asi can stay
// loaded next to the new one, and each copy's keepFilter puts its onCrash on top and keeps the other's as the one
// before it: A -> B -> A -> ... until the stack runs out (0xC00000FD, blamed on vimp.asi, seen with 0.3.5-beta.8).
// A filter that comes back to itself ends the chain there.
thread_local bool t_inCrash = false;

LONG WINAPI onCrash(EXCEPTION_POINTERS* e) {
    if (t_inCrash) return EXCEPTION_CONTINUE_SEARCH;
    t_inCrash = true;
    struct Leave {
        ~Leave() { t_inCrash = false; }
    } leave;
    if (e && e->ExceptionRecord && InterlockedExchange(&g_crashed, 1) == 0) {
        const EXCEPTION_RECORD& r = *e->ExceptionRecord;
        uint32_t code = static_cast<uint32_t>(r.ExceptionCode);
        const char* name = crashlog::codeName(code);
        char at[128], extra[160] = "";
        where(reinterpret_cast<uint64_t>(r.ExceptionAddress), at, sizeof at);
        if ((code == 0xC0000005u || code == 0xC0000006u) && r.NumberParameters >= 2)
            snprintf(extra, sizeof extra, ", %s 0x%llX", crashlog::accessName(r.ExceptionInformation[0]),
                     static_cast<unsigned long long>(r.ExceptionInformation[1]));
        DWORD tid = GetCurrentThreadId();
        rawLine("crash: the game is closing: %s (0x%08X) at %s%s, thread %lu (%s), our step %s", name ? name : "an exception",
                code, at, extra, tid, tid == g_scriptThread.load() ? "our script thread" : "not our script thread",
                *g_step ? g_step : "-");
        if (e->ContextRecord) {
            uint64_t frames[24];
            int n = walk(*e->ContextRecord, frames, 24);
            static char text[1400];
            stackText(frames, n, text, sizeof text);
            rawLine("crash: stack: %s", n ? text : "(not read)");
        }
        rawLine("crash: (crash_log=1 wrote this; Windows' Event Viewer, Application, has the same as event 1000)");
    }
    return g_prev ? g_prev(e) : EXCEPTION_CONTINUE_SEARCH;
}

// Ours on top; a filter set after ours (the game's) is kept behind it.
void keepFilter() {
    static bool first = true;
    LPTOP_LEVEL_EXCEPTION_FILTER was = SetUnhandledExceptionFilter(onCrash);
    if (was != onCrash) {
        g_prev = was;
        static int said = 0;
        if (was && said++ < 4) {
            char w[128];
            where(reinterpret_cast<uint64_t>(was), w, sizeof w);
            logf(first ? "crash: the crash filter that was there (%s) runs after ours"
                       : "crash: a crash filter (%s) was set after ours: ours goes first again, then it", w);
        }
    }
    first = false;
}

// Where the script thread is now: held for the moment its context and stack are read.
int scriptStack(uint64_t* out, int max) {
    DWORD tid = g_scriptThread.load();
    if (!tid) return 0;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!h) return 0;
    int n = 0;
    if (SuspendThread(h) != static_cast<DWORD>(-1)) {
        CONTEXT ctx = {};
        ctx.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(h, &ctx)) n = walk(ctx, out, max);
        ResumeThread(h);
    }
    CloseHandle(h);
    return n;
}

void sayHang(const char* what, uint64_t standing) {
    uint64_t frames[20];
    int n = scriptStack(frames, 20);
    static char text[1200];
    stackText(frames, n, text, sizeof text);
    logf("hang: %s %.1f s (our step %s, game in front %d); the script thread is at: %s", what, standing / 1000.0,
         *g_step ? g_step : "-", gameInFront() ? 1 : 0, n ? text : "(not read)");
}

// From scriptMain, before the loop: the crash filter and the hang watch.
void start(bool crashLog, int hangMs) {
    if (crashLog) {
        logf("crash: crash_log=1: a crash of the game is written here");  // opens the log if it is not yet
        if (g_log) {
            HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(g_log)));
            if (h != INVALID_HANDLE_VALUE && !DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &g_out, 0, FALSE,
                                                               DUPLICATE_SAME_ACCESS))
                g_out = INVALID_HANDLE_VALUE;
        }
        keepFilter();
    }
    if (!crashLog && hangMs <= 0) return;
    if (hangMs > 0) logf("hang: hang_log_ms=%d: the game standing still that long is written here", hangMs);
    std::thread([crashLog, hangMs] {
        crashlog::Watch w;
        w.hangMs = hangMs > 0 ? static_cast<uint64_t>(hangMs) : 0;
        uint64_t lastFilter = nowMs();
        while (g_keepAlive) {
            Sleep(250);
            uint64_t now = nowMs();
            switch (w.check(now, g_beat.load())) {
            case crashlog::Watch::STUCK: sayHang("our pass has not run for", w.standing(now)); break;
            case crashlog::Watch::STILL: sayHang("still standing:", w.standing(now)); break;
            case crashlog::Watch::OVER: logf("hang: over: our pass ran again after %.1f s", w.lasted / 1000.0); break;
            default: break;
            }
            if (crashLog && now - lastFilter >= 5000) {
                lastFilter = now;
                keepFilter();
            }
        }
    }).detach();
}

// From tick(), as a pass starts.
inline void beat(uint64_t now) {
    g_beat.store(now);
    if (!g_scriptThread.load()) g_scriptThread.store(GetCurrentThreadId());
}

}  // namespace crashwatch
