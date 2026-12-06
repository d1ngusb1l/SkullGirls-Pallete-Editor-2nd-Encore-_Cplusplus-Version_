# Working on the fork

Use a feature branch and a pull request for changes. Keep `master` as the reviewed integration branch; do not push directly to it. Codex work uses `codex/<topic>` branch names. Keep commits focused and preserve unrelated working-tree changes.

Before requesting review:

1. Run `scripts/build.ps1` to build the editor and run the offline compatibility tests.
2. For runtime changes, test in an isolated Training runner. Check Apply/Reset, palette switching, match transitions, and cleanup. Record which scenarios received visual confirmation.
3. For file-format changes, preserve the legacy `.pal` prefix, test old files and extension failures, and update `docs/PAL-FORMAT.md`.
4. Run `git diff --check` and inspect the staged diff. Keep generated binaries, build output, personal palettes, settings, raw process dumps and local test data out of commits.
5. Keep agent prompts, task briefs and agent configuration (`AGENTS.md`, `CLAUDE.md`, `.claude/`, `.codex/`) out of the repository; `.gitignore` covers the usual names. Never commit absolute local paths: scripts take paths as parameters (the research samplers use `-GamePath` or `SGPE_GAME_PATH`).
6. Open a draft pull request describing the resulting behavior, validation and remaining limits. Merge or publish a release only after review.

## Release hygiene

`scripts/check-release-hygiene.ps1` rejects prompts and agent configuration, build outputs and third-party binaries, private settings and palettes, secrets, e-mail addresses, absolute user-profile paths and this machine's user, computer or workspace name. It runs:

- before every commit, once the hook is enabled in a clone: `git config core.hooksPath .githooks`;
- on every push and pull request (`.github/workflows/release-hygiene.yml`);
- in `scripts/prepare-release.ps1`, on the source tree and on the built DLL and EXE, which must not embed local build paths (both projects link with `/PDBALTPATH:%_PDB%`).

Run it by hand with `./scripts/check-release-hygiene.ps1 -Staged` or `-Revision <commit>`. A vetted exception goes in the script's `$allowedPaths`, or on a reviewed line marked `release-hygiene: allow` with a reason.

`origin` is this fork. `upstream` is the original project; upstream updates should be reviewed on a separate branch. Runtime offsets and native layouts currently target game build 26588330. Build and test output belongs in ignored `build/` and `dist/` directories.
