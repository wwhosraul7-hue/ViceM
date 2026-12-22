#include "gamehud.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

using namespace gamehud;

static uint8_t g_block[kSettingsSize];

static void playerDefaults() {
    std::memset(g_block, 0, sizeof g_block);
    for (const Setting& s : kSettings) g_block[s.at] = s.off == 0 ? 1 : 0;
    g_block[0x330] = 1;
    g_block[0x414] = 2;
}

static bool allOff(uint8_t packsOff) {
    for (const Setting& s : kSettings)
        if ((packsOff & bit(s.pack)) && g_block[s.at] != s.off) return false;
    return true;
}

int main() {
    {
        bool unique = true, inside = true, valid = true;
        for (size_t i = 0; i < kCount; ++i) {
            if (kSettings[i].at >= kSettingsSize) inside = false;
            if (kSettings[i].off > kMaxValue) valid = false;
            for (size_t j = i + 1; j < kCount; ++j)
                if (kSettings[i].at == kSettings[j].at) unique = false;
        }
        check(unique, "each setting is in the table once");
        check(inside, "each setting is inside the settings block");
        check(valid, "each off value is one the settings have");
        bool everyPack = true;
        for (int p = 0; p < kPackCount; ++p)
            if (!countOff(static_cast<uint8_t>(1u << p))) everyPack = false;
        check(everyPack, "every pack has settings");
        size_t sum = 0;
        for (int p = 0; p < kPackCount; ++p) sum += countOff(static_cast<uint8_t>(1u << p));
        check(sum == kCount && countOff(0x1F) == kCount, "every setting is in exactly one pack");
        bool names = true;
        for (int p = 0; p < kPackCount; ++p)
            if (std::string(kPackConvar[p]).rfind("vimp_game_", 0) != 0) names = false;
        check(names, "every pack has a vimp_game_ convar");
    }
    {
        playerDefaults();
        Hold h;
        uint8_t copy[kSettingsSize];
        std::memcpy(copy, g_block, sizeof copy);
        check(h.apply(g_block, 0) && !h.any() && std::memcmp(copy, g_block, sizeof copy) == 0, "nothing off: nothing written");
        const uint8_t nav = bit(Pack::Navigation);
        check(h.apply(g_block, nav) && allOff(nav) && g_block[0x330] == 2, "navigation off: the minimap and the others read off");
        check(g_block[0x318] == 1 && g_block[0x3F1] == 1 && g_block[0x414] == 2, "the other packs and settings are left as the player has them");
        g_block[0x330] = 0;
        check(h.apply(g_block, nav) && g_block[0x330] == 2, "changed by the player while held: off again");
        check(h.apply(g_block, 0) && !h.any() && std::memcmp(copy, g_block, sizeof copy) == 0, "on again: the player's own settings come back");
    }
    {
        playerDefaults();
        Hold h;
        uint8_t copy[kSettingsSize];
        std::memcpy(copy, g_block, sizeof copy);
        const uint8_t four = bit(Pack::Hud) | bit(Pack::Navigation) | bit(Pack::Notifications) | bit(Pack::Progress);
        check(h.apply(g_block, four) && allOff(four), "four packs off");
        check(g_block[0x3F1] == 1 && g_block[0x3F0] == 1, "controls stay on");
        check(h.apply(g_block, bit(Pack::Hud)) && allOff(bit(Pack::Hud)) && g_block[0x330] == 1 && g_block[0x374] == 1,
              "only the hud left off: the others come back");
        check(h.apply(g_block, 0) && std::memcmp(copy, g_block, sizeof copy) == 0, "all on: as before");
    }
    {
        playerDefaults();
        g_block[0x334] = 2;
        Hold h;
        check(h.apply(g_block, bit(Pack::Navigation)) && g_block[0x334] == 2, "a setting the player already had off");
        check(h.apply(g_block, 0) && g_block[0x334] == 2, "stays off afterwards");
    }
    {
        playerDefaults();
        g_block[0x3D9] = 7;
        Hold h;
        uint8_t copy[kSettingsSize];
        std::memcpy(copy, g_block, sizeof copy);
        check(!h.apply(g_block, 0x1F) && !h.any() && std::memcmp(copy, g_block, sizeof copy) == 0,
              "a value the settings never have: nothing is written");
    }
    std::printf(g_fail ? "gamehud_test: %d failed\n" : "gamehud_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
