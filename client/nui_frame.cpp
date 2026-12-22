// nui_frame.cpp: in-game resource pages drawn into the game's own frame (nui_frame.h says why and how).
//
// Threads: install() runs on the script or pages' thread, disable() on the pages' thread (nui_surface.cpp); the hooks run on whatever threads the
// game presents and submits on. Everything the drawing owns (the Renderer) is touched only under g_drawLock, taken
// with TryAcquire on the render thread (a second presenting thread skips its frame instead of waiting) and by
// disable() once the hooks are gone and no hook is running.
//
// What may never happen on the game's render thread: waiting for the helper (the picture is read from the shared
// section with a plain copy of the rectangle that changed), waiting for the GPU without a bound (at most 100 ms for
// a frame slot of ours, and then the frame is drawn without the page), or an exception escaping (SEH and C++ are both
// caught at the hook; the drawing then stops for the session and the overlay takes over).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>

#include "nui_frame.h"
#include "nui_device_diag.h"
#include "nui_frame_shaders.h"
#include "nui_profile.h"
#include "nui_surface.h"
#include "frame_capture.h"
#include "shot.h"
#include "game_view.h"

#include <atomic>
#include <cstdio>
#include <string>

namespace nuiframe {
namespace {

template <class T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::string hex(long v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08lX", static_cast<unsigned long>(v));
    return b;
}

// ---- state shared by the hooks --------------------------------------------------------------------------------
std::atomic<bool> g_on{false}, g_failed{false}, g_installed{false};
std::atomic<int> g_inHook{0};
std::atomic<uint64_t> g_lastReady{0};
std::atomic<uint32_t> g_draws{0};
std::atomic<uintptr_t> g_profileChain{0};
std::atomic<uint64_t> g_profileUntil{0};
nuiprof::Ring<> g_profile;

uint64_t profileClock() noexcept {
    LARGE_INTEGER t{};
    return QueryPerformanceCounter(&t) ? static_cast<uint64_t>(t.QuadPart) : 0;
}
SRWLOCK g_whyLock = SRWLOCK_INIT;
std::string g_why;
nuigpu::Latch g_gpuLoss;
std::string g_gpuReport;  // Only the F8 command on the game's/script thread uses this.

// Gives up for the session: the hooks pass everything through from now on, the pages' thread sees failed().
void failNow(const std::string& why) {
    AcquireSRWLockExclusive(&g_whyLock);
    if (g_why.empty()) g_why = why;
    ReleaseSRWLockExclusive(&g_whyLock);
    g_on.store(false, std::memory_order_release);
    g_failed.store(true, std::memory_order_release);
}

// ---- vtable slots ------------------------------------------------------------------------------------------
// IDXGISwapChain: Present 8, ResizeBuffers 13; IDXGISwapChain1: Present1 22; IDXGISwapChain3: SetColorSpace1 38,
// ResizeBuffers1 39; ID3D12CommandQueue: ExecuteCommandLists 10 (the order of their declarations in dxgi1_4.h and
// d3d12.h, after IUnknown's 3, IDXGIObject's 4 / ID3D12Object's 4 and the GetDevice of the device children).
constexpr int kSlotPresent = 8, kSlotResize = 13, kSlotPresent1 = 22, kSlotColorSpace = 38, kSlotResize1 = 39, kSlotEcl = 10;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using Resize1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);
using ColorSpaceFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, DXGI_COLOR_SPACE_TYPE);
using EclFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

enum { P_ECL, P_PRESENT, P_PRESENT1, P_RESIZE, P_RESIZE1, P_COLORSPACE, kPatches };
struct Patch {
    void** slot = nullptr;
    void* orig = nullptr;
    void* mine = nullptr;
    bool on = false;
};
Patch g_patch[kPatches];

template <class F>
F orig(int i) {
    return reinterpret_cast<F>(g_patch[i].orig);
}

// Writes one vtable slot, keeping the page's other rights (a vtable may share a page with code).
bool writeSlot(void** slot, void* value) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(slot, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    DWORD want;
    switch (mi.Protect & 0xFF) {
        case PAGE_READONLY: case PAGE_READWRITE: case PAGE_WRITECOPY: want = PAGE_READWRITE; break;
        case PAGE_EXECUTE_READ: case PAGE_EXECUTE_READWRITE: case PAGE_EXECUTE_WRITECOPY: want = PAGE_EXECUTE_READWRITE; break;
        default: return false;
    }
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), want, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

// Puts back every slot that still holds ours (one another overlay hooked after us stays as it is: ours then passes
// through, and this module is never unloaded before the game ends).
void unpatchAll() {
    for (int i = kPatches - 1; i >= 0; --i) {
        Patch& p = g_patch[i];
        if (!p.on) continue;
        if (*p.slot == p.mine) writeSlot(p.slot, p.orig);
        p.on = false;
    }
}

// Waits (at most `ms`) for no hook to be running. True if none is.
bool quiet(int ms) {
    for (int i = 0; i < ms; ++i) {
        if (g_inHook.load(std::memory_order_acquire) == 0) return true;
        Sleep(1);
    }
    return g_inHook.load(std::memory_order_acquire) == 0;
}

struct InHook {
    InHook() { g_inHook.fetch_add(1, std::memory_order_acq_rel); }
    ~InHook() { g_inHook.fetch_sub(1, std::memory_order_acq_rel); }
};

// ---- the game's command queues (ExecuteCommandLists) ----------------------------------------------------------
constexpr int kCandidates = 16;
struct Seen {
    std::atomic<uintptr_t> queue{0}, device{0};
    std::atomic<uint64_t> seen{0};
};
Seen g_seen[kCandidates];
std::atomic<int> g_nSeen{0};
SRWLOCK g_seenLock = SRWLOCK_INIT;
thread_local Candidate t_lastDirect;

