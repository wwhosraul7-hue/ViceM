// Read or change one vehicle's plate on the script thread. Included by vimp.cpp after vehsync.h.
// The plate layout and engine calls come from letilav0's VISE research (MIT), vehicle cosmetics
// for 1.0.2.1, section 3.2. See docs/ENGINE-ADDRESSES.md for the source and build checks.
#pragma once

namespace localplate {

constexpr GameFn kVisual = {0x04EC8C40,
    {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3A, 0x81, 0xE1}, "vehicle visual"};
constexpr GameFn kData = {0x0037D880,
    {0x48, 0x83, 0xE1, 0xF0, 0x48, 0x8B, 0x41, 0x28, 0x48, 0x85, 0xC0, 0x74, 0x12, 0x8B, 0x88, 0x54}, "plate data"};
constexpr GameFn kEncode = {0x038A34C0,
    {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xB9, 0x88, 0x00, 0x00}, "plate encoder"};
constexpr GameFn kDecode = {0x012941F0,
    {0x48, 0x8B, 0x81, 0x88, 0x00, 0x00, 0x00, 0x48, 0x8D, 0x91, 0x80, 0x00, 0x00, 0x00, 0x48, 0x89}, "plate decoder"};
constexpr GameFn kApply = {0x03D3B2B0,
    {0x48, 0x83, 0xE1, 0xF0, 0x48, 0x8B, 0x41, 0x28, 0x48, 0x85, 0xC0, 0x74, 0x15, 0x49, 0x89, 0xD0}, "plate shader"};

struct Interface {
    uintptr_t (*visual)(uint32_t);
    uintptr_t (*mods)(uint32_t);
    uintptr_t (*data)(uintptr_t);
    int (*encode)(uintptr_t, const char*, int, int);
    const char* (*decode)(uintptr_t);
    void (*apply)(uintptr_t, uintptr_t);
};

struct Text {
    char bytes[9] = {};
    // The engine centres short input. Preserve spaces within the plate.
    std::string trimmed() const {
        std::string s(bytes);
        auto start = s.find_first_not_of(' ');
        return start == std::string::npos ? std::string{} : s.substr(start, s.find_last_not_of(' ') - start + 1);
    }
    bool matches(const char* wanted) const {
        size_t first = 0, end = 8;
        while (first < end && bytes[first] == ' ') ++first;
        while (end > first && bytes[end - 1] == ' ') --end;
        return std::strlen(wanted) == end - first && std::memcmp(bytes + first, wanted, end - first) == 0;
    }
};

// The decoder owns one scratch buffer per thread. Copy before any more game calls.
bool readText(const Interface& game, uintptr_t data, Text& out) {
    const char* ascii = game.decode(data);
    return ascii && readBytes(reinterpret_cast<uintptr_t>(ascii), out.bytes, 8);
}

// This snapshot belongs to one script call. The drawable and the mod component
// store different representations, so a failed write must preserve both.
struct Edit {
    uint32_t id;
    uintptr_t object, owner, data, mods;
    uint64_t glyphs;
    uint8_t cache[9];  // eight decoded bytes followed by the flags
    bool encoding, applying;
};

// Called inside the guards below. A drawable refresh can replace a component.
bool current(const Interface& game, Vehicle vehicle, const Edit& edit) {
    uintptr_t object = 0;
    uint32_t id = 0;
    if (!vehicleObject(vehicle, object, id) || object != edit.object || id != edit.id) return false;
    const uintptr_t visual = game.visual(id);
    uint64_t owner = 0;
    return plausiblePtr(visual) && readU64(visual + 8, owner) && owner == edit.owner
        && game.data(owner) == edit.data && game.mods(id) == edit.mods;
}

bool restore(const Interface& game, Vehicle vehicle, const Edit& edit, bool fault) {
    __try {
        if (!current(game, vehicle, edit)) return false;
        std::memcpy(reinterpret_cast<void*>(edit.data + 0x80), &edit.glyphs, 8);
        if (edit.applying) {
            std::memcpy(reinterpret_cast<void*>(edit.mods + 0x508), edit.cache, sizeof edit.cache);
            if (!fault) game.apply(edit.owner, edit.data);
        }
        uint64_t glyphs = 0;
        uint8_t cache[9];
        return readU64(edit.data + 0x80, glyphs) && glyphs == edit.glyphs
            && readBytes(edit.mods + 0x508, cache, sizeof cache) && std::memcmp(cache, edit.cache, sizeof cache) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* change(const Interface& game, Vehicle vehicle, const char* wanted, Text& before, Text& after,
                   Edit& edit, bool& fault, bool& pending) {
    __try {
        if (!vehicle.valid() || !ENTITY::DOES_ENTITY_EXIST(vehicle) || !ENTITY::IS_ENTITY_A_VEHICLE(vehicle))
            return "The requested vehicle is unavailable.";
        if (!vehicleObject(vehicle, edit.object, edit.id)) {
            pending = true;
            return "The requested vehicle is not ready.";
        }
        if (VEHICLE::GET_VEHICLE_PLATE_TYPE(vehicle) == 3) return "This vehicle has no plate.";

        const uintptr_t visual = game.visual(edit.id);
        uint64_t owner = 0, font = 0, meta = 0;
        if (!plausiblePtr(visual) || !readU64(visual + 8, owner) || owner < 0x10000) {
            pending = true;
            return "Vehicle appearance is not ready.";
        }
        edit.owner = owner;  // the low bits are tags, passed through to both engine functions
        edit.data = game.data(edit.owner);
        if (!plausiblePtr(edit.data) || !readU64(edit.data + 0x88, font) || !plausiblePtr(font)
            || !readU64(font + 0x10, meta) || !meta) {
            pending = true;
            return "No plate data or font on this vehicle.";
        }
        if (!readText(game, edit.data, before)) return "Could not read the vehicle's plate.";
        if (!wanted[0]) return nullptr;

        edit.mods = game.mods(edit.id);
        if (!plausiblePtr(edit.mods) || !readBytes(edit.mods + 0x508, edit.cache, sizeof edit.cache)
            || !readU64(edit.data + 0x80, edit.glyphs)) {
            pending = true;
            return "Vehicle mod data is not ready.";
        }

        // Validate the game's encoding before refreshing the drawable. An
        // unsupported font must not leave the car with a truncated plate.
        edit.encoding = true;
        game.encode(edit.data, wanted, 0, 8);
        Text encoded;
        if (!readText(game, edit.data, encoded) || !encoded.matches(wanted))
            return "The game could not encode this plate.";
        edit.applying = true;
        game.apply(edit.owner, edit.data);
        if (!current(game, vehicle, edit)) return "Vehicle appearance changed during the plate update.";
        std::memcpy(reinterpret_cast<void*>(edit.mods + 0x508), encoded.bytes, 8);
        *reinterpret_cast<uint8_t*>(edit.mods + 0x510) = edit.cache[8] | 1;
        uint8_t cache[9];
        if (!readText(game, edit.data, after) || std::memcmp(after.bytes, encoded.bytes, 8) != 0
            || !readBytes(edit.mods + 0x508, cache, sizeof cache) || std::memcmp(cache, encoded.bytes, 8) != 0
            || cache[8] != (edit.cache[8] | 1)) return "Plate verification failed.";
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fault = true;
        return "Game plate call failed.";
    }
}

bool run(const Interface& game, Vehicle vehicle, const std::string& text, std::string& message,
         std::string& actual, bool& pending, bool& disabled) {
    Text before, after;
    Edit edit{};
    const char* problem = change(game, vehicle, text.c_str(), before, after, edit, disabled, pending);
    if (problem) {
        message = problem;
        if (edit.encoding && !restore(game, vehicle, edit, disabled)) {
            disabled = true;
            message += " Could not restore the previous plate.";
        }
        if (disabled) logf("plate: disabled, %s", message.c_str());
        return false;
    }
    actual = text.empty() ? before.trimmed() : after.trimmed();
    message.clear();
    return true;
}

bool supported(uintptr_t& base) {
    __try {
        base = reinterpret_cast<uintptr_t>(getGameBase());
        if (getGameVersion() != 1794606036u || !base || !nativeExists(0x326D86CE4371B078ull)) {
            logf("plate: disabled, need build 1.0.2.1 and GET_VEHICLE_PLATE_TYPE");
            return false;
        }
        for (const GameFn* f : {&kObjectFromRef, &kVisual, &vsync::kLookComp, &kData, &kEncode, &kDecode, &kApply}) {
            if (!headMatches(base, *f)) {
                logf("plate: disabled, %s at +0x%X differs from build 1.0.2.1", f->what, f->rva);
                return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        logf("plate: disabled, could not check the game build");
        return false;
    }
}

bool set(Vehicle vehicle, const std::string& text, std::string& message, std::string& actual, bool& pending) {
    static bool disabled = false;
    actual.clear();
    pending = false;
    uintptr_t base = 0;
    if (disabled || !supported(base)) {
        disabled = true;
        message = "Vehicle plates disabled for this session.";
        return false;
    }
    const Interface game{
        reinterpret_cast<decltype(Interface::visual)>(base + kVisual.rva),
        reinterpret_cast<decltype(Interface::mods)>(base + vsync::kLookComp.rva),
        reinterpret_cast<decltype(Interface::data)>(base + kData.rva),
        reinterpret_cast<decltype(Interface::encode)>(base + kEncode.rva),
        reinterpret_cast<decltype(Interface::decode)>(base + kDecode.rva),
        reinterpret_cast<decltype(Interface::apply)>(base + kApply.rva)
    };
    return run(game, vehicle, text, message, actual, pending, disabled);
}

}  // namespace localplate
