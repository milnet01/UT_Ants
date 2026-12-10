#!/usr/bin/env bash
# Fetch the pinned ccache for Windows into <dir> and print its directory.
# ONE copy of the version and checksum, used by both Windows legs (UTA-0235):
# GitHub's (.github/workflows/ci.yml) and the local gate's on the Windows test
# machine (scripts/ci-matrix.sh). With ccache on PATH, CMakeLists.txt routes
# MSBuild through it and turns precompiled headers off, so a leg WITHOUT it
# builds differently -- which is how 5b23ec5 passed locally and failed on
# GitHub. Keep the legs on the same route by calling this in both.
#
#   dir=$(scripts/ccache-windows.sh "$HOME/.cache/uta-ccache")
#
# Idempotent: an existing, matching download is reused. Git Bash on Windows.
set -euo pipefail

VERSION=4.14.4
SHA256=e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e

root=${1:?usage: ccache-windows.sh <install-dir>}
name="ccache-$VERSION-windows-x86_64"
if [[ ! -x $root/$name/ccache.exe ]]; then
    mkdir -p "$root"
    curl -fsSL -o "$root/$name.zip" \
        "https://github.com/ccache/ccache/releases/download/v$VERSION/$name.zip"
    echo "$SHA256  $root/$name.zip" | sha256sum -c - >&2
    rm -rf "${root:?}/$name"
    # Unzipped aside and moved into place whole: a tree an unzip killed mid-way
    # left at $name would pass the test above and be reused forever.
    unpack=$(mktemp -d "$root/.unzip.XXXXXX")
    trap 'rm -rf "$unpack"' EXIT
    # Windows' own tar.exe (bsdtar) reads a zip; Git Bash's tar and unzip do
    # not, or may be missing (GitHub's image dropped unzip, 2026-12-10).
    "$(cygpath -S)/tar.exe" -xf "$(cygpath -w "$root/$name.zip")" -C "$(cygpath -w "$unpack")"
    mv "$unpack/$name" "$root/$name"
    rm -f "$root/$name.zip"
fi
printf '%s\n' "$root/$name"
