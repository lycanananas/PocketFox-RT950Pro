#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Make a release: one commit on main whose files are exactly dev's, with the previous release as its parent (a squash
# of everything since then, without merge conflicts). Pushing it starts .github/workflows/release.yml.
#
#   tools/release.sh 0.9.1          # check, show what will happen, ask, push
#   tools/release.sh 1.0.0-rc1      # a release candidate: a GitHub pre-release, offered on the page next to the
#                                   # latest stable release
#
# Before: on dev, tools/version.sh prints the version (CMakeLists.txt: VERSION and PF_PRERELEASE), CHANGELOG.md has
# "## <version> (YYYY-MM-DD)", everything is committed and pushed, and CI on dev is green. See CONTRIBUTING.md.
set -e
cd "$(dirname "$0")/.."
v=$1
[ -n "$v" ] || { echo "usage: tools/release.sh x.y.z[-rcN]"; exit 2; }
die() { echo "release: $*" >&2; exit 1; }
printf %s "$v" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)?$' || die "version must be x.y.z or x.y.z-rcN, not '$v'"
v_re=$(printf %s "$v" | sed 's/\./\\./g') # the version as a regex: dots matched literally

[ "$(git rev-parse --abbrev-ref HEAD)" = dev ] || die "not on dev"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "uncommitted changes"
git fetch -q origin
[ "$(git rev-parse dev)" = "$(git rev-parse origin/dev)" ] || die "dev is not pushed (or not up to date)"
[ "$(tools/version.sh)" = "$v" ] || die "CMakeLists.txt says $(tools/version.sh) (VERSION and PF_PRERELEASE), not $v"
grep -Eq "^## $v_re \([0-9]{4}-[0-9]{2}-[0-9]{2}\)" CHANGELOG.md || die "CHANGELOG.md has no dated section '## $v (YYYY-MM-DD)'"
! git rev-parse -q --verify "refs/tags/v$v" >/dev/null || die "tag v$v exists"

if command -v gh >/dev/null 2>&1; then
    bt=$(gh api 'repos/{owner}/{repo}/pages' --jq .build_type 2>/dev/null || true)
    [ "$bt" = workflow ] || die "the web page must be published by GitHub Actions: Settings, Pages, Source (CONTRIBUTING.md)"
fi

notes=$(awk -v v="$v" 'index($0, "## " v " ") == 1 {on=1; next} /^## / {on=0} on' CHANGELOG.md | sed '/./,$!d')
[ -n "$(printf %s "$notes" | tr -d '[:space:]')" ] || die "CHANGELOG.md section $v is empty"

# the docs show the simulator's screens with the version on them: they must be what this version draws
echo "checking docs/img/screens against the simulator (sim/build.sh)..."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sim/build.sh "$tmp/screens" >/dev/null || die "sim/build.sh failed (needs gcc and Python with Pillow)"
python3 - "$tmp/screens" docs/img/screens <<'PY' || die "docs/img/screens are out of date: run sim/build.sh, commit, push"
import sys, pathlib
from PIL import Image, ImageChops
new, old = map(pathlib.Path, sys.argv[1:])
pngs = sorted(new.glob("*.png"))
bad = [] if pngs else ["(the simulator drew nothing)"]
for p in pngs:
    q = old / p.name
    if not q.exists():
        bad.append(p.name + " (missing)")
        continue
    a, b = Image.open(p).convert("RGB"), Image.open(q).convert("RGB")
    if a.size != b.size or ImageChops.difference(a, b).getbbox():
        bad.append(p.name)
for n in bad:
    print("  differs: " + n, file=sys.stderr)
sys.exit(1 if bad else 0)
PY
src=$(git rev-parse --short dev)
if git rev-parse -q --verify origin/main >/dev/null; then
    [ "$(git rev-parse 'origin/main^{tree}')" != "$(git rev-parse 'dev^{tree}')" ] || die "dev has nothing new since the last release"
    parent="-p $(git rev-parse origin/main)"
    echo "main: $(git log -1 --format='%h %s' origin/main)"
    git diff --stat origin/main dev | tail -1
else
    parent=""
    echo "main does not exist yet: the first release starts it"
fi
printf 'Release %s from dev %s. Push to main? [y/N] ' "$v" "$src"
read -r ok
[ "$ok" = y ] || die "nothing done"

# shellcheck disable=SC2086
c=$(printf 'Release %s\n\n%s\n\nSquashed from dev at %s.\n' "$v" "$notes" "$src" | git commit-tree "dev^{tree}" $parent)
git push origin "$c:refs/heads/main"
echo "pushed $c to main; the release workflow builds, tags v$v and publishes the page."
echo "Next on dev: bump the version in CMakeLists.txt and add '## <next> (unreleased)' to CHANGELOG.md."
