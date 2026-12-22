// nui_frame.h: in-game resource pages drawn INTO the game's own picture (always on, falls back by itself),
// the parts with no Direct3D in them, and the running part's functions (nui_frame.cpp).
//
// Why a hook of our own: neither ViceHook nor the game has a way to draw a picture inside the game's frame. ViceHook's
// drawRect / drawText / drawImage are its own layered Direct2D window over the game (its src/overlay.cpp says so: "GTA
// VI's scripts have no drawing natives"), GTA VI's natives have no DRAW_SPRITE and no runtime texture dictionary
// (client/natives_fivem.inc), and the game's Scaleform movies (docs/ENGINE-ADDRESSES.md) show a movie, not a picture that changes. So
// nui_frame.cpp does what FiveM's and ReShade's overlays do: it hooks IDXGISwapChain::Present (and Present1, the
// ResizeBuffers pair, SetColorSpace1) and ID3D12CommandQueue::ExecuteCommandLists by their vtable slots, and at each
// Present of the game's swap chain it records one small command list on the game's own Direct3D 12 queue: upload the
// rectangle of the page's picture that changed into a texture of ours, then draw that texture (and the page's cursor)
// over the back buffer with premultiplied alpha. The picture then is part of the game's frame: exclusive fullscreen,
// recordings and OBS's Game Capture see the pages.
//
// Every failure (the game is not Direct3D 12, no Present seen, no queue found, a format we do not draw on, the device
// removed, an exception) turns this off for the session with one line in vimp.log, and nui_surface.cpp shows the
// pages in its layered window instead; if that fails too, the window mode (nui.cpp). See Fallback below.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include "frame_format.h"

#include "nui_surface.h"

namespace nuiframe {

// ---- uploading the rectangle that changed -------------------------------------------------------------------
constexpr uint32_t kPitchAlign = 256;      // D3D12_TEXTURE_DATA_PITCH_ALIGNMENT: a row in an upload buffer
constexpr uint32_t kPlacementAlign = 512;  // D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT: where a footprint starts

inline uint64_t alignUp(uint64_t v, uint64_t a) { return a ? (v + a - 1) / a * a : v; }

// What copying rectangle `r` (already inside the picture: clampDirty) of a picture with `stride` bytes per row into
// an upload buffer takes: its rows there are `pitch` apart, and it starts `srcOffset` bytes into the slot.
struct Upload {
    uint32_t x = 0, y = 0, w = 0, h = 0;
    uint32_t rowBytes = 0, pitch = 0;
    uint64_t bytes = 0;      // the upload buffer's bytes for it (the last row unpadded)
    uint64_t srcOffset = 0;  // in the slot
    bool empty() const { return w == 0 || h == 0; }
};
inline Upload uploadFor(const nuisurf::Rect& r, uint32_t stride) {
    Upload u;
    if (r.empty() || r.left < 0 || r.top < 0) return u;
    u.x = static_cast<uint32_t>(r.left);
    u.y = static_cast<uint32_t>(r.top);
    u.w = static_cast<uint32_t>(r.right - r.left);
    u.h = static_cast<uint32_t>(r.bottom - r.top);
    u.rowBytes = u.w * 4;
    u.pitch = static_cast<uint32_t>(alignUp(u.rowBytes, kPitchAlign));
    u.bytes = static_cast<uint64_t>(u.pitch) * (u.h - 1) + u.rowBytes;
    u.srcOffset = static_cast<uint64_t>(u.y) * stride + static_cast<uint64_t>(u.x) * 4;
    return u;
}
// Copies the rectangle's rows from the slot (`slot` is its first byte) to `dst` (the upload buffer, at a footprint's
// start).
inline void copyRows(const uint8_t* slot, uint32_t stride, uint8_t* dst, const Upload& u) {
    const uint8_t* s = slot + u.srcOffset;
    for (uint32_t y = 0; y < u.h; ++y) std::memcpy(dst + static_cast<size_t>(y) * u.pitch, s + static_cast<size_t>(y) * stride, u.rowBytes);
}

// ---- premultiplied colour -------------------------------------------------------------------------------------
// The picture comes premultiplied (Windows.Graphics.Capture); the pipeline blends it over the game with ONE /
// INV_SRC_ALPHA. These are the same sums on the CPU, for the tests and for pictures made here (the cursor).
inline uint32_t premultiply(uint32_t bgra) {
    const uint32_t a = bgra >> 24;
    auto ch = [&](int shift) { return ((((bgra >> shift) & 0xFF) * a + 127) / 255) << shift; };
    return (a << 24) | ch(16) | ch(8) | ch(0);
}
// Premultiplied `src` over `dst`, per channel: src + dst * (1 - src.a).
inline uint32_t over(uint32_t dst, uint32_t src) {
    const uint32_t inv = 255 - (src >> 24);
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const uint32_t v = ((src >> shift) & 0xFF) + (((dst >> shift) & 0xFF) * inv + 127) / 255;
        out |= std::min(v, 255u) << shift;
    }
    return out;
}
// A premultiplied pixel never has a colour above its alpha (one that does would glow when blended).
inline bool premultipliedOk(uint32_t bgra) {
    const uint32_t a = bgra >> 24;
    return ((bgra >> 16) & 0xFF) <= a && ((bgra >> 8) & 0xFF) <= a && (bgra & 0xFF) <= a;
}

