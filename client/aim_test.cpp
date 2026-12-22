// aim_test: a copy that aims and fires like its player (aim.h), no game. See aim.h for where the steps come from.
#include <cstdio>

#include "aim.h"
#include "reloadsync.h"

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}

uint32_t u32At(const uint8_t* b, size_t off) {
    uint32_t v;
    std::memcpy(&v, b + off, 4);
    return v;
}
float f32At(const uint8_t* b, size_t off) {
    float v;
    std::memcpy(&v, b + off, 4);
    return v;
}

}  // namespace

int main() {
    using namespace aim;
    // The weapon task's block (gecko-vimp's shoot.rs tests).
    {
        uint8_t b[kBlockSize];
        const float at[3] = {1.5f, -2.0f, 3.25f};
        params(b, kModeAim, at, -1, 0);
        check(u32At(b, 0x00) == 0, "aim block: mode 0");
        check(f32At(b, 0x30) == 1.5f && f32At(b, 0x34) == -2.0f && f32At(b, 0x38) == 3.25f, "aim block: the point at +0x30");
        check(static_cast<int32_t>(u32At(b, 0x40)) == -1 && u32At(b, 0x44) == 0, "aim block: held, no pattern");
        check(f32At(b, 0x50) == 1.0f && u32At(b, 0x5C) == 1, "aim block: 1.0 at +0x50 and 1 at +0x5C");
        check(b[0x4C] == 0 && b[0x4D] == 0 && b[0x58] == 0, "aim block: no fire flags");
        params(b, kModeFire, at, kFireMs, kSingleShot);
        check(u32At(b, 0x00) == 1 && u32At(b, 0x40) == 300 && u32At(b, 0x44) == 0x5D60E4E0u, "fire block: mode 1, 300 ms, single shot");
        check(b[0x4C] == 1 && b[0x4D] == 1, "fire block: +0x4C and +0x4D set");
    }
    // When the aim order is given again.
    {
        const float from[3] = {0, 0, 0}, at[3] = {60, 0, 0}, a2[3] = {60, 2, 0}, a4[3] = {60, 4, 0};
        check(!retaskDue(at, a4, from, 100), "retask: never within 300 ms");
        check(!retaskDue(at, a2, from, 500), "retask: 2 m at 60 m is under 3 degrees");
        check(retaskDue(at, a4, from, 500), "retask: 4 m at 60 m is over");
        check(retaskDue(at, at, from, kRetaskEveryMs), "retask: renewed now and then");
    }
    {
        const float o[3] = {0, 0, 1}, to[3] = {10, 0, 1};
        float out[3];
        aheadOf(o, to, 0.3f, out);
        check(std::fabs(out[0] - 0.3f) < 1e-5f && out[1] == 0 && out[2] == 1, "a bullet starts 0.3 m ahead of the weapon");
        aheadOf(o, o, 0.3f, out);
        check(out[0] == 0 && out[2] == 1, "... or at it when the target is there");
    }
    // Whether the copy should have its weapon up.
    {
        Input in;
        float at[3];
        in.armed = true;
        check(!wants(in, 5000, at), "wants: armed but neither aiming nor firing: weapon down");
        in.aiming = true;
        check(!wants(in, 5000, at), "wants: aiming with no aim point yet (a bot): weapon down until it fires");
        in.aimAt[0] = 7;
        in.aimAtWhen = 4800;
        check(wants(in, 5000, at) && at[0] == 7, "wants: aiming with a fresh point");
        check(!wants(in, 6000, at), "wants: the point is 1.2 s old: weapon down");
        in.aiming = false;
        check(wants(in, 5000, at) && at[0] == 7, "wants: no longer aiming for 0.2 s: the weapon stays up (the flag flickers)");
        check(!wants(in, 5500, at), "wants: ... and comes down 0.6 s after the last aim point");
        in.shotAt[0] = 9;
        in.shotAtWhen = 4900;
        check(wants(in, 5000, at) && at[0] == 9, "wants: a shot from the hip keeps the weapon up at it");
        check(!wants(in, 5800, at), "wants: ... for 0.8 s");
        in.aiming = true;
        in.aimAtWhen = 4950;
        check(wants(in, 5000, at) && at[0] == 7, "wants: the newer of aim and shot");
        in.armed = false;
        check(!wants(in, 5000, at), "wants: no weapon, no aim");
    }
  // Extrapolation between aim nodes.
    {
        Input in;
        float at[3], prev[3] = {0, 0, 0};
        in.armed = true;
        in.aiming = true;
        in.aimAt[0] = 10;
        in.aimAt[1] = 0;
        in.aimAtWhen = 1000;
        std::memcpy(prev, in.aimAt, 12);
        prev[0] = 0;
        uint64_t prevWhen = 800;
        const float origin[3] = {-10, 0, 0};
        check(resolvedAt(in, prev, prevWhen, 1100, 80, 100, origin, at) && std::fabs(at[0] - 14.f) < 1e-4f,
              "resolved: 100 ms after a point, 80 ms extrap along +X (10 + 10 ms at 50 m/s)");
        check(resolvedAt(in, prev, prevWhen, 1100, 0, 100, origin, at) && at[0] == 10.f, "resolved: extrap 0 is the raw point");
        in.aiming = false;
        check(resolvedAt(in, prev, prevWhen, 1100, 80, 100, origin, at) && at[0] == 10.f, "resolved: no extrap after the player stops aiming");
    }
    {
        Input in;
        in.armed = in.aiming = true;
        in.aimAt[0] = 100.0f;
        in.aimAtWhen = 1100;
        const float origin[3] = {0, 0, 0};
        float prior[3] = {100, -10, 0}, at[3];
        check(resolvedAt(in, prior, 1075, 1180, 80, 100, origin, at) && std::fabs(at[1] - 8.0f) < 1e-4f,
              "resolved: bunched receipt cannot inflate the inferred aim rate");
        check(resolvedAt(in, prior, 1075, 1400, 250, 100, origin, at) && at[1] == 10.0f,
              "resolved: never project more than one observed step");
        check(resolvedAt(in, prior, 1, 1180, 80, 100, origin, at) && at[1] == 0.0f,
              "resolved: do not extend a trend across a stale gap");
        float reversal[3] = {-100, 5, 0};
        check(resolvedAt(in, reversal, 1000, 1180, 80, 100, origin, at) && at[0] == 100 && at[1] == 0,
              "resolved: a direction reversal is presented raw, not extrapolated");
        in.aimAt[0] = 10;
        float longRay[3] = {100, 20, 0};
        check(resolvedAt(in, longRay, 1000, 1180, 80, 100, origin, at) && at[0] == 10 && at[1] == 0,
              "resolved: reject a projection that crosses behind the ped although the two samples were close in angle");
        in.shotAt[0] = 22;
        in.shotAtWhen = 1150;
        check(resolvedAt(in, prior, 1075, 1180, 80, 100, origin, at) && at[0] == 22,
              "resolved: a newer shot target must not be extrapolated as aim");
    }
    // A copy's frames.
    {
        State s;
        const float from[3] = {0, 0, 0}, at[3] = {20, 0, 1}, turned[3] = {20, 5, 1};
        check(decide(s, false, at, false, false, from, 1000) == NONE, "decide: not aiming, nothing");
        check(decide(s, true, at, false, false, from, 1000) == AIM_STAND && s.on && !s.walking, "decide: starts aiming standing: weapon task");
        check(decide(s, true, at, false, false, from, 1016) == NONE, "decide: the next frame, nothing");
        check(decide(s, true, turned, false, false, from, 1100) == NONE, "decide: the aim turned, but 100 ms ago: not yet");
        check(decide(s, true, turned, false, false, from, 1400) == AIM_STAND, "decide: the aim turned: given again");
        check(decide(s, true, turned, false, false, from, 4400) == AIM_STAND, "decide: 3 s on: renewed");
        check(decide(s, true, turned, true, false, from, 4416) == AIM_WALK && s.walking, "decide: it starts to walk: the walking aim at once");
        check(decide(s, true, turned, true, false, from, 4432) == NONE, "decide: walking on, nothing");
        check(decide(s, true, turned, true, true, from, 4448) == AIM_WALK, "decide: a walk order is due: it becomes the walking aim");
        check(decide(s, true, turned, false, false, from, 4464) == AIM_STAND && !s.walking, "decide: it stops: the standing aim at once");
        s.fired = 4500;
        check(decide(s, true, turned, false, false, from, 4600) == NONE, "decide: 100 ms after a fire task: left to play");
        check(decide(s, true, turned, false, false, from, 4900) == AIM_STAND && !s.fired, "decide: 400 ms after it: the aim again");
        check(decide(s, false, at, false, false, from, 5000) == END && !s.on, "decide: aiming over: END once");
        check(decide(s, false, at, false, false, from, 5016) == NONE, "decide: ... and nothing after");
        check(decide(s, true, at, true, true, from, 6000) == AIM_WALK, "decide: starts aiming while walking");
    }
    {
        // Our own aim flag: drops of a frame or two are held over, a real release goes out 250 ms later.
        OwnAim a;
        check(!a.step(false, 0) && a.step(true, 100), "own aim: on at once");
        check(a.step(false, 150) && a.step(false, 190) && a.step(true, 200) && a.blips == 1, "own aim: a 50 ms drop is held over and counted");
        check(a.step(false, 300) && a.step(false, 449), "own aim: still on 249 ms after the button went up");
        check(!a.step(false, 450) && a.blips == 1, "own aim: off 250 ms after");
        check(a.step(true, 500) && a.blips == 1, "own aim: aiming again is not a blip");
        a.drop();
        check(!a.out && !a.step(false, 501), "own aim: off at once with no weapon");
    }
    // GotTwoApples' classes and re-order rules.
    {
        check(moveClass(0.2f) == 0 && moveClass(0.35f) == 1 && moveClass(2.39f) == 1 && moveClass(2.4f) == 2, "aim run: still < 0.35, walk < 2.4, run");
        check(classBlend(0) == 0.0f && classBlend(1) == 1.0f && classBlend(2) == 2.0f, "aim run: order blend ratio 0, 1 or 2");
        check(heldBlend(-1) == 0.0f && heldBlend(3.0f) == 2.0f && heldBlend(1.4f) == 1.4f, "aim run: held blend ratio clamped 0..2");
        check(!runOrderDue(1, 1, 0.0f, true, 99), "aim run: never within 6 frames, whatever changed");
        check(!runOrderDue(1, 1, 0.99f, false, 1000), "aim run: a small turn does not renew it");
        check(runOrderDue(2, 1, 1.0f, false, 100), "aim run: a class change renews it");
        check(runOrderDue(1, 1, 0.90f, false, 100) && !runOrderDue(1, 1, 0.92f, false, 100), "aim run: ~25 degrees of the way renew it");
        check(runOrderDue(1, 1, 1.0f, true, 100) && runOrderDue(1, 1, 1.0f, false, 2501), "aim run: its end near, or 2.5 s, renew it");
        // aim turn: 10 degrees is not enough for a walking aim (20) but is for a standing one (3), and the min gap differs.
        float from[3] = {0, 0, 0}, was[3] = {10, 0, 0}, at[3] = {10, 1.76f, 0};  // ~10 degrees
        check(retaskDue(was, at, from, 400) && !retaskDue(was, at, from, 400, kRunAimTurn, kRunMinMs), "aim run: a 10 degree turn of the aim waits");
        float at2[3] = {10, 3.8f, 0};  // ~21 degrees
        check(retaskDue(was, at2, from, 120, kRunAimTurn, kRunMinMs) && !retaskDue(was, at2, from, 80, kRunAimTurn, kRunMinMs), "aim run: 20 degrees after 100 ms");
    }
    {
        OwnWeapon w;
        check(w.step(7, 1000) == 0 && w.step(7, 1199) == 0 && w.step(7, 1200) == 7, "own weapon: a new weapon goes after 200 ms");
        uint64_t t = 2000;
        bool kept = true;
        for (int i = 0; i < 201; ++i, t += 16) kept = kept && w.step(i % 2 ? 0 : 7, t) == 7;
        check(kept && w.flips > 90, "own weapon: a flip to nothing every frame is never sent");
        check(w.step(0, t) == 7 && w.step(0, t + 199) == 7 && w.step(0, t + 200) == 0, "own weapon: put away for 200 ms, it is sent");
        check(w.step(9, t + 300) == 0 && w.step(0, t + 320) == 0 && w.step(9, t + 340) == 0 && w.step(9, t + 539) == 0 && w.step(9, t + 540) == 9,
              "own weapon: a switch counts from the last time the game said it");
    }
    {
        OwnWeapon w;
        w.step(7, 1000);
        w.step(7, 1200);
        w.step(0, 1300);
        w.unknown();
        check(w.step(0, 1510) == 7 && w.step(0, 1709) == 7 && w.step(0, 1710) == 0,
              "weapon: unreadable breaks the pending holster, not the last confirmed weapon");
        uint8_t packet[] = {0x7e, 0x33, 0x2c, 0x36, 0, 0, 0, 0};
        const auto hash = reloadsync::decode(packet, 8);
        check(hash == 0x362c337e && reloadsync::decode(packet, 7) == 0 && reloadsync::decode(nullptr, 0) == 0,
              "reload: only the 8-byte LE hash is accepted; no implicit weapon");
        packet[7] = 1;
        check(reloadsync::decode(packet, 8) == 0, "reload: invalid wide hash is not silently truncated");
        const uint8_t hands[] = {0x4f, 0x78, 0x95, 0x55, 0, 0, 0, 0};
        check(reloadsync::decode(hands, 8) == 0, "reload: hands are not a weapon");
        check(reloadsync::mayPlay(500, true, hash, hash) && !reloadsync::mayPlay(501, true, hash, hash)
              && !reloadsync::mayPlay(-1, true, hash, hash), "reload: bounded playout window");
        check(!reloadsync::mayPlay(0, false, hash, hash) && !reloadsync::mayPlay(0, true, hash, hash + 1)
              && !reloadsync::mayPlay(0, true, hash, 0) && !reloadsync::mayPlay(0, true, 0, 0),
              "reload: not ready, swapped, unknown, or empty must not touch any weapon");
    }
    {
        const uint64_t last = 7 | kWeaponAimBit;
        const auto release = weaponUpdate(false, true, 9, false, false, last);
        check(release.send && release.packed == 7, "weapon: aim release preserves the last sent item when unreadable");
        check(!weaponUpdate(false, true, 9, false, false, release.packed).send,
              "weapon: an unreadable STOP is sent once and never changes the held item");
        check(!weaponUpdate(false, true, 9, true, true, last).send &&
              !weaponUpdate(false, true, 9, true, true, release.packed).send,
              "weapon: unreadable cannot start or refresh aim");
        const auto ageOut = weaponUpdate(false, false, 9, true, true, last);
        check(ageOut.send && ageOut.packed == 7, "weapon: prolonged unreadable aim ages out without changing item");
        check(!weaponUpdate(false, false, 0, false, false, kNoSentWeapon).send,
              "weapon: a new ped or session has no confirmed item to release");
        const auto reacquire = weaponUpdate(true, true, 9, true, false, release.packed);
        check(reacquire.send && reacquire.packed == (9 | kWeaponAimBit), "weapon: a confirmed item may aim again");
    }
    // A standing copy's aim orders wait for its reload; a walking one's never.
    {
        check(reloadHolds(0, true, false), "reload: held at first");
        check(reloadHolds(399, true, false), "reload: held until the check");
        check(!reloadHolds(400, true, false), "reload: not reloading at the check: no longer held");
        check(reloadHolds(1500, true, true), "reload: held while it reloads");
        check(!reloadHolds(kReloadHoldMs, true, true), "reload: never past the cap");
        check(!reloadHolds(0, false, true), "reload: a walking copy is not held");
    }
    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
