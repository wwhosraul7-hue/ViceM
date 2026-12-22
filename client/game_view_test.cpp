// End to end, without the game: draw changing colours into a D3D12 swap chain, put a real NUI
// page over it and read pixels from WebGL in that page. Requires an interactive Windows desktop.
#include <winsock2.h>
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include "nui.h"
#include "nui_frame.h"
#include "frame_capture.h"

#include <cstdio>
#include <filesystem>
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;

// The red NUI must never appear over the blue game frame. After resize, the game itself
// adds a contrasting band to check filtering and the digital zoom in both WebGL and WebRTC.
constexpr char kPage[] = R"html(<!doctype html>
<html><head><meta charset="utf-8"></head>
<body style="background:red"><canvas style="width:160px;height:300px;object-fit:cover"></canvas>
<video muted autoplay playsinline width="80" height="45"></video>
<script>
const canvas = document.querySelector('canvas');
const video = document.querySelector('video');
let current, sender, receiver, timer, stage = 'small', previous, changes = 0;
let samples = 0, oldToken;
function report(name, data) {
    fetch('https://viewtest/' + name, {method: 'POST', body: JSON.stringify(data)});
}
function closeView() {
    clearInterval(timer);
    current?.destroy();
    sender?.close();
    receiver?.close();
    video.srcObject = null;
}
function onError(e) {
    report('failed', stage + ': ' + e);
    closeView();
}
// Send complete descriptions between two peers on this page. No signaling service or ICE servers.
async function exchange(from, to) {
    await from.setLocalDescription();
    if (from.iceGatheringState !== 'complete') await new Promise(resolve => {
        from.onicegatheringstatechange = () => { if (from.iceGatheringState === 'complete') resolve(); };
    });
    await to.setRemoteDescription(from.localDescription);
}
async function loopback() {
    const stream = current.captureStream(24);
    const [track] = stream.getTracks();
    if (stream.getTracks().length !== 1 || track.kind !== 'video') throw new Error('Expected only video');
    sender = new RTCPeerConnection({iceServers: []});
    receiver = new RTCPeerConnection({iceServers: []});
    receiver.ontrack = e => {
        video.srcObject = new MediaStream([e.track]);
        video.play().catch(onError);
    };
    sender.addTrack(track, stream);
    await exchange(sender, receiver);
    await exchange(receiver, sender);

    // Sample the left edge of the decoded picture. Zoom must have cropped the red band.
    // Allow codec colour error but require several distinct frames.
    const probe = document.createElement('canvas').getContext('2d', {willReadFrequently: true});
    timer = setInterval(() => {
        if (video.readyState < 2) return;
        probe.drawImage(video, 0, 0, 32, 18);
        const p = probe.getImageData(2, 9, 1, 1).data;
        if (p[0] > 45 || p[2] < 210) return onError('Unexpected decoded colour ' + p);
        if (!changing(p[1])) return;
        report('decoded', [video.videoWidth, video.videoHeight, ...p]);
        closeView();
        if (track.readyState !== 'ended') return onError('Video still live after destroy');
        stage = 'texture';
        const other = document.createElement('canvas').getContext('webgl2');
        other.bindFramebuffer(other.FRAMEBUFFER, other.createFramebuffer());
        current = Vimp.createGameTexture(other, {onError, onFrame(t) {
            other.framebufferTexture2D(other.FRAMEBUFFER, other.COLOR_ATTACHMENT0, other.TEXTURE_2D, t.texture, 0);
            inspect(other, t);
        }});
    }, 60);
}
function changing(green) {
    if (Math.abs(previous - green) > 4) changes++;
    previous = green;
    if (changes < 3) return false;
    previous = undefined;
    changes = 0;
    return true;
}
// When Present is paused, an empty reply confirms the helper has requested a
// capture. Queue one last copy for the old view, then wait for the new pull
// before resuming presentation. Ignore late replies to the destroyed view.
window.chrome.webview.addEventListener('message', e => {
    const token = e.data?.vimpView;
    if (!token || e.data.error) return;
    if (stage === 'pending') {
        oldToken = token;
        stage = 'primed';
        report('pending', {});
    } else if (stage === 'restart' && oldToken && token !== oldToken) {
        oldToken = undefined;
        report('opened', {});
    }
});
window.addEventListener('message', e => {
    if (stage === 'primed' && e.data?.type === 'restart') {
        current.destroy();
        stage = 'restart';
        openView();
        return;
    }
    if (stage !== 'cadence' || e.data?.type !== 'sampled') return;
    report('delivery', { frames: samples, presents: e.data.presents });
    // A single readback kept until the worker returns cannot exceed one image
    // every other Present. Allow ample headroom for scheduling jitter.
    if (samples <= e.data.presents / 2) return onError('Preview stalled at half the source frame rate');
    stage = 'pending';
});
function inspect(gl, view) {
    if (stage === 'rtc' || stage === 'pending' || stage === 'primed') return;
    if (stage === 'filter' && view.width === 258) return; // Old frame in flight before resize.
    const small = stage === 'small';
    if (view.width !== (small ? 258 : 1280) || view.height !== (small ? 130 : 720))
        return onError('Unexpected dimensions ' + view.width + 'x' + view.height);
    const p = new Uint8Array(4);
    if (!small) {
        gl.readPixels(64, 1, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, p);
        // The one-pixel blue line and the red neighbour should contribute equally.
        if (stage === 'zoom' ? (p[0] !== 0 || p[2] !== 255)
                             : (Math.abs(p[0] - 128) > 2 || Math.abs(p[2] - 128) > 2))
            return onError('Unexpected side band ' + p);
    }
    gl.readPixels(view.width / 2, 1, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, p);
    if (gl.getError() || p[0] !== 0 || p[2] !== 255 || p[3] !== 255)
        return onError('Unexpected RGBA ' + p);
    if (stage === 'cadence') {
        if (previous !== p[1]) samples++;
        previous = p[1];
        return;
    }
    if (stage === 'restart') {
        if (p[1] !== 255) return onError('First frame belongs to the previous view ' + p);
        report('restarted', [...p]);
        previous = undefined;
        stage = 'zoom';
        view.setZoom(2);
        return;
    }
    if (!changing(p[1])) return;
    const data = [view.width, view.height, ...p];
    if (small) {
        stage = 'filter';
        report('resize', data);
    } else if (stage === 'filter') {
        stage = 'cadence';
        report('filtered', data);
    } else if (stage === 'zoom') {
        stage = 'rtc';
        report('zoomed', data);
        loopback().catch(onError);
    } else {
        view.destroy();
        report('passed', data);
    }
}
window.addEventListener('pagehide', closeView);
window.addEventListener('error', e => onError(e.message));
function openView() {
    current = Vimp.createGameView(canvas, {onError, onFrame: view => inspect(canvas.getContext('webgl2'), view)});
}
try { openView(); } catch (e) { onError(e); }
</script></body></html>)html";