// ---- where the quads go ----------------------------------------------------------------------------------------
struct Quad {
    float x0 = -1, y0 = 1, x1 = 1, y1 = -1;  // clip space: top left, bottom right
};
// A rectangle in pixels of a target `tw` x `th`, in clip space.
inline Quad clip(float x, float y, float w, float h, float tw, float th) {
    tw = std::max(tw, 1.0f);
    th = std::max(th, 1.0f);
    return Quad{x / tw * 2 - 1, 1 - y / th * 2, (x + w) / tw * 2 - 1, 1 - (y + h) / th * 2};
}
// The page covers the whole back buffer: it was made at the size of the game's client area, which is what the back
// buffer is shown on (scaled by Windows if the two differ).
inline Quad full() { return Quad{}; }
// The page's cursor: at (cx, cy) of the client area (cw x ch), `size` pixels of the client area big, drawn on a
// back buffer bw x bh.
inline Quad cursorQuad(int cx, int cy, int cw, int ch, uint32_t bw, uint32_t bh, int size) {
    const float sx = static_cast<float>(bw) / static_cast<float>(std::max(cw, 1));
    const float sy = static_cast<float>(bh) / static_cast<float>(std::max(ch, 1));
    return clip(cx * sx, cy * sy, size * sx, size * sy, static_cast<float>(bw), static_cast<float>(bh));
}

// ---- the back buffer ------------------------------------------------------------------------------------------
using namespace frameformat;
enum class Target {
    Unsupported,  // a format we do not draw on
    Sdr,          // 8 or 10 bits, sRGB-encoded like the page: drawn as it is
    Linear,       // FP16 scRGB: the page is linearised (opt.x in nui_frame.hlsl)
    Hdr10,        // PQ: the page's sRGB would be wrong; not drawn (the overlay window is, by Windows)
};
// `colorSpace`: what the game last gave SetColorSpace1 (CS_UNKNOWN when we did not see it: assumed the format's
// usual one).
inline Target targetOf(uint32_t format, uint32_t colorSpace) {
    switch (format) {
        case FMT_B8G8R8A8_UNORM:
        case FMT_R8G8B8A8_UNORM: return Target::Sdr;
        case FMT_R10G10B10A2_UNORM: return colorSpace == CS_HDR10 ? Target::Hdr10 : Target::Sdr;
        case FMT_R16G16B16A16_FLOAT: return Target::Linear;
        default: return Target::Unsupported;
    }
}
// ---- which queue is the game's ----------------------------------------------------------------------------------
// A Direct3D 12 Present does not say which command queue the swap chain belongs to, and our draw must go on that
// queue, after the game's frame and before the Present. The ExecuteCommandLists hook lists every DIRECT queue it
// sees (with its device); at the swap chain's first Present one is picked, the first way that works:
//   1. one whose pointer is held in the swap chain object (DXGI keeps the queue it was made with);
//   2. the last DIRECT queue this thread (the one presenting) submitted to, seen in the last second;
//   3. the only DIRECT queue of that device seen in the last second.
struct Candidate {
    uintptr_t queue = 0, device = 0;
    uint64_t seen = 0;  // GetTickCount64 of its last ExecuteCommandLists
};
enum class Found { None, InSwapChain, ThisThread, OnlyOne };
constexpr uint64_t kRecentMs = 1000;
constexpr uintptr_t kInterfaceSlack = 0x80;  // another interface of the same object: a few pointers further on

