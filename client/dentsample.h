// Read the geometry subset of a captured condition record. No pointers or record IDs leave the game.
// Included by vimp.cpp after pendingguard.h. See docs/ENGINE-ADDRESSES.md.
#pragma once
#include "dentpacket.h"

namespace deformationgeo {
constexpr GameFn kLookup{0x024EF550, {0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x8B,0x05,0xCF,0xA6,0xFC,0x07,0x48,0x85,0xC0}, "record count"};
constexpr GameFn kTable{0x024EF562, {0x4C,0x8B,0x15,0xC7,0xA6,0xFC,0x07,0x48,0xC1,0xE0,0x03,0x45,0x31,0xDB,0x4B,0x8B}, "record table"};
constexpr GameFn kCapture{0x01C72D73, {0x48,0x8D,0x57,0x68,0x48,0x89,0xC1,0x66,0xC7,0x47,0x68,0x10,0x00,0xE8,0xEB,0x04}, "deformation offset"};
constexpr GameFn kPoints{0x01C73472, {0x44,0x89,0x76,0x0C,0xF6,0x06,0x08,0x75,0x34,0x48,0x8B,0x54,0x24,0x30,0x41,0x89}, "deformation points"};
constexpr uint32_t kCountRva = 0x0A4B9C2C, kTableRva = 0x0A4B9C30;

struct Array {
    uint32_t capacity, count;
    uintptr_t data;
    bool valid() const {
        return count <= capacity && count <= 65535 && (!count || plausiblePtr(data));
    }
};
struct Block {
    uint16_t flags;
    uint8_t reserved[6];
    Array points, groups;
};
static_assert(sizeof(Array) == 16 && sizeof(Block) == 40);

const char* sample(uint32_t id, std::string& out) {
    out.clear();
    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    if (!base || getGameVersion() != kBuild || !headMatches(base, kLookup) || !headMatches(base, kTable) ||
        !headMatches(base, kCapture) || !headMatches(base, kPoints)) return "unverified game build";
    uint32_t count = 0;
    uintptr_t table = 0;
    if (!id || !readBytes(base + kCountRva, &count, sizeof count) || !count || count > 4096 ||
        !readBytes(base + kTableRva, &table, sizeof table) || !plausiblePtr(table)) return "no record table";
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t record = 0;
        uint32_t key = 0;
        if (!readBytes(table + i * sizeof record, &record, sizeof record) || !plausiblePtr(record) ||
            !readBytes(record + 0x10, &key, sizeof key) || key != id) continue;
        uint64_t mask = 0;
        Block b{};
        if (!readBytes(record, &mask, sizeof mask) || mask != 0x1000000FCull ||
            !readBytes(record + 0x68, &b, sizeof b) || !b.points.valid() || !b.groups.valid() ||
            b.groups.count > kMaxGroups || b.points.count > kMaxPoints ||
            (b.points.count == 0) != (b.groups.count == 0) ||
            (b.points.count && b.flags != 0x10)) return "unsupported condition record";
        std::vector<uint16_t> groups(b.groups.count);
        std::vector<Point> points(b.points.count);
        if ((!groups.empty() && !readBytes(b.groups.data, groups.data(), groups.size() * sizeof(uint16_t))) ||
            (!points.empty() && !readBytes(b.points.data, points.data(), points.size() * sizeof(Point))))
            return "unreadable geometry";
        Block after{};
        if (!readBytes(record + 0x10, &key, sizeof key) || key != id ||
            !readBytes(record + 0x68, &after, sizeof after) || std::memcmp(&b, &after, sizeof b))
            return "record changed";
        for (size_t j = 0; j < groups.size(); ++j)
            if (groups[j] >= kMaxDescriptors || (j && groups[j - 1] >= groups[j])) return "invalid group";
        for (const Point& p : points)
            if (!validPoint(p)) return "invalid point";
        // Little-endian counts, ordered group numbers and XYZ only. No padding or process addresses.
        out.reserve(8 + groups.size() * 2 + points.size() * 12);
        out.append(reinterpret_cast<const char*>(&b.groups.count), 4);
        out.append(reinterpret_cast<const char*>(&b.points.count), 4);
        if (!groups.empty()) out.append(reinterpret_cast<const char*>(groups.data()), groups.size() * 2);
        for (const Point& p : points) out.append(reinterpret_cast<const char*>(&p), 12);
        return nullptr;
    }
    return "record not found";
}
}  // namespace deformationgeo
