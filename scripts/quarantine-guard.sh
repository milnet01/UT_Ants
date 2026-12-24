#!/usr/bin/env bash
# The quarantine guard (UTA-0013).
#
# ADR-0003 and design rule 15: nothing derived from the player's Unreal
# Tournament install is committed or published from this repository. This is
# what makes that true in code rather than in prose. One careless commit is
# permanent in a public history, which is why it runs before every push rather
# than in a review afterwards.
#
# WHAT IT LOOKS AT. The INDEX -- tracked and staged paths -- and never the
# working tree. The working tree holds the player's own install under
# content/ut99/, so a guard scanning it would refuse every push on this
# machine. Under the pre-push hook the index is the pushed commit's tree.
#
# AND EVERY PUSHED COMMIT (UTA-0540). A push publishes its whole history, not
# only its tip: a file one commit adds and a later one removes is public all
# the same. The machine-wide pre-push hook passes the pushed refs in
# ANTS_PUSH_REFS (one "<local ref> <local sha> <remote ref> <remote sha>"
# line each); every path each new commit adds or changes is checked as the
# index is. Without that variable the history is not read, and the guard says
# so.
#
# THE THIRD CHECK needs a built tool. No tracked .utab outside content/ may
# carry an origin other than `authored` (design rule 15), and each bundle's
# staged header is read by ut-origin, the one header reader, rather than by a
# second copy of the header rules here:
#
#   scripts/quarantine-guard.sh --origin-tool <ut-origin, relative to the root>
#
# Without the option that check does not run, and the guard says so: a check
# that did not run must not look like one that passed.
# docs/specs/UTA-0008-bundle-container-and-origin.md SS 4.5 fixes the failure
# direction -- anything but a readable header carrying Authored is refused.
set -Eeuo pipefail

ORIGIN_TOOL=
case "${1:-}" in
    --origin-tool)
        if [[ $# -lt 2 ]]; then
            printf 'quarantine-guard: --origin-tool needs the path to ut-origin.\n' >&2
            exit 2
        fi
        ORIGIN_TOOL=$2
        ;;
    "") ;;
    *)
        printf 'quarantine-guard: unknown argument %q\n' "$1" >&2
        exit 2
        ;;
esac

cd "$(git rev-parse --show-toplevel)"

IGNORE_FILE=.gitignore
BEGIN='# BEGIN-QUARANTINE-EXTENSIONS'
END='# END-QUARANTINE-EXTENSIONS'

# The extension list lives in .gitignore between two markers and is read from
# there rather than copied here. A second copy drifts, and it drifts silently
# in the direction that matters: the guard passing what git was ignoring.
if ! grep -qxF "$BEGIN" "$IGNORE_FILE" || ! grep -qxF "$END" "$IGNORE_FILE"; then
    printf 'quarantine-guard: %s has no %s / %s markers.\n' "$IGNORE_FILE" "$BEGIN" "$END" >&2
    printf 'quarantine-guard: the extension list could not be read, so NOTHING WAS CHECKED.\n' >&2
    exit 2
fi

mapfile -t EXTENSIONS < <(
    sed -n "/^${BEGIN}\$/,/^${END}\$/p" "$IGNORE_FILE" |
        grep -v '^#' | grep -v '^[[:space:]]*$'
)

