#!/usr/bin/env bash
# The recompiled game code for Android: generated/<image>'s C++ compiled for ARM64 with the Android NDK's clang and
# linked into lib<exe>_code.so, as cmake/XbeRecomp.cmake builds it for Linux (no C runtime of its own, the runtime's
# names left for the app's library to give it as it is loaded). Unlike on a PC, a phone cannot build this on its first
# start: it is built here, on the PC, from the player's own copy (build.bat's generated/ first), and goes into the APK
# made on this PC. Neither the generated code nor the library may be shared: they are the game's own code.
#
#   tools/android/game_code.sh [-g generated/game] [-o out/android/game] [-n Castlevania] [-a 30]
#
# Runs in Git Bash on Windows or in bash on Linux. The NDK: $ANDROID_NDK_HOME, else the newest under $ANDROID_HOME/ndk
# or Android Studio's default SDK folder.
set -euo pipefail

REPO=$(cd "$(dirname "$0")/../.." && pwd)
SDK=${XBE_SDK:-$REPO/../XboxXBE-Recomp}
GEN=$REPO/generated/game
OUT=$REPO/out/android/game
EXE=Castlevania
API=30  # Android 11: memfd_create's wrapper, and most phones in use
while getopts "g:o:n:a:" o; do
    case $o in
        g) GEN=$OPTARG ;; o) OUT=$OPTARG ;; n) EXE=$OPTARG ;; a) API=$OPTARG ;;
        *) sed -n 7,10p "$0"; exit 2 ;;
    esac
done
[ -f "$GEN/x86_func_mapping.cpp" ] || { echo "no generated code in $GEN: run build.bat first"; exit 1; }
[ -f "$SDK/runtime/cpu/x86_ops.h" ] || { echo "no SDK at $SDK (set XBE_SDK)"; exit 1; }

# the NDK's clang for this machine
ndk=${ANDROID_NDK_HOME:-}
if [ -z "$ndk" ]; then
    for sdk in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "${LOCALAPPDATA:-}/Android/Sdk" "$HOME/Android/Sdk"; do
        [ -n "$sdk" ] && [ -d "$sdk/ndk" ] && ndk=$(ls -d "$sdk"/ndk/*/ | sort -V | tail -1) && break
    done
fi
[ -n "$ndk" ] && [ -d "$ndk" ] || { echo "no Android NDK found: set ANDROID_NDK_HOME"; exit 1; }
bin=$(ls -d "$ndk"/toolchains/llvm/prebuilt/*/bin | head -1)
CXX=$bin/clang++
[ -x "$CXX" ] || CXX=$bin/clang++.exe

# as cmake/XbeRecomp.cmake compiles the library, for ARMv8.2: its LSE atomics take the game's lock prefixed
# instructions inline, where plain ARMv8 would call out to helpers this library has no runtime for
FLAGS=(--target=aarch64-linux-android$API -march=armv8.2-a -std=c++20 -O2 -fPIC -fno-strict-aliasing -DNDEBUG
       -DX86_GAME_CODE -nostdinc -nostdinc++ -w -I"$SDK/runtime" -I"$GEN" -isystem "$SDK/runtime/cpu/freestanding")
mkdir -p "$OUT/obj"
echo "compiling $(ls "$GEN"/x86_recomp.*.cpp | wc -l) partitions of $GEN with $("$CXX" --version | head -1)"
export CXX OUT
export FLAGS_STR="${FLAGS[*]}"
# an object is built again only when its partition is newer
ls "$GEN"/x86_recomp.*.cpp "$GEN"/x86_func_mapping.cpp | xargs -P "$(nproc 2>/dev/null || echo 8)" -I{} sh -c '
    o="$OUT/obj/$(basename {} .cpp).o"; [ "$o" -nt {} ] && exit 0
    "$CXX" $FLAGS_STR -c {} -o "$o.tmp" && mv "$o.tmp" "$o" || { echo "failed: {}"; exit 255; }'

# 16 KB pages: Android 15's devices may use them, and Google Play asks for it
LIB=$OUT/lib${EXE}_code.so
"$CXX" --target=aarch64-linux-android$API -shared -nostdlib -fuse-ld=lld -Wl,-z,max-page-size=16384 \
    -Wl,--build-id=sha1 -Wl,-soname,"lib${EXE}_code.so" "$OUT"/obj/*.o -o "$LIB"
echo "linked $LIB ($(du -h "$LIB" | cut -f1))"

# what it asks of the app: the runtime's x86_* services, the C++ catch support and a few C functions; an
# __aarch64_* helper here would mean the atomics were not built inline
nm=$bin/llvm-nm
[ -x "$nm" ] || nm=$bin/llvm-nm.exe
"$nm" -u "$LIB" | awk '{print $2}' > "$OUT/imports.txt"
if grep -q "^__aarch64_" "$OUT/imports.txt"; then echo "outline atomics in $LIB: check -march"; exit 1; fi
echo "$(wc -l < "$OUT/imports.txt") names for the app to give it, listed in $OUT/imports.txt"
