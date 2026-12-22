# Discord accounts on game servers

A player can link VI:MP to their Discord account once, and every server they join then knows that account as the
identifier `discord:<id>`, as FiveM's. Unlike FiveM's, nobody can claim it: resources.vimp.app checks it. A server can
give roles and permissions by it (`add_principal identifier.discord:<id> group.admin`), and a resource such as
vimp-discord can match the player to its Discord server's members.

## For players

Launcher, **Settings > Discord account > Link Discord**. The browser opens resources.vimp.app: sign in with Discord
there and press **Link**. That is all; **Unlink** in the same place undoes it, here and at resources.vimp.app.

Servers see your Discord id, nothing else (not your email, not your servers). A player who never links plays as before.

## How it works

```
launcher ──(once) browser sign-in──────────────▶ resources.vimp.app   keeps a link token for this PC
launcher ──POST /api/game/pass {token, server}─▶ resources.vimp.app   a pass for that server's address, 24 h
game     ──HELLO … pass────────────────────────▶ game server
server   ──POST /api/game/redeem {pass}────────▶ resources.vimp.app   "discord 1234…", only if the request comes
                                                                       from the address the pass was made for
```

1. **Linking.** The launcher (`cli/src/gamelink.rs`) listens on a free port of `127.0.0.1` and opens
   `https://resources.vimp.app/auth/game?port=&state=`. After the Discord sign-in and the **Link** button, the site
   sends the browser back to that port with a link token, which only this PC receives. The token is kept in
   `%LOCALAPPDATA%\VIMP\discord-link.txt`; the site keeps only its SHA-256.
2. **A pass per server.** Before it starts the game, the launcher trades the token for a pass made for the server's
   address as the player dialed it (`host:port`) and gives it to the game (`VIMP_DISCORD_PASS`). The game says it at
   the end of HELLO, and only to that server.
3. **Redeeming.** The server (`server/src/script.rs`) asks `https://resources.vimp.app/api/game/redeem` whose pass it
   is, over IPv4, before `playerConnecting`: the handlers already see the identifier. It waits 6 seconds at most; with
   no answer, a pass refused or none at all, the player joins without `discord:`, as before.

### What stops a server from taking someone's account

A server learns its players' passes. A pass only redeems from the address it was made for: resources.vimp.app
compares the address the redeem comes from with the server's address (a name is looked up in DNS). So a server that
got a pass cannot use it at another server, not even by passing it on in real time.

An address on the player's own network (`127.0.0.1`, `192.168.x`, `10.x`, `100.64.x`...) cannot be checked that way:
there the redeem must come from the same public address the player asked for the pass from (a server on the player's
own network or PC).

Limits, each of which only means "no `discord:`", never someone else's:

- A server that dials out from another address than players reach it on (some hostings route outgoing traffic
  elsewhere), or one players reach only over IPv6.
- A server on a VPN between player and server (Radmin, ZeroTier, Tailscale): the address is private and the public
  addresses differ.

One limit is not only "no `discord:`": the check is on the address, not the port. Servers that share an address (two
servers on one PC, or a game host that puts several customers on one IP) can each redeem a pass made for the other for
the day it lasts. A player who links Discord should know that a server on the same address as one they joined can
claim their `discord:` there.

## For scripts

| Function | Gives |
|---|---|
| `GetPlayerIdentifiers(id)` | also `discord:<id>` when the player proved one, before `ip:` |
| `GetPlayerIdentifierByType(id, 'discord')` | `discord:<id>` or nil |
| `IsPlayerAceAllowed` and the access lists | `identifier.discord:<id>` is one of the player's principals |

Every one of them already works in `playerConnecting`.

```
# server.cfg: this Discord account is an admin on this server
add_principal identifier.discord:123456789012345678 group.admin
```

## Wire

The pass is the last field of HELLO ([PROTOCOL.md](PROTOCOL.md), message 1): `u8 64 + 64 lower-case hex digits`, after
the per-server key (a per-server key of length 0 when the game sends none). An older server stops reading before it;
an older game sends none. No handshake is needed: nothing else is sent either way.

## Tests

`VIMP_GAME_LINK_REDEEM` sets the address the server redeems at (a local stand-in), and the bot says a pass with
`vimp-bot --discord-pass <64 hex>`. The site's side is tested in VI-MP/resources (`test/gamelink.test.js`).