if [[ ${#EXTENSIONS[@]} -eq 0 ]]; then
    printf 'quarantine-guard: the marker block in %s is empty — NOTHING WAS CHECKED.\n' "$IGNORE_FILE" >&2
    exit 2
fi

SCRATCH=$(mktemp -d)
trap 'rm -rf "$SCRATCH"' EXIT
# Runs git with its output in $SCRATCH/list. A list read straight from a
# process substitution looks empty when git fails, and an empty list passes.
list_from_git() {
    if ! git "$@" >"$SCRATCH/list"; then
        printf 'quarantine-guard: git %s failed, so NOTHING WAS CHECKED.\n' "$1" >&2
        exit 2
    fi
}

# -z: without it git quotes a path holding a non-ASCII byte, and a quoted path
# matches none of the checks below (review-code 2026-09-26).
list_from_git ls-files -z --cached
mapfile -d '' -t TRACKED <"$SCRATCH/list"

# An extension's case does not make it a different format: Foo.UNR is a map.
shopt -s nocasematch

violations=()
# Each bundle as the git object holding its bytes: ":path" for the index,
# "<commit>:path" for a pushed commit.
bundles=()

# $1 the path, $2 the object naming its bytes, $3 where it was seen (empty for
# the index).
check_path() {
    local path=$1 object=$2 where=${3:+ (in $3)}
    # Check 1: nothing under content/. Everything derived from the install
    # lives there (rule 15), so the directory is the quarantine boundary.
    if [[ $path == content/* ]]; then
        violations+=("$path$where — under content/, which is never committed (design rule 15)")
        return
    fi

    # Check 2: no Unreal asset extension, anywhere in the tree. Rule 15 puts
    # derived files under content/; this catches one that landed elsewhere.
    for ext in "${EXTENSIONS[@]}"; do
        # shellcheck disable=SC2053  # the right-hand side is a glob on purpose
        if [[ $path == $ext ]]; then
            violations+=("$path$where — matches $ext, a quarantined format (ADR-0003)")
            break
        fi
    done

    # Check 3 reads these below. content/ is already refused by check 1.
    if [[ $path == *.utab ]]; then
        bundles+=("$object")
    fi
}

for path in "${TRACKED[@]}"; do
    check_path "$path" ":$path" ""
done

ZERO=0000000000000000000000000000000000000000
commits_read=0
if [[ -z ${ANTS_PUSH_REFS+set} ]]; then
    history_note="history NOT RUN: no ANTS_PUSH_REFS, so only the index was read"
else
    while read -r _ local_sha _ remote_sha; do
        [[ -z ${local_sha:-} || $local_sha == "$ZERO" ]] && continue
        # A remote tip this clone lacks, or a new branch, has no "since": read
        # every commit no remote already holds.
        if [[ $remote_sha != "$ZERO" ]] && git cat-file -e "$remote_sha^{commit}" 2>/dev/null; then
            range=("$local_sha" "^$remote_sha")
        else
            range=("$local_sha" --not --remotes)
        fi
        list_from_git rev-list "${range[@]}"
        mapfile -t commits <"$SCRATCH/list"
        for commit in "${commits[@]}"; do
            commits_read=$((commits_read + 1))
            # -m: a merge's paths against each parent; --root: a first commit's.
            list_from_git diff-tree -r -m --root --no-commit-id --name-only --no-renames --diff-filter=d -z "$commit"
            while IFS= read -r -d '' path; do
                check_path "$path" "$commit:$path" "${commit:0:12}"
            done <"$SCRATCH/list"
        done
    done <<<"$ANTS_PUSH_REFS"
    history_note="$commits_read pushed commit(s) read"
fi

# Check 3: a bundle outside content/ is published only if it is authored.
if [[ -z $ORIGIN_TOOL ]]; then
    origin_note="bundle origin NOT RUN, ${#bundles[@]} bundle(s) unread: pass --origin-tool"
else
    if [[ ! -f $ORIGIN_TOOL ]]; then
        printf 'quarantine-guard: %s does not exist, so NOTHING WAS CHECKED.\n' "$ORIGIN_TOOL" >&2
        exit 2
    fi
    blob=$SCRATCH/blob
    reason=$SCRATCH/reason
    for object in "${bundles[@]}"; do
        # The STAGED or COMMITTED bytes, never the working tree's: those are
        # what is about to be published.
        git cat-file blob "$object" >"$blob"
        if ! verdict=$("$ORIGIN_TOOL" "$blob" 2>"$reason"); then
            why=$(<"$reason")
            violations+=("$object — origin is ${verdict:-unreadable}${why:+ ($why)}; outside content/ a bundle must be authored (design rule 15)")
        fi
    done
    origin_note="${#bundles[@]} bundle(s) read for their origin"
fi

if [[ ${#violations[@]} -gt 0 ]]; then
    printf 'quarantine-guard: FAILED — %d tracked path(s) must not be in this repository:\n' "${#violations[@]}" >&2
    printf '  %s\n' "${violations[@]}" >&2
    printf 'quarantine-guard: remove them from the index (git rm --cached <path>) before pushing.\n' >&2
    exit 1
fi

printf 'quarantine-guard: %d tracked paths, none quarantined (%d extensions checked; %s; %s).\n' \
    "${#TRACKED[@]}" "${#EXTENSIONS[@]}" "$origin_note" "$history_note"
