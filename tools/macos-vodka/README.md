# VODKA changes the Mac game launch needs

`vodka-macos27-fixes.diff` is a patch for VODKA's macOS port
([mathiash98/vodka-macos](https://github.com/mathiash98/vodka-macos), branch
`crossarch-quick-start`). VODKA is GPL-3.0-or-later, as is this repository. The patch belongs
upstream; it is kept here until it lands there, because without it a VI:MP session on a Mac
ends early about one time in four and waits for a click at the start.

## What it changes

- **`LARP_PRIVATE_TAGS`** (`crates/larp-gpu`). VODKA sets COM objects of its own as private
  data on D3D12 resources, to count memory and to hand heap pieces back. D3DMetal sometimes
  frees a resource on Metal's completion thread, releases the tag there, and Windows code then
  runs on a thread Wine did not create: `wine: signal 11 at 0x6fffffed9b18 in a thread Wine
  didn't create`, a few seconds after the world starts. It happens on the Metal 4 and on the
  Metal 3 path. With `LARP_PRIVATE_TAGS=0` no tag is set: memory accounting leaves those bytes
  out and the three reuse paths use resources of their own. The default stays on; set the
  variable to `0` for the launch.
- **Quick start with `-skipToIIS`** (`crates/larp-hle`, `quick_start.rs`). VI:MP starts the
  title with `-skipToIIS`. The title then asks for one picker icon, not the three the quick
  start waits for, and takes no button for some seconds. The quick start now confirms after the
  first icon and again every three seconds until the picker goes or the player presses
  something.

## Applying it

    cd /path/to/vodka-macos
    patch -p1 < /path/to/VI-MP/tools/macos-vodka/vodka-macos27-fixes.diff

Then rebuild `vodka.exe` as that checkout's own guide says, and start the game with
`LARP_PRIVATE_TAGS=0` in the environment (its `macos/bridge.py` passes `LARP_` variables on).

## What was measured

One Apple M5 Pro, macOS 27.0.1, MetalSharp Wine, VI:MP 0.3.5-beta.9 against a loopback server.

| | Launches that reached the world | Ended by signal 11 |
| --- | --- | --- |
| Tags on (unchanged VODKA) | 9 | 2 |
| `LARP_PRIVATE_TAGS=0` | 15, and one 17-minute session | 0 |

With the quick-start change, 10 of 10 launches joined the server about 31 seconds after the
start with nobody at the keyboard. The unit tests of `quick_start.rs` were not run against the
change. Nothing was measured on another Mac, and the cost of running without the tags in long
play (memory, hitches) was not compared.
