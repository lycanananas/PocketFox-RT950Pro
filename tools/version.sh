#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Print the version being built, from CMakeLists.txt: project(... VERSION x.y.z) and set(PF_PRERELEASE "rcN")
# give "x.y.z-rcN" (a release candidate) or "x.y.z" (PF_PRERELEASE empty). Used by sim/build.sh, tools/release.sh
# and the release workflow.
cd "$(dirname "$0")/.."
v=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
pre=$(sed -n 's/^set(PF_PRERELEASE "\([^"]*\)").*/\1/p' CMakeLists.txt)
[ -n "$v" ] || { echo "version.sh: no project(... VERSION x.y.z) in CMakeLists.txt" >&2; exit 1; }
echo "$v${pre:+-$pre}"
