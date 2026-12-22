// Native map tab colours for game 1.0.2.1. Image layout and colour callback
// based on VISE by letilav0 (MIT, third_party/vise_map/LICENSE).
#include "map_tint.h"
#include "map_hooks.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <string_view>
#include <windows.h>

namespace map_tint {
namespace {
using namespace std::string_view_literals;
using Colour = void (*)(uintptr_t, uint32_t*);
using Panel = uintptr_t (*)(uintptr_t);
using Invalidate = void (*)(uintptr_t, uint32_t);
std::atomic<void*> colour{}, invalidate{};
std::atomic<bool> ready{}, active{};
uintptr_t base{};
Panel panel{};
void (*writeLine)(const char*){};
constexpr uintptr_t kImage = 0x619DBA0, kStripe = 0x61A0F90;
constexpr uint32_t kStripeColour = 0x291B1928, kGlyphColour = 0x067FA8F3;
constexpr uint32_t kColourDirty = 0x10;
constexpr unsigned limit = 7;

struct Sidebar {
    std::size_t stock;
    std::vector<map_heap::Tab> tabs;
};
std::atomic<std::shared_ptr<const Sidebar>> current;

// No game object survives a callback. Resolve a tab in the *visible* list
// after removals. The stable game ID and the icon hash alone are ambiguous.
struct Hit {
    uintptr_t stripe{};
    uint32_t icon = UINT32_MAX, highlight = UINT32_MAX;
};

template<class T> T read(uintptr_t p) noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(p), sizeof value);
    return value;
}

void disable(const char* reason) noexcept {
    active.store(false);
    if (ready.exchange(false) && writeLine) writeLine(reason);
}

