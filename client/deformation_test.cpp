// Real C++ state machine and packet decoder. Only handles, native calls and the reliable lane are simulated.
#include "wire.h"
#include "dentpacket.h"
#include <cstdio>
#include <limits>
using namespace wire;

namespace {
struct Entity {
    int id = 0;
    bool valid() const { return id != 0; }
    bool operator!=(Entity v) const { return id != v.id; }
};
using Vehicle = Entity;
struct Mine { uint16_t net; Vehicle veh; };
struct Remote { int kind; bool left, spawned; Vehicle ped; };
std::map<int, Mine> g_myVehicles;
std::map<uint16_t, Remote> g_remotes;
std::map<uint16_t, int> g_netOwner;
int g_myId = 1, g_sentVeh = (9 << 8) | 255;
RelSend g_relSend;
namespace trafficsync {
struct Traffic { uint16_t net; Vehicle ref; };
struct { std::map<int, Traffic> mine; } g;
}
uint16_t sharedVehicleNet(Vehicle v, bool& shared) {
    shared = true;
    for (auto& [_, m] : g_myVehicles) if (m.veh.id == v.id) return m.net;
    for (auto& [net, r] : g_remotes) if (r.ped.id == v.id) return net;
    shared = false;
    return 0;
}
uint64_t clockMs = 0;
uint64_t nowMs() { return clockMs; }
void logf(const char*, ...) {}
std::vector<std::vector<uint8_t>> uploads;
unsigned hellos = 0;
void sendBlob(uint8_t kind, const std::vector<uint8_t>& data) {
    if (kind == KIND_HELLO_DEFORMATION && data.empty()) ++hellos;
    if (kind == KIND_DEFORMATION) uploads.push_back(data);
}
constexpr uint64_t kModel = 0x1234567887654321ull;
std::string shape(float x) {
    uint32_t count = x != 0;
    std::string s(24, 0);
    s.replace(0, 4, "VDF1");
    std::memcpy(&s[4], &deformationgeo::kBuild, 4);
    std::memcpy(&s[8], &kModel, 8);
    std::memcpy(&s[16], &count, 4);
    std::memcpy(&s[20], &count, 4);
    if (count) {
        s.resize(38, 0);
        std::memcpy(&s[26], &x, 4);
    }
    return s;
}
}
namespace deformationgeo {
std::map<int, std::string> visual;
bool enabled = true, loaded = true;
unsigned reads = 0, writes = 0;
bool available() { return enabled; }
const char* capture(Entity v, std::string& out) {
    ++reads;
    if (!visual.count(v.id)) return "missing";
    out = visual[v.id];
    return nullptr;
}
const char* restore(Entity v, const char* bytes, size_t size) {
    Shape decoded;
    if (!loaded || !visual.count(v.id)) return "not loaded";
    if (auto why = decode(bytes, size, kModel, decoded)) return why;
    if (!decoded.groups.empty() && decoded.groups.front() != 0) return kIncompatibleTopology;
    visual[v.id].assign(bytes, size);
    ++writes;
    return nullptr;
}
}
namespace {
#include "deformationsync.h"
}

