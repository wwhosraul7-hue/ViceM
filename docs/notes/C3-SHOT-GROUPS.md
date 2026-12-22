# C3: automatic-fire replication checks

A SHOOT message carries one position and optionally a count. The first shot goes through the normal presentation path. Extra shots are best-effort replica effects and never request server damage. The observer keeps up to eight groups per actor, processes at most one extra per actor per render frame, and skips extras more than 180 ms late for their own slot. The observer log distinguishes submission, queue overflow, expiry and invalidated copies. A native submission is not evidence of an animation, muzzle flash or sound.

## Layer 1: grouped delivery and presentation

Join a private loopback status-suite server with one real observer. Select the `rifle` lane instead of `shoot` and capture a 25-second clip with game audio. Keep the bot stdout, server log and observer log. The rifle lane normally emits two three-shot groups per 10-second round. It prints their slot and count; a stalled bot may skip a slot. The pistol `shoot` lane continues to exercise one shot per event.

Use ordinary network conditions first, then repeat under controlled frame stalls or network jitter. Compare accepted groups with on-screen animation, flash/tracer and sound separately. Report documented deadline/overflow skips independently; don't count misses at the clip boundaries. Older receivers intentionally play one shot per event; use matching client versions for the C3 verdict.

## Layer 2: validate the real sender

Run two game clients plus the loopback server. At fixed camera and audio settings compare single taps and sustained fire at two sender frame rates. Record the shooter clip and raw sampled `IS_PED_SHOOTING` transitions alongside the number of rounds expended on the same equipped weapon; pause or mark every reload/swap. Record the receiver clip and logs for the same windows. Use a separately verified weapon/clip readback if available; no unverified clip native is called by this change. Consecutive native pulses with no intervening false sample may still undercount, and the bot cannot test that path. Repeat while sweeping aim and after a rifle-to-pistol swap. Without paired source and observer evidence, call the native/visual portions inconclusive.
