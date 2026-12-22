// Vehicle geometry capture and restore, on the game thread. The caller handles network ownership.
#pragma once
namespace deformationgeo {
constexpr GameFn kRestSource = {0x01C734B8,
    {0x45,0x0F,0xB7,0x45,0x06,0x4D,0x8B,0x4F,0x40,0x8D,0x14,0x08,0x48,0xC1,0xE2,0x04}, "rest point source"};
constexpr GameFn kRestoreChecks[] = {
    {0x04E25990, {0xB8,0x11,0x05,0x00,0x00,0x48,0x8D,0x15,0x14,0x9A,0xD9,0x05,0xC4,0xE2,0x78,0xF7}, "fragment component"},
    {0x057DFFBF, {0xB2,0x01,0x49,0x8B,0x06,0x4C,0x89,0xF1,0xFF,0x90,0x80,0x01,0x00,0x00,0x49,0x8B}, "initialization slot"},
    {0x057DFFCD, {0x49,0x8B,0x06,0x4C,0x89,0xF1,0xFF,0x90,0xB0,0x01,0x00,0x00,0x48,0x85,0xC0,0x74}, "controller slot"},
    {0x02989CE0, {0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x66,0x83,0xFA,0xFF,0x0F,0x84,0x92,0x00,0x00}, "group check"},
    {0x02989E20, {0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x20,0x48,0x89}, "restore geometry"},
    {0x047F7130, {0x56,0x57,0x48,0x83,0xEC,0x28,0x8B,0x81,0x3C,0x01,0x00,0x00,0x48,0x89,0xCF,0x44}, "copy group"},
    {0x04DB7A10, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x33,0x81,0xE1}, "vehicle component"},
    {0x057E005D, {0x48,0x8D,0x15,0x64,0x40,0x36,0x05,0x49,0x89,0xC6,0xE8,0xA4,0x79,0xDC,0xFB,0x49}, "refresh argument"},
    {0x015A7A10, {0x48,0x83,0xE1,0xF0,0x48,0x8B,0x49,0x38,0x48,0x85,0xC9,0x74,0x16,0x80,0xB9,0x56}, "refresh vehicle"},
    {0x05DAF8E0, {0x48,0x83,0xEC,0x28,0xE8,0x07,0x92,0x0E,0xFF,0x80,0x88,0xBC,0x01,0x00,0x00,0x20}, "refresh fragment"},
    {0x04E98AF0, {0x48,0x83,0xEC,0x28,0x48,0x83,0xE1,0xF0,0x8B,0x89,0x9C,0x00,0x00,0x00,0xE8,0x8D}, "fragment lookup"}
};

// Do not advertise support or allocate a game record on an unknown build.
bool available() {
    static const bool verified = [] {
        const auto base = reinterpret_cast<uintptr_t>(getGameBase());
        if (!base || getGameVersion() != kBuild) {
            logf("deformation: unsupported game build");
            return false;
        }
        const auto check = [base](const GameFn& guard) {
            if (headMatches(base, guard)) return true;
            logf("deformation: disabled, %s at +0x%08X did not match", guard.what, guard.rva);
            return false;
        };
        for (const auto* guard : {&kObjectFromRef, &kLookup, &kTable, &kCapture, &kPoints, &kRestSource})
            if (!check(*guard)) return false;
        for (const auto& guard : kRestoreChecks)
            if (!check(guard)) return false;
        return true;
    }();
    return verified;
}

