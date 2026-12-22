# Kerosene to VI:MP: sync matrix

A reference for porting techniques from [Kerosene](https://github.com/ACDevkit/Kerosene) (MIT) into VI:MP (GPL).

| VI:MP area | VI:MP files | Kerosene equivalent | Gap / what to do |
|------------|-------------|---------------------|------------------|
| Clothes (network) | `client/outfit.h`, `outfitsync.h` | `src/metaped.cpp`, `wardrobe.cpp`, `wearlook.cpp`, `looks.cpp` | Pool outfit against MetaPed live dress; 1:1 by key, through `outfit_mode`, format 2 |
| Vehicle | `client/vehsync.h`, `vehstate.h` | `src/vehcustom.cpp`, `vehmods.cpp` | RGB and siren when the preset is not enough: optional VEHSTATE fields |
| Animation | `client/animsync.h`, `anim.h` | `src/animations.cpp`, `animations_data.inc` | Emotes through `EVENT_SCENARIO` ([design](EMOTES-SYNC.md)) |
| Weapons | `client/weaponsync.h` | `src/weapons.cpp` | The real give is documented in Kerosene; no wire change |
| Audit | `client/syncreport.h`, mirror | `src/selftest.cpp`, `tests/sim/` | Dev checklist in `outfitdiag.h` |
| Data | `client/speclists.h`, `tools/` | `data/vehicles.txt`, `data/peds.txt` | `tools/sync-catalog.cmd` |

Useful research in Kerosene: `research/wardrobe/NOTES.md`, `research/vehicles/NOTES.md`.

Not to be ported: the trainer menu, world and weather, body shape (a new node, later).
