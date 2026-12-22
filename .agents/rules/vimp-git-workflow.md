---
description: Git branching, release safety, and repository invariants for VI:MP.
---

# VI:MP Git & Repository Invariants

- **Branching:** always branch from `develop`, never from `main` and never commit directly to `main`. Pull requests go into `develop`.
- **Commits:** Conventional Commits (`feat(client): ...`, `fix(server): ...`, `docs: ...`). The author's email is a GitHub noreply address (`<id>+<login>@users.noreply.github.com`), never a personal one.
- **Before running tests:** `git submodule update --init` (the server's tests read `server-data/`).
- **Language:** all code, comments, commit messages, docs, and release notes are in **English**.
- **Protected invariants (never break):**
  - `cli/src/update.rs` trusted repo list (`REPO`, `REPO_OLD`, `REPO_MOVED`, `REPO_FINAL`) — never remove entries or recreate `bcortezf/VI-MP`.
  - `AppId` in `packaging/installer.iss` (and `cli/src/link.rs`) — never change it.
  - Never commit secrets, tokens, or Cloudflare IDs.
  - Credit any ported GPL-3.0-or-later code in `THIRD_PARTY.md` in the same commit.
- **Releases:** do not bump versions in `Cargo.toml` unless explicitly asked to cut a release: a version change on `develop` or `main` publishes one.
- **Docs:** a new document gets a row in `docs/README.md`; reference documents in `docs/` are not renamed or moved.
