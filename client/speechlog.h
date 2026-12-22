// W11, step 1: what our own ped says, in the log. Nothing goes on the wire and nothing on screen changes: this only
// tells, from real play, which lines (speech contexts) a player's ped says and when (a curse while shooting, a shout
// when hit, a line when bumping someone), before any of them is sent to the copies.
//
// Each line our ped starts is logged once, as "speech: ours says context 0x........", with whether the game counts it
// as ambient or scripted speech. At most kMaxLines lines a session; the rest are counted, and every minute a summary
// says how many lines and how many different contexts there were.
//
// The natives, checked in the exe (1.0.2.1):
// - The speech context a ped says now: 0x56C92433B5671DD7, "_GET_PLAYING_SPEECH_CONTEXT" on rage.tools
//   (exe-behaviour-medium), unnamed in our NativeDB. Its handler (game+0x4BF4970) reads the ped and calls
//   game+0x4C07E40, which takes the ped's speech component (game+0x5009180), its speech now (game+0x51DC3C0), and the
//   running joaat at +0xA3C of what +0x1C8 points to, and finishes it (x * 9, ^ x >> 11, + x << 15: joaat's last
//   steps). So it answers the joaat of the context's name, and 0 when the ped says nothing.
// - IS_AMBIENT_SPEECH_PLAYING (0x66F840526F8D374B) and IS_SCRIPTED_SPEECH_PLAYING (0x338F7B0B33655E72):
//   corroborated, for the log line only.
// Included by vimp.cpp inside its namespace; log lines start "speech:".
#pragma once

namespace speechlog {

constexpr uint64_t kPlayingContext = 0x56C92433B5671DD7ull;
constexpr uint64_t kAmbientPlaying = 0x66F840526F8D374Bull;
constexpr uint64_t kScriptedPlaying = 0x338F7B0B33655E72ull;
constexpr uint64_t kEveryMs = 100;  // looked at 10 times a second: a line lasts longer
constexpr int kMaxLines = 200;

struct State {
    bool broken = false;
    uint32_t now = 0;  // the context our ped says (0: none)
    uint64_t stepAt = 0, sumAt = 0;
    int lines = 0;
    uint32_t said = 0, saidMinute = 0, notLogged = 0;
    std::set<uint32_t> contexts;
} g;

// false: faulted (then this is off for the session).
inline bool read(Ped me, uint32_t& ctx, bool& ambient, bool& scripted) {
    __try {
        ctx = static_cast<uint32_t>(vh::invoke<int>(kPlayingContext, me));
        ambient = ctx && vh::invoke<BOOL>(kAmbientPlaying, me) != 0;
        scripted = ctx && vh::invoke<BOOL>(kScriptedPlaying, me) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline void step(Ped me, uint64_t now) {
    if (g.broken || now - g.stepAt < kEveryMs) return;
    g.stepAt = now;
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && g.saidMinute)
            logf("speech: ours said %u lines this minute, %u so far, %zu different contexts%s", g.saidMinute, g.said,
                 g.contexts.size(), g.notLogged ? " (some not logged one by one)" : "");
        g.saidMinute = 0;
        g.sumAt = now;
    }
    uint32_t ctx = 0;
    bool ambient = false, scripted = false;
    if (!read(me, ctx, ambient, scripted)) {
        g.broken = true;
        logf("speech: off: reading our ped's speech faulted (guarded)");
        return;
    }
    if (ctx == g.now) return;
    g.now = ctx;
    if (!ctx) return;
    ++g.said;
    ++g.saidMinute;
    g.contexts.insert(ctx);
    if (g.lines >= kMaxLines) {
        ++g.notLogged;
        return;
    }
    ++g.lines;
    Vector3 c = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    logf("speech: ours says context 0x%08X (%s) at %.1f %.1f %.1f%s", ctx,
         ambient ? "ambient" : scripted ? "scripted" : "neither ambient nor scripted", c.x, c.y, c.z,
         g.lines == kMaxLines ? " (last such line; the minute summaries go on)" : "");
}

}  // namespace speechlog
