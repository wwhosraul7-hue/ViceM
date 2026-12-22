// crashlog_test: the hang watch, exception names and the previous session's excerpt (crashlog.h), no game.
#include "crashlog.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

using W = crashlog::Watch;

static void watchTests() {
    W w;  // hang_log_ms 5000, a STILL every 15 s
    check(w.check(1000, 0) == W::NONE, "no pass yet: nothing said");
    check(w.check(4000, 1000) == W::NONE, "3 s since the pass: not stuck");
    check(w.check(5999, 1000) == W::NONE, "4.999 s: not stuck");
    check(w.check(6000, 1000) == W::STUCK, "5 s: stuck, said once");
    check(w.standing(6000) == 5000, "it has stood 5 s");
    check(w.check(6250, 1000) == W::NONE, "still stuck: not said again at once");
    check(w.check(20999, 1000) == W::NONE, "under 15 s later: nothing");
    check(w.check(21000, 1000) == W::STILL, "15 s later: still");
    check(w.check(21250, 1000) == W::NONE, "and then quiet again");
    check(w.check(22000, 21900) == W::OVER, "a pass ran: over");
    check(w.lasted == 20900, "it stood 20.9 s");
    check(!w.stuck && w.standing(22000) == 0, "not stuck after it is over");
    check(w.check(22100, 22050) == W::NONE, "passes running: nothing");
    check(w.check(30000, 24000) == W::STUCK, "stuck again later: said again");

    W off;
    off.hangMs = 0;
    check(off.check(100000, 1000) == W::NONE, "hang_log_ms=0: never");

    W back;  // the clock behind the beat (a beat set after now was read) is not a hang
    check(back.check(1000, 2000) == W::NONE, "a beat newer than now: nothing");
}

static void nameTests() {
    check(std::strcmp(crashlog::codeName(0xC0000005u), "EXCEPTION_ACCESS_VIOLATION") == 0, "access violation by name");
    check(std::strcmp(crashlog::codeName(0xC00000FDu), "EXCEPTION_STACK_OVERFLOW") == 0, "stack overflow by name");
    check(crashlog::codeName(0x12345678u) == nullptr, "an unknown code: no name");
    check(std::strcmp(crashlog::accessName(0), "reading") == 0 && std::strcmp(crashlog::accessName(1), "writing") == 0 &&
              std::strcmp(crashlog::accessName(8), "running code at") == 0,
          "what an access violation tried");
}

static void excerptTests() {
    std::string log = "line one\nline two\nline three\n";
    check(crashlog::previousExcerpt(log, 1000) == log, "a short log: all of it");
    check(crashlog::previousExcerpt(log, 11) == "line three\n", "the end, cut at a whole line");
    check(crashlog::previousExcerpt(log, 15) == "line three\n", "a cut line is dropped");
    check(crashlog::previousExcerpt(log, 20) == "line two\nline three\n", "a cut right after a newline keeps that line");
    check(crashlog::previousExcerpt("a\nunfinished", 100) == "a\nunfinished\n", "an unfinished last line gets its newline");
    check(crashlog::previousExcerpt("", 100).empty(), "an empty log: nothing");
    check(crashlog::previousExcerpt("averyveryverylongline", 5).empty(), "one line longer than the limit: nothing");
    check(crashlog::previousExcerpt(log, 0).empty(), "a limit of 0: nothing");

    check(crashlog::previousExcerpt(log.substr(log.size() - 12), 11) == "line three\n", "one lookback byte preserves a whole boundary line");
}

