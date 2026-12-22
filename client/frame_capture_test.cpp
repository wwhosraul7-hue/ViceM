// Real D3D12 queue, fences, readback and JPEG on the Windows software adapter. No game, window or hooks.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "frame_capture.h"
#include "frame_format.h"

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <utility>

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (0)
#define HR(expr) do { HRESULT hr = (expr); if (FAILED(hr)) { std::printf("HRESULT 0x%08lX\n", static_cast<ULONG>(hr)); throw std::runtime_error(#expr); } } while (0)

// Two different colours check both the channel order and the direction of the rows. The width
// deliberately leaves padding in the readback footprint.
static ComPtr<ID3D12Resource> target(ID3D12Device* dev, ID3D12CommandQueue* queue, DXGI_FORMAT format) {
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 258;
    desc.Height = 130;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> texture;
    HR(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&texture)));
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12DescriptorHeap> views;
    const D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    HR(dev->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&views)));
    const auto view = views->GetCPUDescriptorHandleForHeapStart();
    dev->CreateRenderTargetView(texture.Get(), nullptr, view);
    HR(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)));
    HR(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list)));
    const float red[] = {1, 0, 0, 1}, blue[] = {0, 0, 1, 1};
    const D3D12_RECT bottom{0, 65, 258, 130};
    list->ClearRenderTargetView(view, red, 0, nullptr);
    list->ClearRenderTargetView(view, blue, 1, &bottom);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {texture.Get(), 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT};
    list->ResourceBarrier(1, &barrier);
    HR(list->Close());
    ComPtr<ID3D12Fence> fence;
    HR(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    HR(queue->Signal(fence.Get(), 1));
    HR(fence->SetEventOnCompletion(1, nullptr));  // finish the test fixture before releasing its allocator
    return texture;
}

static void checkJpeg(const std::string& uri, UINT width, UINT height) {
    const std::string prefix = "data:image/jpeg;base64,";
    CHECK(uri.rfind(prefix, 0) == 0);
    DWORD size = static_cast<DWORD>(uri.size() - prefix.size());
    std::vector<BYTE> file(size);
    CHECK(CryptStringToBinaryA(uri.c_str() + prefix.size(), size, CRYPT_STRING_BASE64, file.data(), &size, nullptr, nullptr));
    CHECK(size >= 4 && file[0] == 0xff && file[1] == 0xd8 && file[size - 2] == 0xff && file[size - 1] == 0xd9);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> rgb;
    HR(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    HR(factory->CreateStream(&stream));
    HR(stream->InitializeFromMemory(file.data(), size));
    HR(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder));
    HR(decoder->GetFrame(0, &frame));
    UINT w, h;
    HR(frame->GetSize(&w, &h));
    CHECK(w == width && h == height);
    HR(WICConvertBitmapSource(GUID_WICPixelFormat24bppRGB, frame.Get(), &rgb));
    std::vector<BYTE> pixels(w * h * 3);
    HR(rgb->CopyPixels(nullptr, w * 3, w * h * 3, pixels.data()));
    const BYTE* top = pixels.data() + ((h / 4) * w + w / 2) * 3;
    const BYTE* bottom = pixels.data() + ((3 * h / 4) * w + w / 2) * 3;
    CHECK(top[0] > 240 && top[1] < 15 && top[2] < 15);
    CHECK(bottom[0] < 15 && bottom[1] < 15 && bottom[2] > 240);
}

static capture::Result answer(uint32_t id) {
    const auto start = GetTickCount64();
    while (GetTickCount64() - start < 8000) {
        auto results = capture::takeResults();
        if (!results.empty()) {
            CHECK(id && results.size() == 1 && results[0].id == id);
            return std::move(results.front());
        }
        Sleep(1);
    }
    throw std::runtime_error("missing capture result");
}

static void run() {
    using namespace capture;
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> warp;
    ComPtr<ID3D12Device> dev;
    ComPtr<ID3D12CommandQueue> queue;
    HR(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    HR(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    HR(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)));
    const D3D12_COMMAND_QUEUE_DESC desc{D3D12_COMMAND_LIST_TYPE_DIRECT};
    HR(dev->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)));
    auto texture = target(dev.Get(), queue.Get(), DXGI_FORMAT_R8G8B8A8_UNORM);
    auto present = [&] { submit(dev.Get(), queue.Get(), texture.Get(), frameformat::CS_SRGB); };

    uint32_t ids[8];
    for (auto& id : ids) {
        id = request(129, 0.9f);
        CHECK(id);
    }
    CHECK(request(129, 0.9f) == 0);
    for (unsigned i = 1; i < 8; ++i) cancel(ids[i]);

    // Hold the queue so that cancellation and the resize guard run during the actual GPU copy.
    ComPtr<ID3D12Fence> gate;
    HR(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)));
    HR(queue->Wait(gate.Get(), 1));
    present();
    cancel(ids[0]);
    const bool early = beforeResize(0);
    HR(gate->Signal(1));
    CHECK(!early && beforeResize(5000));
    CHECK(takeResults().empty());

    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t id = request(i % 2 ? 4096 : 129, 0.9f);
        const auto start = GetTickCount64();
        while (!pending() && GetTickCount64() - start < 5000) Sleep(1);
        CHECK(id && pending());
        const auto begin = Clock::now();
        present();
        const auto submitted = Clock::now();
        auto result = answer(id);
        std::printf("WARP capture %u: submit %.3f ms, result %.3f ms\n", i + 1,
                    std::chrono::duration<double, std::milli>(submitted - begin).count(),
                    std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
        if (!result.error.empty()) throw std::runtime_error(result.error);
        checkJpeg(result.data, i % 2 ? 258 : 129, i % 2 ? 130 : 65);
    }
    CHECK(beforeResize(5000));
    texture = target(dev.Get(), queue.Get(), DXGI_FORMAT_R10G10B10A2_UNORM);
    const auto hdr = request(129, 0.9f);
    submit(dev.Get(), queue.Get(), texture.Get(), frameformat::CS_HDR10);
    auto failure = answer(hdr);
    CHECK(failure.error.find("HDR10") != std::string::npos && failure.data.empty());
    // Timeouts are driven by script ticks. A blocked GPU and a request still waiting for
    // Present must each fail once, and the worker must discard the late result.
    HR(queue->Wait(gate.Get(), 2));
    const auto start = GetTickCount64();
    const auto copying = request(129, 0.9f);
    present();
    const auto queued = request(129, 0.9f);
    std::vector<Result> timeouts;
    while (timeouts.size() < 2 && GetTickCount64() - start < 8000) {
        for (auto& result : takeResults()) timeouts.push_back(std::move(result));
        Sleep(1);
    }
    HR(gate->Signal(2));
    CHECK(timeouts.size() == 2 && GetTickCount64() - start >= 5000);
    CHECK(timeouts[0].id == copying && timeouts[1].id == queued);
    for (const auto& result : timeouts) CHECK(!result.error.empty() && result.data.empty());
    CHECK(beforeResize(5000));
    const auto next = request(129, 0.9f);
    const auto resumed = GetTickCount64();
    while (!pending() && GetTickCount64() - resumed < 5000) Sleep(1);
    CHECK(pending());
    present();
    checkJpeg(answer(next).data, 129, 65);
    CHECK(!pending() && takeResults().empty());
    HR(dev->GetDeviceRemovedReason());
}

int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    try {
        run();
    } catch (const std::exception& e) {
        std::printf("frame_capture_test: FAILED: %s\n", e.what());
        CoUninitialize();
        return 1;
    }
    CoUninitialize();
    std::printf("frame_capture_test: all passed\n");
    return 0;
}
