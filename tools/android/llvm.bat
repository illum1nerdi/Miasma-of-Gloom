@echo off
rem clang and lld for Android ARM64, which the app runs on the phone to build the game code from the player's own copy
rem (runtime/linux/game_code.cpp): LLVM %LLVM%, the Linux release's (tools/linux/release.sh), AArch64 alone, clang and
rem lld in one program (llvm, LLVM_TOOL_LLVM_DRIVER_BUILD) that android/CMakeLists.txt packs into the APK. Its
rem TableGen programs are built for this PC first (Visual Studio's clang), then LLVM with the NDK.
rem
rem   tools\android\llvm.bat        writes out\android\jniLibs\arm64-v8a\libllvm.so (about an hour the first time)
setlocal
set LLVM=23.1.4
set ROOT=%~dp0..\..
set DEPS=%ROOT%\out\android\deps
set SRC=%DEPS%\llvm-project
set SDK=%LOCALAPPDATA%\Android\Sdk
if defined ANDROID_HOME set SDK=%ANDROID_HOME%
set NDK=%SDK%\ndk\28.2.13676358
set CMAKE=%SDK%\cmake\3.31.6\bin\cmake.exe
set NINJA=%SDK%\cmake\3.31.6\bin\ninja.exe
if not exist "%NDK%" echo No NDK 28.2.13676358 in %SDK%: install it with Android Studio's SDK Manager & exit /b 1
if not exist "%CMAKE%" echo No CMake 3.31.6 in %SDK%: install it with Android Studio's SDK Manager & exit /b 1

if not exist "%SRC%\llvm" git -c advice.detachedHead=false -c core.autocrlf=false clone -q --depth 1 --branch llvmorg-%LLVM% https://github.com/llvm/llvm-project.git "%SRC%" || exit /b 1

rem TableGen for this PC, in Visual Studio's environment
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
"%CMAKE%" -S "%SRC%\llvm" -B "%DEPS%\llvm-host" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DLLVM_ENABLE_PROJECTS=clang ^
    -DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF ^
    -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF >nul || exit /b 1
"%CMAKE%" --build "%DEPS%\llvm-host" --target llvm-tblgen llvm-min-tblgen clang-tblgen || exit /b 1
set HOST=%DEPS%\llvm-host\bin

rem LLVM for Android ARM64 with the NDK: clang and lld only, without what compiling one C++ file to an object and
rem linking them does not use
"%CMAKE%" -S "%SRC%\llvm" -B "%DEPS%\llvm-android" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
    -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a ^
    -DANDROID_PLATFORM=android-30 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release ^
    -DLLVM_HOST_TRIPLE=aarch64-linux-android30 -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android30 ^
    -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON ^
    -DLLVM_TABLEGEN="%HOST%\llvm-tblgen.exe" -DLLVM_MIN_TABLEGEN="%HOST%\llvm-min-tblgen.exe" ^
    -DCLANG_TABLEGEN="%HOST%\clang-tblgen.exe" -DLLVM_NATIVE_TOOL_DIR="%HOST%" ^
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF ^
    -DLLVM_INCLUDE_UTILS=OFF -DLLVM_BUILD_UTILS=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF ^
    -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_ENABLE_BINDINGS=OFF ^
    -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_ENABLE_ARCMT=OFF -DCLANG_INCLUDE_TESTS=OFF ^
    -DCLANG_PLUGIN_SUPPORT=OFF -DLLVM_ENABLE_PLUGINS=OFF -DCLANG_ENABLE_OBJC_REWRITER=OFF >nul || exit /b 1
"%CMAKE%" --build "%DEPS%\llvm-android" --target llvm-driver || exit /b 1

rem into the APK as a library, stripped (the app may start a program only from its library folder)
set JNILIBS=%ROOT%\out\android\jniLibs\arm64-v8a
if not exist "%JNILIBS%" mkdir "%JNILIBS%"
"%NDK%\toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe" -o "%JNILIBS%\libllvm.so" "%DEPS%\llvm-android\bin\llvm" || exit /b 1
echo LLVM %LLVM% for Android: %JNILIBS%\libllvm.so
