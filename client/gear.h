// What a player carries and does with their hands, between games, with no game (gear_test.exe checks it); the game
// side is gearsync.h. Three parts, each behind its own switch in vimp.ini, on by default (=0 turns it off):
//
// - loadout_sync: every weapon a player carries, not only the one in hand. Their game reads the weapons in their
//   inventory every 2 s and sends them in a LOADOUT node when the set changes; a copy is given the ones it lacks
//   (none put in its hand: the hand stays the WEAPON node's) and, with body_weapons=1, the places on the body a
//   carried weapon sits are shown (_SET_PED_WEAPON_ATTACH_POINT_VISIBILITY), so a rifle on the back is seen.
// - gadget_sync: what a player does with a gadget in hand. Binoculars at the eyes go as aiming (the WEAPON node's
//   flag and aim point), so the copy raises them as it raises a gun; a lit flashlight and the fishing rod's item
//   interaction stage go in a GADGET node, and the copy's flashlight is lit, its rod's stage set while it runs one.
//   The gadget itself is already given to the copy by weaponsync.h (with no ammo, as the game's scripts give them).
// - point_sync: point_key (B) held on foot and the character points where the camera looks, with the game's own
//   pointing gesture, upper body only (the legs keep walking), the arm turned at the spot; the others see it through
//   a POINT node.
//
// The nodes (docs/PROTOCOL.md), on a player, from its owner; the server keeps and passes them as any node, and an
// older client ignores them, so nothing needs a handshake:
//   14 LOADOUT: u8 format (1), u8 n (0..48), u16 0, then n x u32 item hash (sorted, no repeats)
//   15 GADGET:  u32 the item in hand, u8 flags (bit 0 flashlight lit), u32 item interaction state (0: none)
//   16 POINT:   u8 1 pointing / 0 not, then while pointing f32 x, y, z (where)
//
// Ported from vimp (gecko-vimp), https://github.com/Geckomacabre/vimp, commit c4a47fe, GPL-3.0-or-later, Copyright (c)
// the vimp contributors: the loadout as a sorted set sent on change and given once per loadout and copy
// (crates/vimp-client/src/loadout.rs: `canonical`, `LoadoutSender`, `RemoteLoadout`); the body attach points the game's
// scripts show (`BODY_POINTS` in crates/vimp-asi/src/game.rs); gadget use (crates/vimp-asi/src/gadget_use.rs: the
// natives, `Copy`'s light and item state, their tests) and the gadgets' item hashes (crates/vimp-asi/src/gadget.rs); the
// pointing gesture (crates/vimp-asi/src/game.rs: `point_params`, `point_clip`, the blends and the hold phase, its tests).
// Changed: written in C++ for VI:MP's client; the loadout is read from the ped's own inventory (weaponsync.h) instead of
// asking HAS_PED_GOT_WEAPON for a fixed list, given with the inventory's own add instead of larp's give wrapper, and
// capped at 48 to fit one node; the three go as nodes on the player, not in a pose; binoculars raised go as aiming in
// the WEAPON node; no prop stands in for a gadget the game will not give.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gear {

constexpr uint8_t NODE_LOADOUT = 21, NODE_GADGET = 22, NODE_POINT = 23;

// ---- loadout ------------------------------------------------------------------------------------------------------
constexpr size_t kMaxLoadout = 48;          // (200 - 4) / 4, one node
constexpr uint64_t kLoadoutReadMs = 2000;   // how often our weapons are read
constexpr uint64_t kGiveEveryMs = 200;      // one weapon given to a copy at most this often
constexpr int kGiveTries = 3;               // a weapon the copy still lacks is given at most this many times
constexpr uint64_t kBodyAfterMs = 1500;     // the body attach points are shown this long after the last give

// The attach points the game's scripts show on the story characters after a scene (0, 2, 3, 9, 10) and on armed
// guards (7, 8, 9, 10): 0 is the hand, the others places on the body (gecko-vimp's BODY_POINTS).
constexpr int kBodyPoints[7] = {0, 2, 3, 7, 8, 9, 10};
// body_points_all=1 (default): every attach point this build has (the exe checks point < 18: 0x12), not only those 7.
constexpr int kAttachPoints = 18;

