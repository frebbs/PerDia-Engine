#!/usr/bin/env bash
# =============================================================================
# tools/check.sh: the quiet check of a change (build, then ctest), one summary line
#
#     tools/check.sh <build-dir> [quick|full] [ctest arguments, e.g. -R world]
#
# <build-dir>  an already configured build folder (this script configures nothing).
# quick        (the default) skips the tests with the ctest label "slow": the check
#              while a change is being written. See CMakeLists.txt, "Test tiers".
# full         every test: once, when the change is finished.
# The rest of the arguments go to ctest as they are (-R name, -L label...).
#
# It prints ONLY:
#   - the build's warnings and errors (the first 30 lines);
#   - each failing test's name with its output (the first 25 lines each);
#   - one line:  check: N tests, F failed, build Xs, tests Ys
# Exit code 0 when the build worked and no test failed, else 1.
#
# It works from a game's repository too (the engine's folder is beside it):
#     ../perdia-engine/tools/check.sh build quick
# =============================================================================
set -u
if [ $# -lt 1 ]; then
    echo "usage: $0 <build-dir> [quick|full] [ctest arguments]" >&2
    exit 2
fi
build=$1; shift
tier=quick
if [ $# -gt 0 ] && { [ "$1" = quick ] || [ "$1" = full ]; }; then
    tier=$1; shift
fi
if [ ! -f "$build/CMakeCache.txt" ]; then
    echo "check: $build is not a configured build folder (cmake -S . -B $build -G Ninja ...)" >&2
    exit 2
fi
jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
log=$(mktemp -d)
trap 'rm -rf "$log"' EXIT

now() { date +%s.%N; }

# --- build ---------------------------------------------------------------------
t0=$(now)
cmake --build "$build" >"$log/build.txt" 2>&1
build_rc=$?
t1=$(now)
# A warning or an error line, plus ninja's "FAILED:" line; a failed build with
# none of those still shows the last lines of its output.
grep -E 'warning:|error:|FAILED:|CMake Error|CMake Warning' "$log/build.txt" | head -30
if [ $build_rc -ne 0 ] && ! grep -qE 'error:|FAILED:|CMake Error' "$log/build.txt"; then
    tail -10 "$log/build.txt"
fi

# --- tests ---------------------------------------------------------------------
ctest_args=(-j"$jobs" --output-on-failure)
[ "$tier" = quick ] && ctest_args+=(-LE slow)
t2=$(now)
if [ $build_rc -eq 0 ]; then
    ctest --test-dir "$build" "${ctest_args[@]}" "$@" >"$log/ctest.txt" 2>&1
    ctest_rc=$?
else
    : >"$log/ctest.txt"; ctest_rc=1
fi
t3=$(now)

# A failing test's line ends in ***Failed, ***Timeout, ***Exception... ; its
# output follows, up to the next test line. Keep 25 lines of each.
awk '
    /^ *[0-9]+\/[0-9]+ Test +#[0-9]+:/ { show = ($0 ~ /\*\*\*/); n = 0 }
    show && n < 25 { print; n++ }
' "$log/ctest.txt"

# the line is "100% tests passed out of 104" or "97% tests passed, 3 tests failed out of 104"
total=$(grep -oE 'tests passed.* out of [0-9]+' "$log/ctest.txt" | grep -oE '[0-9]+$' || true)
failed=$(grep -oE '[0-9]+ tests failed out of' "$log/ctest.txt" | grep -oE '^[0-9]+' || true)
failed=${failed:-0}
if [ -z "$total" ]; then
    # "100% tests passed, 0 tests failed out of N" matches above; no line at all
    # means ctest did not run (build failed, no tests matched, a ctest error).
    total=0; failed=0
    [ $ctest_rc -ne 0 ] && { failed=1; [ $build_rc -eq 0 ] && tail -5 "$log/ctest.txt"; }
fi
[ $build_rc -ne 0 ] && failed=$((failed > 0 ? failed : 1))
secs() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", b - a }'; }
echo "check: $total tests, $failed failed, build $(secs "$t0" "$t1")s, tests $(secs "$t2" "$t3")s"
[ $build_rc -eq 0 ] && [ $ctest_rc -eq 0 ] && exit 0
exit 1
