// Exercise the real client state machine using distinct local handles for the same network vehicle.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
#include "plate.h"
#include "wire.h"
using namespace wire;

namespace {
struct Vehicle {
    int id = 0;
    bool valid() const { return id != 0; }
    bool operator!=(Vehicle other) const { return id != other.id; }
};
struct { std::vector<Item> items; void push(Item it) { items.push_back(it); } } g_relSend;
struct Mine { uint16_t net; Vehicle veh; };
struct Copy { int kind; bool left, spawned; Vehicle ped; };
int g_myId = 1;
std::unordered_map<uint16_t, uint16_t> g_netOwner;
std::unordered_map<uint16_t, Mine> g_myVehicles;
std::unordered_map<uint16_t, Copy> g_remotes;
namespace trafficsync {
struct Traffic { uint16_t net; Vehicle ref; };
struct { std::unordered_map<uint16_t, Traffic> mine; } g;
}
uint16_t sharedVehicleNet(Vehicle v, bool& shared) {
    shared = true;
    for (auto& m : g_myVehicles) if (m.second.veh.id == v.id) return m.second.net;
    for (auto& r : g_remotes) if (r.second.ped.id == v.id) return r.first;
    shared = false;
    return 0;
}
void logf(const char*, ...) {}
namespace localplate {
std::unordered_map<int, std::string> visual;
bool failRead = false, failWrite = false;
bool set(Vehicle v, const std::string& text, std::string&, std::string& actual, bool& pending) {
    pending = false;
    if (text.empty() ? failRead : failWrite) return false;
    if (!visual.count(v.id)) { pending = true; return false; }
    if (!text.empty()) visual[v.id] = text;
    actual = visual[v.id];
    return true;
}
}
#include "platesync.h"
}  // namespace

#define CHECK(expr) do { if (!(expr)) { std::printf("line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main() {
    using namespace platesync;
    auto& cars = localplate::visual;
    auto& sent = g_relSend.items;
    std::string actual;
    bool pending = false;
    cars[10] = "GTA 123";
    CHECK(script({10}, "SN2026", actual, pending));  // before the claim
    g_myVehicles[3] = {77, {10}};
    g_netOwner[77] = 1;
    step(100);
    CHECK(sent.empty());  // legacy server
    ready();
    step(200);
    CHECK(sent.size() == 1 && sent[0].net == 77 && sent[0].node == 26 && sent[0].version == 1);
    CHECK(sent[0].data == std::vector<uint8_t>({0, 'S', 'N', '2', '0', '2', '6'}));
    CHECK(script({10}, "NEW  123", actual, pending));
    step(300);
    CHECK(sent.size() == 1);
    onNode(77, 1, sent[0].data);
    step(400);
    CHECK(sent.size() == 2 && sent[1].version == 2 && cars[10] == "NEW  123");
    onNode(77, 2, sent[1].data);
    step(500);
    CHECK(sent.size() == 2);

    reset();
    ready();
    g_myVehicles.clear();
    g_myId = 2;
    g_remotes[77] = {ENTITY_VEHICLE, false, false, {20}};
    onNode(77, 2, sent[1].data);
    step(600);
    g_remotes[77].spawned = true;
    step(700);  // visual still absent
    cars[20] = "OTHER";
    step(1000);
    CHECK(cars[20] == "NEW  123" && !script({20}, "BAD", actual, pending));
    cars[20] = "RESET";
    afterPreset(77, 1000);
    step(1500);
    CHECK(cars[20] == "NEW  123");
    g_netOwner[77] = 2;
    g_remotes.clear();
    g_myVehicles[4] = {77, {20}};
    step(1600);
    CHECK(sent.size() == 2);
    CHECK(script({20}, "B", actual, pending));
    onNode(77, 2, sent[1].data);  // repeated snapshot during handover
    step(1700);
    CHECK(sent.size() == 3 && sent.back().version == 3);
    onNode(77, 3, {1, 'R', 'P'});
    onNode(77, 2, sent[1].data);
    onNode(77, 4, {0, 'a'});
    onNode(77, 4, {2, 'A'});
    onNode(77, 4, {0, 0});
    step(1800);
    CHECK(cars[20] == "RP" && !script({20}, "BAD", actual, pending));
    forget(77);
    CHECK(!state.cars.count(77));
    onNode(77, 65535, {0, 'A'});
    CHECK(script({20}, "B", actual, pending));
    step(1900);
    CHECK(sent.size() == 4 && sent.back().version == 0);
    onNode(77, 0, sent.back().data);
    g_myVehicles[4].veh = {30};
    cars[30] = "NEW";
    step(2000);
    CHECK(cars[30] == "B" && sent.size() == 4);
    g_myVehicles.clear();
    step(2100);
    CHECK(state.cars.empty());

    // A shared parked car is published by its owner too. No repeat traffic once acknowledged.
    g_netOwner[90] = 2;
    trafficsync::g.mine[1] = {90, {40}};
    cars[40] = "XYZ 4567";
    step(2300);
    CHECK(sent.size() == 5 && sent.back().net == 90 && sent.back().version == 1);
    onNode(90, 1, sent.back().data);
    step(2400);
    step(13000);
    CHECK(sent.size() == 5);

    // A newer edit survives exhausted retries, whether the old proposal was
    // discarded or its acceptance arrives after we sent the replacement.
    trafficsync::g.mine.clear();
    g_myVehicles[5] = {91, {41}};
    g_netOwner[91] = 2;
    for (bool late : {false, true}) {
        reset();
        ready();
        sent.clear();
        cars[41] = "A";
        onNode(91, 4, {0, 'A'});
        CHECK(script({41}, "B", actual, pending));
        for (auto now : {100, 2100, 4100}) step(now);
        CHECK(sent.size() == 3 && sent.back().version == 5);
        CHECK(script({41}, "C", actual, pending));
        step(6100);
        CHECK(sent.size() == 4 && sent.back().version == 5 && sent.back().data == std::vector<uint8_t>({0, 'C'}));
        if (late) {
            onNode(91, 5, {0, 'B'});
            step(6200);
            CHECK(sent.size() == 5 && sent.back().version == 6 && sent.back().data == std::vector<uint8_t>({0, 'C'}));
        }
        onNode(91, sent.back().version, sent.back().data);
        step(6300);
        CHECK(cars[41] == "C" && state.cars.at(91).wanted.empty());
        // A timeout without a newer edit must still fall back to the last confirmation.
        CHECK(script({41}, "D", actual, pending));
        for (auto now : {6400, 8400, 10400, 12400}) step(now);
        CHECK(cars[41] == "C" && state.cars.at(91).wanted.empty());
    }

    // Repeated failed reads are one outage per handle. A failed write is
    // always counted, and the next retry window gets a fresh loading budget.
    reset();
    ready();
    onNode(91, 1, {1, 'P'});
    localplate::failRead = true;
    step(100);
    step(30100);
    CHECK(state.errors == 1);
    localplate::failRead = false;
    localplate::failWrite = true;
    step(60100);
    step(90100);
    CHECK(state.errors == 3);
    localplate::failWrite = false;
    g_myVehicles[5].veh = {42};
    for (int i = 0; i < 12; ++i) step(91000 + 300 * i);
    CHECK(state.errors == 4);
    step(124300);
    cars[42] = "READY";
    step(124600);
    CHECK(cars[42] == "P" && state.errors == 4);
    reset();
    CHECK(!state.active);
    std::puts("vehicle plate sync passed");
    return 0;
}
