---
description: Wire protocol and backwards-compatibility rules for VI:MP (proto/, server/, client/wire.h).
---

# VI:MP Protocol Compatibility Rules

- **Read `docs/PROTOCOL.md` before changing `proto/`, `server/` networking, or `client/wire.h`.**
- **Never break older clients or servers (0.2.x / 0.3.0).**
  - Never modify the layout of an existing message or node; append optional trailing fields or introduce a new message/node/blob kind.
  - Gate every new capability behind a `HELLO_<feature>` blob exchanged after `WELCOME` (e.g., `HELLO_NET`, `HELLO_OBJECTS`, `HELLO_TRAFFIC`, `HELLO_CRIME`).
  - Only send new message types to peers that advertised the corresponding capability; keep the legacy behavior for peers that did not.
- **Keep Rust and C++ in lockstep:** every wire change in `proto/src/lib.rs` or `proto/src/blob.rs` must match `client/wire.h` (and be covered by `cargo test -p vimp-proto` and `wire_test`).
- **Document every wire addition** in `docs/PROTOCOL.md` in the same change.
