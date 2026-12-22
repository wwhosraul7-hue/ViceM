// Native pause-map integration for game build 1.0.2.1.
// Event and data binding layout based on VISE by letilav0 (MIT, third_party/vise_map/LICENSE).
#include "map_categories.h"
#include "map_catalog.h"
#include "map_hooks.h"
#include "map_text.h"
#include "map_tint.h"
#include "blip_legend.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <mutex>

namespace map_categories {
namespace {
using namespace std::string_view_literals;
using Binding = void (*)(void*, void*);
using Event = void (*)(const uint32_t*, const uint32_t*);
using Invoke = void (*)(void*);
constexpr uint32_t kFocus = 0x984750E7, kChoose = 0xB841988C;
constexpr uint32_t kMenu = 0x2992CAE8, kRows = 0x612EC968, kQueue = 0x7EE5DFB9;
constexpr uint32_t kRight = 0x79B7A4BC, kLeft = 0x37418674, kBack = 0x48DA7A6D;

std::atomic<void*> addSource{}, dropSource{}, addType{}, visit{}, deliver{}, invoke{};
std::atomic<bool> ready{}, watching{}, pending{};
Log writeLine = nullptr;
std::mutex catalogLock;
Catalog catalog;
std::recursive_mutex ui;

void trace(const char* fmt, ...) {
    if (!writeLine) return;
    char line[320]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    writeLine(line);
}

// The pause-map searches return a filter tree. Give the game a permanent
// tree for our page, preserving its own always-visible marker set. At the
// custom leaf we have the actual blip, including its full generation handle.
// Nothing is written to a blip, the game's style records or its context stack.
struct Filter {
    uint32_t key{}, rule{};
    const uint32_t* sprites{};
    uint16_t count{}, room{};
    uint32_t padding{};
    const Filter* children{};
    uint16_t numChildren{}, childCapacity{};
    uint32_t reserved{};
};
static_assert(sizeof(Filter) == 0x28);
constexpr uint32_t kCustom = 0x564D464C;
constexpr Filter children[] = {{0, 0x1C2B877D}, {0, kCustom}};
constexpr Filter showPins{kCustom, 0, nullptr, 0, 0, 0, children, 2, 2};
constexpr Filter highlightPins{kCustom, kCustom};
struct Selection {
    std::vector<uint32_t> keys;
};
std::atomic<std::shared_ptr<const Selection>> selected;
std::atomic<bool> filtering{};
std::atomic<void*> queries[4]{}, checkPin{};
void clearSelection() {
    filtering.store(false);
    selected.store(nullptr);
}

void pauseIntegration(const char* at) noexcept;

// Keep SEH in leaf functions, separate from the shared selection lifetime.
bool publishFilter(const Filter** out, const Filter* value) noexcept {
    __try {
        *out = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool pinHandle(uintptr_t pin, uint32_t& handle) noexcept {
    __try {
        handle = blip_legend::detail::read<uint32_t>(pin + 0x140);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

template<unsigned index>
uint8_t search(const void* table, uint16_t count, uint32_t group, uint32_t key, const Filter** out) noexcept {
    if (out && filtering.load(std::memory_order_relaxed) && selected.load()) {
        if (publishFilter(out, index == 3 ? &highlightPins : &showPins)) return 1;
        pauseIntegration("map filter result write failed (0x22DDED0)");
        return 0;
    }
    using Search = uint8_t (*)(const void*, uint16_t, uint32_t, uint32_t, const Filter**);
    return reinterpret_cast<Search>(queries[index].load())(table, count, group, key, out);
}

uint8_t matchesPin(const void* data, uintptr_t pin, const Filter* node) noexcept {
    if (node == &children[1] || node == &highlightPins) {
        const auto view = selected.load();
        if (!view || !pin) return 0;
        uint32_t id = 0;
        if (!pinHandle(pin, id)) {
            pauseIntegration("map pin read failed at 0x22AD500 (+0x140)");
            return 0;
        }
        return std::binary_search(view->keys.begin(), view->keys.end(), id);
    }
    using Match = uint8_t (*)(const void*, uintptr_t, const Filter*);
    return reinterpret_cast<Match>(checkPin.load())(data, pin, node);
}

void collect(const Catalog& data, uint32_t key, Selection& view) {
    const auto& node = data.nodes.at(key);
    if (!node.visible) return;
    for (const auto& item : node.items) {
        if (item.child) collect(data, item.child, view);
        if (item.row.kind == Kind::Marker) view.keys.push_back(item.row.value);
    }
}

struct Opening {
    Catalog data;
    std::vector<uint32_t> ids;
    std::vector<map_heap::Visible> sidebar;
    Navigation nav;
    bool installed = false, drawing = false, changed = false;
    bool firstFocus = false, refocus = false, returnStock = false;
    unsigned attempts = 0, templates = 0;
    bool warnedTranslation = false;
    uint32_t preview = 0;
};
Opening opened;
struct Drawing {
    Drawing() { opened.drawing = true; }
    ~Drawing() { opened.drawing = false; }
};

void resetOpening() {
    map_tint::close();
    clearSelection();
    pending = false;
    watching = false;
    opened = {};
}

void pauseIntegration(const char* at) noexcept {
    if (!ready.exchange(false)) return;
    map_tint::close();
    watching = false;
    pending = false;
    clearSelection();
    trace("native categories disabled: %s", at);
}

// Use the native map binding only on its owning script thread. A queued
// event contains no VM object references and may originate on another thread.
void install() {
    auto& s = opened;
    std::vector<map_heap::Tab> tabs;
    s.ids.clear();
    for (auto& [key, node] : s.data.nodes) {
        if (node.parent || !node.visible || s.data.list(key).empty()) continue;
        s.ids.push_back(key);
        tabs.push_back({node.label, node.icon, node.marked, node.iconColor, node.highlightColor});
    }
    std::vector<uint32_t> masks;
    for (auto& [who, hidden] : s.data.hidden) masks.insert(masks.end(), hidden.begin(), hidden.end());
    if (tabs.empty() && masks.empty()) {
        s.installed = true;
        return;
    }
    Drawing during;
    if (!map_heap::install(tabs, masks, s.sidebar)) {
        if (!ready) return;
        pending = ++s.attempts < 16;
        if (!pending) trace("sidebar skipped: %s", map_heap::error());
        return;
    }
    s.installed = true;
}

void process() {
    auto& s = opened;
    if (s.drawing || !watching || !map_heap::active() || !map_heap::owner()) return;
    pending = false;
    if (!s.firstFocus) return;
    if (s.templates != 15) {
        s.templates = map_heap::observe();
        if (!ready) return;
    }
    if (!s.installed) {
        install();
        return;
    }
    Drawing during;
    if (s.returnStock) {
        if (!map_heap::restore() && ready) trace("restore: %s", map_heap::error());
        if (!ready) return;
        if (!map_heap::refresh() && ready) trace("stock map refresh unavailable");
        s.returnStock = false;
    }
    if (!ready || !s.nav.root || !s.changed) return;
    s.changed = false;
    auto& nav = s.nav;
    const auto& cat = s.data.nodes.at(nav.root);
    std::vector<Row> rows;
    for (auto item : nav.items) {
        if (item.child) {
            for (const auto& member : s.data.nodes.at(item.child).items) {
                if (member.row.kind != Kind::Marker) continue;
                item.row.symbol = member.row.value;
                break;
            }
        }
        rows.push_back(item.row);
    }
    if (rows.empty() || !map_heap::show(nav.current(), cat.label, rows, nav.focus, s.refocus)) {
        if (ready) trace("strip skipped: tab=%u group=%u %s", nav.root, nav.group, map_heap::error());
        clearSelection();
        return;
    }
    s.refocus = false;
    const auto key = nav.inside && nav.child() ? nav.child() : nav.current();
    if (s.preview != key || !filtering) {
        auto view = std::make_shared<Selection>();
        collect(s.data, key, *view);
        std::sort(view->keys.begin(), view->keys.end());
        clearSelection();
        if (!view->keys.empty()) {
            selected.store(view);
            filtering = true;
            if (!map_heap::refresh() && ready) trace("map refresh unavailable");
        }
        s.preview = key;
    }
}

// The pause-map script can run without ever polling the phone message binding.
// This call runs with its frame and TLS in place, before the interpreter resumes.
void onVisit(void* thread) noexcept {
    static thread_local bool draining = false;
    if (pending.load(std::memory_order_relaxed) && ready && !draining && map_heap::owner()) {
        draining = true;
        try {
            std::lock_guard guard(ui);
            if (pending) process();
        } catch (...) { pauseIntegration("updating the map"); }
        draining = false;
    }
    reinterpret_cast<Invoke>(visit.load())(thread);
}

void onType(void* cell, void* context) noexcept {
    // The boolean return value may occupy the first argument's cell.
    if (ready) map_heap::onType(cell);
    reinterpret_cast<Binding>(addType.load())(cell, context);
}

void onRegister(void* cell, void* context) noexcept {
    reinterpret_cast<Binding>(addSource.load())(cell, context);
    if (!ready) return;
    try {
        std::lock_guard guard(ui);
        if (!map_heap::onRegister(cell)) {
            if (ready && *map_heap::error()) trace("registration: %s", map_heap::error());
            return;
        }
        resetOpening();
        {
            std::lock_guard lock(catalogLock);
            opened.data = catalog;
        }
        watching = !opened.data.nodes.empty() || !opened.data.hidden.empty();
        // The script enters the interpreter repeatedly while still appending
        // stock filters. Its first focus event marks the end of population.
        pending = false;
    } catch (...) { pauseIntegration("opening the map"); }
}

void onUnregister(void* cell, void* context) noexcept {
    if (ready && map_heap::active()) {
        std::lock_guard guard(ui);
        const bool activeBefore = map_heap::active();
        map_heap::onUnregister(cell);
        if (activeBefore && !map_heap::active()) resetOpening();
    }
    reinterpret_cast<Binding>(dropSource.load())(cell, context);
}

bool readEvent(const uint32_t* listener, const uint32_t* event, uint32_t* copy) noexcept {
    __try {
        if (!listener || !event || listener[-1] != kQueue) return false;
        std::memcpy(copy, event, 24);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void redraw(bool focus) {
    opened.refocus |= focus;
    opened.changed = true;
    pending = true;
}

// The game needs the stock index, while the sidebar emits the visible one.
// Consume only our custom list events. Keep stock buttons and navigation native.
bool handle(const uint32_t* listener, uint32_t* ev) {
    auto& s = opened;
    auto& nav = s.nav;
    const auto type = ev[0], index = ev[1], control = ev[2];
    if (s.drawing) return control == kMenu || control == kRows;
    if (control == kMenu && (type == kFocus || type == kChoose)) {
        if (!s.installed) {
            s.firstFocus = true;
            pending = true;
            return false;
        }
        // A stale event from the previous layout must never be treated as
        // a native filter. The stock script indexes its own array directly.
        if (index >= s.sidebar.size()) {
            if (!s.sidebar.empty() && !s.warnedTranslation) {
                s.warnedTranslation = true;
                trace("ignored stale sidebar index %u", index);
            }
            return !s.sidebar.empty();
        }
        const auto row = s.sidebar[index];
        if (row.custom >= 0) {
            if (static_cast<size_t>(row.custom) >= s.ids.size()) return true;
            const auto key = s.ids[row.custom];
            if (key != nav.root) {
                nav.open(s.data, key);
                redraw(true);
            }
            if (type == kChoose) nav.inside = true;
            return true;
        }
        if (nav.root) {
            clearSelection();
            nav = {};
            s.preview = 0;
            s.returnStock = true;
            pending = true;
        }
        if (row.id != index) {
            ev[1] = row.id;
            if (!map_heap::deliver(row.id + 1, reinterpret_cast<Event>(deliver.load()), listener, ev) &&
                ready && !s.warnedTranslation) {
                s.warnedTranslation = true;
                trace("skipped sidebar event %u -> %u: %s", index, row.id, map_heap::error());
            }
            return true;
        }
        return false;
    }
    if (!nav.root) {
        if (s.templates != 15 && control == kRows && type == kFocus) pending = true;
        return false;
    }
    if (control == kRows) {
        if (index >= nav.items.size()) return true;
        if (type == kFocus) {
            nav.move(index);
            if (nav.focus != index || nav.inside) redraw(nav.focus != index);
        } else if (type == kChoose && selectable(nav.items[index].row.kind)) {
            nav.move(index);
            if (nav.enter(s.data)) redraw(true);
        }
        return true;
    }
    if (type == kChoose && index == 1) {
        if (control == kRight) {
            if (nav.inside) {
                if (nav.enter(s.data)) redraw(true);
                return true;
            }
            nav.inside = true;
            redraw(true);
        } else if (control == kLeft || control == kBack) {
            if (nav.back(s.data)) {
                redraw(true);
                return true;
            }
            if (nav.inside) {
                nav.inside = false;
                redraw(false);
            }
        }
    }
    return false;
}

void onEvent(const uint32_t* listener, const uint32_t* event) noexcept {
    uint32_t words[6];
    bool first = false;
    if (watching && readEvent(listener, event, words)) {
        try {
            std::lock_guard guard(ui);
            if (watching && !opened.firstFocus && words[2] == kMenu &&
                (words[0] == kFocus || words[0] == kChoose)) {
                first = true;
            } else if (watching && handle(listener, words)) return;
        } catch (...) { pauseIntegration("handling a map event"); }
    }
    reinterpret_cast<Event>(deliver.load())(listener, event);
    if (first) {
        std::lock_guard guard(ui);
        if (watching && !opened.installed) {
            opened.firstFocus = true;
            pending = true;
        }
    }
}

struct Call { uint64_t* args; uint64_t* result; uint64_t count; };
bool delegateArgs(void* ptr, uint64_t (&args)[3]) noexcept {
    __try {
        const auto* cell = static_cast<const Call*>(ptr);
        if (!cell || !cell->args || cell->count != 0x100000003ULL) return false;
        std::memcpy(args, cell->args, sizeof args);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void onInvoke(void* cell) noexcept {
    uint64_t args[3]{};
    const bool check = watching && delegateArgs(cell, args);
    reinterpret_cast<Invoke>(invoke.load())(cell);
    if (!check) return;
    std::lock_guard guard(ui);
    if (watching && opened.nav.root && map_heap::owner() &&
        map_heap::realize(args[0], static_cast<uint32_t>(args[1]), static_cast<uint32_t>(args[2])) &&
        !opened.drawing)
        redraw(false);
}
} // namespace

const char* init(uintptr_t image, uint32_t build, Log log) noexcept {
    if (ready) return nullptr;
    if (!image || build != 1794606036u || !blip_legend::detail::base) return "unsupported map layout";
    writeLine = log;
    if (auto* why = map_heap::init(image, build, pauseIntegration)) return why;
    if (auto* why = map_text::init(image, build)) return why;
    using namespace map_hooks;
    constexpr auto binding = "\x56\x48\x83\xEC\x30\x83\x79\x10\x00\x48\x89\xCE"sv;
    if (auto* why = detour(image, build, 0x44CD140, binding, reinterpret_cast<void*>(onType), addType)) return why;
    if (auto* why = detour(image, build, 0x44CCEE0, binding, reinterpret_cast<void*>(onRegister), addSource)) return why;
    if (auto* why = detour(image, build, 0x44CE460, binding, reinterpret_cast<void*>(onUnregister), dropSource)) return why;
    if (auto* why = redirect(image, build, 0x3DE204F, 0x3DE2540, reinterpret_cast<void*>(onVisit), visit)) return why;
    if (auto* why = redirect(image, build, 0x547A705, 0xB449B0, reinterpret_cast<void*>(onEvent), deliver)) return why;
    if (auto* why = redirect(image, build, 0x2303B62, 0xB7B6B0, reinterpret_cast<void*>(onInvoke), invoke)) return why;
    constexpr auto check = "\x41\x56\x56\x57\x53\x48\x83\xEC\x28"sv;
    if (auto* why = detour(image, build, 0x22AD500, check, reinterpret_cast<void*>(matchesPin), checkPin)) return why;
    if (auto* why = redirect(image, build, 0x2B1822C, 0x22DDED0, reinterpret_cast<void*>(search<0>), queries[0])) return why;
    if (auto* why = redirect(image, build, 0x2B18297, 0x22DDED0, reinterpret_cast<void*>(search<1>), queries[1])) return why;
    if (auto* why = redirect(image, build, 0x2B182F5, 0x22DDED0, reinterpret_cast<void*>(search<2>), queries[2])) return why;
    if (auto* why = redirect(image, build, 0x2B18173, 0x22DDED0, reinterpret_cast<void*>(search<3>), queries[3])) return why;
    if (auto* why = map_tint::init(image, build, log)) trace("tab colours unavailable: %s", why);
    ready = true;
    trace("native categories ready");
    return nullptr;
}

const char* edit(const Request& r) noexcept {
    if (!ready) return "map_unavailable";
    if ((r.action == Action::IconColor || r.action == Action::HighlightColor) && !map_tint::available())
        return "color_unavailable";
    try {
        std::lock_guard lock(catalogLock);
        return catalog.edit(r, map_text::add);
    } catch (...) { return "map_storage"; }
}

void forget(Owner owner, int handle) noexcept {
    std::lock_guard lock(catalogLock);
    catalog.forget(owner, handle);
}

void release(Owner owner) noexcept {
    std::lock_guard lock(catalogLock);
    catalog.release(owner);
}
} // namespace map_categories
