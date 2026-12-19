# Castlevania: Curse of Darkness (original Xbox), statically recompiled

cmake_minimum_required(VERSION 3.25)
project(castlevania VERSION 1.15.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# the SDK: sdk/ here, two folders up inside the SDK's templates, a checkout beside this repository, else downloaded
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../..)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp)
else()
    include(FetchContent)
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git GIT_TAG main)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()
include(${SDK}/cmake/XbeRecomp.cmake)

# xxHash, header only: texpack.cpp hashes textures as PCSX2 does
FetchContent_Declare(xxhash GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git GIT_TAG v0.8.2 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(xxhash)

file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/(game|game_eu|launcher)/")

# partitions as xbe_symbols wrote them into a config
function(cv_partitions config out)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/${config})
    set(count "")
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/${config})
        file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/config/${config} count REGEX "^partitions *=")
        string(REGEX MATCH "[0-9]+" count "${count}")
    endif()
    # no config yet: build.bat writes it with xbe_symbols, the change reconfigures
    if("${count}" STREQUAL "")
        set(count 8)
    endif()
    set(${out} ${count} PARENT_SCOPE)
endfunction()

# target name = GAME_EXE in build.bat, xbe = GAME_XBE. A release (release.bat) is this build without Castlevania.dll:
# the exe builds the game code from the player's own default.xbe on its first start, with the compiler folder.
# A copy with the old 16:9 patch in its code is no release: its camera draws the world at 3/4 of its width for a TV to
# stretch, and the port's own widescreen comes on top, so everything is thin in 4:3 and 16:9 alike. Its SHA-1s known
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/default.xbe)
    file(SHA1 ${CMAKE_CURRENT_SOURCE_DIR}/assets/default.xbe cv_xbe_sha1)
    if(cv_xbe_sha1 MATCHES "^(4b6640f09a36519139d0b0098fc96e8d9d3f91bd|c6f58a5abd5d6eabc1a61039f6d341bfd1b8e6d0)$")
        message(FATAL_ERROR "assets/default.xbe has a 16:9 patch in its code, which makes the picture too thin: use the "
                            "unpatched default.xbe (often kept beside it as default.xbe.orig)")
    endif()
endif()
cv_partitions(game.toml GAME_PARTITIONS)
add_xbe_image(Castlevania default.xbe game.toml ${GAME_PARTITIONS} game)
set(CV_RELEASES Castlevania)
# The European release, when its default.xbe is in assets/eu: an executable of its own (the same game built later for
# five languages, its code and data a little shifted), the same sources compiled for its addresses (CV_EU,
# src/common/release.h), src/game_eu its hooks. Either executable, given the other release's game files, starts the
# other (the SDK's game_files.cpp, from the releases below).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/eu/default.xbe)
    cv_partitions(game_eu.toml GAME_EU_PARTITIONS)
    add_xbe_image(CastlevaniaEU eu/default.xbe game_eu.toml ${GAME_EU_PARTITIONS} game_eu)
    target_compile_definitions(CastlevaniaEU PRIVATE CV_EU)
    list(APPEND CV_RELEASES CastlevaniaEU)
endif()
xbe_releases(${CMAKE_CURRENT_BINARY_DIR}/releases.cpp ${CV_RELEASES})
# Linux: movies.cpp's video decoding, FFmpeg's (libavformat, libavcodec, swscale), built beside this or installed; a
# release carries its libraries (an LGPL build, tools/linux/release.sh)
if(NOT WIN32)
    set(CV_FFMPEG_DIR "" CACHE PATH "FFmpeg's install prefix (include, lib)")
    find_path(CV_FFMPEG_INCLUDE libavcodec/avcodec.h PATHS ${CV_FFMPEG_DIR}/include REQUIRED)
    foreach(lib avformat avcodec avutil swscale)
        find_library(CV_FFMPEG_${lib} ${lib} PATHS ${CV_FFMPEG_DIR}/lib REQUIRED)
        list(APPEND CV_FFMPEG_LIBS ${CV_FFMPEG_${lib}})
    endforeach()
    get_filename_component(CV_FFMPEG_LIB_DIR ${CV_FFMPEG_avcodec} DIRECTORY)
