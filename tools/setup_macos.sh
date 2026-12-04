#!/usr/bin/env bash
# =============================================================================
# tools/setup_macos.sh: builds what PerDia Engine needs on macOS, without sudo
#
# macOS has no Vulkan, so SDL_GPU draws through Metal there. The engine's
# shaders are written in GLSL, compiled to SPIR-V, and on macOS also
# translated to Metal Shading Language (MSL) by shadercross (CMakeLists.txt,
# perdia_add_shader); render/shader.c loads the .msl when the GPU takes MSL.
#
# This script puts everything in ONE folder, by default ~/.local/perdia-deps
# (or the first argument), touching nothing else on the machine:
#   CMake       Kitware's prebuilt universal build (Homebrew no longer ships
#               binaries for older macOS, and needs sudo to repair)
#   Ninja       the official binary, when there is none on the PATH
#   SDL3        built from source (release tag below)
#   glslang     glslangValidator, GLSL to SPIR-V (no optimiser needed)
#   shadercross SDL_shadercross's command-line tool, SPIR-V to MSL
# Each step is skipped when its result is already there; delete the folder
# to start again, or to remove it all. Versions are pinned so that every Mac
# builds the same thing. Needs: the Xcode Command Line Tools
# (xcode-select --install), git, curl and Python 3.
#
# Usage:
#   tools/setup_macos.sh [<prefix>]
# then build as the script prints at the end (docs/BUILDING_ON_MACOS.md).
# =============================================================================
set -euo pipefail

PREFIX="${1:-$HOME/.local/perdia-deps}"
CMAKE_VERSION=3.31.6
NINJA_VERSION=1.12.1
SDL_TAG=release-3.4.20
GLSLANG_TAG=16.6.0
SHADERCROSS_COMMIT=1ff05bec573988a98ef9e0260b4da44f512b8367

SRC="$PREFIX/src"
LOGS="$PREFIX/logs"
mkdir -p "$PREFIX/bin" "$SRC" "$LOGS"

