# Per-server keys: protecting players' licenses

This is for **server owners**. It explains what changes in how VI:MP identifies players, what an updated server does,
what an older server does, and what you have to do. Short version: **update `vimp-server`, back up one more file,
and learn three console commands.** There is nothing to configure.

It is on by default in the game from 0.3.1-beta.5. Players do nothing; one who needs to can turn it off with
`server_keys=0` in `vimp.ini`. See [For players](#for-players).

- [Why this exists](#why-this-exists)
- [What you have to do](#what-you-have-to-do)
- [How it works](#how-it-works)
- [What each kind of server does](#what-each-kind-of-server-does)
- [Console commands](#console-commands)
- [When a player cannot get in, or shows up as new](#when-a-player-cannot-get-in-or-shows-up-as-new)
- [Files](#files)
- [Limits](#limits)
- [For players](#for-players)
- [For developers: the wire](#for-developers-the-wire)
- [Questions](#questions)

## Why this exists

A player's `license:` identifier is what resources save money, inventories, ranks and bans by, and what
`identifier.license:<license>` admin rights are given to.

Until now it worked like this:

1. The first time VI:MP runs, the game (`vimp.asi`) makes a random **install key** and keeps it in
   `%LOCALAPPDATA%\VIMP\license.key`.
2. On every join it sends that key, as it is, in its first message (HELLO) to the server.
3. The server turns it into the player's license: the first 40 hex digits of `SHA-256("vimp-license:" + key)`.

The server never shows the key, only the license. But **every server receives the same key**. A server owner who logs
it, or anyone who reads the unencrypted UDP traffic on the way, can send it from another PC and **be that player on
every other server**: with their money, their admin rights, or get them banned.

Per-server keys close that hole without anyone losing their license.

## What you have to do

1. **Update `vimp-server`** to 0.3.1-beta.5 or newer:
   - **From the launcher:** the launcher updates itself and the `vimp-server.exe` beside it. Restart your server.
   - **From a terminal:** stop the server, put the new release's files in place, start it again. Your `server.cfg`,
     resources, `bans.json` and `vimp.db` stay as they are.
   - **Pterodactyl:** the egg updates on its own (see [HOSTING.md](HOSTING.md#pterodactyl-and-linux)).
2. **Back up `server-keys.txt`**, beside `server.cfg`, with `bans.json` and `vimp.db`. It is created the first time
   a player links their license. If it is lost, the protected players are unprotected again (they are not locked
   out).
3. **Keep one address for your server.** A player's server key is made from the address they type or click. Tell
   players one address (`play.example.com:7788` *or* `203.0.113.5:7788`, not both). The [Limits](#limits) section
   explains why.
4. **Learn `license_links`, `license_link` and `license_unlink`** ([Console commands](#console-commands)) for the
   rare player who changes PC.

Nothing changes in `server.cfg`. `vimp_server_keys` is on by default, and you should leave it on.

## How it works

### On the player's PC

With `server_keys` on (the default), the game keeps a second secret, `%LOCALAPPDATA%\VIMP\server-keys.key` (32 random bytes),
**which is never sent anywhere**. For each server it makes a **server key**:

```
server key = first 40 hex digits of HMAC-SHA256(secret, "vimp-server-key:" + address in lower case)
```

A server key only works on the server it was made for. Nobody can work out the secret, or the key for another
server, from it.

What the game sends depends on whether this PC played on that server **before** per-server keys:

| The server is... | Where the install key always went | At the end of HELLO |
|---|---|---|
| New to this PC | its **server key** | its server key |
| One this PC played on before | the **install key**, as before (that server already has it) | its server key |
| Any server, with `server_keys` off | the install key, as before | nothing |

"Played on before" means either:

- **In the launcher's history** from before the first game it started with this version. The launcher freezes that
  list once, in the `[played_before]` section of its `config.ini`, and passes `--known-server` to `vimp play`.
- **Listed in `%LOCALAPPDATA%\VIMP\license-servers.txt`**: every server this game has sent the install key to, kept
  from this version on.

A server new to this PC is **never** sent the install key. This holds even if it is an older server that does not know
about per-server keys.

### On an updated server

The server looks at both keys and decides who the player is:

1. **The server key is already linked here:** the player is the license it is linked to.
2. **The install key comes with a server key that is not linked yet:** the server **links** them. The server key is
   saved in `server-keys.txt` (as its license form, never the key itself), tied to the license the player already
   had. The player keeps their license, money and rights. The console says:
   `server keys: Ana keeps license:… now linked to its server key`.
3. **A linked license comes with the install key alone, or with a different server key:** the player is **refused**,
   with the message *"Server key needed (server_keys)"*. This is the protection: someone who took the install key
   from another server cannot be this player here.
4. **Only a server key:** the player is new to this server, and gets a license of its own, made from the server key.
5. **No server key at all** (an older game, or `server_keys` off): the license of the install key, as before. If that
   license is linked, see step 3.

After the welcome, the server tells the game which case it was (`HELLO_KEYS`). The game writes it in its log as
`server keys: the server knows us: …`.

## What each kind of server does

| | Player with a game before 0.3.1-beta.5, or `server_keys=0` | Updated player, played here before | Updated player, new here |
|---|---|---|---|
| **Updated server** (`vimp_server_keys` 1, default) | Joins with their license as before. If that license is linked, they are refused (step 3). | Keeps their license; it gets linked on this first join and is protected from then on. | Gets a license of their own for this server. |
| **Updated server, `vimp_server_keys 0`** | As before. | Keeps their license (the install key is read as before); nothing is linked or refused. | Gets a license made from the server key. |
| **Older server** (not updated) | As before. | Keeps their license (it reads the install key as always); **not protected**. | Gets a license made from the server key; never sees the install key. |

So an older server keeps working for everyone. **Updating is what protects your players on your server.** Until you
update, anyone with a player's install key can still be that player on your server.

## Console commands

All three work in the server console, and from chat for players with the ACE right (`command.license_links` and so
on). Licenses are written as 40 hex digits, with or without `license:` in front.

| Command | What it does |
|---|---|
| `license_links` | Lists every link: `license:<license> <- server key license:<key license> (since <date>)`. |
| `license_unlink <license>` | Removes the link of that license (or of that server key's license). The player can then join with their install key and link again, for example after moving to a new PC. |
| `license_link <license the player has now> <license to give back>` | From the player's next join, the first license comes in as the second. Use it when a player who played here before shows up as new (see below). |

Admin rights do not need to change. A player who links keeps the license you gave rights to. A player who is new to
your server has their new license (the default `admin` resource's `players` command shows it), and you give rights to
that one.

## When a player cannot get in, or shows up as new

**"Server key needed (server_keys)".** The player's license is linked here, but their game did not send the matching
server key. The usual causes:

- They turned `server_keys` off (`server_keys=0`), or play with a game older than 0.3.1-beta.5. Turning it back
  on (remove the line or set `server_keys=1`) or updating fixes it.
- They moved to another PC, reinstalled Windows or deleted `%LOCALAPPDATA%\VIMP`, so `server-keys.key` is new. If
  they kept `license.key`, run `license_unlink <their license>`. Their next join links the new key.
- Someone else is using the player's install key. That is the protection working. Keep the link.

The refusal text includes the license, and the server console logs it:
`refused <address> (<name>): license:<license> is linked to another server key`.

**A player who played here before shows up as new.** Their game treated your server as new to that PC. This happens
when the launcher's history was cleared before the update, they played from the command line, or they joined by
another address. Ask for their old license, or find it in your resource's data, then run:

```
license_link <the new license the player has now> <their old license>
```

From their next join they are their old self again. Their new server key is then the link, so this also protects
them.

**A link was made by the wrong person.** If someone with a stolen install key joined with server keys before the real
player did, the link points to the thief's server key. The real player is then refused (step 3). Check with the
player, then run `license_unlink <license>`. The real player's next join links again.

## Files

| Where | File | What | Secret? |
|---|---|---|---|
| Server, beside `server.cfg` | `server-keys.txt` | One link per line: `<server key license> <license> <unix seconds>`. Written again whole after every change. A file that cannot be read stops the server, as `bans.json` does. | No keys in it, only licenses. Back it up. |
| Player, `%LOCALAPPDATA%\VIMP\` | `license.key` | The install key (as before) | Yes |
| Player, `%LOCALAPPDATA%\VIMP\` | `server-keys.key` | The secret server keys are made from; never sent | Yes |
| Player, `%LOCALAPPDATA%\VIMP\` | `license-servers.txt` | Servers the install key was sent to | No |
| Player, launcher `config.ini` | `[played_before]` | The launcher's history frozen on the first game started with per-server keys | No |

A player who moves to a new PC and wants to keep everything copies `license.key` **and** `server-keys.key`.

## Limits

- **A key taken before the update still works on servers where the player has not linked yet.** Linking happens the
  first time the player joins an updated server with an updated game. Until then, that server accepts the install
  key alone, as it always did.
- **First to link wins.** If a thief joins an updated server with a stolen install key and server keys before the
  real player, the license is linked to the thief. The real player is refused and has to ask you to unlink (see
  above). Without this feature the thief could already be that player there.
- **The address is part of the key.** The same server reached as `203.0.113.5:7788` and as `play.example.com:7788` is
  two servers to the game. On the second address, a player who linked on the first is refused. A player who is new
  there gets a second license. `license_link` fixes either case. If your IP address changes, players who typed the IP
  get new server keys; use a domain name if you can.
- **Traffic is not encrypted.** Someone who reads a player's HELLO to your server learns that player's server key for
  your server. With it, they could be that player on your server only, not anywhere else.
- **This does not prove who someone is.** Like FiveM's license, it tells installs apart, and now also stops one
  server's knowledge from being used on another. It is not an account system.

## For players

It is on by default from 0.3.1-beta.5: update and join as usual. Your license stays the same on servers you played
on before, and servers you have never played on never see your install key.

To turn it off (only if a server owner asks you to), add this to `vimp.ini` beside `vimp.asi`, under `[vimp]`, or set
the environment variable `VIMP_SERVER_KEYS=0`:

```
server_keys=0
```

If a server refuses you with "Server key needed", make sure the setting is not off, or ask the owner to run
`license_unlink` (see above) if you changed PC.

Keep `%LOCALAPPDATA%\VIMP\license.key` and `server-keys.key` private, and copy both when you move to another PC.

## For developers: the wire

The full details are in [PROTOCOL.md](PROTOCOL.md). In short:

- **HELLO** gains one optional field at its end, after the client's version: `u8 length + server key` (16 to 64
  letters and digits; the game sends 40 hex digits). Older servers stop reading before it. The install key field
  keeps its place and format.
- **`HELLO_KEYS`** (blob kind 49), from the server, after WELCOME, only to a game whose HELLO had a server key: one
  byte. `0` means a license of its own here, `1` means the old license, linked now, `2` means the old license, by the
  key linked before.
- Server: `server/src/keys.rs` (the links and the decision), `Core::license_of` in `server/src/lib.rs`, the console
  commands in `server/src/admin.rs`.
- Game: `client/serverkeys.h` (HMAC-SHA256, the key, the choice; tested by `serverkeys_test.cpp` with RFC 4231's
  vectors), `helloKeys()` in `client/vimp.cpp`.
- Launcher: `played_before()` in `cli/src/window.rs`, `--known-server` in `cli/src/main.rs`.

## Questions

**Do my players lose their money or admin rights?** No. A player who played on your server before keeps the same
license; it only gets linked.

**Do I have to do anything in `server.cfg`?** No. `vimp_server_keys` is on by default.

**Can I turn it off?** `set vimp_server_keys 0`. The server then ignores server keys, as an older server does. Links
are kept in `server-keys.txt` but not enforced until you turn it back on.

**Does it cost anything?** One SHA-256 per join, and a small text file.

**Do bans still work?** Yes. A ban on a license still covers a player who comes in by a server key linked to it.
