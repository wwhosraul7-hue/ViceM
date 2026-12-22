# ViceM Masterlist

Lightweight, zero-dependency server browser & heartbeat service for **ViceM**.

## Endpoints

- `POST /heartbeat` — Called by `vimp-server` when `sv_master 1` is enabled.
- `GET /servers` — Polled by the ViceM launcher (`Servers > Public`).
- `GET /health` — Health & server count check.

## Run locally

```bash
cd masterlist
node server.js
```

## Deploy free on Render

Push this repo and connect `masterlist/render.yaml` on Render (or deploy with `masterlist/Dockerfile`).

Then point your server and launcher to your masterlist URL:

- **In `server.cfg`:**
  ```
  set sv_master 1
  set sv_masterUrl "https://your-masterlist.onrender.com/heartbeat"
  ```
- **In launcher `config.ini`** (under `[vimp]`):
  ```ini
  masterlist = https://your-masterlist.onrender.com/servers
  ```
  *(Or set environment variable `VICEM_MASTERLIST_URL`.)*