// What is compared and sent: sorted, no repeats, no zero, at most kMaxLoadout.
inline std::vector<uint32_t> canonical(std::vector<uint32_t> v) {
    v.erase(std::remove(v.begin(), v.end(), 0u), v.end());
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    if (v.size() > kMaxLoadout) v.resize(kMaxLoadout);
    return v;
}

inline std::vector<uint8_t> writeLoadout(const std::vector<uint32_t>& weapons) {
    std::vector<uint32_t> w = canonical(weapons);
    std::vector<uint8_t> d(4 + w.size() * 4, 0);
    d[0] = 1;
    d[1] = static_cast<uint8_t>(w.size());
    if (!w.empty()) std::memcpy(d.data() + 4, w.data(), w.size() * 4);
    return d;
}

inline bool readLoadout(const std::vector<uint8_t>& d, std::vector<uint32_t>& out) {
    if (d.size() < 4 || d[0] != 1) return false;
    size_t n = d[1];
    if (n > kMaxLoadout || d.size() < 4 + n * 4) return false;
    std::vector<uint32_t> w(n);
    if (n) std::memcpy(w.data(), d.data() + 4, n * 4);
    out = canonical(w);
    return true;
}

// Our side: the set last sent, and when to read again.
struct Sender {
    bool sent = false;
    std::vector<uint32_t> last;
    uint64_t next = 0;
    bool due(uint64_t now) const { return now >= next; }
    // A read (nullptr: unreadable, nothing sent). true: send `w` now (it is another set, or the first).
    bool read(uint64_t now, const std::vector<uint32_t>* w) {
        next = now + kLoadoutReadMs;
        if (!w) return false;
        std::vector<uint32_t> c = canonical(*w);
        if (sent && c == last) return false;
        last = c;
        sent = true;
        return true;
    }
    void reset() { *this = Sender{}; }
};

// A copy's side: the loadout its player sent, what this copy was given of it, and what is left to do.
struct Stow {
    std::vector<uint32_t> want;     // the player's loadout
    uint32_t gen = 0;               // counts the loadouts that came (0: none yet)
    uint32_t doneGen = 0;           // the loadout this copy was given (0: none)
    uint64_t copy = 0;              // which copy (the caller's id for its ped; another one starts over)
    std::vector<int> tries;         // per weapon of `want`, gives so far
    uint64_t nextGive = 0, lastGive = 0;
    bool bodyShown = false;

    // A loadout came. true: it is another one (the copy is given what it lacks).
    bool set(const std::vector<uint32_t>& w) {
        std::vector<uint32_t> c = canonical(w);
        if (gen && c == want) return false;
        want = c;
        ++gen;
        tries.assign(want.size(), 0);
        bodyShown = false;
        return true;
    }

    // The copy is `id` now: a new one starts the giving over.
    void copyIs(uint64_t id) {
        if (id == copy) return;
        copy = id;
        doneGen = 0;
        tries.assign(want.size(), 0);
        bodyShown = false;
        lastGive = 0;
    }

    enum Act : uint8_t { NONE, GIVE, BODY, DONE };

    // One look. `has(i)`: whether the copy has want[i]. GIVE: give want[*which] now; BODY: show the body points now;
    // DONE: this loadout is done for this copy (nothing more until another one or another copy).
    template <typename Has> Act step(uint64_t now, Has has, size_t* which) {
        if (!gen || doneGen == gen) return NONE;
        if (now < nextGive) return NONE;
        for (size_t i = 0; i < want.size(); ++i) {
            if (tries[i] >= kGiveTries || has(i)) continue;
            ++tries[i];
            nextGive = now + kGiveEveryMs;
            lastGive = now;
            *which = i;
            return GIVE;
        }
        // Nothing left to give (or given up): the body once the last give has settled, then done.
        if (!bodyShown) {
            if (lastGive && now - lastGive < kBodyAfterMs) return NONE;
            bodyShown = true;
            return BODY;
        }
        doneGen = gen;
        return DONE;
    }

    // How many of `want` were given up on (tried kGiveTries times).
    int failed() const {
        int n = 0;
        for (int t : tries) n += t >= kGiveTries;
        return n;
    }
};

