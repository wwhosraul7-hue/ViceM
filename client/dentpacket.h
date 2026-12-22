// VDF1 is the output of sample() plus a version/build/model header.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace deformationgeo {
constexpr uint32_t kBuild = 1794606036u;
inline constexpr char kIncompatibleTopology[] = "incompatible topology";
constexpr size_t kMaxGroups = 256, kMaxPoints = 2048, kMaxDescriptors = 4096;

struct alignas(16) Point { float x, y, z, unused; };
static_assert(sizeof(Point) == 16);

inline bool validPoint(const Point& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
        std::abs(p.x) <= 64.0f && std::abs(p.y) <= 64.0f && std::abs(p.z) <= 64.0f;
}

struct Shape {
    std::vector<uint16_t> groups;
    std::vector<Point> points;
};

// VDF1 is little-endian. Group indices can put the first float at an unaligned address.
inline const char* decode(const char* bytes, size_t size, uint64_t model, Shape& shape) {
    if (!bytes || size < 24 || std::memcmp(bytes, "VDF1", 4)) return "bad format";
    uint32_t build, groups, count;
    uint64_t key;
    std::memcpy(&build, bytes + 4, 4);
    std::memcpy(&key, bytes + 8, 8);
    std::memcpy(&groups, bytes + 16, 4);
    std::memcpy(&count, bytes + 20, 4);
    if (build != kBuild || !key || key != model) return "wrong model or build";
    if ((groups == 0) != (count == 0) || groups > kMaxGroups || count > kMaxPoints ||
        size != 24 + groups * 2 + count * 12) return "invalid shape size";
    shape.groups.resize(groups);
    if (groups) std::memcpy(shape.groups.data(), bytes + 24, groups * 2);
    for (size_t i = 0; i < groups; ++i)
        if (shape.groups[i] >= kMaxDescriptors || (i && shape.groups[i] <= shape.groups[i-1])) return "invalid group";
    shape.points.resize(count);
    for (size_t i = 0; i < count; ++i) {
        Point& p = shape.points[i];
        std::memcpy(&p, bytes + 24 + groups * 2 + i * 12, 12);
        if (!validPoint(p)) return "invalid coordinate";
        p.unused = p.x;  // Same XYZ expansion as the game's rest geometry (0x01C734E3).
    }
    return nullptr;
}

// The game's check sums group lengths. Also check each destination range before its copy routine
// subtracts start from the live point count. Reconstruct the exact subset selected by capture.
inline bool compatible(const Shape& shape, const unsigned char* descriptors, size_t count, uint32_t liveCount) {
    if (!descriptors || !count || count > kMaxDescriptors || shape.groups.empty() || shape.points.empty()) return false;
    size_t index = 0, points = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto* row = descriptors + i * 22;
        if (!(row[0] & 4)) continue;
        if (index >= shape.groups.size() || shape.groups[index++] != i) return false;
        uint16_t length, start;
        std::memcpy(&length, row + 4, 2);
        std::memcpy(&start, row + 6, 2);
        if (start > liveCount || length > liveCount - start || length > shape.points.size() - points) return false;
        points += length;
    }
    return index == shape.groups.size() && points == shape.points.size();
}
}  // namespace deformationgeo
