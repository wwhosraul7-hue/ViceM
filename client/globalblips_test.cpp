#include "globalblips.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace {

void u16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

void u32(std::vector<uint8_t>& b, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

void f32(std::vector<uint8_t>& b, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    u32(b, bits);
}

std::vector<uint8_t> encode(uint32_t seq, uint8_t part, uint8_t parts, std::vector<globalblips::Position> players) {
    std::vector<uint8_t> b{'V', 'M', globalblips::kMessage};
    u32(b, seq);
    b.push_back(part);
    b.push_back(parts);
    b.push_back(static_cast<uint8_t>(players.size()));
    for (const auto& p : players) {
        u16(b, p.id);
        f32(b, p.x);
        f32(b, p.y);
        f32(b, p.z);
    }
    return b;
}

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}

}  // namespace

int main() {
    globalblips::State state;
    globalblips::Packet packet;
    const auto first = encode(10, 0, 2, {{1, 1.0f, 2.0f, 3.0f}});
    check(globalblips::parse(first.data(), first.size(), packet), "parse first chunk");
    check(state.accept(packet, 1000) == globalblips::ApplyResult::Pending, "hold incomplete snapshot");
    check(state.positions().empty(), "first partial snapshot leaves positions empty");

    const auto old = encode(9, 1, 2, {{2, 4.0f, 5.0f, 6.0f}});
    check(globalblips::parse(old.data(), old.size(), packet), "parse old chunk");
    check(state.accept(packet, 1001) == globalblips::ApplyResult::Ignored, "ignore old snapshot");
    const auto second = encode(10, 1, 2, {{2, 4.0f, 5.0f, 6.0f}});
    check(globalblips::parse(second.data(), second.size(), packet), "parse second chunk");
    check(state.accept(packet, 1002) == globalblips::ApplyResult::Applied, "apply complete snapshot");
    check(state.positions().size() == 2 && state.positions().at(2).z == 6.0f, "retain all chunks");

    auto outsideRange = state.outsideRange([](uint16_t id) { return id == 1; });
    check(outsideRange.size() == 1 && outsideRange[0].id == 2, "exclude nearby player copy");
    outsideRange = state.outsideRange([](uint16_t id) { return id == 2; });
    check(outsideRange.size() == 1 && outsideRange[0].id == 1, "switch coordinate marker on range transition");

    const auto partial = encode(11, 0, 2, {{1, 7.0f, 8.0f, 9.0f}});
    check(globalblips::parse(partial.data(), partial.size(), packet), "parse partial newer snapshot");
    check(state.accept(packet, 1050) == globalblips::ApplyResult::Pending, "wait for newer snapshot part");
    check(state.positions().at(1).x == 1.0f && state.positions().at(2).x == 4.0f,
        "partial newer snapshot does not replace applied positions");

    const auto next = encode(12, 0, 1, {{2, 9.0f, 8.0f, 7.0f}});
    check(globalblips::parse(next.data(), next.size(), packet), "parse next snapshot");
    check(state.accept(packet, 1100) == globalblips::ApplyResult::Applied, "newer snapshot replaces incomplete one");
    check(state.positions().size() == 1 && state.positions().at(2).x == 9.0f, "full snapshot removes absent players");
    check(!state.expire(4100), "positions remain through the freshness boundary");
    check(state.expire(4101) && state.positions().empty(), "stale positions are removed");

    const auto nonfinite = encode(12, 0, 1, {{3, NAN, 0.0f, 0.0f}});
    check(!globalblips::parse(nonfinite.data(), nonfinite.size(), packet), "reject nonfinite coordinates");
    const auto badPart = encode(12, 1, 1, {{3, 0.0f, 0.0f, 0.0f}});
    check(!globalblips::parse(badPart.data(), badPart.size(), packet), "reject invalid part index");
    const auto tooManyParts = encode(12, 0, 9, {{3, 0.0f, 0.0f, 0.0f}});
    check(!globalblips::parse(tooManyParts.data(), tooManyParts.size(), packet), "bound snapshot part count");
    std::vector<globalblips::Position> tooManyPlayers(33);
    for (size_t i = 0; i < tooManyPlayers.size(); ++i) tooManyPlayers[i].id = static_cast<uint16_t>(i + 1);
    const auto oversized = encode(12, 0, 1, std::move(tooManyPlayers));
    check(!globalblips::parse(oversized.data(), oversized.size(), packet), "bound players per packet");
    const auto duplicate = encode(12, 0, 1, {{3, 0.0f, 0.0f, 0.0f}, {3, 1.0f, 1.0f, 1.0f}});
    check(!globalblips::parse(duplicate.data(), duplicate.size(), packet), "reject duplicate player ids");

    check(globalblips::parse(next.data(), next.size(), packet), "parse duplicate sequence");
    check(state.accept(packet, 4200) == globalblips::ApplyResult::Ignored, "ignore already applied sequence after expiry");
    state.reset();
    check(state.positions().empty(), "resource stop clears global markers");
    const auto restarted = encode(1, 0, 1, {{3, 1.0f, 1.0f, 1.0f}});
    check(globalblips::parse(restarted.data(), restarted.size(), packet), "parse restarted session");
    check(state.accept(packet, 4300) == globalblips::ApplyResult::Applied, "reset accepts a new sequence space");
    std::puts("global blip snapshot checks passed");
}
