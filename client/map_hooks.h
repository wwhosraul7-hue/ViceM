#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace map_hooks {
// Install once from the script thread. The handler and its atomic must live for the process.
// nullptr means success. On a post-install warning the original is still published and callable.
const char* redirect(uintptr_t image, uint32_t build, uintptr_t callRva, uintptr_t expectedTargetRva,
                     void* handler, std::atomic<void*>& original) noexcept;

// Only the audited, position-independent map prologues. Pass raw bytes with an explicit length.
const char* detour(uintptr_t image, uint32_t build, uintptr_t rva, std::string_view verifiedPrefix,
                   void* handler, std::atomic<void*>& original) noexcept;
}  // namespace map_hooks