Hit find(const Sidebar& view, uintptr_t e, bool glyph) noexcept {
    __try {
        const auto row = read<uintptr_t>(e + 0x70);
        if (!row || panel(row) != row || read<int>(row + 0x16C) != 5) return {};
        const auto parts = read<uintptr_t>(row + 0x170);
        if (!parts) return {};
        const auto stripe = read<uintptr_t>(parts);
        const auto image = read<uintptr_t>(parts + 2 * sizeof(uintptr_t));
        if (!stripe || !image || (glyph ? image : stripe) != e ||
            read<uintptr_t>(stripe) != base + kStripe || read<uintptr_t>(image) != base + kImage ||
            read<uintptr_t>(stripe + 0x70) != row || read<uintptr_t>(image + 0x70) != row)
            return {};

        const auto list = read<uintptr_t>(row + 0x70);
        if (!list || panel(list) != list) return {};
        const auto count = read<unsigned>(list + 0x16C);
        const auto rows = read<uintptr_t>(list + 0x170);
        // Append notifications can be consumed one at a time.
        if (!rows || count <= view.stock || count > view.stock + view.tabs.size()) return {};
        for (unsigned i = 0; i < count - view.stock; ++i) {
            if (read<uintptr_t>(rows + (view.stock + i) * sizeof(uintptr_t)) != row) continue;
            const auto& tab = view.tabs[i];
            const auto picture = read<uint64_t>(image + 0x198);
            // During an initial stripe paint the image may still be empty.
            // A later picture update requests a fresh colour pass for both.
            if (picture && (tab.picture > UINT32_MAX ? picture : uint32_t(picture)) != tab.picture) return {};
            return {stripe, tab.iconColor, tab.marked ? tab.highlightColor : UINT32_MAX};
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("tab colours disabled after a UI hierarchy fault at 0x593240");
    }
    return {};
}

uint32_t convert(uint32_t rgb, uint32_t native) noexcept {
    return (native & 0xFF000000u) | ((rgb & 255) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 255);
}

// Check the common path before taking a snapshot. Restrict tinting to
// the two widgets of a sidebar row. Most UI elements never need a lookup.
bool relevant(uintptr_t e, bool& glyph, bool pictureChange) noexcept {
    __try {
        const auto vt = read<uintptr_t>(e);
        glyph = vt == base + kImage;
        if (pictureChange) return glyph;
        if (!glyph && vt != base + kStripe) return false;
        return read<uint32_t>(e + 0x13C) == (glyph ? kGlyphColour : kStripeColour);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable(pictureChange ? "tab colours disabled after an image fault at 0x22CA5A6"
                              : "tab colours disabled after a widget fault at 0x591A70");
        return false;
    }
}

void tint(uint32_t* out, uint32_t rgb) noexcept {
    __try { *out = convert(rgb, *out); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("tab colours disabled after a colour access fault at 0x591A70");
    }
}

void refreshStripe(Invalidate dirty, uintptr_t stripe) noexcept {
    __try { dirty(stripe, kColourDirty); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("tab colours disabled after a stripe refresh fault at 0x76C100");
    }
}

void onColour(uintptr_t e, uint32_t* out) noexcept {
    reinterpret_cast<Colour>(colour.load())(e, out);
    if (!active.load(std::memory_order_acquire) || !e || !out) return;
    bool glyph = false;
    if (!relevant(e, glyph, false)) return;
    const auto view = current.load();
    if (!view) return;
    const auto match = find(*view, e, glyph);
    const auto rgb = glyph ? match.icon : match.highlight;
    if (rgb != UINT32_MAX) tint(out, rgb);
}

// Rebinding a picture normally invalidates only the texture. A reused row
// also needs a fresh colour pass even if focus never reaches this tab.
void onPictureChange(uintptr_t e, uint32_t flags) noexcept {
    const auto dirty = reinterpret_cast<Invalidate>(invalidate.load());
    uintptr_t stripe = 0;
    bool glyph = false;
    if (active.load(std::memory_order_acquire) && e && relevant(e, glyph, true)) {
        if (const auto view = current.load()) {
            const auto match = find(*view, e, true);
            if (match.stripe) {
                flags |= kColourDirty;
                stripe = match.stripe;
            }
        }
    }
    dirty(e, flags);
    if (stripe) refreshStripe(dirty, stripe);
}

template<size_t N> bool check(uintptr_t address, const char (&bytes)[N]) noexcept {
    __try { return std::memcmp(reinterpret_cast<void*>(address), bytes, N - 1) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

const char* layout(uintptr_t image) noexcept {
    if (!check(image + 0x593240, "\x56\x57\x48\x83\xEC\x28\x48\x8D\x7C\x24\x24\x48\x89\xCE\x48\x89\xF9"))
        return "tab colour check failed at 0x593240";
    if (!check(image + 0x76C100, "\x56\x57\x53\x48\x83\xEC\x20\x8B\x81\x4C\x01\x00\x00\x48\x89\xCE\x89\xD7"))
        return "tab colour check failed at 0x76C100";
    if (!check(image + 0x22CA59E, "\x48\x89\xF1\xBA\x00\x02\x00\x00"))
        return "tab colour check failed at 0x22CA59E";
    if (!check(image + 0x132B60D, "\x48\x8D\x05\x8C\x25\xE7\x04"))
        return "tab colour check failed at 0x132B60D";
    if (!check(image + 0x13B889D, "\x48\x8B\x96\x98\x01\x00\x00\x49\x89\xD8\xE8\xA4\x00\x00\x00"))
        return "tab colour check failed at 0x13B889D";
    return nullptr;
}
} // namespace

const char* init(uintptr_t image, uint32_t build, void (*log)(const char*)) noexcept {
    if (ready) return nullptr;
    if (!image || image > UINTPTR_MAX - 0xB06D000 || build != 1794606036u) return "unsupported game build";
    if (auto* error = layout(image)) return error;
    base = image;
    writeLine = log;
    panel = reinterpret_cast<Panel>(base + 0x593240);
    constexpr auto tint = "\x56\x57\x48\x83\xEC\x38\x48\x89\xD6\x48\x89\xCF"sv;
    if (auto* error = map_hooks::detour(image, build, 0x591A70, tint, reinterpret_cast<void*>(onColour), colour))
        return error;
    if (auto* error = map_hooks::redirect(image, build, 0x22CA5A6, 0x76C100,
                                          reinterpret_cast<void*>(onPictureChange), invalidate))
        return error;
    ready = true;
    return nullptr;
}
bool available() noexcept { return ready.load(); }
void close() noexcept {
    active = false;
    current.store(nullptr);
}

void open(std::size_t stock, const std::vector<map_heap::Tab>& tabs) {
    close();
    if (!ready || stock > 32 || tabs.size() > limit) return;
    for (const auto& tab : tabs) {
        if (tab.iconColor == UINT32_MAX && (!tab.marked || tab.highlightColor == UINT32_MAX)) continue;
        auto view = std::make_shared<Sidebar>();
        view->stock = stock;
        view->tabs = tabs;
        current.store(std::move(view));
        active = true;
        break;
    }
}
} // namespace map_tint
