# The Android app's native libraries, built by Gradle (app/build.gradle) with the NDK for ARM64:
#   libmain.so              the SDK runtime on its Linux layer (SDL3, D3D12 on Vulkan through vkd3d) and the game's own
#                           sources (src/common, src/game), which SDL's activity starts
#   libCastlevania_code.so  the recompiled game, from generated/game (build.bat writes it from the player's own copy)
# Unlike the PC releases nothing is built on the phone: the APK made on the player's PC carries their game code, and is
# theirs alone (never share it: it holds the game's code).
cmake_minimum_required(VERSION 3.25)
project(castlevania_android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT ANDROID OR NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "android/CMakeLists.txt builds for Android ARM64 (arm64-v8a) alone, through Gradle")
endif()

get_filename_component(REPO ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
set(XBE_SDK ${REPO}/../XboxXBE-Recomp CACHE PATH "the SDK, with sdk-patches/xboxxbe-recomp.patch applied")
set(CV_GENERATED ${REPO}/generated/game CACHE PATH "the recompiled game, from build.bat")
set(CV_XBE ${REPO}/assets/default.xbe CACHE FILEPATH "the player's default.xbe (USA), whose SHA-1 the app checks")
set(RT ${XBE_SDK}/runtime)
foreach(need ${RT}/cpu/x86_ops.h ${CV_GENERATED}/x86_func_mapping.cpp ${CV_XBE})
    if(NOT EXISTS ${need})
        message(FATAL_ERROR "missing ${need}: see docs/android.md")
    endif()
endforeach()

include(FetchContent)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git GIT_TAG d14d46f6b44456eb88beac58cba833a4135d4c89)
FetchContent_Declare(xxhash GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git GIT_TAG v0.8.2 GIT_SHALLOW TRUE
                     SOURCE_SUBDIR none)
# SDL3 shared, as its Android activity loads it (libSDL3.so) before libmain.so
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
# the same SDL whose Java the app's activity is (tools/android/deps.sh), else fetched
if(EXISTS ${REPO}/out/android/deps/SDL/CMakeLists.txt)
    set(FETCHCONTENT_SOURCE_DIR_SDL3 ${REPO}/out/android/deps/SDL)
endif()
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(tomlplusplus imgui stb xxhash SDL3)

include(cmake/vkd3d.cmake)

