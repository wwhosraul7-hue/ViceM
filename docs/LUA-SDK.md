# Lua SDK for the editor

VI:MP ships editor metadata for [Lua Language Server (LuaLS)](https://luals.github.io/).
It adds completion, parameter/return hints, and diagnostics for scripting APIs not available on the
current side. It does not change the runtime, load resources, or certify a native inside the game.

## Set up a workspace

Open [VI-MP.code-workspace](../examples/luals-resource/VI-MP.code-workspace) in an editor with LuaLS.
The example has separate client, server and shared folders, each with a `.luarc.json`. To set up your
own resource, copy that layout and point `workspace.library` at your checkout's SDK directories
(using paths relative to each LuaLS workspace, or absolute paths):

| Resource scripts | SDK directories to add |
|---|---|
| Client | `sdk/luals/shared`, `sdk/luals/client` |
| Server | `sdk/luals/shared`, `sdk/luals/server` |
| Shared | `sdk/luals/shared` only |

Do not add both the client and server libraries to one workspace: their globals can share a name
with different signatures. Keep `fxmanifest.lua` outside these script workspaces; it is a separate
manifest DSL. Do not list any SDK files in the manifest or `require` them. The sample's manifest
is only a template; deployment isn't needed for autocomplete or the tests.

## What is typed

- The public VI:MP/FiveM APIs documented in `tools/vimp_api_docs.json`, plus a small reviewed
  native seed whose IDs and argument kinds match the client's Lua table. Some grouped aliases
  appear for name completion without a precise signature when the published entry doesn't
  describe them separately. An absent native does not mean it is unavailable at runtime.
- LuaLS sees model keys as **integers**, not floats. `VimpModelKey` names the 64-bit value:
  keep the signed Lua integer bit pattern (such as `GetEntityModel(ped)`), or use a hexadecimal
  **string** where the function documents that input. A 32-bit JOAAT name hash isn't a model
  key. The alias documents that difference; LuaLS cannot prove two integers have different
  origins.
- This is standard Lua 5.4 analysis. Some CfxLua syntax, such as backtick hash literals, is
  outside LuaLS's grammar; use an ordinary `GetHashKey('NAME')` call to avoid a false syntax
  error in editor fixtures. The editor cannot verify coroutine-only or in-game prerequisites.
- Resource-local exports and event payloads are defined by those resources. The SDK does not
  infer the types of arbitrary exports or remote event arguments.

## Keep it current

Update VI:MP's source metadata and run:

```sh
python3 tools/gen_luals_sdk.py
python3 tools/gen_luals_sdk.py --check
python3 tools/test_luals_sdk.py --lua-language-server /path/to/bin/lua-language-server
```

CI checks stale generated files, newly undocumented prelude globals, clean examples, and wrong-side
and wrong-type negative fixtures. The historical list in `tools/luals_sdk_baseline.json` tracks
existing undocumented globals; document one before removing its baseline entry. Don't add new entries to
that list to silence a failure. The editor files contain no offsets or game assets.
