<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Contributing and releases

Bug reports, test reports from the air and pull requests are welcome. Writing and safety rules: [AGENTS.md](AGENTS.md)
(they apply to people too).

## Branches

```
dev    o---o---o---o---o---o---o---o---o        everyday work; pull requests go here
            \               \           \
main         R 0.9.0         R 0.9.1     R 0.9.2   one commit per release, files identical to dev at that point
             tag v0.9.0      tag v0.9.1  ...
```

- **dev**: all work. Every push and pull request runs CI (firmware build, simulator, checks).
- **main**: releases, plus "Docs update" commits between them (web page and documentation text only). Each release commit is "Release x.y.z", made by `tools/release.sh`: a squash of everything on dev
  since the previous release, with exactly dev's files and the previous release as its parent. Because main never
  gets merges, dev and main never conflict. After the first release the default branch on GitHub is main, so the
  repository page shows the released code, matching the web page (until then: dev).

## Versions

- `project(... VERSION x.y.z)` in CMakeLists.txt is the version being worked on (the next release), and
  `set(PF_PRERELEASE "rcN")` under it makes it a release candidate, `x.y.z-rcN` (empty: the final release).
  `tools/version.sh` prints the result; the simulator, `tools/release.sh` and the release workflow read it there.
- Builds from dev show `<version>-<commit>`, plus `-dirty` with uncommitted changes. Release builds show the version.
- CHANGELOG.md: every user-visible change goes under `## <version> (unreleased)` as it is made.

A **release candidate** (`1.0.0-rc1`) is released like any version: a GitHub pre-release, and the web page then
offers it next to the latest stable release (Install: *Stable* and *Release candidate*; the memory tool from the
newer one). The manual describes the newest release, the candidate included. When the candidate holds, clear
`PF_PRERELEASE` (or raise it to `rc2`) and release again; a stable release newer than a candidate takes the
candidate off the page.

## Making a release

1. On dev: everything committed and pushed, CI green, and the CI firmware file tested on a radio (receive, a QSO, the
   features changed in this release).
2. In CHANGELOG.md change `## x.y.z (unreleased)` to `## x.y.z (YYYY-MM-DD)` (the section must not be empty), run
   `sim/build.sh` so the screenshots in `docs/img/screens` show the new version; commit and push.
3. `tools/release.sh <version>` (`x.y.z` or `x.y.z-rcN`). It checks all of the above (it renders the screens again and compares), shows what goes
   in, asks, and pushes one commit to main.
4. The release workflow (`.github/workflows/release.yml`) then:
   - builds the firmware as `x.y.z` with the libraries pinned in `tools/fetch_deps.sh`;
   - creates the tag `vx.y.z` and the GitHub release (a pre-release for `-rcN`): `pocketfox-rt950pro-x.y.z.btf`,
     `pocketfox-memtool-x.y.z.btf`, `SHA256SUMS`, and the CHANGELOG section as the notes;
   - then, in its `site` job, publishes the web page with `tools/site.sh`: the latest stable release's and the newer
     release candidate's firmware (`fw/`) and `release.json` (`{stable, rc}`), so the Install page offers them and
     every page shows the versions.
5. On dev: raise the version in CMakeLists.txt and add `## <next> (unreleased)` to CHANGELOG.md.

**The first release only** (once, when main does not exist yet):

- Right before `tools/release.sh`: Settings, Pages, Source: *GitHub Actions* (until then the page is served from
  dev's `docs/`). `release.sh` refuses to run before this.
- After the release workflow finished: make main the default branch, and protect it (no direct pushes, no force
  pushes; only release commits).

The web page is always published from main. It changes with a release; text fixes between releases go out as a
"Docs update" commit on main (procedure in AGENTS.md, Branches and releases). The same workflow (`release.yml`) then
skips the firmware and runs only its `site` job: main's `docs/` with the releases' firmware. It refuses
when `src/` differs from the newest release (a release candidate included), so the page never describes firmware
that is not released; then make a release instead.

## CI

| Workflow | When | What |
|---|---|---|
| `ci.yml` | push to dev, "Release x.y.z" commits on main, pull requests | firmware build (no compiler warnings allowed), host tests (`tests/run.sh`), UI simulator, Python and JavaScript syntax, `reuse lint` |
| `release.yml` | push to main: "Release x.y.z" commit | release build (firmware and the memory tool `pocketfox-memtool-x.y.z.btf`), tag, GitHub release, then the web page (job `site`, which serves both) |
| `release.yml` | push to main: "Docs update" commit | only the web page (job `site`) with the latest release's firmware; refused if `src/` changed since that release |
| `release.yml` | push to main: any other commit | fails (job `guard`): only "Release" and "Docs update" commits belong on main |

Both run on GitHub's Ubuntu 26.04 runners with Ubuntu's `gcc-arm-none-eabi` and the libraries at the commits in
`tools/fetch_deps.sh`. A firmware build takes under a minute.

### The receiver's SSB patch

The Si4732 needs Silicon Labs' SSB patch to receive FT8. Its origin is unclear and nobody grants a licence to
redistribute it, so it is in no file this project publishes: not in the repository, not in CI artifacts, not in
releases. The installers add it on the user's computer: `tools/flash.py` / `tools/ssbpatch.py` and the Install page
download it from the PU2CLR SI4735 library at a pinned commit, check its SHA-256 and place it after the program
(format in `src/drivers/ssbpatch.h`). The firmware reads it from there.

## Building locally

See [README.md](README.md#building). `tools/fetch_deps.sh` fetches the same library versions CI uses.
