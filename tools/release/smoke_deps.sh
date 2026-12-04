#!/bin/sh
# =============================================================================
# tools/release/smoke_deps.sh: what smoke.sh needs on a clean distribution
#
#   sh tools/release/smoke_deps.sh lavapipe    a virtual X server and Mesa's software Vulkan
#   sh tools/release/smoke_deps.sh none        the X server only: no Vulkan at all
# (smoke.sh starts Xvfb itself; xauth and xvfb-run are not needed.)
#
# Run as root in a container (the GitHub workflow's "try" job). Installs
# only what a desktop always has (X11's client libraries, bash, tar) and the
# virtual X server, so the release is tried as a player's computer would run
# it, with nothing the game itself would have to bring.
# =============================================================================
set -eu
vulkan=${1:-lavapipe}
if command -v apt-get >/dev/null 2>&1; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -q
    packages="bash tar gzip xvfb xauth libx11-6 libxext6 libxcursor1 libxi6 libxrandr2 libxfixes3 libxkbcommon0"
    [ "$vulkan" = none ] || packages="$packages libvulkan1 mesa-vulkan-drivers"
    # shellcheck disable=SC2086  # (the list is split into words on purpose)
    apt-get install -y -q --no-install-recommends $packages
elif command -v dnf >/dev/null 2>&1; then
    packages="bash tar gzip gawk util-linux xorg-x11-server-Xvfb xorg-x11-xauth libX11 libXext libXcursor libXi libXrandr libXfixes libxkbcommon"
    [ "$vulkan" = none ] || packages="$packages vulkan-loader mesa-vulkan-drivers"
    # shellcheck disable=SC2086
    dnf install -y -q $packages
elif command -v pacman >/dev/null 2>&1; then
    packages="bash tar gzip gawk xorg-server-xvfb xorg-xauth libx11 libxext libxcursor libxi libxrandr libxfixes libxkbcommon"
    [ "$vulkan" = none ] || packages="$packages vulkan-icd-loader vulkan-swrast"
    # shellcheck disable=SC2086
    pacman -Syu --noconfirm --needed $packages
else
    echo "smoke_deps.sh: no apt-get, dnf or pacman here" >&2
    exit 1
fi
