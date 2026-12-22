#include "js.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <set>
#include <thread>
#include <vector>

#include <libplatform/libplatform.h>
#include <v8.h>

#include "js_api_js.h"
#include "js_client_js.h"

namespace js {
namespace {

constexpr uint64_t kTooLongMs = 10000;
constexpr size_t kHeapLimit = size_t{1024} << 20;

Env g_env;
bool g_ready = false;
v8::Isolate* g_iso = nullptr;
v8::Global<v8::Context> g_host;
v8::Global<v8::Object> g_api;
std::map<std::string, v8::Global<v8::Function>> g_fns;

struct Res {
    v8::Global<v8::Context> ctx;
    std::set<std::string> missing;
};
std::map<std::string, Res> g_res;

int g_depth = 0;
std::atomic<uint64_t> g_since{0};
std::atomic<bool> g_killed{false};

struct Rejected {
    v8::Global<v8::Promise> promise;
    std::string res, text;
};
std::vector<Rejected> g_rejected;

void log(const std::string& s) {
    if (g_env.log) g_env.log(s);
}

v8::Local<v8::String> newStr(const std::string& s) {
    return v8::String::NewFromUtf8(g_iso, s.data(), v8::NewStringType::kNormal, static_cast<int>(s.size()))
        .FromMaybe(v8::String::Empty(g_iso));
}

std::string str(v8::Local<v8::Value> v) {
    if (v.IsEmpty()) return {};
    v8::String::Utf8Value u(g_iso, v);
    return *u ? std::string(*u, static_cast<size_t>(u.length())) : std::string();
}

v8::Local<v8::Uint8Array> bytes(const std::string& s) {
    v8::Local<v8::ArrayBuffer> ab = v8::ArrayBuffer::New(g_iso, s.size());
    if (!s.empty()) std::memcpy(ab->Data(), s.data(), s.size());
    return v8::Uint8Array::New(ab, 0, s.size());
}

std::string bytesOf(v8::Local<v8::Value> v) {
    if (v.IsEmpty() || !v->IsArrayBufferView()) return {};
    v8::Local<v8::ArrayBufferView> view = v.As<v8::ArrayBufferView>();
    std::string s(view->ByteLength(), '\0');
    if (!s.empty()) view->CopyContents(s.data(), s.size());
    return s;
}

std::string errText(v8::Local<v8::Context> ctx, v8::TryCatch& tc) {
    if (tc.HasTerminated() || g_iso->IsExecutionTerminating())
        return "stopped: it ran for more than " + std::to_string(kTooLongMs / 1000) + " seconds";
    std::string out;
    v8::Local<v8::Value> st;
    if (tc.StackTrace(ctx).ToLocal(&st) && st->IsString()) out = str(st);
    if (out.empty()) out = str(tc.Exception());
    v8::Local<v8::Message> m = tc.Message();
    if (!m.IsEmpty() && out.find("\n    at ") == std::string::npos) {
        std::string where = str(m->GetScriptResourceName());
        int line = m->GetLineNumber(ctx).FromMaybe(0);
        if (!where.empty()) out = where + ":" + std::to_string(line) + ": " + out;
    }
    return out;
}

void reportRejections() {
    if (g_rejected.empty()) return;
    std::vector<Rejected> list;
    list.swap(g_rejected);
    for (auto& r : list) {
        if (r.res.empty() || !g_env.error) log("[js] unhandled promise rejection: " + r.text);
        else g_env.error(r.res, "unhandled promise rejection: " + r.text);
    }
}

struct Enter {
    v8::Isolate::Scope isolate;
    v8::HandleScope handles;
    Enter() : isolate(g_iso), handles(g_iso) {
        if (g_depth++ == 0) {
            ULONG_PTR lo = 0, hi = 0;
            GetCurrentThreadStackLimits(&lo, &hi);
            const uintptr_t sp = reinterpret_cast<uintptr_t>(&lo);
            const uintptr_t margin = std::min<uintptr_t>(256 * 1024, (sp - lo) / 2);
            g_iso->SetStackLimit(lo + margin);
            g_since = GetTickCount64();
            g_killed = false;
            g_iso->CancelTerminateExecution();
        }
    }
    ~Enter() {
        if (g_depth == 1) {
            if (!g_iso->IsExecutionTerminating()) {
                g_iso->PerformMicrotaskCheckpoint();
                reportRejections();
            }
            if (g_iso->IsExecutionTerminating()) g_iso->CancelTerminateExecution();
            g_since = 0;
        }
        --g_depth;
    }
    Enter(const Enter&) = delete;
    Enter& operator=(const Enter&) = delete;
};

v8::MaybeLocal<v8::Value> callApi(const char* name, int argc, v8::Local<v8::Value>* argv) {
    v8::Local<v8::Context> host = g_host.Get(g_iso);
    v8::Context::Scope scope(host);
    auto it = g_fns.find(name);
    if (it == g_fns.end()) return {};
    return it->second.Get(g_iso)->Call(host, g_api.Get(g_iso), argc, argv);
}

void hostCall(const v8::FunctionCallbackInfo<v8::Value>& info) {
    const std::string op = str(info[0]), res = str(info[1]), a = str(info[2]), b = str(info[3]);
    if (op == "print") {
        if (g_env.print) g_env.print(res, a);
        info.GetReturnValue().Set(bytes({}));
        return;
    }
    if (op == "error") {
        if (g_env.error) g_env.error(res, a);
        if (!g_iso->IsExecutionTerminating()) info.GetReturnValue().Set(bytes({}));
        return;
    }
    std::string out = "no Lua state";
    const bool ok = g_env.lua && g_env.lua(res, op, a, b, bytesOf(info[4]), out);
    if (g_iso->IsExecutionTerminating()) return;
    if (!ok) {
        g_iso->ThrowException(v8::Exception::Error(newStr(out)));
        return;
    }
    info.GetReturnValue().Set(bytes(out));
}

void utf8(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Local<v8::String> s;
    if (!info[0]->ToString(g_iso->GetCurrentContext()).ToLocal(&s)) return;
    const int n = s->Utf8Length(g_iso);
    v8::Local<v8::ArrayBuffer> ab = v8::ArrayBuffer::New(g_iso, static_cast<size_t>(n));
    if (n > 0) s->WriteUtf8(g_iso, static_cast<char*>(ab->Data()), n, nullptr, v8::String::NO_NULL_TERMINATION);
    info.GetReturnValue().Set(v8::Uint8Array::New(ab, 0, static_cast<size_t>(n)));
}

void text(const v8::FunctionCallbackInfo<v8::Value>& info) {
    if (!info[0]->IsArrayBufferView()) {
        info.GetReturnValue().Set(v8::String::Empty(g_iso));
        return;
    }
    v8::Local<v8::ArrayBufferView> view = info[0].As<v8::ArrayBufferView>();
    const size_t n = view->ByteLength();
    std::string s(n, '\0');
    if (n) view->CopyContents(s.data(), n);
    info.GetReturnValue().Set(newStr(s));
}

void now(const v8::FunctionCallbackInfo<v8::Value>& info) {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    info.GetReturnValue().Set(static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
}

v8::Intercepted lazyNative(v8::Local<v8::Name> prop, const v8::PropertyCallbackInfo<v8::Value>& info) {
    if (!prop->IsString()) return v8::Intercepted::kNo;
    const std::string n = str(prop);
    if (n.empty() || n[0] < 'A' || n[0] > 'Z') return v8::Intercepted::kNo;
    const std::string res = str(info.Data());
    auto r = g_res.find(res);
    if (r == g_res.end() || r->second.missing.count(n)) return v8::Intercepted::kNo;
    v8::Local<v8::Context> ctx = g_iso->GetCurrentContext();
    v8::Local<v8::Value> fn;
    {
        v8::TryCatch tc(g_iso);
        v8::Local<v8::Value> argv[2] = {newStr(res), prop};
        if (!callApi("native", 2, argv).ToLocal(&fn) || !fn->IsFunction()) {
            if (!g_iso->IsExecutionTerminating()) r->second.missing.insert(n);
            return v8::Intercepted::kNo;
        }
    }
    (void)info.Holder()->CreateDataProperty(ctx, prop, fn);
    info.GetReturnValue().Set(fn);
    return v8::Intercepted::kYes;
}

std::string ownerOf(v8::Local<v8::Object> o) {
    v8::Local<v8::Context> made;
    if (!o->GetCreationContext(g_iso).ToLocal(&made)) return {};
    for (const auto& [name, r] : g_res)
        if (r.ctx == made) return name;
    return {};
}

void onReject(v8::PromiseRejectMessage m) {
    v8::Local<v8::Promise> p = m.GetPromise();
    if (m.GetEvent() == v8::kPromiseRejectWithNoHandler) {
        std::string t;
        v8::Local<v8::Value> v = m.GetValue();
        if (!v.IsEmpty()) {
            if (v->IsObject()) {
                v8::Local<v8::Value> st;
                v8::Local<v8::Context> ctx = g_iso->GetCurrentContext();
                if (v.As<v8::Object>()->Get(ctx, newStr("stack")).ToLocal(&st) && st->IsString()) t = str(st);
            }
            if (t.empty()) t = str(v);
        }
        g_rejected.push_back({v8::Global<v8::Promise>(g_iso, p), ownerOf(p), t});
    } else if (m.GetEvent() == v8::kPromiseHandlerAddedAfterReject) {
        g_rejected.erase(std::remove_if(g_rejected.begin(), g_rejected.end(), [&](const Rejected& r) { return r.promise == p; }),
                         g_rejected.end());
    }
}

size_t nearHeapLimit(void*, size_t current, size_t) {
    log("[js] the scripts' memory reached " + std::to_string(current >> 20) + " MB: the script that runs is stopped");
    g_iso->TerminateExecution();
    return current + (size_t{64} << 20);
}

void fatal(const char* where, const char* message) {
    log(std::string("[js] V8 failed: ") + (where ? where : "?") + ": " + (message ? message : "?"));
}

void outOfMemory(const char* where, const v8::OOMDetails&) {
    log(std::string("[js] V8 ran out of memory: ") + (where ? where : "?"));
}

void watch() {
    for (;;) {
        Sleep(500);
        const uint64_t since = g_since;
        if (since && GetTickCount64() - since > kTooLongMs && !g_killed.exchange(true)) g_iso->TerminateExecution();
    }
}

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

v8::MaybeLocal<v8::Value> runScript(v8::Local<v8::Context> ctx, const std::string& name, const std::string& src,
                                    std::string& err) {
    v8::Context::Scope scope(ctx);
    v8::TryCatch tc(g_iso);
    v8::ScriptOrigin origin(newStr(name));
    v8::Local<v8::String> source;
    if (!v8::String::NewFromUtf8(g_iso, src.data(), v8::NewStringType::kNormal, static_cast<int>(src.size())).ToLocal(&source)) {
        err = name + ": the file is too big";
        return {};
    }
    v8::Local<v8::Script> script;
    v8::Local<v8::Value> out;
    if (!v8::Script::Compile(ctx, source, &origin).ToLocal(&script) || !script->Run(ctx).ToLocal(&out)) {
        err = errText(ctx, tc);
        return {};
    }
    return out;
}

}

bool init(const std::string& dir, const Env& env, std::string& why) {
    if (g_ready) return true;
    g_env = env;
    for (const char* dll : {"v8.dll", "v8_libplatform.dll"}) {
        if (!LoadLibraryExW(wide(dir + dll).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
            const DWORD e = GetLastError();
            why = std::string(dll) + " did not load from " + dir + " (error " + std::to_string(e) + ")";
            if (GetFileAttributesW(wide(dir).c_str()) == INVALID_FILE_ATTRIBUTES)
                why += ": no v8 folder; extract the release's VI-MP-runtimes zip into VI:MP's folder";
            if (e == ERROR_MOD_NOT_FOUND)
                why += ": the v8 folder needs all its files, and Windows the Visual C++ 2015-2022 x64 runtime";
            return false;
        }
    }
    if (!v8::V8::InitializeICU((dir + "icudtl.dat").c_str())) {
        why = "icudtl.dat did not load from " + dir;
        return false;
    }
    v8::Platform* platform = v8::platform::NewDefaultPlatform(2).release();
    v8::V8::InitializePlatform(platform);
    if (!v8::V8::Initialize()) {
        why = "V8 did not start";
        return false;
    }
    v8::Isolate::CreateParams params;
    params.array_buffer_allocator = v8::ArrayBuffer::Allocator::NewDefaultAllocator();
    params.constraints.ConfigureDefaultsFromHeapSize(0, kHeapLimit);
    g_iso = v8::Isolate::New(params);
    g_iso->SetMicrotasksPolicy(v8::MicrotasksPolicy::kExplicit);
    g_iso->SetPromiseRejectCallback(onReject);
    g_iso->AddNearHeapLimitCallback(nearHeapLimit, nullptr);
    g_iso->SetFatalErrorHandler(fatal);
    g_iso->SetOOMErrorHandler(outOfMemory);

    Enter in;
    v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(g_iso);
    global->Set(g_iso, "__vimp_host", v8::FunctionTemplate::New(g_iso, hostCall));
    global->Set(g_iso, "__vimp_utf8", v8::FunctionTemplate::New(g_iso, utf8));
    global->Set(g_iso, "__vimp_text", v8::FunctionTemplate::New(g_iso, text));
    global->Set(g_iso, "__vimp_now", v8::FunctionTemplate::New(g_iso, now));
    v8::Local<v8::Context> host = v8::Context::New(g_iso, nullptr, global);
    g_host.Reset(g_iso, host);
    v8::Local<v8::Value> api;
    if (runScript(host, "vimp/js_api.js", kJsApi, why).IsEmpty() ||
        !runScript(host, "vimp/js_client.js", kJsClient, why).ToLocal(&api) || !api->IsObject()) {
        if (why.empty()) why = "vimp/js_client.js gave no API";
        return false;
    }
    g_api.Reset(g_iso, api.As<v8::Object>());
    for (const char* f : {"start", "stop", "ref", "tick", "native"}) {
        v8::Local<v8::Value> fn;
        if (!api.As<v8::Object>()->Get(host, newStr(f)).ToLocal(&fn) || !fn->IsFunction()) {
            why = std::string("vimp/js_client.js has no ") + f;
            return false;
        }
        g_fns[f].Reset(g_iso, fn.As<v8::Function>());
    }
    std::thread(watch).detach();
    g_ready = true;
    return true;
}

bool ready() { return g_ready; }

std::string version() { return g_ready ? v8::V8::GetVersion() : ""; }

std::string start(const std::string& res) {
    if (!g_ready) return "JavaScript is not running";
    stop(res);
    Enter in;
    v8::Local<v8::Context> host = g_host.Get(g_iso);
    v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(g_iso);
    global->SetHandler(v8::NamedPropertyHandlerConfiguration(
        lazyNative, nullptr, nullptr, nullptr, nullptr, newStr(res),
        static_cast<v8::PropertyHandlerFlags>(static_cast<int>(v8::PropertyHandlerFlags::kNonMasking) |
                                              static_cast<int>(v8::PropertyHandlerFlags::kOnlyInterceptStrings))));
    v8::Local<v8::Context> ctx = v8::Context::New(g_iso, nullptr, global);
    ctx->SetSecurityToken(host->GetSecurityToken());
    g_res[res].ctx.Reset(g_iso, ctx);
    v8::Context::Scope scope(host);
    v8::TryCatch tc(g_iso);
    v8::Local<v8::Value> argv[2] = {newStr(res), ctx->Global()};
    if (callApi("start", 2, argv).IsEmpty()) {
        std::string e = errText(host, tc);
        g_res.erase(res);
        return e;
    }
    return {};
}

std::string run(const std::string& res, const std::string& file, const std::string& src) {
    auto r = g_res.find(res);
    if (!g_ready || r == g_res.end()) return "its JavaScript did not start";
    Enter in;
    std::string err;
    runScript(r->second.ctx.Get(g_iso), res + "/" + file, src, err);
    return err;
}

void stop(const std::string& res) {
    auto r = g_res.find(res);
    if (!g_ready || r == g_res.end()) return;
    {
        Enter in;
        v8::Context::Scope scope(g_host.Get(g_iso));
        v8::TryCatch tc(g_iso);
        v8::Local<v8::Value> argv[1] = {newStr(res)};
        (void)callApi("stop", 1, argv);
    }
    g_res.erase(res);
}

bool ref(const std::string& res, const std::string& id, const std::string& src, const std::string& payload,
         std::string& out) {
    if (!g_ready) {
        out = "JavaScript is not running";
        return false;
    }
    Enter in;
    v8::Local<v8::Context> host = g_host.Get(g_iso);
    v8::Context::Scope scope(host);
    v8::TryCatch tc(g_iso);
    v8::Local<v8::Value> argv[4] = {newStr(res), newStr(id), newStr(src), bytes(payload)};
    v8::Local<v8::Value> got;
    if (!callApi("ref", 4, argv).ToLocal(&got)) {
        out = errText(host, tc);
        return false;
    }
    out = bytesOf(got);
    return true;
}

void tick(const std::string& res) {
    if (!g_ready || !g_res.count(res)) return;
    std::string err;
    {
        Enter in;
        v8::Local<v8::Context> host = g_host.Get(g_iso);
        v8::Context::Scope scope(host);
        v8::TryCatch tc(g_iso);
        v8::Local<v8::Value> argv[1] = {newStr(res)};
        if (callApi("tick", 1, argv).IsEmpty()) err = errText(host, tc);
    }
    if (!err.empty() && g_env.error) g_env.error(res, err);
}

}
