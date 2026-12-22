# Resources and scripts (FiveM-compatible)

For editor completion and client/server API checks, set up the [LuaLS SDK](LUA-SDK.md).

VI:MP runs resources shaped like FiveM's: a folder with an `fxmanifest.lua` and Lua 5.4 scripts for the server, the
client, or both, started from `server.cfg`. The goal is to copy a FiveM resource into `resources\` and have it work
unchanged (the test case is pma-voice). `docs/FIVEM-COMPAT.md` has the full picture. Maps (`map` files, `stream/` folders): `docs/MAPS.md`.

```
vimp-server --cfg server.cfg [--resources folder]
```

`server.cfg`: `ensure`/`start`/`stop`, `set`/`setr`/`sets` (convars; `setr` also reaches the clients), `exec`.
`[category]` folders inside `resources\` are walked as in FiveM. What you type in the server window runs as a
command (`RegisterCommand`, source 0). `server-data\` is a small working example, with the default
resources below; the release zip's `server\` folder is made from it. It is the
[VI-MP/server-data](https://github.com/VI-MP/server-data) repo, included here as a git submodule: change the
resources there, then move the submodule to the new commit.

## Lua, JavaScript and C#

Lua is the language every VI:MP server runs. A resource may also have JavaScript and C#, as in FiveM, with FiveM's
APIs; both are **off by default** on servers and in games until they have been tried with real resources.

| | Lua | JavaScript | C# |
|---|---|---|---|
| Server | always | `set vimp_js 1` (Node.js) | `set vimp_csharp 1` (.NET 10) |
| Players' games | always | the player's `js=1` (V8) | only for the servers the player names in `cs=` |
| Needs | nothing | the release's runtimes zip, on the server and for client JS on each player's PC | the same zip |

A resource names its files in `fxmanifest.lua` the same way, whatever the language:

```lua
fx_version 'cerulean'
game 'common'

server_scripts { 'server.lua', 'server.js', 'MyResource.Server.net.dll' }
client_scripts { 'client.lua', 'client.js', 'MyResource.Client.net.dll' }
```

- **One resource, one state.** JavaScript and C# run on top of the resource's Lua: the same events, exports,
  commands, state bags and KVP. A JS `on('x')` sees a Lua `TriggerEvent('x')`, and a C# export is called from Lua
  like any other (`exports.myres:triple(5)`).
- **Where it is off, it is skipped, not broken.** A server with `vimp_js 0` starts the resource's Lua and says in the
  console that its JavaScript was left out; the same in a game with `js=0`. So keep what a server cannot do without
  (checks, saving, permissions) in Lua or on the server side, and let JS or C# add to it.
- **Client C# is not sandboxed**: a `.net.dll` in the game can read the player's files. That is why it runs only for
  servers each player names, and why most players will not run it. Prefer Lua or JavaScript for client code.
- **Publishing on resources.vimp.app:** a server resource may hold `.js` files. Compiled C# (`.dll`) is not accepted
  there, nor installed from there by the launcher, for now: share C# resources as source, or from your own site.
- The guides: [JAVASCRIPT.md](JAVASCRIPT.md) (Node and npm packages, the client's V8, what is supported) and
  [CSHARP.md](CSHARP.md) (`CitizenFX.Core`, building a `.net.dll`, what is supported). Running them on a server:
  [HOSTING.md](HOSTING.md#javascript-and-c-resources).

## The manifest

The server runs `fxmanifest.lua` as Lua, in a state of its own, so a manifest may use variables, loops and conditions:

```lua
fx_version 'cerulean'

local parts = { 'doors', 'garage' }
for _, part in ipairs(parts) do
    client_script('client/' .. part .. '.lua')
