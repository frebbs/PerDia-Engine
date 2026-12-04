#!/usr/bin/env bash
# =============================================================================
# tools/release/package.sh: a game's Linux release, a folder and a tarball
#
#   tools/release/package.sh <game folder> [--out <folder>] [--build <folder>]
#                            [--sdl <prefix>] [--max-glibc <x.y>] [--no-tests]
#
# <game folder> is the example game here (halls) or a
# game in its own repository (a folder with game.cmake and a CMakeLists.txt
# that builds this engine). It is built as Release with this engine, tested,
# and put together as
#
#   <out>/<name>-<version>-linux-x86_64/
#       <name>            the launcher (launcher.sh): checks, runs, explains
#       game/             the program, shaders/, data/, assets/ (cmake --install)
#       lib/libSDL3.so.0  the SDL the program was built with
#       licenses/         the engine's licence and notices, SDL's
#       README.md  VERSION  and the game's PERDIA_GAME_RELEASE_FILES
#   <out>/<name>-<version>-linux-x86_64.tar.gz and .tar.gz.sha256, and .md
#
# README.md (from tools/release/README.md) says what the game is (the game's
# ABOUT.md, beside its game.cmake: a paragraph and its controls), how to run
# it and what each distribution needs; the same text, as <folder>.md, is the
# GitHub Release's notes.
#
# --sdl     where build_sdl.sh installed SDL (default: the system's SDL)
# --max-glibc  fail when the program needs a newer glibc than this (the
#           oldest distribution the release promises to run on)
#
# Checked before packing: the program and SDL need no library outside the
# list ALLOWED below (everything else a computer must have, it loads at run
# time), and the program looks for its libraries in ../lib.
# =============================================================================
set -euo pipefail
engine=$(cd "$(dirname "$0")/../.." && pwd)
die() { echo "package.sh: $*" >&2; exit 1; }

[ $# -ge 1 ] || die "usage: package.sh <game folder> [--out D] [--build D] [--sdl PREFIX] [--max-glibc X.Y] [--no-tests]"
game=$(cd "$1" && pwd) || die "no folder $1"
shift
out=$PWD/release; build=""; sdl=""; max_glibc=""; tests=1
while [ $# -gt 0 ]; do
    case $1 in
        --out)       out=$2; shift 2 ;;
        --build)     build=$2; shift 2 ;;
        --sdl)       sdl=$(cd "$2" && pwd); shift 2 ;;
        --max-glibc) max_glibc=$2; shift 2 ;;
        --no-tests)  tests=0; shift ;;
        *)           die "unknown option $1" ;;
    esac
done
mkdir -p "$out"
out=$(cd "$out" && pwd)

