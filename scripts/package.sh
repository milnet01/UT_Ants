#!/usr/bin/env bash
# Packs a finished build into the archive a player downloads (UTA-0454), then
# unpacks it and checks it. scripts/ci.sh runs this on every full run, so a
# release is not the first time it is tried.
#
#   scripts/package.sh <build directory> [configuration]
#
# Writes <build directory>/package/ut-ants-<version>-<platform>.<tar.gz|zip>.
# UTA_PACKAGE_VERSION names a release candidate's version, such as 0.2.0-rc.1;
# without it the version is CMakeLists.txt's.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

build=${1:?usage: scripts/package.sh <build directory> [configuration]}
config=${2:-Release}

fail() {
    printf 'package: %s\n' "$1" >&2
    exit 1
}

project=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt" | tr -d '\r')
[[ -n $project ]] || fail "no project version in $build/CMakeCache.txt"
version=${UTA_PACKAGE_VERSION:-$project}
[[ ${version%%-*} == "$project" ]] || fail "asked for version $version, but the build is $project"

case "$(uname -s)" in
    MINGW* | MSYS* | CYGWIN*) platform=windows-x86_64 exe=.exe ;;
    Linux) platform=linux-x86_64 exe= ;;
    *) fail "no archive is made on $(uname -s)" ;;
esac
name=ut-ants-$version-$platform

out=$build/package
rm -rf "$out"
mkdir -p "$out/stage" "$out/check"
cmake --install "$build" --config "$config" --component game --strip --prefix "$out/stage/$name" >/dev/null
if [[ -n $exe ]]; then
    archive=$name.zip
    (cd "$out/stage" && cmake -E tar cf "../$archive" --format=zip "$name")
else
    archive=$name.tar.gz
    (cd "$out/stage" && cmake -E tar czf "../$archive" "$name")
fi

# From here on, only what came out of the archive is looked at.
(cd "$out/check" && cmake -E tar xf "../$archive")
unpacked=$out/check/$name

# Exactly the files meant to be there: one missing breaks the game for a
# player, and an extra one is something nobody decided to publish.
wanted=$(
    {
        printf '%s\n' "ut-ants$exe" "ut-bake$exe" "ut-enlarge$exe" README.txt LICENSE
        for licence in SDL3 SDL3-hidapi SDL3-yuv2rgb JoltPhysics glm LZ4 bc7enc FSR1 stb AtkinsonHyperlegible SurrealEngine; do
            printf 'licenses/%s.txt\n' "$licence"
        done
        git ls-files 'recipes/*.recipe' 'weapons/*.weapons'
    } | LC_ALL=C sort
)
found=$(cd "$unpacked" && find . -type f | sed 's|^\./||' | LC_ALL=C sort)
if [[ -n $exe ]]; then
    # The Visual C++ runtime's file list is Visual Studio's to decide; the two
    # every C++ program needs must be among it.
    for dll in msvcp140.dll vcruntime140.dll; do
        grep -qix "$dll" <<<"$found" || fail "$archive has no $dll"
    done
    found=$(grep -viE '^(msvcp|vcruntime|concrt|vccorlib|vcomp)[0-9a-z_]*\.dll$' <<<"$found")
fi
if [[ $found != "$wanted" ]]; then
    diff <(printf '%s\n' "$wanted") <(printf '%s\n' "$found") |
        sed -n -e 's/^</   missing:/p' -e 's/^>/   not expected:/p' >&2 ||
        true # diff exits 1 on the difference; fail below says which archive
    fail "$archive does not hold the files it should"
fi

# Each program starts, so every library it needs was found.
for program in ut-ants ut-bake ut-enlarge; do
    said=$("$unpacked/$program$exe" --help 2>&1) || fail "$program from $archive did not start: $said"
done

rm -rf "$out/stage" "$out/check"
printf '   %s: %d files, %s bytes\n' "$out/$archive" "$(wc -l <<<"$wanted")" "$(wc -c <"$out/$archive")"
