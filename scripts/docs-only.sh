#!/usr/bin/env bash
# Is a change documentation-only? The ONE list of what counts, read by both
# gates (local-gate.md § 6.1 and § 9): the machine-wide pre-push hook runs it
# as ants.gate.docsCommand, and .github/workflows/ci.yml runs it over a push's
# range. Two copies of the list would drift, and a drifted list lets a code
# change through as "documentation".
#
#   printf '%s\n' <paths> | scripts/docs-only.sh
#
# Exit 0: every path is documentation, so scripts/ci.sh --docs is enough.
# Exit 1: anything else -- including no paths at all, which means the range
# was not known, and unknown runs everything.
set -euo pipefail

# Never documentation, whatever the list below says. The build files are the
# names the machine-wide hook refuses (its NEVER_DOCS), so GitHub refuses them
# too. *.utab is this project's own: a bundle's origin is read only by the full
# run (scripts/ci.sh), so a bundle under docs/ must not take the --docs mode.
never='CMakeLists.txt|*.cmake|*.lock|*.pro|*.pri|requirements*.txt|constraints*.txt|Makefile|meson.build|*.utab'
docs='docs/*|*.md|LICENSE'

IFS='|' read -r -a nevers <<<"$never"
IFS='|' read -r -a globs <<<"$docs"

seen=0
# "|| [[ -n $path ]]": read fails on a last line with no newline, and that
# line would otherwise never be checked (UTA-0540).
while IFS= read -r path || [[ -n $path ]]; do
    [[ -z $path ]] && continue
    seen=$((seen + 1))
    # In any case, as scripts/quarantine-guard.sh reads one: X.UTAB is a bundle.
    shopt -s nocasematch
    for n in "${nevers[@]}"; do
        # shellcheck disable=SC2053  # the right-hand side is a pattern on purpose
        [[ $path == $n || ${path##*/} == $n ]] && exit 1
    done
    shopt -u nocasematch
    matched=false
    for g in "${globs[@]}"; do
        # shellcheck disable=SC2053  # the right-hand side is a pattern on purpose
        [[ $path == $g ]] && {
            matched=true
            break
        }
    done
    $matched || exit 1
done
[[ $seen -gt 0 ]]
