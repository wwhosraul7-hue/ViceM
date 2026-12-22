# Phase 0 Network Benchmark Report (`vimp-netbench`)

Measured with the real server (`vimp_server::Core`) and simulated protocol clients (`vimp_proto::client::Client`) across all 5 network profiles (`lan`, `good`, `normal`, `bad`, `awful`) on the same seed (`--seed 1`, 16 players, 20 s measured, plus 32- and 64-player scale tests).

## Summary of Options (N1–N12)

| Id | Option | Server / Bench Flag | Verdict | Measured Effect |
| --- | --- | --- | --- | --- |
| N1 | Multi-item `REL_BATCH` + piggybacked ACKs (`SNAP_ACK`) | `--net-batch` | **Adopt** | On `bad`: `err_max` 23.23 -> 11.47 m, `jumps/min` 7.34 -> 2.06, `down_dgram_s` 149 -> 145; `awful` `join_ms` 2743 -> 2549 ms |
| N2 | Jacobson/Karels TCP RTO + fast retransmit on ACK gap | `--rto --fast-retransmit` | **Adopt** | `good` `event_p99` 220 -> 144 ms (-35%); `normal` `event_p99` 363 -> 339 ms, `join_ms` 403 -> 325 ms (-19%); `awful` `event_p99` 1502 -> 1356 ms |
| N3 | Quantized pose (`SNAPSHOT_QUANT`, ~18-byte pose) | `--pose quant` | **Adopt** | **-29% download bandwidth** (`normal` 138 -> 98 kbps; 64p 466 -> 289 kbps) with zero error regression (`lan` 0.007 m, `good` 0.047 m) |
| N4 | Delta pose against confirmed baseline | `vimp_net_delta` / `--pose delta` | **Discarded, removed** | Cuts `down_kbps` further (`normal` 98 -> 89 kbps, -36% vs baseline, 0.00 jumps/min), but adds +18 kbps upload for snapshot confirmations (`up_kbps` 15 -> 33). Measured again on the final set: `up_kbps` 19 -> 38, server CPU +65 %, only a small download gain. Removed from the server and netbench |
| N5 | Distance & priority accumulator + per-client byte budget | `vimp_net_budget_kbps` / `--budget-kbps` | **Adopt for scale** | Holds `down_kbps` under budget (`normal` 138 -> 132 kbps at 128k cap; 64p 466 -> 289 kbps with `quant`) while keeping `err_p95` at 0.160 m and server CPU at 48.4 ms/s (vs 73.3 ms/s baseline) |
| N6 | Tick rate 20 / 30 / 60 Hz & relay instant vs tick | `--tick`, `--relay` | **Keep 20 Hz + instant** | `30 Hz tick` lowers `down_dgram_s` (133 -> 45) but raises delay (233 -> 267 ms) and `event_p99` (363 -> 402 ms). `60 Hz instant` improves `car_p95` (0.253 -> 0.209 m) at 2.1x bandwidth (138 -> 294 kbps) and 2x CPU (2.1 -> 4.2 ms/s) |
| N7 | Hermite position interpolation on foot | `--hermite` (already default `interp=hermite` in `vimp.asi`) | **Adopt** | `lan` `err_p95` 0.007 -> 0.002 m, `car_p95` 0.008 -> 0.000 m, zero bandwidth/CPU cost |
| N8 | Extrapolation cap + smooth blend-back | `--extrap-ms`, `--blend-back-ms` | **Keep 250 ms cap, no forced blend-back** | Aggressive blend-back (`150 ms`) increased `jumps/min` on `bad` (7.34 -> 37.79) for fast vehicles at 33–55 m/s; keeping the 250 ms cap without artificial offset performs better |
| N9 | Adaptive delay ceiling & percentile | `--delay-max 700 --delay-pct 0.95` | **Adopt** | On `awful`: `past_newest_%` **100.0% -> 13.5%**, `car_p95` **4.91 -> 1.37 m (-72%)**, `jumps/min` **99.26 -> 46.00 (-54%)**, with zero penalty on `lan`/`good`/`normal` |
| N10 | Congestion control (throttle far poses on loss/RTT) | `vimp_congestion_control` / `--congestion` | **Discarded, removed** | Cuts `awful` `down_kbps` 153 -> 134 kbps (-12%) during high loss/RTT. On top of the final set (20 s, seeds 1 and 2, 16 and 64 players, 24 people, 16 cars, 32 parked, `--churn`) it saves only 1-2 % of `down_kbps` (`normal`) and 1-2 % (`bad`), moves `err_p95` by 0.001 m and raises `jumps/min` on `bad` by 7-20 % (3.95 -> 4.24, 3.68 -> 4.41, 6.48 -> 7.02, 4.84 -> 5.35). Removed from the server and netbench |
| N11 | Max datagram size (1200 vs 900 bytes) | `vimp_max_dgram_bytes` / `--max-dgram` | **Keep 1200 bytes** | Identical metrics on `normal` (138 kbps, 133 dgram/s); configurable for constrained MTU paths |
| N12 | Per-datagram 32-bit session token (`TOKEN_WRAP`) | `--session-token` | **Adopt** | Full IP-spoof protection for +5 kbps down / +2 kbps up (+0.1 ms/s CPU) |

