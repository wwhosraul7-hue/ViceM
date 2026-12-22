#include "cs.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "Synchronization.lib")

namespace cs {
namespace {

using hostfxr_handle = void*;
struct hostfxr_initialize_parameters {
    size_t size;
    const wchar_t* host_path;
    const wchar_t* dotnet_root;
};
using hostfxr_initialize_for_runtime_config_fn = int32_t(__cdecl*)(const wchar_t* runtime_config_path,
                                                                   const hostfxr_initialize_parameters* parameters,
                                                                   hostfxr_handle* host_context_handle);
using hostfxr_get_runtime_delegate_fn = int32_t(__cdecl*)(const hostfxr_handle host_context_handle, int32_t type, void** delegate);
using hostfxr_close_fn = int32_t(__cdecl*)(const hostfxr_handle host_context_handle);
using hostfxr_error_writer_fn = void(__cdecl*)(const wchar_t* message);
using hostfxr_set_error_writer_fn = hostfxr_error_writer_fn(__cdecl*)(hostfxr_error_writer_fn error_writer);
constexpr int32_t hdt_load_assembly_and_get_function_pointer = 5;
using load_assembly_and_get_function_pointer_fn = int(__stdcall*)(const wchar_t* assembly_path, const wchar_t* type_name,
                                                                  const wchar_t* method_name, const wchar_t* delegate_type_name,
                                                                  void* reserved, void** delegate);
const wchar_t* const kUnmanagedCallersOnly = reinterpret_cast<const wchar_t*>(-1);

struct Buf {
    const uint8_t* p;
    int32_t n;
};
using InitFn = int(__stdcall*)(void* host, void* put);
using DispatchFn = int(__stdcall*)(const Buf* fields, int32_t count, void* out);

constexpr int kCall = 1, kReply = 2, kFail = 3;
constexpr LONG kGame = 0, kNet = 1;

Env g_env;
std::string g_version;
bool g_ready = false;
DispatchFn g_dispatch = nullptr;

struct Msg {
    int kind = 0;
    std::vector<std::string> f;
};
Msg g_slot;
volatile LONG g_turn = kGame;

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

template <typename Slow>
void waitTurn(LONG me, Slow slow) {
    for (int i = 0; i < 2000; ++i) {
        if (g_turn == me) return;
        YieldProcessor();
    }
    while (true) {
        LONG v = g_turn;
        if (v == me) return;
        if (!WaitOnAddress(&g_turn, &v, sizeof v, 1000)) slow();
    }
}

void give(int kind, std::vector<std::string>&& f, LONG to) {
    g_slot.kind = kind;
    g_slot.f = std::move(f);
    InterlockedExchange(&g_turn, to);
    WakeByAddressSingle(const_cast<LONG*>(&g_turn));
}

Msg take() {
    Msg m = std::move(g_slot);
    g_slot = Msg{};
    return m;
}

const std::string& field(const Msg& m, size_t i) {
    static const std::string none;
    return i < m.f.size() ? m.f[i] : none;
}

void __stdcall put(void* out, const uint8_t* p, int32_t n) {
    static_cast<std::string*>(out)->assign(reinterpret_cast<const char*>(p), n > 0 ? static_cast<size_t>(n) : 0);
}

void serveOnNet(const Msg& m) {
    std::vector<Buf> b;
    for (const auto& s : m.f) b.push_back({reinterpret_cast<const uint8_t*>(s.data()), static_cast<int32_t>(s.size())});
    std::string out;
    const int rc = g_dispatch(b.data(), static_cast<int32_t>(b.size()), &out);
    give(rc == 0 ? kReply : kFail, {std::move(out)}, kGame);
}

int __stdcall hostCall(const Buf* f, int32_t n, Buf* result) {
    static thread_local std::string answer;
    std::vector<std::string> fields;
    for (int32_t i = 0; i < n; ++i) fields.emplace_back(reinterpret_cast<const char*>(f[i].p), static_cast<size_t>(f[i].n));
    give(kCall, std::move(fields), kGame);
    while (true) {
        waitTurn(kNet, [] {});
        Msg m = take();
        if (m.kind == kCall) {
            serveOnNet(m);
            continue;
        }
        answer = field(m, 0);
        result->p = reinterpret_cast<const uint8_t*>(answer.data());
        result->n = static_cast<int32_t>(answer.size());
        return m.kind == kReply ? 0 : 1;
    }
}

std::vector<std::filesystem::path> dotnetRoots() {
    std::vector<std::filesystem::path> roots;
    if (!g_env.dotnet.empty()) roots.emplace_back(widen(g_env.dotnet));
    wchar_t buf[MAX_PATH];
    for (const wchar_t* var : {L"DOTNET_ROOT_X64", L"DOTNET_ROOT"}) {
        DWORD got = GetEnvironmentVariableW(var, buf, MAX_PATH);
        if (got > 0 && got < MAX_PATH) roots.emplace_back(std::wstring(buf, got));
    }
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\dotnet\\Setup\\InstalledVersions\\x64", L"InstallLocation",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, buf, &size) == ERROR_SUCCESS)
        roots.emplace_back(buf);
    DWORD got = GetEnvironmentVariableW(L"ProgramFiles", buf, MAX_PATH);
    if (got > 0 && got < MAX_PATH) roots.emplace_back(std::filesystem::path(std::wstring(buf, got)) / L"dotnet");
    return roots;
}

bool newer(const std::wstring& a, const std::wstring& b) {
    auto parts = [](const std::wstring& v) {
        std::vector<long> p;
        size_t at = 0;
        while (at < v.size() && p.size() < 3) {
            p.push_back(std::wcstol(v.c_str() + at, nullptr, 10));
            size_t dot = v.find(L'.', at);
            if (dot == std::wstring::npos) break;
            at = dot + 1;
        }
        p.resize(3);
        p.push_back(v.find(L'-') == std::wstring::npos ? 1 : 0);
        return p;
    };
    return parts(a) > parts(b);
}

std::filesystem::path findHostfxr(std::filesystem::path& root) {
    for (const auto& r : dotnetRoots()) {
        std::error_code ec;
        std::filesystem::path best;
        std::wstring bestVersion;
        for (const auto& d : std::filesystem::directory_iterator(r / L"host" / L"fxr", ec)) {
            const std::wstring v = d.path().filename().wstring();
            if (std::filesystem::exists(d.path() / L"hostfxr.dll", ec) && (best.empty() || newer(v, bestVersion))) {
                best = d.path() / L"hostfxr.dll";
                bestVersion = v;
            }
        }
        if (!best.empty()) {
            root = r;
            return best;
        }
    }
    return {};
}

std::wstring g_hostErrors;
void __cdecl hostError(const wchar_t* message) {
    if (g_hostErrors.size() < 4000) g_hostErrors += std::wstring(message) + L" ";
}

std::string boot(const std::string& dir) {
    std::filesystem::path root;
    const std::filesystem::path fxr = findHostfxr(root);
    if (fxr.empty()) return ".NET not found: extract the release's VI-MP-runtimes zip into VI:MP's folder (its dotnet folder goes beside vimp.exe), or install the .NET 10 runtime or newer (x64)";
    HMODULE lib = LoadLibraryExW(fxr.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!lib) return "cannot load " + fxr.string();
    auto init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(GetProcAddress(lib, "hostfxr_initialize_for_runtime_config"));
    auto getDelegate = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(GetProcAddress(lib, "hostfxr_get_runtime_delegate"));
    auto close = reinterpret_cast<hostfxr_close_fn>(GetProcAddress(lib, "hostfxr_close"));
    auto setErrors = reinterpret_cast<hostfxr_set_error_writer_fn>(GetProcAddress(lib, "hostfxr_set_error_writer"));
    if (!init || !getDelegate || !close) return fxr.string() + " is too old: install the .NET 10 runtime or newer";
    if (setErrors) setErrors(hostError);
    const std::wstring wdir = widen(dir);
    const std::wstring config = wdir + L"CitizenFX.Core.Client.runtimeconfig.json";
    const std::wstring assembly = wdir + L"CitizenFX.Core.Client.dll";
    if (!std::filesystem::exists(assembly)) return "the C# API is not there (" + narrow(assembly) + ")";
    const std::wstring wroot = root.wstring();
    hostfxr_initialize_parameters params{sizeof(hostfxr_initialize_parameters), nullptr, wroot.c_str()};
    hostfxr_handle ctx = nullptr;
    const int32_t rc = init(config.c_str(), &params, &ctx);
    if (rc < 0 || !ctx) {
        if (ctx) close(ctx);
        char code[16];
        snprintf(code, sizeof code, "0x%08X", static_cast<unsigned>(rc));
        return std::string("the .NET runtime did not start (") + code + "): " +
               (g_hostErrors.empty() ? "install the .NET 10 runtime or newer (x64)" : narrow(g_hostErrors));
    }
    load_assembly_and_get_function_pointer_fn load = nullptr;
    getDelegate(ctx, hdt_load_assembly_and_get_function_pointer, reinterpret_cast<void**>(&load));
    close(ctx);
    if (!load) return "the .NET runtime gave no way to load the API";
    InitFn initFn = nullptr;
    const wchar_t* type = L"Vimp.Host.Game, CitizenFX.Core.Client";
    if (load(assembly.c_str(), type, L"Init", kUnmanagedCallersOnly, nullptr, reinterpret_cast<void**>(&initFn)) != 0 || !initFn ||
        load(assembly.c_str(), type, L"Dispatch", kUnmanagedCallersOnly, nullptr, reinterpret_cast<void**>(&g_dispatch)) != 0 || !g_dispatch)
        return "the C# API in " + narrow(assembly) + " does not match this vimp.asi" + (g_hostErrors.empty() ? "" : ": " + narrow(g_hostErrors));
    if (setErrors) setErrors(nullptr);
    if (initFn(reinterpret_cast<void*>(&hostCall), reinterpret_cast<void*>(&put)) != 0) return "the C# API did not start";
    std::string version;
    const std::string hello = "hello";
    Buf b{reinterpret_cast<const uint8_t*>(hello.data()), static_cast<int32_t>(hello.size())};
    if (g_dispatch(&b, 1, &version) != 0) return "the C# API did not answer: " + version;
    g_version = version;
    return {};
}

void serveOnGame(const Msg& m) {
    const std::string &res = field(m, 0), &op = field(m, 1), &a = field(m, 2), &b = field(m, 3);
    std::string out;
    bool ok = true;
    if (op == "print") {
        if (g_env.print) g_env.print(res, a);
    } else if (op == "error") {
        if (g_env.error) g_env.error(res, a);
    } else if (op == "file") {
        if (!g_env.file || !g_env.file(res, a, out)) out.clear();
    } else {
        ok = g_env.lua && g_env.lua(res, op, a, b, field(m, 4), out);
    }
    give(ok ? kReply : kFail, {std::move(out)}, kNet);
}

bool toNet(std::vector<std::string>&& fields, std::string& out) {
    if (!g_ready) {
        out = "C# is not running here";
        return false;
    }
    const std::string what = fields.size() > 1 ? fields[1] + ": " + fields[0] : fields.empty() ? "" : fields[0];
    give(kCall, std::move(fields), kNet);
    const ULONGLONG t0 = GetTickCount64();
    bool said = false;
    while (true) {
        waitTurn(kGame, [&] {
            if (!said && GetTickCount64() - t0 > 10000) {
                said = true;
                if (g_env.log) g_env.log("scripts: C# (" + what + ") has run for more than 10 seconds; the game waits for it");
            }
        });
        Msg m = take();
        if (m.kind == kCall) {
            serveOnGame(m);
            continue;
        }
        out = field(m, 0);
        return m.kind == kReply;
    }
}

}

bool init(const std::string& dir, const Env& env, std::string& why) {
    if (g_ready) return true;
    g_env = env;
    struct Started {
        std::atomic<int> state{0};
        std::string error;
    };
    auto started = std::make_shared<Started>();
    std::thread([started, dir] {
        started->error = boot(dir);
        const bool ok = started->error.empty();
        started->state.store(ok ? 1 : -1);
        started->state.notify_all();
        if (!ok) return;
        while (true) {
            waitTurn(kNet, [] {});
            Msg m = take();
            if (m.kind == kCall) serveOnNet(m);
        }
    }).detach();
    started->state.wait(0);
    if (started->state.load() < 0) {
        why = started->error;
        return false;
    }
    g_ready = true;
    return true;
}

bool ready() { return g_ready; }

std::string version() { return g_version; }

std::string start(const std::string& res) {
    std::string out;
    return toNet({"start", res}, out) ? std::string() : out;
}

std::string load(const std::string& res, const std::string& file, const std::string& bytes) {
    std::string out;
    return toNet({"load", res, file, "", bytes}, out) ? std::string() : out;
}

void stop(const std::string& res) {
    std::string out;
    if (!toNet({"stop", res}, out) && g_env.print) g_env.print(res, "stop: " + out);
}

bool ref(const std::string& res, const std::string& id, const std::string& src, const std::string& payload, std::string& out) {
    return toNet({"ref", res, id, src, payload}, out);
}

void tick(const std::string& res) {
    std::string out;
    if (!toNet({"tick", res}, out) && g_env.error) g_env.error(res, "tick: " + out);
}

}
