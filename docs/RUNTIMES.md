# Game layers ("builds")

VI:MP runs on the game layers of the VIctory family. They all run the same game, the Xbox Series build 1.0.2.1
(`game_scarlett_master.exe`, PE stamp 1794606036), and ViceHook finds the game under each one, so `vimp.asi` is
the same everywhere. Only `vimp.exe` needs to know which layer it starts (`cli/src/runtime.rs`).

| Build | Program | Variables | Where VI:MP puts the client | Tested |
|---|---|---|---|---|
| larp (larpcity/larp, "CNF") and its forks: larp-amd, GIMZZY's... | `bin\larp.exe` | `LARP_*` | `<folder>\mods` (larp loads it); for AmericasLauncher CNF installs, `OneClickCnfConsole` (`--console`) and `<folder>\options.ini` (`frame_rate`, `stream_budget`, `fsr_fg_version`) are forwarded, plus `LARP_FSR_PATH` when `bin\fsr` exists | yes |
| VODKA (skuza's larp fork) | `vodka.exe` (alone in its folder) | `LARP_*` | `mods` beside `vodka.exe`; saves, settings.ini and caches where its launcher puts them (`%APPDATA%\app.skuza.vodka\data` and `cache` by default, read from its `launcher-config.json`), else `%LOCALAPPDATA%\larp`. The output resolution, console, VSync and Allow Tearing chosen in its launcher (`launch.resolution`, `launch.console`, `launch.vsync`, `launch.allowTearing` there) are passed as its launcher does (`LARP_RESOLUTION`, `--console`, `LARP_VSYNC=1`, `LARP_NO_TEARING=1`). Its Built-in MFG-Unlocker (`launch.useMfgUnlocker`, `launch.mfgUnlocker`; DLSS frame generation on RTX 20/30/40) goes in `LARP_MFG_UNLOCKER` (the player's own DLL, else `mfg\MFGUnlocker.dll` beside `vodka.exe`), and the `streamline`, `xess` and `fsr` folders beside it in `LARP_STREAMLINE_DIR`, `LARP_XESS_PATH` and `LARP_FSR_PATH`| yes |
| Vodka-RDNA (VGLALALA's VODKA fork) | `vodka.exe` in a folder named `vodka-rdna...` | `LARP_*` | as VODKA, with its files in `%APPDATA%\app.vglalala.vodka-rdna` | no |
| minixs and any other larp fork that renamed its program | `minixs.exe`, or any program that reads `LARP_DATA_DIR` (`bin\`, the folder or `target\release\`) | `LARP_*` | `mods` by the program | no |
| an older larp without its own mods loader | `bin\larp.exe` | `LARP_*` | `<folder>\mods` + ViceHook's loader `bin\xinput1_4.dll` | no |
| VIctory and its forks (VIctory Raptor, VIcious Scarlett...) | `victory.exe` (the folder, `bin\` or `target\release\`) | `VICTORY_*` | `mods` by the program + ViceHook's loader beside it | no |
| Darner | `bin\darner.exe` | `DARNER_*` | `%DARNER_HOME%\mods`, else `%LOCALAPPDATA%\darner\mods` | no |
| anything else | `runtime_command` | - | `runtime_mods` | no |

Every build VI:MP knows by name is one row of `BUILDS` in `cli/src/runtime.rs`: its name, its family, its program
names and the words of its folder name (for ports that kept their family's program, such as larp-amd, GIMZZY or
VIctory Raptor). Adding a port of a family VI:MP already knows is one row there: the family says how it starts,
where its mods and files go and which variables it reads. The row gives it its name in the launcher ("VODKA ·
vodka-win64") and lets the quick setup look for its folder on the PC.

A VODKA or Vodka-RDNA that AmericasLauncher installed (it leaves `.launcher-source` or `.al-release.txt` in the folder)
starts with the console and resolution chosen in AmericasLauncher (`ConsoleMode` and `Resolution` in its `config.json`),
not with those of VODKA's own launcher. A VODKA it built from source uses its data folder (`VodkaRoot`, else
`%LOCALAPPDATA%\larp`).

A program with a name VI:MP does not know is told by what is inside it: one that reads `LARP_DATA_DIR` is larp,
`DARNER_DATA_DIR` Darner, `VICTORY_DATA_DIR` VIctory (larp first, since larp forks may keep VIctory's names). So a
new larp fork plays without a VI:MP release; the names in the table are only the quick way. VI:MP looks at up to 8
programs in each place, skipping the game, `vimp*.exe`, installers and `AmericasLauncher.exe` (it holds
`LARP_DATA_DIR` because it starts LarpCity's larp, but it is the launcher: started by VI:MP, it asked for
administrator rights and Windows refused it, os error 740). The quick setup also offers the larp folders
AmericasLauncher installed (the `Cnf*Folder` paths of `%LOCALAPPDATA%\AmericasLauncher\config.json` and
`%LOCALAPPDATA%\cnf-larp*`).

All three programs start the game the same way: `<program> run <game> --console series-x --execute`.

## Picking one

- The quick setup asks only for the folder: it lists the builds it found on the PC (and fills in the first),
  and says which build the folder is. It never asks which build you play with.
- Settings > Game folder: the layer's folder (Browse: pick its program). Settings > Build: found by itself, or
  pick one when a folder holds more than one.
- From a terminal: `vimp config larp <folder>` (the key keeps its old name) and `vimp config runtime
  auto|larp|victory|darner|custom`, or `--larp` and `--runtime` on `install`, `status`, `remove` and `play`.
- Custom: `vimp config runtime custom`, `vimp config runtime_command "C:\X\x.exe run {game} --execute"` (`{game}`
  is the game exe) and `vimp config runtime_mods C:\X\mods` (where that layer, or ViceHook's loader, loads
  `ViceHook.dll` from). VI:MP only adds its own `VIMP_*` variables there.

## What differs

- **Intro movies**: always skipped. For larp and its forks (VODKA, minixs...) `vimp play` passes the game's own
  `-skipToIIS` as its first argument (after `--`, which those layers hand to the game), with no option to turn it
  off. A game build that does not know the switch plays them; other layers get nothing.
- **Graphics and controls**: the layer's own. VI:MP sets none of them: the game plays with what the
  layer's menu (larp's F10) and its settings.ini say, as when it starts by itself. In freeroam without a save game,
  every start takes the layer's settings.ini files over VI:MP's copy of its data folder. VI:MP only points the layer
  at its own files, as its own launcher does: `<prefix>DLSS_PATH` (its `bin\dlss`), `LARP_FSR_PATH` (its `bin\fsr`), and, for larp, `LARP_CONTROLS_INI`
  (its `controls.ini`). Settings > Console profile (or `vimp config console auto|x|s`) follows the layer's launcher by default and can override it. `vimp play --set KEY=VALUE` still passes any of the layer's variables for one start.
- **Saves**: freeroam without a save game copies the layer's data folder (without the saves) to a folder of VI:MP's
  own: `<larp>\vimp\<name>\data` for larp, `%LOCALAPPDATA%\ViMP\<layer>\<name>\data` for VIctory and Darner, and
  for a larp or VODKA built from its source (a folder with `Cargo.toml` or `.git`, as AmericasLauncher installs
  VODKA): VIctory and newer larp builds refuse game data inside their source tree. A custom layer plays from your
  save.
- **The game exe**: `--game`, `vimp config game`, else the one the layer knows (larp's `game-dir.txt`, Raptor's
  `game-path.txt`).
- **ViceHook's loader** (`xinput1_4.dll`): for a layer that loads no mods by itself. The layer's program imports
  `xinput1_4.dll` and Windows takes the copy beside it first; the loader hands XInput on to the system's and loads
  `ViceHook.dll` from the `mods` folder above the program, else beside it. VI:MP brings it in `loader\` beside
  `vimp.exe` (ViceHook's `ViceHookLoader` target) and never overwrites another mod's `xinput1_4.dll`.
- **Keys**: larp uses F5-F10, Darner F1, ViceHook F4; VI:MP uses F2 (menu), F11 (debug) and Enter (chat).
- **Network**: every layer here cuts the game's own connections (loopback only); `vimp.asi` uses the host's Winsock,
  which goes out under all of them.

A game build other than 1.0.2.1 is not supported: ViceHook binds natives by id for that build, and `vimp.asi` reads
a few of its addresses.