# the SDK runtime as the Linux build has it (cmake/XbeRecomp.cmake), less XAudio2 (Windows'); AMD FSR and NVIDIA DLSS on
# Vulkan build without their libraries, never offered on Android
file(GLOB RUNTIME_SOURCES CONFIGURE_DEPENDS ${RT}/*/*.cpp)
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/audio/xaudio2\\.cpp$")
file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${REPO}/src/common/*.cpp ${REPO}/src/game/*.cpp)

# the release this is: the xbe's SHA-1 and certificate fields, as add_xbe_image and xbe_releases write them
function(cv_u32 file offset out)
    file(READ ${file} hex OFFSET ${offset} LIMIT 4 HEX)
    string(REGEX REPLACE "(..)(..)(..)(..)" "\\4\\3\\2\\1" hex "${hex}")
    math(EXPR value "0x${hex}")
    set(${out} ${value} PARENT_SCOPE)
endfunction()
file(SHA1 ${CV_XBE} xbe_sha1)
cv_u32(${CV_XBE} 260 xbe_base)
cv_u32(${CV_XBE} 280 xbe_cert)
math(EXPR xbe_cert "${xbe_cert} - ${xbe_base}")
math(EXPR xbe_title "${xbe_cert} + 12")
math(EXPR xbe_media "${xbe_cert} + 156")
file(READ ${CV_XBE} xbe_title OFFSET ${xbe_title} LIMIT 80 HEX)
file(READ ${CV_XBE} xbe_media OFFSET ${xbe_media} LIMIT 12 HEX)
string(REGEX REPLACE "(..)" "0x\\1," xbe_cert_bytes "${xbe_title}${xbe_media}")
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/release.cpp CONTENT "// written by android/CMakeLists.txt
#include \"app/app.h\"
extern const char kImageSha1[] = \"${xbe_sha1}\";
extern const unsigned char kImageCertificate[92] = {${xbe_cert_bytes}};
namespace {
const unsigned char kCertificate0[92] = {${xbe_cert_bytes}};
}  // namespace
extern const app::GameInfo::Release kReleases[] = {{\"${xbe_sha1}\", kCertificate0, \"Castlevania\"}};
extern const unsigned kReleaseCount = 1;
")

add_library(main SHARED ${RUNTIME_SOURCES} ${GAME_SOURCES} ${CMAKE_BINARY_DIR}/release.cpp
    ${CV_GENERATED}/x86_host_stubs.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
set_source_files_properties(${CV_GENERATED}/x86_host_stubs.cpp PROPERTIES COMPILE_OPTIONS "-ffunction-sections;-w")
# runtime/linux first: its windows.h and d3d12.h, on vkd3d's, stand in for Windows'
target_include_directories(main PRIVATE ${RT}/linux ${REPO}/src ${RT} ${CV_GENERATED})
target_include_directories(main SYSTEM PRIVATE ${imgui_SOURCE_DIR} ${stb_SOURCE_DIR} ${xxhash_SOURCE_DIR}
                           ${XBE_SDK}/third_party/fidelityfx ${XBE_SDK}/third_party/streamline/include)
target_compile_definitions(main PRIVATE XBE_CODE_LIBRARY NOMINMAX WIDL_EXPLICIT_AGGREGATE_RETURNS CV_ANDROID)
target_compile_options(main PRIVATE -fno-strict-aliasing -fconstexpr-steps=8388608 -Wno-nontrivial-memcall)
target_link_libraries(main PRIVATE tomlplusplus::tomlplusplus SDL3::SDL3-shared vkd3d_headers vkd3d vkd3d_utils
                      vkd3d_shader vulkan GLESv3 EGL android log dl)
# what the game code calls, exported (as -rdynamic does for the Linux executable)
target_link_options(main PRIVATE -Wl,--export-dynamic -Wl,--gc-sections -Wl,-z,max-page-size=16384)

# the names libmain.so overrides (the SDK's cmake/xbe_hooks.cmake): the version script a game code library for this
# runtime is linked with, here or on the player's PC (Castlevania.hooks goes with the PC release)
set(CODE_MAP ${CMAKE_BINARY_DIR}/code.map)
add_custom_command(OUTPUT ${CODE_MAP}
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DEXE=$<TARGET_FILE:main> -DHOOKS=${CMAKE_BINARY_DIR}/Castlevania.hooks
            -DMAP=${CODE_MAP} -P ${XBE_SDK}/cmake/xbe_hooks.cmake
    DEPENDS main ${XBE_SDK}/cmake/xbe_hooks.cmake VERBATIM)
add_custom_target(Castlevania_hooks ALL DEPENDS ${CODE_MAP})

# The game code, for testing on your own phone only (CV_GAME_CODE, Gradle's -PcvGameCode=true): an APK with it holds
# code made from the game and is never published. A published APK has none: the player's own is built from their copy
# and imported (runtime/linux/game_code.cpp). Built as on the player's PC: nothing linked but its version script, its
# names (the runtime's, the C++ runtime's, the unwinder's through x86_unwind_resume) found in libmain.so, which the
# runtime makes global first, and in Android's libc and libm
option(CV_GAME_CODE "also build libCastlevania_code.so from CV_GENERATED: for testing, never to publish" OFF)
if(CV_GAME_CODE)
    file(GLOB CODE_SOURCES CONFIGURE_DEPENDS ${CV_GENERATED}/x86_recomp.*.cpp)
    add_library(Castlevania_code SHARED ${CODE_SOURCES} ${CV_GENERATED}/x86_func_mapping.cpp)
    target_include_directories(Castlevania_code PRIVATE ${RT} ${CV_GENERATED})
    target_include_directories(Castlevania_code SYSTEM PRIVATE ${RT}/cpu/freestanding)
    target_compile_definitions(Castlevania_code PRIVATE X86_GAME_CODE NDEBUG)
    # ARMv8.2: the game's locked instructions as inline atomics
    target_compile_options(Castlevania_code PRIVATE -O2 -march=armv8.2-a -fno-strict-aliasing -nostdinc -nostdinc++ -w)
    set_target_properties(Castlevania_code PROPERTIES CXX_EXTENSIONS OFF LINK_DEPENDS ${CODE_MAP})
    add_dependencies(Castlevania_code Castlevania_hooks)
    target_link_options(Castlevania_code PRIVATE -nostdlib -Wl,--version-script=${CODE_MAP} -Wl,--undefined-version
                        -Wl,-z,undefs -Wl,-z,max-page-size=16384)
endif()
