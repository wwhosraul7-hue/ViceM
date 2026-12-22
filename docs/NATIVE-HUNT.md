# Finding what an unnamed native does

GTA VI 1.0.2.1 has about 6,830 natives. ViceHook's NativeDB (`data/natives-1794606036.json`) lists all of them, but
4,776 have no name (`_0x<hash>`) and 548 have no known parameters. Some are stubs that do nothing: for example,
`IS_PED_GOING_INTO_COVER` and `IS_PED_AIMING_FROM_COVER` always answer 0.

The game's own scripts call these natives all the time. Watching which ones an action uses, and with what arguments,
is the quickest way to tell what one does. ViceHook already hooks every handler for this. `tools/native_hunt.py` reads
what it logs.

## 1. Count while doing the action

In game, open ViceHook's console with the key left of 1 (\`). VI:MP's F8 console is a different one.

1. Stand still somewhere quiet and type `trace count 10`. This is the **base**: what the scripts call anyway.
2. Type `trace count 10` again, and do the action during those 10 seconds: take cover, crouch, open a door, start
   a car. Do only that action.
3. A notification says when each count is done. Both counts go to `ViceTrace.log`, beside `ViceHook.dll` (in the
   game layer's `mods` folder).

## 2. Compare the two counts

```
python tools/native_hunt.py counts ViceTrace.log
python tools/native_hunt.py diff ViceTrace.log --base 1 --action 2 --run ViceConsole.run
```

`counts` numbers the count sessions in the log.

`diff` lists the natives the action used that the base did not, or used at least 3 times as often (`--ratio`).
Unnamed natives come first, then those the base never called. Within each group the rarest come first, because a
native called once or twice during the action is usually the one that matters.

`--run` writes a `ViceConsole.run` with a `trace 0x<id>` line for each unnamed one (100 at most, `--max-trace`).

## 3. Log their arguments

1. Put that `ViceConsole.run` beside `ViceHook.dll`. ViceHook runs the file each time it changes, even with the
   console closed.
2. Do the action again.
3. Type `untrace` in the console.

Each distinct call goes to `ViceTrace.log` with its arguments, its result and the script thread that made it.

```
python tools/native_hunt.py calls ViceTrace.log
python tools/native_hunt.py calls ViceTrace.log --native 0x588B18CEA936D6EB
```

`calls` groups the traced calls by native: how many distinct calls, from which threads, and a few examples.

## 4. Name it

Before you name a native, check it a second way:

- **Read its handler in the exe.** What it builds or changes, such as a task type or a ped flag.
- **Or call it from the console** with the arguments the game used, and watch what happens.

Then add the name to `tools/natives_vimp_names.json` and say in `how` how it was found. `tools/gen_docs_catalog.py`
and `tools/gen_fivem_natives.py` use that name instead of `N_0x<hash>`. A native the NativeDB names wrongly goes
under `corrections` instead, with its right name (or `null` to leave it unnamed) and the evidence in `how`. One piece
of evidence is the hash rule: a GTA VI id is the GTA V or RDR2 id with its 32-bit halves swapped and every bit
inverted, so a match in alloc8or's GTA V or RDR2 NativeDB names it. Never use a native in `client/` on a guess
(AGENTS.md).

## Notes

- Calls made by ViceHook and its plugins (`vimp.asi` included) are left out. Only the game's own scripts are seen,
  so with other players nearby, the natives VI:MP calls on their copies do not show up.
- ViceHook traces at most 1,000 natives at once and logs 40 distinct calls of each.
- `tools/native_hunt.py` needs ViceHook's checkout beside this repo for names and parameters (`--vicehook` to point
  elsewhere). Without it, it still compares the counts.
