// block_slowmo (vimp.ini, default 1; server: vimp_block_slowmo): no slow motion in a game with others. Players saw it
// come on with Shift in 0.3.3-beta.7; time slowed for one player only puts that player out of step with everyone.
//
// Found in the game's code (offline, game_scarlett_master.exe 1.0.2.1):
// - The world's speed is the smallest of seven time scales (floats at game+0x6DD88F0, game+0x6DD88F4 being the
//   script's, SET_TIME_SCALE's). The function at game+0x3E957B0 (SET_TIME_SCALE's) stores the script's and writes the
//   smallest of all seven to game+0x6DF5B80.
// - The special ability (the slow motion of GTA V's Michael and Trevor; Caps Lock on PC): IS_SPECIAL_ABILITY_ACTIVE
//   (ped, slot) reads bit 1 of the ability's flags (+0xA9; bit 0 is "enabled"), abilities at +0x70 + slot * 8 of the
//   ped's player info. The native named _SPECIAL_ABILITY_SET_DISABLED (0x10FE878A519C8447) does not disable it: it
//   calls the ability's slot 0x80 (game+0x28035E0), which, only if the ability is active at that moment, ends it
//   (clears bit 1, sets its time scale back to 1). Called every 500 ms in 0.3.3-beta.8, the ability ran up to half a
//   second each time: players still saw the slow motion start.
//
// What it does, on foot and in a vehicle:
// - every frame, the ability's buttons are disabled: INPUT_SPECIAL_ABILITY, _PC and _SECONDARY (the joaat of V's names,
//   as INPUT_SPRINT answers in this build; a name this build does not have does nothing);
// - every frame, an ability slot (0 and 1) that is active is ended at once;
// - every frame, if the world's speed is under 0.95 (read only after the function's bytes are checked; any other build
//   and nothing is read or written), the scales under 1 are set back to 1 and SET_TIME_SCALE(1) works it out again.
// The log ("slowmo:") says which ability slots there were, each slow motion seen, which scale it came from and which
// keys were down then, and, the first 10 times Caps Lock goes down, which of the ability's buttons the game read.
#pragma once

