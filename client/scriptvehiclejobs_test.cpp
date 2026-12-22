#include "scriptvehiclejobs.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using scriptvehiclejobs::Poll;
struct Ref {
    int index = 0;
    int generation = 0;
    bool operator==(const Ref& other) const { return index == other.index && generation == other.generation; }
};

void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); std::exit(1); }
}

int main() {
    scriptvehiclejobs::Registry<Ref> requests;
    Ref received{100, 7};
    check(requests.ask(1, "garage") && requests.ask(2, "garage") && requests.ask(3, "other"), "jobs queued");
    check(requests.complete(1, {50, 2}, 1000) && requests.complete(3, {51, 9}, 1000), "two finished");
    check(requests.poll(1, "other", received) == Poll::OtherResource && received == Ref{100, 7},
          "another resource cannot take or inspect a ready result");
    check(requests.poll(2, "garage", received) == Poll::Pending, "worker still running");
    check(requests.stop("garage") == std::vector<Ref>{{50, 2}}, "stop deletes only an exact unclaimed result");
    check(!requests.wanted(2), "resource stop cancels the old worker");
    check(!requests.complete(2, {50, 3}, 1000), "late completion is returned to worker for cleanup");
    check(requests.ask(4, "garage"), "restart uses a fresh ticket");
    check(requests.poll(2, "garage", received) == Poll::Missing, "restart cannot take old request");
    check(requests.complete(4, {50, 4}, 1000), "restart result succeeds even with a reused engine index");
    check(requests.poll(4, "garage", received) == Poll::Ready && received == Ref{50, 4}, "consumed exact generation");
    check(requests.stop("garage").empty(), "a delivered vehicle is the caller's to manage");
    check(requests.poll(3, "other", received) == Poll::Ready && received == Ref{51, 9}, "other resource unaffected");
    check(requests.poll(3, "other", received) == Poll::Missing, "result can only be taken once");
    check(requests.ask(5, "garage"), "retry after success");
    requests.failed(5);
    check(requests.poll(5, "garage", received) == Poll::Missing, "failure unwinds ticket");
    check(requests.ask(6, "lost") && requests.complete(6, {72, 1}, 1000), "abandoned coroutine result");
    check(requests.ask(7, "pending"), "pending vehicle");
    check(requests.expireReady(30999).empty(), "no premature expiry");
    check(requests.expireReady(31000) == std::vector<Ref>{{72, 1}}, "only ready abandoned result expires");
    check(requests.wanted(7), "expiry leaves in-flight worker");
    requests.failed(7);
    for (std::size_t i = 0; i < decltype(requests)::kMaxPerResource; ++i)
        check(requests.ask(static_cast<int>(i + 10), "limit"), "resource capacity available");
    check(!requests.ask(200, "limit"), "one resource has a separate limit");
    for (std::size_t i = decltype(requests)::kMaxPerResource; i < decltype(requests)::kMaxOutstanding; ++i)
        check(requests.ask(static_cast<int>(i + 10), "other" + std::to_string(i)), "another resource has independent capacity");
    check(!requests.ask(200, "unrelated"), "requests are globally bounded");
    check(requests.stop("limit").empty() && requests.ask(200, "unrelated"), "cancel frees capacity");
}
