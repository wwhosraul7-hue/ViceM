# AGENTS.md

The rules of this repository for AI coding agents (Claude Code, Codex, Cursor, Antigravity or any other). People
start at [CONTRIBUTING.md](CONTRIBUTING.md), which says the same in fewer words; when the two differ, this file
wins and the other one has a bug.

VI:MP is a community multiplayer for GTA VI on PC: a dedicated server, a client plugin in each game (`vimp.asi`),
and a launcher (`vimp.exe`). Scripts are resources in FiveM's model (`fxmanifest.lua`, `server.cfg`, events,
exports). It is a fan project: never add game files, dumped game code or Rockstar / Take-Two assets.

## The rules in one screen

- **English everywhere:** code, comments, commits, docs, pull requests, release notes.
- **Branch from `develop`, pull request into `develop`.** Never from or into `main`.
- **Never bump the version** unless you were asked to cut a release: a version change on `develop` or `main`
  publishes a release.
- **[Conventional Commits](https://www.conventionalcommits.org/):** `feat(client): ...`, `fix(server): ...`,
  `docs: ...`, `chore: ...`.
- **Commit with a GitHub noreply address** (`<id>+<login>@users.noreply.github.com`), never a personal email.
  Check `git config user.email` before the first commit.
- **Before testing:** `git submodule update --init` (the server's tests read `server-data/`).
- **No loose `vimp.ini` keys:** every client option is settable in the launcher's Settings
  ([Client options](#client-options)).
- **A resource's settings live in that resource:** in a config file inside its folder (`config.lua`), never in a
  `vimp_*` convar of the core ([Resource options](#resource-options)).
- **Old clients and servers keep working:** new wire messages go behind a `HELLO_<feature>` handshake (section 4).
- **Never guess** a game native, hash or address. Check it.
- **Sync changes say which situation:** `Sync: F9, V5` in the pull request, only when it touches the sync.
- **Docs move with the code**, and a new document gets a row in `docs/README.md`.
- **Report what you really tested.** If you could not run something (the game, Windows), say so in the pull
  request instead of implying it passed.

## 1. Where things live

| Repo | What it holds |
|---|---|
| `VI-MP/VI-MP` (this one) | The core, below |
| `VI-MP/server-data` | The example server and the default resources (chat, playerlist, playernames, playerblips, pvp, admin...). A git submodule here, at `server-data/` |
| `VI-MP/web` | vimp.app |
| `VI-MP/masterlist` | The public server list the launcher reads |
| `VI-MP/resources` | resources.vimp.app, the resource hub |

`web`, `masterlist` and `resources` are Cloudflare Workers. Each one deploys itself on a push to its `main`
branch, so a merge there is live for players within minutes.

| Folder | What it is |
|---|---|
| `client/` | `vimp.asi`, the in-game client: a ViceHook plugin in C++ (MSVC). Windows only |
| `server/` | `vimp-server` (Rust): players, culling, snapshots, the Lua / JS / C# hosts |
| `proto/` | The wire protocol (Rust). `client/wire.h` is the same protocol in C++: they change together |
| `cli/` | `vimp.exe` (Rust): the launcher window, the `vimp` command line, the updater. Windows only |
| `launcher/` | The launcher's page (HTML, CSS, JS, `locales/`), shown by `vimp.exe` in WebView2 |
| `bot/` | `vimp-bot`, fake players for tests |
| `dotnet/` | The C# API for resources |
| `server-data/` | Submodule. To change a default resource: commit in `VI-MP/server-data`, then move the pointer here |
| `packaging/` | What a release adds: `server.cfg.example`, `README-RELEASE.txt`, `installer.iss`, and for the server-only archives `README-SERVER.txt`, `start-server.*`, `server-resources.txt` |
| `tools/` | Build, install, fetch dependencies, package a release, netbench, test scripts, doc generators |
| `testdata/`, `examples/` | Test servers and recordings; other ways to run the server (Pterodactyl) |
| `docs/` | Documentation, indexed in `docs/README.md`. `docs/releases/` holds the notes of every release |
| `.agents/` | Deeper rules (`rules/`) and step-by-step runbooks (`skills/`) for agents |

Docs to open before you work in an area:

- `docs/BUILDING.md`: build, test, what runs on Linux and what needs Windows.
- `docs/PROTOCOL.md`: every message on the wire. Read it before touching `proto/`, `server/` or `client/` networking.
- `docs/HOSTING.md`: running a server (also published as vimp.app/host).
- `docs/SECURITY.md`: what the launcher and the client trust, and why.
- `docs/UPDATES.md`: how releases and the updater work.
- `docs/ENGINE-ADDRESSES.md`: every game address the client uses. Nothing in `client/` may use one that is not there.
- `docs/NETBENCH.md`, `docs/TRANSLATING.md`, `docs/CONSOLE.md`: the network benchmark, launcher languages, the F8 console.

Runbooks in `.agents/skills/`: `vimp-build-test`, `vimp-add-sync-feature`, `vimp-netbench`, `vimp-release`.

## 2. How a change gets in

1. Branch from `develop`. Never from `main`, never straight to `main`.
2. Make the change with tests where the code has them. `git submodule update --init`, then
   `cargo test --release`. On Linux only `proto`, `server` and `bot` build
   (`cargo test --release -p vimp-proto -p vimp-server -p vimp-bot`); the client and the launcher need Windows.
   A pull request runs `.github/workflows/test.yml`: those Linux tests, the client's file report test, and the
   launcher's tests on Windows. Nothing runs the game: say what you tested there, and what you did not.
3. A new feature is on by default and has no on/off switch, not even a "test" one: if the tests in the game show it
   is bad, it is discarded. Only numbers that really tune something (a range, a rate, a limit) are settings, with a
   sensible non-zero default: a `vimp_*` convar for the server (documented in `packaging/server.cfg.example`), a
   launcher setting for the client (below). Say in the pull request which numbers can be tuned. Old clients and servers
   are protected by the `HELLO_<feature>` handshake (section 4), not by switches.
4. Update the docs the change touches, in the same change. A change that moves a situation of
   `docs/SYNC-STATUS.md` also changes its row there and says so in the pull request description with a
   `Sync: F9, V5` line (optional for anything else; `tools/sync_tag.py` labels the pull request and rejects an
   ID that is not in the list). vimp.app/status shows the pull request on those rows.
5. Open a pull request into `develop`, without changing any `version`. Fill in the template.

Once a change is merged into `develop`, the VI-MP team builds it, tests it in the game and puts it in a release.

### Client options

Players never edit `vimp.ini` by hand, so a key that exists only there is not accepted. A client option needs all
four:

1. The key, read in `client/vimp.cpp` (`g_cfg`), and described in `client/vimp.ini.example`.
2. A row in `GAME_SETTINGS` in `cli/src/window.rs` (the key and its default), so the launcher reads and writes it.
3. A row in `GAME()` (everyday options) or `ADVANCED()` (everything else, including experiments) in
   `launcher/app.js`.
4. Its label `game.<key>`, and `game.<key>.hint` when it needs one, in `launcher/locales/en.json`. Other languages
   fall back to English (`docs/TRANSLATING.md`).

Add as few as possible, and never one that only turns a feature on or off (see step 3 of section 2). Prefer a
good default to an option, and prefer a server convar (`setr`, which the server sends to its players) when the
server should decide a real setting. An existing on/off switch is debt: when you touch its feature, make the
feature always on and remove the switch, its launcher row and its docs in the same change.

### Resource options

Everything that belongs to one resource (chat, playerblips, voice, a game mode...) is set in a config file inside
that resource's folder: `config.lua` with a `Config` table, loaded with `shared_script 'config.lua'` (see
`server-data/resources/playerblips` and `vimp-speedometer`). Not in `server.cfg`, not in a `vimp_*` convar, not in
`vimp.ini`. A server owner turns the feature off by not starting the resource, and changes it by editing that file
and `restart <resource>`.

When the core has to act on such a setting (the server or the client does the work), the core exposes a function
and the resource's script hands its `Config` value to it at start, like `VimpSetGlobalBlips(Config.Global)` in
`playerblips/server.lua`. Guard the call (`if VimpSetGlobalBlips then ... end`) so the resource still loads on an
older server. A `vimp_*` convar that only configures what one resource does is debt: when you touch it, move it into
that resource's config file and make the server ignore the old convar with a log line.

### Commits and pull requests

- Conventional Commits, one logical change per commit. Scopes are the folders (`client`, `server`, `proto`, `cli`,
  `launcher`, `bot`, `tools`).
- The author's email is a GitHub noreply address. Never commit with, or write anywhere in the repository, a
  maintainer's or contributor's personal email.
- Do not rewrite the history of `develop` or `main`, and do not push to either directly unless a maintainer asked
  for exactly that.
- A pull request says what changed, why, what was tested and how, and what was not tested.

## 3. How a release comes out

Releases are made by the VI-MP team. Contributors and agents do not bump versions unless a maintainer asks for a
release. The runbook is `.agents/skills/vimp-release`.

1. Set the same `version` in `cli/Cargo.toml`, `server/Cargo.toml`, `bot/Cargo.toml` and `proto/Cargo.toml`,
   and update `Cargo.lock` to match.
2. Add the notes as `docs/releases/v<version>.md`, in English.
3. Push. `.github/workflows/release.yml` runs when `version` in `cli/Cargo.toml` changes on `develop` or `main`.
   It runs the tests, makes the tag `v<version>`, builds, and publishes the zip, the installer
   (`VI-MP-Setup-v<version>-windows-x64.exe`) and `SHA256SUMS.txt` as a GitHub release.

| | Version | Pushed to | Published as | Who gets it |
|---|---|---|---|---|
| **Beta** | `0.4.0-beta.1` (any `-` suffix) | `develop` | a pre-release | players on the Beta channel |
| **Stable** | `0.4.0` | `main` first, then `main` is merged back into `develop` | the latest release | everyone |

A stable release is `develop` (or the beta that was tested) brought into `main` with the version bumped. Push it
to `main` first so the workflow tags that commit, then merge `main` into `develop`.

## 4. Rules that must not be broken

**The updater's trusted repos.** Installed launchers only download updates from the GitHub releases of the repos
listed in `cli/src/update.rs` (`REPO`, `REPO_OLD`, `REPO_MOVED`, `REPO_FINAL`, checked by `trusted_url`). The repo
used to be `bcortezf/VI-MP` (`REPO_OLD`) and now lives at `VI-MP/VI-MP` (`REPO`, the one asked); GitHub redirects the
old name. Never create a new repo named `bcortezf/VI-MP`: it would take over that redirect and break updates for
everyone on an old version. Do not remove names from that list, and do not rename or move this repo without adding
the new name to it in a release first.

**The installer's AppId never changes.** `AppId` in `packaging/installer.iss` is how Windows knows VI:MP is
installed (`cli/src/link.rs` relies on it too). A new AppId would install a second copy next to the old one.

**Old clients keep working.** Players and servers do not update at the same time, so every protocol change must
work against the previous version on the other side. The way to do that is the handshake. A game joins with
HELLO and the server answers WELCOME. After that, each side announces what it can do with a `HELLO_<feature>`
message (`HELLO_CHAT`, `HELLO_COMBAT`, `HELLO_WORLD` and so on, listed in `docs/PROTOCOL.md`). A side only sends
the new messages of a feature once the other side has said that `HELLO_<feature>`. A side that does not know a
message ignores it. So a new feature needs:

- its own `HELLO_<feature>` message, sent after WELCOME;
- the server keeping the old behaviour for a client that never said it, and the client doing the same for a
  server that never answered;
- the change written into `docs/PROTOCOL.md`.

Do not change the layout of an existing message. Add new fields at the end, or add a new message. The protocol
version in HELLO is raised only for a change old clients cannot survive, and then they are refused with a
message telling them to update.

**Other rules.** The code is GPL-3.0-or-later; code ported from elsewhere is credited in `THIRD_PARTY.md` in the
same change. Secrets (tokens, Cloudflare ids, client secrets) never go into a file, a commit or a PR. Never add
game files, dumped game code or Rockstar / Take-Two assets.

## 5. Pending work

Known open items, so you do not start them by accident. Ask the VI-MP team before picking one up.

- A sync plan for players, vehicles and NPCs, worked through in batches. The first batch is in `develop`; the
  rest is paused.
- Server-controlled time and weather (`vimp_world` and friends): in `develop`, not finished.
- A base save so a server can open the map without each player's own savegame.
- In-game testing of what 0.3.0 brought.
