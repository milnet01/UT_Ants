#!/usr/bin/env bash
# Publishes a tag's GitHub release with its archives (UTA-0454). ci.yml runs it
# once every leg of the tag's gate has passed.
#
#   scripts/publish-release.sh [--dry-run] <tag> <directory of archives>
#
# The notes are the version's CHANGELOG.md section, verbatim, and the title is
# the version and that section's theme (the machine-wide releases.md § 5). A
# release that already exists keeps its words and gains the archives. A stable
# release also carries each archive under a name with no version, so a link to
# the latest download never changes.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

dry_run=false
if [[ ${1:-} == --dry-run ]]; then
    dry_run=true
    shift
fi
tag=${1:?usage: scripts/publish-release.sh [--dry-run] <tag> <directory>}
dir=${2:?usage: scripts/publish-release.sh [--dry-run] <tag> <directory>}
version=${tag#v}
stable=${version%%-*}

fail() {
    printf 'publish-release: %s\n' "$1" >&2
    exit 1
}

# The body under "## [<name>]", up to the next version's heading.
section() {
    awk -v heading="## [$1]" '
        index($0, "## [") == 1 { inside = index($0, heading) == 1; next }
        inside' CHANGELOG.md
}
notes=$(section "$stable")
# A candidate's changes may still sit under [Unreleased].
if [[ -z $notes && $version != "$stable" ]]; then notes=$(section Unreleased); fi
[[ -n $notes ]] || fail "CHANGELOG.md has no section for $stable"
theme=$(sed -nE '/^\*\*Theme:\*\* /{s///;s/\.$//;p;q;}' <<<"$notes")
title=$version${theme:+ — $theme}

assets=()
for platform in linux-x86_64.tar.gz windows-x86_64.zip; do
    archive=$dir/ut-ants-$version-$platform
    [[ -s $archive ]] || fail "no $archive"
    assets+=("$archive")
    if [[ $version == "$stable" ]]; then
        cp "$archive" "$dir/ut-ants-$platform"
        assets+=("$dir/ut-ants-$platform")
    fi
done

if $dry_run; then
    printf 'title: %s\n' "$title"
    printf 'asset: %s\n' "${assets[@]}"
    printf '%s\n' "$notes"
    exit 0
fi

if gh release view "$tag" >/dev/null 2>&1; then
    gh release upload "$tag" "${assets[@]}" --clobber
else
    flags=(--verify-tag --title "$title" --notes-file -)
    [[ $version == "$stable" ]] || flags+=(--prerelease)
    gh release create "$tag" "${assets[@]}" "${flags[@]}" <<<"$notes"
fi