void noteQueue(ID3D12CommandQueue* q) {
    const uintptr_t key = reinterpret_cast<uintptr_t>(q);
    const uint64_t now = GetTickCount64();
    if (t_lastDirect.queue == key) {
        t_lastDirect.seen = now;
        const int n = g_nSeen.load(std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            if (g_seen[i].queue.load(std::memory_order_relaxed) == key) g_seen[i].seen.store(now, std::memory_order_relaxed);
        return;
    }
    const int n = g_nSeen.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g_seen[i].queue.load(std::memory_order_relaxed) == key) {
            g_seen[i].seen.store(now, std::memory_order_relaxed);
            t_lastDirect = Candidate{key, g_seen[i].device.load(std::memory_order_relaxed), now};
            return;
        }
    // A queue not seen before: only DIRECT ones can present a frame we draw on.
    const D3D12_COMMAND_QUEUE_DESC d = q->GetDesc();
    if (d.Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return;  // copy and compute queues are looked at each time: cheap
    ID3D12Device* dev = nullptr;
    if (FAILED(q->GetDevice(IID_PPV_ARGS(&dev))) || !dev) return;
    const uintptr_t devKey = reinterpret_cast<uintptr_t>(dev);
    dev->Release();  // kept as a number to compare with, never used
    t_lastDirect = Candidate{key, devKey, now};
    AcquireSRWLockExclusive(&g_seenLock);
    const int m = g_nSeen.load(std::memory_order_relaxed);
    bool have = false;
    for (int i = 0; i < m; ++i) have = have || g_seen[i].queue.load(std::memory_order_relaxed) == key;
    if (!have && m < kCandidates) {
        g_seen[m].device.store(devKey, std::memory_order_relaxed);
        g_seen[m].seen.store(now, std::memory_order_relaxed);
        g_seen[m].queue.store(key, std::memory_order_relaxed);
        g_nSeen.store(m + 1, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_seenLock);
}

void STDMETHODCALLTYPE eclHook(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* lists) {
    InHook in;
    if (g_on.load(std::memory_order_relaxed)) noteQueue(q);
    orig<EclFn>(P_ECL)(q, n, lists);
}

// The swap chain object's first bytes, as pointers (step 1 of pickQueue). An object of DXGI's: readable, but
// guarded all the same.
size_t readWords(const void* at, uintptr_t* out, size_t n) {
    __try {
        std::memcpy(out, at, n * sizeof(uintptr_t));
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// ---- colour space (SetColorSpace1) -----------------------------------------------------------------------------
std::atomic<uintptr_t> g_csChain{0};
std::atomic<uint32_t> g_cs{CS_UNKNOWN};

HRESULT STDMETHODCALLTYPE colorSpaceHook(IDXGISwapChain3* sc, DXGI_COLOR_SPACE_TYPE cs) {
    InHook in;
    const HRESULT hr = orig<ColorSpaceFn>(P_COLORSPACE)(sc, cs);
    if (SUCCEEDED(hr)) {
        g_cs.store(static_cast<uint32_t>(cs), std::memory_order_relaxed);
        g_csChain.store(reinterpret_cast<uintptr_t>(sc), std::memory_order_release);
    }
    return hr;
}

// ---- the drawing ----------------------------------------------------------------------------------------------
constexpr int kFrames = 3;          // frame slots of ours in flight
constexpr int kCursorSize = 32;     // the cursor's picture, in pixels of the client area
constexpr DWORD kSlotWaitMs = 100;  // the most a frame waits for a slot of ours (then it is drawn without the page)
constexpr int kMaxSkips = 300;      // frames in a row without a free slot before giving up
constexpr int kMaxQueueTries = 600; // Presents without finding the game's queue before giving up

struct Ctx {
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12Resource* upload = nullptr;
    uint8_t* mapped = nullptr;
    uint64_t size = 0, fence = 0;
};

struct Renderer {
    uintptr_t chain = 0;      // the swap chain drawn on (compared only)
    uintptr_t rejected = 0;   // the last one that was not the game's window's
    IDXGISwapChain3* sc3 = nullptr;
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12RootSignature* root = nullptr;
    ID3D12PipelineState* pso[4] = {};
    DXGI_FORMAT psoFmt[4] = {};
    ID3D12DescriptorHeap* srvHeap = nullptr;  // 0: the page, 1: the cursor, 2 and 3: game view
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    UINT srvStep = 0;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    uint64_t fenceValue = 0;
    Ctx ctx[kFrames];
    uint32_t frame = 0;
    int skips = 0, queueTries = 0;
    bool deviceReady = false;
    uint32_t loggedFormat = 0xFFFFFFFFu;

    // The page's texture and the cursor's.
    ID3D12Resource* tex = nullptr;
    uint32_t texW = 0, texH = 0;
    D3D12_RESOURCE_STATES texState = D3D12_RESOURCE_STATE_COPY_DEST;
    bool texNeedFull = true;
    ID3D12Resource* cursorTex = nullptr;
    bool cursorFilled = false;

    // The picture's section, opened here (the pages' thread has its own view for the overlay).
    HANDLE map = nullptr;
    uint8_t* view = nullptr;
    uint32_t gen = 0, w = 0, h = 0, front = 2;
    bool taken = false;  // a picture was taken from this section (front holds it)
    bool pictureUndrawn = false;
    uint32_t profileSeq = 0, profileEpoch = 0;
    nuisurf::MissingSurface missing;

    nuisurf::FrameView fv;
};
Renderer g_r;
SRWLOCK g_drawLock = SRWLOCK_INIT;

// Cached per size, used only while the live preview is requested. No retained reference to a swap-chain buffer.
struct ViewScale {
    uint32_t w = 0, h = 0;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    ID3D12Resource* copy = nullptr;    // only when the back buffer cannot be sampled
    ID3D12Resource* middle = nullptr;  // for reduction by more than 2x
    ID3D12Resource* output = nullptr;
    void clear() {
        release(copy);
        release(middle);
        release(output);
    }
};

// Under g_drawLock. A discarded copy must still finish. A failed Signal leaves no safe reuse point.
enum class ShotPhase { Free, Copying, Discarding, Unfenced, Publishing };
struct Shooter {
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    uint64_t value = 0;
    ID3D12Resource* readback = nullptr;
    uint64_t size = 0, bytes = 0;
    ID3D12Resource* spare = nullptr;  // A second small readback only for overlapping live frames.
    uint64_t spareSize = 0;
    bool filtered = false;
    ID3D12PipelineState* scalePso = nullptr;
    ViewScale scale;
    ShotPhase phase = ShotPhase::Free;
    gameview::Request req;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    shot::Kind kind = shot::Kind::None;
    uint32_t w = 0, h = 0;
    uint64_t since = 0;
};
Shooter g_shooter;

// One reusable job. Present retains the mapped buffer even across a change of device.
// The worker only touches memory: no driver, COM or loader calls while stop() drains it.
struct ViewJob {
    const uint8_t* src;
    uint32_t pitch, w, h;
    shot::Kind kind;
    bool filtered;
    ID3D12Resource* buffer;
    gameview::Request request;
};
ViewJob g_viewJob{};
std::atomic<bool> g_publishing{false};
SRWLOCK g_workLock = SRWLOCK_INIT;
PTP_WORK g_viewWork = nullptr;

void CALLBACK publishView(PTP_CALLBACK_INSTANCE, void*, PTP_WORK) {
    const auto& job = g_viewJob;
    try {
        gameview::publish(job.src, job.pitch, job.w, job.h, job.kind, job.filtered, job.request);
    } catch (...) {
        gameview::fail(job.request);
    }
    g_publishing.store(false, std::memory_order_release);
}

// Under g_drawLock. Take the completion once per Present, before reusing either buffer.
bool retireView() {
    if (g_publishing.load(std::memory_order_acquire)) return false;
    if (g_viewJob.buffer) {
        g_viewJob.buffer->Unmap(0, nullptr);
        release(g_viewJob.buffer);
        g_viewJob.request = {};
    }
    return true;
}

bool submitView(const Shooter& s, const uint8_t* p) {
    if (!TryAcquireSRWLockShared(&g_workLock)) return false;
    const bool ready = g_viewWork && g_on.load(std::memory_order_acquire);
    if (ready) {
        g_viewJob = {p + s.fp.Offset, s.fp.Footprint.RowPitch, s.w, s.h, s.kind, s.filtered, s.readback, s.req};
        s.readback->AddRef();
        g_publishing.store(true, std::memory_order_release);
        SubmitThreadpoolWork(g_viewWork);
    }
    ReleaseSRWLockShared(&g_workLock);
    return ready;
}

// Unhook first. A pending callback may be cancelled, an executing one must return before unload.
void stopViews() {
    AcquireSRWLockExclusive(&g_workLock);
    if (g_viewWork) {
        WaitForThreadpoolWorkCallbacks(g_viewWork, TRUE);
        CloseThreadpoolWork(g_viewWork);
        g_viewWork = nullptr;
        g_publishing.store(false, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_workLock);
}

// With the device: released when nothing of ours uses it (`done`: the GPU finished with our lists), else forgotten,
// like the rest of releaseDevice. The publisher holds its own reference to the mapped buffer.
void releaseShooter(bool done) {
    Shooter& s = g_shooter;
    // A replacement swap chain drops one live frame. The next Present can supply another.
    if (done) {
        release(s.readback);
        release(s.spare);
        release(s.list);
        release(s.alloc);
        release(s.fence);
        release(s.scalePso);
        s.scale.clear();
    }
    s = Shooter{};
}

bool waitFence(Renderer& r, uint64_t value, DWORD ms) {
    if (!r.fence || r.fence->GetCompletedValue() >= value) return true;
    if (FAILED(r.fence->SetEventOnCompletion(value, r.fenceEvent))) return false;
    WaitForSingleObject(r.fenceEvent, ms);
    return r.fence->GetCompletedValue() >= value;
}

void closeSection(Renderer& r) {
    if (r.view) UnmapViewOfFile(r.view);
    if (r.map) CloseHandle(r.map);
    r.view = nullptr;
    r.map = nullptr;
    r.gen = r.w = r.h = 0;
    r.front = 2;
    r.taken = r.pictureUndrawn = false;
    r.profileSeq = 0;
}

bool finishFrame(Renderer& r, DWORD ms) {
    // The preview also uses the root signature and heaps. Its submission may follow the last page
    // fence (e.g. a frame where the page wasn't drawn). Fence both on their common queue at teardown.
    const auto phase = g_shooter.phase;
    const bool pending = phase == ShotPhase::Copying || phase == ShotPhase::Discarding || phase == ShotPhase::Unfenced;
    return (!pending || SUCCEEDED(r.queue->Signal(r.fence, ++r.fenceValue))) && waitFence(r, r.fenceValue, ms);
}

// Everything of the device: released once the GPU is done with it, if that happens within `ms`; else forgotten (left
// allocated: freeing what the GPU may still read is worse than a leak), so nothing of it is used again either way.
void releaseDevice(Renderer& r, DWORD ms) {
    const bool done = finishFrame(r, ms);
    auto drop = [done](auto*& p) {
        if (done) release(p);
        else p = nullptr;
    };
    for (Ctx& c : r.ctx) {
        if (done && c.upload && c.mapped) c.upload->Unmap(0, nullptr);
        drop(c.upload);
        drop(c.alloc);
        c = Ctx{};
    }
    drop(r.tex);
    drop(r.cursorTex);
    drop(r.list);
    drop(r.fence);
    for (auto*& p : r.pso) drop(p);
    releaseShooter(done);
    drop(r.root);
    drop(r.srvHeap);
    drop(r.rtvHeap);
    drop(r.queue);
    drop(r.sc3);
    drop(r.dev);
    if (done && r.fenceEvent) CloseHandle(r.fenceEvent);
    r.fenceEvent = nullptr;
    r.fenceValue = 0;
    r.deviceReady = false;
    r.chain = 0;
    g_profileChain.store(0, std::memory_order_relaxed);
    r.texW = r.texH = 0;
    r.cursorFilled = false;
    r.queueTries = r.skips = 0;
}

bool check(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return true;
    if (nuigpu::isDeviceLoss(static_cast<uint32_t>(hr)))
        g_gpuLoss.observe(nuigpu::Stage::Command, static_cast<uint32_t>(hr));
    failNow(std::string(what) + " failed (" + hex(hr) + ")");
    return false;
}

// The parts that do not depend on the back buffer: root signature, heaps, command list, fence, the cursor's texture.
bool makeDevice(Renderer& r) {
    using SerializeFn = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    auto serialize = d3d12 ? reinterpret_cast<SerializeFn>(GetProcAddress(d3d12, "D3D12SerializeRootSignature")) : nullptr;
    if (!serialize) return failNow("no D3D12SerializeRootSignature in d3d12.dll"), false;

    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants = {0, 0, 8};
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable = {1, &range};
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC smp{};
    smp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    smp.MaxLOD = D3D12_FLOAT32_MAX;
    smp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{2, params, 1, &smp, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    const HRESULT hs = serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err);
    release(err);
    if (!check(hs, "D3D12SerializeRootSignature")) return false;
    const HRESULT hr = r.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&r.root));
    release(blob);
    if (!check(hr, "CreateRootSignature")) return false;

    D3D12_DESCRIPTOR_HEAP_DESC sh{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (!check(r.dev->CreateDescriptorHeap(&sh, IID_PPV_ARGS(&r.srvHeap)), "CreateDescriptorHeap (SRV)")) return false;
    D3D12_DESCRIPTOR_HEAP_DESC rh{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (!check(r.dev->CreateDescriptorHeap(&rh, IID_PPV_ARGS(&r.rtvHeap)), "CreateDescriptorHeap (RTV)")) return false;
    r.srvStep = r.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    for (Ctx& c : r.ctx)
        if (!check(r.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&c.alloc)), "CreateCommandAllocator")) return false;
    if (!check(r.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, r.ctx[0].alloc, nullptr, IID_PPV_ARGS(&r.list)), "CreateCommandList"))
        return false;
    r.list->Close();
    if (!check(r.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&r.fence)), "CreateFence")) return false;
    r.fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!r.fenceEvent) return failNow("CreateEvent for the fence failed"), false;

    // The cursor's texture (filled by the first frame that draws it).
    D3D12_HEAP_PROPERTIES def{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = kCursorSize;
    td.Height = kCursorSize;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (!check(r.dev->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r.cursorTex)),
               "CreateCommittedResource (cursor)"))
        return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE at = r.srvHeap->GetCPUDescriptorHandleForHeapStart();
    at.ptr += r.srvStep;
    r.dev->CreateShaderResourceView(r.cursorTex, &sv, at);
    r.deviceReady = true;
    return true;
}

