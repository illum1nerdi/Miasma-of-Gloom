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
2. **Android app shell**: a Gradle and NDK project on SDL3's Android activity; the game code library built on the PC
   from the player's copy goes into the APK they make there (a phone cannot compile it); the game code library linked
   against the app's library, which gives it the runtime's names (Android's loader does not search the app's library
   for them as Linux's searches the executable); storage paths.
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

## Build the game code for ARM64

Needs the Android NDK (Android Studio's SDK Manager, or `ANDROID_NDK_HOME`) and `generated/game` from `build.bat`:

```
bash tools/android/game_code.sh
```

It writes `out/android/game/libCastlevania_code.so`.
