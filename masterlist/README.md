# ViceM Masterlist

Lightweight, zero-dependency server browser & heartbeat service for **ViceM**.

## Endpoints

- `POST /heartbeat` — Called by `vimp-server` when `sv_master 1` is enabled. Validates player counts (rejects `players > max_players` or `max_players > 255`).
- `GET /servers` — Polled by the ViceM launcher (`Servers > Public`). Returns servers sorted **Featured → Official → Verified → Players**.
- `POST /admin/badge` — Set `verified` / `featured` flags dynamically using `Authorization: Bearer <ADMIN_KEY>`:
  ```bash
  curl -X POST https://vicem-masterlist.onrender.com/admin/badge \
    -H "Authorization: Bearer YOUR_ADMIN_KEY" \
    -H "Content-Type: application/json" \
    -d '{"address":"203.0.113.10:7788","verified":true,"featured":true}'
  ```
- `GET /health` — Health & server count check.

## Environment Variables (Render Dashboard)

You can manage badges directly via Render environment variables without calling the API:

- `FEATURED_SERVERS` — Comma-separated `ip:port` list (pinned to the top with a **Featured** badge).
- `VERIFIED_SERVERS` — Comma-separated `ip:port` list (shown with a **Verified** badge).
- `OFFICIAL_SERVERS` — Comma-separated `ip:port` list (shown with an **Official** badge).
- `ADMIN_KEY` — Optional secret bearer token enabling `POST /admin/badge`.

## Run locally

```bash
cd masterlist
node server.js
```

## Deploy free on Render

Push this repo and connect `masterlist/render.yaml` on Render (or deploy with `masterlist/Dockerfile`).