endif()
# the in-game menu's words (src/common/words.h, the launcher's too) are checked while compiling, as the launcher's
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/common/menu.cpp PROPERTIES COMPILE_OPTIONS
                            -fconstexpr-steps=8388608)
foreach(exe ${CV_RELEASES})
    target_sources(${exe} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/releases.cpp)
    # the DLL is linked again whenever the exe is: one older than the exe is built again on the first start
    set_property(TARGET ${exe}_code APPEND PROPERTY LINK_DEPENDS $<TARGET_FILE:${exe}>)
    target_include_directories(${exe} SYSTEM PRIVATE ${xxhash_SOURCE_DIR})
    if(WIN32)
        # the exe names its debug symbols by file name only, not the folder it was built in
        target_link_options(${exe} PRIVATE -Wl,/pdbaltpath:%_PDB%)
        # movies.cpp: Windows' video decoding, for a movie pack's HD movies
        target_link_libraries(${exe} PRIVATE mfplat mfreadwrite mfuuid d3d11)
    else()
        target_include_directories(${exe} SYSTEM PRIVATE ${CV_FFMPEG_INCLUDE})
        # AMD FSR 3 on Vulkan in the SDK (XBE_FSR_VK_DIR): the menus say so
        if(XBE_FSR_VK_LIBS)
            target_compile_definitions(${exe} PRIVATE CV_FSR_VK)
        endif()
        target_link_libraries(${exe} PRIVATE ${CV_FFMPEG_LIBS})
        set_property(TARGET ${exe} APPEND PROPERTY BUILD_RPATH ${CV_FFMPEG_LIB_DIR})
    endif()
endforeach()

