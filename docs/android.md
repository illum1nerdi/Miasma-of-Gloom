# Android port

Work in progress on the `android-port` branch. The Android build is the Linux build (SDL3, D3D12 on Vulkan through
vkd3d, SDL audio) compiled for ARM64, with an Android app around it.

## Why it can work

- The recompiler emits portable C++: guest memory is a byte array reached by 32 bit offsets from `base`, x87 runs on
  `double`, SSE and MMX on plain lanes, and lock prefixed instructions are compiler atomics.
- The Xbox's Pentium III and ARM64 are both little endian, so the game's memory needs no byte swapping.
- The game code needs only 27 names from the runtime (`out/android/game/imports.txt`).

## Phases

1. **ARM64 CPU core** (done): the runtime compiles for `aarch64-linux-android30` (NEON for the render thread's
   state compare, the processor and Android version for the log, `memfd_create` and `backtrace` on older Android),
   and `tools/android/game_code.sh` builds the game code for ARM64 with the NDK.
2. **Android app shell** (done): `android/` is a Gradle project on SDL3's Android activity. Its CMake builds
   `libmain.so` (the runtime on its Linux layer, vkd3d compiled in) and `libCastlevania_code.so` (the game code,
   from the player's own copy) into the APK. The runtime makes its own library global before loading the game code, so
   the functions it overrides bind to it as an executable's do on Linux. The game's files, saves, settings and logs
   are in the app's folder on shared storage (`Android/data/io.github.illum1nerdi.miasma/files`). HD movies are off
   (no FFmpeg yet: MediaCodec to come).
3. **Graphics on Vulkan**, the default and only renderer on Android: vkd3d first, a native Vulkan backend
   (`gpu::Backend`) if phone drivers lack what vkd3d needs. Android leaves out AMD FSR, NVIDIA DLSS, frame
   generation, ray tracing (lighting, reflections, ambient occlusion), HDR, the graphics card choice and the window
   size (it is fullscreen, with render scale).
4. **Audio, input, files**: SDL audio, a touch overlay and Bluetooth pads, the game's files picked through Android's
   storage.
5. **Packaging and speed**: one script from the player's copy to an APK, then performance on mid range phones.

## Risks

- vkd3d needs Vulkan features some Adreno and Mali drivers lack: the native Vulkan backend may be needed.
- ARM orders memory more loosely than x86. The game's locked instructions are atomics, but code that hands data between
  threads with plain loads and stores may need barriers.
- The APK cannot carry the game code, so each player builds their own on a PC.

## Build the APK

Needs JDK 17 or later, the Android SDK with NDK 28.2.13676358 and CMake 3.31.6 (Android Studio's SDK Manager), and
`generated/game` from `build.bat` with your USA copy in `assets`.

1. Once, in WSL or Linux with bison, flex, git and curl: `bash tools/android/deps.sh` (vkd3d's and SDL's sources into
   `out/android/deps`).
2. `android/local.properties`: `sdk.dir=C\:/Users/<you>/AppData/Local/Android/Sdk`.
3. In `android`: `gradlew assembleDebug`. The APK is `android/app/build/outputs/apk/debug/app-debug.apk`.
4. Install it (`adb install`), start it once, then copy your game's files into
   `Android/data/io.github.illum1nerdi.miasma/files/assets` on the phone.

The APK holds your game's code: keep it to yourself.

`tools/android/game_code.sh` builds the game code library alone, for a quick check that it compiles.