inline Found pickQueue(const Candidate* c, size_t n, uintptr_t device, const uintptr_t* words, size_t nWords,
                       const Candidate& threadLast, uint64_t now, uintptr_t& out) {
    out = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!c[i].queue || c[i].device != device) continue;
        for (size_t k = 0; k < nWords; ++k)
            if (words[k] >= c[i].queue && words[k] <= c[i].queue + kInterfaceSlack) return out = c[i].queue, Found::InSwapChain;
    }
    if (threadLast.queue && threadLast.device == device && now - threadLast.seen <= kRecentMs) return out = threadLast.queue, Found::ThisThread;
    uintptr_t only = 0;
    int count = 0;
    for (size_t i = 0; i < n; ++i)
        if (c[i].queue && c[i].device == device && now - c[i].seen <= kRecentMs) only = c[i].queue, ++count;
    if (count == 1) return out = only, Found::OnlyOne;
    return Found::None;
}
inline const char* foundName(Found f) {
    switch (f) {
        case Found::InSwapChain: return "the one the swap chain holds";
        case Found::ThisThread: return "the last one the presenting thread used";
        case Found::OnlyOne: return "the only one of that device";
        default: return "none";
    }
}

// ---- falling back ------------------------------------------------------------------------------------------------
// Frame -> Overlay -> Window, never back up within a session.
enum class Draw { Frame, Overlay, Window };
inline const char* drawName(Draw d) { return d == Draw::Frame ? "frame" : d == Draw::Overlay ? "overlay" : "window"; }

// The mode the pages start in. `wantFrame`: frame (vimp.asi always asks for it). `trialMark`: the file
// left by a session that was trying the frame drawing and never confirmed it (it crashed, froze or was killed while
// drawing in the game's frame was new): that one stays in the overlay until the file is deleted.
inline Draw initialMode(bool wantFrame, bool trialMark, std::string& why) {
    if (!wantFrame) return why = "the overlay was asked for", Draw::Overlay;
    if (trialMark) return why = "the last session that tried drawing in the game's frame never confirmed it", Draw::Overlay;
    return why.clear(), Draw::Frame;
}

// How many good frames confirm the frame drawing (the trial file is then deleted).
constexpr uint32_t kConfirmDraws = 600;
// How long the pages may want to be shown with the frame drawing not ready (no Present of the game seen, no queue,
// no device) before the overlay takes over.
constexpr uint64_t kNotReadyMs = 5000;

struct Fallback {
    Draw mode = Draw::Frame;
    uint64_t wantSince = 0;  // since when the pages want showing (0: they do not)

    struct In {
        uint64_t now = 0;
        bool want = false;           // a page is open and the game's window is there
        uint64_t lastReady = 0;      // the last Present at which the frame drawing was ready (0: never)
        bool frameFailed = false;    // nuiframe::failed
        bool overlayFailed = false;  // nui_surface.cpp's window could not be made
    };

    // One look (every few milliseconds, on the pages' thread). True when the mode changed; `why` says why.
    bool step(const In& in, std::string& why) {
        if (mode == Draw::Frame) {
            if (in.frameFailed) return mode = Draw::Overlay, true;  // `why` is the frame drawing's own reason
            if (!in.want) {
                wantSince = 0;
                return false;
            }
            if (!wantSince) wantSince = in.now;
            const uint64_t since = std::max(wantSince, in.lastReady);
            if (in.now > since && in.now - since > kNotReadyMs) {
                why = in.lastReady ? "the game stopped presenting frames we can draw on" : "no frame of the game to draw on in 5 s";
                return mode = Draw::Overlay, true;
            }
            return false;
        }
        if (mode == Draw::Overlay && in.overlayFailed) return mode = Draw::Window, true;
        return false;
    }
};

// ---- the running part (nui_frame.cpp) -----------------------------------------------------------------------
// Hooks the swap chain's and the command queue's vtables (on the script or pages' thread). False, with why, if it cannot:
// nothing is left hooked then.
bool install(std::string& why);
bool active();
// The last Present (GetTickCount64) at which the drawing was ready, whether a page was shown or not (0: never).
uint64_t lastReady();
// Frames drawn with a page on them.
uint32_t draws();

// Local, opt-in capture from the script/F8 thread. profileJson() is called after stopProfile().
void startProfile(unsigned seconds);
void stopProfile();
std::string profileJson();
// The drawing gave up (it stopped itself; the hooks pass everything through): why.
bool failed(std::string& why);
// Explicit local, one-shot read of a lost device's already-available diagnostics.
std::string gpuDiagnosticCommand(const std::string& action);
// Stops drawing and puts the vtables back, then hands over the triple buffer's reader slot it held for picture
// generation `gen` (0: none). On the pages' thread.
void disable(uint32_t& gen, uint32_t& front);
// vimp.asi is being unloaded (DllMain): the vtables are put back, nothing is released.
void stop();

}  // namespace nuiframe
