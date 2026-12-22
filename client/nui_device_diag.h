// Local-only diagnostics for an already lost D3D12 device. This layer has no Windows APIs.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace nuigpu {

enum class Stage : uint8_t { None = 0, DeviceReason = 2, Present = 3, Command = 4 };

struct Loss {
    Stage stage = Stage::None;
    uint32_t status = 0;
    explicit operator bool() const noexcept { return stage != Stage::None; }
};

inline bool isDeviceLoss(uint32_t h) noexcept {
    // DXGI_ERROR_DEVICE_REMOVED, DEVICE_HUNG, DEVICE_RESET, DRIVER_INTERNAL_ERROR.
    return h == 0x887a0005u || h == 0x887a0006u || h == 0x887a0007u || h == 0x887a0020u;
}

// Exactly one armed failure wins; its payload is published as one word. No waits and no COM calls in the hook.
class Latch {
public:
    bool arm() noexcept {
        uint64_t value = 0;
        return value_.compare_exchange_strong(value, kArmed, std::memory_order_acq_rel);
    }
    bool armed() const noexcept { return value_.load(std::memory_order_acquire) == kArmed; }
    bool pending() const noexcept { return value_.load(std::memory_order_acquire) > kArmed; }
    void cancel() noexcept {
        uint64_t value = kArmed;  // already-captured data remains available
        value_.compare_exchange_strong(value, 0, std::memory_order_acq_rel);
    }
    void observe(Stage stage, uint32_t hr) noexcept {
        if (stage == Stage::None) return;
        uint64_t value = kArmed;
        value_.compare_exchange_strong(value, (static_cast<uint64_t>(stage) << 32) | hr, std::memory_order_acq_rel);
    }
    // Caller has established that this is the explicit, inactive-renderer status path.
    Loss takeForStatus(bool inactive) noexcept {
        if (!inactive) return {};
        uint64_t v = value_.load(std::memory_order_acquire);
        if (v <= kArmed || !value_.compare_exchange_strong(v, 0, std::memory_order_acq_rel)) return {};
        return {static_cast<Stage>(v >> 32), static_cast<uint32_t>(v)};
    }

private:
    static constexpr uint64_t kArmed = 1ull << 32;
    std::atomic<uint64_t> value_{0};
};

constexpr size_t kMaxNodes = 16;

struct Counts {
    uint64_t recorded = 0, completed = 0;
    size_t visited = 0, incomplete = 0, unknown = 0;
    bool truncated = false, cycle = false;
};

// DRED node links and counter pointers are valid while the interface/device lives. No object or command
// names, addresses, page faults/dumps or operation buffers are retained. A missing/invalid counter is not zero.
template <typename Node>
Counts summarize(const Node* n) noexcept {
    Counts c;
    std::array<const Node*, kMaxNodes> seen{};
    while (n && c.visited < kMaxNodes) {
        for (size_t i = 0; i < c.visited; ++i) {
            if (seen[i] == n) { c.cycle = true; return c; }
        }
        seen[c.visited++] = n;
        const uint32_t total = n->BreadcrumbCount;
        c.recorded += total;
        const uint32_t done = n->pLastBreadcrumbValue ? *n->pLastBreadcrumbValue : 0;
        if (n->pLastBreadcrumbValue && done <= total) {
            c.completed += done;
            c.incomplete += done < total ? 1 : 0;
        } else {
            ++c.unknown;
        }
        n = n->pNext;
    }
    c.truncated = n != nullptr;
    return c;
}

}  // namespace nuigpu
