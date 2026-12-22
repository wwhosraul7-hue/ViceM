# Roadmap

What the VI:MP team plans to work on, in three columns: **Now** (being worked on), **Next** (after that) and
**Later** (wanted, not scheduled). It is a plan, not a promise: items move, and some are dropped.

The `#roadmap` channel of the [Discord](https://discord.gg/PAAVfqVw6M) shows this file: the bot reads it from
`develop` and updates its message within about 10 minutes of a change being merged. How far the sync has got,
situation by situation, is in [SYNC-STATUS.md](SYNC-STATUS.md) ([vimp.app/status](https://vimp.app/status)), and
the bot shows that too.

## How to edit it

- One item per line, starting with `- `, under `## Now`, `## Next`, `## Later` or `## Done`. Other text is not
  shown on Discord.
- Keep an item short (about 100 characters), in plain English, saying what players or server owners get. A pull
  request or issue can follow in brackets: `(#123)`.
- When an item ships, move it to **Done** in the same pull request. Done keeps the last few; delete older ones.

## Now

- Better sync between players: on foot, weapons, cars and NPCs (progress in SYNC-STATUS.md)
- Find out which GTA VI natives work and what they do (github.com/VI-MP/natives)
- A better NUI: Chromium pages, drawn inside the game's frame (#329)
- Keep the scripts a server sends safer: a key of each session (#364)
- A cleaner launcher with simpler views and several installations (#234)

## Next

- Clearer in-game warnings, such as a refused connection, saying why and what to do
- Turn JavaScript and C# on by default, once tested with real resources and in the game
- Find each game build on the PC more reliably, with tests on GitHub for every build

## Later

- Pages drawn on surfaces in the world (DUI) (#349)
- Loading screens for resources (#350)
- A base save, so a server opens the map without each player's own savegame (#141)

## Done

- Pick and switch servers inside the game (F2 > Servers) (#330)
- Chat, player list, name tags and blips are resources the server can leave out
- Players' game files are checked: modified clients and trainers are kept out (#215)
- Servers on Pterodactyl update themselves when a release comes out
- Resources can use a real MySQL or MariaDB server through FiveM's oxmysql
- JavaScript and C# resources (off by default while they are tested)