end
```

- Any name that is not Lua's own is a directive. It takes text, a number, `true`/`false` or a list of them. A list
  under a name that ends in `s` gives one entry each of the name without it (`client_scripts` -> `client_script`).
- A second value is kept as JSON under `<name>_extra`: after `resource_type 'map' { gameTypes = { freeroam = true } }`,
  `GetResourceMetadata(res, 'resource_type_extra', 0)` is `{"gameTypes":{"freeroam":true}}`.
- It has `table`, `string`, `math`, `utf8`, `coroutine` and `json`: no files, no system, none of the server's functions,
  and it is stopped if it runs for too long.
- **A manifest with an error** (a missing comma, an apostrophe inside `'...'`) is read as plain text instead, as
  older servers read all of them, and the console says the line to correct: `resource shop: its manifest has an error and was
  read as plain text: fxmanifest.lua:5: ...`. Plain text does not know variables, loops or conditions.

## The server decides: chat, player list, name tags, blips

Chat, the player list, the name tags and the player blips are drawn by the client itself (native, so they look
like the game), but each is **on only while the server runs its resource**. `ensure chat` and every player has
chat; leave it out (or `stop chat` while the server runs) and nobody has it. No setting on a player's side
brings one back: the player's settings are only the keys (`chat_key`, `players_key`, `voice_key`...), the chat's line
counts, the voice devices and volumes, and `ui_scale`.

| Resource | While it runs, every player has | It also does (Lua, yours to change) |
|---|---|---|
| `chat` | The text chat; the server relays chat lines. Without it only commands get through (the F8 console sends them) | Says who joins, who leaves and who dies ("Ana killed Beto", "Ana ran over Beto", "Beto died") |
| `playerlist` | The player list (`players_key`, F3) | nothing: a manifest only |
| `playernames` | Name tags over the other players | nothing: a manifest only |
| `playerblips` | A blip on every other player in range (`vimp_range`, 300 m by default), minimap and map; with `Config.Global = true`, blips for all live players on the whole map | `config.lua` (`Config.Global`), `server.lua` hands it to VI:MP (`VimpSetGlobalBlips`) |
| `voice` | Voice chat ([VOICE.md](VOICE.md)): proximity voice and its HUD. VI:MP only carries voice; without a voice resource (this one, pma-voice...) no microphone opens | Sets the distance (`voice_range`) through the Mumble natives and draws the HUD |
| `pvp` | The commands `/passive`, `/pvp` and `/team` (the rule itself is `vimp_pvp`) | Registers them and hands them to the server (`VimpPvpCommand`) |

How it works: the server looks at the started resources, by name or by what their fxmanifest says they
`provide`, and tells every client in the replicated convar `vimp_features` (`chat,playerblips`, or `none`), when
a player joins and again whenever a resource starts or stops. So a chat of your own takes the place of the
default one by being named `chat` or saying `provide 'chat'` (the native chat window shows with it; add
`setr vimp_ui_chat off` to hide the native one and draw yours). A resource with another name that draws its own
tags or blips needs nothing: leave `playernames` or `playerblips` out.

`Config.Global` in `resources/playerblips/config.lua` is `false` by default (it was the `vimp_global_blips` convar
before `VimpSetGlobalBlips`; the server now ignores that convar and says so). When `true`, clients that support the feature receive fresh
positions for every live player once a second, even outside `vimp_range`; nearby copies keep their ordinary attached
blips instead of getting a duplicate coordinate marker. This discloses every player's position to every participating
client, so enable it only when that is appropriate for the server.

A server started without a `server.cfg` runs no resources and says nothing: everything is on there, as on a
server older than 0.3.1. A client older than this change does not read `vimp_features` and keeps its own
`vimp.ini` switches; the server still relays no chat without the `chat` resource.

A `server.cfg` from before voice became a resource has no `ensure voice`: see [VOICE.md](VOICE.md#updating-a-server-from-before)
for the line to add (VI:MP's window adds it once to the server it hosts).

## Default resources

The server comes with these in `resources\`, and its example `server.cfg` ensures them. Remove an `ensure` line
to do without one.

| Resource | What it does |
|---|---|
| `chat`, `playerlist`, `playernames`, `playerblips`, `voice`, `pvp` | The optional parts of VI:MP: see "The server decides" above |
| `hardcap` | Refuses a player while the server holds `sv_maxclients` players, also when a script lowers it while the server runs |
| `admin` | `/players` (ids, names, distance), `/tp <id\|name>`, `/bring <id\|name>`, `/announce <text>`. Each needs ACE `command.<name>`; `players` typed in the server window also shows licenses |
| `sessionmanager` | `exports.sessionmanager:getSession()`, `GlobalState.sessionPlayers`, `session` in the server window, and an answer to the old `hostingSession` event |
| `oxmysql` | FiveM's `MySQL.*` (oxmysql's and mysql-async's names) and `exports.oxmysql`, on the server's own database (below). Ensure it before the resources that use it |
| `vimp-speedometer` | A speedometer for whoever drives, bottom right: the speed, a rev counter with shift lights and the gear (worked out from the speed and the car's top speed, like an automatic: GTA VI has no natives for either), and the engine's and body's health. `config.lua`: units, place, size, colour, passengers. A page (NUI): not in exclusive fullscreen |
| `mysql-async` | Not ensured: only there so that `@mysql-async/lib/MySQL.lua` is found. The same as `oxmysql` |
| `spawnmanager` | FiveM's exports (`addSpawnPoint`, `spawnPlayer`, `setAutoSpawn`...) for gamemodes that call them. It does nothing until a script uses it. A spawn point's `model` (a 64-bit key, `'0x...'`) is applied with `SetPlayerModel` |
| `basic-gamemode` | The server's say on where players start (`Config.spawn`), which body they get (`Config.model`) and that they come back there after dying (`Config.respawn`), through `spawnmanager`. `config.lua`; with both nil that part does nothing and `vimp_spawn` alone places players. A player the game brings back on a hospital's roof after dying is put at that hospital's door (`Config.hospitals`). A server with its own spawn logic stops it |

`playerblips`, `hardcap`, `sessionmanager` and `spawnmanager` are adapted from vimp (gecko-vimp), GPL-3.0-or-later
(`THIRD_PARTY.md`). Its other resources are not included: `chat` and `playernames` are part of VI:MP itself;
`mapmanager` still needs resource metadata on the client, and
`basic-gamemode` needs `mapmanager`; `races` is driven by client commands, which cannot be typed in VI:MP's chat
yet, and draws with natives VI:MP has no names for; `rconlog` logs chat lines through an event VI:MP's server does
not raise.

## From resources.vimp.app (the window's Resources tab)

The VI:MP window lists the resources of [resources.vimp.app](https://github.com/VI-MP/resources): VI:MP's own
(marked official) and the community's, each version reviewed before it shows. **Install** puts one in place in one
click:

- **Server** resources go into the resources folder of the server the window hosts (My server), and are added to
  its `server.cfg` start list, what they need first (installed too, when the hub has it). Everyone on that server
  gets them. A server that runs needs a restart to start a new one.
- **Personal** ones (a page or a theme: no Lua at all, so never a mod menu) go into a `personal` folder beside
  config.ini. Only you see them (below).

Each download is checked before anything is unzipped: its SHA-256 must be the one the hub lists, and its files
must follow the hub's rules (one folder named as the resource, no programs or libraries, no Lua in a personal one).
A folder the hub installed has a `.vimp-hub.json`; a folder of the same name that you put there yourself is never
replaced. Updating or removing one moves the old folder to `hub-backups` beside config.ini instead of deleting it.
`resources_hub` in config.ini's `[vimp]` points the tab at another hub (`http://127.0.0.1:<port>` for one on this PC).

