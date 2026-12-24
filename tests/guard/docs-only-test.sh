#!/usr/bin/env bash
# UTA-0540: scripts/docs-only.sh decides whether a push skips the compiler
# legs, so every way it can say "documentation" wrongly fails open.
#
# Usage: docs-only-test.sh <source-dir>
set -Euo pipefail

CHECK=$1/scripts/docs-only.sh
failures=0

# $1 the exit status wanted, $2 what the case shows, $3 the bytes fed in.
expect() {
    local got=0
    printf '%b' "$3" | "$CHECK" || got=$?
    if [[ $got -eq $1 ]]; then
        printf 'ok: %s\n' "$2"
    else
        printf 'FAIL: %s -- exit %s, wanted %s\n' "$2" "$got" "$1" >&2
        failures=$((failures + 1))
    fi
}

expect 0 "documentation alone is documentation" 'README.md\ndocs/a.md\n'
expect 1 "a code path makes it a code change" 'README.md\nsrc/a.cpp\n'
expect 1 "a code path on a last line with no newline still counts" 'README.md\nsrc/a.cpp'
expect 0 "a documentation path on a last line with no newline is read" 'README.md\ndocs/a.md'
expect 1 "no paths at all is unknown, so not documentation" ''
expect 1 "a bundle under docs/ is never documentation, in any case" 'docs/x.UTAB\n'
expect 1 "documentation's own patterns keep their case" 'x.MD\n'
expect 1 "a build file under docs/ is never documentation" 'docs/CMakeLists.txt\n'

if [[ $failures -gt 0 ]]; then
    printf '%d case(s) failed\n' "$failures" >&2
    exit 1
fi
