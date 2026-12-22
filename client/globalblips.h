#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace globalblips {

constexpr uint8_t kMessage = 25;
constexpr uint8_t kHello = 52;
constexpr size_t kMaxPlayers = 255;
constexpr size_t kPlayersPerPacket = 32;
constexpr uint64_t kStaleAfterMs = 3000;

struct Position {
    uint16_t id = 0;
    float x = 0, y = 0, z = 0;
};

struct Packet {
    uint32_t seq = 0;
    uint8_t part = 0, parts = 0;
    std::vector<Position> players;
};

inline uint16_t u16(const uint8_t* b) {
    return static_cast<uint16_t>(b[0] | (static_cast<uint16_t>(b[1]) << 8));
}

inline uint32_t u32(const uint8_t* b) {
    return static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) | (static_cast<uint32_t>(b[2]) << 16)
        | (static_cast<uint32_t>(b[3]) << 24);
}

inline bool f32(const uint8_t* b, float& out) {
    const uint32_t bits = u32(b);
    std::memcpy(&out, &bits, sizeof out);
    return std::isfinite(out);
}

inline bool parse(const uint8_t* b, size_t n, Packet& out) {
    constexpr size_t header = 10;
    constexpr size_t entrySize = 14;
    if (!b || n < header || b[0] != 'V' || b[1] != 'M' || b[2] != kMessage) return false;
    Packet parsed;
    parsed.seq = u32(b + 3);
    parsed.part = b[7];
    parsed.parts = b[8];
    const size_t count = b[9];
    if (!parsed.parts || parsed.part >= parsed.parts || parsed.parts > (kMaxPlayers + kPlayersPerPacket - 1) / kPlayersPerPacket
        || count > kPlayersPerPacket || (parsed.parts > 1 && count == 0) || n != header + count * entrySize) {
        return false;
    }
    std::set<uint16_t> ids;
    for (size_t i = 0, at = header; i < count; ++i, at += entrySize) {
        Position p;
        p.id = u16(b + at);
        if (!p.id || !ids.insert(p.id).second || !f32(b + at + 2, p.x) || !f32(b + at + 6, p.y) || !f32(b + at + 10, p.z)) {
            return false;
        }
        parsed.players.push_back(p);
    }
    out = std::move(parsed);
    return true;
}

enum class ApplyResult { Invalid, Ignored, Pending, Applied };

class State {
  public:
    ApplyResult accept(const Packet& packet, uint64_t now) {
        if (!packet.parts || packet.part >= packet.parts
            || packet.parts > (kMaxPlayers + kPlayersPerPacket - 1) / kPlayersPerPacket
            || packet.players.size() > kPlayersPerPacket || (packet.parts > 1 && packet.players.empty())) {
            return ApplyResult::Invalid;
        }
        if (hasApplied_ && !newer(packet.seq, appliedSeq_)) return ApplyResult::Ignored;
        if (pending_.active && now >= pending_.startedAt && now - pending_.startedAt > kStaleAfterMs) pending_ = Pending{};
        if (pending_.active && packet.seq != pending_.seq) {
            if (!newer(packet.seq, pending_.seq)) return ApplyResult::Ignored;
            pending_ = Pending{};
        }
        if (!pending_.active) {
            pending_.active = true;
            pending_.seq = packet.seq;
            pending_.parts = packet.parts;
            pending_.startedAt = now;
            pending_.chunks.resize(packet.parts);
            pending_.seen.resize(packet.parts, false);
        } else if (pending_.parts != packet.parts) {
            pending_ = Pending{};
            return ApplyResult::Invalid;
        }
        if (pending_.seen[packet.part]) return ApplyResult::Ignored;
        std::set<uint16_t> ids;
        for (const Position& p : packet.players) {
            if (!p.id || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !ids.insert(p.id).second) {
                pending_ = Pending{};
                return ApplyResult::Invalid;
            }
        }
        pending_.chunks[packet.part] = packet.players;
        pending_.seen[packet.part] = true;
        for (bool seen : pending_.seen)
            if (!seen) return ApplyResult::Pending;

        std::map<uint16_t, Position> complete;
        for (const auto& chunk : pending_.chunks) {
            for (const Position& p : chunk) {
                if (!complete.emplace(p.id, p).second || complete.size() > kMaxPlayers) {
                    pending_ = Pending{};
                    return ApplyResult::Invalid;
                }
            }
        }
        positions_.swap(complete);
        appliedSeq_ = packet.seq;
        appliedAt_ = now;
        hasApplied_ = true;
        pending_ = Pending{};
        return ApplyResult::Applied;
    }

    bool expire(uint64_t now) {
        if (!hasApplied_ || now < appliedAt_ || now - appliedAt_ <= kStaleAfterMs || positions_.empty()) return false;
        positions_.clear();
        return true;
    }

    template <typename IsInRange>
    std::vector<Position> outsideRange(IsInRange&& isInRange) const {
        std::vector<Position> out;
        for (const auto& [id, p] : positions_)
            if (!isInRange(id)) out.push_back(p);
        return out;
    }

    const std::map<uint16_t, Position>& positions() const { return positions_; }

    void reset() {
        positions_.clear();
        pending_ = Pending{};
        appliedSeq_ = 0;
        appliedAt_ = 0;
        hasApplied_ = false;
    }

  private:
    struct Pending {
        bool active = false;
        uint32_t seq = 0;
        uint8_t parts = 0;
        uint64_t startedAt = 0;
        std::vector<std::vector<Position>> chunks;
        std::vector<bool> seen;
    };

    static bool newer(uint32_t a, uint32_t b) {
        return static_cast<int32_t>(a - b) > 0;
    }

    std::map<uint16_t, Position> positions_;
    Pending pending_;
    uint32_t appliedSeq_ = 0;
    uint64_t appliedAt_ = 0;
    bool hasApplied_ = false;
};

}  // namespace globalblips
