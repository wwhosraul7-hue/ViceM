# Coverage contract

The coverage runner is a Python 3.10+ offline reader, not a game client or a video judge. Public status, a bot
starting, a log marker appearing and an approved gameplay result are four different things.

## Matrix

`status-matrix.json` records the pinned public source and the list of case IDs. Each row carries the public label
and percentage, the check definitions and, when available, the exact bot lanes plus their limitations. The join is
strict: an added or removed status ID requires a criteria update before the matrix can be rebuilt. A check marked
`planned` must be made executable or completed as a documented procedure before it can receive a conclusive verdict.
A runnable bot lane is **stimulus only**. It may cover only part of the row.

## Run

The run manifest identifies the client, server, bot and profile. Do not reuse evidence across versions or profiles.
`pack_run.py` copies the specified artifacts, validates the paired run boundaries, records which samples match, and
hashes every artifact. Logs can contain sensitive data; keep the packet local or share only reviewed, authorized
copies. Preserve timestamps, markers and the original evidence needed for a verdict. A reviewer must still inspect
the actual cue and record where it appears in evidence. The tool does not authenticate an operator's assertions.

Example result after review (placeholder; not a real result):

```json
{
  "case_id": "C2",
  "check_id": "live",
  "verdict": "inconclusive",
  "artifacts": ["video", "client_log", "server_log"],
  "reviewer": "operator",
  "notes": "Example only: game audio is absent in the recording."
}
```

Results can be `pass`, `fail`, `inconclusive`, or `skipped`. Conclusive results require the implemented check,
reviewer and exact artifacts declared in the matrix. An entire case passes only if all required checks pass in the
same run; a failed required check fails the case. Partial attempts are not combined. The newest attempt with an
observation for a case determines that row within its target profile; retain the previous run manifests if you need
to replay a historical report.

## Percentages

- **Mapped:** rows with at least one defined check / all public rows.
- **Implemented stimuli:** rows for which a bot can create at least one relevant stimulus / all rows.
- **Implemented:** rows with all required procedures or checkers implemented / all rows.
- **Fully automatable:** rows with only automatic checks / all rows, independent of run results.
- **Verified:** conclusive passes or failures / all rows. **Passed:** passes / all rows.

The standalone portable C++ results are subsystem checks. Do not import them as a gameplay verdict.
