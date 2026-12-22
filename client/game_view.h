// Local game view, from the live frame worker to the NUI helper. See cli/src/game_view.rs.
#pragma once
#include <windows.h>
#include "shot.h"
#include <atomic>
#include <chrono>
#include <memory>

namespace gameview {

// Each side skips a busy slot. A slow page never queues frames or blocks Present.
constexpr uint32_t kMagic = 0x32564756;  // VGV2
constexpr uint32_t kWidth = 1280, kHeight = 720, kHeader = 64;
constexpr size_t kBytes = kHeader + kWidth * kHeight * 4;
struct Slot {
    uint32_t magic;
    LONG demand, busy, sequence;
    uint32_t width, height;
    LONG error, requested, captured;
};
static_assert(sizeof(Slot) == 36);
inline std::shared_ptr<Slot> mapping;
inline std::atomic<bool> active{false};

inline bool open(DWORD pid) {
    if (!pid || active.load()) return false;
    const auto name = L"Local\\vimp-game-view-" + std::to_wstring(pid);
    HANDLE h = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str());
    if (!h) return false;
    auto* p = static_cast<Slot*>(MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, kBytes));
    CloseHandle(h);
    if (!p) return false;
    std::shared_ptr<Slot> slot(p, [](Slot* s) { UnmapViewOfFile(s); });
    if (p->magic != kMagic) return false;
    std::atomic_store(&mapping, slot);
    active.store(true);
    return true;
}

inline void close() {
    active.store(false);
    std::atomic_store(&mapping, std::shared_ptr<Slot>{});
}

// Called only by the serialized Present path. A short lease covers browser scheduling jitter.
// Slow subscribers no longer trigger half a second of 30 Hz captures on every pull.
struct Pacer {
    using Clock = std::chrono::steady_clock;
    Clock::time_point until{}, next{}, last{};
    LONG lastRate = 0, pending = 0;

    bool due(Clock::time_point now, LONG demand) {
        constexpr auto second = std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(1));
        if (now >= until) pending = 0;
        if (demand > 0) {
            // The helper posts the maximum rate across pulls since the last Present.
            // 1 was the original unqualified request, newer helpers send fps + 1.
            LONG requested = demand == 1 ? 30 : std::min(30L, demand - 1);
            pending = std::max(pending, requested);
            until = now + std::chrono::milliseconds(80);
        }
        if (!pending) return false;
        // Keep the deadline across presents. Rounding each interval up to a whole
        // game frame would cap a 30 Hz view at 25 Hz on a 75 Hz display.
        const auto step = second / pending;
        const auto deadline = !lastRate ? now : pending == lastRate ? next : last + step;
        if (now < deadline) return false;
        next = (deadline + step <= now ? now : deadline) + step;
        last = now;
        lastRate = pending;
        pending = 0;
        return true;
    }
};

// Keep the helper and the capture generation that were current at submission.
// A job can finish after a preview, resource or even the helper has restarted.
struct Request {
    uint32_t ticket = 0;
    std::shared_ptr<Slot> target;
    explicit operator bool() const { return ticket != 0 && target != nullptr; }
};

inline Request wanted() {
    if (!active.load()) return {};
    auto slot = std::atomic_load(&mapping);
    if (!slot) return {};
    static Pacer pacer;
    if (!pacer.due(Pacer::Clock::now(), InterlockedExchange(&slot->demand, 0))) return {};
    const LONG ticket = InterlockedCompareExchange(&slot->requested, 0, 0);
    return {static_cast<uint32_t>(ticket), std::move(slot)};
}

inline void fail(const Request& request) {
    if (request) InterlockedExchange(&request.target->error, static_cast<LONG>(request.ticket));
}

inline shot::Size fit(uint32_t w, uint32_t h) {
    auto size = shot::sizeFor(w, h, kWidth);
    if (size.h <= kHeight) return size;
    return {std::max(1u, static_cast<uint32_t>((uint64_t(w) * kHeight + h / 2) / h)), kHeight};
}

// scaleView forces alpha to one. The back buffer itself may have arbitrary alpha.
inline void copyFiltered(uint8_t* dst, const uint8_t* src, uint32_t pitch, shot::Size size) {
    const size_t row = size_t(size.w) * 4;
    if (pitch == row) {
        std::memcpy(dst, src, row * size.h);
    } else {
        for (uint32_t y = 0; y < size.h; ++y)
            std::memcpy(dst + y * row, src + size_t(y) * pitch, row);
    }
}

// For unfiltered back buffers, average the source box instead of selecting a single pixel
// (thin moving edges would flash at 2:1 reductions).
inline void rgba(uint8_t* dst, shot::Size out, const uint8_t* src, uint32_t pitch,
                 uint32_t w, uint32_t h, shot::Kind kind) {
    const uint32_t bpp = shot::bytesPerPixel(kind);
    if (w != out.w || h != out.h) {
        const auto bgr = shot::shrink(kind, src, pitch, w, h, out);
        for (size_t i = 0; i < bgr.size(); i += 3, dst += 4) {
            dst[0] = bgr[i + 2], dst[1] = bgr[i + 1], dst[2] = bgr[i], dst[3] = 255;
        }
        return;
    }
    for (uint32_t y = 0; y < out.h; ++y) {
        const auto* row = src + size_t(y) * pitch;
        for (uint32_t x = 0; x < out.w; ++x, dst += 4) {
            shot::pixel(kind, row + x * bpp, dst[2], dst[1], dst[0]);
            dst[3] = 255;
        }
    }
}

inline void publish(const uint8_t* src, uint32_t pitch, uint32_t w, uint32_t h, shot::Kind kind, bool filtered,
                    const Request& request) {
    const auto& slot = request.target;
    if (!slot || InterlockedCompareExchange(&slot->busy, 1, 0)) return;
    const auto size = fit(w, h);
    try {
        auto* dst = reinterpret_cast<uint8_t*>(slot.get()) + kHeader;
        if (filtered) copyFiltered(dst, src, pitch, size);
        else rgba(dst, size, src, pitch, w, h, kind);
    } catch (...) {
        InterlockedExchange(&slot->busy, 0);
        throw;
    }
    slot->width = size.w;
    slot->height = size.h;
    slot->captured = static_cast<LONG>(request.ticket);
    InterlockedIncrement(&slot->sequence);
    InterlockedExchange(&slot->busy, 0);
}

}  // namespace gameview
