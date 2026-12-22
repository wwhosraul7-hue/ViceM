#pragma once

#include "map_categories.h"
#include "map_heap.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

// The Lua registry contains no game addresses. An open map uses a value
// snapshot so its visible indexes remain meaningful until the next opening.
namespace map_categories {
using map_heap::Kind;
using map_heap::Row;

inline uint32_t stock(std::string_view id) {
    constexpr std::pair<std::string_view, uint32_t> titles[] = {
        {"personal", 0x1458B7E2}, {"story", 0x4A49FFAF}, {"robberies", 0xC0755247},
        {"activities", 0x573A3700}, {"vehicles", 0xA72CADE0}, {"weapons", 0xC7F1B067},
        {"clothing", 0x438A83E9}, {"food", 0xF9F36253}
    };
    for (auto& pair : titles) if (pair.first == id) return pair.second;
    return 0;
}

inline bool validId(std::string_view id) {
    if (id.empty() || id.size() > 48 || stock(id)) return false;
    for (unsigned char c : id)
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '_' && c != '-' && c != '.') return false;
    return true;
}

struct Item {
    Row row;
    uint32_t child = 0;
};

struct Category {
    Owner owner;
    std::string id;
    uint32_t parent, label, icon;
    bool visible = true;
    bool marked = false;
    uint32_t iconColor = kDefaultColor;
    uint32_t highlightColor = kDefaultColor;
    std::vector<Item> items{};
};

constexpr uint32_t kDefaultTabIcon = 0x0968CE4Au;

struct Catalog {
    using Label = uint32_t (*)(std::string_view);
    std::map<uint32_t, Category> nodes;
    std::map<Owner, std::set<uint32_t>> hidden;
    uint32_t next = 1;

    uint32_t find(Owner owner, std::string_view id) const {
        for (auto& [key, node] : nodes)
            if (node.owner == owner && node.id == id) return key;
        return 0;
    }

    void forget(Owner owner, int handle) {
        for (auto& [key, node] : nodes) {
            if (node.owner != owner) continue;
            std::erase_if(node.items, [handle](const Item& item) {
                return item.row.kind == Kind::Marker && item.row.value == static_cast<uint32_t>(handle);
            });
        }
    }

    void release(Owner owner) {
        std::erase_if(nodes, [owner](const auto& pair) { return pair.second.owner == owner; });
        hidden.erase(owner);
    }

    void drop(uint32_t key) {
        auto it = nodes.find(key);
        if (it == nodes.end()) return;
        auto& node = it->second;
        if (node.parent) {
            auto& siblings = nodes.at(node.parent).items;
            std::erase_if(siblings, [key](const Item& item) { return item.child == key; });
        }
        // Children were created after their parent. Erase descendants in one pass.
        std::set<uint32_t> removed{key};
        for (; it != nodes.end();) {
            if (key == it->first || removed.count(it->second.parent)) {
                removed.insert(it->first);
                it = nodes.erase(it);
            } else ++it;
        }
    }

