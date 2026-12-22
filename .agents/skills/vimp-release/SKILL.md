---
name: vimp-release
description: >-
  Cut a VI:MP Beta or Stable release safely following AGENTS.md rules. Use only when the user
  explicitly asks to prepare or bump a release version.
---

# Cutting a VI:MP Release

1. Verify you are on `develop` (for Beta `-beta.N`) or merging `develop` into `main` (for Stable `X.Y.Z`). For Stable, push the bump to `main` first (the workflow tags that commit), then merge `main` into `develop`. Check first that nobody has already opened a release pull request for that version.
2. Set the exact same `version` in all 4 crates:
   - `cli/Cargo.toml`
   - `server/Cargo.toml`
   - `bot/Cargo.toml`
   - `proto/Cargo.toml`
3. Refresh `Cargo.lock` (`cargo check --workspace`) and run `cargo test --release --workspace`.
4. Write English release notes at `docs/releases/v<version>.md`.
5. Verify `cli/src/update.rs` trusted repos and `packaging/installer.iss` `AppId` were not modified.
6. Commit (`chore(release): bump version to <version>`) and push; `.github/workflows/release.yml` builds the zip, installer, the server-only archives (`VI-MP-server-v<version>-win64.zip`, `-linux-x64.tar.gz`, `-linux-arm64.tar.gz`) and `SHA256SUMS.txt` automatically.
