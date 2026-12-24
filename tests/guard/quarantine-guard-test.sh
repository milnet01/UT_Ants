#!/usr/bin/env bash
# UTA-0013: the quarantine guard's third check, run for real -- a throwaway git
# repository holding a copy of the guard and its .gitignore block, bundles
# staged into its index, and the ut-origin binary the build produced.
#
# Usage: quarantine-guard-test.sh <source-dir> <ut-origin>
set -Eeuo pipefail

# A git hook runs this with GIT_INDEX_FILE (and sometimes GIT_DIR) exported;
# inherited, every git call below would write to the caller's index. Clear
# them, and read no global or system config, whose hooks would run here.
# shellcheck disable=SC2046 # one word per variable name is the point
unset $(git rev-parse --local-env-vars)
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
# The push gate exports ANTS_PUSH_REFS for the real guard; inherited, the case
# that runs the guard without it would read the pushed history instead.
unset ANTS_PUSH_REFS

SRC=$1
TOOL=$2
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# Read from the header that defines it, so this test is not a second copy of
# the format version that goes stale at the next bump.
VERSION=$(sed -nE 's/^inline constexpr std::uint32_t FORMAT_VERSION = ([0-9]+);$/\1/p' \
    "$SRC/src/ubundle/Bundle.h")
if [[ -z $VERSION ]]; then
    printf 'could not read FORMAT_VERSION from src/ubundle/Bundle.h\n' >&2
    exit 2
fi

byte() { printf '%b' "\\x$(printf %02x "$1")"; }

# A sixteen-byte header -- docs/specs/UTA-0008-bundle-container-and-origin.md
# SS 4.3: magic, version (u32 little-endian), origin, kind, reserved, and a
# section count of zero. $1 is the origin byte.
header() {
    printf 'UTAB'
    byte $((VERSION & 255))
    byte $(((VERSION >> 8) & 255))
    byte 0
    byte 0
    byte "$1"
    for _ in 1 2 3 4 5 6 7; do byte 0; done
}

repo=$WORK/repo
mkdir -p "$repo/scripts"
cp "$SRC/scripts/quarantine-guard.sh" "$repo/scripts/"
cp "$SRC/.gitignore" "$repo/.gitignore"
git -C "$repo" init -q

# $1 a path; the bytes arrive on standard input.
stage() {
    mkdir -p "$repo/$(dirname "$1")"
    cat >"$repo/$1"
    git -C "$repo" add -f -- "$1"
}
unstage() {
    git -C "$repo" rm -q --cached -f -- "$1"
    rm -f "$repo/$1"
}

failures=0
# $1 the exit status wanted, $2 what the case shows; the rest go to the guard.
expect() {
    local want=$1 what=$2 got=0
    shift 2
    (cd "$repo" && ./scripts/quarantine-guard.sh "$@") >"$WORK/out" 2>&1 || got=$?
    if [[ $got -eq $want ]]; then
        printf 'ok: %s\n' "$what"
    else
        printf 'FAIL: %s -- exit %s, wanted %s\n' "$what" "$got" "$want" >&2
        sed 's/^/  | /' "$WORK/out" >&2
        failures=$((failures + 1))
    fi
}

expect 0 "no bundle is tracked" --origin-tool "$TOOL"

header 1 | stage maps/authored.utab
expect 0 "an authored bundle outside content/ passes" --origin-tool "$TOOL"

header 0 | stage maps/derived.utab
expect 1 "a derived bundle outside content/ is refused" --origin-tool "$TOOL"
unstage maps/derived.utab

printf 'UTAB' | stage maps/short.utab
expect 1 "a bundle whose header cannot be read is refused" --origin-tool "$TOOL"
unstage maps/short.utab

# git quotes a path holding a non-ASCII byte unless told not to, and a quoted
# path matches neither content/* nor *.unr (review-code 2026-09-26).
printf 'x' | stage "content/ut99/Maps/DM-Café.unr"
expect 1 "a non-ASCII path under content/ is refused" --origin-tool "$TOOL"
unstage "content/ut99/Maps/DM-Café.unr"