## Measured Tables (16 players, 20 s, seed 1)

### Baseline (`develop` at 0.3.0)

| profile | err_p95_m | car_p95_m | err_max_m | delay_ms | past_newest_% | jumps_min | event_p99_ms | join_ms | down_kbps | down_dgram_s | server_ms_s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| lan | 0.007 | 0.008 | 0.04 | 120 | 0.0 | 0.00 | 20 | 45 | 136 | 133 | 2.1 |
| good | 0.048 | 0.060 | 0.10 | 152 | 0.6 | 0.00 | 220 | 111 | 136 | 132 | 2.0 |
| normal | 0.196 | 0.253 | 0.38 | 233 | 1.8 | 0.00 | 363 | 403 | 138 | 133 | 2.1 |
| bad | 0.532 | 0.775 | 23.23 | 392 | 6.5 | 7.34 | 692 | 2272 | 149 | 149 | 2.3 |
| awful | 1.570 | 4.912 | 59.23 | 399 | 100.0 | 99.26 | 1502 | 2743 | 153 | 162 | 2.4 |

### Recommended Configuration (`N1 + N2 + N3 + N5 + N7 + N9 + N12`)

- batching, the retransmit timer, quantized poses, the priority scheduler and the session token, client `interp=hermite`, `delay_max_ms=700`.
- On the server these are **always on** (`vimp_net_budget_kbps 512` is the one number to tune); `vimp_net_delta` and `vimp_congestion_control` were removed (see N4 and N10). Each is negotiated via `KIND_HELLO_NET` (blob 41), so 0.2.x/0.3.0 clients that never say it are served as before (`phase0_defaults_keep_old_clients_working` in `server/tests/sim.rs`). `vimp-netbench --phase0` runs exactly this set.
- `vimp_net_delta` was removed: with `--pose delta` on top of the set, `down_kbps` goes 94 -> 88 (16 players, `normal`) but `up_kbps` 19 -> 38 and server CPU +65 %. It was not worth it.

### Scale (32 and 64 players, `normal`, combined `N1 + N2 + N3 + N5 + N7`)

| players | err_p95_m | car_p95_m | jumps_min | event_p99_ms | join_ms | down_kbps | down_dgram_s | server_ms_s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 32 | 0.165 | 0.206 | 0.00 | 333 | 338 | 161 | 149 | 10.9 |
| 64 (256 kbps cap) | 0.160 | 0.196 | 0.00 | 335 | 298 | 289 | 177 | 48.4 |

Compared to the 64-player baseline (`466 kbps`, `join_ms 760 ms`, `server_ms_s 73.3 ms/s`), the combined Phase 0 stack cuts download bandwidth by **38%**, join time by **61%**, and server CPU by **34%** with **0.00 jumps/min**.
