# Mac NUI acceptance (pilot; one release/build/session per run)

1. Baseline without restarting anything: python3 nui_status.py. Record only selected status labels, times, exact build, game frame cap and window mode. A connection or DOM callback is not proof of visible drawing. A previous log is not evidence the game is currently running.
2. Offline gate: exercise the same Derby HTML, CSS and JavaScript over the real broker → WKWebView path. Verify the real resource's ready callback, and select/equip state and text with a synthetic server message. Keep this distinct from a screenshot of the actual game. Use a private test profile and do not change the stable app. Test a second visible resource at the same time; Derby + playerlist must survive ordering, hot reload and teardown independently.
3. Passive first: on an opted-in, newly launched game session, join the development server. Observe Derby HUD over the game, scroll/resize/move the game, change screens (including Retina scaling), switch apps, minimize/restore and toggle fullscreen/Spaces. Transparent pixels must show the game. Overlay must follow only the game's drawable content; it must disappear while minimized or another app is frontmost, and never cover other apps. No modal yet: game receives mouse/keyboard as usual.
4. Input separately: in the physical garage open J; point, click a different model, Tab, confirm Equip; verify one local callback and one server acknowledgement. Hold Escape for one second: no repeat/extra close, release closes only the garage, second press opens game pause. Test mouse close then immediate game interaction. Test focus change during modal, resource restart while modal open, helper normal exit/disconnect on the isolated pilot only: no stuck cursor or input, game/network/chat still usable, overlay hidden. Do not kill the running game to simulate failure.
5. Rendering: use an in-game camera pan, agreed 10–15 s clips of the composited output with the game visible (recording disabled by default). Compare the same device/display/scene at 30 then 60 game FPS and frame generation off first; align native game-present and overlay draw/publish counters on a monotonic timeline. Distinguish rAF callbacks, consumed messages, unique HUD updates, real visible game frames and duplicates. Record p50/p95 frame delivery and longest gaps, resolution/refresh/cap. Claim 60 only with genuinely distinct animated UI samples advancing on the presented game at that rate. If only 30 Hz was observed or measurement adds too much overhead, report that limit rather than extrapolate. Static text need not repaint itself every frame.
6. Windows control: unmodified Windows launcher/CEF or WebView2 path still launches with shim opt-in absent; compare J/select/equip/Escape and HUD. Mac pilot failure must not touch anyone's Windows helper, multiplayer authentication, stable Wine prefix, installed app, save or live Derby server. Remove the opt-in and relaunch a new pilot session to roll back; do not claim Windows parity until tested.
7. Evidence table per test: scenario, exact builds, PASS/FAIL/NOT RUN, visible result, native host state, callback/server ack, any artifacts. Redact tokens and identifiers. Keep a zero-error log distinct from a visual pass.

## Optional transparent background feasibility check

Mac WebKit's `underPageBackgroundColor` controls the area visible beyond
the page bounds. A synthetic `WKWebView.takeSnapshot` with a transparent CSS
background and painted pink center produced opaque white corners and the expected
pink center. This is a snapshot result, not proof of the live panel's opacity.

On macOS 26+ with a matching SDK, the public SwiftUI WebView API has
[`webViewContentBackground(.hidden)`](https://developer.apple.com/documentation/swiftui/view/webviewcontentbackground%28_%3A%29).
The optional local fixture below verifies the prerequisites for replacing the
renderer with the original Derby HTML, CSS, JavaScript and two loaded fonts.
It uses the existing Host shim, verifies real garage preview and synthetic Esc
callbacks, and checks that a second WebPage cannot open or fetch Derby.
It never opens a game, orders a window or reads the screen.

```sh
work="$(mktemp -d)"
swiftc -parse-as-library WebPageProbe.swift -o "$work/probe" \
    -framework AppKit -framework SwiftUI -framework WebKit
/usr/bin/perl -e 'alarm 25; exec @ARGV' "$work/probe" /path/to/vimp-derby/html Host.swift
```

Don't swap the default backend based on this fixture alone. Compare the actual
compositor over a known non-uniform background, with a solid foreground marker
and transparent corners, against the existing panel. For the game, require the
matched game-only and game-plus-NUI captures, callbacks and Escape tests above.
