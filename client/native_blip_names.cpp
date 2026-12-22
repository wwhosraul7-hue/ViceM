// Literal names for script blips, using the same label path as SET_BLIP_NAME_TO_PLAYER_NAME.
// See docs/ENGINE-ADDRESSES.md. The other blip text native takes a script object, not a C string.
#include "native_blip_names.h"

#include <windows.h>
#include <cstring>

namespace native_blip_names {
namespace {
constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kLock = 0x4B40, kUnlock = 0x4D9DAB0, kGuard = 0xAAD44E0;
constexpr uintptr_t kLookup = 0x15446D0, kMake = 0x375E010, kApply = 0xC1B770, kFree = 0xC1B950;
uintptr_t base = 0;

// Check the function entries and the address of the blip lock in the wrapper. Stop before
// the TLS instruction in the lock, which some runtimes replace.
template<size_t N>
bool matches(uintptr_t image, uintptr_t offset, const char (&bytes)[N]) {
    __try {
        return !memcmp(reinterpret_cast<const void*>(image + offset), bytes, N - 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

bool validText(const char* text, size_t n) noexcept {
    if (!text || !n || n > 64) return false;
    wchar_t chars[64];
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, static_cast<int>(n), chars, 64);
    bool visible = false;
    for (int i = 0; i < count; ++i) {
        wchar_t c = chars[i];
        if (c < 32 || (c >= 127 && c <= 159) || c == '~' || c == '"' || c == 0x2028 || c == 0x2029) return false;
        if (c != ' ') visible = true;
    }
    return visible;
}

namespace {
// No Lua calls under the game's lock. Apply copies the text even when the game queues the update.
const char* submit(int handle, const char* text) {
    using Lock = void (*)(void*);
    using Lookup = void* (*)(int);
    using Make = void* (*)(void*, const char*, bool);
    using Apply = void (*)(void*, const void*);
    using Free = void (*)(void*);
    alignas(16) unsigned char label[16] = {};
    void* guard = reinterpret_cast<void*>(base + kGuard);
    const char* error = "blip_missing";
    __try {
        reinterpret_cast<Lock>(base + kLock)(guard);
        __try {
            void* blip = reinterpret_cast<Lookup>(base + kLookup)(handle);
            if (blip && *reinterpret_cast<const int*>(static_cast<unsigned char*>(blip) + 0x140) == handle) {
                reinterpret_cast<Make>(base + kMake)(label, text, true);
                __try {
                    reinterpret_cast<Apply>(base + kApply)(blip, label);
                    error = nullptr;
                } __finally {
                    reinterpret_cast<Free>(base + kFree)(label);
                }
            }
        } __finally {
            reinterpret_cast<Lock>(base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        base = 0;
        return "game_fault";
    }
    return error;
}
}  // namespace

const char* init(uintptr_t image, uint32_t build) {
    base = 0;
    if (!image || build != kBuild) return "unsupported game build";
    if (!matches(image, kLock,   "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28")) return "lock at 0x4B40";
    if (!matches(image, kUnlock, "\x48\x8B\x01\xFF\x49\x10\x75\x2A\x49\xB8")) return "unlock at 0x4D9DAB0";
    if (!matches(image, kLookup, "\x56\x48\x83\xEC\x20\x89\xCE\xE8\x64\x44\x98\x03")) return "lookup at 0x15446D0";
    if (!matches(image, kMake,   "\x41\x56\x56\x57\x53\x48\x83\xEC\x28\x48\x89\xD6")) return "make at 0x375E010";
    if (!matches(image, kApply,  "\x56\x57\x53\x48\x83\xEC\x20\x8A\x81\x4B\x01\x00")) return "apply at 0xC1B770";
    if (!matches(image, kFree,   "\x56\x48\x83\xEC\x20\x31\xD2\x48\x89\xCE")) return "free at 0xC1B950";
    if (!matches(image, 0x44BC69F, "\x48\x8D\x3D\x3A\x7E\x61\x06")) return "lock reference at 0x44BC69F";
    if (!matches(image, 0x2A58495, "\x89\x8E\x40\x01\x00\x00")) return "handle field at 0x2A58495";
    base = image;
    return nullptr;
}

const char* set(int handle, const char* text, size_t length) {
    if (handle <= 0) return "invalid_handle";
    if (!validText(text, length)) return "invalid_text";
    if (!base) return "unsupported";
    // A Lua string is terminated, but use an owned, bounded buffer across the game calls.
    char name[65] = {};
    memcpy(name, text, length);
    return submit(handle, name);
}
}  // namespace native_blip_names