## Your own pages and theme (personal resources)

The launcher tells the game where the `personal` folder is (`VIMP_PERSONAL_DIR`; `personal_dir` in vimp.ini for
another one), and the game shows what is installed there (`client/personal.h`):

- **Pages** (kind `page`) are drawn over the game like a resource's page, once you are in a server and its files
  are in. Each is sandboxed apart from the server's pages (`cli/src/nui.rs`): it loads only its own files (nothing
  from the internet), sends nothing to any server, has no callbacks, never takes the mouse or the keyboard, cannot
  reach the server's pages, and goes under the pause menu. What it gets, ten times a second, is a `message` event
  with only what you already see on your screen, never another player:

  ```json
  {"type": "vimp:state", "version": 1, "alive": true, "health": 200, "maxHealth": 200,
   "position": [123.45, -678.9, 21.3], "heading": 90.0, "camHeading": 75.5, "speed": 12.5, "kmh": 45, "mph": 28,
   "vehicle": {"driver": true, "engine": 1000, "body": 987}, "time": {"hour": 14, "minute": 5},
   "weather": "am_sunny", "weatherHash": 1234567, "voice": {"on": true, "talking": false, "mode": "ptt", "range": 15},
   "paused": false}
  ```

  `heading` is where your character faces and `camHeading` where the camera looks (what a compass shows), both in
  degrees from 0 to 360, the game's way (in GTA V 90 is west; the official compass checks it against how you move).
  Clients up to 0.3.0-beta.3 sent `heading` in radians and no `camHeading`: a page can tell them apart by that.
  `vehicle` is `null` on foot; `weather` is `null` for a weather not in the trainer's list (`weatherHash` is the
  game's). A page reads it with `addEventListener('message', e => { if (e.data.type === 'vimp:state') ... })`.
  A server turns them off for its players with `setr vimp_personal 0`; you with `personal_pages=0` in vimp.ini.