if(WIN32)
# the launcher beside them: game files check, settings, play; no game code, the releases' xbe SHA-1s, the SDK's disc
# image reader for the xbe on an .iso
add_executable(CastlevaniaLauncher WIN32
    src/launcher/launcher.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/releases.cpp
    ${XBE_SDK_DIR}/runtime/kernel/disc.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(CastlevaniaLauncher PRIVATE ${XBE_SDK_DIR}/runtime)
target_include_directories(CastlevaniaLauncher SYSTEM PRIVATE ${imgui_SOURCE_DIR})
target_compile_definitions(CastlevaniaLauncher PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(CastlevaniaLauncher PRIVATE -Wno-nontrivial-memcall)  # Dear ImGui's own sources
# words.h checks every row of its phrases while compiling: more steps than clang allows by default
target_compile_options(CastlevaniaLauncher PRIVATE -fconstexpr-steps=8388608)
target_link_libraries(CastlevaniaLauncher PRIVATE tomlplusplus::tomlplusplus d3d11 d3d12 dxgi d3dcompiler bcrypt comdlg32 dwmapi shell32 urlmon
                      wininet ole32 windowscodecs)
target_link_options(CastlevaniaLauncher PRIVATE -fuse-ld=lld)
foreach(exe ${CV_RELEASES})
    add_dependencies(${exe} CastlevaniaLauncher)
endforeach()
else()
# Linux: SDL's window drawn with OpenGL 3, the SDK's Linux layer for its input, pictures and the Win32 names it uses,
# vkd3d to tell which graphics run the game
add_executable(CastlevaniaLauncher
    src/launcher/launcher.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/releases.cpp
    ${XBE_SDK_DIR}/runtime/kernel/disc.cpp
    ${XBE_SDK_DIR}/runtime/kernel/crypto.cpp
    ${XBE_SDK_DIR}/runtime/linux/win32.cpp
    ${XBE_SDK_DIR}/runtime/linux/imgui_sdl.cpp
    ${XBE_SDK_DIR}/runtime/linux/image.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(CastlevaniaLauncher PRIVATE ${XBE_SDK_DIR}/runtime ${XBE_SDK_DIR}/runtime/linux
                           ${sdl3_SOURCE_DIR}/include)
target_include_directories(CastlevaniaLauncher SYSTEM PRIVATE ${imgui_SOURCE_DIR} ${XBE_VKD3D_INCLUDE} ${stb_SOURCE_DIR})
target_compile_definitions(CastlevaniaLauncher PRIVATE NOMINMAX WIDL_EXPLICIT_AGGREGATE_RETURNS)
# the game has AMD FSR 3 on Vulkan (the SDK's XBE_FSR_VK_DIR): the launcher says so
if(XBE_FSR_VK_LIBS)
    target_compile_definitions(CastlevaniaLauncher PRIVATE CV_FSR_VK)
endif()
target_compile_options(CastlevaniaLauncher PRIVATE -Wno-nontrivial-memcall -fconstexpr-steps=8388608)
target_link_libraries(CastlevaniaLauncher PRIVATE tomlplusplus::tomlplusplus SDL3::SDL3-static ${XBE_VKD3D_LIB}
                      Vulkan::Vulkan dl pthread)
set_target_properties(CastlevaniaLauncher PROPERTIES BUILD_RPATH "\$ORIGIN/lib;${XBE_VKD3D_LIB_DIR}"
                      INSTALL_RPATH "\$ORIGIN/lib")
target_link_options(CastlevaniaLauncher PRIVATE -fuse-ld=lld)
# the status icons' font, Google's Material Icons (Apache 2.0), into fonts beside the launcher (Windows has Segoe's)
file(DOWNLOAD
    https://raw.githubusercontent.com/google/material-design-icons/10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7/font/MaterialIcons-Regular.ttf
    ${CMAKE_BINARY_DIR}/fonts/MaterialIcons-Regular.ttf
    EXPECTED_HASH SHA256=ef149f08bdd2ff09a4e2c8573476b7b0f3fbb15b623954ade59899e7175bedda)
foreach(exe ${CV_RELEASES})
    add_dependencies(${exe} CastlevaniaLauncher)
endforeach()
endif()

# the exes' version details (their Properties, Task Manager): a program without them looks suspect to antivirus
# heuristics. release.bat names the zip with the version.
file(WRITE ${CMAKE_BINARY_DIR}/version.txt "${PROJECT_VERSION}\n")
if(WIN32)
foreach(exe ${CV_RELEASES} CastlevaniaLauncher)
    if(exe STREQUAL "Castlevania")
        set(description "Castlevania: Curse of Darkness, PC port")
    elseif(exe STREQUAL "CastlevaniaEU")
        set(description "Castlevania: Curse of Darkness, PC port (European release)")
    else()
        set(description "Castlevania: Curse of Darkness, PC port launcher")
    endif()
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${exe}_version.rc @ONLY CONTENT [[
1 VERSIONINFO
FILEVERSION @PROJECT_VERSION_MAJOR@,@PROJECT_VERSION_MINOR@,@PROJECT_VERSION_PATCH@,0
PRODUCTVERSION @PROJECT_VERSION_MAJOR@,@PROJECT_VERSION_MINOR@,@PROJECT_VERSION_PATCH@,0
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "CompanyName", "CastlevaniaCOD-PC, a fan project"
            VALUE "FileDescription", "@description@"
            VALUE "FileVersion", "@PROJECT_VERSION@"
            VALUE "InternalName", "@exe@"
            VALUE "OriginalFilename", "@exe@.exe"
            VALUE "ProductName", "CastlevaniaCOD-PC"
            VALUE "ProductVersion", "@PROJECT_VERSION@"
            VALUE "LegalCopyright", "GPL-2.0. Not affiliated with Konami; Castlevania is a trademark of Konami."
            VALUE "Comments", "https://github.com/jmafort/CastlevaniaCOD-PC"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x409, 1200
    END
END
]])
    target_sources(${exe} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${exe}_version.rc)
endforeach()
endif()

# the exes' icon, resource 1 as their windows load it: this project's own picture, with nothing of the game's in it
# (tools/icon/make_icon.py draws it), so a release has it too
if(WIN32)
    set(APP_ICON ${CMAKE_CURRENT_SOURCE_DIR}/tools/icon/icon.ico)
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/icon.rc CONTENT "1 ICON \"${APP_ICON}\"
")
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/icon.rc PROPERTIES OBJECT_DEPENDS ${APP_ICON})
    foreach(exe ${CV_RELEASES} CastlevaniaLauncher)
        target_sources(${exe} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/icon.rc)
    endforeach()
endif()