namespace slowmo {

constexpr uint32_t kScales = 0x6DD88F0;  // seven floats
constexpr uint32_t kFinal = 0x6DF5B80;   // the world's speed
constexpr uint32_t kSetScale = 0x3E957B0;
constexpr uint8_t kSetScaleBytes[16] = {0x48, 0x83, 0xEC, 0x18, 0xC5, 0xF8, 0x29, 0x34, 0x24,
                                        0x80, 0x3D, 0xB8, 0x2A, 0xA6, 0x05, 0x00};

constexpr int kButtonCount = 3;

struct State {
    int mem = 0;  // 0 not looked at, 1 the bytes match, -1 another build
    float* scales = nullptr;
    float* fin = nullptr;
    uint64_t lastAbility = 0;
    bool abilityBroken = false, timeBroken = false, slow = false;
    int lines = 0, slotsSaid = -1;
    uint32_t blocked = 0;
    bool buttonsBroken = false, capsWas = false;
    int capsSaid = 0;
    Hash buttons[kButtonCount] = {};
} g;

bool guardedAbility(Ped me, int slot, bool& enabled, bool& active) {
    __try {
        enabled = PLAYER::IS_SPECIAL_ABILITY_ENABLED(me, slot) != 0;
        active = PLAYER::IS_SPECIAL_ABILITY_ACTIVE(me, slot) != 0;
        if (active) PLAYER::_SPECIAL_ABILITY_SET_DISABLED(me, slot, TRUE);  // ends it (see above)
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The ability's buttons: read (for the log), then disabled for this frame, in the three control groups.
const char* const kButtons[kButtonCount] = {"INPUT_SPECIAL_ABILITY", "INPUT_SPECIAL_ABILITY_PC", "INPUT_SPECIAL_ABILITY_SECONDARY"};
bool guardedButtons(const Hash* h, int& pressed) {
    __try {
        pressed = 0;
        for (int i = 0; i < kButtonCount; ++i) {
            if (PAD::IS_CONTROL_PRESSED(0, h[i])) pressed |= 1 << i;
            for (int group = 0; group < 3; ++group) PAD::DISABLE_CONTROL_ACTION(group, h[i], TRUE);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The keys down now, for a slow motion's log line.
std::string keysDown() {
    struct K { int vk; const char* name; };
    static const K keys[] = {{VK_CAPITAL, "CapsLock"}, {VK_TAB, "Tab"}, {VK_SHIFT, "Shift"}, {VK_CONTROL, "Ctrl"}, {VK_MENU, "Alt"},
                             {'Q', "Q"}, {'E', "E"}, {VK_RBUTTON, "RightMouse"}, {VK_LBUTTON, "LeftMouse"}, {'V', "V"}};
    std::string s;
    for (const K& k : keys)
        if (GetAsyncKeyState(k.vk) & 0x8000) s += (s.empty() ? "" : "+") + std::string(k.name);
    return s.empty() ? "none" : s;
}

bool guardedScales(float out[7], float& fin) {
    __try {
        for (int i = 0; i < 7; ++i) out[i] = g.scales[i];
        fin = *g.fin;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedReset(int mask) {
    __try {
        for (int i = 0; i < 7; ++i)
            if (mask & (1 << i)) g.scales[i] = 1.0f;
        MISC::SET_TIME_SCALE(1.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void say(const char* fmt, ...) {
    if (g.lines >= 60) return;
    char b[300];
    va_list a;
    va_start(a, fmt);
    std::vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    ++g.lines;
    logf("slowmo: %s%s", b, g.lines == 60 ? " (last slowmo line)" : "");
}

void step(Ped me, uint64_t now) {
    if (!ENTITY::DOES_ENTITY_EXIST(me)) return;
    if (!g.mem) {
        auto* base = static_cast<uint8_t*>(getGameBase());
        g.mem = base && std::memcmp(base + kSetScale, kSetScaleBytes, sizeof kSetScaleBytes) == 0 ? 1 : -1;
        if (g.mem == 1) {
            g.scales = reinterpret_cast<float*>(base + kScales);
            g.fin = reinterpret_cast<float*>(base + kFinal);
        }
        say("block_slowmo on: special abilities disabled%s", g.mem == 1 ? ", the world's speed held at 1" : " (another build: the time scales are not read)");
    }
    if (!g.buttonsBroken) {
        if (!g.buttons[0])
            for (int i = 0; i < kButtonCount; ++i) g.buttons[i] = static_cast<Hash>(joaatName(kButtons[i]));
        int pressed = 0;
        if (!guardedButtons(g.buttons, pressed)) {
            g.buttonsBroken = true;
            say("IS_CONTROL_PRESSED / DISABLE_CONTROL_ACTION failed (guarded): the ability's buttons are left alone");
        }
        bool caps = (GetAsyncKeyState(VK_CAPITAL) & 0x8000) != 0;
        if (caps && !g.capsWas && g.capsSaid < 10) {
            ++g.capsSaid;
            say("Caps Lock down: the game read %s%s%s%s (disabled)", pressed ? "" : "none of the ability's buttons",
                (pressed & 1) ? "INPUT_SPECIAL_ABILITY " : "", (pressed & 2) ? "INPUT_SPECIAL_ABILITY_PC " : "",
                (pressed & 4) ? "INPUT_SPECIAL_ABILITY_SECONDARY" : "");
        }
        g.capsWas = caps;
    }
    if (!g.abilityBroken) {
        bool full = now - g.lastAbility >= 500;  // the enabled slots, for the log, twice a second
        if (full) g.lastAbility = now;
        int slots = 0, active = 0;
        for (int s = 0; s < 2; ++s) {
            bool en = false, act = false;
            if (!guardedAbility(me, s, en, act)) {
                g.abilityBroken = true;
                say("the special ability natives failed (guarded), slot %d; left alone from now on", s);
                break;
            }
            if (en) slots |= 1 << s;
            if (act) active |= 1 << s;
        }
        if (full && slots != g.slotsSaid) {
            g.slotsSaid = slots;
            say("ability slots enabled before we disabled them: %d%s", slots, slots ? "" : " (none)");
        }
        if (active) say("ability active (slots %d): ended this frame; keys down: %s", active, keysDown().c_str());
    }
    if (g.mem != 1 || g.timeBroken) return;
    float sc[7], fin = 1.0f;
    if (!guardedScales(sc, fin)) {
        g.timeBroken = true;
        say("the time scales could not be read; left alone from now on");
        return;
    }
    bool slow = fin < 0.95f;
    if (!slow) {
        if (g.slow) say("speed back to %.2f", fin);
        g.slow = false;
        return;
    }
    int mask = 0;
    for (int i = 0; i < 7; ++i)
        if (sc[i] < 0.999f) mask |= 1 << i;
    if (!g.slow) {
        ++g.blocked;
        say("the world slowed to %.2f (scales %.2f %.2f %.2f %.2f %.2f %.2f %.2f): set back to 1 (%u so far); keys down: %s", fin,
            sc[0], sc[1], sc[2], sc[3], sc[4], sc[5], sc[6], g.blocked, keysDown().c_str());
    }
    g.slow = true;
    if (!guardedReset(mask)) {
        g.timeBroken = true;
        say("setting the time scales back failed; left alone from now on");
    }
}

}  // namespace slowmo
