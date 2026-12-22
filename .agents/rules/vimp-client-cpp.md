---
description: C++ client (vimp.asi) safety, ViceHook native verification, and client option rules.
---

# VI:MP C++ Client (`client/`) Rules

- **Verify every GTA VI native before calling it:** check the exact name, hash, and parameter types in `C:\Projects\vicehook\sdk\inc\natives.h` (never guess hashes or signatures).
- **Guard game calls with SEH (`__try` / `__except`) in POD-only helpers:** MSVC fails with `C2712` if `__try` appears in a function that constructs C++ objects with destructors (`std::vector`, `std::string`, etc.). Keep every `__try` block in a small leaf helper taking POD/handle parameters.
- **New features ship on:** follow [AGENTS.md](../../AGENTS.md#2-how-a-change-gets-in): no new on/off switches, even for tests. Check in-game changes in the appropriate cases of `docs/SYNC-TEST-CHECKLIST.md` before claiming they work.
- **No loose `vimp.ini` keys:** every client option must also be settable in the launcher's Settings: a row in `GAME_SETTINGS` (`cli/src/window.rs`), a row in `GAME()` or `ADVANCED()` (`launcher/app.js`) and its `game.<key>` label in `launcher/locales/en.json`. See [Client options](../../AGENTS.md#client-options) for numeric tuning and what to do with an existing switch.
- **Observability:** each sync subsystem logs a single summary line every 60 seconds with its counters (sent, received, applied, errors) so in-game `vimp.log` reviews never rely on guesswork.
- **Never add game files, dumped game code, or Rockstar / Take-Two assets.**