void check(HRESULT hr, const char* step) {
    if (FAILED(hr)) {
        std::printf("HRESULT 0x%08lx\n", hr);
        throw std::runtime_error(step);
    }
}

void run(HWND window, const std::string& helper) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    check(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12CreateDevice");
    D3D12_COMMAND_QUEUE_DESC desc{D3D12_COMMAND_LIST_TYPE_DIRECT};
    check(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = 258;  // test padding at the end of rows
    sd.Height = 130;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> sc1;
    ComPtr<IDXGISwapChain3> sc;
    check(factory->CreateSwapChainForHwnd(queue.Get(), window, &sd, nullptr, nullptr, &sc1), "CreateSwapChainForHwnd");
    check(sc1.As(&sc), "IDXGISwapChain3");

    D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    ComPtr<ID3D12DescriptorHeap> rtv;
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv)), "CreateDescriptorHeap");
    check(device->CreateCommandAllocator(desc.Type, IID_PPV_ARGS(&alloc)), "CreateCommandAllocator");
    check(device->CreateCommandList(0, desc.Type, alloc.Get(), nullptr, IID_PPV_ARGS(&list)), "CreateCommandList");
    check(list->Close(), "Close");
    check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");

    nui::init(helper, [](const char* line) { std::puts(line); }, true);
    // Install capture first, then open a page on the same swap chain and capture again during live delivery.
    std::string why;
    if (!nuisurf::ensureFrame(why)) throw std::runtime_error(why);
    uint32_t shotId = capture::request(128, 0.9f);
    if (!shotId) throw std::runtime_error("first screenshot rejected");
    unsigned shots = 0;
    bool passed = false, resize = false;
    enum class Restart { Idle, Paused, LastFrame, Resuming };
    auto restart = Restart::Idle;
    int sampling = 0;
    const auto deadline = GetTickCount64() + 35000;
    for (uint64_t frame = 1; !passed; ++frame) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        for (const auto& result : capture::takeResults()) {
            if (!result.error.empty()) throw std::runtime_error(result.error);
            if (result.id != shotId || result.data.find("data:image/jpeg;base64,/9j/") != 0)
                throw std::runtime_error("unexpected screenshot");
            shotId = 0;
            if (++shots == 1) nui::page("viewtest", "index.html", {{"index.html", kPage}});
        }
        nui::poll([&](const auto&, const auto& name, const auto& body, uint32_t id) {
            std::printf("viewtest: %s %s\n", name.c_str(), body.c_str());
            if (name == "failed") throw std::runtime_error(body);
            if (name == "resize") resize = true;
            if (name == "filtered") {
                sampling = 48;
                shotId = capture::request(320, 0.9f);
                if (!shotId) throw std::runtime_error("live screenshot rejected");
            }
            if (name == "pending") restart = Restart::LastFrame;
            if (name == "opened") restart = Restart::Resuming;
            if (name == "restarted") restart = Restart::Idle;
            if (name == "passed") passed = true;
            nui::reply(id, "{}");
        });
        if (restart == Restart::Paused) {
            if (GetTickCount64() >= deadline) throw std::runtime_error("timeout waiting for a game view pull");
            Sleep(4);
            continue;
        }
        if (resize) {
            sd.Width = 2560;
            sd.Height = 1440;
            check(sc->ResizeBuffers(2, sd.Width, sd.Height, sd.Format, 0), "ResizeBuffers");
            resize = false;
        }
        ComPtr<ID3D12Resource> bb;
        check(sc->GetBuffer(sc->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&bb)), "GetBuffer");
        const auto view = rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(bb.Get(), nullptr, view);
        check(alloc->Reset(), "allocator reset");
        check(list->Reset(alloc.Get(), nullptr), "command list reset");
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {bb.Get(), 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
        list->ResourceBarrier(1, &b);
        // Only a copy submitted after the new view's first pull can have green 255.
        const float green = restart == Restart::Resuming ? 1.f : static_cast<float>((frame * 7) % 255) / 255;
        const float rgba[4] = {0, green, 1, 1};
        list->ClearRenderTargetView(view, rgba, 0, nullptr);
        if (sd.Width == 2560) {
            const float red[4] = {1, 0, 0, 1};
            const D3D12_RECT band{0, 0, 512, 1440}, line{128, 0, 129, 1440};
            list->ClearRenderTargetView(view, red, 1, &band);
            list->ClearRenderTargetView(view, rgba, 1, &line);
        }
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
        check(list->Close(), "Close");
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        check(sc->Present(0, 0), "Present");
        check(queue->Signal(fence.Get(), frame), "Signal");
        // Only this test waits. It reuses one allocator for its synthetic frames.
        do {
            if (GetTickCount64() >= deadline) throw std::runtime_error("timeout waiting for WebGL or WebRTC");
            Sleep(sampling || restart == Restart::Resuming ? 35 : 8);
        } while (fence->GetCompletedValue() < frame);
        if (sampling && --sampling == 0) {
            restart = Restart::Paused;
            nui::message("viewtest", R"({"type":"sampled","presents":48})");
        } else if (restart == Restart::LastFrame) {
            restart = Restart::Paused;
            nui::message("viewtest", R"({"type":"restart"})");
        }
    }
    if (!nui::ingame() || !nuiframe::draws()) throw std::runtime_error("NUI was never drawn");
    if (shots != 2) throw std::runtime_error("missing screenshot before or during live view");
    nui::drop("viewtest");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::is_regular_file(argv[1])) {
        std::puts("Usage: game_view_test.exe <path to vimp.exe>");
        return 1;
    }
    // The test ends before the 600 frames that normally remove the trial marker.
    wchar_t exe[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!len || len >= MAX_PATH) return 1;
    const auto marker = std::filesystem::path(exe).parent_path() / "vimp-nui-frame-trial.txt";
    if (std::filesystem::exists(marker)) {
        std::puts("A previous frame trial marker exists next to the test executable.");
        return 1;
    }
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 1;
    HWND window = CreateWindowExW(0, L"STATIC", L"NUI test", WS_POPUP, -20000, -20000, 640, 360,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    int status = 1;
    try {
        if (!window) throw std::runtime_error("CreateWindowExW");
        ShowWindow(window, SW_SHOWNOACTIVATE);
        run(window, std::filesystem::absolute(argv[1]).string());
        std::puts("PASS: D3D12 game view, filtered resize, restart, zoom, WebRTC loopback and WebGL texture");
        status = 0;
    } catch (const std::exception& e) {
        std::printf("FAILED: %s\n", e.what());
    }
    nui::shutdown();
    if (window) DestroyWindow(window);
    WSACleanup();
    DeleteFileW(marker.c_str());
    return status;
}