// ---- gadgets --------------------------------------------------------------------------------------------------------
// The gadgets' item hashes (joaat of their WEAPONSPEC_* names, as the WEAPON node has them).
constexpr uint32_t kRod = 0xCCCA787Du;         // weaponspec_sports_fishingrod_default
constexpr uint32_t kBinoculars = 0xA120AF7Bu;  // weaponspec_tool_binoculars_hightech
constexpr uint32_t kFlashlight = 0xEBA4BBDEu;  // weaponspec_tool_flashlight_default

inline bool isGadget(uint32_t w) { return w == kRod || w == kBinoculars || w == kFlashlight; }
inline const char* gadgetName(uint32_t w) {
    return w == kRod ? "fishing rod" : w == kBinoculars ? "binoculars" : w == kFlashlight ? "flashlight" : "weapon";
}

// Natives (gecko-vimp's gadget_use.rs; the names are this build's table's where it has one).
constexpr uint64_t kAimRaised = 0x4A3021953243129Dull;    // (ped) -> bool: binoculars at the eyes
constexpr uint64_t kWeaponEntity = 0x650F4A03C4C6F56Cull; // GET_CURRENT_PED_WEAPON_ENTITY_INDEX(ped, 0) -> object
constexpr uint64_t kLightOn = 0x0EDAF24C4F42011Dull;      // (object) -> bool: the flashlight is lit
constexpr uint64_t kSetLight = 0xF293FF178DF6CD4Bull;     // (object, bool)
constexpr uint64_t kItemState = 0x390A1492955C235Dull;    // GET_ITEM_INTERACTION_STATE(ped) -> state hash
constexpr uint64_t kItemRunning = 0x0742F4121381B7F0ull;  // IS_PED_RUNNING_TASK_ITEM_INTERACTION(ped, 0)
constexpr uint64_t kSetItemState = 0xCAC66A344CAC8F2Aull; // _SET_ITEM_INTERACTION_STATE(ped, state, 0.25)
constexpr float kItemBlend = 0.25f;                       // the blend the game's own calls pass
constexpr uint64_t kGadgetReadMs = 100;   // our gadget use is read at most this often
constexpr uint64_t kGadgetApplyMs = 250;  // a copy's is checked this often
constexpr uint64_t kItemTryMs = 5000;     // an item state a copy cannot take is tried this long, then left until it changes

struct Use {
    uint32_t weapon = 0;     // the item in hand
    bool light = false;      // flashlight lit
    uint32_t itemState = 0;  // item interaction state (0: none)
    bool operator==(const Use& o) const { return weapon == o.weapon && light == o.light && itemState == o.itemState; }
    bool operator!=(const Use& o) const { return !(*this == o); }
};

inline std::vector<uint8_t> writeGadget(const Use& u) {
    std::vector<uint8_t> d(9, 0);
    std::memcpy(d.data(), &u.weapon, 4);
    d[4] = u.light ? 1 : 0;
    std::memcpy(d.data() + 5, &u.itemState, 4);
    return d;
}

inline bool readGadget(const std::vector<uint8_t>& d, Use& u) {
    if (d.size() < 9) return false;
    std::memcpy(&u.weapon, d.data(), 4);
    u.light = (d[4] & 1) != 0;
    std::memcpy(&u.itemState, d.data() + 5, 4);
    return true;
}

// What we send: only a gadget's use matters (a gun in hand sends an empty one, once).
inline Use sendable(const Use& u) {
    if (!isGadget(u.weapon)) return Use{};
    Use s = u;
    if (s.weapon != kFlashlight) s.light = false;
    return s;
}

// A copy's side (gecko-vimp's gadget_use::Copy): what it is to show, and what was applied.
struct Copy {
    Use want;
    uint64_t litOn = 0;     // the weapon object the light was last set on (0: none), and to what
    bool litTo = false;
    uint32_t itemApplied = 0;
    uint64_t itemSince = 0;
    uint64_t checked = 0;
    bool driftTold = false;

    void set(const Use& u, uint64_t now) {
        if (u.weapon != want.weapon) litOn = 0;
        if (u.itemState != want.itemState) {
            itemSince = now;
            itemApplied = 0;
        }
        want = u;
        checked = 0;
    }
    bool due(uint64_t now) const { return !checked || now - checked >= kGadgetApplyMs; }

