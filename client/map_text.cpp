// Map headings store text keys, unlike a blip's literal name. Game ABI and collision checks
// based on letilav0/VISE core/src/game_ui.cpp (8a00dc7, MIT, third_party/vise_vfs/LICENSE).
#include "map_text.h"
#include "map_hooks.h"

#include <windows.h>
#include <cstring>

namespace map_text {
namespace {
using namespace std::string_view_literals;
constexpr uintptr_t kLookup = 0x37580D0, kExists = 0x1CD5270;
constexpr uint64_t kAnyTable = 0xFFFFFFFEA5B67FD4ull;
constexpr uint32_t kFirst = 0x564D0000u;  // Local keys, checked against game text before use.
constexpr uint32_t kCapacity = 1024, kMaxBytes = 128;
using Lookup = void* (*)(void*, uint32_t, uint8_t, void*);
using Exists = bool (*)(uint32_t);
using Method = bool (*)(void*, int, void*);
struct Entry {
    const Method* methods;
    const char* text;
};
struct Slot {
    Entry entry;
    char bytes[kMaxBytes + 1];
};
static_assert(sizeof(Entry) == 16);
Slot labels[kCapacity]{};
std::atomic<uint32_t> published{0};
std::atomic<void*> original{nullptr};
Exists exists = nullptr;  // Script thread only.

bool readText(void* self, int, void* record) noexcept {
    if (!self || !record) return false;
    __try {
        const char* value = static_cast<Entry*>(self)->text;
        std::memcpy(static_cast<uint8_t*>(record) + 0x18, &value, sizeof value);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool unused(void*, int, void*) noexcept { return false; }
const Method methods[]{unused, readText, unused, unused, unused, unused};

// This also runs on UI threads. Only read immutable slots already published by the script.
void* lookup(void* table, uint32_t key, uint8_t exact, void* found) noexcept {
    const uint32_t i = key - kFirst;
    if (i < kCapacity && i < published.load(std::memory_order_acquire) && labels[i].entry.text) {
        __try {
            if (table) std::memcpy(table, &kAnyTable, sizeof kAnyTable);
            if (found) std::memcpy(found, &kAnyTable, sizeof kAnyTable);
            return &labels[i].entry;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }
    auto next = reinterpret_cast<Lookup>(original.load(std::memory_order_acquire));
    return next ? next(table, key, exact, found) : nullptr;
}

bool valid(std::string_view text) noexcept {
    if (text.empty() || text.size() > kMaxBytes) return false;
    wchar_t chars[kMaxBytes];
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                static_cast<int>(text.size()), chars, kMaxBytes);
    bool visible = false;
    for (int i = 0; i < n; ++i) {
        wchar_t c = chars[i];
        if (c < 32 || (c >= 127 && c <= 159) || c == '~' || c == '"' || c == 0x2028 || c == 0x2029)
            return false;
        if (c != ' ') visible = true;
    }
    return visible;
}
}  // namespace

const char* init(uintptr_t image, uint32_t build) noexcept {
    if (!image || build != 1794606036u || image > UINTPTR_MAX - kLookup) return "unsupported game build";
    if (original.load()) return exists == reinterpret_cast<Exists>(image + kExists) ? nullptr : "text disabled";
    // The title takes its text lock here. Skip the two relative displacements.
    auto* entry = reinterpret_cast<const uint8_t*>(image + kExists);
    __try {
        if (std::memcmp(entry, "\x56\x57\x53\x48\x83\xEC\x30\x48\x8D\x3D", 10) ||
            std::memcmp(entry + 14, "\x89\xCE\x48\x89\xF9\xE8", 6))
            return "text exists at 0x1CD5270";
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "text check unavailable at 0x1CD5270";
    }
    auto prefix = "\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x55\x53\x48\x83\xEC\x78"sv;
    if (auto* error = map_hooks::detour(image, build, kLookup, prefix, reinterpret_cast<void*>(&lookup), original))
        return error;
    exists = reinterpret_cast<Exists>(image + kExists);
    return nullptr;
}

uint32_t add(std::string_view text) noexcept {
    if (!exists || !valid(text)) return 0;
    uint32_t i = published.load(std::memory_order_relaxed);
    for (uint32_t old = 0; old < i; ++old)
        if (labels[old].entry.text && text == labels[old].bytes) return kFirst + old;

    // A cached game reference can outlive a resource or an open map. Never reuse an entry.
    __try {
        while (i < kCapacity && exists(kFirst + i)) ++i;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        exists = nullptr;
        return 0;
    }
    if (i == kCapacity) {
        published.store(i, std::memory_order_release);
        return 0;
    }
    auto& slot = labels[i];
    std::memcpy(slot.bytes, text.data(), text.size());
    slot.bytes[text.size()] = '\0';
    slot.entry = {methods, slot.bytes};
    published.store(i + 1, std::memory_order_release);
    return kFirst + i;
}
}  // namespace map_text
