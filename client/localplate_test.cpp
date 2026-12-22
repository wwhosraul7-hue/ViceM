// Exercise the real plate reader and writer without a game process or the ViceHook SDK.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _MSC_VER
#include <windows.h>
static void fault() { RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr); }
#else
// Only the test adapter substitutes C++ exceptions for the Windows guards.
#ifndef __try
#define __try try
#endif
#define __except(filter) catch (...)
static void fault() { throw 1; }
#endif

namespace test {

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        std::exit(1);
    }
}

uintptr_t address(const void* ptr) { return reinterpret_cast<uintptr_t>(ptr); }
alignas(16) unsigned char storage[0x520], plate[0x90], visualData[0x10], fontData[0x18];
char scratch[8];

struct Vehicle {
    int handle;
    bool valid() const { return handle != 0; }
};
struct GameFn { uint32_t rva; uint8_t head[16]; const char* what; };
constexpr GameFn kObjectFromRef{};
namespace vsync { constexpr GameFn kLookComp{}; }

unsigned version = 1794606036u;
bool haveNative = true;
int signatures = 0;
const GameFn* mismatch = nullptr;
void* getGameBase() { return storage; }
unsigned getGameVersion() { return version; }
bool nativeExists(uint64_t hash) { return haveNative && hash == 0x326D86CE4371B078ull; }
bool headMatches(uintptr_t base, const GameFn& f) {
    ++signatures;
    return base == address(storage) && &f != mismatch;
}
void logf(const char*, ...) {}
bool plausiblePtr(uint64_t p) { return p > 0x10000 && (p & 7) == 0; }
bool readBytes(uintptr_t p, void* dest, size_t count) {
    std::memcpy(dest, reinterpret_cast<const void*>(p), count);
    return true;
}
bool readU64(uintptr_t p, uint64_t& v) { return readBytes(p, &v, sizeof v); }

bool replaced = false;
bool vehicleObject(Vehicle vehicle, uintptr_t& object, uint32_t& id) {
    object = address(replaced ? visualData : storage);
    id = 42;
    return vehicle.handle != 4;
}
namespace ENTITY {
bool DOES_ENTITY_EXIST(Vehicle vehicle) { return vehicle.handle != 2; }
bool IS_ENTITY_A_VEHICLE(Vehicle vehicle) { return vehicle.handle != 3; }
}
namespace VEHICLE {
unsigned GET_VEHICLE_PLATE_TYPE(Vehicle vehicle) {
    if (vehicle.handle == 6) fault();
    return vehicle.handle == 5 ? 3 : 2;
}
}

#include "localplate.h"

void field(unsigned char* base, uint64_t value) { std::memcpy(base, &value, sizeof value); }
void setGlyphs(const char* ascii) {
    for (int i = 0; i < 8; ++i) plate[0x80 + i] = ascii[i] ^ 0x80;
}

enum class Fail { None, MissingData, MissingMods, Encode, Shader, Cache, Fault, Replace };
Fail fail = Fail::None;
bool damageCache = false;
int applies = 0, visuals = 0;
const localplate::Interface game{
    [](uint32_t id) {
        check(id == 42, "visual lookup by vehicle id");
        ++visuals;
        return address(visualData);
    },
    [](uint32_t id) {
        check(id == 42, "mod lookup by vehicle id");
        return fail == Fail::MissingMods ? uintptr_t(0) : address(storage);
    },
    [](uintptr_t owner) {
        check(owner == 0x12003, "preserve owner tags");
        return fail == Fail::MissingData ? uintptr_t(0) : address(plate);
    },
    [](uintptr_t data, const char* text, int start, int count) {
        check(data == address(plate) && start == 0 && count == 8, "eight glyphs from offset zero");
        std::string centred(8, ' ');
        centred.replace((8 - std::strlen(text)) / 2, std::strlen(text), text);
        setGlyphs(fail == Fail::Encode ? "INVALID " : centred.c_str());
        return 0;
    },
    [](uintptr_t data) -> const char* {
        check(data == address(plate), "decode the drawable");
        if (damageCache) storage[0x508] ^= 1;
        damageCache = false;
        for (int i = 0; i < 8; ++i) scratch[i] = static_cast<char>(plate[0x80 + i] ^ 0x80);
        return scratch;
    },
    [](uintptr_t owner, uintptr_t data) {
        check(owner == 0x12003 && data == address(plate), "apply to the tagged owner");
        ++applies;
        if (fail == Fail::Fault) fault();
        if (fail == Fail::Shader || fail == Fail::Replace) setGlyphs("CORRUPT ");
        if (fail == Fail::Replace) replaced = true;
        damageCache = fail == Fail::Cache;
        fail = Fail::None;
    }
};

