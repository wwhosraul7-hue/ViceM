// Native pause-map UI bindings for 1.0.2.1. Heap layouts, the GC barrier
// and list operations adapted from letilav0/VISE (MIT, see
// third_party/vise_map/LICENSE). The host supplies the detours.
#include "map_heap.h"
#include "map_tint.h"
#include "third_party/vise_map/map_rows.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace map_heap {
namespace {
using namespace vise::core;
using Address = uint64_t;
constexpr uint32_t kBuild = 1794606036u;
constexpr uint32_t kMaxStock = 32, kMaxCustom = 7;

Address base;
std::atomic<bool> disabled{true};
FaultHandler reportFault = nullptr;
std::atomic<uint32_t> script{0};
std::atomic<Address> entryClass{0}, groupClass{0}, headingClass{0}, sectionClass{0};
thread_local char failure[224]{};

bool fail(const char* reason) noexcept {
    std::snprintf(failure, sizeof failure, "%s", reason);
    return false;
}

bool disable(const char* reason) noexcept {
    if (!disabled.exchange(true) && reportFault) reportFault(reason);
    return fail(reason);
}

// Only the registering script can modify session state. Keep the GC handle,
// never a movable script object, across allocations or UI callbacks.
struct Session {
    uint32_t handle = 0, stock = 0, capacity = 0;
    bool installed = false, writing = false, laying = false;
    bool inspectedTypes = false;
    std::vector<Visible> visible;
    std::optional<MapStripShown> shown;
} session;

struct Scope {
    bool& busy;
    explicit Scope(bool& flag) : busy(flag) { busy = true; }
    ~Scope() { busy = false; }
};

template<class T> T at(Address p) noexcept {
    return *reinterpret_cast<const T*>(p);
}
template<class Fn> Fn game(uint32_t rva) noexcept {
    return reinterpret_cast<Fn>(base + rva);
}

// Keep SEH confined to POD calls. Exceptions in the STL must unwind normally.
template<class F> bool protectedCall(const F& call) noexcept {
    __try {
        return call();
    } __except(GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
               EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

template<class F> bool attempt(const F& fn) noexcept {
    try {
        return fn();
    } catch (...) {
        return fail("map UI allocation failed");
    }
}

bool verified(Address image, Address& checking) noexcept {
    const auto signature = [&](Address address, const auto& bytes) {
        checking = address - image;
        return !std::memcmp(reinterpret_cast<void*>(address), bytes, sizeof(bytes) - 1);
    };
    const auto target = [&](Address rva, Address expected) {
        checking = rva;
        return at<Address>(image + rva) == image + expected;
    };
    // LARP rewrites the 9-byte GS load at the start of the thread getter.
    // Check both the context lookup and the output store after that load.
    return signature(image + 0x2B181A0, "\x41\x57\x41\x56\x41\x54\x56\x57\x53\x48\x83\xEC\x38") &&
           signature(image + 0x2B18100, "\x56\x57\x53\x48\x83\xEC\x30") &&
           signature(image + 0x3E09500, "\x83\x7E\x2C\x00\x74\x29\x31\xFF\x31\xDB\x48\x8B\x4E\x30") &&
           signature(image + 0x3E05912, "\x49\x8B\x55\x50\x48\x8B\x82\x48\x01\x00\x00\x8B\x92\x44\x01\x00\x00") &&
           signature(image + 0x4F61F09, "\x48\x8b\x00\x48\x8b\x90\x78\x14\x00\x00\x31\xc0\x48\x85\xd2") &&
           signature(image + 0x4F61F1D, "\x48\x8b\x42\x08\x8b\x80\x48\x03\x00\x00\x89\x01\xc3") &&
           signature(image + 0x1A1B1D8, "\x8b\x05\x6a\x97\x40\x08\x4c\x8b\x35\x6b\x97\x40\x08") &&
           signature(image + 0x133BD78, "\x48\x3B\x05\x11\x8F\xAE\x08") &&
           signature(image + 0x1540FD0, "\x56\x48\x83\xec\x30\x85\xc9\x0f\x84\x8d\x00\x00\x00\x89\xce") &&
           signature(image + 0x4B40, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xec\x28\x8b\x69\x1c") &&
           signature(image + 0x4D9DAB0, "\x48\x8b\x01\xff\x49\x10\x75\x2a\x49\xb8\x00\x00\x00\x00\xff\xff") &&
           signature(image + 0x7CD470, "\x56\x57\x53\x48\x83\xec\x30\x48\x8d\x5c\x24\x28\x48\x89\xce") &&
           signature(image + 0xAEB590, "\x56\x48\x83\xec\x20\x85\xd2\x89\xce\x0f\x44\xd1\x4c\x89\xc1") &&
           signature(image + 0x3DFDBB0, "\x4c\x8b\x49\x20\x48\x89\xc8\x45\x8b\x51\x6c\x41\xf6\xc2\x1c") &&
           signature(image + 0x3DFDC18, "\x48\x8b\x15\x59\x05\xdd\x06\x4c\x8d\x8a\xff\xff\x1f\x00") &&
           signature(image + 0x3DFDC41, "\x48\x2B\x05\xA0\x05\xDD\x06") &&
           signature(image + 0x3DFDC58, "\x48\x8B\x0D\x99\x05\xDD\x06") &&
           signature(image + 0x1517F10, "\x56\x57\x53\x48\x83\xec\x30\x48\x89\xce\xe8") &&
           signature(image + 0x44D1310, "\x56\x57\x53\x48\x83\xec\x60\x48\x8d\x54\x24\x20\x48\xc7\x02") &&
           signature(image + 0x5E526E0, "\x41\x56\x56\x57\x53\x48\x83\xec\x68\x89\xd6\x48\x8d\x54\x24") &&
           signature(image + 0x230E4C0, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xec\x28\x8b\xa9\x20") &&
           signature(image + 0x230E230, "\x41\x57\x41\x56\x41\x54\x56\x57\x55\x53\x48\x81\xec\x10\x01") &&
           target(0x6625680, 0x2301960) &&
           target(0x66256D0, 0x23039C0) &&
           target(0x6625708, 0x1CF33B0);
}

uint32_t currentScript() noexcept {
    uint32_t id = 0;
    if (!protectedCall([&] {
        game<void(*)(uint32_t*)>(0x4F61F00)(&id);
        return true;
    })) return 0;
    return id;
}

uint32_t typeOf(Address object) noexcept {
    const Address klass = object ? at<Address>(object) : 0;
    return klass ? at<uint32_t>(klass + 0x18) : 0;
}

uint32_t findHandle(uint32_t expected) noexcept {
    const Address registry = base + 0x9E24948;
    const auto groups = at<uint32_t>(registry);
    const auto data = at<Address>(registry + 8);
    if (!data || !groups || groups > 4096 || (groups & (groups - 1))) return 0;
    uint32_t hash = kMapRowSourceName;
    hash = (hash ^ (hash >> 16)) * 0x85EBCA6Bu;
    hash = (hash ^ (hash >> 13)) * 0xC2B2AE35u;
    hash ^= hash >> 16;
    for (uint32_t i = 0; i < groups; ++i) {
        const Address group = data + (((hash >> 7) + i) & (groups - 1)) * 0x190;
        bool empty = false;
        for (uint32_t j = 0; j < 16; ++j) {
            const auto tag = at<uint8_t>(group + j);
            if (tag == 0x80) empty = true;
            if (tag != (hash & 127)) continue;
            const auto slot = group + 0x10 + j * 0x18;
            if (at<uint32_t>(slot) != kMapRowSourceName) continue;
            const auto binding = at<Address>(slot + 8);
            if (!binding || at<uint32_t>(binding + 0x4C8) != kMapRowSourceType ||
                at<uint32_t>(binding + 0x4C4) != expected) return 0;
            return at<uint32_t>(binding + 0x4C0);
        }
        if (empty) break;
    }
    return 0;
}

uint32_t registeredHandle(uint32_t expected) noexcept {
    using Lock = void (*)(Address);
    const auto lock = base + 0xAAD44E0;
    uint32_t handle = 0;
    if (!protectedCall([&] { game<Lock>(0x4B40)(lock); return true; })) return 0;
    const bool ok = protectedCall([&] { handle = findHandle(expected); return true; });
    if (!protectedCall([&] { game<Lock>(0x4D9DAB0)(lock); return true; })) return 0;
    return ok ? handle : 0;
}

class Heap final : public MapRowHeap {
    template<class F> bool guarded(const F& fn) const noexcept {
        if (faulted) return false;
        if (protectedCall(fn)) return true;
        faulted = true;
        return disable("map UI memory access failed");
    }

public:
    mutable bool faulted = false;
    bool read_u64(Address p, Address& value) const noexcept override {
        return p && guarded([&] { value = at<Address>(p); return true; });
    }
    bool read_u32(Address p, uint32_t& value) const noexcept override {
        return p && guarded([&] { value = at<uint32_t>(p); return true; });
    }
    bool object_info(Address object, uint32_t& type, Address& klass, Address& bytes) const noexcept override {
        return object && guarded([&] {
            klass = at<Address>(object);
            if (klass) {
                type = at<uint32_t>(klass + 0x18);
                bytes = kMapVmFields + at<uint16_t>(klass + 0x70);
            }
            return true;
        }) && klass;
    }
    bool make_object(Address klass, Address& obj) noexcept override {
        obj = 0;
        return klass && guarded([&] {
            game<void(*)(Address*, Address)>(0x7CD470)(&obj, klass);
            return true;
        }) && obj;
    }
    bool make_array(Address klass, uint32_t n, Address& array) noexcept override {
        array = 0;
        return klass && n && n <= 2049 && guarded([&] {
            array = game<Address(*)(uint32_t, uint32_t, Address)>(0xAEB590)(n, n, klass);
            return true;
        }) && array;
    }
    bool copy_fields(Address from, Address to, Address bytes) noexcept override {
        return from && to && bytes > kMapVmFields && bytes < 4096 && guarded([&] {
            std::memcpy(reinterpret_cast<void*>(to + kMapVmFields),
                        reinterpret_cast<void*>(from + kMapVmFields), bytes - kMapVmFields);
            return true;
        });
    }
    bool write_ref(Address field, Address value) noexcept override {
        bool written = false;
        return field && guarded([&] {
            const Address young = at<Address>(base + 0xABCE178);
            const Address old = at<Address>(base + 0xABCE1E8);
            const Address cards = at<Address>(base + 0xABCE1F8);
            if (!young || !old || !cards) return true;
            *reinterpret_cast<Address*>(field) = value;
            if (value - young < 0x200000 && field - old < 0x1000000)
                *reinterpret_cast<uint8_t*>(cards + ((field - old) >> 9)) = 1;
            written = true;
            return true;
        }) && written;
    }
    bool write_u32(Address field, uint32_t value) noexcept override {
        return field && guarded([&] { *reinterpret_cast<uint32_t*>(field) = value; return true; });
    }
    bool set_element(Address array, uint32_t i, Address value) noexcept override {
        uint32_t n = 0;
        Address tag = 0;
        return array && read_u32(array + kMapVmArrayLength, n) && i < n &&
               read_u64(array + kMapVmArrayRefTagOffset, tag) && tag == kMapVmArrayRefTag &&
               guarded([&] {
                   game<void(*)(Address, uint32_t, Address)>(0x3DFDBB0)(array, i, value);
                   return true;
               });
    }
    bool notify_field(Address field) noexcept override {
        return field && guarded([&] { game<void(*)(Address)>(0x1517F10)(field); return true; });
    }
    bool notify_appended(Address field) noexcept override {
        return field && guarded([&] { game<void(*)(Address)>(0x44D1310)(field); return true; });
    }
    bool notify_removed(Address field, uint32_t index) noexcept {
        return field && guarded([&] {
            game<void(*)(Address, uint32_t)>(0x5E526E0)(field, index);
            return true;
        });
    }
    bool rebuild_items(Address items, uint32_t count, uint32_t focus) noexcept override {
        return items && guarded([&] {
            game<void(*)(Address, uint32_t, int32_t)>(0x230E4C0)(items + kMapVmFields, count, static_cast<int32_t>(focus));
            return true;
        });
    }
    bool bind_row(Address items, uint32_t index, uint32_t rel, uint32_t tmpl) noexcept override {
        return items && guarded([&] {
            using Bind = void(*)(Address, uint32_t, uint32_t, uint32_t, uint32_t);
            game<Bind>(0x230E230)(items + kMapVmFields, index, rel, index, tmpl);
            return true;
        });
    }
    Address resolve_handle(uint32_t handle) const noexcept override {
        Address object = 0;
        if (!(handle & 0x80000000u) || !guarded([&] {
            object = game<Address(*)(uint32_t)>(0x1540FD0)(handle);
            return true;
        })) return 0;
        return object;
    }
    Address source() const noexcept {
        const auto src = resolve_handle(session.handle);
        uint32_t type = 0;
        Address klass = 0, bytes = 0;
        return object_info(src, type, klass, bytes) && type == kMapRowSourceType &&
               bytes >= kMapSourceFilled + 1 ? src : 0;
    }
};

// Filter storage contains [visible rows, spare stock rows, stock array].
// The array itself roots the title's untouched storage through every GC.
// Never keep one of these views across a call that can allocate or notify.
struct Filters {
    Address field = 0, list = 0, storage = 0, original = 0;
    uint32_t count = 0, changes = 0, room = 0;
};
Address slot(Address array, uint32_t index) noexcept {
    return array + kMapVmArrayElements + 8ull * index;
}

bool isArray(const MapRowHeap& heap, Address a, uint32_t& room) noexcept {
    uint32_t type = 0;
    Address klass = 0, bytes = 0, tag = 0;
    return a && heap.object_info(a, type, klass, bytes) && type == kMapVmArrayType &&
           heap.read_u64(a + kMapVmArrayRefTagOffset, tag) && tag == kMapVmArrayRefTag &&
           heap.read_u32(a + kMapVmArrayLength, room);
}

bool readFilters(const MapRowHeap& heap, Address source, Filters& f) noexcept {
    f.field = source + kMapSourceRows;
    uint32_t type = 0;
    Address klass = 0, bytes = 0;
    if (!source || !heap.read_u64(f.field, f.list) || !f.list ||
        !heap.object_info(f.list, type, klass, bytes) || type != kMapRowListType ||
        !heap.read_u64(f.list + kMapVmListStorage, f.storage) ||
        !isArray(heap, f.storage, f.room) ||
        !heap.read_u32(f.list + kMapVmListCount, f.count) || f.count > f.room ||
        !heap.read_u32(f.list + kMapVmListChanges, f.changes)) return false;
    if (!session.capacity) return true;
    uint32_t originalRoom = 0;
    return f.room == session.capacity && f.count < f.room &&
           heap.read_u64(slot(f.storage, f.room - 1), f.original) &&
           isArray(heap, f.original, originalRoom) && originalRoom >= session.stock;
}

bool restoreFilters(MapRowHeap& heap, Address src) noexcept {
    if (!session.capacity) return true;
    Filters live{};
    if (!readFilters(heap, src, live) ||
        !heap.write_ref(live.list + kMapVmListStorage, live.original) ||
        !heap.write_u32(live.list + kMapVmListCount, session.stock) ||
        !heap.write_u32(live.list + kMapVmListChanges, live.changes + 1)) return false;
    session.capacity = 0;
    return true;
}

// The script's stock IDs stay stable even when visible positions change.
template<class H> bool installRows(H& heap, H& rollback, const std::vector<Tab>& tabs,
                                  const std::vector<uint32_t>& hidden, std::vector<Visible>& out) {
    if (session.installed) {
        out = session.visible;
        return true;
    }
    const auto src = heap.source();
    Filters list{};
    if (!readFilters(heap, src, list) || !list.count || list.count > kMaxStock)
        return fail("waiting for the native map filter rows");
    if (tabs.size() > kMaxCustom) return fail("too many map tabs");
    std::vector<Visible> next;
    std::vector<MapFilterRowSpec> add;
    std::vector<uint32_t> remove;
    const auto count = list.count;
    std::vector<uint64_t> pictures;
    next.reserve(count + tabs.size());
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t key = 0;
        if (!map_filter_row_key(heap, src, i, key))
            return fail("unreadable stock tab");
        Address wrapper = 0, item = 0, picture = 0;
        uint32_t id = 0;
        if (!heap.read_u64(slot(list.storage, i), wrapper) || !wrapper ||
            !heap.read_u64(wrapper + kMapVmFields, item) || !item ||
            !heap.read_u32(item + kMapFilterRowId, id) || id != i ||
            !heap.read_u64(item + kMapFilterRowPicture, picture))
            return fail("unreadable or reordered stock tab");
        pictures.push_back(picture);
        if (std::find(hidden.begin(), hidden.end(), key) != hidden.end())
            remove.push_back(i);
        else
            next.push_back({i, key, -1});
    }
    for (const auto& tab : tabs) {
        if (!tab.label) return fail("empty tab label");
        next.push_back({count + static_cast<uint32_t>(add.size()), tab.label, static_cast<int>(add.size())});
        // A stock glyph is a pair of words. Keep the texture dictionary
        // associated with it when Lua supplies the short image hash.
        auto picture = std::find_if(pictures.begin(), pictures.end(), [&](uint64_t id) {
            return static_cast<uint32_t>(id) == tab.picture;
        });
        add.push_back({tab.label, picture == pictures.end() ? tab.picture : *picture, tab.marked});
    }
    if (next.empty()) return fail("the map needs a visible tab");
    out.reserve(next.size());
    if (!add.empty() || !remove.empty()) {
        const auto room = count + static_cast<uint32_t>(add.size()) + 1;
        Address klass = 0, made = 0, wrapper = 0;
        uint32_t actual = 0;
        if (!heap.read_u64(list.storage + kMapVmArrayClass, klass) || !klass ||
            !heap.make_array(klass, room, made) || !isArray(heap, made, actual) || actual != room ||
            !readFilters(heap, heap.source(), list) || list.count != count)
            return fail("could not allocate the map filter array");
        for (uint32_t i = 0; i < count; ++i) {
            if (!heap.read_u64(slot(list.storage, i), wrapper) || !wrapper ||
                !heap.set_element(made, i, wrapper)) return fail("could not retain a stock tab");
        }
        if (!heap.set_element(made, room - 1, list.storage) ||
            !heap.write_ref(list.list + kMapVmListStorage, made))
            return fail("could not install the map filter array");
        session.stock = count;
        session.capacity = room;
        struct Rollback {
            H& h;
            bool committed = false;
            ~Rollback() {
                if (!committed) {
                    map_tint::close();
                    restoreFilters(h, h.source());
                }
            }
        } revert{rollback};
        const auto added = map_filter_rows_add(heap, rollback, [&] {
            auto current = heap.source();
            return current ? current + kMapSourceRows : 0;
        }, add, true);
        if (!added.ok) return fail(added.error.c_str());
        const auto staged = static_cast<uint32_t>(add.size());

        // Remove in reverse, so each index is still the title's original index.
        // Leave a valid wrapper past the new end for translated stock event IDs.
        for (auto it = remove.rbegin(); it != remove.rend(); ++it) {
            if (!readFilters(heap, heap.source(), list) || *it >= list.count)
                return fail("the map recreated its filters during installation");
            for (auto i = *it + 1; i < list.count + staged; ++i) {
                if (!heap.read_u64(slot(list.storage, i), wrapper) || !wrapper ||
                    !heap.set_element(list.storage, i - 1, wrapper))
                    return fail("could not shift a tab");
            }
            const auto last = list.count - 1;
            if (last + staged < count && (!heap.read_u64(slot(list.original, last + staged), wrapper) ||
                                 !wrapper || !heap.set_element(list.storage, last + staged, wrapper)))
                return fail("could not retain a translated tab");
            if (!heap.write_u32(list.list + kMapVmListCount, last) ||
                !heap.write_u32(list.list + kMapVmListChanges, list.changes + 1) ||
                !heap.notify_removed(list.field, *it)) return fail("could not hide a tab");
        }
        map_tint::open(next.size() - tabs.size(), tabs);
        // Native notifications are consumed asynchronously. Announcing the
        // old append index before removing an earlier tab loses that append.
        for (uint32_t i = 0; i < staged; ++i) {
            if (!readFilters(heap, heap.source(), list) || list.count != count - remove.size() + i ||
                !heap.write_u32(list.list + kMapVmListCount, list.count + 1) ||
                !heap.write_u32(list.list + kMapVmListChanges, list.changes + 1) ||
                !heap.notify_appended(list.field)) return fail("could not publish a map tab");
        }
        auto source = heap.source();
        if (!readFilters(heap, source, list) || list.count != next.size())
            return fail("map filter count changed while adding tabs");
        for (uint32_t i = 0; i < list.count; ++i) {
            uint32_t label = 0;
            if (!map_filter_row_key(heap, source, i, label) || label != next[i].label)
                return fail("map filter order changed while adding tabs");
        }
        revert.committed = true;
    }
    session.installed = true;
    session.visible = std::move(next);
    out = session.visible;
    return true;
}

template<class H, class F> bool deliverRows(H& heap, uint32_t required, const F& original) {
    if (!required || required > session.stock) return fail("invalid stock index");
    Filters live{};
    if (!session.capacity || !readFilters(heap, heap.source(), live) ||
        live.count != session.visible.size()) return fail("map filters changed");
    if (!heap.write_u32(live.list + kMapVmListCount, required)) return fail("cannot expose stock tab");
    // A listener can close the map or trigger collection. Re-resolve the
    // storage and avoid undoing a later mutation of the script's list.
    const auto handle = session.handle;
    original();
    Filters fresh{};
    if (session.handle == handle && session.capacity && readFilters(heap, heap.source(), fresh) &&
        fresh.changes == live.changes && fresh.count == required)
        heap.write_u32(fresh.list + kMapVmListCount, live.count);
    return true;
}

Address knownClass(std::atomic<Address>& cached, uint32_t type) noexcept {
    const auto p = cached.load();
    return p && protectedCall([&] { return at<uint32_t>(p + 0x18) == type; }) ? p : 0;
}

// A late join can miss the stock registration of group and heading classes.
// Inspect only the map source's own type table and its declared dependencies.
// Class iteration and index resolution match 0x3E09500 and 0x3E05912.
void declaredTypes(Address source, MapStripClasses& rows) noexcept {
    protectedCall([&] {
        constexpr unsigned stride = 0x88;
        const auto anchor = at<Address>(source);
        if (!anchor || at<uint32_t>(anchor + 0x18) != kMapRowSourceType) return false;
        const auto program = at<Address>(anchor + 0x50);
        if (!program) return false;
        const auto start = at<Address>(program + 0x30);
        const auto count = at<uint32_t>(program + 0x2C);
        if (!start || anchor < start || (anchor - start) % stride ||
            count > 32768 || (anchor - start) / stride >= count) return false;
        unsigned budget = 65536;
        auto inspect = [&](Address unit) {
            if (!unit) return;
            const auto first = at<Address>(unit + 0x30);
            const auto size = at<uint32_t>(unit + 0x2C);
            if (!first || size > 32768 || size > budget) return;
            budget -= size;
            for (unsigned i = 0; i < size; ++i) {
                const auto type = first + stride * i;
                const auto hash = at<uint32_t>(type + 0x18);
                if (hash != kMapEntryType && hash != kMapGroupType &&
                    hash != kMapSubHeadingType && hash != kMapSectionType) continue;
                if (at<Address>(type + 0x50) != unit || at<int32_t>(type + 0x6C) < 0) continue;
                const auto bytes = at<uint16_t>(type + 0x70);
                if (hash == kMapEntryType && !rows.entry && bytes >= kMapEntryBytes) rows.entry = type;
                if (hash == kMapGroupType && !rows.group && bytes >= kMapGroupBytes) rows.group = type;
                if (hash == kMapSubHeadingType && !rows.heading && bytes >= kMapSubHeadingBytes) rows.heading = type;
                if (hash == kMapSectionType && !rows.section && bytes >= kMapSectionBytes) rows.section = type;
            }
        };
        inspect(program);
        const auto ranges = at<Address>(program + 0x148);
        const auto n = at<uint32_t>(program + 0x144);
        if (!ranges || n > 1024) return false;
        for (unsigned i = 0; i < n && !(rows.entry && rows.group && rows.heading && rows.section); ++i) {
            const auto unit = at<Address>(ranges + 0x18ull * i);
            if (unit != program) inspect(unit);
        }
        return true;
    });
}

MapStripClasses classes(const MapRowHeap& heap, Address source) {
    MapStripClasses found{knownClass(entryClass, kMapEntryType),
                          knownClass(groupClass, kMapGroupType),
                          knownClass(headingClass, kMapSubHeadingType),
                          knownClass(sectionClass, kMapSectionType)};
    if (!found.entry || !found.group || !found.heading || !found.section) {
        map_marker_strip_harvest_classes(heap, source, found);
        if (!session.inspectedTypes && (!found.entry || !found.group || !found.heading || !found.section)) {
            session.inspectedTypes = true;
            declaredTypes(source, found);
        }
        if (found.entry) entryClass.store(found.entry);
        if (found.group) groupClass.store(found.group);
        if (found.heading) headingClass.store(found.heading);
        if (found.section) sectionClass.store(found.section);
    }
    return found;
}

bool completed(bool ok, const Heap& heap, const Heap& rollback) noexcept {
    if (heap.faulted || rollback.faulted) return false;
    if (ok) failure[0] = 0;
    return ok;
}
} // namespace

const char* init(uintptr_t image, uint32_t build, FaultHandler onFault) noexcept {
    if (!image || build != kBuild) return "unsupported native map heap layout";
    Address checking = 0;
    if (!protectedCall([&] { return verified(image, checking); })) {
        std::snprintf(failure, sizeof failure, "unexpected map layout at RVA 0x%llX",
                      static_cast<unsigned long long>(checking));
        return failure;
    }
    base = image;
    reportFault = onFault;
    disabled.store(false);
    return nullptr;
}

const char* error() noexcept { return failure; }
bool active() noexcept { return !disabled.load() && script.load(); }
bool owner() noexcept {
    const auto expected = script.load();
    return expected && !disabled.load() && currentScript() == expected;
}

void onType(void* cell) noexcept {
    if (!cell || disabled.load()) return;
    protectedCall([&] {
        const auto args = at<Address>(reinterpret_cast<Address>(cell));
        const auto object = args ? at<Address>(args) : 0;
        const auto typeClass = at<Address>(base + 0x9E24C90);
        if (!object || !typeClass) return false;
        // The binding accepts either an instance or a wrapped type.
        auto klass = at<Address>(object);
        if (klass == typeClass) {
            const auto named = at<Address>(object + 0x10);
            if ((named & 3) == 1) return false;
            klass = named & ~7ull;
        }
        if (!klass) return false;
        switch (at<uint32_t>(klass + 0x18)) {
            case kMapEntryType: entryClass.store(klass); break;
            case kMapGroupType: groupClass.store(klass); break;
            case kMapSubHeadingType: headingClass.store(klass); break;
            case kMapSectionType: sectionClass.store(klass); break;
        }
        return true;
    });
}

bool onRegister(void* cell) noexcept {
    failure[0] = 0;
    if (!cell || disabled.load()) return false;
    Address object = 0;
    if (!protectedCall([&] {
        const auto args = at<Address>(reinterpret_cast<Address>(cell));
        if (!args || at<uint32_t>(args) != kMapRowSourceName) return false;
        object = at<Address>(args + 8);
        return typeOf(object) == kMapRowSourceType;
    })) return false;

    const auto id = currentScript();
    if (!id) return fail("the map binding has no active script");
    const auto handle = registeredHandle(id);
    Heap heap;
    if (!handle || heap.resolve_handle(handle) != object)
        return fail("the map binding has no matching UI handle");
    session = {};
    session.handle = handle;
    script.store(id);
    failure[0] = 0;
    return true;
}

void onUnregister(void* cell) noexcept {
    if (!cell || !owner()) return;
    Address object = 0;
    if (!protectedCall([&] {
        const auto args = at<Address>(reinterpret_cast<Address>(cell));
        object = args ? at<Address>(args) : 0;
        return object && typeOf(object) == kMapRowSourceType;
    })) return;
    Heap heap;
    if (heap.source() != object) return;
    if (!session.writing && !session.laying) {
        restore();
        restoreFilters(heap, heap.source());
    }
    script.store(0);
    session = {};
}

bool refresh() noexcept {
    if (!owner() || session.writing || session.laying) return false;
    return protectedCall([&] {
        const auto lock = base + 0xAAD44E0;
        using LockFn = void(*)(Address);
        game<LockFn>(0x4B40)(lock);
        __try {
            game<void(*)()>(0x2B181A0)();
            game<void(*)()>(0x2B18100)();
        } __finally {
            game<LockFn>(0x4D9DAB0)(lock);
        }
        return true;
    }) || disable("map refresh failed at 0x2B181A0 or 0x2B18100");
}

unsigned observe() noexcept {
    if (!owner() || session.writing || session.laying) return 0;
    Heap heap;
    const auto src = heap.source();
    if (!src) return 0;
    auto c = classes(heap, src);
    return (c.entry ? 1u : 0u) | (c.group ? 2u : 0u) | (c.heading ? 4u : 0u) | (c.section ? 8u : 0u);
}

bool install(const std::vector<Tab>& tabs, const std::vector<uint32_t>& hidden,
             std::vector<Visible>& visible) noexcept {
    if (!owner() || session.writing || session.laying) return fail("outside the map script");
    Scope guard(session.writing);
    Heap heap, rollback;
    return completed(attempt([&] {
        return installRows(heap, rollback, tabs, hidden, visible);
    }), heap, rollback);
}

bool deliver(uint32_t requiredCount, void (*original)(const uint32_t*, const uint32_t*),
             const uint32_t* listener, const uint32_t* event) noexcept {
    if (!original || !requiredCount || requiredCount > session.stock) return fail("invalid stock index");
    if (requiredCount <= session.visible.size()) {
        original(listener, event);
        return true;
    }
    if (!owner()) return fail("outside the map script");
    if (session.writing || session.laying) return fail("map update in progress");
    Heap heap;
    return deliverRows(heap, requiredCount, [&] { original(listener, event); });
}

bool show(uint32_t category, uint32_t heading, const std::vector<Row>& rows,
          uint32_t focus, bool moved) noexcept {
    if (!owner() || session.writing || session.laying) return fail("outside the map script");
    if (rows.size() > 1024) return fail("too many legend entries");
    Scope guard(session.writing);
    Heap heap, rollback;
    return completed(attempt([&] {
        const auto src = heap.source();
        if (!src) return fail("the map source disappeared");
        std::vector<MapStripRow> entries;
        entries.reserve(rows.size());
        for (auto row : rows) {
            auto kind = MapStripRowKind::Heading;
            if (row.kind == Kind::Section) kind = MapStripRowKind::Section;
            if (row.kind == Kind::Marker) kind = MapStripRowKind::Marker;
            else if (row.kind == Kind::Group) kind = MapStripRowKind::Group;
            entries.push_back({kind, row.value, row.symbol});
        }
        const MapStripRequest request{classes(heap, src), category, heading,
                                      entries.data(), entries.size(), focus, moved};
        const auto result = map_marker_strip_show(heap, rollback, [&] { return heap.source(); },
                                                   session.shown, request);
        return result.ok || fail(result.error.c_str());
    }), heap, rollback);
}

bool restore() noexcept {
    if (!owner() || session.writing || session.laying) return false;
    if (!session.shown) return true;
    Scope guard(session.writing);
    Heap heap;
    return completed(attempt([&] {
        const auto result = map_marker_strip_give_back(heap, heap.source(), session.shown);
        return result.ok || fail(result.error.c_str());
    }), heap, heap);
}

bool realize(uintptr_t delegate, uint32_t first, uint32_t end) noexcept {
    if (!delegate || !owner() || session.laying || (!session.writing && !session.shown)) return false;
    Scope guard(session.laying);
    Heap heap;
    return attempt([&] {
        const auto src = heap.source();
        if (!src) return false;
        // The VM calls back synchronously during reset. Bind those descriptors
        // now, but defer any title-driven refills until after this call.
        const auto result = map_marker_strip_lay(heap, src, delegate, first, end);
        if (!result.ok) fail(result.error.c_str());
        const bool refilled = !session.writing && !result.laid &&
            (!result.ok || map_marker_strip_filled_by(heap, src, delegate));
        if (heap.faulted) return completed(false, heap, heap);
        return refilled;
    });
}
} // namespace map_heap
