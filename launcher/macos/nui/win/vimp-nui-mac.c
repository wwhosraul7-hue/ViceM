// vimp-nui-mac.exe: the half of the macOS page host for VI:MP that runs inside Wine.
//
// vimp.asi starts "the page window" as `<VIMP_NUI_HOST> nui --port P --hwnd H --pid PID [--surface]`.
// On Windows that is vimp.exe with WebView2, which does not run under Wine. On a Mac the pages are drawn by a
// native program (macos/vimp-nui/host). It cannot see Windows windows, sections or events, so this small
// program does that part for it, over one local connection:
//
//   - says which local port the game listens on (the native host then talks to the game itself);
//   - reports where the game's client area is on the screen, and whether the game is in front;
//   - with --surface, makes the two named sections of VI:MP's in-game mode (cli/src/nui_surface.rs in the
//     VI:MP source has the layouts) so the game keeps the foreground and puts the keys and the mouse a page
//     should get into the input ring, and passes those events on.
//
// The picture section stays empty: the native host shows the pages in a window of its own over the game.
// Other subcommands (servers, play, stream-fetch) go to the real vimp.exe unchanged.
//
// Build: x86_64-w64-mingw32-gcc -municode -O2 -Wall -Wextra vimp-nui-mac.c -lws2_32 -o vimp-nui-mac.exe
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// ---- layouts shared with vimp.asi (client/nui_surface.h) ------------------------------------------------
enum { kHeaderBytes = 4096, kOffMagic = 0, kOffVersion = 4, kOffWidth = 8, kOffHeight = 12, kOffStride = 16,
       kOffMiddle = 20 };
#define SURFACE_MAGIC 0x49554E56u  // "VNUI"
#define INPUT_MAGIC 0x4E494E56u    // "VNIN"
enum { kInputCapacity = 4096, kEventBytes = 16, kInOffHead = 64, kInOffTail = 128, kInOffEvents = 256 };

static SOCKET g_host = INVALID_SOCKET;

static int send_all(const char *data, int len) {
    for (int off = 0; off < len;) {
        int n = send(g_host, data + off, len - off, 0);
        if (n <= 0) return 0;
        off += n;
    }
    return 1;
}

static int sendf(const char *format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    int len = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    return len > 0 && len < (int)sizeof line && send_all(line, len);
}

static int number(const wchar_t *text, unsigned long long max, unsigned long long *out) {
    if (!text || !*text || wcslen(text) > 20) return 0;
    unsigned long long n = 0;
    for (; *text; ++text) {
        if (*text < L'0' || *text > L'9') return 0;
        unsigned digit = (unsigned)(*text - L'0');
        if (n > (max - digit) / 10) return 0;
        n = n * 10 + digit;
    }
    *out = n;
    return 1;
}

// ---- everything but `nui`: the real vimp.exe, with our standard handles ---------------------------------
static int forward(void) {
    wchar_t path[32768];
    DWORD got = GetEnvironmentVariableW(L"VIMP_NUI_MAC_VIMP", path, 32768);
    if (!got || got >= 32768) {
        // No name given: vimp.exe beside us.
        DWORD n = GetModuleFileNameW(NULL, path, 32768);
        wchar_t *file = n && n < 32768 ? wcsrchr(path, L'\\') : NULL;
        if (!file || (size_t)(file - path) + 10 >= 32768) return 10;
        wcscpy(file + 1, L"vimp.exe");
    }
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 10;
    // Our own name ends where the first unquoted space is. The rest goes on as it came.
    const wchar_t *tail = GetCommandLineW();
    int quoted = 0;
    for (; *tail; ++tail) {
        if (*tail == L'"') quoted = !quoted;
        else if (!quoted && (*tail == L' ' || *tail == L'\t')) break;
    }
    size_t need = wcslen(path) + wcslen(tail) + 3;
    wchar_t *cmd = calloc(need, sizeof *cmd);
    if (!cmd) return 12;
    swprintf(cmd, need, L"\"%ls\"%ls", path, tail);
    // The real vimp.exe must not come back to us, and has no use for the Mac host's port.
    SetEnvironmentVariableW(L"VIMP_NUI_HOST", path);
    SetEnvironmentVariableW(L"VIMP_NUI_MAC_PORT", NULL);
    SetEnvironmentVariableW(L"VIMP_NUI_MAC_TOKEN", NULL);
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi = {0};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    DWORD code = 13;
    if (CreateProcessW(path, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, INFINITE) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    free(cmd);
    return (int)code;
}

// ---- the sections of VI:MP's in-game mode --------------------------------------------------------------
static HANDLE g_inputEvent;
static uint8_t *g_ring;
static unsigned g_generation;
static HANDLE g_surfaceMap;  // the newest picture section; the game keeps the older ones it has open

static uint8_t *make_section(const char *name, uint64_t bytes, HANDLE *handle) {
    *handle = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, (DWORD)(bytes >> 32), (DWORD)bytes, name);
    if (!*handle) return NULL;
    return MapViewOfFile(*handle, FILE_MAP_ALL_ACCESS, 0, 0, kHeaderBytes);
}

