#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Build the web page into a folder with the releases it offers (the release workflow's site job; needs gh).
#
#   tools/site.sh _site                # the latest stable release, and the newest release candidate if it is newer
#
# Copies docs/ to the folder, downloads each release's firmware and memory tool into fw/ (checked against the
# release's SHA256SUMS) and writes release.json:
#   {"stable": {version, tag, commit, date, url, firmware, memtool}, "rc": {...}}
# "rc" only when the newest pre-release (x.y.z-rcN) was published after the latest stable release; "stable" absent
# while only release candidates exist. The memory tool is offered from the newest of the two (js/install.js).
set -e
cd "$(dirname "$0")/.."
out=${1:?usage: tools/site.sh <folder>}
repo=$(gh repo view --json nameWithOwner --jq .nameWithOwner)
server=${GITHUB_SERVER_URL:-https://github.com}

# tag and publish time of the latest stable release and of the newest pre-release (drafts left out)
list=$(gh release list -L 50 --json tagName,isPrerelease,isDraft,publishedAt \
    --jq '.[] | select(.isDraft | not) | [.tagName, (if .isPrerelease then "rc" else "stable" end), .publishedAt] | @tsv' |
    sort -t "$(printf '\t')" -k3,3r)
stable=$(printf '%s\n' "$list" | awk -F '\t' '$2 == "stable" {print $1; exit}')
st_time=$(printf '%s\n' "$list" | awk -F '\t' '$2 == "stable" {print $3; exit}')
rc=$(printf '%s\n' "$list" | awk -F '\t' -v t="$st_time" '$2 == "rc" && $3 > t {print $1; exit}')
[ -n "$stable$rc" ] || { echo "site.sh: no release yet" >&2; exit 1; }

rm -rf "$out"
cp -r docs "$out"
# scripts and styles with the commit in their address: Pages lets browsers keep them 10 minutes, and a new page with
# an old script (the Install page choosing the stable release, 2026-12-22) must not happen after an update
stamp=$(git rev-parse --short HEAD)
for h in "$out"/*.html; do
    sed -E -i "s#(src|href)=\"((js|css)/[A-Za-z0-9_.-]+\.(js|css))\"#\1=\"\2?v=$stamp\"#g" "$h"
done
mkdir -p "$out/fw"
git fetch -q --tags

# one release as JSON: its firmware (required) and memory tool (releases from 0.9.4 on), checked
entry() {
    tag=$1
    v=${tag#v}
    sums=$(mktemp)
    gh release download "$tag" -p SHA256SUMS -O "$sums" --clobber
    f="pocketfox-rt950pro-$v.btf"
    gh release download "$tag" -p "$f" -D "$out/fw" --clobber
    (cd "$out/fw" && grep " $f\$" "$sums" | sha256sum -c - >&2)
    m="pocketfox-memtool-$v.btf"
    memtool=""
    if gh release download "$tag" -p "$m" -D "$out/fw" --clobber 2>/dev/null; then
        (cd "$out/fw" && grep " $m\$" "$sums" | sha256sum -c - >&2)
        memtool=", \"memtool\": {\"file\": \"fw/$m\", \"size\": $(stat -c%s "$out/fw/$m"), \"sha256\": \"$(sha256sum "$out/fw/$m" | cut -d' ' -f1)\"}"
    fi
    rm -f "$sums"
    commit=$(git rev-list -n1 "$tag" | cut -c1-7)
    date=$(gh release view "$tag" --json publishedAt --jq '.publishedAt[:10]')
    printf '{"version": "%s", "tag": "%s", "commit": "%s", "date": "%s",\n   "url": "%s/%s/releases/tag/%s",\n   "firmware": {"file": "fw/%s", "size": %s, "sha256": "%s"}%s}' \
        "$v" "$tag" "$commit" "$date" "$server" "$repo" "$tag" "$f" "$(stat -c%s "$out/fw/$f")" \
        "$(sha256sum "$out/fw/$f" | cut -d' ' -f1)" "$memtool"
}

{
    printf '{'
    sep=""
    if [ -n "$stable" ]; then
        printf '"stable": %s' "$(entry "$stable")"
        sep=",\n "
    fi
    if [ -n "$rc" ]; then
        printf "$sep"'"rc": %s' "$(entry "$rc")"
    fi
    printf '}\n'
} > "$out/release.json"
python3 -c 'import json,sys; json.load(open(sys.argv[1]))' "$out/release.json"
cat "$out/release.json"
