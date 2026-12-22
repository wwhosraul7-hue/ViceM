# macOS launcher preview

The macOS app targets macOS 13 or later, with one universal build for Apple silicon and Intel.
See [the test installation guide](MACOS-INSTALL.md) before opening an ad-hoc preview.
WKWebView renders the same launcher HTML, CSS, JavaScript, fonts and translations as the Windows
WebView2 shell. The app does not use the design page's sample servers. It gets the public server
list from the real masterlist and marks the advertised counts separately from a live probe.

| Feature | macOS status |
| --- | --- |
| Launcher layout, public browser, search and sorting, detail panel | Shared Windows frontend |
| Add and remove addresses, favorites, copy address, language | Native bridge; saved locally |
| Server banners, icons, descriptions, region, mode and resources | Real public server metadata and PNGs from the same endpoints as Windows |
| Direct UDP status/ping, player names and LAN discovery | Not ported |
| Play with VODKA | Optional Apple Silicon preview for unlocked public servers |
| Hosting, resource installs, news and self-updates | Not available in this build |

## Play with VODKA (preview)

The Mac launcher shares the server browser and artwork with Windows. The optional Play
button starts a separately installed macOS VODKA checkout through its normal `macos/run.sh`
entry point. The Windows VI:MP plugin runs under Wine; there is no native Mac game binary in the launcher.
Intel gets the server browser only. Resource pages (NUI) are drawn by the helpers in
`launcher/macos/nui`: a native page window over the game and a small Win64 program that the
plugin starts in place of its own page process. See that folder's README.

Use a working Apple Silicon VODKA cross-architecture setup and your existing copy of
GTA VI 1.0.2.1. On first Play, select the VODKA checkout and game directory if they are
not already found. This preview uses windowed 30 FPS, no frame generation and a
conservative HDR/shadow profile. MetalFX is optional in Settings; the default uses game rendering without MetalFX. It copies the current VODKA data into a per-launch
session, can seed it with the bundled post-prologue base save through Settings → Start from, does not save over the original, and marks the session in-game only after
the client logs a server welcome. A compatible server must advertise a valid spawn for
freeroam to start at the intended location.

For an offline beta.8 compatibility package, supply the official beta.8 Windows ZIP:

    VIMP_MACOS_PLAY_BETA8_ZIP=/path/VI-MP-v0.3.5-beta.8-windows-x64.zip \
      bash tools/package-macos-launcher.sh dist

That legacy input still checks the exact beta.8 archive hash. To bundle the official beta.9
Windows client from existing local files, explicitly provide all three inputs:

    VIMP_MACOS_PLAY_ZIP=/path/VI-MP-v0.3.5-beta.9-windows-x64.zip \
      VIMP_MACOS_PLAY_VERSION=0.3.5-beta.9 \
      VIMP_MACOS_PLAY_SHA256SUMS=/path/SHA256SUMS.txt \
      bash tools/package-macos-launcher.sh dist

The versioned path accepts only pinned releases. It checks the ZIP name, its exact pinned
SHA-256, and one matching manifest entry, then checks each bundled Win64 component against
the same manifest. The preview filename identifies both the launcher source version and the
bundled client version. It does not download anything. No automatic install or update of VODKA,
no password-protected server support, and no production stability claim.

## Build and test

The default build is a native, browse-only preview on a Mac with Xcode:

    bash tools/package-macos-launcher.sh dist

With `x86_64-w64-mingw32-gcc` already installed, the package builds the helpers of
`launcher/macos/nui` and can start the game. Nothing is downloaded. Without that compiler the
package is the server browser only. A helper set built elsewhere can be supplied instead:

    VIMP_MACOS_WITH_NUI=1 VIMP_MACOS_NUI_DIRECTORY=/path/to/compatible-helpers \
      bash tools/package-macos-launcher.sh dist

It must contain `vimp-nui-host` (native arm64), `vimp-nui-mac.exe` (Win64) and `page.js`.
Only supply binaries from a provider you trust. The build rejects a missing, incomplete or
wrong-architecture set before producing a preview. The launcher does not bundle the game or VODKA.
On a Play-enabled Apple silicon build, an official compatible VI:MP client can be downloaded from
Settings after confirming the offered version and size, unless a local client was already bundled.

The script runs its offline Swift tests, builds both launcher slices, signs the app ad hoc,
extracts the output ZIP, and verifies the signature, launcher assets and architectures again.
The client updater tests use system zlib (`-lz`) and local synthetic fixtures: these tests do not
install official game-client payloads or run VODKA. No project or toolchain dependency is downloaded
by the script. The default ZIP is a **development preview**, not notarized.

