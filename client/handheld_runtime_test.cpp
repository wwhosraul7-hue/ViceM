// Always runs its checks (including Release) and never opens the game or a socket.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <type_traits>
#include <vector>
#include "activity_choice.h"
#include "handheld.h"

#ifdef _MSC_VER
#include <windows.h>
#else
using BOOL = int;
constexpr BOOL TRUE = 1, FALSE = 0;
#define __try try
#define __except(x) catch (...)
#endif

namespace {
void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "%s\n", why); std::exit(1); }
}
struct Ped {
    int h = 0;
    bool valid() const { return h != 0; }
    bool operator==(Ped p) const { return h == p.h; }
    bool operator!=(Ped p) const { return h != p.h; }
};
constexpr int ENTITY_PLAYER = 1, kMirrorId = 65535;
constexpr uint32_t kBuild = 1794606036u;
constexpr uint64_t kExpectedModel = 0x27FF07A669B198F4ull;
int g_myId = 1;
struct Remote {
    int kind = ENTITY_PLAYER, owner = 2, vehNet = 0;
    bool left = false;
    Ped ped{2};
    handheld::Copy phoneCopy{};
};

struct Game {
    uint32_t build = kBuild;
    bool seated = false, canOrder = true;
    int localState = 9, remoteState = -1;
    unsigned phoneReads = 0, creates = 0, changes = 0, drops = 0, pushes = 0;
    uint64_t remoteModel = 0;
    std::vector<uint8_t> lastNode;
} game;

uint32_t getGameVersion() { return game.build; }
bool pedOrdersOk(Ped) { return game.canOrder; }
bool guardedHasModel(uint64_t, bool& loaded) { loaded = true; return true; }
bool guardedRequestModel(uint64_t) { return false; }

namespace ENTITY { bool IS_ENTITY_DEAD(Ped) { return false; } }
namespace PLAYER { Ped PLAYER_PED_ID() { return {1}; } }
namespace PED { bool IS_PED_IN_ANY_VEHICLE(Ped p, BOOL, BOOL, BOOL) { return p.h == 2 && game.seated; } }
namespace scripts {
struct ScenarioAsk { uint32_t seq = 0, hash = 0; Ped ped; };
ScenarioAsk lastScenarioAsk() { return {}; }
}
void logf(const char*, ...) {}
void pushNode(uint16_t id, uint8_t node, const std::vector<uint8_t>& data) {
    check(id == 1 && node == 14, "activity sent on unexpected lane");
    ++game.pushes;
    game.lastNode = data;
}

namespace vh {
template <typename R, typename... A> R invoke(uint64_t hash, A... args) {
    auto a = std::make_tuple(args...);
    if constexpr (sizeof...(A) == 1 && std::is_same_v<R, int>) {
        if (hash == 0xA0567FFC02A30D36ull) {
            ++game.phoneReads;
            return std::get<0>(a).h == 1 ? game.localState : game.remoteState;
        }
    }
    if constexpr (sizeof...(A) == 1 && std::is_same_v<R, uint64_t>) {
        check(hash == 0xC9C4698B309482AEull && std::get<0>(a).h == 2, "model read did not target the replica");
        return game.remoteModel;
    }
    if constexpr (std::is_same_v<R, void>) {
        if constexpr (sizeof...(A) == 7) {
            if (hash == 0x2EFDEBB5CEDC5AA1ull) {
                check(std::get<0>(a).h == 2 && std::get<1>(a) == 0 && std::get<3>(a) == 0.0f &&
                      std::get<4>(a) == 0 && std::get<5>(a) == kExpectedModel && std::get<6>(a) == 0,
                      "create used the wrong replica, model or argument slots");
                ++game.creates;
                game.remoteState = std::get<2>(a);
                game.remoteModel = kExpectedModel;
            }
        }
        if constexpr (sizeof...(A) == 2) {
            if (hash == 0xC0E4642E65478112ull) {
                check(std::get<0>(a).h == 2, "change did not target the replica");
                ++game.changes;
                game.remoteState = std::get<1>(a);
            }
        }
        if constexpr (sizeof...(A) == 3) {
            if (hash == 0x90BBF18029130F9Dull) {
                check(std::get<0>(a).h == 2 && std::get<1>(a) == 0 && std::get<2>(a) == 0,
                      "destroy did not target the replica or used the wrong flags");
                ++game.drops;
                game.remoteState = -1;
                game.remoteModel = 0;
            }
        }
    }
    if constexpr (!std::is_same_v<R, void>) return R{};
}
}

#include "pedactivity.h"
}

int main() {
    using namespace pedactivity;
    Remote r;
    const auto phone = encode(Rec{ACT_PHONE, 0, 0, 10});
    onNode(2, phone);
    step({1}, 1000);
    phoneRemote(2, r, 1000);
    if (!kHandheldEnabled) {
        check(!game.phoneReads && !game.creates && !game.changes && !game.drops && !game.pushes,
              "standard build used the phone natives or sent activity");
        return 0;
    }
    check(game.creates == 1 && game.remoteState == 9 && game.lastNode == phone, "ready replica did not match player");
    auto malformed = phone;
    malformed[5] = 99;  // target is reserved, not chosen by the sender
    onNode(2, malformed);
    check(g.want.at(2).target == 0, "malformed phone replaced valid state");
    onNode(2, encode(Rec{ACT_PHONE, 0, 0, 14}));
    phoneRemote(2, r, 1100);
    check(game.changes == 1 && game.remoteState == 13, "camera state was not presented");
    game.seated = true;  // game seats the copy before its network vehicle node arrives
    phoneRemote(2, r, 1110);
    check(game.drops == 1, "physical seat did not clear the phone");
    game.seated = false;
    phoneRemote(2, r, 1120);
    check(game.creates == 1, "old phone replayed after leaving the seat");

    onNode(2, phone);
    phoneRemote(2, r, 2000);
    game.canOrder = false;
    suspendPhone(2, r, 2010);  // drive() calls this on held/dead copies
    check(game.drops == 1 && r.phoneCopy.ours, "unsafe cleanup did not defer");
    game.canOrder = true;
    suspendPhone(2, r, 2020);
    check(game.drops == 2, "deferred cleanup did not run");
    phoneRemote(2, r, 2030);
    check(game.creates == 2, "old phone replayed after the retained copy could be driven");

    onNode(2, phone);
    phoneRemote(2, r, 3000);
    game.remoteState = 4;  // replacement from a resource: same model, different state
    releasePhone(r, 3010);
    check(game.drops == 2 && game.remoteState == 4, "deleted a different resource's phone");
    game.remoteState = -1;
    game.remoteModel = 0;
    game.build = 0;
    phoneRemote(2, r, 4000);
    check(game.creates == 3, "unverified build reached create");
}
