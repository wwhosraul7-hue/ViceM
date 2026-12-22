// Fixed-size, local-only compositor trace. Writers never wait; only the console starts/stops/serializes.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nuiprof {

enum class Result : uint8_t { Ignore, NoPage, WaitingSurface, WaitingPicture, Busy, Fence, Failed, Fresh, Repeat, Count };
constexpr const char* kResults[] = {"ignored", "no_page", "waiting_surface", "waiting_picture", "render_busy",
                                     "fence_wait", "draw_failed", "fresh", "repeat"};
static_assert(std::size(kResults) == static_cast<size_t>(Result::Count));

struct Sample {
    uint64_t begin = 0, entered = 0, take = 0, published = 0;
    uint64_t textureBegin = 0, textureEnd = 0, copyBegin = 0, copyEnd = 0, recordBegin = 0, submit = 0, present = 0, end = 0;
    uint64_t bytes = 0;  // visible pixel bytes, not GPU row padding
    uint32_t generation = 0, serial = 0, coalesced = 0;
    int32_t hr = 0;
    bool replacedBeforeDraw = false;
    Result result = Result::Ignore;
};

// Only a gap in the same surface, with a known preceding sequence, is evidence of skipped publications.
inline uint32_t coalesced(uint32_t prev, uint32_t next) noexcept {
    const uint32_t gap = next - prev;
    return prev && next && gap && gap < 0x80000000u ? gap - 1 : 0;
}

template <size_t Capacity = 4096>
class Ring {
    static_assert(Capacity > 0);
public:
    uint32_t active() const noexcept { return token_.load(std::memory_order_acquire); }

    void start(uint64_t now) noexcept {
        lock();
        first_ = now;
        last_ = count_ = next_ = overwritten_ = 0;
        if (++epoch_ == 0) ++epoch_;
        token_.store(epoch_, std::memory_order_release);
        unlock();
    }

    void stop(uint64_t now) noexcept {
        if (!token_.exchange(0, std::memory_order_acq_rel)) return;
        lock();
        last_ = now;
        unlock();
    }

    void push(uint32_t token, const Sample& sample) noexcept {
        if (!token || token != active() || sample.result == Result::Ignore || guard_.test_and_set(std::memory_order_acquire))
            return;
        if (token == active()) {
            slots_[next_] = sample;
            next_ = (next_ + 1) % Capacity;
            if (count_ < Capacity) ++count_;
            else ++overwritten_;
        }
        unlock();
    }

    // Used only on the console thread, after stop; stale Presents can no longer write into this capture.
    struct Trace {
        uint64_t first = 0, last = 0, overwritten = 0;
        std::vector<Sample> samples;
    };
    Trace trace() const {
        Trace t{first_, last_, overwritten_, {}};
        t.samples.reserve(count_);
        for (size_t i = 0; i < count_; ++i)
            t.samples.push_back(slots_[(next_ + Capacity - count_ + i) % Capacity]);
        // Two game Presents can return in a different order from their call times.
        std::stable_sort(t.samples.begin(), t.samples.end(), [](const Sample& a, const Sample& b) { return a.begin < b.begin; });
        return t;
    }

private:
    void lock() noexcept { while (guard_.test_and_set(std::memory_order_acquire)) {} }
    void unlock() noexcept { guard_.clear(std::memory_order_release); }
    std::array<Sample, Capacity> slots_{};
    std::atomic<uint32_t> token_{0};
    std::atomic_flag guard_ = ATOMIC_FLAG_INIT;
    uint32_t epoch_ = 0;
    size_t count_ = 0, next_ = 0;
    uint64_t first_ = 0, last_ = 0, overwritten_ = 0;
};

// Keep optional measurements missing rather than turning unavailable clocks into zero-latency measurements.
inline uint64_t elapsed(uint64_t a, uint64_t b, uint64_t hz) {
    if (!a || b < a || !hz) return 0;
    const uint64_t t = b - a;
    return t / hz * 1'000'000 + t % hz * 1'000'000 / hz;
}

