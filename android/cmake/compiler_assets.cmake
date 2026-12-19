# The compiler files the APK carries (assets/compiler), which the app extracts to build the game code on the phone
# (runtime/linux/game_code.cpp): the game's configs, the XDK layouts they include, the headers the generated code
# includes, the names libmain.so overrides, and the NDK's stubs of Android's C library to link against. files.txt
# lists them after a line naming their version (their hash), so the app extracts them again when it changes.
#   cmake -DOUT=<assets>/compiler -DSDK=<sdk> -DCONFIGS=<a;b> -DHOOKS=<file> -DSYSLIB=<sysroot lib dir> -P this
cmake_minimum_required(VERSION 3.25)  # else a @ pair is a variable in this file too (CMP0053)
file(REMOVE_RECURSE ${OUT})
file(MAKE_DIRECTORY ${OUT}/config ${OUT}/include/cpu ${OUT}/include/freestanding ${OUT}/lib)
file(COPY ${CONFIGS} DESTINATION ${OUT}/config)
file(COPY ${SDK}/runtime/cpu/x86_ops.h ${SDK}/runtime/cpu/x86_context.h DESTINATION ${OUT}/include/cpu)
file(GLOB freestanding ${SDK}/runtime/cpu/freestanding/*)
file(COPY ${freestanding} DESTINATION ${OUT}/include/freestanding)
file(GLOB layouts ${SDK}/xdk/*/layout.toml)
foreach(layout ${layouts})
    get_filename_component(dir ${layout} DIRECTORY)
    get_filename_component(build ${dir} NAME)
    file(COPY ${layout} DESTINATION ${OUT}/xdk/${build})
endforeach()
file(COPY ${HOOKS} DESTINATION ${OUT})
file(COPY ${SYSLIB}/libc.so ${SYSLIB}/libm.so DESTINATION ${OUT}/lib)

# the phone reads them line by line: the text ones with Unix line ends, which a checkout or CMake on Windows gives CRLF
file(GLOB_RECURSE files RELATIVE ${OUT} ${OUT}/*)
list(SORT files)
set(AT "@")
foreach(f ${files})
    if(NOT f MATCHES "\\.so$")
        file(READ ${OUT}/${f} text)
        string(REPLACE "@" "@AT@" text "${text}")  # what CONFIGURE would take for a variable: x86_ops.h has @6B@
        file(CONFIGURE OUTPUT ${OUT}/${f} CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
    endif()
endforeach()
set(list "")
set(hashes "")
foreach(f ${files})
    file(SHA1 ${OUT}/${f} h)
    string(APPEND hashes "${h} ${f}\n")
    string(APPEND list "${f}\n")
endforeach()
string(SHA1 version "${hashes}")
file(CONFIGURE OUTPUT ${OUT}/files.txt CONTENT "${version}\n${list}" @ONLY NEWLINE_STYLE UNIX)
