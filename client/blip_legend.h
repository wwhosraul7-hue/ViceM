#pragma once

#include <windows.h>
#include <cstdint>
#include <cstring>

// The pause map reads eight lists of published blip handles. Register through
// the game's own add/remove pair so it also receives its normal refresh event.
namespace blip_legend {

namespace detail {
// This list can hold several entries without taking the player or waypoint slot.
constexpr int kPersonal = 1;
constexpr uint32_t kPersonalKey = 0xA40B0CC4;
constexpr uintptr_t kRegistry = 0x9E24DC0, kAdd = 0x1B962E0, kRemove = 0x16C3380, kFind = 0x5741B00;
inline uintptr_t base = 0;
using Change = void (*)(uintptr_t, int, int);
using Find = int (*)(uint32_t, uintptr_t, int);
using Lock = void (*)(uintptr_t);
constexpr uintptr_t kGuard = 0xAAD44E0, kLock = 0x4B40, kUnlock = 0x4D9DAB0;
constexpr uintptr_t kLookup = 0x15446D0, kReserve = 0xC1CB80;

template<class T> T read(uintptr_t address) { return *reinterpret_cast<const T*>(address); }

template<size_t N> bool check(uintptr_t image, uintptr_t rva, const char (&bytes)[N]) {
    return std::memcmp(reinterpret_cast<const void*>(image + rva), bytes, N - 1) == 0;
}

// -1 is an invalid registry, 0 an absent handle, 1 membership.
inline int contains(uintptr_t registry, int handle) {
    auto count = read<uint32_t>(registry);
    auto data = read<uintptr_t>(registry + 8);
    if (!count) return 0;
    if (count > 4096 || (count & (count - 1)) || !data) return -1;
    auto index = reinterpret_cast<Find>(base + kFind)(count, data, kPersonal);
    if (index == -1) return 0;
    if (static_cast<unsigned>(index) >= count * 16) return -1;
    auto list = data + (index / 16) * 0x190 + (index % 16) * 0x18 + 0x18;
    auto n = read<uint32_t>(list + 4);
    auto values = read<uintptr_t>(list + 8);
    if (n > 65536 || n > read<uint32_t>(list) || (n && !values)) return -1;
    for (uint32_t i = 0; i < n; ++i)
        if (read<int>(values + 4 * i) == handle) return 1;
    return 0;
}
}  // namespace detail

inline const char* init(uintptr_t image, uint32_t build) {
    using namespace detail;
    base = 0;
    if (!image || build != 1794606036u) return "unsupported game build";
    __try {
        if (!check(image, kLock, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28")
            || !check(image, kUnlock, "\x48\x8B\x01\xFF\x49\x10\x75\x2A\x49\xB8")
            || !check(image, 0x44BC69F, "\x48\x8D\x3D\x3A\x7E\x61\x06")
            || !check(image, kLookup, "\x56\x48\x83\xEC\x20\x89\xCE\xE8\x64\x44\x98\x03")
            || !check(image, 0x2A58495, "\x89\x8E\x40\x01\x00\x00")
            || !check(image, kReserve, "\x41\x56\x56\x57\x53\x48\x83\xEC\x28\x4C\x8D\x74\x24\x20")
            || !check(image, 0x2A56F11, "\x8B\x57\x44\x48\x8D\x4F\x40\x85\xD2\x75\x06\x89\xB7\x88")
            || !check(image, 0x2A56F26, "\x83\xC2\x04\xE8\x52\x5C\x1C\xFE")
            || !check(image, 0x2A5D766, "\x8B\x4E\x44\x48\x8B\x56\x48\xE8\xEE\xFC\xFF\xFF")
            || !check(image, 0x2A72CF7, "\x48\x8B\x47\x48\x8B\x4F\x44\x89\xD3\x4D\x89\xC8\x48\x89\xC2\xE8\x55\xA7\xFE\xFF"))
            return "map filters";
        if (!check(image, 0x1B962C0, "\x48\x8B\x05\xF9\xEA\x28\x08\x44\x8B\x41\x08\x8B\x92\x40\x01")
            || !check(image, 0x16C32B0, "\x48\x8B\x05\x09\x1B\x76\x08\x44\x8B\x41\x08\x8B\x92\x40\x01")
            || !check(image, kAdd, "\x41\x57\x41\x56\x56\x57\x53\x48\x83\xEC\x40\x44\x89\x44\x24\x24")
            || !check(image, kRemove, "\x41\x57\x41\x56\x56\x57\x53\x48\x83\xEC\x40\x44\x89\x44\x24\x24")
            || !check(image, kFind, "\x56\x57\xB8\xFF\xFF\xFF\xFF\x85\xC9\x0F\x84\x83")
            || !check(image, 0x226C9F5, "\x48\x69\xC9\x90\x01\x00\x00\x48\x01\xCF\x48\x8D\x5C\xC7\x18")
            || !check(image, 0x1B96530, "\x56\x48\x83\xEC\x40\x48\x8D\x74\x24\x28\xBA\x75\x00\x04\xE2"))
            return "map lists";
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "game image unavailable";
    }
    base = image;
    return nullptr;
}

struct Membership {
    bool added = false;
    bool tagged = false;
};

namespace detail {
struct Keys {
    uint32_t capacity, count;
    uint32_t* values;
};

// The Personal filter uses these keys for drawing and hit testing. Applying
// the complete mailbox style would also overwrite sprite and colour.
inline const char* filter(Keys& keys, bool visible, Membership& m) {
    if (keys.count > keys.capacity || keys.capacity > 4096 || (keys.capacity && !keys.values))
        return "invalid_styles";
    if (!visible) {
        // Never remove the base style or a key that was already present.
        if (!m.tagged) return nullptr;
        for (uint32_t i = 1; i < keys.count; ++i) {
            if (keys.values[i] != kPersonalKey) continue;
            --keys.count;
            std::memmove(keys.values + i, keys.values + i + 1, (keys.count - i) * sizeof(uint32_t));
            break;
        }
        m.tagged = false;
        return nullptr;
    }
    if (!keys.count) return "sprite_pending";
    for (uint32_t i = 0; i < keys.count; ++i)
        if (keys.values[i] == kPersonalKey) return nullptr;
    if (keys.count == keys.capacity) {
        if (keys.count > 4092) return "invalid_styles";
        reinterpret_cast<void (*)(Keys*, uint32_t)>(base + kReserve)(&keys, keys.count + 4);
    }
    if (!keys.values || keys.count >= keys.capacity) return "invalid_styles";
    keys.values[keys.count++] = kPersonalKey;
    m.tagged = true;
    return nullptr;
}

inline const char* change(uintptr_t registry, int handle, bool visible, Membership& m) {
    if (!visible && !m.added) return nullptr;
    int found = contains(registry, handle);
    if (found < 0) return "map_unavailable";
    if (visible && !found) {
        reinterpret_cast<Change>(base + kAdd)(registry, handle, kPersonal);
        if (contains(registry, handle) != 1) return "registration_failed";
        m.added = true;
    } else if (!visible) {
        if (found) {
            reinterpret_cast<Change>(base + kRemove)(registry, handle, kPersonal);
            if (contains(registry, handle) != 0) return "removal_failed";
        }
        m.added = false;
    }
    return nullptr;
}
}  // namespace detail

inline const char* set(int handle, bool visible, Membership& membership) {
    using namespace detail;
    if (handle <= 0) return "invalid_handle";
    if (!base) return "unsupported";
    __try {
        reinterpret_cast<Lock>(base + kLock)(base + kGuard);
        __try {
            auto registry = read<uintptr_t>(base + kRegistry);
            if (!registry || read<uint8_t>(registry + 0x30)) return "map_unavailable";
            auto blip = reinterpret_cast<uintptr_t (*)(int)>(base + kLookup)(handle);
            if (blip && read<int>(blip + 0x140) != handle) blip = 0;
            if (!blip && visible) return "blip_missing";
            // The registry lock is recursive. Keep the membership check and update together.
            reinterpret_cast<Lock>(base + kLock)(registry + 0x10);
            __try {
                const bool addedBefore = membership.added;
                if (const char* reason = change(registry, handle, visible, membership)) return reason;
                if (!blip) {
                    membership.tagged = false;
                    return nullptr;
                }
                auto& keys = *reinterpret_cast<Keys*>(blip + 0x40);
                const char* reason = filter(keys, visible, membership);
                if (reason && visible && !addedBefore && membership.added)
                    if (const char* rollback = change(registry, handle, false, membership)) return rollback;
                return reason;
            } __finally {
                reinterpret_cast<Lock>(base + kUnlock)(registry + 0x10);
            }
        } __finally {
            reinterpret_cast<Lock>(base + kUnlock)(base + kGuard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        base = 0;
        return "game_fault";
    }
}
}  // namespace blip_legend