template <typename Trace>
std::string json(const Trace& t, uint64_t hz) {
    std::array<uint64_t, static_cast<size_t>(Result::Count)> counts{};
    uint64_t bytes = 0, coalescedCount = 0, replaced = 0, presentOther = 0;
    std::vector<uint64_t> age, copy, submit, present, take, texture;
    for (const auto& s : t.samples) {
        ++counts[static_cast<size_t>(s.result)];
        bytes += s.bytes;
        coalescedCount += s.coalesced;
        replaced += s.replacedBeforeDraw ? 1 : 0;
        if (s.hr != 0) ++presentOther;
        if (s.published && s.take >= s.published) take.push_back(elapsed(s.published, s.take, hz));
        if (s.result == Result::Fresh && s.published && s.submit >= s.published) age.push_back(elapsed(s.published, s.submit, hz));
        if (s.copyBegin && s.copyEnd >= s.copyBegin) copy.push_back(elapsed(s.copyBegin, s.copyEnd, hz));
        if (s.textureBegin && s.textureEnd >= s.textureBegin) texture.push_back(elapsed(s.textureBegin, s.textureEnd, hz));
        if (s.recordBegin && s.submit >= s.recordBegin) submit.push_back(elapsed(s.recordBegin, s.submit, hz));
        if (s.present && s.end >= s.present) present.push_back(elapsed(s.present, s.end, hz));
    }
    auto percentiles = [](std::vector<uint64_t>& v) {
        if (v.empty()) return std::string("null");
        std::sort(v.begin(), v.end());
        const auto p = [&](size_t n) { return std::to_string(v[((v.size() * n + 99) / 100) - 1]); };
        return "{\"samples\":" + std::to_string(v.size()) + ",\"p50\":" + p(50) + ",\"p95\":" + p(95) + ",\"p99\":" + p(99) + "}";
    };
    std::string out = "{\"displayTimeUnit\":\"ms\",\"otherData\":{\"app\":\"VI:MP\",\"side\":\"client\",\"nui\":{";
    out += "\"duration_us\":" + std::to_string(elapsed(t.first, t.last, hz)) + ",\"samples\":" + std::to_string(t.samples.size());
    out += ",\"overwritten\":" + std::to_string(t.overwritten) + ",\"page_bytes\":" + std::to_string(bytes);
    out += ",\"coalesced\":" + std::to_string(coalescedCount) + ",\"replaced_before_draw\":" + std::to_string(replaced) +
           ",\"present_non_ok\":" + std::to_string(presentOther);
    for (size_t i = 1; i < counts.size(); ++i) out += ",\"" + std::string(kResults[i]) + "\":" + std::to_string(counts[i]);
    out += ",\"publish_to_take_us\":" + percentiles(take) + ",\"publish_to_submit_us\":" + percentiles(age);
    out += ",\"texture_us\":" + percentiles(texture) + ",\"copy_us\":" + percentiles(copy) + ",\"record_submit_us\":" + percentiles(submit) + ",\"present_us\":" + percentiles(present);
    out += "}},\"traceEvents\":[{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":3,\"args\":{\"name\":\"NUI compositor (CPU)\"}}";
    for (const auto& s : t.samples) {
        const auto interval = [&](const char* name, uint64_t a, uint64_t b) {
            if (!a || a < t.first || b < a) return;
            out += ",{\"name\":\"" + std::string(name) + "\",\"cat\":\"nui\",\"ph\":\"X\",\"pid\":1,\"tid\":3,\"ts\":";
            out += std::to_string(elapsed(t.first, a, hz)) + ",\"dur\":" + std::to_string(elapsed(a, b, hz)) + "}";
        };
        interval("NUI before Present", s.entered, s.present);
        interval("Ensure page texture", s.textureBegin, s.textureEnd);
        interval("CPU page copy", s.copyBegin, s.copyEnd);
        interval("Record and submit", s.recordBegin, s.submit);
        interval("DXGI Present call", s.present, s.end);
        out += ",{\"name\":\"" + std::string(kResults[static_cast<size_t>(s.result)]) + "\",\"cat\":\"nui\",\"ph\":\"i\",\"s\":\"t\",\"pid\":1,\"tid\":3,\"ts\":";
        out += std::to_string(elapsed(t.first, s.begin, hz)) + ",\"args\":{\"generation\":" + std::to_string(s.generation);
        out += ",\"picture\":" + std::to_string(s.serial) + ",\"coalesced\":" + std::to_string(s.coalesced) +
               ",\"page_bytes\":" + std::to_string(s.bytes) + ",\"replaced_before_draw\":" + (s.replacedBeforeDraw ? "true" : "false") +
               ",\"present_hresult\":" + std::to_string(s.hr) + "}}";
    }
    return out + "]}";
}

}  // namespace nuiprof
