#pragma once

#include <cstddef>
#include <cstdint>

namespace native_blip_names {
bool validText(const char* text, size_t n) noexcept;
// Both calls run on the game script thread. An unrecognised game leaves the API unavailable.
// Returns null on success, otherwise a diagnostic for the client log.
const char* init(uintptr_t base, uint32_t build);
// A null result means the game took the label. It can apply it later, when the blip is ready.
const char* set(int handle, const char* text, size_t length);
}  // namespace native_blip_names
