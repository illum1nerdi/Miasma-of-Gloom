#!/usr/bin/env bash
# What the Android build takes from elsewhere, into out/android/deps:
#   vkd3d  the release the Linux build uses (tools/linux/release.sh), with what its own build would generate first: the
#          HLSL and preprocessor parsers (bison, flex) and the version header; android/cmake/vkd3d.cmake compiles it
#   SDL    SDL3 at the tag the SDK builds (cmake/XbeRecomp.cmake): its Android activity's Java for Gradle, its C for
#          android/CMakeLists.txt
# Runs where bison and flex do: Linux, or WSL on Windows (sudo apt install bison flex git curl).
#
#   tools/android/deps.sh
set -euo pipefail

REPO=$(cd "$(dirname "$0")/../.." && pwd)
VKD3D=$(grep -m1 -oP '^VKD3D=\K[0-9.]+' "$REPO/tools/linux/release.sh")
SDL_TAG=release-3.4.16
DEPS=$REPO/out/android/deps
for tool in bison flex curl git; do command -v $tool > /dev/null || { echo "needs $tool (sudo apt install $tool)"; exit 1; }; done
mkdir -p "$DEPS"
cd "$DEPS"

SRC=$DEPS/vkd3d
[ -f vkd3d-$VKD3D.tar.xz ] || curl -fsSLO https://dl.winehq.org/vkd3d/source/vkd3d-$VKD3D.tar.xz
if [ ! -f "$SRC/.version" ] || [ "$(cat "$SRC/.version")" != "$VKD3D" ]; then
    rm -rf "$SRC" && mkdir -p "$SRC"
    tar xf vkd3d-$VKD3D.tar.xz -C "$SRC" --strip-components=1
    # as its Makefile makes them
    S=$SRC/libs/vkd3d-shader
    flex -o "$S/preproc.yy.c" "$S/preproc.l"
    bison -d -o "$S/preproc.tab.c" "$S/preproc.y"
    flex -o "$S/hlsl.yy.c" "$S/hlsl.l"
    bison -d -o "$S/hlsl.tab.c" "$S/hlsl.y"
    printf '#define VKD3D_VCS_ID ""\n' > "$SRC/include/private/vkd3d_version.h"
    echo "$VKD3D" > "$SRC/.version"
fi
echo "vkd3d $VKD3D ready in $SRC"

if [ "$(git -C SDL describe --tags 2>/dev/null)" != "$SDL_TAG" ]; then
    rm -rf SDL
    git -c advice.detachedHead=false clone -q --depth 1 --branch $SDL_TAG https://github.com/libsdl-org/SDL.git SDL
fi
echo "SDL $SDL_TAG ready in $DEPS/SDL"