    // The light to set on `object` (the weapon object in the copy's hand now): 1 on, 0 off, -1 nothing to do. On when
    // its player's is lit and not yet set on this object; off once when it goes dark.
    int lightToSet(uint64_t object) const {
        if (want.weapon != kFlashlight || !object) return -1;
        if (litOn == object && litTo == want.light) return -1;
        if (litOn != object && !want.light) return -1;  // never lit on this one: nothing to turn off
        return want.light ? 1 : 0;
    }
    void lightSet(uint64_t object, bool on) {
        litOn = object;
        litTo = on;
    }
    // Set already (as wished) but read otherwise (`reads`: -1 unread): set again.
    bool drifted(uint64_t object, int reads) const {
        return want.weapon == kFlashlight && litOn == object && litTo == want.light && reads >= 0 && (reads == 1) != want.light;
    }
    // Whether the item state is still to be applied (and may be tried now).
    bool itemPending(uint64_t now) const {
        return want.itemState && want.itemState != itemApplied && now - itemSince < kItemTryMs;
    }
};

// ---- pointing -------------------------------------------------------------------------------------------------------
constexpr uint64_t kPointSendMs = 200;     // while pointing, the spot goes at most this often
constexpr float kPointMoveM = 0.5f;        // ... and only when it moved this far
constexpr uint64_t kPointCheckMs = 250;    // a held gesture is looked at this often (played again if it stopped)
constexpr uint64_t kPointLoadMs = 8000;    // its dictionary may take this long to load, then it is given up
constexpr float kPointBlendIn = 0.15f, kPointBlendOut = 0.125f;
constexpr float kPointHoldPhase = 0.4f;    // where in the one-shot gesture the arm is out: held there while the key is
constexpr uint32_t kUpperBody = 0x35B1D869u;  // joaat("upperbody_filter")
constexpr int kIkArmRight = 4;             // SET_IK_TARGET's part for the right arm

// Native hashes.
constexpr uint64_t kRequestDict = 0xCDE06B4B579D5D52ull;   // REQUEST_ANIM_DICT(dict)
constexpr uint64_t kDictLoaded = 0xFF64BF35D8009017ull;    // HAS_ANIM_DICT_LOADED(dict)
constexpr uint64_t kPlayScripted = 0xB818030E885E113Aull;  // PLAY_ENTITY_SCRIPTED_ANIM(ped, &params)
constexpr uint64_t kPlayingAnim = 0x593B6EB7211B62A3ull;   // IS_ENTITY_PLAYING_ANIM(ped, dict, clip, 1)
constexpr uint64_t kStopAnim = 0x2BF15FF56800C95Eull;      // STOP_ANIM_TASK(ped, dict, clip, blend out)
constexpr uint64_t kIkTarget = 0x903113263CD8863Eull;      // SET_IK_TARGET
constexpr uint64_t kIsMale = 0x8B7745B99260A055ull;        // IS_PED_MALE(ped)

// The story characters' model keys (player_story000_00 Lucia, player_story000_01 Jason).
constexpr uint64_t kLucia = 0x6B13B6B43F959856ull, kJason = 0xFBF1DAE41545B75Dull;

struct Clip {
    const char* dict;
    const char* clip;
};
// The game's own pointing gesture: Jason's and Lucia's own, else the common male or female one.
inline Clip pointClip(uint64_t model, bool male) {
    if (model == kJason) return {"gameplay@gestures@amb@jason@standing", "j_neutr_point_frontmid_r_001"};
    if (model == kLucia) return {"gameplay@gestures@amb@lucia@standing", "lu_neutr_point_frontmid_r_001"};
    if (male) return {"gameplay@gestures@amb@male@common@silent@standing", "m_pos_point_frontmid_r_001"};
    return {"gameplay@gestures@amb@female@common@silent@standing", "f_cheer_point_fronthigh_r_001"};
}