// The ring and its event are made once. False when Wine cannot give them: the pages then use the window mode.
static int make_input(DWORD me, char *ring_name, char *event_name, size_t size) {
    snprintf(ring_name, size, "Local\\vimp-nui-input-%lu", me);
    snprintf(event_name, size, "Local\\vimp-nui-input-event-%lu", me);
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                    kInOffEvents + kInputCapacity * kEventBytes, ring_name);
    g_ring = map ? MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
    g_inputEvent = CreateEventA(NULL, FALSE, FALSE, event_name);
    if (!g_ring || !g_inputEvent) return 0;
    uint32_t head[4] = {INPUT_MAGIC, 1, kInputCapacity, kEventBytes};
    memcpy(g_ring, head, sizeof head);
    return 1;
}

// A picture section of the game's size. It is never written: all of it stays transparent.
static int announce_surface(DWORD me, int w, int h, const char *ring_name, const char *event_name) {
    char name[96], frame_event[96];
    snprintf(name, sizeof name, "Local\\vimp-nui-surface-%lu-%u", me, ++g_generation);
    snprintf(frame_event, sizeof frame_event, "Local\\vimp-nui-frame-%lu", me);
    static HANDLE frame;
    if (!frame) frame = CreateEventA(NULL, FALSE, FALSE, frame_event);
    HANDLE map;
    uint8_t *header = make_section(name, (uint64_t)kHeaderBytes + 3ull * (uint64_t)w * 4 * (uint64_t)h, &map);
    if (!header || !frame) return 0;
    uint32_t fields[6] = {SURFACE_MAGIC, 1, (uint32_t)w, (uint32_t)h, (uint32_t)w * 4, 1 /* middle, not fresh */};
    memcpy(header, fields, sizeof fields);
    UnmapViewOfFile(header);
    if (g_surfaceMap) CloseHandle(g_surfaceMap);
    g_surfaceMap = map;
    return sendf("S %s %d %d %s %s %s\n", name, w, h, frame_event, ring_name, event_name);
}

// Passes on what vimp.asi put in the ring since the last look.
static int drain_ring(void) {
    volatile uint32_t *head = (volatile uint32_t *)(g_ring + kInOffHead);
    volatile uint32_t *tail = (volatile uint32_t *)(g_ring + kInOffTail);
    char out[8192];
    int used = 0;
    uint32_t at = *tail, end = *head;
    while (at != end) {
        const uint8_t *e = g_ring + kInOffEvents + (at & (kInputCapacity - 1)) * kEventBytes;
        uint16_t mods;
        uint32_t a;
        int32_t x, y;
        memcpy(&mods, e + 2, 2);
        memcpy(&a, e + 4, 4);
        memcpy(&x, e + 8, 4);
        memcpy(&y, e + 12, 4);
        used += snprintf(out + used, sizeof out - (size_t)used, "I %u %u %u %lu %ld %ld\n", e[0], e[1], mods,
                         (unsigned long)a, (long)x, (long)y);
        ++at;
        if (used > (int)sizeof out - 96 || at == end) {
            MemoryBarrier();
            *tail = at;
            if (!send_all(out, used)) return 0;
            used = 0;
        }
    }
    return 1;
}

// ---- where the game is ---------------------------------------------------------------------------------
typedef struct {
    int visible, front, x, y, w, h, screen_w, screen_h;
} Place;

static void measure(HWND game, DWORD game_pid, Place *p) {
    memset(p, 0, sizeof *p);
    RECT client;
    POINT origin = {0, 0};
    if (!IsWindow(game) || !GetClientRect(game, &client) || !ClientToScreen(game, &origin)) return;
    DWORD front_pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &front_pid);
    p->visible = IsWindowVisible(game) && !IsIconic(game);
    p->front = front_pid == game_pid;
    p->x = origin.x;
    p->y = origin.y;
    p->w = client.right - client.left;
    p->h = client.bottom - client.top;
    p->screen_w = GetSystemMetrics(SM_CXSCREEN);
    p->screen_h = GetSystemMetrics(SM_CYSCREEN);
}

