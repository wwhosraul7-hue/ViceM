#pragma once

#include <cstdint>
#include <vector>

// The game owns all UI objects. Only pass handles and text keys across callbacks.
namespace map_heap {
struct Tab {
    uint32_t label;
    uint64_t picture;
    bool marked = false;
    uint32_t iconColor = UINT32_MAX, highlightColor = UINT32_MAX;
};
struct Visible {
    uint32_t id;      // Stable title row ID, independent of the visible position.
    uint32_t label;
    int custom;      // Index in the supplied tabs or -1 for a native tab.
};
enum class Kind { Marker, Group, Heading, Section };
struct Row { Kind kind; uint32_t value; uint32_t symbol = 0; };

// Null on success. A different game build leaves all writes disabled.
using FaultHandler = void (*)(const char*) noexcept;
const char* init(uintptr_t image, uint32_t build, FaultHandler onFault) noexcept;
bool onRegister(void* cell) noexcept;    // After register_object.
void onUnregister(void* cell) noexcept;   // Before unregister_object.
void onType(void* cell) noexcept;         // Before register_type overwrites the argument.
unsigned observe() noexcept;
bool refresh() noexcept;
bool active() noexcept;
bool owner() noexcept;
bool install(const std::vector<Tab>& tabs, const std::vector<uint32_t>& hidden,
             std::vector<Visible>& visible) noexcept;
// False means the translated index was unsafe. Never forward it unconditionally.
bool deliver(uint32_t requiredCount, void (*original)(const uint32_t*, const uint32_t*),
             const uint32_t* listener, const uint32_t* event) noexcept;
bool show(uint32_t category, uint32_t heading, const std::vector<Row>& rows,
          uint32_t focus, bool moved) noexcept;
bool restore() noexcept; // Return just the marker list to the game.
// True if the game replaced the custom strip and it needs refreshing.
bool realize(uintptr_t delegate, uint32_t first, uint32_t end) noexcept;
const char* error() noexcept;
} // namespace map_heap
