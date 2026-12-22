#include "player_spawn.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace player_spawn;

void check(bool condition, const char* what) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", what); std::exit(1); }
}

int main() {
    Stamp current;
    current.begin(41);
    check(complete(current, current, true, false) == Outcome::waiting, "unfinished job cannot publish");
    check(complete(current, current, true, true) == Outcome::adopt, "matching completed job publishes");
    Stamp requested = current;
    current.newAppearance();
    check(complete(requested, current, true, true) == Outcome::discard, "slow model A cannot replace model B");
    requested = current;
    check(complete(requested, current, false, true) == Outcome::discard, "despawn while loading");
    current.begin(42);
    check(complete(requested, current, true, true) == Outcome::discard, "same id may re-enter in the same frame");
    requested = current;
    current.revived();
    check(complete(requested, current, true, true) == Outcome::discard, "completion from previous life");
    check(complete({}, {}, true, true) == Outcome::discard, "unbound occurrence cannot publish");
    check(complete(current, current, true, true) == Outcome::adopt, "replacement once its own job completes");

    requested = current;
    for (int i = 0; i < 3; ++i) current.timeout();
    check(!current.useFallback(), "transient timeout cannot blacklist the desired model");
    current.timeout();
    check(current.useFallback(), "bounded wait keeps a visible fallback");
    check(complete(requested, current, true, true) == Outcome::adopt, "retry count is not a new appearance");
    current.newAppearance();
    check(!current.useFallback(), "new appearance reopens model loading");
    current.begin(43);
    check(!current.useFallback(), "network id reuse does not inherit timeouts");

    Models models;
    std::vector<uint64_t> requests;
    auto request = [&requests](uint64_t m) { requests.push_back(m); };
    for (uint64_t i = 1; i <= 4; ++i)
        check(models.poll(i, false, 100, request) == Load::queued, "new unloaded model");
    check(models.poll(5, false, 100, request) == Load::queued && requests.size() == 4,
          "unloaded model cannot exceed four active requests");
    check(models.poll(6, true, 100, request) == Load::ready, "ready model bypasses slow requests");
    check(models.poll(1, false, 110, request) == Load::queued && requests.size() == 4,
          "same model shares existing request");
    check(models.poll(1, false, 1100, request) == Load::queued && requests.size() == 5,
          "a still-loading model is requested again at most once per second");
    check(models.poll(1, true, 1101, request) == Load::ready, "completed model frees request slot");
    check(models.poll(5, false, 1102, request) == Load::queued && requests.size() == 6,
          "freed request slot used by another model");
    check(models.poll(2, false, 15100, request) == Load::retry, "timeout does not blacklist");
    check(models.poll(7, false, 15101, request) == Load::queued && requests.size() == 7,
          "abandoned pending request expires");
    check(models.poll(2, true, 15102, request) == Load::ready, "timeout does not prevent later readiness");

    std::puts("player_spawn_test: lifecycle and bounded streaming passed");
}