- **A theme** (kind `theme`) changes the colours of VI:MP's own interface (name tags, chat, player list, notices).
  `theme.json` names them, `#RRGGBB` each, any left out stay as they are:

  ```json
  {"colors": {"night0": "#0B0914", "night2": "#1C1730", "flamingo": "#FF4F8B", "sunset": "#FF9A4D",
              "aqua": "#27D3C3", "sun": "#FFD166", "sand": "#FFF3E4", "mist": "#A99FC2", "mist2": "#6F668C",
              "ok": "#3EE0A1", "warn": "#FFC247", "danger": "#FF5A3C"}}
  ```

  night0 the darkest background, night2 panels, flamingo the main accent, sunset the second, aqua highlights, sun
  gold (the badge), sand text, mist and mist2 quieter text and lines, ok/warn/danger good, careful and bad. The one
  installed last is used, or the one `theme=` in vimp.ini names (`theme=none`: VI:MP's own). It is read when the
  game starts, and a server cannot turn it off. Fonts and pictures in a theme are for a later version.

What the game did with each is in vimp.log (`personal:` and `theme:` lines).

## Changing resources while the server runs

Edit a script and restart its resource from the server window; the server keeps running and players stay in.

| Command | What it does |
|---|---|
| `restart <resource>` | Stops it, reads its folder and `fxmanifest.lua` from disk again, and starts it. Only for a started resource |
| `ensure <resource>` | Starts it if it is stopped, restarts it if it runs |
| `start <resource>` | Starts it, and first its dependencies that are not running |
| `stop <resource>` | Stops it, and first the started resources that depend on it |
| `refresh` | Scans `resources\` again, updates the server script catalog, and fires `onResourceListRefresh` |

Each explicit refresh fires the server-side `onResourceListRefresh()` event once, with no arguments, after the
catalog has been updated. Refresh does not start or stop resources. Server scripts can enumerate installed resources
(including stopped ones) with `GetNumResources` and `GetResourceByFindIndex`; a running resource remains listed even
if its manifest is removed. A resource that chooses to start something from the handler can use
`ExecuteCommand('start name')` with its existing ACE permission; the command is processed after the handler, not
reentrantly.

Stopping a resource runs `onResourceStop` and `onServerResourceStop` in every resource (the stopping one too), then
closes its Lua state: its event handlers, threads, timers and exports go with it, and so do its commands
(`RegisterCommand`) and the access entries they added. State bags and convars stay, as in FiveM: they belong to the
server. Every player that runs scripts gets STOP (the client runs `onClientResourceStop` and `onResourceStop`,
closes the resource's Lua state, removes its commands and key mappings) and, on a restart, the new files and START.
Players who join later get the new version. A restart also restarts the resources that depend on the restarted
one, after it.

**Vetoing a start.** Start the supervising resource first. Its synchronous server handler can
reject a candidate by name, both during `server.cfg` startup and when using the console:

```lua
AddEventHandler('onResourceStarting', function(name)
    if name == 'maintenance_only' then CancelEvent() end
end)
```

Call `CancelEvent()` before returning or yielding. A vetoed resource never runs its scripts, registers
commands/exports, or supplies client files. Its dependents cannot start. On a restart, the old versions
have already stopped; they are not rolled back. A subsequent `ensure` can try again.

**Autoreload.** With `set vimp_autoreload 1` in `server.cfg` (off by default), the server looks at the files of
every started resource a few times a second and restarts a resource once its files changed and then stayed unchanged
for 300 ms (one save often writes several files). Folders starting with a dot and `node_modules` are left out. A
script can turn it on or off with `SetConvar('vimp_autoreload', '1')`.

Before an automatic restart, VI:MP checks the replacement manifests, the dependency order, and the declared
server/client files of the resources the restart would affect. It compiles Lua, including FiveM backtick literals,
without running the replacement scripts. A missing file, malformed manifest, missing/cyclic dependency or Lua
syntax error keeps the running versions and their client files in place. The console says what failed; the next
edit to the watched resource triggers another attempt. The validated entry point bytes and client files are
used for the restart, even if old stop handlers write over the edited files. Staging is limited to 128 resources,
4,096 files and 64 MiB per restart (1 MiB per manifest). Server scripts can still import a file with
`@resource/path`. The client does not receive these external paths, so declaring one as a client or shared
script blocks automatic restart; put the distributable client script inside the consuming resource instead.

This check does not validate JavaScript or C# syntax, dynamic includes, code that throws at startup, or a later
`onResourceStarting` veto; it does not roll back after the restart begins. The manual `restart` and `ensure`
commands retain their existing behavior.

**Permissions.** From the server window the commands are always allowed. From a script, `ExecuteCommand('restart
x')` runs as `resource.<name>` and needs the right, as in FiveM:

```
add_ace resource.myadmin command.restart allow
add_ace group.admin command allow    # every command, these included
```

The command runs once the script that asked has returned, so a resource may restart itself.

## Status

| Part | Status |
|---|---|
| `fxmanifest.lua` run as Lua, globs, dependencies, `convar_category` | done (`server/src/resources.rs`) |
| Server scripts: one Lua state per resource | done (`server/src/script.rs`, `prelude.lua`) |
| Events: AddEventHandler, RegisterNetEvent, TriggerEvent, TriggerClientEvent(Internal), `source`, GetInvokingResource | done |
| Threads: CreateThread, Wait, SetTimeout, promise, Citizen.Await | done |
| Exports between resources, function references | done |
| Convars, commands, msgpack, json, vector2/3/4, GetHashKey | done |
| State bags: Player(id).state, GlobalState, Entity(id).state, AddStateBagChangeHandler | done; replicated to clients |
| Players: GetPlayers, GetPlayerName, GetPlayerPed, GetEntityCoords, DropPlayer, `vimp:<name>` identifiers | done |
| Events playerJoining, playerDropped, onResourceStarting, onResourceStart, onResourceStop | done |
| `playerConnecting` with deferrals | done (`server/src/deferral.rs`, below) |
| Latent events: TriggerLatentClientEvent(Internal), TriggerLatentServerEvent(Internal) | done (`proto/src/latent.rs`, `client/latent.h`) |
| `restart`, `ensure`, `start`, `stop`, `refresh` while the server runs; `vimp_autoreload` | done (`server/src/manager.rs`) |
| ACE permissions | done (`server/src/ace.rs`) |
| FiveM's limits on events from clients (`rateLimiter_netEvent*`) | done (`server/src/ratelimit.rs`) |
| Kick and ban: console, chat commands with ACE, `bans.json`, TempBanPlayer (10 minutes) | done (`server/src/bans.rs`, `admin.rs`) |
| Client scripts in vimp.asi | done (`client/scripts.cpp`) |
| JS scripts | no (skipped with a warning) |
| Voice (Mumble* functions) | state only, no audio yet |
| NUI (resource HTML pages) | done: a WebView2 window over the game (`docs/NUI.md`) |

## Saving data

What a resource keeps goes in one SQLite file, `vimp.db` beside `server.cfg`, made on first start
(`set vimp_db "data/game.db"` for another file; `set vimp_db off` keeps it in memory, gone when the server stops).
A server that cannot open its file stops, so that nobody plays and loses what they did. Back it up like any file;
copy it while the server is stopped (or keep `vimp.db-wal` with it).

**Server KVP**, as in FiveM: `SetResourceKvp`, `SetResourceKvpInt`, `SetResourceKvpFloat` (and `NoSync`),
`GetResourceKvpString/Int/Float`, `DeleteResourceKvp`, `StartFindKvp`/`FindKvp`/`EndFindKvp`. Each resource has its
own keys. Every write is kept at once (`FlushResourceKvp` does nothing).

**SQL through oxmysql.** FiveM's economy, garage and inventory resources (ESX, QBCore, ox) use MySQL through
oxmysql. VI:MP has no MySQL of its own: its `oxmysql` resource answers the same calls from SQLite, so they run
unchanged (for a MariaDB or MySQL server, see below):

```lua
-- fxmanifest.lua: server_scripts { '@oxmysql/lib/MySQL.lua', 'server.lua' }
local id = MySQL.insert.await('INSERT INTO users (identifier, money) VALUES (?, ?)', { license, 100 })
local money = MySQL.scalar.await('SELECT money FROM users WHERE identifier = @id', { ['@id'] = license })
MySQL.update('UPDATE users SET money = ? WHERE id = ?', { money + 50, id }, function(changed) end)
```

- `query`, `single`, `scalar`, `insert`, `update`, `prepare`, `transaction`, `rawExecute`, each with `.await`;
  `MySQL.Async.*` and `MySQL.Sync.*` (mysql-async); `exports.oxmysql:query(...)` and the rest, also `*_async` and
  `*Sync`; `MySQL.ready`.
- Parameters: a list for `?`, or names for `@name` / `:name`, with the sign or without (`{ id = 1 }`). A missing
  one is NULL.
- Answers as oxmysql gives them: rows as tables by column name, `tinyint(1)` and `boolean` columns as true/false,
  DATE, DATETIME and TIMESTAMP as milliseconds since 1970 (UTC), `{ affectedRows, insertId }` for the rest.
- MySQL's common forms are turned into SQLite's: `AUTO_INCREMENT`, `ENGINE=`, `CHARSET`, `COLLATE`, `KEY` and
  `INDEX` lines inside CREATE TABLE (made indexes of their own), `UNIQUE KEY`, `INSERT IGNORE`,
  `ON DUPLICATE KEY UPDATE ... VALUES(x)`, `enum(...)`, `UNSIGNED`, `COMMENT '...'` (in CREATE and ALTER TABLE),
  `current_timestamp()`, `ON UPDATE CURRENT_TIMESTAMP` (dropped), the backslash escapes in strings as MySQL reads
  them (`'C:\\'` is `C:\`, `\'`, `\n`, `\t`; `\%` and `\_` keep their backslash, and so does `\0`, since SQLite's SQL
  cannot hold a NUL), and the functions `NOW()`, `CURDATE()`, `UNIX_TIMESTAMP()`, `RAND()`.
  What SQLite does not understand otherwise fails with SQLite's message: MySQL-only functions, stored procedures,
  `ALTER TABLE ... MODIFY`, `SHOW TABLES`.
- A query answers at once (the file is local and SQLite answers in microseconds); a callback still runs after the
  call returns, as with oxmysql.

VI:MP's own names, without oxmysql: `VimpDbQuery(sql, params)` (rows, then the column names; or
`{ affectedRows, insertId }`; an error raises) and `VimpDbTransaction({ { sql, params }, ... })` (true, or false and
why).

**MariaDB or MySQL.** To keep what resources save through oxmysql in a database server instead, run FiveM's own
oxmysql in place of VI:MP's:

1. Replace the folder `resources/oxmysql` with a [release of oxmysql](https://github.com/overextended/oxmysql/releases)
   (the release zip, which has `dist/build.js`, not the source code).
2. In `server.cfg`, before the resources that use it:

   ```
   set vimp_js 1
   set mysql_connection_string "mysql://user:password@127.0.0.1:3306/database"
   ensure oxmysql
   ```

3. oxmysql is JavaScript, so it needs Node.js: [JAVASCRIPT.md](JAVASCRIPT.md) says where it comes from.

- `set`, never `setr`: `setr` sends the value to every player. Keep `server.cfg` private, as it holds the password.
- `[oxmysql] Database server connection established!` in the console says it works. The line
  `database: vimp.db (SQLite; ...)` still shows: server KVP, `VimpDbQuery` and `VimpDbTransaction` stay in SQLite.
- SQL reaches the database as written, so triggers, stored procedures and `FOR UPDATE` work. Nothing is copied over
  from `vimp.db`.
- Tried with oxmysql 2.15.0 (including `MySQL.startTransaction`) and 2.6.0 on MariaDB 11.8.

**Files.** `SaveResourceFile(resource, 'data/x.json', text, length)` writes inside that resource's folder only (no
`..`, no full paths), making the folders on the way. With `vimp_autoreload 1` a resource that saves into its own
folder restarts itself: save into another resource's folder, or use KVP.

## Server browser labels

Call `SetGameType('Racing')` or `SetMapName('Vice City')` from a server resource to publish these
two labels while the server is running. These calls override `sets gametype` and `sets mapname` in
`/info.json` and `/dynamic.json`. The launcher uses the game type to display its Mode; the map name is
available to panels that read server metadata. Neither call loads a map, changes gameplay, or
replicates a client convar. A private `SetConvar` does not publish or change a browser label.
Other convars stay private unless configured with `sets`.

The labels remain after a resource stops, until changed or the process restarts. An empty value
clears a label. Labels have leading/trailing whitespace and control characters removed and are
limited to 128 bytes, without cutting a UTF-8 character.

## The chat

VI:MP's chat is part of VI:MP, not a resource. What a server script says to it with FiveM's
`TriggerClientEvent('chat:addMessage', target, message)` is shown there: a string, or a table with `args` (the
author first, when there is more than one). Colours and templates are not drawn, and a line is cut at 150
characters. A client script's own `TriggerEvent('chat:addMessage', ...)` shows nothing yet.

A line typed with a slash runs the command of that name that a **server** script registered
(`RegisterCommand`); it needs ACE `command.<name>` when the command is restricted. Commands registered by client
scripts do not run from the chat yet (key mappings and `ExecuteCommand` do run them).

### Unknown slash commands

When a running resource has a handler for `__cfx_internal:commandFallback`, the server advertises
`vimpChat.commandFallback` in `/info.json`. A compatible client sends an unknown slash command from in-game
chat privately. The handler receives the command without its leading slash, with the player as `source`.
Call `CancelEvent()` synchronously to consume it; otherwise only the sender sees “Unknown command.”
The line is never broadcast or sent to `chatMessage`. The normal chat mute and rate limits still apply.
Known commands still run through their ACE checks. Console commands, `ExecuteCommand` and ordinary chat
do not raise it; clients cannot send this internal handler name directly as a net event.

### chatMessage

A line that is not a command goes to the server scripts first, as FiveM's chat resource does it:

```lua
AddEventHandler('chatMessage', function(id, name, line)   -- `source` is the player too
    if isMuted(id) then CancelEvent() end
end)
```

`CancelEvent()` keeps the line from the players: a resource can filter the chat, or carry it itself (a roleplay
chat that only reaches players nearby cancels every line and sends its own with `chat:addMessage`). With no
handler, or none that cancels, the line goes out as before. Lines the server answers itself (the PvP commands,
the admin commands and registered commands) do not raise it.

A resource that carries the chat itself (a page of its own) runs what a player typed there with
`ExecutePlayerCommand(playerId, '/car sedan')`: the command of another resource runs as if that player had typed it
in VI:MP's chat, with the player's access rights. It returns true if a command of that name ran. This one is
VI:MP's own, not FiveM's.

`/passive`, `/pvp` and `/team` are the `pvp` resource's: without it the players have no PvP commands, the rule stays
what `vimp_pvp` says, and those words are free for a resource of yours. `VimpPvpCommand(playerId, '/team 2')` is
what it calls: the server keeps the state and the cooldowns and answers in that player's chat.

The commands the server answers (the admin ones and every RegisterCommand) are listed in its
`/info.json` as `"vimpChat":{"commands":[...]}`: VI:MP clients send them to the server, list them in `/help` and
complete them with Tab. VI:MP gives players no teleport or car of its own: a server that wants them adds a resource
(the default `admin` has `/tp` and `/bring` for admins).

### A server with its own interface

VI:MP draws name tags, a player list, notices, a chat and a connection badge. A server that has its
own turns VI:MP's off for its players with replicated convars in `server.cfg`:

```
setr vimp_builtin_ui off      # all of them
setr vimp_ui_chat off         # or one by one: vimp_ui_tags, vimp_ui_players, vimp_ui_notices,
                              #                vimp_ui_chat, vimp_ui_badge, vimp_ui_drops,
                              #                vimp_ui_blips
```

`vimp_ui_drops` is the tag over a weapon on the ground ("E: pick up"); picking it up stays. A resource that draws
its own follows the server events `weaponDropped` (drop id, player, weapon as `"0x"` + 16 hex digits, rounds, x, y,
z), `weaponPickedUp` (drop id, player) and `weaponDropGone` (drop id: it lay too long or made room for a newer one).

A part's own convar wins over `vimp_builtin_ui`, so `setr vimp_builtin_ui off` with `setr vimp_ui_badge on` keeps
only the badge. It holds while a player is on that server, and never brings back a part whose resource does not
run ("The server decides" above). With the chat off its key does nothing and VI:MP's client
commands (`/help`, `/tp`...) are not there: a chat resource carries the lines and the commands (above). The join
screen, the connection-lost box and the settings menu always stay. Clients older than this ignore the convars.

### A server with a HUD of its own

GTA's HUD is the game's, not VI:MP's, so `vimp_builtin_ui` leaves it. A server that draws a HUD or a minimap of its
own (a resource's page) can turn the game's off for its players, in five packs, one replicated convar each:

| Convar | What `off` hides |
|---|---|
| `vimp_game_hud` | Player vitals, wanted stars, alert indicators, money, vehicle name and state, weapon preview, ammo, threat indicators, damage zone highlights |
| `vimp_game_navigation` | Minimap, compass, GPS direction indicators, in-world markers, door and interaction indicators |
| `vimp_game_notifications` | Area discovery, area and street names, news feed, criminal profile, relationship, help messages, tips and reminders, objective, mission updates, phone notifications |
| `vimp_game_progress` | Progression notifications, and the activities' mini scoreboard, center messages, timer and stats |
| `vimp_game_controls` | On-screen controls: in-game controls, mini-game interface, bottom-right interactions, persistent controls |

```
setr vimp_game_hud off
setr vimp_game_navigation off
setr vimp_game_notifications off
setr vimp_game_progress off
setr vimp_game_controls off
```

A pack set to `off` turns those options of the player's own Interface settings (Settings > UI) to Off while they
play on that server. Not set, or `on`: the player's own choice. Their own options come back when the convar says
`on` again, when they leave, or when VI:MP is unloaded. Only game build 1.0.2.1 is known: on another build, or when
the game's settings are not where 1.0.2.1 keeps them, nothing is changed and `vimp.log` says why in one `gamehud:`
line (`docs/ENGINE-ADDRESSES.md`). Clients older than this ignore the convars.

### A server with a pause menu of its own

On FiveM a resource draws its own pause menu by calling `DisableControlAction(0, 200, true)` every frame, so Escape
does not open the game's, and opens the game's screens from its buttons with `ActivateFrontendMenu`. On VI:MP it
works the same way, with nothing to turn on:

- `DisableControlAction(0, 200, true)` (or `199`) keeps Escape, and the pad's pause, from the game for that frame.
  While the game's own pause menu is up, Escape still reaches it, so it can be closed.
- `ActivateFrontendMenu(GetHashKey('FE_MENU_VERSION_LANDING_KEYMAPPING_MENU'), false, -1)` (or
  `FE_MENU_VERSION_LANDING_MENU`) opens GTA's settings screen, and any other menu, such as
  `FE_MENU_VERSION_MP_PAUSE`, GTA's pause menu. They are launched the way `big_map_key` launches the map
  (`docs/ENGINE-ADDRESSES.md`), on game build 1.0.2.1 only; elsewhere nothing opens and `vimp.log` says why in one
  `pause:` line.

A resource that never calls them changes nothing: Escape opens the game's pause menu, as before. Clients older than
this ignore both calls.

## Server events from the players' games

The server tells its resources what the players' games say about them. `source` is the player (for an entity, its
owner). Models and weapons are `"0x"` + 16 hex digits, as a Lua number would lose the upper bits on a client. These
come from the players' own games: a server that hands out weapons or models can check them against what it gave,
but should not pay out or punish on them alone.

| Event | Arguments | When |
| --- | --- | --- |
| `playerWeaponChanged` | player, weapon (`"0x0000000000000000"`: nothing) | the weapon in hand changes |
| `playerModelChanged` | player, model, model before (all zeros the first time) | a player's body is said or changes |
| `entityModelChanged` | entity, owner, kind (2 a vehicle, 3 a person), model, model before | the same for a vehicle or a shared person |
| `entityCreated` | entity, owner, kind | a player claims a vehicle or a shared person (FiveM gives only the entity) |
| `playerDied` | player, killer (0: nobody credited), weapon hash (0: a vehicle) | a player's health says they died |
| `playerRevived` | player | alive again after that |
| `playerMoveSuspicious` | player, speed (m/s), from (vector3), to (vector3) | An accepted player pose exceeds `vimp_move_max_speed` (150 m/s by default), measured over at least one second of server time. Detection only: the pose is still relayed; no kick or correction is applied. |

Movement reporting is always on. `vimp_move_max_speed` tunes its threshold; it defaults to 150 m/s. The first pose and five seconds after a revive are grace periods. Resources that teleport a player can call `VimpAllowTeleport(playerId, ms)` for a one-to-60000 ms grace period; see [Server API](SERVER-API.md). The detector only reports anomalies: it does not kick players, correct poses, or reject relays.

Clients get `SetPlayerOutfit(items)` and `GetPlayerOutfit()` for the player's own clothes ([NUI.md](NUI.md)).

For shared NPCs, client Lua can call `GetSharedNpcs()` to associate local handles with network IDs.
Only the owning client can read or remove pieces. Check for the functions before using them on older clients.

```lua
-- On the owner, after the resource has validated the interaction.
local function takePiece(netId, item)
    if not RemoveSharedNpcOutfitPiece then return false, "unsupported client" end
    return RemoveSharedNpcOutfitPiece(netId, item.hash, item.variant, item.category)
end
```

Use a row from `GetSharedNpcOutfit(netId)`. Both calls need NPC and outfit sync with category lookup.
Removal also respects the same edit settings as `SetPlayerOutfitPiece`. Each operation allows one capture
per 100 ms across resources. Retry `busy` later. Resolve the owner again if the claim changes. The normal
NPC sync pass checks for changes after a removal. The server resource remains responsible for authorization,
distance, permitted categories and inventory. A client report alone is insufficient proof of ownership.

### Vehicle fuel (client)

`GetVehicleFuelState(vehicle)` reads the local game vehicle and returns
`{capacity = litres, level = litres, fraction = 0..1}`, or `nil` for an invalid
handle or unreadable tank. An empty tank with a known capacity returns level zero.
`GetVehicleFuelLevel(vehicle)` returns just the litres, or `nil`.

`SetVehicleFuelLevel(vehicle, litres)` and `SetVehicleFuelFraction(vehicle, fraction)`
operate only on a local vehicle or the local client's owned network vehicle.
They return `true` only when the readback agrees to within 0.00001 of a full tank.
Invalid numbers, out-of-range values, missing tanks and remote or unowned network
vehicles return `false`. No ownership request, fuel persistence or network replication
is implied. The API reads the tank, not its damage/health value.

## playerConnecting

As in FiveM: `name`, `setKickReason` and `deferrals`, with `source` the temporary id of the player.
GetPlayerName, GetPlayerIdentifiers, GetPlayerEndpoint, IsPlayerAceAllowed, DropPlayer and TempBanPlayer take that
id; GetPlayers does not list it. `playerJoining` then gets it as its argument.

```lua
AddEventHandler('playerConnecting', function(name, setKickReason, deferrals)
    local src = source
    deferrals.defer()
    Wait(0)
    deferrals.update('Checking the list...')
    if not IsPlayerAceAllowed(src, 'join') then
        return deferrals.done('You are not on the list.')
    end
    deferrals.done()
end)
```

- `defer`, `update(message)`, `done()`, `done(reason)` and `CancelEvent()` with `setKickReason` work as FiveM's.
  A resource that stops while it defers a player refuses that player.
- The player sees `update`'s text above the connection badge, and the reason when refused. A client of VI:MP 0.2
  keeps showing "Connecting..." and reads only the first 32 bytes of a reason.
- `presentCard`: VI:MP draws no Adaptive Cards. It shows a non-blank
  [`fallbackText`](https://learn.microsoft.com/en-us/adaptive-cards/schema-explorer/adaptive-card) as plain text,
  or the card's TextBlocks when no fallback was supplied. It logs this limitation once and never calls the
  callback: a resource that waits for a card submission keeps the player waiting until the deferral times out.
  Use fallback text to explain how to proceed; it may not depend on submitting the card.
- `handover` does nothing (there is no loading screen that would read it).
- `set vimp_deferral_timeout 300` in `server.cfg` gives a long queue more time (seconds; 120 by default).

## On the wire

Client files, events, state bags and replicated convars travel as *blobs* (`docs/PROTOCOL.md`). The server only
sends them to a vimp.asi that said HELLO_SCRIPTS.

On the client, `vimp_client_player_blips` is gone (the playerblips resource has no script now): `GetConvar` gives
the default you pass.

## Testing without the game

`vimp-bot --scripts` says HELLO_SCRIPTS and prints what it receives; `--event name:hex` sends an event with its
arguments in msgpack. An example with pma-voice (a player joins radio 5):

```
vimp-server --cfg pma.cfg --resources C:\fivem-resources
vimp-bot --count 1 --prefix radio --event pma-voice:setPlayerRadio:9105
```