HRESULT createPipeline(Renderer& r, DXGI_FORMAT fmt, bool blend, ID3D12PipelineState** out) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = r.root;
    d.VS = {kNuiFrameVs, sizeof kNuiFrameVs};
    d.PS = {kNuiFramePs, sizeof kNuiFramePs};
    D3D12_RENDER_TARGET_BLEND_DESC& b = d.BlendState.RenderTarget[0];
    b.BlendEnable = blend;
    b.SrcBlend = D3D12_BLEND_ONE;
    b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    b.BlendOp = D3D12_BLEND_OP_ADD;
    b.SrcBlendAlpha = D3D12_BLEND_ONE;
    b.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    b.LogicOp = D3D12_LOGIC_OP_NOOP;
    b.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.DepthStencilState.DepthEnable = FALSE;
    d.DepthStencilState.StencilEnable = FALSE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = fmt;
    d.SampleDesc.Count = 1;
    return r.dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(out));
}

ID3D12PipelineState* psoFor(Renderer& r, DXGI_FORMAT fmt) {
    for (int i = 0; i < 4; ++i)
        if (r.pso[i] && r.psoFmt[i] == fmt) return r.pso[i];
    int slot = 0;
    while (slot < 4 && r.pso[slot]) ++slot;
    if (slot == 4) return nullptr;
    if (!check(createPipeline(r, fmt, true, &r.pso[slot]), "CreateGraphicsPipelineState")) return nullptr;
    r.psoFmt[slot] = fmt;
    return r.pso[slot];
}

// The page's texture at the picture's size (made again when it changes: after the GPU is done with the old one).
bool ensureTexture(Renderer& r, uint32_t w, uint32_t h) {
    if (r.tex && r.texW == w && r.texH == h) return true;
    if (r.tex) {
        if (!waitFence(r, r.fenceValue, 500)) return failNow("the GPU did not finish with the page's texture in 500 ms"), false;
        release(r.tex);
    }
    D3D12_HEAP_PROPERTIES def{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w;
    td.Height = h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (!check(r.dev->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r.tex)),
               "CreateCommittedResource (page)"))
        return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    r.dev->CreateShaderResourceView(r.tex, &sv, r.srvHeap->GetCPUDescriptorHandleForHeapStart());
    r.texW = w;
    r.texH = h;
    r.texState = D3D12_RESOURCE_STATE_COPY_DEST;
    r.texNeedFull = true;
    return true;
}

bool ensureUpload(Renderer& r, Ctx& c, uint64_t bytes) {
    if (c.upload && c.size >= bytes) return true;
    if (c.upload) {
        c.upload->Unmap(0, nullptr);
        release(c.upload);  // this slot's last frame is done (its fence was waited for)
    }
    c.mapped = nullptr;
    c.size = 0;
    const uint64_t size = alignUp(bytes, 64 * 1024);
    D3D12_HEAP_PROPERTIES up{D3D12_HEAP_TYPE_UPLOAD};
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = size;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.Format = DXGI_FORMAT_UNKNOWN;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (!check(r.dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&c.upload)),
               "CreateCommittedResource (upload)"))
        return false;
    D3D12_RANGE none{0, 0};
    void* p = nullptr;
    if (!check(c.upload->Map(0, &none, &p), "Map (upload)")) return false;
    c.mapped = static_cast<uint8_t*>(p);
    c.size = size;
    return true;
}

void barrier(ID3D12GraphicsCommandList* l, ID3D12Resource* res, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    if (from == to) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = from;
    b.Transition.StateAfter = to;
    l->ResourceBarrier(1, &b);
}

void copyRect(ID3D12GraphicsCommandList* l, ID3D12Resource* tex, ID3D12Resource* upload, uint64_t offset, const Upload& u) {
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = tex;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Offset = offset;
    src.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, u.w, u.h, 1, u.pitch};
    l->CopyTextureRegion(&dst, u.x, u.y, 0, &src, nullptr);
}

// The picture's section of the generation the pages' thread announced.
bool openSection(Renderer& r, const nuisurf::FrameView& v, uint64_t now) {
    const std::wstring name(v.section.begin(), v.section.end());
    const HANDLE fresh = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
    if (!fresh) {
        const DWORD error = GetLastError();
        if (!r.missing.retry(error == ERROR_FILE_NOT_FOUND, now))
            failNow("cannot open " + v.section + " (error " + std::to_string(error) + ")");
        return false;
    }
    closeSection(r);
    r.texNeedFull = true;
    r.map = fresh;
    r.view = static_cast<uint8_t*>(MapViewOfFile(r.map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0));
    MEMORY_BASIC_INFORMATION mi{};
    uint32_t magic = 0, ww = 0, hh = 0;
    if (r.view && VirtualQuery(r.view, &mi, sizeof mi) && mi.RegionSize >= nuisurf::surfaceBytes(v.w, v.h)) {
        std::memcpy(&magic, r.view + nuisurf::kOffMagic, 4);
        std::memcpy(&ww, r.view + nuisurf::kOffWidth, 4);
        std::memcpy(&hh, r.view + nuisurf::kOffHeight, 4);
    }
    if (magic != nuisurf::kSurfaceMagic || ww != v.w || hh != v.h || !ww || !hh) {
        closeSection(r);
        return failNow(v.section + " is not a page picture of the size announced"), false;
    }
    r.gen = v.gen;
    r.w = ww;
    r.h = hh;
    r.missing.mapped();
    return true;
}

