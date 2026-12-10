#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Make a release: one commit on main whose files are exactly dev's, with the previous release as its parent (a squash
# of everything since then, without merge conflicts). Pushing it starts .github/workflows/release.yml.
#
#   tools/release.sh 0.9.1          # check, show what will happen, ask, push
#
# Before: on dev, the version in CMakeLists.txt is 0.9.1, CHANGELOG.md has "## 0.9.1 (YYYY-MM-DD)", everything is
# committed and pushed, and CI on dev is green. See CONTRIBUTING.md.
set -e
cd "$(dirname "$0")/.."
v=$1
[ -n "$v" ] || { echo "usage: tools/release.sh x.y.z"; exit 2; }
die() { echo "release: $*" >&2; exit 1; }

[ "$(git rev-parse --abbrev-ref HEAD)" = dev ] || die "not on dev"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "uncommitted changes"
git fetch -q origin
[ "$(git rev-parse dev)" = "$(git rev-parse origin/dev)" ] || die "dev is not pushed (or not up to date)"
grep -q "^project(.* VERSION $v " CMakeLists.txt || die "CMakeLists.txt does not say VERSION $v"
grep -Eq "^## $v \([0-9]{4}-[0-9]{2}-[0-9]{2}\)" CHANGELOG.md || die "CHANGELOG.md has no dated section '## $v (YYYY-MM-DD)'"
! git rev-parse -q --verify "refs/tags/v$v" >/dev/null || die "tag v$v exists"

if command -v gh >/dev/null 2>&1; then
    bt=$(gh api 'repos/{owner}/{repo}/pages' --jq .build_type 2>/dev/null || true)
    [ "$bt" = workflow ] || die "the web page must be published by GitHub Actions: Settings, Pages, Source (CONTRIBUTING.md)"
fi

notes=$(awk -v v="$v" '$0 ~ "^## "v" " {on=1; next} /^## / {on=0} on' CHANGELOG.md | sed '/./,$!d')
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
