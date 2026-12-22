#pragma once

#include <cstddef>
#include <cstdint>

namespace gamehud {

enum class Pack : uint8_t { Hud, Navigation, Notifications, Progress, Controls };
constexpr int kPackCount = 5;
constexpr const char* kPackConvar[kPackCount] = {
    "vimp_game_hud", "vimp_game_navigation", "vimp_game_notifications", "vimp_game_progress", "vimp_game_controls",
};

constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kProfileHolder = 0x0AAD3CE0;
constexpr uintptr_t kSettingsGetter = 0x05073A10;
constexpr size_t kGetterSlot = 9;
constexpr uintptr_t kSettingsAt = 0x848;
constexpr size_t kSettingsSize = 0x800;
constexpr uint8_t kMaxValue = 3;

struct Setting {
    uint16_t at;
    uint8_t off;
    Pack pack;
};
constexpr Setting kSettings[] = {
    {0x318, 0, Pack::Hud},            // Player & vehicle status: player vitals
    {0x319, 0, Pack::Hud},            // Player & vehicle status: wanted stars
    {0x31A, 0, Pack::Hud},            // Player & vehicle status: alert indicators
    {0x31B, 0, Pack::Hud},            // Player & vehicle status: money
    {0x31C, 0, Pack::Hud},            // Player & vehicle status: vehicle name and state
    {0x36C, 0, Pack::Hud},            // Combat: weapon preview
    {0x36D, 0, Pack::Hud},            // Combat: ammo
    {0x36E, 0, Pack::Hud},            // Combat: threat indicators
    {0x36F, 0, Pack::Hud},            // Combat: damage zone highlights
    {0x330, 2, Pack::Navigation},     // Navigation: minimap
    {0x334, 2, Pack::Navigation},     // Navigation: compass
    {0x340, 2, Pack::Navigation},     // Navigation: GPS direction indicators
    {0x348, 1, Pack::Navigation},     // Navigation: in-world markers
    {0x3F4, 2, Pack::Navigation},     // Navigation: door indicators
    {0x3FC, 0, Pack::Navigation},     // Navigation: interaction indicators
    {0x371, 0, Pack::Notifications},  // HUD notifications: area discovery
    {0x372, 0, Pack::Notifications},  // HUD notifications: area name
    {0x373, 0, Pack::Notifications},  // HUD notifications: street names
    {0x374, 0, Pack::Notifications},  // HUD notifications: news feed
    {0x375, 0, Pack::Notifications},  // HUD notifications: criminal profile
    {0x376, 0, Pack::Notifications},  // HUD notifications: relationship
    {0x377, 0, Pack::Notifications},  // HUD notifications: help messages
    {0x378, 0, Pack::Notifications},  // HUD notifications: tips and reminders
    {0x379, 0, Pack::Notifications},  // HUD notifications: objective
    {0x37A, 0, Pack::Notifications},  // HUD notifications: mission updates
    {0x37B, 0, Pack::Notifications},  // HUD notifications: phone notifications
    {0x37C, 0, Pack::Progress},       // Progression notifications, with all of its sub-options
    {0x3D8, 0, Pack::Progress},       // Activities: mini scoreboard
    {0x3D9, 0, Pack::Progress},       // Activities: center messages
    {0x3DA, 0, Pack::Progress},       // Activities: timer and activity stats
    {0x3F1, 0, Pack::Controls},       // Controls: in-game controls
    {0x3F0, 0, Pack::Controls},       // Controls: mini-game interface
    {0x3F2, 0, Pack::Controls},       // Controls: bottom-right interactions
    {0x3FD, 0, Pack::Controls},       // Controls: persistent controls
};
constexpr size_t kCount = sizeof(kSettings) / sizeof(kSettings[0]);

constexpr uint8_t bit(Pack p) { return static_cast<uint8_t>(1u << static_cast<int>(p)); }

inline size_t countOff(uint8_t packsOff) {
    size_t n = 0;
    for (const Setting& s : kSettings)
        if (packsOff & bit(s.pack)) ++n;
    return n;
}

struct Hold {
    bool held[kCount] = {};
    uint8_t before[kCount] = {};

    bool any() const {
        for (bool h : held)
            if (h) return true;
        return false;
    }

    bool apply(uint8_t* settings, uint8_t packsOff) {
        for (const Setting& s : kSettings)
            if (settings[s.at] > kMaxValue) return false;
        for (size_t i = 0; i < kCount; ++i) {
            uint8_t& v = settings[kSettings[i].at];
            if (packsOff & bit(kSettings[i].pack)) {
                if (!held[i]) {
                    before[i] = v;
                    held[i] = true;
                }
                if (v != kSettings[i].off) v = kSettings[i].off;
            } else if (held[i]) {
                v = before[i];
                held[i] = false;
            }
        }
        return true;
    }
};

}
