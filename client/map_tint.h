#pragma once
#include "map_heap.h"
#include <cstddef>

namespace map_tint {
const char* init(uintptr_t image, uint32_t build, void (*log)(const char*)) noexcept;
bool available() noexcept;
void open(std::size_t stock, const std::vector<map_heap::Tab>& tabs);
void close() noexcept;
} // namespace map_tint
