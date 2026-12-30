# Static linking of logwerk's executables on Linux, so that a binary copied to another machine runs without the
# libraries of the machine that built it (LOGW_STATIC, the top-level CMakeLists.txt).
#
#   logw_link_static(FULL <target> ...)     everything static (-static): no shared library at all; for
#                                             logwerk and the tests without SSH sources
#   logw_link_static(RUNTIME <target> ...)  the C++ and GCC runtimes static (-static-libstdc++ -static-libgcc),
#                                             and glibc shared: the other libraries are static archives already
#                                             (taktwerk, libssh2, OpenSSL's .a), so glibc is the only shared one.
#                                             For logwerk with SSH sources, whose getaddrinfo() needs
#                                             glibc's NSS modules (a static glibc warns at link time and resolves
#                                             names only with the build machine's glibc), and for logwerk-gui,
#                                             which also needs the system's libGL (the graphics driver) and
#                                             GLFW's run-time loading of X11 (dlopen).
#
# LOGW_STATIC_EFFECTIVE is FALSE on Windows (MSVC links its own way), on macOS (no static libc) and in the
# sanitizer presets (their runtimes are shared libraries); the function then does nothing.

set(LOGW_STATIC_EFFECTIVE FALSE)
if(LOGW_STATIC AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(TAKT_SANITIZER)
        message(STATUS "logwerk: linked dynamically, because the sanitizers (${TAKT_SANITIZER}) need it")
    else()
        set(LOGW_STATIC_EFFECTIVE TRUE)
    endif()
endif()

# OpenSSL found with OPENSSL_USE_STATIC_LIBS (libcrypto.a) needs the libraries it was built with, which
# FindOpenSSL does not add beyond dl and threads: Ubuntu's need zlib, zstd and jitterentropy. They are read from
# Libs.private in the libcrypto.pc next to libcrypto.a (no pkg-config needed), each found as a static library
# (lib<name>.a) and added to OpenSSL::Crypto. <missing_var> gets the names of those not found (empty when all are).
function(logw_add_static_openssl_dependencies missing_var)
    set(missing "")
    get_filename_component(libdir "${OPENSSL_CRYPTO_LIBRARY}" DIRECTORY)
    set(pc "${libdir}/pkgconfig/libcrypto.pc")
    if(EXISTS "${pc}")
        file(STRINGS "${pc}" private REGEX "^Libs\\.private:")
        string(REGEX REPLACE "^Libs\\.private:" "" private "${private}")
        separate_arguments(private UNIX_COMMAND "${private}")
        foreach(item IN LISTS private)
            if(item MATCHES "^-l:(.+)$")
                set(file "${CMAKE_MATCH_1}")  # -l:libjitterentropy.a
            elseif(item MATCHES "^-l(.+)$")
                set(name "${CMAKE_MATCH_1}")  # The next MATCHES resets CMAKE_MATCH_1.
                if(name MATCHES "^(dl|pthread|rt|m|c)$")
                    continue()  # Parts of glibc, which stays shared next to OpenSSL (see the top-level file).
                endif()
                set(file "lib${name}.a")
            else()
                continue()  # -pthread, -L…: FindOpenSSL adds the threads.
            endif()
            string(MAKE_C_IDENTIFIER "LOGW_STATIC_${file}" var)
            find_library(${var} NAMES "${file}" HINTS "${libdir}")
            if(${var})
                set_property(TARGET OpenSSL::Crypto APPEND PROPERTY INTERFACE_LINK_LIBRARIES "${${var}}")
            else()
                list(APPEND missing "${file}")
            endif()
        endforeach()
    endif()
    set(${missing_var} "${missing}" PARENT_SCOPE)
endfunction()

function(logw_link_static kind)
    if(NOT LOGW_STATIC_EFFECTIVE)
        return()
    endif()
    if(kind STREQUAL "FULL")
        set(flags -static)
    elseif(kind STREQUAL "RUNTIME")
        set(flags -static-libstdc++ -static-libgcc)
    else()
        message(FATAL_ERROR "logw_link_static: FULL or RUNTIME, not ${kind}")
    endif()
    foreach(target IN LISTS ARGN)
        target_link_options(${target} PRIVATE ${flags})
    endforeach()
endfunction()
