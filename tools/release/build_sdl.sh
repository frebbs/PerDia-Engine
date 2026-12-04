#!/usr/bin/env bash
# =============================================================================
# tools/release/build_sdl.sh: builds SDL 3 for a release, from its source
#
#   tools/release/build_sdl.sh <prefix> [<work folder>]
#
# A release carries its own libSDL3.so.0 (many distributions have no SDL 3
# yet). This clones SDL at the version in sdl_version.txt, builds it as a
# shared library and installs it into <prefix> (lib/, include/,
# lib/cmake/SDL3/), where package.sh --sdl <prefix> finds it.
#
# The display, sound and input systems (Wayland, X11, PipeWire, PulseAudio,
# ALSA, libdecor, udev) are LOADED AT RUN TIME (dlopen) by SDL, so the library
# runs on a computer that has only some of them. Each is built only when its
# development files are installed here: the check at the end stops the build
# when one of those that matter is missing. The GitHub workflow installs them
# (.github/workflows/linux-release.yml).
# =============================================================================
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
version=$(tr -d '[:space:]' < "$here/sdl_version.txt")
prefix=${1:?usage: build_sdl.sh <prefix> [<work folder>]}
work=${2:-$(mktemp -d)}
mkdir -p "$prefix"
prefix=$(cd "$prefix" && pwd)

if [ ! -d "$work/SDL" ]; then
    git clone --quiet --depth 1 --branch "release-$version" https://github.com/libsdl-org/SDL.git "$work/SDL"
fi
cmake -S "$work/SDL" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
      -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
      -DSDL_DEPS_SHARED=ON >"$work/configure.log"
cmake --build "$work/build"
cmake --install "$work/build" >/dev/null

# What must be in a release's SDL: a window on Wayland and on X11, sound
# through PipeWire, PulseAudio or ALSA, the Vulkan GPU backend, and window
# borders on Wayland desktops that leave them to the program (libdecor: GNOME).
config=$(find "$work/build" -name SDL_build_config.h | head -1)
missing=""
for want in SDL_VIDEO_DRIVER_WAYLAND SDL_VIDEO_DRIVER_X11 SDL_AUDIO_DRIVER_PIPEWIRE SDL_AUDIO_DRIVER_PULSEAUDIO \
            SDL_AUDIO_DRIVER_ALSA SDL_VIDEO_VULKAN SDL_GPU_VULKAN SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC_LIBDECOR; do
    grep -Eq "^#define $want( |$)" "$config" || missing="$missing $want"
done
if [ -n "$missing" ]; then
    echo "build_sdl.sh: SDL $version was built without:$missing" >&2
    echo "  (install the development packages for them and build again; see $work/configure.log)" >&2
    exit 1
fi
echo "SDL $version in $prefix"