// Prefer a small GPU-filtered readback for SDR video. On allocation failure keep the CPU path until
// the size or format changes. Screenshots still use the full source, as does linear FP16 for its conversion.
bool prepareScale(Renderer& r, Shooter& s, const D3D12_RESOURCE_DESC& bd) {
    auto& v = s.scale;
    if (v.w == bd.Width && v.h == bd.Height && v.fmt == bd.Format) return v.output != nullptr;
    v.clear(); // The previous copy's fence was reached before this submission.
    v.w = static_cast<uint32_t>(bd.Width);
    v.h = bd.Height;
    v.fmt = bd.Format;
    const auto out = gameview::fit(v.w, v.h);
    if ((out.w == v.w && out.h == v.h) || bd.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ||
        bd.SampleDesc.Count != 1 || bd.DepthOrArraySize != 1 || bd.MipLevels != 1)
        return false;

    constexpr DXGI_FORMAT rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    const bool direct = SUCCEEDED(r.sc3->GetDesc1(&desc)) && (desc.BufferUsage & DXGI_USAGE_SHADER_INPUT) &&
                        !(bd.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    auto texture = [&](ID3D12Resource** res, uint32_t w, uint32_t h, bool target) {
        D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = w;
        td.Height = h;
        td.DepthOrArraySize = td.MipLevels = 1;
        td.SampleDesc.Count = 1;
        td.Format = target ? rgba : bd.Format;
        td.Flags = target ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE;
        const auto initial = target ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_COPY_DEST;
        return SUCCEEDED(r.dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &td, initial, nullptr, IID_PPV_ARGS(res)));
    };
    // At 1440p -> 720p each linear sample already averages four pixels. At 4K a single sample
    // would land on every third texel's centre. Filter at twice the output size first.
    const bool twoPass = v.w > 2 * out.w + 1 || v.h > 2 * out.h + 1;
    if ((!s.scalePso && FAILED(createPipeline(r, rgba, false, &s.scalePso))) ||
        (!direct && !texture(&v.copy, v.w, v.h, false)) ||
        (twoPass && !texture(&v.middle, out.w * 2, out.h * 2, true)) ||
        !texture(&v.output, out.w, out.h, true)) {
        v.clear();
        nuisurf::note("game view: GPU scaling unavailable, filtering on the worker");
        return false;
    }
    nuisurf::note("game view: GPU filtering " + std::to_string(v.w) + "x" + std::to_string(v.h) + " to " +
                  std::to_string(out.w) + "x" + std::to_string(out.h) + (direct ? " (direct)" : " (texture copy)"));
    return true;
}

