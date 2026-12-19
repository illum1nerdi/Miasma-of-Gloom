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
# draw parameters are part of Vulkan 1.1, and some Android drivers no longer list the extension they came from (the
# emulator's, for one), which vkd3d asks every device for: enabled where it is listed, not required
V=$SRC/libs/vkd3d
if ! grep -q 'bool KHR_shader_draw_parameters;' "$V/vkd3d_private.h"; then
    sed -i 's/^    bool KHR_shader_float_controls;/    bool KHR_shader_draw_parameters;\n&/' "$V/vkd3d_private.h"
    sed -i -e '/^    VK_KHR_SHADER_DRAW_PARAMETERS_EXTENSION_NAME,/d' \
        -e 's/^    VK_EXTENSION(KHR_SHADER_FLOAT_CONTROLS,/    VK_EXTENSION(KHR_SHADER_DRAW_PARAMETERS, KHR_shader_draw_parameters),\n&/' "$V/device.c"
fi
# Qualcomm's driver writes over memory it has freed in vkCmdPushDescriptorSetKHR (Adreno 740, Vulkan 1.3.128: the
# game's render targets and then its sound were damaged, and it crashed as it started): descriptor sets there instead
if ! grep -q 'vendorID == 0x5143' "$V/device.c"; then
    sed -i 's/^    if (device->use_vk_heaps && device->vk_info.KHR_push_descriptor)/    if (physical_device_info->properties2.properties.vendorID == 0x5143)\n        device->vk_info.KHR_push_descriptor = VK_FALSE;\n\n&/' "$V/device.c"
    grep -q 'vendorID == 0x5143' "$V/device.c" || { echo "vkd3d's device.c is not as expected"; exit 1; }
fi
echo "vkd3d $VKD3D ready in $SRC"

if [ "$(git -C SDL describe --tags 2>/dev/null)" != "$SDL_TAG" ]; then
    rm -rf SDL
    git -c advice.detachedHead=false clone -q --depth 1 --branch $SDL_TAG https://github.com/libsdl-org/SDL.git SDL
fi
echo "SDL $SDL_TAG ready in $DEPS/SDL"
