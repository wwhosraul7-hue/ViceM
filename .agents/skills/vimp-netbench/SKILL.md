---
name: vimp-netbench
description: >-
  Run and interpret vimp-netbench network benchmarks across LAN, good, normal, bad, and awful
  profiles for 8 to 64 players. Use when tuning or evaluating network transport, quantization,
  reliability, tick rate, priority budgets, or adaptive delay changes.
---

# Measuring VI:MP Networking with `vimp-netbench`

Always build and run `vimp-netbench` in `--release` mode so CPU (`server_ms_s`) and multi-profile runs are accurate and fast.

## Commands

Build once:

```powershell
cargo build --release -p vimp-netbench
```

Run baseline (16 players, all 5 profiles):

```powershell
.\target\release\vimp-netbench.exe --profile all --players 16 --secs 20
```

Compare with Phase 0 options (`N1–N12`):

```powershell
.\target\release\vimp-netbench.exe --profile all --players 16 --secs 20 `
  --net-batch --rto --fast-retransmit --pose quant --hermite --delay-max 700 --session-token
```

Scale test (32 and 64 players):

```powershell
.\target\release\vimp-netbench.exe --profile normal --players 64 --secs 15 `
  --net-batch --rto --fast-retransmit --pose quant --budget-kbps 256 --hermite
```

## Decision Rules

- Always compare against baseline on the **same `--seed`**.
- Check `err_p95_m`, `car_p95_m`, `jumps_min`, `event_p99_ms`, `join_ms`, `down_kbps`, and `server_ms_s`.
- Never ship a transport optimization that degrades `jumps_min` or `err_p95_m` on `lan`/`good`/`normal`.
- Record significant benchmark updates in `docs/NETBENCH-PHASE0.md` or `docs/NETBENCH.md`.
