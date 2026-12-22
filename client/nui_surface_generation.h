// A capture resize creates a new shared section. An announcement can outlive the section it names.
#pragma once
#include <cstdint>

namespace nuisurf {

class MissingSurface {
    uint64_t since = 0;
    bool waiting = false;

public:
    static constexpr uint64_t kGraceMs = 750;
    // Retry a missing name while the helper is publishing a new generation. Other failures still
    // fall back at once. Seeing another missing name does not start the clock over.
    bool retry(bool nameMissing, uint64_t now) {
        if (!nameMissing) return false;
        if (!waiting) {
            since = now;
            waiting = true;
        }
        return now - since < kGraceMs;
    }

    void mapped() { waiting = false; }
};

inline constexpr bool currentSurface(uint32_t announced, uint32_t mapped) {
    return announced != 0 && announced == mapped;
}

}  // namespace nuisurf
