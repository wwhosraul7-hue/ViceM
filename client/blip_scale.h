#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_WIN32) && defined(_MSC_VER)
#include <windows.h>
#endif

namespace blip_scale {
inline bool valid(float factor) {
    return std::isfinite(factor) && factor >= 0.1f && factor <= 4.0f;
}

// Reproduce the two icon normalizations from the game's sprite setter. Always
// start from the sprite dimensions so repeated calls never compound the scale.
inline bool compute(float width, float height, const float normalizers[4], float factor, float out[2]) {
    if (!valid(factor) || !normalizers || !out || !std::isfinite(width) || !std::isfinite(height)
        || width <= 0 || height <= 0) return false;
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(normalizers[i]) || normalizers[i] <= 0) return false;
    const float inv = 1.0f / (std::max)(width, height);
    const float normal = (std::min)(normalizers[0] * inv, normalizers[1]) * factor;
    const float alternate = (std::min)(normalizers[2] * inv, normalizers[3]) * factor;
    if (!std::isfinite(normal) || !std::isfinite(alternate) || normal <= 0 || alternate <= 0) return false;
    out[0] = normal;
    out[1] = alternate;
    return true;
}

#if defined(_WIN32) && defined(_MSC_VER)
namespace detail {
constexpr uintptr_t kLock = 0x4B40, kUnlock = 0x4D9DAB0, kGuard = 0xAAD44E0;
constexpr uintptr_t kLookup = 0x15446D0, kNormalizers = 0x999AB38;
inline uintptr_t base = 0;

template<size_t N>
inline bool matches(uintptr_t image, uintptr_t offset, const char (&bytes)[N]) {
    return std::memcmp(reinterpret_cast<const void*>(image + offset), bytes, N - 1) == 0;
}

// Only called with the game's map lock held. The sprite record and style are
// shared. The two floats at icon+0x28 belong to this particular blip.
inline const char* apply(int handle, float factor) {
    using Lookup = unsigned char* (*)(int);
    auto* blip = reinterpret_cast<Lookup>(base + kLookup)(handle);
    if (!blip || *reinterpret_cast<const int*>(blip + 0x140) != handle) return "blip_missing";
    const auto* sprite = *reinterpret_cast<const unsigned char* const*>(blip + 0xE0);
    if (!sprite || blip[0x14B]) return "sprite_pending";
    float size[2], normalizers[4], scaled[2];
    std::memcpy(size, sprite + 0x20, sizeof size);
    std::memcpy(normalizers, reinterpret_cast<const void*>(base + kNormalizers), sizeof normalizers);
    if (!compute(size[0], size[1], normalizers, factor, scaled)) return "invalid_sprite";
    std::memcpy(blip + 0xE8, scaled, sizeof scaled);
    return nullptr;
}
}  // namespace detail

inline const char* init(uintptr_t image, uint32_t build) {
    using namespace detail;
    base = 0;
    if (!image || build != 1794606036u) return "unsupported game build";
    __try {
        // Check the map lock used by SET_BLIP_SCALE, handle lookup and blip layout.
        if (!matches(image, kLock, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28")
            || !matches(image, kUnlock, "\x48\x8B\x01\xFF\x49\x10\x75\x2A\x49\xB8")
            || !matches(image, 0x44BCE3F, "\x48\x8D\x3D\x9A\x76\x61\x06")) return "map lock";
        if (!matches(image, kLookup, "\x56\x48\x83\xEC\x20\x89\xCE\xE8\x64\x44\x98\x03")
            || !matches(image, 0x2A58495, "\x89\x8E\x40\x01\x00\x00")
            || !matches(image, 0x2A57230, "\xC6\x80\x4B\x01\x00\x00\x01")
            || !matches(image, 0x420340, "\x48\x8D\x81\xC0\x00\x00\x00\xC3")) return "blip layout";
        // Sprite record, normalizers, dimensions and the final two-float store.
        if (!matches(image, 0x13017C2, "\x48\x89\x46\x20\x48\x85\xC0")
            || !matches(image, 0x13017FF, "\xC5\xF8\x10\x0D\x31\x93\x69\x08")
            || !matches(image, 0x1301823, "\xC5\xFA\x10\x40\x20\xC5\xFA\x5F\x40\x24")
            || !matches(image, 0x1301836, "\xC5\xF0\x59\xC0\xC5\xF8\x5D\xC2\xC5\xF8\x13\x46\x28"))
            return "sprite layout";
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "game image unavailable";
    }
    base = image;
    return nullptr;
}

// Game script thread only. The caller verifies ownership and reapplies after
// queued sprite/style changes. SET_BLIP_SCALE itself acts on the area provider.
inline const char* set(int handle, float factor) {
    using namespace detail;
    if (handle <= 0) return "invalid_handle";
    if (!valid(factor)) return "invalid_scale";
    if (!base) return "unsupported";
    using Lock = void (*)(void*);
    void* guard = reinterpret_cast<void*>(base + kGuard);
    const char* error = nullptr;
    __try {
        reinterpret_cast<Lock>(base + kLock)(guard);
        __try {
            error = apply(handle, factor);
        } __finally {
            reinterpret_cast<Lock>(base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        base = 0;
        return "game_fault";
    }
    return error;
}
#endif
}  // namespace blip_scale