// The game's name hash (joaat, lower case).
inline uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        unsigned char c = static_cast<unsigned char>(*s);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        h += c;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// PLAY_ENTITY_SCRIPTED_ANIM's parameter block as the scripts fill it for a held gesture: dictionary +0x08, clip +0x0C,
// start phase +0x10, rate +0x14 (0 holds the pose), weight +0x18, filter +0x1C, blend in/out +0x20/+0x24 (s), duration
// +0x28 (-1), anim flags +0x38 (no loop), task flags +0x40 (1: secondary, so the legs keep walking), +0x48 1 << 15,
// +0x50 -1.0, +0x89 1 (a held pose). 0xA0 bytes (the scripts fill 0x90).
constexpr size_t kPointBlock = 0xA0;
inline void pointParams(uint8_t* b, uint32_t dict, uint32_t clip) {
    std::memset(b, 0, kPointBlock);
    auto f = [&](size_t off, float v) { std::memcpy(b + off, &v, 4); };
    auto u32 = [&](size_t off, uint32_t v) { std::memcpy(b + off, &v, 4); };
    auto u64 = [&](size_t off, uint64_t v) { std::memcpy(b + off, &v, 8); };
    u32(0x08, dict);
    u32(0x0C, clip);
    f(0x10, kPointHoldPhase);
    f(0x14, 0.0f);
    f(0x18, 1.0f);
    u32(0x1C, kUpperBody);
    f(0x20, kPointBlendIn);
    f(0x24, kPointBlendOut);
    u32(0x28, 0xFFFFFFFFu);
    u64(0x38, 0);
    u64(0x40, 1);
    u64(0x48, 1ull << 15);
    f(0x50, -1.0f);
    b[0x89] = 1;
}

inline std::vector<uint8_t> writePoint(bool on, const float at[3]) {
    std::vector<uint8_t> d(on ? 13 : 1, 0);
    d[0] = on ? 1 : 0;
    if (on) std::memcpy(d.data() + 1, at, 12);
    return d;
}

inline bool readPoint(const std::vector<uint8_t>& d, bool& on, float at[3]) {
    if (d.empty()) return false;
    on = (d[0] & 1) != 0;
    if (on && d.size() < 13) return false;
    if (on) std::memcpy(at, d.data() + 1, 12);
    return true;
}

// Our side: whether the spot goes now. A start or a stop at once; while pointing, the spot when it moved
// kPointMoveM or more, at most every kPointSendMs.
struct PointSender {
    bool sentOn = false;
    float sentAt[3] = {};
    uint64_t sentWhen = 0;
    bool due(bool on, const float at[3], uint64_t now) const {
        if (on != sentOn) return true;
        if (!on || now - sentWhen < kPointSendMs) return false;
        float dx = at[0] - sentAt[0], dy = at[1] - sentAt[1], dz = at[2] - sentAt[2];
        return dx * dx + dy * dy + dz * dz >= kPointMoveM * kPointMoveM;
    }
    void sent(bool on, const float at[3], uint64_t now) {
        sentOn = on;
        if (on) std::memcpy(sentAt, at, 12);
        sentWhen = now;
    }
    void reset() { *this = PointSender{}; }
};

// A ped pointing (ours or a copy): the gesture to play, whether it was started, when it was asked and looked at.
struct Pointing {
    bool on = false;
    float at[3] = {};
    uint64_t ped = 0;        // the caller's id for the ped it plays on (another one starts over)
    uint32_t dict = 0, clip = 0;
    bool asked = false, started = false;
    uint64_t since = 0, checked = 0;

    enum Act : uint8_t { NONE, REQUEST, PLAY, REPLAY_CHECK, STOP, GIVE_UP };

    // What to do this frame for ped `pedId` (its gesture `d`/`c`, chosen by the caller when asked). The caller turns the
    // arm (SET_IK_TARGET) every frame while started && on.
    Act step(uint64_t now, uint64_t pedId, bool loaded) {
        if (!on) {
            if (started && ped == pedId) {
                started = asked = false;
                return STOP;
            }
            started = asked = false;
            return NONE;
        }
        if (pedId != ped) {  // another ped: asked again
            ped = pedId;
            asked = started = false;
        }
        if (!asked) {
            asked = true;
            since = now;
            checked = now;
            return REQUEST;
        }
        if (now - checked < kPointCheckMs) return NONE;
        checked = now;
        if (!started) {
            if (loaded) {
                started = true;
                return PLAY;
            }
            if (now - since > kPointLoadMs) {
                on = false;
                asked = false;
                return GIVE_UP;
            }
            return NONE;
        }
        return REPLAY_CHECK;  // the caller plays it again if it stopped (a walk task, a weapon change)
    }
};

}  // namespace gear
