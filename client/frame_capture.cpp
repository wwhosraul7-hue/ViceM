// A bounded request queue and one in-flight copy/encode across all client resources.
// Present records a copy. A worker owns the GPU objects until completion, even if the
// game stops presenting, the swap chain changes, or the requesting resource stops.
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include "frame_capture.h"
#include "shot.h"

namespace capture {
namespace {
using Microsoft::WRL::ComPtr;

struct Request {
    uint32_t id, width;
    float quality;
    uint64_t at;
};
struct Entry {
    Request req;
    Result result;
    bool ready = false;
};

std::mutex g_lock;
std::deque<Entry> g_requests;
uint32_t g_next = 0, g_active = 0;
std::atomic<bool> g_pending{false};
ComPtr<ID3D12Fence> g_copy;  // also visible to ResizeBuffers
ComPtr<ID3D12Resource> g_source;  // pin until the GPU has read it, never during JPEG encoding

void refresh() {
    g_pending.store(!g_active && std::any_of(g_requests.begin(), g_requests.end(),
        [](const Entry& e) { return !e.ready; }), std::memory_order_release);
}

bool expired(const Request& req) { return GetTickCount64() - req.at >= shot::kWaitMs; }

void finish(Result answer) {
    std::lock_guard lock(g_lock);
    for (auto& e : g_requests) {
        if (e.req.id != answer.id) continue;
        if (!expired(e.req)) {
            e.result = std::move(answer);
            e.ready = true;
        }
        break;
    }
    g_source.Reset();
    g_copy.Reset();
    g_active = 0;
    refresh();
}

// The worker owns these objects independently of the swap chain and its renderer.
struct Copy {
    Request req{};
    HMODULE module = nullptr;
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Resource> readback;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12CommandQueue> retrySignal;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 bytes = 0;
    shot::Kind kind = shot::Kind::None;
};

Result encode(Copy& c) {
    const uint32_t id = c.req.id;
    // Once submitted, a failed Signal cannot make it safe to free the copy. Retry off
    // the render thread until the queue accepts a fence or the device goes away.
    if (c.retrySignal) {
        ComPtr<ID3D12Device> device;
        c.retrySignal->GetDevice(IID_PPV_ARGS(&device));
        while (device && device->GetDeviceRemovedReason() == S_OK && FAILED(c.retrySignal->Signal(c.fence.Get(), 1)))
            Sleep(50);
        if (!device || device->GetDeviceRemovedReason() != S_OK) return {id, {}, "the graphics device was removed"};
    }
    if (!c.fence->GetCompletedValue() && FAILED(c.fence->SetEventOnCompletion(1, nullptr))) {
        while (!c.fence->GetCompletedValue()) Sleep(2);
    }
    {
        std::lock_guard lock(g_lock);
        g_source.Reset();
        if (c.fence->GetCompletedValue() == UINT64_MAX) return {id, {}, "the graphics device was removed"};
        if (expired(c.req) || std::none_of(g_requests.begin(), g_requests.end(), [id](const Entry& e) { return e.req.id == id; }))
            return {id, {}, "capture cancelled"};
    }
    const auto& src = c.fp.Footprint;
    const auto size = shot::sizeFor(src.Width, src.Height, c.req.width);
    std::vector<uint8_t> bgr;
    {
        void* p = nullptr;
        const D3D12_RANGE all{0, static_cast<SIZE_T>(c.bytes)};
        if (FAILED(c.readback->Map(0, &all, &p)) || !p) return {id, {}, "the game's frame could not be mapped"};
        struct Unmap {
            ID3D12Resource* buffer;
            ~Unmap() { const D3D12_RANGE written{0, 0}; buffer->Unmap(0, &written); }
        } unmap{c.readback.Get()};
        bgr = shot::shrink(c.kind, static_cast<const uint8_t*>(p) + c.fp.Offset, src.RowPitch, src.Width, src.Height, size);
    }
    c.readback.Reset();
    std::vector<uint8_t> file;
    std::string why;
    if (!shot::jpeg(bgr, size.w, size.h, c.req.quality, file, why)) return {id, {}, "JPEG encoding failed: " + why};
    return {id, "data:image/jpeg;base64," + shot::base64(file.data(), file.size()), {}};
}

void CALLBACK worker(PTP_CALLBACK_INSTANCE instance, void* context, PTP_WORK work) {
    std::unique_ptr<Copy> copy(static_cast<Copy*>(context));
    FreeLibraryWhenCallbackReturns(instance, copy->module);
    CloseThreadpoolWork(work);
    Result result{copy->req.id, {}, {}};
    try {
        result = encode(*copy);
    } catch (...) {
        result.error = "capture failed";
    }
    copy.reset();
    finish(std::move(result));
}

const char* record(Request req, ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* buffer, uint32_t space) {
    if (!buffer) return "the game's back buffer could not be read";
    const auto desc = buffer->GetDesc();
    const auto kind = shot::kindOf(desc.Format, space);
    if (space == frameformat::CS_HDR10) return "the game outputs HDR10";
    if (kind == shot::Kind::None || desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        desc.SampleDesc.Count != 1 || desc.DepthOrArraySize != 1) return "unsupported game frame format";

    auto copy = std::make_unique<Copy>();
    copy->req = req;
    copy->kind = kind;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &copy->fp, nullptr, nullptr, &copy->bytes);
    if (!copy->bytes || copy->bytes > (256ull << 20)) return "the game's frame is too large to capture";
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = copy->bytes;
    d.Height = d.SampleDesc.Count = 1;
    d.DepthOrArraySize = d.MipLevels = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               IID_PPV_ARGS(&copy->readback))) ||
        FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&copy->alloc))) ||
        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, copy->alloc.Get(), nullptr, IID_PPV_ARGS(&copy->list))) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&copy->fence))))
        return "Direct3D could not allocate the frame copy";

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = buffer;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    copy->list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = copy->readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = copy->fp;
    src.pResource = buffer;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    copy->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    copy->list->ResourceBarrier(1, &barrier);
    if (FAILED(copy->list->Close())) return "cannot record the frame copy";

    // Reserve the worker and keep this module loaded before submitting anything to the GPU.
    PTP_WORK work = CreateThreadpoolWork(worker, copy.get(), nullptr);
    if (!work) return "no worker for the frame copy";
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &copy->module)) {
        CloseThreadpoolWork(work);
        return "the client is unloading";
    }
    {
        std::lock_guard lock(g_lock);
        g_copy = copy->fence;
        g_source = buffer;
    }
    ID3D12CommandList* lists[]{copy->list.Get()};
    queue->ExecuteCommandLists(1, lists);
    if (FAILED(queue->Signal(copy->fence.Get(), 1))) copy->retrySignal = queue;
    copy.release();  // owned by worker
    SubmitThreadpoolWork(work);
    return nullptr;
}
}  // namespace