#define CHECK(expr) do { if (!(expr)) { std::printf("line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
int main() {
    using namespace deformationsync;
    using deformationgeo::visual;
    auto tick = [](unsigned ms) { clockMs += ms; step(clockMs); };
    auto down = [](const std::vector<uint8_t>& b) { receive(KIND_DEFORMATION, b); };
    const auto clean = shape(0), a = shape(1), b = shape(2), drift = shape(3);
    // Two active groups separated by an unused descriptor. Check both the packet and live bounds.
    unsigned char rows[3 * 22]{};
    rows[0] = rows[44] = 4;
    rows[4] = 2;
    rows[48] = 1;
    rows[50] = 2;
    deformationgeo::Shape geometry;
    geometry.groups = {0, 2};
    geometry.points.resize(3);
    CHECK(compatible(geometry, rows, 3, 3));
    CHECK(!compatible(geometry, rows, 3, 2));
    geometry.groups[1] = 1;
    CHECK(!compatible(geometry, rows, 3, 3));
    geometry.groups[1] = 2;
    geometry.points.resize(2);
    CHECK(!compatible(geometry, rows, 3, 3));
    CHECK(nextVersion(UINT32_MAX) == 1);
    const auto packet = deformation(9, 0, 1, a);
    CHECK(packet.size() == 46 && packet[0] == 9 && packet[4] == 1 && packet[8] == 'V');
    deformationgeo::enabled = false;
    hello();
    receive(KIND_HELLO_DEFORMATION, {});
    CHECK(!hellos && !state.active);
    deformationgeo::enabled = true;
    hello();
    g_netOwner[9] = 1;
    g_myVehicles[1] = {9, {11}};
    visual[11] = clean;
    introduce(9, true);
    receive(KIND_HELLO_DEFORMATION, {1});
    down(packet);
    tick(5000);
    CHECK(hellos == 1 && !state.active && !deformationgeo::reads && !state.received);
    receive(KIND_HELLO_DEFORMATION, {});
    tick(400);
    CHECK(uploads.empty() && deformationgeo::reads == 1);
    visual[11] = a;
    tick(300);
    CHECK(uploads.size() == 1 && uploads.back() == packet);
    visual[11] = b;
    tick(300);
    CHECK(uploads.size() == 1);
    down(packet);
    tick(300);
    CHECK(uploads.size() == 2 && uploads.back() == deformation(9, 0, 2, b));
    tick(2100);
    CHECK(uploads.size() == 3 && uploads[1] == uploads[2]);
    down(uploads.back());
    tick(3000);
    CHECK(uploads.size() == 3 && !deformationgeo::writes && visual[11] == b);

    // A fresh session, a new local handle, and an OWNER arriving before the copy spawns.
    reset();
    g_myVehicles.clear();
    g_myId = 2;
    g_remotes[9] = {ENTITY_VEHICLE, false, false, {}};
    hello();
    receive(KIND_HELLO_DEFORMATION, {});
    introduce(9, true);
    appearance(9, kModel);
    handover(9, 1, clockMs);
    down(packet);
    down(deformation(9, 1, 0, a));
    down(deformation(9, 1, 2, shape(std::numeric_limits<float>::infinity())));
    down(deformation(9, 1, 2, a.substr(0, 34)));
    auto wrong = deformation(9, 1, 2, b);
    wrong[16] ^= 1;
    down(wrong);
    CHECK(state.received == 0 && state.errors == 2);
    down(deformation(9, 1, 2, b));
    tick(3000);
    CHECK(!deformationgeo::writes && state.received == 1);
    g_remotes[9] = {ENTITY_VEHICLE, false, true, {23}};
    visual[23] = clean;
    CHECK(set({23}, a.data(), a.size()) != nullptr);
    tick(100);
    deformationgeo::loaded = false;
    tick(450);
    CHECK(!deformationgeo::writes);
    deformationgeo::loaded = true;
    tick(350);
    CHECK(visual[23] == b && deformationgeo::writes == 1);
    visual[23] = drift;
    tick(400);
    visual[23] = a;  // A passenger-side collision after the local baseline has settled.
    tick(500);
    g_remotes.clear();
    g_netOwner[9] = 2;
    g_myVehicles[1] = {9, {23}};
    handover(9, 2, clockMs);
    down(deformation(9, 2, 2, b));
    tick(1000);
    CHECK(uploads.size() == 3 && deformationgeo::writes == 2 && visual[23] == b);
    tick(400);
    CHECK(uploads.size() == 3);
    CHECK(!set({23}, clean.data(), clean.size()));
    tick(100);
    CHECK(uploads.back() == deformation(9, 2, 3, clean));
    down(uploads.back());
    tick(500);
    visual[23] = a;
    leaving(9, clockMs);
    CHECK(uploads.back() == deformation(9, 2, 4, a));
    introduce(9, false);
    down(uploads.back());
    CHECK(state.cars.empty());

    // Re-entry, then a visual preset replaces the body and needs the same shape again.
    g_myVehicles.clear();
    g_netOwner[9] = 1;
    g_remotes[9] = {ENTITY_VEHICLE, false, true, {77}};
    visual[77] = clean;
    introduce(9, true);
    handover(9, 3, clockMs);
    down(deformation(9, 3, 4, a));
    down(deformation(9, 3, 3, clean));
    tick(100);
    tick(400);
    CHECK(visual[77] == a);
    visual[77] = clean;
    invalidate(9, clockMs);
    tick(600);
    CHECK(visual[77] == a);
    // A previous owner supplied a well-formed group that does not exist on this model.
    auto incompatible = b;
    incompatible[24] = 1;
    down(deformation(9, 3, 5, incompatible));
    const auto before = uploads.size();
    tick(400);
    CHECK(uploads.size() == before && visual[77] == a);
    g_remotes.clear();
    g_netOwner[9] = 2;
    g_myVehicles[1] = {9, {77}};
    visual[77] = clean;
    handover(9, 4, clockMs);
    tick(400);
    tick(400);
    CHECK(uploads.size() == before + 1 && uploads.back() == deformation(9, 4, 6, clean));
    down(uploads.back());
    appearance(9, kModel + 1);
    down(deformation(9, 4, 7, b));
    CHECK(state.cars.at(9).confirmed.empty());
    reset();
    visual[45] = clean;
    CHECK(!set({45}, a.data(), a.size()) && visual[45] == a);
    CHECK(set({45}, a.data(), a.size() - 1) != nullptr);
    std::puts("deformation: negotiation, authority, retries, reconnect, handover, clear and re-entry OK");
    return 0;
}
