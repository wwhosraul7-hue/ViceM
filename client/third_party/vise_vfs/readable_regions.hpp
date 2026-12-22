#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>

namespace vise_vfs {

// What the OS says about the region holding an address: readable means
// committed with no guard or no-access protection; [base, end) is the run of
// pages sharing that state.
struct RegionAnswer {
    bool readable = false;
    uintptr_t base = 0u;
    uintptr_t end = 0u;
};

// Remembers regions found readable. VirtualQuery walks the page tables to
// size a region, which in a block of a gigabyte (a game heap, the game image)
// takes milliseconds; the stream detour reads a few words for each of the
// thousands of files the game registers at startup, and asking for each read
// held the first loading screen back for minutes. A remembered region is asked
// about again after kRecheckMs. The reads stay guarded (SEH), and a read that
// faults should call forget().
class ReadableRegions {
public:
    static constexpr std::size_t kCapacity = 16u;
    static constexpr uint64_t kRecheckMs = 1000u;

    // query(addr) -> RegionAnswer is called outside the lock, and only when no
    // remembered region holds [addr, addr + bytes).
    template <typename Query>
    bool check(uintptr_t addr, std::size_t bytes, uint64_t now_ms, Query&& query) noexcept {
        if (addr == 0u || bytes == 0u || addr > std::numeric_limits<uintptr_t>::max() - bytes) {
            return false;
        }
        const uintptr_t end = addr + bytes;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const Entry& entry : entries_) {
                if (entry.end != 0u && addr >= entry.base && end <= entry.end &&
                    now_ms - entry.checked_ms < kRecheckMs) {
                    return true;
                }
            }
        }
        const RegionAnswer answer = query(addr);
        if (!answer.readable || addr < answer.base || end > answer.end) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        entries_[next_] = Entry{answer.base, answer.end, now_ms};
        next_ = (next_ + 1u) % kCapacity;
        return true;
    }

    void forget() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_ = {};
        next_ = 0u;
    }

private:
    struct Entry {
        uintptr_t base = 0u;
        uintptr_t end = 0u;
        uint64_t checked_ms = 0u;
    };

    std::mutex mutex_;
    std::array<Entry, kCapacity> entries_{};
    std::size_t next_ = 0u;
};

} // namespace vise_vfs
