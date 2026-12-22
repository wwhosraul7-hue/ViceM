# Reload and held-item sync (C8 / L5)

S22 remains an eight-byte little-endian weapon hash. The sender publishes the
canonical item read on the reload edge, not the last replicated slot. Older
senders that gave a weapon-info hash can be understood when the observing copy's
own inventory maps it; the held item must still match. Empty, unknown, late or
wrong-weapon events are not re-tried on another copy or after an equip. Standing
aim is held only after the clip update succeeded and the reload task was
submitted, and only while that same copy is alive. Submission does not prove
animation or audio.

The held-item getter's BOOL result is checked. A failed read interrupts the
200 ms settle but is not a holster. A confirmed empty hand is still represented
by zero. An unavailable source read cannot start or refresh aim, but releasing
aim sends a stop with the last published item. If reads stay unavailable for
500 ms, it sends the same stop even if aim is still held. The stop only
applies to the current ped/connection. The settle starts over on ped/connection
identity changes. Check the actual returned BOOL when testing a deliberate
holster; a false return is treated as unavailable, not as proof of empty hands.

The [catalog entry](https://gta6.gg/natives/0x465FE2ABC5781BB4/) lists
`BOOL GetCurrentPedWeapon(Ped, Hash*, int, BOOL)`. Script sites supplying an
extra argument do not change this decoded signature. Session/ownership
`NETWORK_*` bindings are not involved.

## Private test run

- Select only the suite's `reload` lane and use one Windows observer. It emits
  the same pistol item as its held node, starting one second into the lane and
  repeating every four seconds. This tests receipt and application; the Rust
  bot does not use a game native to detect reloads.
- Collect paired client/server logs and an observer clip; compare a successful
  reload with a switch near the reload, and respawn or stream-out near receipt.
  Read `reload: ... native=submitted|unavailable|skipped` as native submission
  evidence, not rendering. Check that the wrong item is not reloaded.
- Repeat with a real sender for C8 capture. For L5 holster, switch, and test
  passenger transitions with a confirmed held-item read. Verify an unreadable
  interval does not produce a spurious other-weapon/empty update.