    const char* edit(const Request& r, Label label) {
        if (!r.owner) return "invalid_owner";
        if (r.action == Action::Tab && !r.parent.empty()) return "invalid_parent";
        const uint32_t key = find(r.owner, r.id);
        const uint32_t parent = find(r.owner, r.parent);
        if (r.action == Action::Icon || r.action == Action::Highlight ||
            r.action == Action::IconColor || r.action == Action::HighlightColor) {
            if (!key) return "unknown_category";
            auto& target = nodes.at(key);
            if (target.parent) return "not_tab";
            if (r.action == Action::Icon) target.icon = r.icon ? r.icon : kDefaultTabIcon;
            else if (r.action == Action::Highlight) target.marked = r.marked;
            else {
                const bool icon = r.action == Action::IconColor;
                const uint32_t color = icon ? r.iconColor : r.highlightColor;
                if (color > 0xFFFFFFu && color != kDefaultColor) return "invalid_color";
                if (icon) target.iconColor = color;
                else target.highlightColor = color;
            }
            return nullptr;
        }
        if (r.action == Action::Visibility) {
            if (uint32_t native = stock(r.id)) {
                if (r.visible) {
                    auto it = hidden.find(r.owner);
                    if (it != hidden.end()) {
                        it->second.erase(native);
                        if (it->second.empty()) hidden.erase(it);
                    }
                } else hidden[r.owner].insert(native);
                return nullptr;
            }
            if (!key) return "unknown_category";
            nodes.at(key).visible = r.visible;
            return nullptr;
        }
        if (r.action == Action::Remove) {
            if (!key) return "unknown_category";
            drop(key);
            return nullptr;
        }
        if (r.action == Action::Assign) {
            if (r.handle <= 0) return "invalid_handle";
            if (!r.parent.empty() && !parent) return "unknown_parent";
            if (parent) {
                auto& items = nodes.at(parent).items;
                for (auto& item : items)
                    if (item.row.kind == Kind::Marker && item.row.value == static_cast<uint32_t>(r.handle))
                        return nullptr;
                if (items.size() >= 128) return "row_limit";
            }
            forget(r.owner, r.handle);
            if (parent) nodes.at(parent).items.push_back({{Kind::Marker, static_cast<uint32_t>(r.handle)}});
            return nullptr;
        }
        if (r.action != Action::Tab) {
            if (!parent) return "unknown_parent";
            if (nodes.at(parent).items.size() >= 128) return "row_limit";
        }
        if (r.action != Action::Heading) {
            if (!validId(r.id)) return "invalid_id";
            if (key) return "duplicate_id";
            if (nodes.size() >= 128 || !next) return "category_limit";
            if (r.action == Action::Group && nodes.at(parent).parent) return "group_depth";
            if (r.action == Action::Tab &&
                std::count_if(nodes.begin(), nodes.end(), [](const auto& n){ return !n.second.parent; }) >= 7)
                return "tab_limit";
        }
        if (r.text.empty() || r.text.size() > 64 || r.text.find_first_not_of(' ') == std::string_view::npos)
            return "invalid_label";
        uint32_t text = label(r.text);
        if (!text) return "invalid_label";
        if (r.action == Action::Heading) {
            nodes.at(parent).items.push_back({{Kind::Section, text}});
            return nullptr;
        }
        const uint32_t number = next++;
        nodes.emplace(number, Category{r.owner, std::string(r.id), parent, text,
                                       r.icon ? r.icon : kDefaultTabIcon});
        if (parent) nodes.at(parent).items.push_back({{Kind::Group, text}, number});
        return nullptr;
    }

    // Only keep headings with a following, visible target in the same section.
    std::vector<Item> list(uint32_t key) const {
        std::vector<Item> out;
        const auto& node = nodes.at(key);
        if (!node.visible) return out;
        if (node.parent) out.push_back({{Kind::Heading, node.label}});
        uint32_t section = 0;
        for (auto item : node.items) {
            if (item.row.kind == Kind::Section) { section = item.row.value; continue; }
            if (item.child && list(item.child).empty()) continue;
            if (section) out.push_back({{Kind::Section, section}});
            section = 0;
            out.push_back(item);
        }
        if (node.parent && out.size() == 1) out.clear();
        return out;
    }
};

inline bool selectable(Kind kind) { return kind == Kind::Marker || kind == Kind::Group; }

struct Navigation {
    uint32_t root = 0, group = 0, focus = 0, saved = 0;
    bool inside = false;
    std::vector<Item> items;
    uint32_t current() const { return group ? group : root; }
    uint32_t child() const { return focus < items.size() ? items[focus].child : 0; }

    void open(const Catalog& data, uint32_t tab) {
        root = tab;
        inside = false;
        group = saved = 0;
        items = data.list(tab);
        focus = 0;
        while (focus < items.size() && !selectable(items[focus].row.kind)) ++focus;
    }

    bool enter(const Catalog& data) {
        uint32_t target = child();
        if (!target || group) return false;
        auto rows = data.list(target);
        if (rows.empty()) return false;
        saved = focus;
        group = target;
        inside = true;
        items = std::move(rows);
        focus = 0;
        while (focus < items.size() && !selectable(items[focus].row.kind)) ++focus;
        return true;
    }

    bool back(const Catalog& data) {
        if (!group) return false;
        items = data.list(root);
        group = 0;
        focus = saved;
        return true;
    }

    void move(uint32_t index) {
        if (index >= items.size()) return;
        if (!selectable(items[index].row.kind)) {
            const int direction = index == 0 && focus + 1 == items.size() ? 1 : index < focus ? -1 : 1;
            int dest = static_cast<int>(index);
            for (size_t i = 0; i < items.size(); ++i) {
                dest = (dest + direction + static_cast<int>(items.size())) % static_cast<int>(items.size());
                if (selectable(items[dest].row.kind)) { focus = static_cast<uint32_t>(dest); break; }
            }
        } else focus = index;
    }
};
} // namespace map_categories
