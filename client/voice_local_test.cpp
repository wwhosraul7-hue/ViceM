// Three independent listeners, real Opus and the game's receive/mix path. No devices, game or server needed.
#include "voice.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace voice;
namespace {
void check(bool ok, const char* title) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", title); std::exit(1); }
}
bool audible(Core& c, uint64_t now) {
    int16_t stereo[kFrame * 2]{};
    c.mix(stereo, now);
    return std::any_of(stereo, stereo + kFrame * 2, [](int16_t v) { return std::abs(int(v)) > 100; });
}
}
int main() {
    check(inputSource(true, false) == InputSource::None && inputSource(true, true) == InputSource::None &&
          inputSource(false, false) == InputSource::Microphone && inputSource(false, true) == InputSource::TestTone,
          "listen-only selects neither waveIn nor fake input");
    Core a, b, c;
    int16_t tone[kFrame];
    for (int i = 0; i < kFrame; ++i) tone[i] = int16_t(8000 * std::sin(i * 0.06));
    uint64_t now = 10000;
    uint16_t seq = 0;
    bool radio = false;
    // Feed both recipients the same encoded frame, as the server does after routing it.
    a.send = [&](const std::vector<uint8_t>& wire) {
        const size_t offset = 3 + 2 + 1 + 4 + 1 + 1; // default route: no channels or named targets
        check(wire.size() > offset && wire[offset] == wire.size() - offset - 1, "Opus frame layout");
        for (Core* r : {&b, &c}) {
            r->onFrom(7, seq, 15.f, wire.data() + offset + 1, wire[offset], now);
            Placement p; p.radio = radio; r->place(7, p);
        }
        ++seq;
    };
    auto burst = [&] {
        for (int i = 0; i < 4; ++i) {
            now += 20;
            a.transmitFor(now, 40);
            a.capture(tone, now);
        }
    };
    for (bool route : {false, true}) {
        radio = route;
        b.resetSession(); c.resetSession();
        burst();
        b.muteSpeaker(7, "A");
        check(!audible(b, now) && audible(c, now), "mute discards buffered sound for only one listener");
        burst();
        check(!b.talking(7, now) && b.speakers().empty() && !audible(b, now) && audible(c, now),
              "incoming muted frames cannot recreate stream; third client's playback unaffected");
        b.unmuteSpeaker(7); burst();
        check(audible(b, now), "unmute resumes playback");
    }
    b.muteSpeaker(7, "A");
    b.updateRoster({{7, "A"}});
    burst(); check(!audible(b, now), "same roster membership stays muted");
    b.updateRoster({});
    b.updateRoster({{7, "A"}});
    burst(); check(audible(b, now), "leave and rejoin with same id and name");
    b.muteSpeaker(7, "A"); b.updateRoster({{7, "Other"}});
    burst(); check(audible(b, now), "replacement at same id");
    b.muteSpeaker(7, "Other"); b.resetSession();
    burst(); check(audible(b, now), "reconnect clears local mute");
    // Holding PTT, script PTT, open mic, mic monitoring and synthetic input all use these entry points.
    b.setListenOnly(true); b.openMic = true; b.monitor = true; b.fakeMic = true;
    int sent = 0; b.send = [&](const std::vector<uint8_t>&) { ++sent; };
    b.transmitFor(now, 1000); b.capture(tone, now);
    check(!b.transmitting(now) && !b.selfTalking(now) && !sent && b.micLevel == 0, "listen only never transmits or meters input");
    b.resetSession(); check(!audible(b, now), "listen only never loops microphone back");
    burst(); check(audible(b, now), "listen only still plays remote voice");
    b.setListenOnly(false); b.openMic = false; b.capture(tone, now);
    check(!sent, "no old PTT on return to normal");
    b.transmitFor(now, 40); b.capture(tone, now);
    check(sent == 1, "normal PTT restored");
    std::puts("voice_local_test: passed");
}
