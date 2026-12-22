// syncrates_test: syncrates.h (how many times a second each kind of sync data goes, as the server says), no game.
#include "syncrates.h"

#include <cstdio>
#include <map>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

static syncrates::Rates with(const std::map<std::string, std::string>& convars) {
    return syncrates::read([&](const char* name) {
        auto f = convars.find(name);
        return f == convars.end() ? std::string() : f->second;
    });
}

int main() {
    using namespace syncrates;
    {
        Rates r = with({});
        check(r.hz[kPose] == 30 && r.hz[kNpc] == 0 && r.hz[kTraffic] == 10 && r.hz[kAim] == 10 && r.hz[kControls] == 10 &&
                  r.hz[kMotion] == 10,
              "a server that sets nothing: the defaults");
        check(list(r).empty(), "nothing from the server in the log");
        check(r.everyMs(kPose) == 1000.0 / 30 && r.everyMs(kNpc, 10) == 100.0 && r.everyMs(kAim) == 100.0, "their intervals");
    }
    {
        Rates r = with({{"vimp_pose_hz", "128"}});
        check(r.hz[kPose] == 30 && !r.server[kPose] && !r.server[kNpc] && r.hz[kAim] == 10, "vimp_pose_hz: ignored, the pose is fixed at 30");
        check(list(r).empty(), "nothing from the server in the log");
    }
    {
        Rates r = with({{"vimp_sync_hz", "128"}});
        check(r.hz[kPose] == 30 && r.hz[kNpc] == 60 && r.hz[kTraffic] == 60 && r.hz[kAim] == 60 && r.hz[kControls] == 60 &&
                  r.hz[kMotion] == 60,
              "vimp_sync_hz 128: each up to its own top");
        check(list(r) == "npc 60, traffic 60, aim 60, controls 60, motion 60", "the log line");
    }
    {
        Rates r = with({{"vimp_sync_hz", "30"}, {"vimp_aim_hz", "15"}, {"vimp_pose_hz", "500"}});
        check(r.hz[kPose] == 30 && r.hz[kAim] == 15 && r.hz[kNpc] == 30, "a kind's own convar wins over vimp_sync_hz");
    }
    {
        Rates r = with({{"vimp_sync_hz", "5"}});
        check(r.hz[kPose] == 30 && r.hz[kNpc] == 5, "below a kind's least: its least");
        Rates bad = with({{"vimp_sync_hz", "fast"}, {"vimp_pose_hz", "-3"}});
        check(bad == with({}), "words and negative numbers say nothing");
    }
    {
        // 60 Hz on a game at 60 fps whose frames come a little early or late: one each frame, not every other one.
        double next = 0;
        int sent = 0;
        double t = 0;
        for (int i = 0; i < 600; ++i) {
            t += i % 2 ? 16.0 : 17.4;
            sent += due(next, static_cast<uint64_t>(t), 1000.0 / 60) ? 1 : 0;
        }
        check(sent >= 590, "60 Hz at 60 fps: every frame");
        next = 0;
        sent = 0;
        for (uint64_t now = 0; now < 1000; now += 7) sent += due(next, now, 1000.0 / 20) ? 1 : 0;
        check(sent == 20, "20 Hz at 144 fps: 20 a second");
        next = 0;
        sent = 0;
        for (uint64_t now = 0; now < 1000; now += 16) sent += due(next, now, 1000.0 / 128) ? 1 : 0;
        check(sent == 63, "128 Hz at 60 fps: one a frame, never more");
    }
    std::printf("%s\n", g_fail ? "FAILED" : "all ok");
    return g_fail ? 1 : 0;
}
