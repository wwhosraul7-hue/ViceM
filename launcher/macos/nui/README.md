# VI:MP resource pages (NUI) on a Mac

VI:MP shows a server's pages (HUDs, menus: FiveM's NUI) through a helper program, `vimp.exe nui`, which
draws them with WebView2. WebView2 does not run under Wine: the helper connects to the game and ends at
once, so on a Mac no page was ever drawn.

This folder contains the native page helper used by VI:MP.app on Apple Silicon. It speaks the existing
VI:MP page protocol; the stock Windows helper, client plug-in and game binary do not change.

```
game (Wine) ── starts ──▶ vimp-nui-mac.exe (Wine) ── local socket ──▶ vimp-nui-host (native)
game (Wine) ◀──────────── page protocol, local socket ────────────────────┘
```

| File | What it is |
| --- | --- |
| `win/vimp-nui-mac.c` | The half inside Wine, started by the game in place of `vimp.exe nui`. It tells the native half the game's port, where the game's client area is, whether the game is in front, and passes on the keys and the mouse the game hands to pages. Other jobs (`servers`, `play`, `stream-fetch`) go to the real `vimp.exe`. |
| `host/Host.swift` | The native half: one WKWebView per resource in a see-through window over the game that lets the mouse through. Speaks VI:MP's page protocol with the game. |
| `host/page.js` | Put into every page: `GetParentResourceName`, callbacks through `fetch`/`XMLHttpRequest`, errors to the client log, and the keyboard and mouse input. |
| `build.sh` | Builds both into `build/`. Uses Homebrew's mingw-w64 and Apple's command line tools, which the Mac setup already needs. |

## Build and package

```sh
sh launcher/macos/nui/build.sh /path/to/staging/nui
```

Apple's Swift toolchain and an already-installed `x86_64-w64-mingw32-gcc` are required. The script
downloads and installs nothing. Place the three output files together in `Contents/Resources/nui/`:
`vimp-nui-host` (native arm64), `vimp-nui-mac.exe` (Wine x64), and `page.js`.
The helper is built with a macOS 13 deployment target; the Safari inspector requires 13.3. That deployment
target does not change VODKA's or the game's own macOS requirements.

VI:MP.app starts the packaged host itself, verifies the loopback readiness line and keeps its standard
input open until the game exits. It launches the Wine game with the matching session token and helper.
For compatible VODKA runners, `VIMP_NUI_MAC=0` disables the runner's optional second page host, not the
host already started by VI:MP.app. The app never edits VODKA's scripts, binaries, or original mods.
The launcher writes a small marker in the disposable session mods directory so the client uses the
native overlay rather than trying to hook the game's Present path. If the helper cannot start, check
the session's page-host log. A readiness line means the helper is listening; it does not prove a game
window or resource page is visible.

These variables exist for development of the helper itself. The packaged launcher does not inherit them
from the shell:

| Variable | Effect |
| --- | --- |
| `VIMP_NUI_MAC_INGAME=0` | Wine shim: don't create in-game input sections. A page that asks for the keyboard then takes the front itself. |
| `VIMP_NUI_MAC_UNDER_ARROW=1` | Native host, experimental and off by default: try to order the pages under VI:MP's drawn arrow in fullscreen. |
| `VIMP_NUI_MAC_DEBUG_DIR=<folder>` | Native host: write `status.json`; sending SIGUSR1 snapshots the resource pages, not the desktop. |
| `VIMP_NUI_MAC_TEST=1` | Native host, synthetic local tests only: don't require Wine to be the app in front. |

## How it works

- **Where.** The Wine half reports the game's client area in Wine's screen coordinates (top left of the
  main screen, in Wine's pixels) and Wine's screen size. The host scales by `Mac screen width / Wine
  screen width`, so Wine's "Retina mode" needs no setting. The window is one level above the game's.
- **When.** Pages are shown while a page is open, the game's window is visible, and the game is the
  program in front (Wine says so, and macOS agrees). Switch to another program and they hide.
- **Input.** VI:MP's own "in-game mode": the Wine half makes the named sections `vimp.asi` asks for, the
  game keeps the keyboard and puts the keys and mouse a page should get into a ring, and the host gives
  them to the page. The host's window never becomes the active one, so the game never loses the focus.
  The picture section of that mode stays empty: the pages are in the host's window, not in the game's
  frame. Recording only the game framebuffer omits these pages. The per-session marker keeps
  `vimp.asi` from trying the `Present` hook for them.
- **Addresses.** A page is `nui://<resource>/<file>`, served from what the game sent.
  `https://cfx-nui-<resource>/…` is turned into that. `https://<resource>/<name>` is a callback.

## Upstream helper observations (2026-12-19)

Windowed and borderless: both pages of a local test server drawn over the game and lined up with its
client area, real keyboard and mouse reaching a page (click, hover, lower and upper case, Shift
characters, Backspace, Escape, function keys, wheel). The window's level follows the game's: 0 in a
window (pages on 1), 27 when it fills the screen (pages on 28).

Those upstream runs do not validate this packaged launch path. Not checked: with the game filling the screen, whether VI:MP's own arrow cursor stays visible over an
opaque part of a page (see `VIMP_NUI_MAC_UNDER_ARROW`); more than one monitor; `VIMP_NUI_MAC_INGAME=0`;
sound and video in a page.

## Limits

- Page storage (`localStorage`) lasts for one session: the host writes nothing outside this folder.
- Keyboard input is given to the page as key events and text. There is no input method (IME), and
  shortcuts that WebKit handles itself (copy, paste) are not there.
- The mouse wheel and the right and middle buttons arrive as page events, not as real WebKit input.
- VI:MP's own interface (chat, player list, name tags) is not part of this: it is drawn by
  `ViceHook.dll` with Direct2D, which is a separate problem under Wine.

## Test without the game

```sh
sh launcher/macos/nui/test.sh
```

The synthetic local checks use the actual native host and two resource pages. They require a macOS
WindowServer, Python 3, and Swift, but not Wine, MinGW, a game, or screen-capture permission. The test
viewport stays hidden; it checks transparent WebKit content, not composition over a real game window.
The WAV test decodes a fixture in an OfflineAudioContext without playing audio. No video or game
captures are made.

`host/Host.swift` can be driven by a script that plays the game and the Wine half: it prints `PORT <n>`,
takes `H <token> <game port> <hwnd> <pid> <surface>` on that port, and then lines `G` (place), `S`
(sections) and `I` (input). `VIMP_NUI_MAC_TEST=1` skips the check that Wine is the program in front.
