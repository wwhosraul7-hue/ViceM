#pragma once

#include <cstdint>
#include <string_view>

namespace map_text {
// Script thread. nullptr means ready. Title lookups can run concurrently on other threads.
const char* init(uintptr_t image, uint32_t build) noexcept;

// A process-lifetime map label, or 0 on invalid input, unsupported build or a full registry.
uint32_t add(std::string_view text) noexcept;
}  // namespace map_text
