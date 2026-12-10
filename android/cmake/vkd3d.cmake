# vkd3d (WineHQ's D3D12 on Vulkan) for Android: its four libraries compiled from the sources tools/android/deps.sh
# prepares (VKD3D_SRC), static, into the app's library. SPIR-V's headers come with the NDK (shaderc's).
set(VKD3D_SRC ${CMAKE_SOURCE_DIR}/../out/android/deps/vkd3d CACHE PATH "vkd3d's sources, from tools/android/deps.sh")
if(NOT EXISTS ${VKD3D_SRC}/libs/vkd3d-shader/hlsl.tab.c)
    message(FATAL_ERROR "no vkd3d sources in ${VKD3D_SRC}: run tools/android/deps.sh (in WSL on Windows) first")
endif()
file(READ ${VKD3D_SRC}/.version VKD3D_VERSION)
string(STRIP "${VKD3D_VERSION}" VKD3D_VERSION)
find_path(VKD3D_SPIRV_INCLUDE spirv/unified1/spirv.h
          PATHS ${ANDROID_NDK}/sources/third_party/shaderc/third_party/spirv-tools/external/spirv-headers/include
          NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)

set(VKD3D_INCLUDES ${CMAKE_CURRENT_LIST_DIR}/vkd3d ${VKD3D_SRC}/include ${VKD3D_SRC}/include/private)
set(V ${VKD3D_SRC}/libs)

add_library(vkd3d_common STATIC ${V}/vkd3d-common/blob.c ${V}/vkd3d-common/debug.c ${V}/vkd3d-common/error.c
            ${V}/vkd3d-common/memory.c ${V}/vkd3d-common/utf8.c)
add_library(vkd3d_shader STATIC
    ${V}/vkd3d-shader/checksum.c ${V}/vkd3d-shader/d3d_asm.c ${V}/vkd3d-shader/d3dbc.c ${V}/vkd3d-shader/dxbc.c
    ${V}/vkd3d-shader/dxil.c ${V}/vkd3d-shader/fx.c ${V}/vkd3d-shader/glsl.c ${V}/vkd3d-shader/hlsl.c
    ${V}/vkd3d-shader/hlsl_codegen.c ${V}/vkd3d-shader/hlsl_constant_ops.c ${V}/vkd3d-shader/ir.c
    ${V}/vkd3d-shader/msl.c ${V}/vkd3d-shader/spirv.c ${V}/vkd3d-shader/tpf.c ${V}/vkd3d-shader/vkd3d_shader_main.c
    ${V}/vkd3d-shader/hlsl.tab.c ${V}/vkd3d-shader/hlsl.yy.c ${V}/vkd3d-shader/preproc.tab.c
    ${V}/vkd3d-shader/preproc.yy.c)
add_library(vkd3d STATIC ${V}/vkd3d/cache.c ${V}/vkd3d/command.c ${V}/vkd3d/device.c ${V}/vkd3d/resource.c
            ${V}/vkd3d/state.c ${V}/vkd3d/utils.c ${V}/vkd3d/vkd3d_main.c)
add_library(vkd3d_utils STATIC ${V}/vkd3d-utils/reflection.c ${V}/vkd3d-utils/vkd3d_utils_main.c)

target_compile_definitions(vkd3d_shader PRIVATE LIBVKD3D_SHADER_SOURCE VKD3D_DEBUG_ENV=VKD3D_SHADER_DEBUG)
target_include_directories(vkd3d_shader PRIVATE ${V}/vkd3d-shader)
target_compile_definitions(vkd3d PRIVATE LIBVKD3D_SOURCE)
target_compile_definitions(vkd3d_utils PRIVATE LIBVKD3D_UTILS_SOURCE)
foreach(lib vkd3d_common vkd3d_shader vkd3d vkd3d_utils)
    target_include_directories(${lib} PRIVATE ${VKD3D_INCLUDES})
    target_include_directories(${lib} SYSTEM PRIVATE ${VKD3D_SPIRV_INCLUDE})
    # config.h as its configure would write it, and its own warnings off: not ours to fix
    target_compile_definitions(${lib} PRIVATE HAVE_CONFIG_H VKD3D_ANDROID_VERSION="${VKD3D_VERSION}")
    target_compile_options(${lib} PRIVATE -std=gnu11 -w -fPIC)
endforeach()
target_link_libraries(vkd3d_shader PUBLIC vkd3d_common m)
target_link_libraries(vkd3d PUBLIC vkd3d_shader vkd3d_common dl)
target_link_libraries(vkd3d_utils PUBLIC vkd3d vkd3d_shader vkd3d_common)

# what the runtime includes: vkd3d's public headers (runtime/linux's d3d12.h and windows.h build on them)
add_library(vkd3d_headers INTERFACE)
target_include_directories(vkd3d_headers SYSTEM INTERFACE ${VKD3D_SRC}/include)
