// Native pause-map hooks for game build 1.0.2.1. Use the same guarded patcher as vimp_stream
// (VISE, MIT, third_party/vise_vfs/LICENSE). No script can supply a code address or patch bytes.
#include "map_hooks.h"
#include "third_party/vise_vfs/hook_memory.hpp"

#include <cstring>
#include <cstdio>

namespace map_hooks {
namespace {
namespace mem = vise::core::hook_memory;
using namespace std::string_view_literals;
constexpr uintptr_t kImageSize = 0x0B06D000;

bool validImage(uintptr_t image, uint32_t build) noexcept {
    return image && build == 1794606036u && image <= UINTPTR_MAX - kImageSize;
}

const char* at(uintptr_t rva, const char* error) noexcept {
    if (!error) return nullptr;
    static thread_local char message[160];
    std::snprintf(message, sizeof message, "map hook at 0x%X: %s", unsigned(rva), error);
    return message;
}

// Only complete instructions, stopping before any branch or RIP-relative read. Source and
// byte checks in docs/ENGINE-ADDRESSES.md. This is deliberately not a general x64 relocator.
std::string_view prefix(uintptr_t rva) noexcept {
    switch (rva) {
    case 0x44CCEE0:  // Register source
    case 0x44CE460:  // Unregister source
    case 0x44CD140:  // Register type
        return "\x56\x48\x83\xEC\x30\x83\x79\x10\x00\x48\x89\xCE"sv;
    case 0x22AD500:  // Evaluate a map filter node
        return "\x41\x56\x56\x57\x53\x48\x83\xEC\x28"sv;
    case 0x591A70:  // UI colour with style modifiers and opacity applied
        return "\x56\x57\x48\x83\xEC\x38\x48\x89\xD6\x48\x89\xCF"sv;
    case 0x37580D0:  // Text lookup
        return "\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x55\x53\x48\x83\xEC\x78"sv;
    default:
        return {};
    }
}

bool matches(const uint8_t* site, std::span<const uint8_t> bytes) noexcept {
    __try {
        return std::memcmp(site, bytes.data(), bytes.size()) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The patcher rechecks the full signature under thread suspension and publishes the original
// before making the redirect live. Keep the stub mapped even on a committed flush warning.
const char* install(uintptr_t address, std::span<const uint8_t> expected, void* handler,
                    std::atomic<void*>& original, void* callee) noexcept {
    if (!handler || original.load()) return "invalid or already installed map hook";
    auto* site = reinterpret_cast<uint8_t*>(address);
    if (!matches(site, expected)) return "unexpected map instruction";

    mem::ExecutableBlock block(address);
    if (!block.data()) return "no room near map code";
    auto* stub = block.data();
    mem::write_abs_jmp64(stub, reinterpret_cast<uintptr_t>(handler));
    if (!callee) {
        auto* resume = stub + 16;
        std::memcpy(resume, expected.data(), expected.size());
        mem::write_abs_jmp64(resume + expected.size(), address + expected.size());
        callee = resume;
    }
    if (!block.make_executable()) return "map stub unavailable";

    // At a call site leave the E8 in place, even when its four-byte operand spans two words.
    uint8_t jump[5]{0xE9};
    int32_t delta = 0;
    if (!mem::rel32(address + sizeof jump, reinterpret_cast<uintptr_t>(stub), delta))
        return "map stub out of range";
    std::memcpy(jump + 1, &delta, sizeof delta);
    const size_t offset = expected.front() == 0xE8 ? 1 : 0;
    auto result = mem::patch_code(site, expected, offset, std::span(jump).subspan(offset),
                                  &original, callee);
    if (result.committed) block.retain();
    return result.error;
}
}  // namespace

const char* redirect(uintptr_t image, uint32_t build, uintptr_t callRva, uintptr_t targetRva,
                     void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    if (!callRva || callRva > kImageSize - 5 || !targetRva || targetRva >= kImageSize)
        return "invalid map call";
    uint8_t call[5]{0xE8};
    int32_t delta = 0;
    if (!mem::rel32(image + callRva + sizeof call, image + targetRva, delta)) return "invalid map call";
    std::memcpy(call + 1, &delta, sizeof delta);
    return at(callRva, install(image + callRva, call, handler, original, reinterpret_cast<void*>(image + targetRva)));
}

const char* detour(uintptr_t image, uint32_t build, uintptr_t rva, std::string_view verifiedPrefix,
                   void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    const auto bytes = prefix(rva);
    if (bytes.empty() || bytes != verifiedPrefix) return "unsupported map function";
    return at(rva, install(image + rva, {reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()},
                           handler, original, nullptr));
}
}  // namespace map_hooks
