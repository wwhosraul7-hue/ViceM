#pragma once

#include <cstdint>
#include <string_view>

namespace map_categories {
using Log = void (*)(const char*);
using Owner = const void*;
enum class Action { Tab, Group, Heading, Assign, Visibility, Remove, Icon, Highlight, IconColor, HighlightColor };
inline constexpr uint32_t kDefaultColor = 0xFFFFFFFFu; // Outside the 24-bit RGB range.
struct Request {
    Action action;
    Owner owner;
    std::string_view id{}, parent{}, text{};
    uint32_t icon = 0;
    int handle = 0;
    bool visible = true;
    bool marked = false;
    uint32_t iconColor = kDefaultColor;
    uint32_t highlightColor = kDefaultColor;
};

const char* init(uintptr_t image, uint32_t build, Log log) noexcept;
const char* edit(const Request& request) noexcept;
void forget(Owner owner, int handle) noexcept;
void release(Owner owner) noexcept;
} // namespace map_categories