static void originTests() {
    const crashlog::LogIdentity file{11, {22}, 33};
    const auto marker = crashlog::originLine("server-a", file);
    check(crashlog::originHasScope(marker, "server-a"), "a known endpoint is eligible for a metadata check");
    check(!crashlog::originHasScope(marker, "server"), "partial endpoint labels do not match");
    check(crashlog::originMatches(marker, "server-a", file), "the same endpoint and same file are eligible");
    check(!crashlog::originMatches(marker, "server-b", file), "another endpoint must not read the previous log");
    check(!crashlog::originMatches(marker, "server-a", {11, {44}, 33}), "a replaced file must not be read");
    check(!crashlog::originMatches(marker, "server-a", {11, {22}, 44}), "reused file identity with different creation time is refused");
    check(!crashlog::originMatches(marker, "server-a", {99, {22}, 33}), "the same file number on another volume is not enough");
    check(!crashlog::originMatches(marker, "server-a", {}), "missing OS metadata is not enough");
    check(!crashlog::originHasScope("VI:MP is running since yesterday.\n", "server-a"), "legacy markers cannot attribute any file");
    check(!crashlog::originMatches(marker.substr(0, marker.size() - 1), "server-a", file), "a truncated marker is not enough");
    check(!crashlog::originMatches(marker, "", file), "an unknown current server is not enough");
    check(crashlog::mayOpenPrevious(true, true, true, true, marker, "server-a"), "same server with both uploads enabled may open an archive");
    check(!crashlog::mayOpenPrevious(true, true, false, true, marker, "server-a"), "general log upload opt-out wins");
    check(!crashlog::mayOpenPrevious(true, true, true, false, marker, "server-a"), "previous-log opt-out wins");
    check(!crashlog::mayOpenPrevious(true, false, true, true, marker, "server-a"), "clean sessions are not read");
    check(!crashlog::mayOpenPrevious(true, true, true, true, marker, "server-b"), "other servers do not open the archive");
    check(!crashlog::mayOpenPrevious(false, true, true, true, marker, "server-a"), "before joining, no archive is opened");
    int reads = 0;
    auto simulatedRead = [&](size_t) {
        ++reads;
        return std::string("earlier diagnostics\nrecord for this test\n");
    };
    check(crashlog::readAttributedTail(marker, "server-a", {11, {44}, 33}, 23, simulatedRead).empty() && reads == 0,
          "an unattributed file's payload is never read");
    check(crashlog::readAttributedTail(marker, "server-b", file, 23, simulatedRead).empty() && reads == 0,
          "another server's payload is never read");
    check(crashlog::readAttributedTail(marker, "server-a", file, 23, simulatedRead) == "record for this test\n" && reads == 1,
          "a same-server crash still provides its bounded tail");
}

static void switchIntentTests() {
    const crashlog::LogIdentity file{11, {22}, 33};
    const std::string marker = crashlog::switchIntentLine(file);
    const std::string closing = std::string("[22:11:10.003] ") + crashlog::switchCloseMessage;
    std::string tail = "[22:11:09.001] launcher started\r\n" + closing + "\r\n";
    int reads = 0;
    auto read = [&](size_t limit) {
        check(limit == 1024, "switch diagnostics read a bounded tail");
        ++reads;
        return tail;
    };
    check(!crashlog::switchWasLast("", file, read) && reads == 0, "no marker, no archive read");
    check(!crashlog::switchWasLast(marker, {11, {44}, 33}, read) && reads == 0, "do not read a replaced log");
    check(!crashlog::switchWasLast(marker, {11, {22}, 44}, read) && reads == 0, "do not read a reused file identity");
    check(!crashlog::switchWasLast(marker, {}, read) && reads == 0, "refuse missing file identity");
    check(crashlog::switchWasLast(marker, file, read), "matching log with the full close line as its last line");
    tail += "[22:11:10.170] crash: test\r\n";
    check(!crashlog::switchWasLast(marker, file, read), "later crash is not relabeled as a switch");
    tail = closing;
    check(!crashlog::switchWasLast(marker, file, read), "missing newline is a partial write");
    tail = "[22:11:10.003] launcher started\n";
    check(!crashlog::switchWasLast(marker, file, read), "a child starting is not an exit request");
    tail = closing + " (later error)\n";
    check(!crashlog::switchWasLast(marker, file, read), "the terminal message must be exact");
}

int main() {
    watchTests();
    nameTests();
    excerptTests();
    originTests();
    switchIntentTests();
    std::printf("crashlog_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
