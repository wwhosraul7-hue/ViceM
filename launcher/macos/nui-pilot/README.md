# Native Mac NUI pilot

The stock VODKA session connects the Windows NUI helper, then loses it before the Derby page appears. The game invalidates the helper listener after that failure; an already-open game cannot pick up this pilot. Nothing in this directory is loaded by the default launcher or installed by the Windows release workflow.

This pilot uses native WebKit and the existing VI:MP NUI resource messages. It is not Chromium/CEF and does not provide the Windows compositor, a DevTools endpoint, personal pages, or arbitrary network access. The transport stays on private local sockets; this implementation is an engineering pilot, not suitable for exposing network services or replacing the Windows backend.

## Verify without starting the game

Run from a Mac development checkout with `python3` and the Swift command-line tools. Pass the HTML directory from the current Derby resource checkout:

```sh
bash launcher/macos/nui-pilot/smoke.sh /path/to/server-data/resources/vimp-derby/html
```

The fixture loads the original Derby files in a real WKWebView behind the private broker. It loads Trainer in a separate WKWebView, checks its own assets and callback replies, rejects cross-resource asset/callback access, and verifies that unloading Trainer with both views' callbacks in flight leaves Derby usable. It checks the loader handshake, rendered car catalog, a synthetic selection and Escape callback. It does not use Wine, physical input, a game window, or measure visible FPS. See [the acceptance checklist](ACCEPTANCE.md) for in-game tests.

## Triage a live lab startup

`python3 -B launcher/macos/nui-pilot/launch_diagnostics.py /path/to/isolated-lab`
reads the lab's `pilot.log`, `mods/ViceHook.log` and VI:MP client log without
launching or changing anything. It separates plugin loading, first game-script
tick, client startup, helper startup, and the Derby page announcement. A missing
WebKit finish line or order trace is not a failure verdict; that line is emitted only when the
host is logging fixture navigation. Do not interpret a lab that never ticks as
an NUI regression or automatically dismiss the startup screen.

The optional `StartupPrompt.swift` probe reads one already-authorized foreground
window by launch group, launch birth, Wine executable, owner PID and window ID.
It returns a status only. Use `--joined` once the VI:MP log confirms the client
joined; this returns immediately and does not capture. The observed
`ACCOUNT PICKER / F / PLAYER / Shift` screen is `profile_picker_manual`, not an
Enter prompt. Login, consent and ambiguous prompts are never acted on. The probe
does not request permissions, send input, capture a desktop, or save OCR text
or pixels. It is not wired into the installed launcher.

An opt-in local lab can set `VIMP_NUI_TRACE_VIEWPORT=1` in the supervisor
environment (and pass `--verbose`) to log the native game and host window
IDs when the panel is ordered or hidden. The diagnostic reports the last order
without repeating these IDs. Ordering is not pixel evidence:
capture a restricted composition of these two verified windows for the HUD
check, since capturing the game window alone excludes the native panel.
The macOS 14+ `PairedNUICapture.swift` lab tool takes those four IDs with
`--verified-pair GAME_PID GAME_WINDOW_ID HOST_PID PANEL_WINDOW_ID`. It
requires existing screen recording permission and a foreground, stable pair
on one display. Only those windows are included; it saves two PNGs in a
private temporary directory. Compare the visible HUD, not raw pixel
differences between successive frames in a moving scene. A separately requested
`--clip-seconds 5` (macOS 15+, 3–10 seconds) adds a silent MP4 of that same
composition. It aborts and deletes evidence from that attempt if the verified
game loses foreground or panel bounds/ordering change during capture. The
configured frame interval is a ceiling, not a measurement of unique HUD or game
frames. This silent clip does not establish any bot's audio cues.

## Optional SwiftUI passive backend

The default remains WKWebView. To test the public SwiftUI WebView backend on
macOS 26+ with a matching SDK, run the same broker suite twice:

```sh
VIMP_NUI_BUILD_SWIFTUI=1 bash launcher/macos/nui-pilot/check.sh /path/to/vimp-derby/html
```

For the isolated game lab only, build the same native host with
`-D VIMP_NUI_SWIFTUI_WEBPAGE -framework SwiftUI` in addition to the normal
compiler arguments, and set `VIMP_NUI_RENDERER=swiftui-webpage` in the local
pilot supervisor's environment. It rejects an interactive launch and an
incompatible build instead of silently switching renderers. No new setting,
installed component or Windows behavior changes. The SwiftUI path uses a bounded
per-page command queue and the same resource allowlist, callbacks, private
viewport proof and foreground checks as the default host. Rendering and
transparency on the real VODKA window still need paired capture.

## Pilot limits

For a trusted MetalSharp Wine bundle on Apple Silicon, `--wine-bundle /absolute/MetalSharp-Wine.app` resolves the nested native Wine window owner. The outer runner executable is not the owner of the macOS game window and will not pass verification. The pilot never matches merely by executable name or window title.

- The Win64 dispatcher is compiled with `x86_64-w64-mingw32-gcc -municode -Wall -Wextra -Werror -O2 dispatcher.c -lws2_32 -o vimp-nui-dispatch.exe`. Its sibling original `vimp.exe` stays unchanged. The dispatcher is never copied into the current installation.
- The developer supervisor is hidden by default in the launcher adapter. From the explicit lab CLI, a passive run can supply `--live-probe /absolute/Identity --wine /absolute/wine --verbose` instead of `--hidden-fixture`. The broker accepts crop measured by the authenticated helper only for its own HWND and runs a separate native window-identity probe against the freshly launched process group and its start timestamp. The native host starts hidden and read-only while the probe retries for up to 90 seconds. Only a private inherited channel can deliver one measured viewport and native process start time. No valid proof, ambiguity, loss of foreground, or a change in measured window size leaves it invisible. Wine PID/HWND never stand in for native identity. No window selection by title.
- Passive rendering never requests input. `--interactive` opts into native modal focus only for the verified active target; test physical input and Escape only after passive acceptance. The browser fixture verifies events, not real mouse capture or frame cadence.
- The pilot allows only `vimp-derby` and `vimp-trainer`, with independent local origins, WebViews, queues, callback replies, and unload handling. Only the currently focused resource receives native input on the explicitly interactive path. Visual compositing and native input on a running game, full-screen alignment, and end-to-end FPS remain live acceptance checks. Windows stays unchanged.

`GameWindowIdentity.swift` and `VIProcessIdentity.c` are standalone diagnostics for pinning a game window to a known fresh launch group, process start time and exact executable identity. The default app still does not activate this pilot. Its explicit lab supervisor combines the scope-checked probe with authenticated Win32 crop metadata; a probe alone cannot authorize showing a window.