int exercise() {
    uintptr_t base = 0;
    version = 0;
    check(!localplate::supported(base) && !signatures, "reject another build before reading signatures");
    version = 1794606036u;
    haveNative = false;
    check(!localplate::supported(base) && !signatures, "reject a missing plate native");
    haveNative = true;
    check(localplate::supported(base) && signatures == 7, "check all seven functions");

    field(visualData + 8, 0x12003);
    field(plate + 0x88, address(fontData));
    field(fontData + 0x10, address(storage));
    storage[0x510] = 0x88;
    setGlyphs(" AB 123 ");
    bool disabled = false, pending = false;
    std::string message, actual;
    auto apply = [&](const char* text, Fail error = Fail::None, int handle = 1) {
        fail = error;
        disabled = pending = false;
        actual.clear();
        return localplate::run(game, Vehicle{handle}, text, message, actual, pending, disabled);
    };
    for (int handle : {0, 2, 3, 5})
        check(!apply("SN", Fail::None, handle) && !pending && !disabled, "reject invalid or plateless vehicles");
    check(!apply("SN", Fail::None, 4) && pending, "unresolved vehicle object");
    check(!apply("SN", Fail::None, 6) && disabled && !visuals, "guard the plate type native before any lookup");
    check(apply("", Fail::MissingMods) && actual == "AB 123" && !applies, "read without mods or writes");
    for (Fail error : {Fail::MissingData, Fail::MissingMods})
        check(!apply("SN", error) && pending && !disabled && !applies, "wait for missing components");
    field(fontData + 0x10, 0);
    check(!apply("SN") && pending && !applies, "wait for the font");
    field(fontData + 0x10, address(storage));
    check(!apply("SN", Fail::Encode) && !pending && !disabled && !applies && apply("") && actual == "AB 123",
          "restore rejected glyphs without applying the shader");
    check(apply("SN1234") && applies == 1 && actual == "SN1234", "read back a successful write");
    check(std::memcmp(storage + 0x508, " SN1234 ", 8) == 0 && storage[0x510] == 0x89, "centre and preserve flag bits");
    for (Fail error : {Fail::Shader, Fail::Cache, Fail::Fault}) {
        const int before = applies;
        check(!apply("AB 12", error) && disabled == (error == Fail::Fault) && !pending, "reject a partial write");
        check(applies == before + (disabled ? 1 : 2), "reapply on mismatch and never repeat a faulting call");
        check(apply("") && actual == "SN1234" && std::memcmp(storage + 0x508, " SN1234 ", 8) == 0
              && storage[0x510] == 0x89, "restore both copies and the flags");
    }
    check(apply("SN 12345") && actual == "SN 12345", "eight characters including a space");
    check(apply("A") && actual == "A", "one character");
    check(!apply("SN", Fail::Replace) && disabled && std::memcmp(storage + 0x508, "   A    ", 8) == 0
          && apply("") && actual == "CORRUPT", "never write the cache or restore onto a replaced object");

    mismatch = &localplate::kApply;
    pending = true;
    check(!localplate::set({1}, "", message, actual, pending) && !pending && actual.empty(), "reject a changed signature");
    mismatch = nullptr;
    const int checked = signatures;
    check(!localplate::set({1}, "", message, actual, pending) && signatures == checked, "stay disabled after a mismatch");
    std::puts("ok  local vehicle plates");
    return 0;
}

}  // namespace test

int main() { return test::exercise(); }