# --- What the game is called -------------------------------------------------
[ -f "$game/game.cmake" ] || die "$game has no game.cmake"
field() { sed -n "s/^set($1[[:space:]]\{1,\}\([^[:space:])]*\).*/\1/p" "$game/game.cmake" | head -1; }
macro() { sed -n "s/^#define $1[[:space:]]\{1,\}\"\([^\"]*\)\".*/\1/p" "$game/game/game_info.h" | head -1; }
id=$(field PERDIA_GAME_ID); exe=$(field PERDIA_GAME_EXE)
name=$(macro GAME_WINDOW_NAME); save_org=$(macro GAME_SAVE_ORG); save_app=$(macro GAME_SAVE_APP)
[ -n "$id" ] && [ -n "$exe" ] && [ -n "$name" ] || die "could not read PERDIA_GAME_ID, PERDIA_GAME_EXE or GAME_WINDOW_NAME"
slug=${exe//_/-}                 # perdia_arena -> perdia-arena
arch=$(uname -m)

# --- Build and test ------------------------------------------------------------
# A game with its own CMakeLists.txt is configured from its folder (it builds
# the engine named by PERDIA_ENGINE_DIR); an example game from the engine's.
if [ -f "$game/CMakeLists.txt" ]; then
    source_dir=$game; args=(-DPERDIA_ENGINE_DIR="$engine")
else
    source_dir=$engine; args=(-DPERDIA_GAMES="$game")
fi
[ -n "$sdl" ] && args+=(-DCMAKE_PREFIX_PATH="$sdl")
build=${build:-$out/build-$id}
# PERDIA_MEDIA=OFF: a release never keeps the scenes and the recorder, even in a reused build folder.
# PERDIA_TESTS=full: a release runs every test, the engine's with the game too.
cmake -S "$source_dir" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DPERDIA_MEDIA=OFF -DPERDIA_TESTS=full "${args[@]}" >/dev/null
cmake --build "$build"
[ "$tests" = 1 ] && ctest --test-dir "$build" --output-on-failure

built=$(find "$build" -type f -name "$exe" -path "*/$id/$exe" | head -1)
header=$(find "$build" -type f -path "*/$id/generated/perdia_version.h" | head -1)
[ -n "$built" ] && [ -n "$header" ] || die "the build has no $id/$exe"
version=$(sed -n 's/^#define PERDIA_GAME_VERSION "\(.*\)"/\1/p' "$header")
engine_version=$(sed -n 's/^#define PERDIA_ENGINE_VERSION  *"\(.*\)"/\1/p' "$header")
folder=$slug-$version-linux-$arch
stage=$out/$folder

# --- Put the folder together -----------------------------------------------------
rm -rf "$stage" "$out/$folder.tar.gz" "$out/$folder.tar.gz.sha256" "$out/$folder.md"
cmake --install "$build" --component "$id" --prefix "$stage" >/dev/null
mkdir -p "$stage/lib" "$stage/licenses/perdia-engine" "$stage/licenses/SDL3"
sdl_lib=$(ldd "$built" | awk '/libSDL3\.so/ { print $3 }')
[ -f "$sdl_lib" ] || die "$exe does not find libSDL3 (ldd)"
sdl_file=$(basename "$(readlink -f "$sdl_lib")")        # libSDL3.so.0.4.20
sdl_version=3.${sdl_file#libSDL3.so.0.}
cp -L "$sdl_lib" "$stage/lib/libSDL3.so.0"
strip --strip-unneeded "$stage/game/$exe" "$stage/lib/libSDL3.so.0"
cp "$engine/LICENSE" "$engine/THIRD-PARTY-NOTICES.md" "$stage/licenses/perdia-engine/"
for l in "$sdl/share/licenses/SDL3/LICENSE.txt" /usr/share/licenses/sdl3/LICENSE /usr/share/doc/libsdl3*/copyright; do
    if [ -n "$l" ] && [ -f "$l" ]; then cp "$l" "$stage/licenses/SDL3/LICENSE.txt"; break; fi
done
[ -f "$stage/licenses/SDL3/LICENSE.txt" ] || die "SDL's licence was not found"

# --- Check what the program needs ------------------------------------------------
# NEEDED entries: the libraries the dynamic loader must find before main().
# Only glibc's own and the bundled SDL may be among them: the rest (Vulkan,
# Wayland, X11, sound) is loaded by SDL at run time, when present.
allowed='^(libSDL3\.so\.0|libc\.so\.6|libm\.so\.6|libpthread\.so\.0|libdl\.so\.2|librt\.so\.1|ld-linux-x86-64\.so\.2)$'
for f in "$stage/game/$exe" "$stage/lib/libSDL3.so.0"; do
    extra=$(readelf -d "$f" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p' | grep -Ev "$allowed" || true)
    [ -z "$extra" ] || die "$(basename "$f") needs libraries a release cannot count on: $extra"
done
# shellcheck disable=SC2016  # ($ORIGIN is the loader's word, not the shell's)
readelf -d "$stage/game/$exe" | grep -q 'R.*PATH.*\$ORIGIN/../lib' || die "$exe does not look in ../lib (RPATH)"
min_glibc=$(objdump -T "$stage/game/$exe" "$stage/lib/libSDL3.so.0" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)
if [ -n "$max_glibc" ] && [ "$(printf '%s\n%s\n' "$min_glibc" "$max_glibc" | sort -V | tail -1)" != "$max_glibc" ]; then
    die "the program needs glibc $min_glibc, newer than the promised $max_glibc: build on an older system"
fi

# --- The launcher, the README, the tarball ------------------------------------------
fill() {   # fill <template> <output>: the @WORDS@ replaced (quoted: taken literally)
    local t
    t=$(<"$1")
    t=${t//@NAME@/"$name"};        t=${t//@VERSION@/"$version"};   t=${t//@ENGINE_VERSION@/"$engine_version"}
    t=${t//@SLUG@/"$slug"};        t=${t//@EXE@/"$exe"};           t=${t//@ID@/"$slug"}
    t=${t//@ARCH@/"$arch"};        t=${t//@MIN_GLIBC@/"$min_glibc"}; t=${t//@SDL_VERSION@/"$sdl_version"}
    t=${t//@SAVE_DIR@/"$save_org/$save_app"}; t=${t//@FOLDER@/"$folder"}; t=${t//@ABOUT@/"$about"}
    printf '%s\n' "$t" > "$2"
}
about="A game made with PerDia Engine."
[ -f "$game/ABOUT.md" ] && about=$(<"$game/ABOUT.md")
fill "$engine/tools/release/launcher.sh" "$stage/$slug"
chmod 755 "$stage/$slug"
fill "$engine/tools/release/README.md" "$stage/README.md"
cp "$stage/README.md" "$out/$folder.md"
printf '%s %s (PerDia Engine %s, SDL %s, glibc %s or newer, %s)\n' "$name" "$version" "$engine_version" "$sdl_version" "$min_glibc" "$arch" > "$stage/VERSION"

# Owner 0 and sorted names: the archive does not carry this computer's user.
tar -C "$out" --owner=0 --group=0 --numeric-owner --sort=name -czf "$out/$folder.tar.gz" "$folder"
(cd "$out" && sha256sum "$folder.tar.gz" > "$folder.tar.gz.sha256")
echo "release: $out/$folder.tar.gz ($(du -h "$out/$folder.tar.gz" | cut -f1); glibc $min_glibc or newer)"
if [ -n "${GITHUB_OUTPUT:-}" ]; then
    { echo "tarball=$out/$folder.tar.gz"; echo "folder=$folder"; echo "version=$version"; } >> "$GITHUB_OUTPUT"
fi
