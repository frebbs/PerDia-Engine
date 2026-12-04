#!/bin/sh
# =============================================================================
# @NAME@ @VERSION@ for Linux: start the game with this file.
#
#   ./@SLUG@              play
#   ./@SLUG@ --check      test that this computer runs it (draws 120 frames
#                         and quits; exit code 0 means it does)
#   ./@SLUG@ --version    print the version
#
# This script checks the computer for what the game needs, starts it
# (game/@EXE@, with the SDL library in lib/) and, when it does not run, says
# why and what to try: on the terminal, or in a dialog when it was started
# from a file manager. Each run's log is kept in
# ${XDG_STATE_HOME:-~/.local/state}/@ID@/last-run.log.
#
# Written from PerDia Engine's tools/release/launcher.sh by package.sh. Plain
# POSIX sh, so it runs with dash (Debian, Ubuntu) as well as bash.
# =============================================================================
GAME_NAME='@NAME@'
MIN_GLIBC='@MIN_GLIBC@'
BUILT_FOR='@ARCH@'

# The folder of this script, also when it is started through a link to it.
self=$0
if resolved=$(readlink -f -- "$0" 2>/dev/null); then self=$resolved; fi
HERE=$(CDPATH='' cd -- "$(dirname -- "$self")" && pwd)
EXE="$HERE/game/@EXE@"

checking=0
for arg in "$@"; do [ "$arg" = --check ] && checking=1; done

# The log: in the state folder, else in /tmp, else nowhere.
state="${XDG_STATE_HOME:-$HOME/.local/state}/@ID@"
LOG="$state/last-run.log"
if ! { mkdir -p "$state" && : >"$LOG"; } 2>/dev/null; then
    LOG="${TMPDIR:-/tmp}/@ID@-last-run.log"
    : >"$LOG" 2>/dev/null || LOG=/dev/null
fi

# tell <text>: on the terminal and in the log; in a dialog when there is no
# terminal to read it on (and not in a --check run, which must not wait).
tell() {
    printf '%s\n' "$1" >&2
    printf '%s\n' "$1" >>"$LOG" 2>/dev/null
    if [ -t 2 ] || [ "$checking" = 1 ] || [ -n "${PERDIA_NO_DIALOG:-}" ]; then return; fi
    title="$GAME_NAME could not start"
    if command -v kdialog >/dev/null 2>&1; then kdialog --title "$title" --error "$1"
    elif command -v zenity >/dev/null 2>&1; then zenity --error --no-markup --title="$title" --text="$1"
    elif command -v notify-send >/dev/null 2>&1; then notify-send -u critical "$title" "$1"
    elif command -v xmessage >/dev/null 2>&1; then xmessage -center "$1"
    fi
}
# fail <text> [exit code]: tells and stops.
fail() { tell "$GAME_NAME could not start. $1"; exit "${2:-1}"; }

# older <a> <b>: true when version a is older than version b (2.31 < 2.35).
older() {
    awk -v a="$1" -v b="$2" 'BEGIN { n = split(a, x, "."); m = split(b, y, "."); k = n > m ? n : m
        for (i = 1; i <= k; i++) { if (x[i] + 0 < y[i] + 0) exit 0; if (x[i] + 0 > y[i] + 0) exit 1 }
        exit 1 }'
}

# --- The computer, for the log -------------------------------------------------
{
    echo "$GAME_NAME @VERSION@ (PerDia Engine @ENGINE_VERSION@, SDL @SDL_VERSION@): $(date 2>/dev/null)"
    echo "system: $(uname -srm 2>/dev/null)"
    [ -r /etc/os-release ] && sed -n 's/^PRETTY_NAME=/distribution: /p' /etc/os-release
    echo "session: ${XDG_SESSION_TYPE:-?} (WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-} DISPLAY=${DISPLAY:-})"
} >>"$LOG" 2>/dev/null

# --- What the game cannot check itself (it would not even load) -------------------
machine=$(uname -m)
[ "$machine" = "$BUILT_FOR" ] || fail "It is built for $BUILT_FOR (a 64-bit Intel or AMD PC); this computer is $machine.
What to try: play it on a 64-bit Intel or AMD PC."

glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null | awk '{ print $2 }')
[ -n "$glibc" ] || fail "It needs the GNU C library (glibc), and this system does not seem to have it (Alpine and other musl systems).
What to try: a glibc distribution (Ubuntu, Debian, Fedora, Arch, openSUSE, Mint...), or one in a container (distrobox)."
if older "$glibc" "$MIN_GLIBC"; then
    fail "It needs glibc $MIN_GLIBC or newer; this system has $glibc.
What to try: a newer distribution (Ubuntu 22.04, Debian 12, Fedora 36 or newer)."
fi

for f in "$EXE" "$HERE/lib/libSDL3.so.0" "$HERE/game/shaders"; do
    [ -e "$f" ] || fail "A file of the download is missing: ${f#"$HERE"/}.
What to try: extract the whole download again, and start the game from that folder." 15
done

# Vulkan: only noted here. The game finds out for sure, and says so plainly.
loader=none
for d in /usr/lib/x86_64-linux-gnu /lib/x86_64-linux-gnu /usr/lib64 /usr/lib /usr/local/lib; do
    if [ -e "$d/libvulkan.so.1" ]; then loader="$d/libvulkan.so.1"; break; fi
done
{
    echo "vulkan loader: $loader"
    drivers=""
    for f in /usr/share/vulkan/icd.d/*.json /etc/vulkan/icd.d/*.json /usr/local/share/vulkan/icd.d/*.json; do
        [ -e "$f" ] && drivers="$drivers ${f##*/}"
    done
    echo "vulkan drivers:${drivers:- none}"
    echo "--- the game's log ---"
} >>"$LOG" 2>/dev/null

# --- Run ----------------------------------------------------------------------
# The game names this file in its own messages. Its output is shown (on the
# terminal, or to whatever started it) AND kept (tee); the exit code is
# passed out through a file, because a pipeline's code is tee's.
export PERDIA_LOG_FILE="$LOG"
status=$(mktemp 2>/dev/null) || status="$LOG.status"
{ "$EXE" "$@" 2>&1; echo $? >"$status"; } | tee -a "$LOG"
code=$(cat "$status" 2>/dev/null)
rm -f "$status"
code=${code:-1}

case $code in
    0|2) ;;                         # played, or the help was printed
    1[0-6]) ;;                      # the game said why itself (core/startup.h)
    126) fail "The system refused to run game/@EXE@. The folder may be on a drive that does not allow programs
(some USB sticks, /tmp), or its files lost their 'executable' mark.
What to try: move the folder into your home folder, or run: chmod +x '$EXE'" 126 ;;
    127) lib=$(grep -o 'error while loading shared libraries: [^:]*' "$LOG" 2>/dev/null | head -1 | sed 's/.*: //')
         fail "A library it needs could not be loaded${lib:+: $lib}.
What to try: install the package that has it; the full log: $LOG" 127 ;;
    *)  if [ "$code" -gt 128 ]; then
            tell "$GAME_NAME stopped unexpectedly (signal $((code - 128))).
What to try: start it again; if it happens again, please report it with the log: $LOG"
        else
            tell "$GAME_NAME stopped with exit code $code. The full log: $LOG"
        fi ;;
esac
exit "$code"