// Draw with the page's full-screen quad and linear sampler, without blending. Each pass gets
// its own shader-visible descriptor until the copy fence completes. CPU RTV descriptors can be reused.
void scaleView(Renderer& r, Shooter& s, ID3D12Resource* bb) {
    auto* l = s.list;
    auto& v = s.scale;
    auto* source = v.copy ? v.copy : bb;
    const auto prior = v.copy ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_PRESENT;
    if (v.copy) {
        barrier(l, bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
        l->CopyResource(v.copy, bb);
        barrier(l, bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    }
    l->SetGraphicsRootSignature(r.root);
    l->SetDescriptorHeaps(1, &r.srvHeap);
    l->SetPipelineState(s.scalePso);
    l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    const auto q = full();
    const float constants[8] = {q.x0, q.y0, q.x1, q.y1};
    l->SetGraphicsRoot32BitConstants(0, 8, constants, 0);
    auto pass = [&](ID3D12Resource* src, D3D12_RESOURCE_STATES state, ID3D12Resource* dst, UINT index) {
        auto cpu = r.srvHeap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = r.srvHeap->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += index * r.srvStep;
        gpu.ptr += index * r.srvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = src->GetDesc().Format;
        sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        sv.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(0, 1, 2, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
        r.dev->CreateShaderResourceView(src, &sv, cpu);
        const auto rtv = r.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        r.dev->CreateRenderTargetView(dst, nullptr, rtv);
        const auto size = dst->GetDesc();
        const D3D12_VIEWPORT vp{0, 0, static_cast<float>(size.Width), static_cast<float>(size.Height), 0, 1};
        const D3D12_RECT rect{0, 0, static_cast<LONG>(size.Width), static_cast<LONG>(size.Height)};
        barrier(l, src, state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        l->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        l->RSSetViewports(1, &vp);
        l->RSSetScissorRects(1, &rect);
        l->SetGraphicsRootDescriptorTable(1, gpu);
        l->DrawInstanced(4, 1, 0, 0);
        barrier(l, src, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, state);
    };
    if (v.middle) {
        pass(source, prior, v.middle, 2);
        pass(v.middle, D3D12_RESOURCE_STATE_RENDER_TARGET, v.output, 3);
    } else {
        pass(source, prior, v.output, 2);
    }
}

// Copy on the game's queue, before the resource pages. Capture failures do not stop the page renderer.
void takeView(Renderer& r, const gameview::Request& request) {
    Shooter& s = g_shooter;
    auto fail = [&] { gameview::fail(request); };
    if (s.phase == ShotPhase::Unfenced) return fail();
    ID3D12Resource* bb = nullptr;
    if (FAILED(r.sc3->GetBuffer(r.sc3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&bb))) || !bb) return fail();
    D3D12_RESOURCE_DESC bd = bb->GetDesc();
    const uint32_t cs = g_csChain.load(std::memory_order_acquire) == r.chain ? g_cs.load(std::memory_order_relaxed) : CS_UNKNOWN;
    const shot::Kind kind = shot::kindOf(static_cast<uint32_t>(bd.Format), cs);
    if (kind == shot::Kind::None) {
        bb->Release();
        return fail();
    }
    if (!s.alloc) {
        if (FAILED(r.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.alloc))) ||
            FAILED(r.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc, nullptr, IID_PPV_ARGS(&s.list))) ||
            FAILED(r.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s.fence)))) {
            bb->Release();
            release(s.list);
            release(s.alloc);
            release(s.fence);
            return fail();
        }
        s.list->Close();
    }
    const bool scale = prepareScale(r, s, bd);
    const auto read = scale ? s.scale.output->GetDesc() : bd;
    UINT64 total = 0;
    r.dev->GetCopyableFootprints(&read, 0, 1, 0, &s.fp, nullptr, nullptr, &total);
    if (!s.readback || s.size < total) {
        release(s.readback);  // Free: no copy or publisher uses it
        s.size = 0;
        D3D12_HEAP_PROPERTIES rb{D3D12_HEAP_TYPE_READBACK};
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width = total;
        d.Height = 1;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = DXGI_FORMAT_UNKNOWN;
        d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(r.dev->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&s.readback)))) {
            bb->Release();
            return fail();
        }
        s.size = total;
    }
    if (FAILED(s.alloc->Reset()) || FAILED(s.list->Reset(s.alloc, nullptr))) {
        bb->Release();
        return fail();
    }
    if (scale) scaleView(r, s, bb);
    auto* source = scale ? s.scale.output : bb;
    const auto state = scale ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_PRESENT;
    barrier(s.list, source, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = s.readback;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = s.fp;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = source;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    s.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    barrier(s.list, source, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
    const HRESULT closed = s.list->Close();
    bb->Release();
    if (FAILED(closed)) return fail();
    ID3D12CommandList* lists[] = {s.list};
    orig<EclFn>(P_ECL)(r.queue, 1, lists);
    if (FAILED(r.queue->Signal(s.fence, ++s.value))) {
        s.phase = ShotPhase::Unfenced; // The allocator, descriptors and buffer may all still be in use.
        nuisurf::note("game view: capture disabled after a GPU fence failure");
        return fail();
    }
    s.phase = ShotPhase::Copying;
    s.req = request;
    s.filtered = scale;
    s.kind = scale ? shot::Kind::Rgba8 : kind;
    s.w = static_cast<uint32_t>(read.Width);
    s.h = read.Height;
    s.bytes = total;
    s.since = GetTickCount64();
}

// Retire completed copies even when a screenshot has priority over the next live frame.
void viewStep(Renderer& r, bool allowNewFrame) {
    Shooter& s = g_shooter;
    const bool viewReady = retireView();
    if (s.phase == ShotPhase::Publishing) {
        if (!viewReady) return;
        s.phase = ShotPhase::Free;
    }
    if (s.phase == ShotPhase::Copying || s.phase == ShotPhase::Discarding) {
        if (s.fence->GetCompletedValue() < s.value) {
            if (s.phase == ShotPhase::Copying && GetTickCount64() - s.since > shot::kWaitMs) {
                gameview::fail(s.req);
                s.phase = ShotPhase::Discarding;
            }
            return;
        }
        if (s.phase == ShotPhase::Discarding) {
            s.req = {};
            s.phase = ShotPhase::Free;
            return;
        }
        // A previous reader may still hold the spare or a buffer from a replaced device.
        if (!viewReady) return;
        void* p = nullptr;
        const D3D12_RANGE all{0, static_cast<SIZE_T>(s.bytes)};
        if (FAILED(s.readback->Map(0, &all, &p)) || !p) {
            gameview::fail(s.req);
            s.req = {};
            s.phase = ShotPhase::Free;
            return;
        }
        if (!submitView(s, static_cast<const uint8_t*>(p))) {
            s.readback->Unmap(0, nullptr);
            s.phase = ShotPhase::Free;
            gameview::fail(s.req);
            s.req = {};
            return;
        }
        s.req = {};
        s.phase = ShotPhase::Publishing;
        // The fence has passed. Reuse the GPU commands immediately if another
        // frame is due, but let the worker finish reading its own buffer.
        if (!allowNewFrame || s.bytes > gameview::kBytes - gameview::kHeader) return;
        if (auto next = gameview::wanted()) {
            if (s.size > gameview::kBytes - gameview::kHeader) {
                // A previous unscaled frame grew this buffer. Only the worker needs it now.
                release(s.readback);
                s.size = 0;
            }
            std::swap(s.readback, s.spare);
            std::swap(s.size, s.spareSize);
            s.phase = ShotPhase::Free;
            takeView(r, next);
        }
        return;
    }
    if (viewReady && allowNewFrame) {
        if (auto next = gameview::wanted()) return takeView(r, next);
    }
    if (s.phase == ShotPhase::Free && (s.readback || s.spare || s.scale.output) && GetTickCount64() - s.since > 3000) {
        release(s.readback);
        release(s.spare);
        s.size = s.spareSize = 0;
        s.scale.clear();
        s.scale = {};
    }
}

// Whether `sc` shows the game's window. Check again on each capture in case the window changed.
bool isGameChain(IDXGISwapChain* sc, HWND game) {
    DXGI_SWAP_CHAIN_DESC d{};
    if (FAILED(sc->GetDesc(&d)) || !d.OutputWindow) return false;
    if (!game) return true;  // the pages' thread has not found the window yet: the first chain that presents
    const HWND root = GetAncestor(game, GA_ROOT);
    return d.OutputWindow == game || (root && GetAncestor(d.OutputWindow, GA_ROOT) == root);
}

// One Present of a swap chain: draw the page into its back buffer, on the game's queue, before the Present.
void drawFrame(IDXGISwapChain* sc, nuiprof::Sample* sample, uint32_t epoch) {
    Renderer& r = g_r;
    nuisurf::frameView(r.fv);
    const nuisurf::FrameView& v = r.fv;
    const uintptr_t key = reinterpret_cast<uintptr_t>(sc);
    // A resource can use the frame hook before a page exists. Leave the page pipeline uninitialized until needed.
    const bool screenshot = capture::pending();
    if (!v.gen && !sample && !screenshot && !r.deviceReady) return;
    if (key == r.rejected) return;
    if (key != r.chain) {
        if (!isGameChain(sc, v.game)) {
            r.rejected = key;
            return;
        }
        if (sample) sample->result = nuiprof::Result::Failed;
        if (r.chain) {
            nuisurf::note("in-game pages: the game made a new swap chain; drawing on it");
            releaseDevice(r, 500);
        }
        IDXGISwapChain3* sc3 = nullptr;
        if (FAILED(sc->QueryInterface(IID_PPV_ARGS(&sc3))) || !sc3) return failNow("the game's swap chain has no IDXGISwapChain3 (not a flip-model chain)");
        ID3D12Device* dev = nullptr;
        if (FAILED(sc->GetDevice(IID_PPV_ARGS(&dev))) || !dev) {
            sc3->Release();
            return failNow("the game's swap chain is not Direct3D 12");
        }
        r.sc3 = sc3;
        r.dev = dev;
        r.chain = key;
        g_profileChain.store(key, std::memory_order_relaxed);
        nuisurf::note("in-game pages: drawing into the game's Direct3D 12 frame");
    }
    if (sample) {
        sample->result = nuiprof::Result::Failed;  // default for a known game chain that errors before draw
        sample->entered = profileClock();
        if (r.profileEpoch != epoch) { r.profileEpoch = epoch; r.profileSeq = 0; }
    }
    if (v.gen && !r.deviceReady && !makeDevice(r)) return;
    const HRESULT removed = r.dev->GetDeviceRemovedReason();
    if (removed != S_OK) {
        g_gpuLoss.observe(nuigpu::Stage::DeviceReason, static_cast<uint32_t>(removed));
        return failNow("the game's Direct3D device was removed (" + hex(removed) + ")");
    }

    // The game's queue.
    if (!r.queue) {
        Candidate c[kCandidates];
        const int n = g_nSeen.load(std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            c[i] = Candidate{g_seen[i].queue.load(std::memory_order_relaxed), g_seen[i].device.load(std::memory_order_relaxed),
                             g_seen[i].seen.load(std::memory_order_relaxed)};
        uintptr_t words[256] = {};
        const size_t nWords = readWords(sc, words, 256);
        uintptr_t q = 0;
        const Found how = pickQueue(c, static_cast<size_t>(n), reinterpret_cast<uintptr_t>(r.dev), words, nWords, t_lastDirect, GetTickCount64(), q);
        if (how == Found::None) {
            if (++r.queueTries > kMaxQueueTries) failNow("the game's command queue was not found in " + std::to_string(kMaxQueueTries) + " frames");
            return;
        }
        r.queue = reinterpret_cast<ID3D12CommandQueue*>(q);
        r.queue->AddRef();
        nuisurf::note(std::string("in-game pages: the game's command queue is ") + foundName(how));
    }
    g_lastReady.store(GetTickCount64(), std::memory_order_release);
    // Offer the game buffer before compositing. The frame consumer owns its commands and their lifetime.
    if (screenshot && v.game && IsWindow(v.game) && isGameChain(sc, v.game)) {
        ID3D12Resource* buffer = nullptr;
        r.sc3->GetBuffer(r.sc3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer));
        const uint32_t space = g_csChain.load(std::memory_order_acquire) == key ? g_cs.load(std::memory_order_relaxed) : CS_UNKNOWN;
        capture::submit(r.dev, r.queue, buffer, space);
        release(buffer);
    }
    if (r.deviceReady) viewStep(r, v.gen && !screenshot);
    if (!v.shown || !v.gen) {
        if (sample) sample->result = nuiprof::Result::NoPage;
        return;
    }

    // The picture.
    if (!nuisurf::currentSurface(v.gen, r.gen) && !openSection(r, v, GetTickCount64())) {
        if (sample && !g_failed.load(std::memory_order_acquire)) sample->result = nuiprof::Result::WaitingSurface;
        return;
    }
    auto* middle = reinterpret_cast<std::atomic<uint32_t>*>(r.view + nuisurf::kOffMiddle);
    const int slot = nuisurf::take(*middle, r.front);
    if (slot >= 0) {
        if (sample) sample->replacedBeforeDraw = r.pictureUndrawn;
        r.taken = r.pictureUndrawn = true;
        nuisurf::noteFront(r.gen, r.front);
    }
    if (sample) sample->generation = r.gen;
    if (!r.taken) {
        if (sample) sample->result = nuiprof::Result::WaitingPicture;
        return;  // the helper has not published a picture yet
    }
    if (sample) {
        uint32_t words[3]{};
        std::memcpy(words, r.view + nuisurf::kOffFrameMeta + r.front * nuisurf::kFrameMetaBytes, sizeof words);
        sample->serial = words[0];
        sample->published = (static_cast<uint64_t>(words[2]) << 32) | words[1];
        if (slot >= 0) {
            sample->take = profileClock();
            sample->coalesced = nuiprof::coalesced(r.profileSeq, sample->serial);
        }
        // Seed the first observed (possibly already held) picture; don't count a gap from before start.
        r.profileSeq = sample->serial;
        sample->textureBegin = profileClock();
    }
    if (!ensureTexture(r, r.w, r.h)) return;
    if (sample) sample->textureEnd = profileClock();

    // A frame slot of ours whose last use the GPU is done with.
    Ctx& c = r.ctx[r.frame % kFrames];
    if (!waitFence(r, c.fence, kSlotWaitMs)) {
        // This frame goes without the page. A picture taken just now is not lost: its changed rectangle is, so the
        // next frame uploads the whole picture.
        if (slot >= 0) r.texNeedFull = true;
        if (sample) sample->result = nuiprof::Result::Fence;
        if (++r.skips > kMaxSkips) failNow("the GPU kept " + std::to_string(kMaxSkips) + " frames of ours waiting");
        return;
    }
    r.skips = 0;

    // The back buffer.
    ID3D12Resource* bb = nullptr;
    if (!check(r.sc3->GetBuffer(r.sc3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&bb)), "GetBuffer")) return;
    const D3D12_RESOURCE_DESC bd = bb->GetDesc();
    const uint32_t cs = g_csChain.load(std::memory_order_acquire) == r.chain ? g_cs.load(std::memory_order_relaxed) : CS_UNKNOWN;
    const Target target = targetOf(static_cast<uint32_t>(bd.Format), cs);
    if (r.loggedFormat != static_cast<uint32_t>(bd.Format)) {
        r.loggedFormat = static_cast<uint32_t>(bd.Format);
        nuisurf::note("in-game pages: the game's back buffer is " + std::to_string(bd.Width) + "x" + std::to_string(bd.Height) + ", DXGI format " +
                      std::to_string(static_cast<int>(bd.Format)) + (cs == CS_UNKNOWN ? "" : ", colour space " + std::to_string(cs)));
    }
    if (target == Target::Unsupported || target == Target::Hdr10) {
        bb->Release();
        return failNow(target == Target::Hdr10 ? "the game outputs HDR10, which the pages' colours are not made for"
                                               : "the game's back buffer has DXGI format " + std::to_string(static_cast<int>(bd.Format)) + ", not one we draw on");
    }
    ID3D12PipelineState* pso = psoFor(r, bd.Format);
    if (!pso) {
        bb->Release();
        if (!g_failed.load(std::memory_order_acquire)) failNow("no pipeline for the back buffer's format");
        return;
    }

    // What to upload: the page's changed rectangle (all of it after a new texture), and the cursor once.
    Upload page;
    if (r.texNeedFull || slot >= 0) {
        const nuisurf::Rect d = r.texNeedFull ? nuisurf::Rect{0, 0, static_cast<int32_t>(r.w), static_cast<int32_t>(r.h)} : [&] {
            nuisurf::Rect rr;
            std::memcpy(&rr, r.view + nuisurf::kOffDirty + static_cast<size_t>(slot) * 16, 16);
            return nuisurf::clampDirty(rr, r.w, r.h);
        }();
        page = uploadFor(d, r.w * 4);
    }
    const bool cursorNow = v.cursor && !r.cursorFilled;
    const Upload cur = cursorNow ? uploadFor(nuisurf::Rect{0, 0, kCursorSize, kCursorSize}, kCursorSize * 4) : Upload{};
    const uint64_t curAt = alignUp(page.empty() ? 0 : page.bytes, kPlacementAlign);
    if (!ensureUpload(r, c, curAt + (cur.empty() ? 0 : cur.bytes) + 1)) {
        bb->Release();
        return;
    }
    if (!page.empty()) {
        if (sample) {
            sample->bytes = static_cast<uint64_t>(page.rowBytes) * page.h;
            sample->copyBegin = profileClock();
        }
        copyRows(r.view + nuisurf::slotOffset(r.front, r.w, r.h), r.w * 4, c.mapped, page);
        if (sample) sample->copyEnd = profileClock();
    }
    if (!cur.empty()) {
        uint32_t px[kCursorSize * kCursorSize];
        nuisurf::drawArrow(px, kCursorSize, kCursorSize);
        copyRows(reinterpret_cast<const uint8_t*>(px), kCursorSize * 4, c.mapped + curAt, cur);
    }

    // Record.
    if (sample) sample->recordBegin = profileClock();
    if (!check(c.alloc->Reset(), "CommandAllocator::Reset") || !check(r.list->Reset(c.alloc, nullptr), "CommandList::Reset")) {
        bb->Release();
        return;
    }
    ID3D12GraphicsCommandList* l = r.list;
    if (!page.empty()) {
        barrier(l, r.tex, r.texState, D3D12_RESOURCE_STATE_COPY_DEST);
        copyRect(l, r.tex, c.upload, 0, page);
        barrier(l, r.tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        r.texState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }
    if (!cur.empty()) {
        copyRect(l, r.cursorTex, c.upload, curAt, cur);
        barrier(l, r.cursorTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    const bool drawPage = r.texState == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier(l, bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = r.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    r.dev->CreateRenderTargetView(bb, nullptr, rtv);
    l->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const D3D12_VIEWPORT vp{0, 0, static_cast<float>(bd.Width), static_cast<float>(bd.Height), 0, 1};
    const D3D12_RECT sr{0, 0, static_cast<LONG>(bd.Width), static_cast<LONG>(bd.Height)};
    l->RSSetViewports(1, &vp);
    l->RSSetScissorRects(1, &sr);
    l->SetGraphicsRootSignature(r.root);
    l->SetDescriptorHeaps(1, &r.srvHeap);
    l->SetPipelineState(pso);
    l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    const float linear = target == Target::Linear ? 1.0f : 0.0f;
    D3D12_GPU_DESCRIPTOR_HANDLE table = r.srvHeap->GetGPUDescriptorHandleForHeapStart();
    if (drawPage) {
        const Quad q = full();
        const float k[8] = {q.x0, q.y0, q.x1, q.y1, linear, kLinearWhite, 0, 0};
        l->SetGraphicsRoot32BitConstants(0, 8, k, 0);
        l->SetGraphicsRootDescriptorTable(1, table);
        l->DrawInstanced(4, 1, 0, 0);
    }
    if (v.cursor && (r.cursorFilled || !cur.empty())) {
        const Quad q = cursorQuad(v.cx, v.cy, v.cw, v.ch, static_cast<uint32_t>(bd.Width), bd.Height,
                                  static_cast<int>(kCursorSize * std::clamp(v.cursorScale, 1.0f, 4.0f) + 0.5f));
        const float k[8] = {q.x0, q.y0, q.x1, q.y1, linear, kLinearWhite, 0, 0};
        table.ptr += r.srvStep;
        l->SetGraphicsRoot32BitConstants(0, 8, k, 0);
        l->SetGraphicsRootDescriptorTable(1, table);
        l->DrawInstanced(4, 1, 0, 0);
    }
    barrier(l, bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    const HRESULT closed = l->Close();
    bb->Release();  // the swap chain keeps it; ResizeBuffers needs every reference of ours gone
    if (!check(closed, "CommandList::Close")) return;

    // Submit after the game's frame, on its queue, then mark the slot.
    ID3D12CommandList* lists[] = {l};
    orig<EclFn>(P_ECL)(r.queue, 1, lists);
    if (!check(r.queue->Signal(r.fence, ++r.fenceValue), "CommandQueue::Signal")) return;
    c.fence = r.fenceValue;
    ++r.frame;
    if (!page.empty()) r.texNeedFull = false;
    if (!cur.empty()) r.cursorFilled = true;
    if (sample) {
        sample->submit = profileClock();
        if (drawPage) sample->result = r.pictureUndrawn ? nuiprof::Result::Fresh : nuiprof::Result::Repeat;
    }
    if (drawPage) r.pictureUndrawn = false;
    g_draws.fetch_add(1, std::memory_order_relaxed);
}

// drawFrame with every exception kept in here: an SEH one (an access violation) and a C++ one each end the
// drawing for the session instead of the game.
bool drawCpp(IDXGISwapChain* sc, nuiprof::Sample* sample, uint32_t epoch) {
    try {
        drawFrame(sc, sample, epoch);
        return true;
    } catch (...) {
        return false;
    }
}
int drawSeh(IDXGISwapChain* sc, nuiprof::Sample* sample, uint32_t epoch) {
    __try {
        return drawCpp(sc, sample, epoch) ? 0 : 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 2;
    }
}

thread_local int t_depth = 0;  // Present1 may be inside Present (or the other way) in some runtime: draw once

void onPresent(IDXGISwapChain* sc, UINT flags, nuiprof::Sample* sample, uint32_t epoch) {
    if (t_depth != 1 || (flags & DXGI_PRESENT_TEST) || !g_on.load(std::memory_order_acquire)) return;
    if (!TryAcquireSRWLockExclusive(&g_drawLock)) {
        if (sample && g_profileChain.load(std::memory_order_relaxed) == reinterpret_cast<uintptr_t>(sc))
            sample->result = nuiprof::Result::Busy;
        return;  // another thread is presenting: this frame goes without
    }
    const int r = g_on.load(std::memory_order_acquire) ? drawSeh(sc, sample, epoch) : 0;
    ReleaseSRWLockExclusive(&g_drawLock);
    if (r == 1) failNow("a C++ exception while drawing in the game's frame");
    if (r == 2) failNow("an access violation while drawing in the game's frame");
}

void afterPresent(IDXGISwapChain* sc, HRESULT hr) {
    if ((hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) && reinterpret_cast<uintptr_t>(sc) == g_r.chain &&
        g_on.load(std::memory_order_acquire)) {
        g_gpuLoss.observe(nuigpu::Stage::Present, static_cast<uint32_t>(hr));
        failNow("the game's Present says its device was removed (" + hex(hr) + ")");
    }
}

// One trace record per outer game Present; DXGI_PRESENT_TEST and other chains are not frames.
template <typename Present>
HRESULT timedPresent(IDXGISwapChain* sc, UINT flags, Present&& call) {
    const uint32_t token = t_depth == 1 && !(flags & DXGI_PRESENT_TEST) ? g_profile.active() : 0;
    if (!token) {
        onPresent(sc, flags, nullptr, 0);
        return call();
    }
    nuiprof::Sample s{};
    s.begin = profileClock();
    if (!s.begin || s.begin >= g_profileUntil.load(std::memory_order_relaxed)) {
        onPresent(sc, flags, nullptr, 0);
        return call();
    }
    onPresent(sc, flags, &s, token);
    if (s.result != nuiprof::Result::Ignore) s.present = profileClock();
    const HRESULT hr = call();
    if (s.result != nuiprof::Result::Ignore) {
        s.end = profileClock();
        s.hr = static_cast<int32_t>(hr);
        g_profile.push(token, s);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE presentHook(IDXGISwapChain* sc, UINT sync, UINT flags) {
    InHook in;
    ++t_depth;
    const HRESULT hr = timedPresent(sc, flags, [&] { return orig<PresentFn>(P_PRESENT)(sc, sync, flags); });
    --t_depth;
    afterPresent(sc, hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE present1Hook(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    InHook in;
    ++t_depth;
    const HRESULT hr = timedPresent(sc, flags, [&] { return orig<Present1Fn>(P_PRESENT1)(sc, sync, flags, p); });
    --t_depth;
    afterPresent(sc, hr);
    return hr;
}

// Before a resize, retire the capture's source reference and finish any page drawing.
void beforeResize(IDXGISwapChain* sc) {
    AcquireSRWLockExclusive(&g_drawLock);
    if (reinterpret_cast<uintptr_t>(sc) == g_r.chain) {
        if (!capture::beforeResize(1000)) nuisurf::note("frame capture: GPU copy still pending at resize");
        // A live copy awaiting the next Present belongs to the old back buffer.
        // Skip it even if the new output will have the same size.
        if (g_shooter.phase == ShotPhase::Copying)
            g_shooter.phase = ShotPhase::Discarding;
        if (!finishFrame(g_r, 1000))
            nuisurf::note("in-game pages: the GPU did not confirm the last frame before a resize");
    }
    ReleaseSRWLockExclusive(&g_drawLock);
}

HRESULT STDMETHODCALLTYPE resizeHook(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags) {
    InHook in;
    beforeResize(sc);
    return orig<ResizeFn>(P_RESIZE)(sc, n, w, h, f, flags);
}

HRESULT STDMETHODCALLTYPE resize1Hook(IDXGISwapChain3* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags, const UINT* mask, IUnknown* const* queues) {
    InHook in;
    beforeResize(sc);
    return orig<Resize1Fn>(P_RESIZE1)(sc, n, w, h, f, flags, mask, queues);
}

// ---- finding the vtables -------------------------------------------------------------------------------------
std::string moduleOf(const void* p) {
    HMODULE m = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(p), &m) && m) {
        GetModuleFileNameA(m, name, MAX_PATH);
        const char* base = std::strrchr(name, '\\');
        return base ? base + 1 : name;
    }
    return "no module";
}

LRESULT CALLBACK probeProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

// Query only the lost device's already-captured DRED. Never enable DRED or the debug layer for the game.
// Read only from an explicit F8 status command after renderer failure, never from Present, fallback or unload.
struct Dred {
    HRESULT reason = S_OK, query = E_NOINTERFACE, read = E_FAIL;
    nuigpu::Counts counts{};
    bool unreadable = false;
};

void queryDred(ID3D12Device* dev, Dred& d) noexcept {
    ID3D12DeviceRemovedExtendedData* api = nullptr;
    __try {
        d.reason = dev->GetDeviceRemovedReason();
        if (d.reason == S_OK) return;
        d.query = dev->QueryInterface(IID_PPV_ARGS(&api));
        if (SUCCEEDED(d.query) && api) {
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT out{};
            d.read = api->GetAutoBreadcrumbsOutput(&out);
            if (SUCCEEDED(d.read)) d.counts = nuigpu::summarize(out.pHeadAutoBreadcrumbNode);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        d.unreadable = true;
    }
    if (api) api->Release();
}

std::string gpuReport(nuigpu::Loss loss, ID3D12Device* dev) {
    const char* stage = loss.stage == nuigpu::Stage::Present ? "Present" :
                        loss.stage == nuigpu::Stage::DeviceReason ? "GetDeviceRemovedReason" : "compositor command";
    std::string line = std::string("NUI GPU diagnostic: ") + stage + " reported " + hex(static_cast<long>(loss.status));
    if (!dev) return line + "; DRED unavailable (no device reference)";
    Dred d;
    queryDred(dev, d);
    if (d.unreadable) return line + "; DRED unavailable (unreadable runtime data)";
    if (d.reason == S_OK) return line + "; DRED not read: device reported no removal";
    line += ", device reason " + hex(d.reason);
    if (FAILED(d.query)) line += "; DRED interface unavailable (" + hex(d.query) + ")";
    else if (FAILED(d.read)) line += "; DRED breadcrumbs unavailable (" + hex(d.read) + ")";
    else if (!d.counts.visited) line += "; no DRED breadcrumbs recorded";
    else {
        const auto& c = d.counts;
        line += "; DRED sampled " + std::to_string(c.visited) + " command lists, " +
                std::to_string(c.incomplete) + " incomplete, " + std::to_string(c.unknown) +
                " with unknown progress (" + std::to_string(c.completed) + " completion steps observed, " +
                std::to_string(c.recorded) + " recorded in sampled lists)";
        if (c.truncated || c.cycle) line += c.cycle ? " (cycle)" : " (sample capped)";
    }
    return line;
}

}  // namespace

bool install(std::string& why) {
    if (g_installed.load(std::memory_order_acquire)) return g_on.load(std::memory_order_acquire) || (why = "the hooks were taken down", false);
    // The game's own modules: a game that has not loaded Direct3D 12 by the time a page opens does not draw with it.
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
    if (!d3d12 || !dxgi) return why = "the game has not loaded Direct3D 12 and DXGI (d3d12.dll, dxgi.dll)", false;
    using CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    auto createDevice = reinterpret_cast<CreateDeviceFn>(GetProcAddress(d3d12, "D3D12CreateDevice"));
    auto createFactory = reinterpret_cast<CreateFactoryFn>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
    if (!createDevice || !createFactory) return why = "no D3D12CreateDevice / CreateDXGIFactory1", false;

    // A swap chain and a queue of our own on a hidden window, only to read their vtables (DXGI's and Direct3D 12's
    // objects of a kind share one): released before anything is hooked.
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = probeProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"VimpNuiFrameProbe";
    RegisterClassExW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, inst, nullptr);
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGIFactory2* factory = nullptr;
    IDXGISwapChain1* sc1 = nullptr;
    IDXGISwapChain3* sc3 = nullptr;
    HRESULT hr = wnd ? createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)) : E_FAIL;
    if (!wnd) why = "cannot make the probe window (error " + std::to_string(GetLastError()) + ")";
    else if (FAILED(hr)) why = "D3D12CreateDevice failed (" + hex(hr) + ")";
    if (dev) {
        D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_DIRECT};
        hr = dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
        if (FAILED(hr)) why = "CreateCommandQueue failed (" + hex(hr) + ")";
    }
    if (queue) {
        hr = createFactory(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) why = "CreateDXGIFactory1 failed (" + hex(hr) + ")";
    }
    if (factory) {
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = 16;
        sd.Height = 16;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        hr = factory->CreateSwapChainForHwnd(queue, wnd, &sd, nullptr, nullptr, &sc1);
        if (FAILED(hr)) why = "CreateSwapChainForHwnd failed (" + hex(hr) + ")";
        else if (FAILED(sc1->QueryInterface(IID_PPV_ARGS(&sc3)))) why = "no IDXGISwapChain3";
    }
    bool ok = sc1 && sc3 && queue;
    if (ok) {
        void** vtChain = *reinterpret_cast<void***>(sc1);
        void** vtChain3 = *reinterpret_cast<void***>(sc3);
        void** vtQueue = *reinterpret_cast<void***>(queue);
        g_patch[P_ECL] = Patch{&vtQueue[kSlotEcl], vtQueue[kSlotEcl], reinterpret_cast<void*>(&eclHook)};
        g_patch[P_PRESENT] = Patch{&vtChain[kSlotPresent], vtChain[kSlotPresent], reinterpret_cast<void*>(&presentHook)};
        g_patch[P_PRESENT1] = Patch{&vtChain[kSlotPresent1], vtChain[kSlotPresent1], reinterpret_cast<void*>(&present1Hook)};
        g_patch[P_RESIZE] = Patch{&vtChain[kSlotResize], vtChain[kSlotResize], reinterpret_cast<void*>(&resizeHook)};
        g_patch[P_RESIZE1] = Patch{&vtChain3[kSlotResize1], vtChain3[kSlotResize1], reinterpret_cast<void*>(&resize1Hook)};
        g_patch[P_COLORSPACE] = Patch{&vtChain3[kSlotColorSpace], vtChain3[kSlotColorSpace], reinterpret_cast<void*>(&colorSpaceHook)};
        for (const Patch& p : g_patch)
            if (moduleOf(p.orig) == "no module") {
                ok = false;
                why = "a vtable entry points outside every module";
            }
        if (ok)
            nuisurf::note("in-game pages: Present is in " + moduleOf(g_patch[P_PRESENT].orig) + " (vtable in " + moduleOf(vtChain) +
                          "), ExecuteCommandLists in " + moduleOf(g_patch[P_ECL].orig));
    }
    release(sc3);
    release(sc1);
    release(factory);
    release(queue);
    release(dev);
    if (wnd) DestroyWindow(wnd);
    UnregisterClassW(wc.lpszClassName, inst);
    if (!ok) {
        for (Patch& p : g_patch) p = Patch{};
        return false;
    }

    // Hook: the queue first (the candidates are there by the first Present), the colour space before the Presents.
    AcquireSRWLockExclusive(&g_workLock);
    g_viewWork = CreateThreadpoolWork(publishView, nullptr, nullptr);
    ReleaseSRWLockExclusive(&g_workLock);
    g_on.store(true, std::memory_order_release);
    for (int i = 0; i < kPatches; ++i) {
        Patch& p = g_patch[i];
        if (*p.slot == p.mine) continue;  // the same table as one already done
        if (!writeSlot(p.slot, p.mine)) {
            why = "cannot write a vtable slot (error " + std::to_string(GetLastError()) + ")";
            g_on.store(false, std::memory_order_release);
            unpatchAll();
            stopViews();
            return false;
        }
        p.on = true;
    }
    g_installed.store(true, std::memory_order_release);
    return true;
}

bool active() { return g_on.load(std::memory_order_acquire); }

uint64_t lastReady() { return g_lastReady.load(std::memory_order_acquire); }

uint32_t draws() { return g_draws.load(std::memory_order_relaxed); }

void startProfile(unsigned seconds) {
    LARGE_INTEGER hz{};
    QueryPerformanceFrequency(&hz);
    const uint64_t now = profileClock();
    g_profileUntil.store(now + static_cast<uint64_t>(hz.QuadPart) * seconds, std::memory_order_relaxed);
    g_profile.start(now);
}
void stopProfile() {
    g_profile.stop(std::min(profileClock(), g_profileUntil.load(std::memory_order_relaxed)));
}
std::string profileJson() {
    LARGE_INTEGER hz{};
    QueryPerformanceFrequency(&hz);
    return nuiprof::json(g_profile.trace(), static_cast<uint64_t>(hz.QuadPart));
}

bool failed(std::string& why) {
    if (!g_failed.load(std::memory_order_acquire)) return false;
    AcquireSRWLockExclusive(&g_whyLock);
    why = g_why;
    ReleaseSRWLockExclusive(&g_whyLock);
    return true;
}

std::string gpuDiagnosticCommand(const std::string& action) {
    if (action == "arm") {
        if (g_failed.load(std::memory_order_acquire))
            return "NUI GPU diagnostic: the in-frame path already failed; arm before reproducing in a new game session";
        if (!g_gpuLoss.arm()) return "NUI GPU diagnostic: already armed or one failure is pending";
        g_gpuReport.clear();
        return "NUI GPU diagnostic armed for the next device loss in this game; GPU settings were not changed";
    }
    if (action == "off") {
        g_gpuLoss.cancel();
        return "NUI GPU diagnostic disarmed (an already captured result is kept)";
    }
    if (action != "status") return "nui_gpu_diagnostics [arm | status | off]";
    if (!g_gpuReport.empty()) return g_gpuReport;
    if (!g_gpuLoss.pending()) return g_gpuLoss.armed() ? "NUI GPU diagnostic: armed; no device loss captured" :
                                                         "NUI GPU diagnostic: off";

    // Explicit command on the game's/script thread. A failure in a Present may still be unwinding:
    // do not wait for it or read the device until the in-frame renderer is inactive.
    if (g_on.load(std::memory_order_acquire) || g_inHook.load(std::memory_order_acquire) != 0 ||
        !TryAcquireSRWLockShared(&g_drawLock))
        return "NUI GPU diagnostic: renderer is still settling; run status again";
    const nuigpu::Loss loss = g_gpuLoss.takeForStatus(true);
    ID3D12Device* dev = loss ? g_r.dev : nullptr;
    if (dev) dev->AddRef();
    ReleaseSRWLockShared(&g_drawLock);
    // No lock or GPU wait around the query. The extra device reference never escapes this command.
    try {
        g_gpuReport = gpuReport(loss, dev);
    } catch (...) {
        if (dev) dev->Release();
        return "NUI GPU diagnostic: could not format the device-loss result";
    }
    if (dev) dev->Release();
    return g_gpuReport;
}

void disable(uint32_t& gen, uint32_t& front) {
    gen = front = 0;
    g_on.store(false, std::memory_order_release);
    unpatchAll();
    stopViews();
    if (!quiet(250)) return;  // a hook still running (a Present blocked on the display): leave what it uses alone
    AcquireSRWLockExclusive(&g_drawLock);
    retireView();
    if (g_r.taken) {
        gen = g_r.gen;
        front = g_r.front;
    }
    closeSection(g_r);
    if (g_r.dev && g_r.dev->GetDeviceRemovedReason() == S_OK) releaseDevice(g_r, 500);
    ReleaseSRWLockExclusive(&g_drawLock);
}

void stop() {
    g_on.store(false, std::memory_order_release);
    unpatchAll();
    stopViews();
    quiet(200);
}

}  // namespace nuiframe
