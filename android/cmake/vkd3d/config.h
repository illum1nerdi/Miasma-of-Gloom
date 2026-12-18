/* vkd3d's config.h for Android (bionic, the NDK's clang), in place of what its configure writes on Linux */
#define HAVE_ATOMIC_EXCHANGE_N 1
#define HAVE_BUILTIN_ADD_OVERFLOW 1
#define HAVE_BUILTIN_CLZ 1
#define HAVE_BUILTIN_CTZ 1
#define HAVE_BUILTIN_POPCOUNT 1
#define HAVE_DECL_PROGRAM_INVOCATION_NAME 0
#define HAVE_DLFCN_H 1
#define HAVE_GETTID 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIBM 1
#define HAVE_PTHREAD_H 1
#define HAVE_PTHREAD_SETNAME_NP 1
#define HAVE_PTHREAD_SETNAME_NP_2 1
#define HAVE_SPIRV_UNIFIED1_GLSL_STD_450_H 1
#define HAVE_SPIRV_UNIFIED1_SPIRV_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_STRTOF_L 1
#define HAVE_SYNC_ADD_AND_FETCH 1
#define HAVE_SYNC_BOOL_COMPARE_AND_SWAP 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_VULKAN_VULKAN_H 1
#define HAVE_WCHAR_H 1
#define PACKAGE_BUGREPORT "https://bugs.winehq.org"
#define PACKAGE_NAME "vkd3d"
#define PACKAGE_STRING "vkd3d " VKD3D_ANDROID_VERSION
#define PACKAGE_TARNAME "vkd3d"
#define PACKAGE_URL ""
#define PACKAGE_VERSION VKD3D_ANDROID_VERSION
#define VERSION VKD3D_ANDROID_VERSION
/* Android's Vulkan loader */
#define SONAME_LIBVULKAN "libvulkan.so"
#define STDC_HEADERS 1
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