say()  { printf '\n==> %s\n' "$*"; }
fail() { printf 'setup_macos: %s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || fail "this script is for macOS"
xcode-select -p >/dev/null 2>&1 || fail "no Xcode Command Line Tools: run 'xcode-select --install' first"
for tool in git curl python3 clang; do
    command -v "$tool" >/dev/null || fail "'$tool' not found"
done

# run <log name> <command...>: runs a long step with its output in a log,
# and shows the log's end if it fails.
run() {
    local log="$LOGS/$1.log"; shift
    if ! "$@" >"$log" 2>&1; then
        tail -30 "$log" >&2
        fail "failed, the whole log is $log"
    fi
}

# --- CMake --------------------------------------------------------------------
CMAKE_DIR="$SRC/cmake-$CMAKE_VERSION-macos-universal"
CMAKE="$CMAKE_DIR/CMake.app/Contents/bin/cmake"
if [ ! -x "$CMAKE" ]; then
    say "CMake $CMAKE_VERSION"
    curl -fL --progress-bar -o "$SRC/cmake.tar.gz" \
        "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VERSION/cmake-$CMAKE_VERSION-macos-universal.tar.gz"
    tar -xzf "$SRC/cmake.tar.gz" -C "$SRC"
    rm "$SRC/cmake.tar.gz"
fi
ln -sf "$CMAKE" "$PREFIX/bin/cmake"
ln -sf "$CMAKE_DIR/CMake.app/Contents/bin/ctest" "$PREFIX/bin/ctest"
export PATH="$PREFIX/bin:$PATH"

# --- Ninja --------------------------------------------------------------------
if ! command -v ninja >/dev/null; then
    say "Ninja $NINJA_VERSION"
    curl -fL --progress-bar -o "$SRC/ninja-mac.zip" \
        "https://github.com/ninja-build/ninja/releases/download/v$NINJA_VERSION/ninja-mac.zip"
    (cd "$PREFIX/bin" && unzip -oq "$SRC/ninja-mac.zip")
    rm "$SRC/ninja-mac.zip"
fi

# clone <dir> <url> <tag or commit>: a shallow copy of one version.
# "Done" is a file written AFTER the checkout, <dir>.cloned, holding the
# version: the folder's .git alone proves nothing, since git init makes it
# before anything is fetched, and a fetch that failed (no network) would then
# look finished on the next run, which would go on to build an empty folder.
# Anything else there (a half-made copy, or another version's) is removed and
# fetched again.
clone() {
    local dir="$SRC/$1" marker="$SRC/$1.cloned"
    if [ -d "$dir/.git" ] && [ "$(cat "$marker" 2>/dev/null)" = "$3" ]; then
        return 0
    fi
    rm -rf "$dir" "$marker"
    git init -q "$dir"
    git -C "$dir" remote add origin "$2"
    git -C "$dir" fetch -q --depth 1 origin "$3"
    git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD
    printf '%s\n' "$3" > "$marker"
}

# cmake_install <name> <source dir> [options...]: configure, build, install.
cmake_install() {
    local name="$1" dir="$2"; shift 2
    run "$name-configure" cmake -S "$dir" -B "$dir/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_PREFIX_PATH="$PREFIX" "$@"
    run "$name-build" cmake --build "$dir/build"
}

# --- SDL3 ---------------------------------------------------------------------
if [ ! -f "$PREFIX/lib/cmake/SDL3/SDL3Config.cmake" ]; then
    say "SDL3 ($SDL_TAG): a few minutes"
    clone SDL https://github.com/libsdl-org/SDL.git "$SDL_TAG"
    cmake_install sdl "$SRC/SDL" -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
    run sdl-install cmake --install "$SRC/SDL/build"
fi

# --- glslang ------------------------------------------------------------------
if [ ! -x "$PREFIX/bin/glslangValidator" ]; then
    say "glslang $GLSLANG_TAG"
    clone glslang https://github.com/KhronosGroup/glslang.git "$GLSLANG_TAG"
    cmake_install glslang "$SRC/glslang" -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF -DGLSLANG_ENABLE_INSTALL=ON
    run glslang-install cmake --install "$SRC/glslang/build"
fi

# --- SDL_shadercross ----------------------------------------------------------
# Built with its own copies of SPIRV-Cross, SPIRV-Headers and SPIRV-Tools, and
# without DirectXShaderCompiler (HLSL is not needed and that submodule is
# huge). Its CMake only checks that DXC's folder has a CMakeLists.txt, even
# with SDLSHADERCROSS_DXC=OFF, so an empty one stands in.
if [ ! -x "$PREFIX/bin/shadercross" ]; then
    say "SDL_shadercross: a few minutes"
    clone shadercross https://github.com/libsdl-org/SDL_shadercross.git "$SHADERCROSS_COMMIT"
    run shadercross-submodules git -C "$SRC/shadercross" -c advice.detachedHead=false submodule update \
        --init --depth 1 external/SPIRV-Cross external/SPIRV-Headers external/SPIRV-Tools
    mkdir -p "$SRC/shadercross/external/DirectXShaderCompiler"
    touch "$SRC/shadercross/external/DirectXShaderCompiler/CMakeLists.txt"
    cmake_install shadercross "$SRC/shadercross" -DSDLSHADERCROSS_VENDORED=ON -DSDLSHADERCROSS_DXC=OFF \
        -DSDLSHADERCROSS_SPIRVCROSS_SHARED=OFF -DSDLSHADERCROSS_SHARED=OFF -DSDLSHADERCROSS_STATIC=ON \
        -DSDLSHADERCROSS_INSTALL=OFF
    cp "$SRC/shadercross/build/shadercross" "$PREFIX/bin/"
fi

# A quick proof that the chain works: one shader, GLSL to SPIR-V to MSL.
here="$(cd "$(dirname "$0")/.." && pwd)"
probe="$(mktemp -d)"
glslangValidator -V "$here/assets/shaders/shape.frag" -o "$probe/shape.frag.spv" >/dev/null 2>&1 \
    || fail "glslangValidator could not compile a shader"
shadercross "$probe/shape.frag.spv" -s SPIRV -d MSL -t fragment -o "$probe/shape.frag.msl" >/dev/null 2>&1 \
    || fail "shadercross could not translate a shader"
rm -rf "$probe"

cat <<EOF

Done: everything is in $PREFIX
Build PerDia Engine (from its folder) with:

  export PATH="$PREFIX/bin:\$PATH"
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_DEPS_DIR="$PREFIX"
  cmake --build build
  ctest --test-dir build -j \$(sysctl -n hw.ncpu)
  ./build/halls/perdia_halls

(-DPERDIA_DEPS_DIR is the default, ~/.local/perdia-deps, unless another folder was given.)
In CLion: open the folder and build (Tools > CMake > Reset Cache and Reload Project
if it was opened before this script ran).
EOF
