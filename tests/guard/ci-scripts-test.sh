#!/usr/bin/env bash
# UTA-0566: the CI scripts and the pre-commit hook do not lose files or
# causes. Each case runs the real script against a stand-in for what it needs.
#
# Usage: ci-scripts-test.sh <source-dir> <scratch-dir>
set -Euo pipefail

SRC=$(cd "$1" && pwd)
mkdir -p "$2"
WORK=$(mktemp -d "$2/ci-scripts-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
failures=0

# $1 the exit status wanted, $2 the one got, $3 what the case shows.
expect() {
    if [[ $2 -eq $1 ]]; then
        printf 'ok: %s\n' "$3"
    else
        printf 'FAIL: %s -- exit %s, wanted %s\n' "$3" "$2" "$1" >&2
        failures=$((failures + 1))
    fi
}

# A git repository of its own, so no case touches this checkout.
new_repo() {
    git init -q "$1"
    git -C "$1" config user.email test@example.invalid
    git -C "$1" config user.name test
    git -C "$1" config commit.gpgsign false
}

# --- pre-commit: a staged document whose name has a space is checked -------
repo=$WORK/hook
new_repo "$repo"
printf '[gone](missing-file.md)\n' >"$repo/a b.md"
git -C "$repo" add "a b.md"
got=0
(cd "$repo" && bash "$SRC/.githooks/pre-commit") >/dev/null 2>&1 || got=$?
expect 1 "$got" "pre-commit checks a staged document with a space in its name"

# --- pre-commit: a renamed document and the staged text are checked ---------
repo=$WORK/hook-renamed
new_repo "$repo"
mkdir -p "$repo/sub"
printf '[here](there.md)\n' >"$repo/sub/a.md"
printf 'there\n' >"$repo/sub/there.md"
git -C "$repo" add sub
git -C "$repo" commit -q -m stand-in
git -C "$repo" mv sub/a.md a.md
got=0
(cd "$repo" && bash "$SRC/.githooks/pre-commit") >/dev/null 2>&1 || got=$?
expect 1 "$got" "pre-commit checks the links of a renamed document"
repo=$WORK/hook-staged
new_repo "$repo"
printf '[gone](missing-file.md)\n' >"$repo/a.md"
git -C "$repo" add a.md
printf 'fixed, not staged\n' >"$repo/a.md"
got=0
(cd "$repo" && bash "$SRC/.githooks/pre-commit") >/dev/null 2>&1 || got=$?
expect 1 "$got" "pre-commit checks the staged text, not the working copy"

# --- commit-msg: a leading blank line does not hide the subject --------------
repo=$WORK/message
new_repo "$repo"
printf '\nno prefix here.\n' >"$WORK/msg"
got=0
(cd "$repo" && bash "$SRC/.githooks/commit-msg" "$WORK/msg") >/dev/null 2>&1 || got=$?
expect 1 "$got" "commit-msg checks a subject that follows a blank line"

# --- ci-matrix.sh: no ssh is a broken gate, not an unreachable machine ------
# Every tool on PATH except ssh and scp; the compilers and ci.sh are stand-ins,
# so nothing is built.
farm=$WORK/farm
mkdir -p "$farm"
for d in /usr/bin /bin; do
    [[ -d $d ]] || continue
    # One ln for all of them: one each took most of this test's time limit.
    # /bin is often /usr/bin again, whose names are then already there.
    ln -s "$d"/* "$farm/" 2>/dev/null
done
rm -f "$farm/ssh" "$farm/scp" "$farm/ccache"
[[ -e $farm/bash && -e $farm/git ]]
expect 0 $? "the stand-in PATH holds the tools"
for c in gcc-14 g++-14 clang-19 clang++-19; do
    rm -f "$farm/$c"
    printf '#!/bin/sh\nexit 0\n' >"$farm/$c"
    chmod +x "$farm/$c"
done
repo=$WORK/matrix
new_repo "$repo"
mkdir -p "$repo/scripts"
cp "$SRC/scripts/ci-matrix.sh" "$repo/scripts/"
printf '#!/bin/sh\nexit 0\n' >"$repo/scripts/ci.sh"
chmod +x "$repo/scripts/ci.sh"
git -C "$repo" add scripts
git -C "$repo" commit -q -m stand-in
got=0
(cd "$repo" && env PATH="$farm" XDG_CACHE_HOME="$WORK/cache" UTA_WIN_HOST=nowhere.invalid \
    bash scripts/ci-matrix.sh) >/dev/null 2>&1 || got=$?
expect 2 "$got" "ci-matrix refuses to run without ssh"

# --- ci-matrix.sh: an ssh refusal fails the gate; a lost scp leaves no bundle
printf '#!/bin/sh\necho "Received disconnect: Too many authentication failures" >&2\nexit 255\n' >"$farm/ssh"
printf '#!/bin/sh\nexit 1\n' >"$farm/scp"
chmod +x "$farm/ssh" "$farm/scp"
matrix() {
    (cd "$repo" && env PATH="$farm" XDG_CACHE_HOME="$WORK/cache" UTA_WIN_HOST=nowhere.invalid \
        bash scripts/ci-matrix.sh) >/dev/null 2>&1
}
got=0
matrix || got=$?
expect 1 "$got" "ci-matrix takes an unlisted ssh error as misconfigured"
printf '#!/bin/sh\nexit 0\n' >"$farm/ssh"
got=0
matrix || got=$?
left=("$WORK"/cache/uta-gate/*.bundle)
[[ -e ${left[0]} ]] && got=0 || got=1
expect 1 "$got" "ci-matrix leaves no bundle behind a failed scp"

# --- ccache-windows.sh: an unzip cut short leaves nothing to reuse ----------
stubs=$WORK/stubs
mkdir -p "$stubs"
cat >"$stubs/curl" <<'STUB'
#!/usr/bin/env bash
while [[ $# -gt 0 ]]; do [[ $1 == -o ]] && { : >"$2"; shift; }; shift; done
STUB
printf '#!/bin/sh\ncat >/dev/null\nexit 0\n' >"$stubs/sha256sum"
# cygpath -S names the stubs as Windows' system folder; -w passes a path on.
cat >"$stubs/cygpath" <<STUB
#!/usr/bin/env bash
[[ \$1 == -S ]] && { printf '%s\n' "$stubs"; exit 0; }
printf '%s\n' "\$2"
STUB
# Windows' tar.exe -xf <zip> -C <dir>: writes ccache.exe, then fails when
# UNZIP_CUT is set, as a killed unpack does.
cat >"$stubs/tar.exe" <<'STUB'
#!/usr/bin/env bash
zip=$2 dest=$4
name=${zip##*/}
mkdir -p "$dest/${name%.zip}"
printf 'partial' >"$dest/${name%.zip}/ccache.exe"
chmod +x "$dest/${name%.zip}/ccache.exe"
[[ -z ${UNZIP_CUT:-} ]]
STUB
chmod +x "$stubs"/*
root=$WORK/ccache
got=0
env PATH="$stubs:$PATH" UNZIP_CUT=1 bash "$SRC/scripts/ccache-windows.sh" "$root" >/dev/null 2>&1 || got=$?
expect 1 $(( got != 0 )) "ccache-windows fails when its unzip is cut short"
got=0
env PATH="$stubs:$PATH" UNZIP_CUT=1 bash "$SRC/scripts/ccache-windows.sh" "$root" >/dev/null 2>&1 || got=$?
expect 1 $(( got != 0 )) "ccache-windows does not reuse what a cut-short unzip left"
got=0
out=$(env PATH="$stubs:$PATH" bash "$SRC/scripts/ccache-windows.sh" "$root" 2>/dev/null) || got=$?
expect 0 "$got" "ccache-windows installs from a whole unzip"
[[ -x $out/ccache.exe ]] && got=0 || got=1
expect 0 "$got" "ccache-windows prints the directory that holds ccache.exe"

# --- std-includes.sh: a // inside a string does not hide a call -------------
printf '%s\n' '#include <vector>' \
    'void f(std::vector<int>& v) { const char* u = "http://x"; std::sort(v.begin(), v.end()); }' \
    >"$WORK/url.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/url.cpp" >/dev/null 2>&1 || got=$?
expect 1 "$got" "std-includes sees a call after a string holding //"
printf '%s\n' '#include <vector>' 'void f() { int n = 0; } // std::sort(a, b) is not a call' \
    >"$WORK/comment.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/comment.cpp" >/dev/null 2>&1 || got=$?
expect 0 "$got" "std-includes still ignores a name in a // comment"

# --- std-includes.sh: block comments and raw strings (UTA-0650) -------------
printf '%s\n' '#include <vector>' '/* std::sort(a, b) is not a call,' '   nor std::fill(a, b, 0) */' \
    'int f() { return 0; }' >"$WORK/block.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/block.cpp" >/dev/null 2>&1 || got=$?