# An extension's case does not make it a different format.
printf 'x' | stage maps/DM-Upper.UNR
expect 1 "an upper-case Unreal extension is refused" --origin-tool "$TOOL"
unstage maps/DM-Upper.UNR

header 0 | stage maps/derived.UTAB
expect 1 "an upper-case derived bundle is read and refused" --origin-tool "$TOOL"
unstage maps/derived.UTAB

# The INDEX is what is published, not the working tree.
header 0 >"$repo/maps/authored.utab"
expect 0 "the staged bytes are read and not the working tree's" --origin-tool "$TOOL"
header 1 >"$repo/maps/authored.utab"

expect 0 "without ut-origin the check does not run and the guard says so"
if ! grep -q 'NOT RUN' "$WORK/out"; then
    printf 'FAIL: the guard did not say the origin check was not run\n' >&2
    failures=$((failures + 1))
fi

expect 2 "an ut-origin that does not exist checks nothing and fails" \
    --origin-tool "$WORK/no-such-ut-origin"

# UTA-0540: every commit a push carries is published, not only its tip. A
# derived file added in one commit and removed in the next is in the history
# the push makes public, though the tip's index no longer holds it.
git -C "$repo" -c user.name=t -c user.email=t@t commit -q -m base
base=$(git -C "$repo" rev-parse HEAD)
printf 'x' | stage maps/DM-Leak.unr
git -C "$repo" -c user.name=t -c user.email=t@t commit -q -m leak
unstage maps/DM-Leak.unr
header 0 | stage maps/passing.utab
git -C "$repo" -c user.name=t -c user.email=t@t commit -q -m bundle
unstage maps/passing.utab
git -C "$repo" -c user.name=t -c user.email=t@t commit -q -m clean
tip=$(git -C "$repo" rev-parse HEAD)
refs="refs/heads/main $tip refs/heads/main $base"
expect 0 "without the pushed refs the guard reads the index alone"
if ! grep -q 'history NOT RUN' "$WORK/out"; then
    printf 'FAIL: the guard did not say the pushed history was not read\n' >&2
    failures=$((failures + 1))
fi
ANTS_PUSH_REFS=$refs expect 1 "a derived file a pushed commit added and a later one removed is refused" \
    --origin-tool "$TOOL"
for want in 'DM-Leak.unr' 'passing.utab'; do
    if ! grep -q "$want" "$WORK/out"; then
        printf 'FAIL: the history check did not name %s\n' "$want" >&2
        failures=$((failures + 1))
    fi
done
ANTS_PUSH_REFS="refs/heads/main $tip refs/heads/main $(git -C "$repo" rev-parse HEAD~1)" \
    expect 0 "a push holding none of those commits passes" --origin-tool "$TOOL"
ANTS_PUSH_REFS="refs/heads/main $tip refs/heads/main 0000000000000000000000000000000000000000" \
    expect 1 "a new branch's every commit is read" --origin-tool "$TOOL"

# UTA-0712: a git that fails gives no list, which is not a clean one.
mkdir "$WORK/bin"
# shellcheck disable=SC2016 # the written script expands them, not this one
printf '#!/usr/bin/env bash\n[[ $1 == "$BROKEN_GIT" ]] && exit 128\nexec %q "$@"\n' "$(command -v git)" >"$WORK/bin/git"
chmod +x "$WORK/bin/git"
for broken in ls-files rev-list diff-tree; do
    PATH=$WORK/bin:$PATH BROKEN_GIT=$broken ANTS_PUSH_REFS=$refs \
        expect 2 "a git $broken that fails is not a pass" --origin-tool "$TOOL"
done

if [[ $failures -gt 0 ]]; then
    printf '%d case(s) failed\n' "$failures" >&2
    exit 1
fi
