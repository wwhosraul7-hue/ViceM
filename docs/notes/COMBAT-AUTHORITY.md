# PvP combat: who decides

VI:MP does not use GTA Online's netcode. Damage between players follows the pattern **the client senses, the server
decides** (as alt:V and many dedicated shooters do), inspired by ReVIved-MP.

## Flow

1. The attacker's game sees that its copy of the other player lost health (or sees its own shot or melee hit).
2. It sends **HIT** (a blob) to the server: target, damage, weapon.
3. The server checks it in [`server/src/combat.rs`](../../server/src/combat.rs) and
   [`server/src/pvp.rs`](../../server/src/pvp.rs): no self-hits, distance, rate limit, damage cap, the `vimp_pvp`
   rule, passive team.
4. If scripts are running, it raises **weaponDamageEvent** (cancellable).
5. If nothing cancels it, the server sends **HURT** to the target; that client applies the authoritative health
   and replicates the HEALTH node.

The **SHOOT** events of protocol v2 stay visual only (the direction of the shot); real damage goes through
HIT/HURT.

## Convars

| Convar | Role |
|--------|------|
| `vimp_pvp` | `on`, `opt-in`, `teams`, `off` |
| `vimp_world_mode` | `empty` or `local`, which become `players_only` / `empty_world` in the client |

## Compared with FiveM

FiveM leans on the engine's own network events (`CEventNetwork...`). VI:MP emulates only what resources need
(`weaponDamageEvent`, HEALTH in state bags and nodes) and never trusts the client for the final damage.
