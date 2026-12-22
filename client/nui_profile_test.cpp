// CPU-only trace logic, no game, Windows APIs, player data or external assets.
#include "nui_profile.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using nuiprof::Result;

static std::string fixture(uint32_t presents) {
    nuiprof::Ring<80> r;
    constexpr uint64_t hz = 1'000'000, start = hz;
    r.start(start);
    uint32_t prev = 0;
    for (uint32_t i = 0; i < presents; ++i) {
        const uint64_t now = start + (static_cast<uint64_t>(i) * hz) / presents + 50;
        const uint32_t picture = i * 8 / presents + 1;
        nuiprof::Sample s;
        s.begin = now;
        s.generation = 1;
        s.serial = picture;
        s.result = picture != prev ? Result::Fresh : Result::Repeat;
        s.present = now + 5;
        s.end = now + 6;
        if (s.result == Result::Fresh) {
            s.published = now - 20;
            s.take = now;
            s.copyBegin = now + 1;
            s.copyEnd = now + 2;
            s.recordBegin = now + 2;
            s.submit = now + 5;
            s.bytes = 32;
        }
        prev = picture;
        r.push(r.active(), s);
    }
    r.stop(start + hz);
    return nuiprof::json(r.trace(), hz);
}

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int main() {
    const auto fast = fixture(60), slow = fixture(8);
    CHECK(has(fast, "\"samples\":60") && has(fast, "\"fresh\":8,\"repeat\":52"));
    CHECK(has(slow, "\"samples\":8") && has(slow, "\"fresh\":8,\"repeat\":0"));
    CHECK(has(fast, "\"duration_us\":1000000") && has(slow, "\"duration_us\":1000000"));
    CHECK(has(fast, "\"publish_to_submit_us\":{\"samples\":8,\"p50\":25,\"p95\":25,\"p99\":25}"));
    CHECK(has(fast, "\"publish_to_take_us\":{\"samples\":8,\"p50\":20") && has(fast, "\"page_bytes\":256"));
    CHECK(has(slow, "\"record_submit_us\":{\"samples\":8,\"p50\":3"));
    CHECK(has(fast, "\"present_us\":{\"samples\":60,\"p50\":1"));
    CHECK(nuiprof::coalesced(1, 5) == 3 && nuiprof::coalesced(0, 100) == 0);
    CHECK(nuiprof::coalesced(15, 12) == 0 && nuiprof::coalesced(0xfffffffeu, 1) == 2);

    nuiprof::Ring<3> r;
    CHECK(!r.active());
    r.start(10);
    const auto first = r.active();
    nuiprof::Sample sample;
    sample.result = Result::Fence;
    sample.coalesced = 2;
    sample.replacedBeforeDraw = true;
    sample.hr = -1;
    for (uint64_t t : {11, 13, 12, 14}) {
        sample.begin = t;
        r.push(first, sample);
    }
    r.stop(25);
    r.push(first, sample);
    const auto saved = r.trace();
    CHECK(saved.overwritten == 1 && saved.samples.size() == 3);
    CHECK(saved.samples[0].begin == 12 && saved.samples[2].begin == 14);
    CHECK(saved.first == 10 && saved.last == 25);
    const auto clip = nuiprof::json(saved, 1000);
    CHECK(has(clip, "\"fence_wait\":3") && has(clip, "\"present_non_ok\":3"));
    CHECK(has(clip, "\"coalesced\":6") && has(clip, "\"replaced_before_draw\":3"));
    CHECK(has(clip, "\"publish_to_take_us\":null"));
    r.start(100);
    CHECK(first != r.active());
    r.push(first, sample);  // a Present finishing across stop + start must not pollute the new capture
    sample.result = Result::Ignore;
    r.push(r.active(), sample);  // another swap chain / test Present
    r.stop(101);
    CHECK(r.trace().samples.empty() && r.trace().overwritten == 0);
    std::puts("NUI profile: 60 Presents / 8 fresh / 52 repeat vs 8 Presents / 8 fresh / 0 repeat; retention and timing PASS");
}
