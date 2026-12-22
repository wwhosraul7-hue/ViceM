# VI:MP client trace channel (JSONL)

One file carries **logs**, **devtools samples** (record, autotest/vista) and **sync snapshots** for humans, scripts and AI agents.

## File

Beside `vimp.asi`, derived from `log=`:

| `log=` | Trace file |
|--------|------------|
| `vimp.log` | `vimp.trace.jsonl` |
| `vimp-Alice.log` | `vimp-Alice.trace.jsonl` |

Override with `trace_file=my.events.jsonl`. On a new session the previous trace is kept as `*-anterior.trace.jsonl` (same rotation as `vimp.log`).

## Enable

The launcher sets these in Settings > Advanced (an empty value, its Auto, is the default below). They are read when the game starts.

| Key | Default | Meaning |
|-----|---------|---------|
| `trace` | `1` when `dev=1`, else `0` | Write JSONL |
| `trace_legacy_log` | `1` | Mirror each line into `vimp.log` (timestamps + server clock when synced) |
| `trace_level` | `info` | `error`, `warn`, `info`, `debug` |
| `trace_snapshot_hz` | `2` when `debug=1`, else `0` | `sync.snapshot` events per second |
| `trace_csv` | `1` when `vista=1`, else `0` | Also write legacy CSV sidecars (`*-pista.csv`, `vimp-rec-*.csv`) |

Every `logf` line becomes a JSON event with `type":"log"` and `cat` taken from the prefix before the first `:` (`weapon: …` → `cat=weapon`).

## Server clock

When the UDP session provides a shared clock, events include:

- `t_srv_ms` — server time in milliseconds  
- `"clock":"synced"`  

Before sync, or after disconnect: `"clock":"local"` and no `t_srv_ms`.

A dedicated `type":"clock.sync"` event is written once when the clock is first aligned (`data.offset_ms`, `data.server_ms`, `data.rtt_ms`).

## Event shape (v1)

```json
{
  "v": 1,
  "seq": 42,
  "t_wall_ms": 912345678,
  "t_srv_ms": 120005,
  "clock": "synced",
  "level": "info",
  "cat": "sync",
  "type": "log",
  "msg": "human-readable line",
  "data": { }
}
```

Common `type` values:

| type | Source |
|------|--------|
| `log` | All `logf` / legacy text |
| `clock.sync` | First server clock lock |
| `sync.snapshot` | Periodic debug (ping, reliable lane, remotes) |
| `sample.pose` | `record=1` at 20 Hz |
| `sample.vista` | `vista=1` track rows |
| `autotest.tramo` | Autotest segment marker |
| `trace.dropped` | Rate-limited categories (30 lines/min per bucket) |

## Tools

```bash
python tools/trace_tail.py path/to/vimp.trace.jsonl --type sync.snapshot
python tools/trace_tail.py path/to/vimp.trace.jsonl --cat weapon --follow
```

`tools/vista.py` reads `*.trace.jsonl` when `pista.csv` is missing. `tools/autotest.ps1` copies the trace file into the run folder.

## Code

- [`client/trace.h`](../client/trace.h), [`client/trace.cpp`](../client/trace.cpp) — emitter  
- [`client/vimp.cpp`](../client/vimp.cpp) — `logf` bridge, snapshots, record/vista hooks  
- [`client/trace_test.cpp`](../client/trace_test.cpp) — unit test (`trace_test` target)