expect 0 "$got" "std-includes ignores names in a block comment over several lines"
printf '%s\n' '#include <vector>' 'void f(std::vector<int>& v) { /* x */ std::sort(v.begin(), v.end()); }' \
    >"$WORK/after-block.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/after-block.cpp" >/dev/null 2>&1 || got=$?
expect 1 "$got" "std-includes sees a call after a block comment"
printf '%s\n' '/* #include <algorithm> */' 'void f(int* a) { std::sort(a, a + 2); }' >"$WORK/include-comment.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/include-comment.cpp" >/dev/null 2>&1 || got=$?
expect 1 "$got" "std-includes does not take an include inside a block comment"
printf '%s\n' 'const char* help = R"(' 'std::sort(a, b) is text' ')";' 'int f() { return 0; }' >"$WORK/raw.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/raw.cpp" >/dev/null 2>&1 || got=$?
expect 0 "$got" "std-includes ignores names in a raw string over several lines"
printf '%s\n' 'const char* s = R"x(a "std::sort(" b)x";' >"$WORK/raw-quote.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/raw-quote.cpp" >/dev/null 2>&1 || got=$?
expect 0 "$got" "std-includes ignores names inside a raw string holding quotes"
printf '%s\n' '#include <vector>' 'const char* s = R"x(a )" b)x";' \
    'void f(std::vector<int>& v) { std::sort(v.begin(), v.end()); }' >"$WORK/raw-delim.cpp"
got=0
bash "$SRC/scripts/std-includes.sh" "$WORK/raw-delim.cpp" >/dev/null 2>&1 || got=$?
expect 1 "$got" "std-includes sees a call after a raw string with a delimiter"

if [[ $failures -gt 0 ]]; then
    printf '%d case(s) failed\n' "$failures" >&2
    exit 1
fi
