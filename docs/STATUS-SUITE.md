# Public sync status verification suite

This suite tracks the IDs displayed at [vimp.app/status](https://vimp.app/status). It does not write back to that
site or change gameplay. The snapshot covers 162 rows in 14 areas. The percentages on the site are editorial;
the coverage report measures test definition, implementation, and observed results separately.

Use Python 3.10+ for the tooling. The bot, server and dedicated test fixture are all in this checkout.
The legacy synctest resource in server-data is unchanged. Keep the core commit and all build identities with each run.

## Start from a clean checkout

From the repository root, on the commit with this suite:

    git submodule update --init
    cargo build --release --locked -p vimp-server -p vimp-bot

No second patch is needed. The dedicated fixture lives in testdata/status-suite. For a private Windows run,
open PowerShell in the repository root and start the server:

    .\target\release\vimp-server.exe --cfg testdata/status-suite/server.cfg --bind 127.0.0.1:7788 2>&1 | Tee-Object server.log

Keep that terminal open for the server console. Use a second terminal to start the bot in the C2 steps below. The fixture listens on loopback and public listing is off. If the port is already used,
choose a spare port and change it for the server, game and bot together. Do not run the harness on a live server.

The [fixture guide](../testdata/status-suite/README.md) includes smoke tests that don't need a game client.

```sh
python3 tools/status-suite/coverage_runner.py --matrix tools/status-suite/status-matrix.json report
python3 tools/status-suite/coverage_runner.py --matrix tools/status-suite/status-matrix.json plan --case C2
vimp-bot --list-lanes
```

## C2: one observer and one repeating shooter

1. Start the private loopback fixture above. Keep the client, server and bot logs from the same run.
2. Join with the real observer game. Stand near the configured airport spot, on foot, looking down the single
   lane. The suite does not move the observer. Enable the observer game log and save the dedicated server log.
   Keep camera, game build, baseline settings and audio level fixed.
3. In the second PowerShell terminal, run:

       .\target\release\vimp-bot.exe --server 127.0.0.1:7788 --synctest --lanes shoot 2>&1 | Tee-Object bot.log

   Do not pass --center:
   the bot should wait for the resource. The bot sends three virtual shot stimuli 250 ms apart, every 2.5 s;
   its stdout lists the actual emitted slot IDs. A process stall can skip a slot rather than replay it.
4. Start a local 10–15 second capture with game audio and a fixed viewpoint. In the **server console** run
   `synctest_suite start C2-base-001 9 shoot 15` (replace `9` with the observer's server ID; use a fresh ID).
   The lead-in is included in the 15 seconds. Use `synctest_suite mark clip_01` if helpful; the client chat cue
   and paired log marker align the clip. Review at least three complete bursts and ignore cropped partial
   bursts at either edge. Let the timed run end before collecting logs. Then stop the private bot process.
5. Pack the exact run's logs and clip into a new directory. The time must be the actual start time in ISO 8601.
   On Windows, use py -3 if python3 is unavailable, and use a single line or PowerShell line continuations.

```sh
python3 tools/status-suite/pack_run.py --matrix tools/status-suite/status-matrix.json \
  --run-id C2-base-001 --started-at 2026-12-17T22:00:00Z --profile loopback-baseline \
  --client CLIENT_BUILD --server SERVER_BUILD --bot BOT_BUILD \
  --client-log vimp.log --server-log server.log --bot-log bot.log --video C2-base-001.mp4 --out evidence/C2-base-001
python3 tools/status-suite/check_pilot.py --matrix tools/status-suite/status-matrix.json \
  --run evidence/C2-base-001/run.json > evidence/C2-base-001/review.json
python3 tools/status-suite/coverage_runner.py --matrix tools/status-suite/status-matrix.json \
  report --run evidence/C2-base-001/review.json
```

The automated step tests observer replica presence against paired server and client samples. It does **not** verify
firing. Add a reviewed `C2/live` record to a copy of the review manifest in the same directory. Compare emitted
shots with animation, flashes and sounds separately; give clip times and note unexpected duplicates or missing cues.
If log boundaries, actual shot count, picture or audio are insufficient, record **inconclusive**. The same rule
applies to other cases: an injected stimulus is not proof that a receiving game behaved correctly.

## Maintenance and local testing

- Review the row-specific plan before using a bot. Partial stimuli are labeled as such. Planned rows need a
  repeatable fixture or a full documented live procedure before they can receive a conclusive verdict.
- Keep the status snapshot and criteria pinned together. After reviewing changes in upstream status IDs:
  run `export-status-inventory.py --repo . --ref <full-source-commit>`, update the criteria file and regenerate
  `status-matrix.json` with `build_matrix.py --inventory ... --checks ...`. The exact join rejects missing IDs.
- Validate the generated matrix and run `python3 -m unittest discover -s tools/status-suite -v`.
- Run `python3 tools/status-suite/offline.py --out /tmp/sync-offline` (new directory) for portable C++ smoke
  evidence. These are not Windows gameplay results. The game and its assets are not included.
- See [coverage contract](../tools/status-suite/COVERAGE-CONTRACT.md) for the manifest and scoring rules.

## Scope witnesses: R5, R6 and R7

These cases use `turn` rather than a firing actor. Keep one observer, one bot and the default server range.
For R5, arm before connecting the bot. For R7, disconnect the bot cleanly after observing it for several seconds;
the observer continues querying the ID it previously resolved. For R6, start with both near the configured spot,
move the observer beyond 360 m, and return within 290 m without disconnecting the bot (keep each stage for at
least two seconds). The default server enters at 300 m and leaves at 350 m; the wider witness points reduce
sensitivity to ordinary position error. This is not a boundary-timing check.

```text
synctest_suite arm R5-001 9 turn 45
synctest_suite start R6-001 9 turn 180
synctest_suite arm R7-001 9 turn 45
```

Run them individually. For the armed runs, start `vimp-bot --server 127.0.0.1:7788 --synctest --lanes turn`
after the console command. For R6, start the bot before the timed run. Use `pack_run.py` with the paired logs;
apply `check_scope.py --case R5|R6|R7 --matrix <matrix-path> --run <run-path>` to a single run. Each output
manifest is new; do not overwrite the input. Only the scope witness can pass automatically. Missing snapshots,
uncorrelated evidence, interrupted runs, and scope that was not exercised are inconclusive. Video/visual
results and the packet-silence branch of R7 remain separate.

## Read-only native witnesses: world and vehicles

For W9, use a loopback staging server with only the Windows observer connected. Configure
`Config.suiteWorld` with the fixture's explicit restore values first (see the [fixture guide](../testdata/status-suite/README.md)). `synctest_suite world W9-001 9` runs two instant clock/weather phases and then restores
the staging values. It needs no bot. The resource changes server settings; the observer only reads
clock and the previous weather hash. Pack both logs and run `check_world.py --matrix <matrix>
--run <run.json>`. The verifier compares both phase targets with two consecutive matching paired
native samples. This does not cover weather blending, visual transitions, or a late joiner.

For D10 and D12, set `Config.suiteVehicleWitness = true` on the isolated fixture. Start one
`vehhealth` or `tyrewindow` lane respectively, then run it from the server console as in C2, using
at least 40 seconds to allow seating and a full stimulus loop. After packing the logs, run
`check_vehicle.py --case D10` or `--case D12` with the same `--matrix` and `--run` options.
This witnesses readbacks from a single stable vehicle handle; a zero handle, missing getter,
unknown stock model or partial recording is inconclusive. Video remains required to judge
presentation. The `doors` lane needs a supported four-door vehicle and at least 48 seconds
after seating to exercise every panel.

The [native evidence audit](../tools/status-suite/NATIVE-EVIDENCE.md) distinguishes GTA VI
catalog entries, typed VI:MP calls and unverified candidates. The current inventory is pinned in status-inventory.json and status-matrix.json.

## C2 optional per-action diagnostic

Use this only on the private loopback fixture. Before starting the **server, bot and observer game processes**, set the same
process-local environment variable for each, e.g. in PowerShell: `$env:VIMP_SYNCTEST_ACTION_RUN = 'C2-base-001'`.
Use that exact, fresh ID with `synctest_suite start`. The launcher must inherit the variable if it starts the game; restart
the processes for a new ID. For UTF-8 logs use PowerShell 7 or set the encoding explicitly when capturing the output.
After the run, stop the private processes and clear the variable from the shell (`Remove-Item Env:VIMP_SYNCTEST_ACTION_RUN`).

The action diagnostics are off by default. They print at most 512 records per process plus one overflow marker, and add
no wire protocol traffic. Use exactly one `shoot` bot on foot and one in-range observer. At least one actual trace record
from each process is needed to assess the chain. Keep the original client, server and bot logs, and local game video/audio.
After `pack_run.py`:

```text
python3 tools/status-suite/check_actions.py --matrix tools/status-suite/status-matrix.json --run evidence/C2-base-001/run.json
```

The report associates bot enqueue, server relay queue or rejection, observer receipt and an observer playback result by the
wire actor and existing event clock. It is for the **sparse single-pistol C2 lane only**; the timestamp is not a general
action ID. Repeated keys, missing lines and contradictory order are not successes. Relay does not prove receipt; `submit`
means the playback path counted a submission, not that the native produced a visible animation, muzzle flash or sound.
An absent, disabled or unsupported path, missing replica, expiry or queue eviction is reported separately where witnessed.
A skipped bot clock slot is not an emitted action. The correlator does not modify the bundle or add a scored verdict.

Run/mark messages go through the real chat route to the observer only; confirm they are visible before using them as video
alignment points. The ordinary paired presence check and manual audio/video review still apply. Mark any cue you cannot
see/hear as inconclusive. This diagnostic neither compares clocks between hosts nor produces a latency percentile.

### Follow-up coverage priorities

1. Use a second real client to validate **source** detection for aim, weapon switches, reload and firing. Repeat while
   standing still and moving, including releases. Compare bot and real-input runs separately.
2. Test movement phases and out-of-scope/re-entry with visible recipient markers. Add a late observer for persistent
   state (appearance, equipment, stance) versus transient actions, and distinguish a temporary network gap from a leave.
3. Compare paired seeds with netbench before changing rates. Report the eligible denominator, drops, duplicates, and the
   latency percentiles for delivered samples separately; a 10–15 s capture is a calibration, not a meaningful p95 sample.
