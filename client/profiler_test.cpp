// profiler.h without the game: what a recording keeps, the file it makes, and the words of the console's commands.
#include "profiler.h"

static int g_failed = 0;
#define CHECK(x)                                          \
    do {                                                  \
        if (!(x)) printf("FAIL line %d: %s\n", __LINE__, #x), ++g_failed; \
    } while (0)

static std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        const size_t e = std::min(s.find(' ', i), s.size());
        if (e > i) out.push_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

static std::string list(const prof::Recorder& r) {
    const std::string j = r.json("client");
    std::string out;
    for (size_t i = 0; (i = j.find("{\"name\":\"", i)) != std::string::npos;) {
        i += 9;
        const size_t e = j.find("\",\"cat\"", i), next = j.find("{\"name\":\"", i);
        if (e != std::string::npos && e < next) out += (out.empty() ? "" : " | ") + j.substr(i, e - i);
    }
    return out;
}

int main() {
    {
        prof::Recorder r;
        CHECK(r.enter("chat", "tick", 5) == prof::kOff);
        r.leave(prof::kOff, 6);
        CHECK(!r.frame(7) && r.empty());

        r.start(2, "", 1000);
        r.leave(r.enter("chat", "before the first frame", 1000), 1001);
        CHECK(!r.frame(1010));
        const size_t call = r.enter("chat", "event [</script>\"\\\n\xc3\xb1\xff]", 1020);
        const size_t thread = r.scope("chat", "chat/client.lua:3", false, 1021);
        r.scope("chat", "price", true, 1022);
        r.exitScope(1030);
        r.exitScope(1031);  // the thread is not the script's to end
        r.scope("chat", "left open", true, 1032);
        r.leave(thread, 1040);
        r.exitScope(1041);  // nor the call
        r.leave(call, 1050);
        CHECK(!r.frame(1100));
        CHECK(r.framesLeft() == 1);
        const size_t open = r.enter("chat", "tick", 1110);
        CHECK(r.frame(1200) && !r.on());  // what was still open ends with the frame
        r.leave(open, 1210);
        CHECK(r.frames() == 2 && r.calls() == 5);
        CHECK(list(r) == "frame 1 | event [\\u003c/script>\\\"\\\\\\u000a\xc3\xb1?] (chat) | chat/client.lua:3 | price | left open | "
                         "frame 2 | tick (chat)");
        const std::string j = r.json("client");
        CHECK(j.find("\"ts\":20,\"dur\":30,\"args\":{\"resource\":\"chat\"}") != std::string::npos);
        CHECK(j.find("\"cat\":\"frame\",\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":10,\"dur\":90}") != std::string::npos);
        CHECK(j.find('<') == std::string::npos && j.back() == '}');
        const std::string p = prof::page("<script>const T = /*TRACE*/null;</script>", "{\"a\":\"</script>\"}");
        CHECK(p == "<script>const T = {\"a\":\"\\u003c/script>\"};</script>");
    }
    {
        prof::Recorder r;  // one resource, until it is stopped
        r.start(0, "chat", 0);
        r.frame(1);
        r.leave(r.enter("other", "tick", 2), 3);
        r.leave(r.enter("chat", "tick", 4), 5);
        CHECK(!r.frame(6) && !r.frame(7) && r.framesLeft() == 0);
        r.stop(8);
        r.stop(9);
        CHECK(r.frames() == 3 && r.calls() == 1 && list(r) == "frame 1 | tick (chat) | frame 2 | frame 3");
    }
    {
        prof::Recorder r;  // it ends when it is full, and made-up names do not grow without end
        r.start(0, "", 0);
        r.frame(0);
        uint64_t t = 1;
        for (size_t i = 0; i < prof::kMaxSlices + 10; ++i, ++t) r.leave(r.enter("chat", "n" + std::to_string(i), t), t);
        CHECK(r.on() && r.frame(t) && !r.on() && r.full());
        CHECK(r.slices().size() == prof::kMaxSlices + 1);
        CHECK(r.text(r.slices()[prof::kMaxSlices - 5].name) == "(more names)");
    }
    using A = prof::Ask;
    auto ask = [](const char* s) { return prof::parse(words(s)); };
    CHECK(ask("profiler").what == A::HELP && ask("profiler HELP").what == A::HELP && ask("profiler status").what == A::STATUS);
    CHECK(ask("profiler nui").what == A::NUI && ask("profiler nui").seconds == 10);
    CHECK(ask("profiler nui 60").what == A::NUI && ask("profiler nui 60").seconds == 60);
    CHECK(ask("profiler nui 0").what == A::BAD && ask("profiler nui 61").what == A::BAD && ask("profiler nui 5 extra").what == A::BAD);
    CHECK(ask("profiler record 500").what == A::START && ask("profiler record 500").frames == 500);
    CHECK(ask("profiler record start").what == A::START && ask("profiler record start").frames == 0);
    CHECK(ask("profiler record stop").what == A::STOP && ask("profiler resource stop").what == A::STOP);
    CHECK(ask("profiler resource chat 20").resource == "chat" && ask("profiler resource chat 20").frames == 20);
    CHECK(ask("profiler resource chat").what == A::START && ask("profiler resource chat").frames == 0);
    for (const char* bad : {"profiler record", "profiler record 0", "profiler record -5", "profiler record 1e3", "profiler record 100001",
                            "profiler resource", "profiler resource chat x", "profiler save", "profiler save ../x", "profiler save a\\b",
                            "profiler save C:x", "profiler view .json", "profiler dance"})
        CHECK(ask(bad).what == A::BAD && !ask(bad).bad.empty());
    CHECK(ask("profiler saveJSON join.json").what == A::SAVE && ask("profiler save join").file == "join.json");
    CHECK(ask("profiler view").what == A::VIEW && ask("profiler view").file.empty() && ask("profiler view join").file == "join.json");
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed != 0;
}
