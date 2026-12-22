#pragma once
#include <cstdint>
#include <string_view>

namespace map_tooltip {
using Log = void (*)(const char*);
const char* init(uintptr_t image, uint32_t build, Log log) noexcept;
// Only called for blips owned by this resource. The empty string clears the second line.
const char* set(int handle, std::string_view text, std::string_view icon) noexcept;
void forget(int handle) noexcept;
} // namespace map_tooltip