uint32_t request(uint32_t width, float quality, std::string error) {
    std::lock_guard lock(g_lock);
    if (g_requests.size() >= 8) return 0;
    do { ++g_next; } while (!g_next || g_next == g_active);
    const bool ready = !error.empty();
    g_requests.push_back({{g_next, width, quality, GetTickCount64()}, {g_next, {}, std::move(error)}, ready});
    refresh();
    return g_next;
}

void cancel(uint32_t id) {
    std::lock_guard lock(g_lock);
    auto it = std::find_if(g_requests.begin(), g_requests.end(), [id](const Entry& e) { return e.req.id == id; });
    if (it != g_requests.end()) g_requests.erase(it);
    refresh();
}

std::vector<Result> takeResults() {
    std::vector<Result> out;
    std::lock_guard lock(g_lock);
    for (auto it = g_requests.begin(); it != g_requests.end();) {
        if (!it->ready && !expired(it->req)) {
            ++it;
            continue;
        }
        if (!it->ready) it->result.error = "no game frame captured in 5 s";
        out.push_back(std::move(it->result));
        it = g_requests.erase(it);
    }
    refresh();
    return out;
}

bool pending() { return g_pending.load(std::memory_order_acquire); }

void submit(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* buffer, uint32_t space) {
    Request req{};
    {
        std::unique_lock lock(g_lock, std::try_to_lock);
        if (!lock || g_active) return;
        for (auto& e : g_requests) {
            if (e.ready || expired(e.req)) continue;
            req = e.req;
            g_active = req.id;
            refresh();
            break;
        }
    }
    if (!req.id) return;
    try {
        if (const char* error = record(req, device, queue, buffer, space)) finish({req.id, {}, error});
    } catch (...) {
        finish({req.id, {}, "capture failed"});
    }
}

bool beforeResize(uint32_t ms) {
    ComPtr<ID3D12Fence> fence;
    {
        std::lock_guard lock(g_lock);
        fence = g_copy;
    }
    const uint64_t start = GetTickCount64();
    while (fence && !fence->GetCompletedValue()) {
        if (GetTickCount64() - start >= ms) return false;
        Sleep(1);
    }
    // The GPU may have finished before the worker got a turn. DXGI needs all references gone.
    std::lock_guard lock(g_lock);
    if (fence.Get() == g_copy.Get()) g_source.Reset();
    return true;
}
}  // namespace capture