static int nui(int argc, wchar_t **argv) {
    // `nui --port P --hwnd H --pid PID [--surface]`. An option a later vimp.asi adds is passed over.
    unsigned long long game_port = 0, hwnd = 0, game_pid = 0, host_port;
    int surface = 0;
    for (int i = 2; i < argc; ++i) {
        const int value = i + 1 < argc;
        if (!wcscmp(argv[i], L"--surface")) surface = 1;
        else if (value && !wcscmp(argv[i], L"--port")) { if (!number(argv[++i], 65535, &game_port)) return 2; }
        else if (value && !wcscmp(argv[i], L"--hwnd")) { if (!number(argv[++i], ~0ull, &hwnd)) return 2; }
        else if (value && !wcscmp(argv[i], L"--pid")) { if (!number(argv[++i], 0xffffffffull, &game_pid)) return 2; }
    }
    if (!game_port || !game_pid) return 2;
    wchar_t port_text[8];
    char token[65];
    DWORD got = GetEnvironmentVariableW(L"VIMP_NUI_MAC_PORT", port_text, 8);
    if (!got || got >= 8 || !number(port_text, 65535, &host_port) || !host_port ||
        GetEnvironmentVariableA("VIMP_NUI_MAC_TOKEN", token, sizeof token) != 64 ||
        strspn(token, "0123456789abcdef") != 64)
        return 3;
    // Real pixels, whatever scale Wine was given: the native host turns them into the screen's points.
    typedef BOOL(WINAPI * SetAwareness)(HANDLE);
    SetAwareness aware = (SetAwareness)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (aware) aware((HANDLE)-4);  // per monitor, version 2

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 4;
    g_host = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons((u_short)host_port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (g_host == INVALID_SOCKET || connect(g_host, (struct sockaddr *)&address, sizeof address)) return 5;
    int nodelay = 1;
    setsockopt(g_host, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay, sizeof nodelay);
    const HWND game = (HWND)(uintptr_t)hwnd;
    const DWORD me = GetCurrentProcessId();
    if (!sendf("H %s %llu %llu %llu %d\n", token, game_port, hwnd, game_pid, surface)) return 6;
    SecureZeroMemory(token, sizeof token);
    // One byte back: the native host knows us and has reached the game.
    char ok;
    if (recv(g_host, &ok, 1, 0) != 1 || ok != 'K') return 6;
    u_long nonblocking = 1;
    ioctlsocket(g_host, FIONBIO, &nonblocking);

    char ring_name[96] = "", event_name[96] = "", off[4];
    // VIMP_NUI_MAC_INGAME=0: no in-game sections. A page that wants the keyboard then takes the front itself.
    int ingame = surface && !(GetEnvironmentVariableA("VIMP_NUI_MAC_INGAME", off, sizeof off) == 1 && off[0] == '0') &&
                 make_input(me, ring_name, event_name, sizeof ring_name);
    HANDLE game_process = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)game_pid);
    Place last = {-1, -1, 0, 0, 0, 0, 0, 0}, now;
    int surface_w = 0, surface_h = 0;
    ULONGLONG size_since = 0, next_beat = 0;
    for (;;) {
        // The game's own end closes the pages: nothing of ours may outlive it.
        HANDLE waits[2];
        DWORD count = 0;
        if (ingame) waits[count++] = g_inputEvent;
        if (game_process) waits[count++] = game_process;
        DWORD woke = count ? WaitForMultipleObjects(count, waits, FALSE, 16) : (Sleep(16), WAIT_TIMEOUT);
        if (game_process && woke == WAIT_OBJECT_0 + count - 1) break;
        if (ingame && !drain_ring()) break;
        char byte;
        int n = recv(g_host, &byte, 1, 0);
        if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) break;  // the native host is gone

        measure(game, (DWORD)game_pid, &now);
        const ULONGLONG tick = GetTickCount64();
        if (memcmp(&now, &last, sizeof now) || tick >= next_beat) {
            if (!sendf("G %d %d %d %d %d %d %d %d\n", now.visible, now.front, now.x, now.y, now.w, now.h, now.screen_w,
                       now.screen_h))
                break;
            if (now.w != last.w || now.h != last.h) size_since = tick;
            last = now;
            next_beat = tick + 1000;
        }
        // A picture section per size, once the size has stood still for a moment (a window being resized).
        if (ingame && now.w >= 64 && now.h >= 64 && now.w <= 16384 && now.h <= 16384 &&
            (now.w != surface_w || now.h != surface_h) && tick - size_since >= 250) {
            if (!announce_surface(me, now.w, now.h, ring_name, event_name)) {
                ingame = 0;
                if (!sendf("W cannot make the in-game sections (error %lu)\n", GetLastError())) break;
            }
            surface_w = now.w;
            surface_h = now.h;
        }
    }
    closesocket(g_host);
    WSACleanup();
    return 0;
}

int wmain(int argc, wchar_t **argv) {
    if (argc < 2) return 2;
    if (!wcscmp(argv[1], L"nui")) return nui(argc, argv);
    return forward();
}
