#!/usr/bin/env bash
# =============================================================================
# tools/release/smoke.sh: does a release tarball run on this computer?
#
#   tools/release/smoke.sh <tarball> [<exit code> [<text>]]
#
# Unpacks the tarball into a new temporary folder and runs its launcher with
# --check (60 frames). With no display it starts Xvfb (a virtual X server)
# itself, so it runs in a container with Mesa's software Vulkan (lavapipe)
# too. (Not through xvfb-run: that script's own clean-up can fail after the
# game has quit and replace the game's exit code with its own.) It
# passes when the exit code is <exit code> (default 0) and, when <text> is
# given, the output contains it: "13 Vulkan" checks that a computer without
# Vulkan is told so (core/startup.h).
# =============================================================================
set -euo pipefail
tarball=$(readlink -f "${1:?usage: smoke.sh <tarball> [<exit code> [<text>]]}")
expect=${2:-0}
text=${3:-}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
tar -xzf "$tarball" -C "$dir"
top=$(find "$dir" -mindepth 1 -maxdepth 1 -type d | head -1)
launcher=$(find "$top" -mindepth 1 -maxdepth 1 -type f -perm -u+x | head -1)
[ -n "$launcher" ] || { echo "smoke.sh: no launcher in $tarball" >&2; exit 1; }

export PERDIA_NO_DIALOG=1 SDL_AUDIO_DRIVER=${SDL_AUDIO_DRIVER:-dummy} HOME=$dir/home
if [ -z "${WAYLAND_DISPLAY:-}${DISPLAY:-}" ] && command -v Xvfb >/dev/null; then
    # -displayfd: Xvfb picks a free display number and writes it to fd 3
    # (here a file) once it is ready for clients.
    Xvfb -displayfd 3 -screen 0 1280x720x24 -nolisten tcp 3>"$dir/display" >/dev/null 2>&1 &
    xvfb=$!
    trap 'kill "$xvfb" 2>/dev/null; rm -rf "$dir"' EXIT
    for _ in $(seq 50); do [ -s "$dir/display" ] && break; sleep 0.2; done
    [ -s "$dir/display" ] || { echo "smoke.sh: Xvfb did not start" >&2; exit 1; }
    DISPLAY=":$(tr -d '[:space:]' < "$dir/display")"
    export DISPLAY
fi
set +e
output=$("$launcher" --check 60 2>&1)
code=$?
set -e
printf '%s\n' "$output" | tail -n 40
echo "smoke.sh: exit code $code (expected $expect)"
[ "$code" = "$expect" ] || exit 1
if [ -n "$text" ] && ! grep -qF -- "$text" <<<"$output"; then
    echo "smoke.sh: the output does not say \"$text\"" >&2
    exit 1
fi
echo "smoke.sh: passed"
