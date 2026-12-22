# Emotes and scenarios (design)

Inspired by [Kerosene](https://github.com/ACDevkit/Kerosene)'s `animations_data.inc` (1424 scenarios).
**Not implemented in the client yet.**

## Protocol

- Reserved constant: `EVENT_SCENARIO` (6) in [`proto/src/lib.rs`](../../proto/src/lib.rs).
- Proposed payload: `u32 scenario_hash` (joaat of the name), `u16 duration_ms` (0: until cancelled), optional
  `u8 flags`.

## Client

- Only on a copy ped with the **ped guard** active ([`animsync.h`](../../client/animsync.h)).
- Play it with the same task Kerosene uses in `animations.cpp` (check it in the mirror before turning it on by
  default).
- First allow list: a subset of standing scenarios with no props (taken from Kerosene's
  `src/animations_data.inc`).

## Setting, when it exists

A client option `emote_sync`, off by default, shown in the launcher's Settings like every other client option.

## See also

- [KEROSENE-SYNC.md](KEROSENE-SYNC.md)
