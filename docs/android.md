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
   `libmain.so` (the runtime on its Linux layer, vkd3d compiled in) into the APK. `libmain.so` is global (`-z global`),
   so the functions it overrides bind to it as an executable's do on Linux. The game's files, saves, settings and logs
   are in the app's folder on shared storage (`Android/data/io.github.illum1nerdi.miasma/files`). HD movies are off
   (no FFmpeg yet: MediaCodec to come).
3. **The game code built on the phone** (in progress), as the Linux release builds it on the player's PC: the APK
   carries the recompiler (`libxbe_recomp.so`), clang and ld.lld as one LLVM program (`libllvm.so`, from
   `tools/android/llvm.bat`) and the files they need (`assets/compiler`). The first start translates the player's xbe,
   compiles it on every core the phone's memory allows and links it, behind a progress window; finished files are kept,
   so a stopped build resumes. Programs are named as libraries because an app may start only those it was installed
   with, from its library folder. The library built is loaded from a copy in memory (`memfd` and
   `android_dlopen_ext`), as Android does not let an app map code from its own files.
4. **Graphics on Vulkan**, the default and only renderer on Android: vkd3d first, a native Vulkan backend
   (`gpu::Backend`) if phone drivers lack what vkd3d needs. Android leaves out AMD FSR, NVIDIA DLSS, frame
   generation, ray tracing (lighting, reflections, ambient occlusion), HDR, the graphics card choice and the window
   size (it is fullscreen, with render scale).
5. **The launcher at each start** (done): the PC's launcher (`src/launcher/launcher.cpp`)
   is compiled into `libmain.so` and shown fullscreen every time the app opens, before the settings load
   (`GameInfo::launcher`); Play starts the game in the same app, and leaving it closes the app. It scales to the screen,
   uses Android's fonts and hides what has no use there (the window mode, HDR, the graphics card, opening folders,
   updates, shortcuts). A pad moves through all of it: the d-pad or left stick between controls and between the
   sidebar and the page, A to press, B back to the sidebar, L1 and R1 to change pages, the d-pad stepping sliders.
   The right stick scrolls the page (or the open list) wherever the focus is, and so does a finger swiped up or down.
   Its Game files page opens Android's file picker for the player's own copy, a disc image (.iso) or the folder of an
   extracted disc, on the device or an SD card, and copies it into the app's `assets` folder (`GameImport.java`): a
   stopped folder copy goes on where it was when the same folder is chosen again.
6. **A second screen** (in progress): on a dual-screen handheld, or any display Android offers for a presentation,
   the area's map, zoomed out to the whole area (its rooms' floors from the disc's `data\stmap_*.dar`, after
   Neguchads' minimap), or the last enemy struck; a tap on it switches (`common/second_screen.cpp`,
   `GameActivity.java`). The enemy is shown as the game's own Bestiary page has it: its number, name, level, HP, EXP,
   weaknesses and tolerances (the game's element icons from `data\global.dar`), its drops and steal, how many slain,
   its description and its picture (`data\book*.dar`), all read from the player's disc and the game's memory. As in
   the game, it all waits for the Bestiary item, the stats for a first kill and each item for its first drop or steal:
   ??????? until then. Not yet run on a phone with a second display.
7. **Audio, input, files**: SDL audio, a touch overlay and Bluetooth pads, the game's files picked through Android's
   storage.
8. **Packaging and speed**: a signed release APK on GitHub Releases (never an app store), then performance on mid
   range phones.

## Risks

- vkd3d needs Vulkan features some Adreno and Mali drivers lack: the native Vulkan backend may be needed.
- ARM orders memory more loosely than x86. The game's locked instructions are atomics, but code that hands data between
  threads with plain loads and stores may need barriers.
- The player supplies their own copy of the game; the APK holds no code or data of the game's.
- The build on the phone: a PC core takes about 135 s for the generated C++ at -O2, so a 4 to 8 core phone should take
  2 to 5 minutes. Not measured on a phone yet.
- Loading the built library from memory is not yet tried on a phone (some vendors' SELinux rules may differ).

## Build the APK

Needs JDK 17 or later, the Android SDK with NDK 28.2.13676358 and CMake 3.31.6 (Android Studio's SDK Manager),
Visual Studio with its clang (for LLVM's build tools), and `generated/game` from `build.bat` with your USA copy in
`assets` (the app's stubs and release check are built from it).

1. Once, in WSL or Linux with bison, flex, git and curl: `bash tools/android/deps.sh` (vkd3d's and SDL's sources into
   `out/android/deps`).
2. Once: `tools\android\llvm.bat` (LLVM's clang and lld for Android into `out/android/jniLibs`; about an hour).
3. `android/local.properties`: `sdk.dir=C\:/Users/<you>/AppData/Local/Android/Sdk`.
4. In `android`: `gradlew assembleDebug`. The APK is `android/app/build/outputs/apk/debug/app-debug.apk`.
5. Install it (`adb install`), start it and choose your copy of the game on the Game files page (or copy it over USB
   into `Android/data/io.github.illum1nerdi.miasma/files/assets`). Play then builds the game code the first time.

`gradlew assembleDebug -PcvGameCode=true` also puts the game code built on the PC in the APK, to test without the
phone's build: such an APK holds code made from the game, so keep it to yourself and never publish it.
`tools/android/game_code.sh` builds the game code library alone, for a quick check that it compiles.

Test runs are silent: `adb shell setprop debug.xbe.mute 1` mutes the game as `XBE_MUTE` does on a PC (it plays, at no
volume; the property lasts until the phone restarts). The emulator also takes `-no-audio`.
