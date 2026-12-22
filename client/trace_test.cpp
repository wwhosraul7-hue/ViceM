// trace_test: JSONL trace channel without the game.
#include "trace.h"

#include <Windows.h>

#include <cstdio>
#include <cstring>
#include <string>

FILE* g_log = nullptr;
std::string g_dir;
std::string g_logName = "vimp.log";

static bool fakeClock(uint32_t& ms) {
    ms = 424242;
    return true;
}

int fail(const char* what) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    return 1;
}

int main() {
    g_dir = "trace_test_out\\";
    CreateDirectoryA(g_dir.c_str(), nullptr);

    trace::Options o;
    o.enabled = true;
    o.file = g_dir + "t.trace.jsonl";
    o.legacyLog = false;
    o.minLevel = trace::Level::Debug;
    o.snapshotHz = 10;
    trace::configure(o, "t");
    trace::setServerClock(fakeClock);

    if (!trace::enabled()) return fail("enabled");

    trace::emit(trace::Level::Info, "sync", "test.emit", "hello {\"json\":\"ok\"}", "{\"n\":1}");

    char longMsg[200];
    std::memset(longMsg, 'a', sizeof longMsg - 1);
    longMsg[sizeof longMsg - 1] = 0;
    trace::onLogLine("weapon: line with \"quotes\" and: colons");

    if (!trace::rateOk(1000, "bucket")) return fail("rateOk first");
    for (int i = 0; i < 40; ++i) trace::rateOk(1000, "bucket");
    if (trace::rateOk(1000, "bucket")) return fail("rate limit");

    trace::emitDropped(61000, "bucket", 11);

    trace::samplePose(5000, 424242, true, "{\"x\":1.0}");

    if (!trace::snapshotDue(1000)) return fail("snapshot due initially");
    trace::markSnapshot(1000);
    if (trace::snapshotDue(1050)) return fail("snapshot spacing");
    if (!trace::snapshotDue(1100)) return fail("snapshot interval");

    const std::string path = o.file;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail("open output");
    char buf[65536];
    size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    buf[n] = 0;
    if (!std::strstr(buf, "\"type\":\"trace.start\"")) return fail("trace.start");
    if (!std::strstr(buf, "\"t_srv_ms\":424242")) return fail("server clock");
    if (!std::strstr(buf, "\"cat\":\"weapon\"")) return fail("log category");
    if (!std::strstr(buf, "trace.dropped")) return fail("dropped event");
    if (!std::strstr(buf, "sample.pose")) return fail("sample.pose");

    std::fprintf(stderr, "trace_test: ok (%zu bytes)\n", n);
    return 0;
}