uint64_t vehicleModel(Entity v, uintptr_t& object, uint32_t& id) {
    __try {
        if (!v.valid() || !vehicleObject(v, object, id) || !plausiblePtr(object) || !ENTITY::DOES_ENTITY_EXIST(v))
            return 0;
        return vehicleModelOf(v, false);  // Use the same key as the vehicle's appearance node.
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

uint32_t takeRecord(Entity v) {
    __try { return vh::invoke<uint32_t>(0x22F74E670A7452D6ull, v); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool releaseRecord(uint32_t id) {
    __try {
        vh::invoke<void>(0x18E5C2204FFA7A1Full, id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

const char* capture(Entity v, std::string& out) {
    out.clear();
    if (!available()) return "unverified game build";
    uintptr_t object = 0;
    uint32_t id = 0;
    const uint64_t model = vehicleModel(v, object, id);
    if (!model) return "invalid vehicle";
    struct Record {
        uint32_t key;
        ~Record() { if (key) releaseRecord(key); }
    } record{takeRecord(v)};
    if (!record.key) return "capture failed";
    const char* error = sample(record.key, out);
    const bool released = releaseRecord(record.key);
    record.key = 0;
    if (!released) {
        out.clear();
        return "record release failed";
    }
    if (error) return error;
    char header[16] = {'V', 'D', 'F', '1'};
    std::memcpy(header + 4, &kBuild, 4);
    std::memcpy(header + 8, &model, 8);
    out.insert(0, header, sizeof header);
    return nullptr;
}

// All three arrays are borrowed synchronously. The optional extra array stays empty.
struct alignas(16) RestoreBlock { Block geometry; Array extra; uint8_t reserved[8]; };
static_assert(sizeof(RestoreBlock) == 64);

uintptr_t method(uintptr_t base, uintptr_t object, size_t slot) {
    uintptr_t table = 0, address = 0;
    if (!readU64(object, table) || !plausiblePtr(table) || !readU64(table + slot, address)) return 0;
    return address >= base + 0x1000 && address < base + 0x5F40966 ? address : 0;
}

// A clean packet has no points. Fill the target's validated groups from its own packed rest
// geometry, exactly as the game's collector does when bit 3 is set. No full vehicle repair.
bool restPoints(Shape& shape, const unsigned char* rows, uint32_t liveCount, uintptr_t topology) {
    uintptr_t rest = 0;
    if (!readU64(topology + 0x40, rest) || !plausiblePtr(rest)) return false;
    size_t dst = 0;
    for (uint16_t group : shape.groups) {
        const auto* row = rows + group * 22;
        uint16_t length, start;
        std::memcpy(&length, row + 4, 2);
        std::memcpy(&start, row + 6, 2);
        if (start > liveCount || length > liveCount - start || length > shape.points.size() - dst) return false;
        for (uint32_t i = 0; i < length; ++i) {
            Point& p = shape.points[dst++];
            if (!readBytes(rest + (start + i) * 12, &p, 12) || !validPoint(p)) return false;
            p.unused = p.x;
        }
    }
    return dst == shape.points.size();
}

const char* applyGeometry(uintptr_t base, uintptr_t object, uint32_t id, Shape& shape, RestoreBlock* data, bool clean) {
    using Lookup = uintptr_t (*)(uint32_t);
    const auto fragmentComponent = reinterpret_cast<Lookup>(base + 0x04E25990);
    __try {
        const uintptr_t component = fragmentComponent(id);
        uintptr_t fragment = 0;
        if (!plausiblePtr(component) || !readU64(component + 0x18, fragment) || !plausiblePtr(fragment))
            return "missing fragment";
        const uintptr_t initialize = method(base, fragment, 0x180);
        if (!initialize) return "missing initializer";
        reinterpret_cast<void (*)(uintptr_t, bool)>(initialize)(fragment, true);
        const uintptr_t getController = method(base, fragment, 0x1B0);
        if (!getController) return "missing controller getter";
        const uintptr_t controller = reinterpret_cast<uintptr_t (*)(uintptr_t)>(getController)(fragment);
        uintptr_t topology = 0, descriptors = 0, xyz = 0;
        uint32_t liveCount = 0;
        uint16_t active = 0xffff, groupCount = 0;
        if (!plausiblePtr(controller) || (controller & 15) ||
            !readBytes(controller + 0x98, &active, 2) || active == 0xffff ||
            !readU64(controller + 0x78, topology) || !plausiblePtr(topology) ||
            !readU64(topology + 0x30, descriptors) || !plausiblePtr(descriptors) ||
            !readBytes(topology + 0x38, &groupCount, 2) || !groupCount || groupCount > kMaxDescriptors ||
            !readU32(controller + 0x13c, liveCount) || !liveCount || liveCount > 65535 ||
            !readU64(controller + 0x140, xyz) || !plausiblePtr(xyz) || (xyz & 15))
            return "controller not ready";
        const auto* rows = reinterpret_cast<const unsigned char*>(descriptors);
        if (!compatible(shape, rows, groupCount, liveCount)) return kIncompatibleTopology;
        if (clean && !restPoints(shape, rows, liveCount, topology)) return "missing rest points";
        const uintptr_t body = reinterpret_cast<Lookup>(base + 0x04DB7A10)(id);
        uintptr_t tag = 0;
        if (body && (!plausiblePtr(body) || !readU64(body + 8, tag) || (tag & ~uintptr_t(15)) != object))
            return "vehicle component changed";
        reinterpret_cast<void (*)(uintptr_t, RestoreBlock*)>(base + 0x02989E20)(controller, data);
        if (body) {
            reinterpret_cast<void (*)(uintptr_t, uintptr_t)>(base + 0x015A7A10)(tag, base + 0x0AB440C8);
            uintptr_t again = 0;
            if (!readU64(body + 8, again) || again != tag || fragmentComponent(id) != component ||
                !readU64(component + 0x18, again) || again != fragment) return "fragment changed after restore";
            reinterpret_cast<void (*)(uintptr_t)>(base + 0x05DAF8E0)(tag);
        }
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "geometry call faulted";
    }
}

const char* restore(Entity v, const char* bytes, size_t size) {
    if (!available()) return "unverified game build";
    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    uintptr_t object = 0;
    uint32_t id = 0;
    const uint64_t model = vehicleModel(v, object, id);
    if (!model) return "invalid vehicle";
    Shape shape;
    if (const char* error = decode(bytes, size, model, shape)) return error;
    const bool clean = shape.points.empty();
    if (clean) {
        // A pristine vehicle may have no controller yet. Leave it untouched in that case.
        std::string current;
        if (const char* error = capture(v, current)) return error;
        if (const char* error = decode(current.data(), current.size(), model, shape)) return error;
        if (shape.points.empty()) return nullptr;
        uintptr_t again = 0;
        uint32_t currentId = 0;
        if (vehicleModel(v, again, currentId) != model || id != currentId || object != again) return "vehicle changed";
    }
    RestoreBlock b{};
    const auto n = static_cast<uint32_t>(shape.points.size()), g = static_cast<uint32_t>(shape.groups.size());
    b.geometry.flags = 0x10;
    b.geometry.points = {n, n, reinterpret_cast<uintptr_t>(shape.points.data())};
    b.geometry.groups = {g, g, reinterpret_cast<uintptr_t>(shape.groups.data())};
    return applyGeometry(base, object, id, shape, &b, clean);
}
}  // namespace deformationgeo
