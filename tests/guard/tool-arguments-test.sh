#!/usr/bin/env bash
# UTA-0555: the tools answer --help with their usage and exit 0, and ut-ref
# refuses a depth past its cap and a reference file of the wrong size. Each
# check lives in a tool's main.cpp, so the built binaries are run. UTA-0650
# added map-pic, ut-dump and ut-paths, and ut-ref's PFM with bytes left over.
#
# Usage: tool-arguments-test.sh <work dir> <ut-export> <ut-mix> <ut-shot>
#        <ut-bound-scan> <ut-origin> <ut-ref> <map-pic> <ut-dump> <ut-paths>
set -Euo pipefail

work=$1/tool-arguments
shift
rm -rf "$work"
mkdir -p "$work"
failures=0

fail() {
    printf 'FAIL: %s\n' "$1" >&2
    failures=$((failures + 1))
}

# $1 the exit status wanted, $2 what the case shows, then the command.
expect() {
    local want=$1 what=$2 got=0
    shift 2
    "$@" >"$work/out" 2>&1 </dev/null || got=$?
    if [[ $got -eq $want ]]; then
        printf 'ok: %s\n' "$what"
    else
        fail "$what -- exit $got, wanted $want"
    fi
}

for tool in "$@"; do
    name=$(basename "$tool" .exe)
    for flag in --help -h; do
        expect 0 "$name $flag exits 0" "$tool" "$flag"
        grep -q "usage: $name" "$work/out" || fail "$name $flag prints no usage"
    done
done

# UTA-0668: a number that is not finite is refused as any bad number is.
expect 2 "ut-mix refuses a --duck-db of nan" "$2" --duck-db nan --install "$work" --out "$work/mix.wav"
grep -q -- "--duck-db takes a number" "$work/out" || fail "ut-mix --duck-db nan is not refused as a number"

ref=$6
expect 2 "ut-ref trace refuses a depth of 65" \
    "$ref" trace "$work/none.utab" "$work/none.txt" 1 1 1 65 "$work/ref"
expect 1 "ut-ref trace takes a depth of 64 on to the bundle" \
    "$ref" trace "$work/none.utab" "$work/none.txt" 1 1 1 64 "$work/ref"

# One 8 x 8 view, the smallest that scores, every value 1: a light-terms PFM,
# and references of exactly five floats a pixel, one float more, and one less.
ones() {
    local i
    for ((i = 0; i < $1; ++i)); do printf '\0\0\200\077'; done
}
printf 'PF\n8 8\n-1.0\n' >"$work/shot-0-light.pfm"
ones 192 >>"$work/shot-0-light.pfm"
ones 320 >"$work/exact-0.f32"
ones 321 >"$work/long-0.f32"
ones 319 >"$work/short-0.f32"
expect 0 "ut-ref score reads a reference of width x height x 5 floats" "$ref" score "$work/exact" "$work/shot" 8 8 1
expect 1 "ut-ref score refuses a reference longer than its size" "$ref" score "$work/long" "$work/shot" 8 8 1
expect 1 "ut-ref score refuses a reference shorter than its size" "$ref" score "$work/short" "$work/shot" 8 8 1
# UTA-0650: a light-terms PFM with bytes after its pixels is another size's.
cp "$work/shot-0-light.pfm" "$work/trail-0-light.pfm"
head -c 4 /dev/zero >>"$work/trail-0-light.pfm"
expect 1 "ut-ref score refuses a light-terms PFM with bytes after its pixels" \
    "$ref" score "$work/exact" "$work/trail" 8 8 1

rm -rf "$work"
if [[ $failures -gt 0 ]]; then
    printf '%d case(s) failed\n' "$failures" >&2
    exit 1
fi
