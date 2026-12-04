#!/usr/bin/env bash
# =============================================================================
# tools/check_games.sh: the engine's gate, in one build
#
# Decided 2026-11-30: the compatibility surface is the STARTER, not every
# game (one starter since 2026-12-01). An engine change is done when, in one
# build folder:
#   - the engine's own tests and the example games here build and pass;
#   - the starter builds and passes as it is, AND as a game GENERATED from it
#     by tools/new_game.py (what a new game gets).
# A game outside this repository is not part of the gate: it is allowed to
# lag and is fixed when it is next worked on. PERDIA_CHECK_GAMES adds one or
# more by hand, and a game with a replay tool then has its fingerprints
# compared (for a pure refactor).
# One build folder holds the engine built once for each game (PERDIA_GAMES
# takes absolute folders), so one ctest run gives one number. Threads:
# PERDIA_CHECK_JOBS (default 12), for the build and for ctest.
#
#     tools/check_games.sh <build> [<before>]
#
# <build>   a build folder to use (made if missing; Debug with
#           -DPERDIA_SANITIZE=ON, so ASan + UBSan on every system: the engine's
#           own default leaves them off on macOS).
# <before>  optional: the <build> folder of an earlier run (on the old code).
#           The replay fingerprints of the two runs are compared: every game
#           with a fingerprint in EITHER folder must have one in both, the two
#           must be the same, and at least one pair must have been compared.
#           Anything else fails the script (after all of them were looked
#           at). Without <before> they are only written.
#
# Games outside this repository, by absolute folder:
#     PERDIA_CHECK_GAMES="/path/a;/path/b" tools/check_games.sh <build>
# A folder named there without a game.cmake is an error. Fingerprints land in <build>/fingerprints/<id>.txt, one file a game that
# has a replay tool (game.cmake: PERDIA_GAME_TOOLS replay).
# =============================================================================
set -euo pipefail

if [[ $# -lt 1 ]]; then
    sed -n '/^#     tools/p' "$0" >&2
    exit 2
fi
engine=$(cd "$(dirname "$0")/.." && pwd)
build=$1
before=${2:-}
# Said before the long build, not after it: a <before> with nothing to compare.
if [[ -n "$before" && ! -d "$before/fingerprints" ]]; then
    echo "check_games: $before has no fingerprints folder: nothing to compare with" >&2
    exit 1
fi
if [[ -n "$before" && -d "$build" && "$(cd "$before" && pwd)" == "$(cd "$build" && pwd)" ]]; then
    echo "check_games: <before> and <build> are the same folder: the old fingerprints would be written over" >&2
    exit 1
fi

outside=${PERDIA_CHECK_GAMES:-}
jobs=${PERDIA_CHECK_JOBS:-12}
# Every game folder of this repository (the default of PERDIA_GAMES in
# CMakeLists.txt builds only two): a folder added to or taken from the
# repository is changed here too.
games="halls;labs;starter"
IFS=';' read -r -a folders <<< "$outside"
for folder in "${folders[@]}"; do
    [[ -n "$folder" ]] || continue
    [[ -f "$folder/game.cmake" ]] || { echo "check_games: no game at $folder (no game.cmake)" >&2; exit 1; }
    games="$games;$(cd "$folder" && pwd)"
done

# The starter as a new game made from it: generated afresh into the build
# folder (new_game.py never overwrites, so the old copy goes first).
mkdir -p "$build/generated"
made="$build/generated/gate_game"
rm -rf "$made"
python3 "$engine/tools/new_game.py" "Gate Game" --dir "$made" --engine "$engine" --no-git > /dev/null
games="$games;$made"

# PERDIA_SANITIZE=ON is said outright: its default is OFF on macOS (CMakeLists.txt),
# and a gate without the sanitizers would not be the gate described above.
cmake -S "$engine" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_SANITIZE=ON -DPERDIA_TESTS=full "-DPERDIA_GAMES=$games" > /dev/null
cmake --build "$build" -j "$jobs"
# The replay tools are built on request only (CMakeLists.txt): ask for each.
replays=$(cmake --build "$build" --target help | sed -n 's/^\(perdia_[a-z0-9_]*_replay\):.*/\1/p')
for target in $replays; do cmake --build "$build" -j "$jobs" --target "$target"; done
ctest --test-dir "$build" -j "$jobs" --output-on-failure

# The replay fingerprints. Each tool runs in its game's own build folder, where
# its data files were copied. The folder is emptied first: a file left by an
# earlier run in this build folder (of a game since removed) is not this run's.
rm -rf "$build/fingerprints"
mkdir -p "$build/fingerprints"
for tool in "$build"/*/perdia_*_replay; do
    [[ -e "$tool" ]] || continue
    id=$(basename "$(dirname "$tool")")
    (cd "$(dirname "$tool")" && "./$(basename "$tool")") > "$build/fingerprints/$id.txt"
    echo "check_games: $id: $(wc -l < "$build/fingerprints/$id.txt") replay lines"
done
[[ -n "$before" ]] || exit 0

# The comparison, over the UNION of the two folders: looking only at this
# run's files would miss a game whose replay tool was renamed or is no longer
# built (its old fingerprint has nothing beside it), and would pass with
# nothing compared at all.
ids=$( { ls "$before/fingerprints"; ls "$build/fingerprints"; } | sed -n 's/\.txt$//p' | sort -u)
status=0
compared=0
for id in $ids; do
    old="$before/fingerprints/$id.txt"
    new="$build/fingerprints/$id.txt"
    if [[ ! -f "$new" ]]; then
        echo "check_games: $id has a fingerprint in $before but none in $build (its replay tool was not built or not found)" >&2
        status=1
    elif [[ ! -f "$old" ]]; then
        echo "check_games: $id has a fingerprint in $build but none in $before" >&2
        status=1
    else
        compared=$((compared + 1))
        if ! diff -u "$old" "$new"; then
            echo "check_games: $id plays differently from $before" >&2
            status=1
        fi
    fi
done
if [[ $compared -eq 0 ]]; then
    echo "check_games: no fingerprint was compared with $before: no game in both runs has a replay tool" >&2
    status=1
fi
echo "check_games: $compared fingerprint(s) compared with $before"
exit $status
