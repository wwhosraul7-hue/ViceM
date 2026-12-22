// A resource's request is only a hint; replicate a scenario after the game confirms it.
#pragma once
#include <cstdint>

namespace activity_choice {

inline uint32_t hint(uint32_t requested, bool samePed, uint32_t requestSeq, uint32_t sessionStartSeq) {
    return samePed && requestSeq != sessionStartSeq ? requested : 0;
}

struct Scenario {
    uint32_t hash = 0;
    bool usedHint = false;
};

template <typename ReadActive, typename Confirm>
Scenario choose(bool usingScenario, uint32_t hintHash, ReadActive&& readActive, Confirm&& confirm) {
    if (!usingScenario) return {};
    if (const uint32_t active = readActive()) return {active, false};
    if (hintHash && confirm(hintHash)) return {hintHash, true};
    return {};
}

}  // namespace activity_choice
