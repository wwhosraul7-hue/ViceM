# Try the macOS launcher preview

The download is an ad-hoc-signed development build, **not a notarized release**.
Use it only on a test Mac where your organization permits developer builds. If macOS
or IT policy blocks it, stop and ask your administrator or wait for a signed release.
Do not replace an installed VI-MP app for this test.

1. Put the preview ZIP (or optional DMG) and `SHA256SUMS.txt` in a staging folder.
   In that folder, run `shasum -a 256 -c SHA256SUMS.txt`. The checksum file lists
   every artifact produced by that build. If you downloaded only the ZIP, use
   `grep 'zip$' SHA256SUMS.txt | shasum -a 256 -c -` to verify just that entry.
2. Extract the ZIP into that folder, or open the DMG and copy `VI-MP.app` to your staging
   folder. Leave the app in Applications alone.
3. For interactive testing, use a separate QA account if you already use the normal launcher on
   this Mac. A staged copy still has the same bundle identifier and normal preferences. The launcher
   includes Apple silicon and Intel slices; an ad-hoc signature is not approval for redistribution.

## Play preview on Apple silicon

Playing requires a separately installed, working VODKA environment, your existing game
files, and a compatible VI:MP client. The launcher is not a native build of GTA VI and
does not install VODKA. Choose the VODKA and game paths in the launcher if asked.

A **browse-only** package lists servers but does not offer Play. For Play on Apple silicon, use a
separately staged preview with compatible native NUI helpers that you have permission to use.
The standard CI artifact does not include these files. Packaging the bridge is not confirmation that
the game displayed a server's UI. To validate in the game, start with one known test
server: verify the welcome, open a resource menu, try an action, close it, and confirm
game input returns. Offline build and browser-fixture checks cannot replace this step.

If Play does not start, check whether your package includes the client or the app has a
verified client available. If Play starts but no menu appears, report the launcher build,
macOS version, VODKA build, and whether the native NUI helper was bundled. Share only logs
that you have reviewed for secrets or private details.

See [the build and validation guide](MACOS-LAUNCHER.md) for package options and limits.
