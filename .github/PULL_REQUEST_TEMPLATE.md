## What and why

<!-- What this changes and the reason, in a few lines. Link the issue if there is one: Fixes #123 -->

## How it was tested

<!-- What you ran or played, and what you could not test. "Not tested in the game" is a valid answer; say it. -->

- [ ] `git submodule update --init` and `cargo test --release` pass
- [ ] Tried in the game
- [ ] Not applicable (docs only)

## Sync (optional)

<!-- Only if this moves a situation of docs/SYNC-STATUS.md: its IDs, like `Sync: F9, V5`. vimp.app/status then shows this pull request on those rows. Leave the line empty if the change has nothing to do with the sync. -->

Sync:

## Options

<!-- New features are on by default with no on/off switch. List only real settings this adds (a range, a rate, a key), with their default and where they are set. Otherwise: none. -->

## Checklist

- [ ] The branch comes from `develop` and this pull request goes into `develop`
- [ ] No `version` changed in any `Cargo.toml`
- [ ] English everywhere, Conventional Commits, no personal email as commit author
- [ ] Docs updated with the code (`docs/PROTOCOL.md` for a wire change, `packaging/server.cfg.example` for a convar, `docs/README.md` for a new document)
- [ ] Anything new is on by default, with no on/off switch; a new real setting can be set in the launcher's Settings, not only in `vimp.ini`
- [ ] Ported code is credited in `THIRD_PARTY.md`; no game files, no secrets
- [ ] Old clients and servers still connect (new wire messages are behind a `HELLO_<feature>`)

See [CONTRIBUTING.md](https://github.com/VI-MP/VI-MP/blob/develop/CONTRIBUTING.md).
