# Private status-suite fixture

Use [STATUS-SUITE.md](../../docs/STATUS-SUITE.md) for commands, cases, evidence and scoring.
This isolated fixture does not replace the legacy resource in the server-data submodule.
It does not start bots automatically, teleport the observer or clear vehicles. Start each lane
from the dedicated server console with a fresh run ID. Keep the server bound to loopback.

For W9, on a disposable instance with only the observer connected, enable the world system and set
suiteWorld in resources/synctest/config.lua to the exact values to restore. For example:
{ time = '12:00', scale = 2000, weather = 'am_sunny', blend = 30 }.
Enable suiteVehicleWitness before collecting typed D10 and D12 readbacks. These checks do not
replace reviewing video and audio. Keep server and observer logs from the same run.

From the repository root, use these no-game smoke tests with matching local server and bot builds:

    python3 testdata/status-suite/tests/synctest_loopback.py target/release/vimp-server target/release/vimp-bot
    python3 testdata/status-suite/tests/synctest_world_loopback.py target/release/vimp-server target/release/vimp-bot

From this fixture directory you can also run the Lua mocks with lua5.4 or texlua:
tests/synctest_suite.lua and tests/synctest_vehicle.lua. Initialize the submodule first.
