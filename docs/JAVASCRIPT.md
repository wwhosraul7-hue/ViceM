# JavaScript (`vimp_js`, `VIMP_JS`)

A resource's JavaScript runs as it does in FiveM. Its **server** scripts run in Node.js and its **client** scripts run
in V8 inside the players' games. Both get FiveM's JS API and sit next to the resource's Lua, talking to it. The two
sides share one implementation of that API (`server/src/js_api.js`). Both are **off by default** until they have been
tested with real resources and, for the client, in the game.

- [Server JavaScript](#server-javascript-nodejs): `set vimp_js 1` in `server.cfg`. Node.js is in the runtimes zip.
- [Client JavaScript](#client-javascript-v8-in-the-game): `js=1` in the player's `vimp.ini`. V8 is in the runtimes zip.

The main zip carries the `vimp.asi` built for JavaScript. The runtimes themselves are in a zip of their own:

### The runtimes zip

Each release publishes `VI-MP-runtimes-v<version>-x64.zip` next to the main zip: V8 (`v8`), Node.js (`node`) and the
.NET 10 runtime for [C#](CSHARP.md) (`dotnet`), about 88 MB. They are not in the main zip so that every update does
not download them for players who never use them. Whoever turns JavaScript or C# on, on a server or in the game,
extracts that zip once into the VI:MP folder (beside `vimp.exe` and `vimp-server`). Updates add and replace files but
never remove them, so the folders stay; take the zip again only when a release's notes say the runtimes changed.
`SHA256SUMS.txt` on the release page lists the zip and every file in it.

## Server JavaScript (Node.js)

### Turning it on

1. Extract the [runtimes zip](#the-runtimes-zip) into the server's VI:MP folder: Node.js 26 goes into a `node`
   folder beside `vimp-server` (`tools\fetch-node.ps1` downloads it, checked against nodejs.org's SHA-256). Without that folder, `vimp-server`
   takes `node` from the PATH, 18 or newer. Players need nothing for server JS.
2. In `server.cfg`, before the `ensure` lines:

   ```
   set vimp_js 1
   ```

3. A resource names its JS like its Lua: `server_script 'server.js'` or `server_scripts { 'server/*.js' }`. A
   resource may have both; they share its events, exports and commands. For npm packages, run `npm install` in the
   resource's folder: `require` finds its `node_modules`.

When the first JS resource starts, the console says `[js] Node.js v26.15.0 runs the resources' server JavaScript (vimp_js)`.
Without `vimp_js`, a resource's JS is skipped with a line that says how to turn it on. When Node cannot start, the line
says why (`Node.js not found (node): extract the release's VI-MP-runtimes zip into VI:MP's folder (its node folder goes beside vimp-server), install Node.js 18 or newer, or set
vimp_js_node`).

| Convar | Default | What it does |
|---|---|---|
| `vimp_js` | `0` | `1` runs the resources' server JavaScript in Node.js. Read when each resource starts |
| `vimp_js_node` | `node\node.exe` beside `vimp-server` (on Linux `node/bin/node`, Node.js's own tarball extracted as `node`, or `node/node`), else `node` on the PATH | Another Node.js program (18 or newer) |

### What a server script has

FiveM's server JS API, plus Node.

- **Events**:
  - listening: `on` / `addEventListener` / `AddEventHandler`, `onNet` / `addNetEventListener` / `RegisterNetEvent`,
    `removeEventListener`;
  - sending: `emit` / `TriggerEvent`, `emitNet` / `TriggerClientEvent`, `TriggerLatentClientEvent`;
  - also `CancelEvent`, `WasEventCanceled` and `GetInvokingResource`.

  While a handler runs, `source` is the player it came from (a number), as in FiveM: copy it before an `await`.
- **`playerConnecting`** with `setKickReason` and `deferrals` (`defer`, `update`, `presentCard`, `done`), also after
  an `await` or a timer.
- **Exports**: `exports('name', fn)` and `exports.resource.name(...)`, between JS and Lua resources both ways. A JS
  export that returns a promise is FiveM's `__cfx_async_retval`: a Lua caller in a thread waits for it and gets its
  value, a JS caller gets a promise.
- **Ticks and timers**: `setTick` / `clearTick`, and Node's `setTimeout`, `setInterval`, `setImmediate`. An async tick
  is not started again until it has settled. All of them go when the resource stops.
- **State bags**: `GlobalState`, `Player(id).state`, `Entity(id).state`, with `.set(key, value, replicated)`.
- **Players**: `getPlayers()`, `getPlayerIdentifiers(id)`, `getPlayerTokens(id)`.
- **Natives**: every server function of VI:MP's Lua ([SERVER-API.md](SERVER-API.md)) under the same name:
  `GetPlayerName(source)`, `DropPlayer`, `GetConvar`, `SetConvar`, `RegisterCommand`, `ExecuteCommand`,
  `IsPlayerAceAllowed`, `SetResourceKvp`, `SaveResourceFile`... A vector comes back as an array `[x, y, z]`.
- **Node**:
  - `require`, which finds Node's modules and the resource's `node_modules`;
  - `Buffer`, `process`, `fetch` and sockets;
  - `console`: each line goes to the server console as `[resource] ...`, like Lua's `print`.

### How it works on the server

- `vimp-server` starts one Node process the first time a resource with JS starts (`server/src/js.rs`). It gives that
  process `server/src/js_api.js` followed by `server/src/js_host.js`. Each resource gets its own V8 context, as in
  FXServer.
- Calls are synchronous both ways, as FiveM's are, and they nest: a JS handler can call a Lua export that calls a JS
  export.
- Node and the server talk over Node's stdin and stdout. In Node, a worker thread reads stdin, and the main thread
  waits on it with `Atomics.wait` while a call is out.

### Server limits, for now

- **Speed.** A call from JS into the server goes to another process and back: about 40 µs, so about 25 000 a second
  (measured on Windows with Node 22). FiveM's natives are calls inside one process. A script that calls natives in a
  tight loop every tick is slower than in FiveM. Calls the other way (events, exports into JS) cost the same.
- **Node's own callbacks.** Code that runs from Node's own loop (a timer, a socket, `fetch`) is served on the server
  loop's next pass, within a few milliseconds.
- **If Node stops** (a crash), the JS of every resource stops until the server restarts. The console says so once.
- **Scripts** are classic scripts, as in FiveM: no top-level `import`; use `require`.
- Not yet tried with big real JS resources or txAdmin.

## Client JavaScript (V8, in the game)

See [Game frame capture](CLIENT-API.md#game-frame-capture) for `TakeVimpScreenshot`, its parameters, return value and a client example.

### Turning it on

1. **VI:MP's release** has it: its `vimp.asi` is built with `-DVIMP_JS=ON`. V8 comes in the
   [runtimes zip](#the-runtimes-zip): extracted into the VI:MP folder, it is a `v8` folder beside `vimp.exe` (about
   50 MB). To build it yourself:

   ```
   tools\fetch-v8.ps1
   cmake -S client -B build\client -A x64 -DVICEHOOK_DIR=C:\vicehook -DVIMP_JS=ON
   cmake --build build\client --config Release
   ```

   `tools\fetch-v8.ps1` downloads V8 13.0 into `third_party\v8` and checks it (see `THIRD_PARTY.md`). The build puts
   V8's files in `build\client\Release\v8`. A `vimp.asi` built without `VIMP_JS` (the default of a build of your
   own) is the same as before and needs no `v8` folder.
2. **The player** puts `js=1` in `vimp.ini`. `vimp.asi` then loads V8 from the `v8` folder beside the `vimp.exe`
   that started the game (else the one beside `vimp.asi`) and writes `scripts: JavaScript ready (V8 13.0.245.25)` in
   `vimp.log`. It also tells the server, with `HELLO_JS` ([PROTOCOL.md](PROTOCOL.md)).
3. **The server** needs nothing. `vimp_js` is for server JS only. A resource names its client JS like its Lua:
   `client_script 'client.js'`.

The server lists a resource's `.js` client scripts only to games that said `HELLO_JS`. Any other game gets only the
Lua scripts, as before: an older `vimp.asi`, a `vimp.asi` without `VIMP_JS`, or `js=0`. It still downloads the `.js`
files. When V8 cannot load, `vimp.log` says why (`v8.dll did not load from ... (error 126)`) and the game goes on with
Lua only. V8's DLLs need the Visual C++ 2015-2022 x64 runtime.

### What a client script has

FiveM's client JS API.

- **Events**:
  - listening: `on` / `addEventListener` / `AddEventHandler`, `onNet` / `addNetEventListener` / `RegisterNetEvent`,
    `removeEventListener`;
  - sending: `emit` / `TriggerEvent`, `emitNet` / `TriggerServerEvent`, `TriggerLatentServerEvent`.

  While a handler runs, `source` is the sender.
- **Exports** both ways with Lua, in the same resource and between resources, with async exports as on the server.
- **Ticks and timers**:
  - `setTick` / `clearTick`, `setTimeout`, `setInterval`, `setImmediate`, run each frame as in FiveM;
  - `queueMicrotask`, promises and `async` / `await`.
- **State bags**: `GlobalState`, `LocalPlayer.state`, `Player(id).state`, `Entity(id).state`.
- **Natives** by their FiveM names, as the resource's Lua has them: the game's (`client/natives_fivem.inc`) and
  VI:MP's own (`PlayerPedId`, `GetPlayerServerId`, `CreateVehicle`...).
  - `GetEntityCoords(PlayerPedId(), false)` gives `[x, y, z]`.
  - `Citizen.invokeNative(hash, ...)` calls a native by its hash.
  - A native is looked up the first time a script uses its name. A name that is none is `undefined`.
- **NUI** through the Lua functions of the same names: `SendNUIMessage`, `RegisterNUICallback`,
  `RegisterNuiCallbackType` with `on('__cfx_nui:name', (data, cb) => ...)`, and `SetNuiFocus`.
- **The rest of the client API** of VI:MP's Lua: `RegisterCommand`, `ExecuteCommand`, `GetConvar`, KVP, key mappings...
- **Other globals**:
  - `console`: lines go to `vimp.log` and the F8 console as `[resource] ...`;
  - `TextEncoder`, `TextDecoder`, `msgpack_pack`, `msgpack_unpack`;
  - `global`, `window`.
- Not there, as in FiveM's client: `require`, Node and `fetch`.

### How it works in the game

- `vimp.asi` starts V8 once (`client/js.cpp`), with one isolate and a host context. The host context runs the shared
  API (`server/src/js_api.js`) and `client/js_client.js`. Each resource gets its own context.
- Everything runs on the game's script fiber. Each entry into V8 sets V8's stack limit from the fiber's own stack.
- Errors:
  - a script error gives the file and line (`jsdemo/client.js:2: SyntaxError: ...`) or the stack;
  - an error in a handler, tick or timer goes to the log, and the rest go on;
  - an unhandled promise rejection is logged with its resource;
  - all of them trigger `onClientScriptError` ([CLIENT-API.md](CLIENT-API.md#script-errors)).
- A run of JS longer than 10 seconds, such as an endless loop, is stopped, and the game goes on. V8's heap is
  limited to 1 GB.

### Client limits, for now

- **Speed.** A native call from JS goes through the resource's Lua, as msgpack both ways: about 2 µs, measured with
  `scripts_test`'s stubbed natives. That is about 0.1 µs to a JS export in the same resource, and about 6 µs to a Lua
  export in another resource.
- **resmon** counts a JS resource's time with its Lua. Its memory column is still the Lua state's only.
- **Tested** with `scripts_test` (below), where the natives are stubbed, and in the game, with the same demo resource.
- **Size and updates.** V8 is about 50 MB beside `vimp.exe` (17 MB of the runtimes zip). The build is pmed/v8-nuget's newest listed build,
  13.0.245.25; take newer ones as they come, as browsers do.

## Both sides

- The JS API is the resource's Lua state underneath. A native called from JS runs the Lua function of the same name
  in that resource (`server/src/prelude_runtimes.lua`). A JS handler is a function reference (`resource:jsN`) that Lua
  keeps. So JS and Lua see the same events, exports, commands and state bags, in the same order.
- Values cross as msgpack, as in FiveM: functions as references (extension 10), vectors as extensions 20 to 23.
- `resmon` counts a JS resource's ticks and timers.

## Tests

- **Server**: `cargo test --release -p vimp-server javascript`. It covers:
  - JS and Lua resources together: events both ways, net events, exports both ways with an async one, commands,
    `setTick`, timers, state bags, deferrals;
  - `require` of a local file and of a `node_modules` package, stop and restart;
  - script errors, and Node missing.

  These tests need `node` on the PATH. They are skipped with a note when it is not there. The simulation test
  `javascript_client_scripts_are_listed_only_to_clients_that_run_them` checks `HELLO_JS`.
- **Client**: build with `-DVIMP_JS=ON`, then run:

  ```
  target\release\vimp-server --bind 127.0.0.1:7799 --cfg testdata\js\server.cfg
  set VIMP_TEST_JS=1
  build\client\Release\scripts_test 127.0.0.1:7799 8
  ```

  The `jsdemo` resource's JS and Lua halves call each other. They cover events with the server both ways, exports,
  natives, `setTick`, timers, `async` code, a state bag, a command and three errors thrown on purpose, of which
  `onClientScriptError` hides one. `scripts_test` ends with 0 when every script loaded and the Lua half
  had no error.
