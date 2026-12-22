# Vehicles: notes from Kerosene

What matters to VI:MP from
[`Kerosene/research/vehicles/NOTES.md`](https://github.com/ACDevkit/Kerosene/blob/main/research/vehicles/NOTES.md).

| Topic | VI:MP | Kerosene |
|-------|-------|----------|
| Variant / preset | `NODE_VEHSTATE` preset + `_APPLY_VEHICLE_PRESET_BY_HASH` | The same, plus police presets in `vehicles.txt` |
| RGB paint | `veh_paint=1`: PAINT1/PAINT2 items in the extended VEHSTATE | `vehcustom.cpp`, natives `0x5F92584040AFFA8B` / `0xF8D9720AB9633C40` |
| Police siren | Always on: the `kSiren` flag + 4 part IDs (#70) | `siren.cpp`, `vmods::addPart` |
| Nitro | Not synced (local, trainer only) | Capacity natives in `vehcustom.cpp` |

0.2.x clients ignore extra bytes in VEHSTATE; the `kPaintKnown` flag (128) says that 8 bytes of paint items follow.
