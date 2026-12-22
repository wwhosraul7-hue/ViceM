// Bounded, per-frame drawing requests from client resources.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace resource_draw {

constexpr size_t kMaxCalls = 256;
constexpr size_t kMaxTextBytes = 256;

struct Command {
    enum Kind { Text, Rect } kind;
    std::string resource, text;
    float x = 0, y = 0, width = 0, height = 0, size = 0, alpha = 1;
    uint32_t colour = 0;
    int align = 0;
};

inline bool inRange(double value, double min, double max) {
    return std::isfinite(value) && value >= min && value <= max;
}

class Frame {
public:
    void begin() { commands_.clear(); calls_ = 0; }
    void clear() { commands_.clear(); }
    bool reserve() {
        if (calls_ >= kMaxCalls) return false;
        ++calls_;
        return true;
    }
    void add(Command command) { commands_.push_back(std::move(command)); }
    void remove(const std::string& resource) {
        commands_.erase(std::remove_if(commands_.begin(), commands_.end(),
                                       [&](const Command& c) { return c.resource == resource; }), commands_.end());
    }
    const std::vector<Command>& commands() const { return commands_; }

private:
    size_t calls_ = 0;
    std::vector<Command> commands_;
};

}  // namespace resource_draw
