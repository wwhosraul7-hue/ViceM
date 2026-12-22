// Device-loss staging and bounded breadcrumbs without a Windows device or driver.
#include "nui_device_diag.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct Node {
    uint32_t BreadcrumbCount;
    const uint32_t* pLastBreadcrumbValue;
    const Node* pNext;
};

int main() {
    using nuigpu::Stage;
    constexpr uint32_t removed = 0x887a0005u, reset = 0x887a0007u;
    CHECK(nuigpu::isDeviceLoss(removed) && nuigpu::isDeviceLoss(reset));
    CHECK(!nuigpu::isDeviceLoss(0) && !nuigpu::isDeviceLoss(0x887a0001u));  // invalid call is not a device loss

    nuigpu::Latch latch;
    latch.observe(Stage::Present, removed);  // default off
    CHECK(!latch.takeForStatus(true) && !latch.armed());
    CHECK(latch.arm() && !latch.arm());
    latch.observe(Stage::Present, removed);
    latch.observe(Stage::Command, reset);
    latch.cancel();  // cannot silently erase collected evidence
    CHECK(latch.pending());
    CHECK(!latch.takeForStatus(false) && latch.pending()); // active renderer never consumes the report
    auto loss = latch.takeForStatus(true);
    CHECK(loss.stage == Stage::Present && loss.status == removed && !latch.takeForStatus(true));
    CHECK(latch.arm());
    latch.cancel();
    latch.observe(Stage::Present, removed);
    CHECK(!latch.pending());

    CHECK(latch.arm());
    std::thread present([&]{ latch.observe(Stage::Present, removed); });
    std::thread command([&]{ latch.observe(Stage::Command, reset); });
    present.join();
    command.join();
    loss = latch.takeForStatus(true);
    CHECK((loss.stage == Stage::Present && loss.status == removed) || (loss.stage == Stage::Command && loss.status == reset));

    const uint32_t done = 4, malformed = 6;
    Node invalid{5, &malformed, nullptr};
    Node partial{5, &done, &invalid};
    Node complete{4, &done, &partial};
    const auto good = nuigpu::summarize(&complete);
    CHECK(good.visited == 3 && good.recorded == 14 && good.completed == 8);
    CHECK(good.incomplete == 1 && good.unknown == 1 && !good.cycle && !good.truncated);
    CHECK(nuigpu::summarize<Node>(nullptr).visited == 0);

    std::array<Node, nuigpu::kMaxNodes + 1> longer{};
    for (size_t i = 0; i + 1 < longer.size(); ++i) longer[i] = {4, &done, &longer[i + 1]};
    const auto bounded = nuigpu::summarize(longer.data());
    CHECK(bounded.visited == nuigpu::kMaxNodes && bounded.truncated && bounded.unknown == 0);
    invalid.pNext = &complete;
    const auto cyclic = nuigpu::summarize(&complete);
    CHECK(cyclic.visited == 3 && cyclic.cycle);
    std::puts("NUI GPU: opt-in first failure, paired status, no-data state, capped and cyclic lists PASS");
}