| Build input | Behavior |
| --- | --- |
| `VIMP_MACOS_NUI_DIRECTORY` | Use manually supplied, compatible helper files from this local folder; never fetched automatically. |
| `VIMP_MACOS_WITH_NUI=1` / `0` | Require the supplied helpers or explicitly build the browser without them. `auto` (default) bundles them when the folder is supplied or when they can be built here. |
| `VIMP_MACOS_DMG=1` | Also stage a read-only DMG and verify its container checksum. The DMG is not notarized. |
| `SOURCE_DATE_EPOCH` | Fix ZIP member timestamps. Defaults to the commit time. |
| `VIMP_MACOS_PLAY_BETA8_ZIP` | Bundle a local, pinned Windows client; do not fetch it. |
| `VIMP_MACOS_PLAY_ZIP`, `VIMP_MACOS_PLAY_VERSION`, `VIMP_MACOS_PLAY_SHA256SUMS` | Explicitly bundle a verified, local Windows client from a pinned release. |

The NUI helpers, when bundled, live in `Contents/Resources/nui`: a signed Apple silicon
`vimp-nui-host`, a Win64 `vimp-nui-mac.exe`, and `page.js`. The optional bundled Windows
client's exact version is recorded in the bundle metadata; the artifact filename uses the launcher
version, which can differ from the bundled client's. The launcher binary itself is universal.
An absent helper means this package does not exercise the native NUI path.

The preview ZIP has a stable member order and normalized timestamps; the packager checks that
two archives of the same staged app match byte-for-byte. This is not a claim that different
Xcode versions or different source trees produce the same app. Apple's DMG format adds volume
metadata; the DMG is **not** byte-reproducible. `SHA256SUMS.txt` contains the hashes of the staged
artifacts, including the DMG if requested.

The **macOS launcher preview** check builds and validates the self-contained browser on pull requests
that change the launcher. A manual run can produce a labelled browse-only preview artifact. The workflow
does not obtain external helper files, download a client release, access signing keys, or publish a release.

Before enabling public releases, open the built app from Finder on macOS, confirm the original launcher
window opens and shows the current public server list, then filter by address and copy it.
Add a server, star it, change the language, and reopen the app to verify persistence.
Check a public server that has both a banner and an icon: they must appear in the row and the
detail panel. In the list, verify that each banner fades at both edges, stays inside its own row when scrolling, and brightens on hover or selection. A server without artwork keeps the same shared initials and background fallback.
For safety, the Mac preview only fetches artwork from public IPv4 addresses on the masterlist.
Confirm that a failed refresh gives a clear error and doesn't replace a previously loaded list.
Repeat on both CPU architectures when available. The build verifies the Intel slice exists; it
does not replace running the GUI on an Intel Mac.

## Public distribution

The separate preview workflow does not publish or notarize builds. The release workflow can publish the
clearly labelled, ad-hoc-signed universal launcher ZIP on exact `-beta.N` versions; Stable
and other prereleases are unchanged. It includes VI:MP's source-built native NUI helpers, but no Windows
client, VODKA, game or save. Experimental Play on Apple silicon requires a compatible external VODKA
installation and the official Windows client downloaded separately; Intel is browse-only.
The Mac ZIP gets a separate row in the release's existing SHA256SUMS.txt and a build provenance attestation.
This is an experimental, non-notarized Mac distribution, not certification of in-game compatibility. For a signed production
package, a release maintainer can explicitly provide a Developer ID Application identity
and a local notarytool profile through `VIMP_MACOS_SIGN_IDENTITY` and `VIMP_MACOS_NOTARY_PROFILE`
to invoke the existing signed/notarized ZIP path. Neither is used by the preview checks, and the
script never publishes a release. The optional development DMG is not a public distribution format.

A green preview verifies packaging and offline fixtures only. It does not establish that GTA VI
runs on the target runtime or that server NUI renders in-game. Keep the runtime acceptance check
separate on macOS 27 with the intended VODKA setup.

## Seen in play, and what is still open

One Apple M5 Pro on macOS 27.0.1, VODKA `mathiash98/vodka-macos` (branch `crossarch-quick-start`)
with MetalSharp Wine, client 0.3.5-beta.9 against a loopback server:

- Resource pages are drawn over the game and take the mouse and the keyboard (the Derby HUD and a
  test page with a text box).
- VI:MP's own chat and status bar are not drawn: under Wine the plugin logs
  `overlay: no Direct2D DC target`. That needs a change in ViceHook, not in the launcher.
- Two faults were in VODKA, not here, and need changes there. Its own tags set as private data on
  D3D12 resources end the game about one launch in four (`signal 11` in a thread Wine did not
  create, when D3DMetal frees a resource on Metal's completion thread). And with `-skipToIIS` the
  title waits at its account picker for a button that VODKA's quick start never presses.
- Not tried: public servers, Intel, any other Mac or macOS version, sessions over 20 minutes.
