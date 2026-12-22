# ViceM

Custom GTA VI multiplayer launcher, dedicated server, and masterlist platform with **VODKA** integration and an Apple-inspired GTA 6 Vice City UI — built on top of open-source [VI:MP](https://github.com/VI-MP/VI-MP).

## What's Included

- **Launcher (`cli/`, `launcher/`, `design/`)** — Native Windows WebView2 launcher (`vimp.exe`) with dark frosted-glass Apple UI, GTA 6 Vice City sunset palette, server browser, Direct Connect, Host Server, and automatic **VODKA** (`vodka.exe`) runtime detection.
- **Client Runtime (`client/`)** — C++ multiplayer runtime (`vimp.asi`) powered by ViceHook.
- **Dedicated Server (`server/`)** — Rust server (`vimp-server`) supporting Lua (CfxLua), JavaScript, and C# resources, plus FiveM-style `server.cfg`.
- **Custom Masterlist (`masterlist/`)** — Lightweight, zero-dependency Node.js server browser & heartbeat API ready for Render, Docker, or any VPS.
- **Automated Windows & Linux Builds (`.github/workflows/build-windows.yml`)** — Builds `ViceM-windows-x64.zip` and `ViceM-server-linux-x64.tar.gz` via GitHub Actions.

## Quick Start (Windows + VODKA)

1. Download `ViceM-windows-x64.zip` from **Actions -> Build ViceM (Windows + Linux Server) -> Artifacts**.
2. Extract the entire `ViceM/` folder (keep `vimp.exe`, `vimp.asi`, `ViceHook.dll`, `loader/`, `base-save/`, and `client.sha256` together).
3. Launch GTA VI once through VODKA so VODKA initializes its data directory.
4. Open `vimp.exe`, go to **Settings**, and select your VODKA folder (containing `vodka.exe`).
5. Join a server from the browser, use **Direct connect**, or click **Host server**.

## Custom Masterlist

See [`masterlist/README.md`](masterlist/README.md) to run locally or deploy on Render/Docker.

## License & Attribution

ViceM is a derivative of **[VI:MP](https://github.com/VI-MP/VI-MP)** (Copyright © 2026 VI:MP contributors) and is licensed under the **GNU General Public License v3.0 or later** — see [`LICENSE`](LICENSE) and [`THIRD_PARTY.md`](THIRD_PARTY.md). If you distribute compiled binaries publicly, you must provide corresponding source code under GPLv3.
