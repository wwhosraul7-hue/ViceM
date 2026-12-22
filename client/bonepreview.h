#pragma once
#include <cmath>
#include <cstdint>

namespace bonepreview {
constexpr int maxBones = 4096, maxSlots = 2048, maxEdits = 64, maxTags = 128;
struct Bone {
    int slot, parent;
    float position[3], rotation[4];
};
struct Scan {
    int count, slots, tagCount;
    uint32_t tags[maxTags];
    int indices[maxTags];
    Bone bones[maxBones];
};
struct Edit {
    int bone;
    float delta[3], scale[3], rotation[4];
};
struct Batch {
    int count;
    Edit rows[maxEdits];
};

inline bool unit(const float* q) {
    float n = 0;
    for (int i = 0; i < 4; ++i) n += q[i] * q[i];
    return std::abs(n - 1.f) < .02f;
}
inline bool valid(const Scan& rig, const Batch& edits) {
    if (rig.count < 1 || rig.count > maxBones || rig.slots < 1 || rig.slots > maxSlots ||
        edits.count < 1 || edits.count > maxEdits) return false;
    for (int i = 0; i < edits.count; ++i) {
        const auto& e = edits.rows[i];
        if (e.bone <= 0 || e.bone >= rig.count || !unit(e.rotation)) return false;
        const auto& b = rig.bones[e.bone];
        if (b.slot <= 0 || b.slot >= rig.slots || b.parent < 0 || b.parent >= rig.count || b.parent == e.bone) return false;
        for (int j = 0; j < i; ++j)
            if (rig.bones[edits.rows[j].bone].slot == b.slot) return false;
        for (int j = 0; j < 3; ++j)
            if (!(std::abs(e.delta[j]) <= .12f && e.scale[j] >= .2f && e.scale[j] <= 3.2f)) return false;
    }
    return true;
}
// Stage the full batch before touching the pose. Always put the local channels back.
struct Change {
    float* dest;
    float before[11], after[11];
};
inline bool stage(Change& c, float* dest, const Edit& e) {
    c.dest = dest;
    for (int j = 0; j < 11; ++j) c.before[j] = c.after[j] = dest[j];
    const float* a = c.before;
    const float* b = e.rotation;
    if (!unit(a)) return false;
    for (int j = 0; j < 3; ++j) {
        int k = (j+1)%3, l = (j+2)%3;
        c.after[j] = a[3]*b[j] + b[3]*a[j] + a[k]*b[l] - a[l]*b[k];
        if (!(std::abs(a[j+4]) <= 1.f && a[j+8] >= .4f && a[j+8] <= 1.6f)) return false;
        c.after[j+4] += e.delta[j];
        c.after[j+8] *= e.scale[j];
    }
    c.after[3] = a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2];
    return unit(c.after);
}
inline void write(Change* changes, int count, bool restore) {
    for (int i = 0; i < count; ++i) {
        auto& c = changes[i];
        for (int j = 0; j < 11; ++j)
            if (j != 7) c.dest[j] = restore ? c.before[j] : c.after[j];
    }
}
}
