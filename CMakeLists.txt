cmake_minimum_required(VERSION 3.21)

project(logwerk
    VERSION 0.1.0
    DESCRIPTION "Logging with levels, shown in a terminal with a fixed header and live logs below or a window"
    LANGUAGES CXX)

option(LOGW_BUILD_CONSOLE "Build the terminal front end (logwerk)" ${PROJECT_IS_TOP_LEVEL})
option(LOGW_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(LOGW_WARNINGS_AS_ERRORS "Treat warnings as errors in logwerk's own code" ${PROJECT_IS_TOP_LEVEL})
# A parent project gets only the core, unless it asks for more: it then needs no imgui and glfw submodules.
if(PROJECT_IS_TOP_LEVEL)
    set(LOGW_BUILD_GUI_DEFAULT AUTO)
else()
    set(LOGW_BUILD_GUI_DEFAULT OFF)
endif()
set(LOGW_BUILD_GUI ${LOGW_BUILD_GUI_DEFAULT} CACHE STRING
    "Build the GUI (logwerk-gui): ON, OFF or AUTO (where its system headers exist)")
set_property(CACHE LOGW_BUILD_GUI PROPERTY STRINGS ON OFF AUTO)
option(LOGW_ENABLE_CLANG_TIDY "Run clang-tidy on logwerk's own targets (external/ is not checked)" OFF)
option(LOGW_STATIC "On Linux, link the executables statically (logwerk-gui: its C++ runtime only)" ON)

# The merge gate in the submodule hemmwerk builds everything with its own frozen flags. It turns this on itself
# (gate/gate.toml); no other build needs the submodule.
option(LOGW_HEMMWERK "Build with the frozen flags of the merge gate, for its checks" OFF)

if(NOT LOGW_HEMMWERK)  # the frozen flags contain -std=c++17
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT LOGW_HEMMWERK AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
    # CMake's default flags turn on exceptions and RTTI (/EHsc /GR). takt::options turns both off for
    # logwerk's targets; removing the defaults here spares cl's warning D9025 about overriding them.
    string(REGEX REPLACE "(^| )/(EHsc|GR)( |$)" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

# The options that every target of logwerk links: taktwerk's compiler policy, or the flags of the merge gate.
set(LOGW_OPTIONS takt::options)
set(LOGW_TEST_OPTIONS takt::options)
if(LOGW_HEMMWERK)
    include(cmake/LogwHemmwerk.cmake)
endif()

# --- taktwerk: the foundation library (git submodule) -------------------------------------------------
# A parent project that already added taktwerk (an application embedding logwerk) provides its targets: adding
# taktwerk a second time would define them twice, so logwerk then uses the parent's taktwerk.
if(TARGET takt::base)
    message(STATUS "logwerk: using the taktwerk that ${CMAKE_PROJECT_NAME} already added")
else()
    if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/taktwerk/CMakeLists.txt)
        message(FATAL_ERROR "external/taktwerk is missing: run `git submodule update --init external/taktwerk`")
    endif()
    # takt::options carries the compiler policy (warnings, no exceptions, no RTTI) of logwerk's targets too.
    # These are normal variables, so they configure taktwerk without being written to the cache. logwerk needs no
    # HTTPS client, so takt-net is not built.
    set(TAKT_WARNINGS_AS_ERRORS ${LOGW_WARNINGS_AS_ERRORS})
    set(TAKT_BUILD_TESTS OFF)
    set(TAKT_BUILD_EXAMPLES OFF)
    set(TAKT_INSTALL OFF)
    set(TAKT_BUILD_NET OFF)
    if(LOGW_HEMMWERK)
        logw_add_taktwerk_for_gate()
    else()
        add_subdirectory(external/taktwerk)
    endif()
endif()
# Where that taktwerk is: the tests use its harness.
get_target_property(LOGW_TAKT_DIR takt::base SOURCE_DIR)

# Static executables on Linux (LOGW_STATIC): after taktwerk, whose TAKT_SANITIZER turns it off.
include(cmake/LogwStaticLink.cmake)

# --- letterwerk: picture banners (git submodule; only its core is built) -----------------------------------------
# AUTO uses it where external/letterwerk and its external/stb are checked out
# (`git submodule update --init external/letterwerk && git -C external/letterwerk submodule update --init external/stb`),
# and builds logwerk without picture banners otherwise; ON makes it required. letterwerk takes the taktwerk above, so
# its own external/taktwerk stays empty. A parent project that already added letterwerk shares it.
set(LOGW_PICTURES AUTO CACHE STRING "Picture banners through letterwerk: ON, OFF or AUTO")
set_property(CACHE LOGW_PICTURES PROPERTY STRINGS ON OFF AUTO)
set(LOGW_HAS_PICTURES FALSE)
if(NOT LOGW_PICTURES STREQUAL "OFF")
    if(TARGET letter::core)
        message(STATUS "logwerk: using the letterwerk that ${CMAKE_PROJECT_NAME} already added")
        set(LOGW_HAS_PICTURES TRUE)
    elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/letterwerk/CMakeLists.txt
       AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/letterwerk/external/stb/stb_image.h)
        set(LOGW_HAS_PICTURES TRUE)
    elseif(LOGW_PICTURES STREQUAL "ON")
        message(FATAL_ERROR "LOGW_PICTURES=ON, but external/letterwerk or its external/stb is not checked out")
    else()
        message(STATUS "logwerk: external/letterwerk is not checked out; building without picture banners")
    endif()
endif()
if(LOGW_HAS_PICTURES AND NOT TARGET letter::core)
    # Normal variables: they configure letterwerk's options without the cache (CMP0077, CMP0126).
    set(LETTER_BUILD_CLI OFF)
    set(LETTER_BUILD_TESTS OFF)
    set(LETTER_BUILD_GUI OFF)
    set(LETTER_ENABLE_CLANG_TIDY OFF)
    set(LETTER_WARNINGS_AS_ERRORS ${LOGW_WARNINGS_AS_ERRORS})
    set(LETTER_HEMMWERK ${LOGW_HEMMWERK})  # It then takes the flags of the gate from here.
    add_subdirectory(external/letterwerk EXCLUDE_FROM_ALL)
endif()

# --- libssh2: commands run on a remote machine over SSH (git submodule) ---------------------------------------
# AUTO uses it where external/libssh2 is checked out and a crypto backend exists: Windows' own CNG on Windows,
# OpenSSL on Linux (`sudo apt install libssl-dev`); ON makes it required. Without it the SSH source reports that
# the build has none. Third-party C code: built with its own options, never tidied.
set(LOGW_SSH AUTO CACHE STRING "SSH sources through libssh2: ON, OFF or AUTO")
set_property(CACHE LOGW_SSH PROPERTY STRINGS ON OFF AUTO)
set(LOGW_HAS_SSH FALSE)
if(NOT LOGW_SSH STREQUAL "OFF")
    set(logw_ssh_crypto "")
    if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/libssh2/CMakeLists.txt)
        set(logw_ssh_missing "external/libssh2 is not checked out")
    elseif(WIN32)
        set(logw_ssh_crypto WinCNG)
    else()
        # Static executables (LOGW_STATIC) link OpenSSL's static libraries, libssl.a and libcrypto.a (libssl-dev),
        # and the static libraries libcrypto.a needs (Ubuntu's: libz.a, libzstd.a, libjitterentropy.a from
        # zlib1g-dev, libzstd-dev, libjitterentropy3-dev); only glibc stays shared (cmake/LogwStaticLink.cmake).
        if(LOGW_STATIC_EFFECTIVE)
            set(OPENSSL_USE_STATIC_LIBS TRUE)
        endif()
        find_package(OpenSSL QUIET)
        if(NOT OPENSSL_FOUND)
            set(logw_ssh_missing "the OpenSSL headers or libraries are missing (libssl-dev)")
        elseif(LOGW_STATIC_EFFECTIVE AND NOT OPENSSL_CRYPTO_LIBRARY MATCHES "\\.a$")
            # A cache from a dynamic configuration: OPENSSL_USE_STATIC_LIBS does not search again.
            set(logw_ssh_missing "OpenSSL is cached as ${OPENSSL_CRYPTO_LIBRARY}, not a static library \
(delete the cache, or set LOGW_STATIC=OFF)")
        else()
            set(logw_ssh_crypto OpenSSL)
            if(LOGW_STATIC_EFFECTIVE)
                logw_add_static_openssl_dependencies(logw_ssl_missing)
                if(logw_ssl_missing)
                    set(logw_ssh_crypto "")
                    set(logw_ssh_missing "OpenSSL's static libcrypto.a needs ${logw_ssl_missing}, which are \
missing (install them, or set LOGW_STATIC=OFF)")
                endif()
            endif()
        endif()
    endif()
    if(logw_ssh_crypto)
        set(LOGW_HAS_SSH TRUE)
    elseif(LOGW_SSH STREQUAL "ON")
        message(FATAL_ERROR "LOGW_SSH=ON, but ${logw_ssh_missing}")
    else()
        message(STATUS "logwerk: ${logw_ssh_missing}; building without SSH sources")
    endif()
endif()
if(LOGW_HAS_SSH)
    # Normal variables configure libssh2's options without the cache (CMP0077); its crypto backend is a cache
    # entry of its own.
    set(CRYPTO_BACKEND ${logw_ssh_crypto} CACHE STRING "libssh2's crypto backend, chosen by logwerk" FORCE)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_STATIC_LIBS ON)
    set(BUILD_EXAMPLES OFF)
    set(BUILD_TESTING OFF)
    set(ENABLE_ZLIB_COMPRESSION OFF)
    set(ENABLE_DEBUG_LOGGING OFF)
    set(LIBSSH2_NO_DEPRECATED ON)
    # ECDSA through CNG (Windows 10 and later; off by default in libssh2): without it the Windows build has only
    # RSA, and a host that OpenSSH knows by its ECDSA key would look unknown.
    set(ENABLE_ECDSA_WINCNG ON)
    # libssh2 asks for an old CMake, under which option() would ignore the variables above.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(CMAKE_WARN_DEPRECATED OFF)  # Its cmake_minimum_required() is older than newer CMakes like.
    # libssh2 links any zlib it finds next to OpenSSL, even without compression: in a static build that would be
    # the shared libz.so. libcrypto.a's own need for zlib is met by its static dependencies (above).
    if(LOGW_STATIC_EFFECTIVE)
        set(CMAKE_DISABLE_FIND_PACKAGE_ZLIB TRUE)
    endif()
    add_subdirectory(external/libssh2 EXCLUDE_FROM_ALL)
    unset(CMAKE_DISABLE_FIND_PACKAGE_ZLIB)
    unset(CMAKE_WARN_DEPRECATED)
    unset(CMAKE_POLICY_DEFAULT_CMP0077)
endif()

# clang-tidy is applied per target, only to logwerk's own targets: taktwerk (above) is checked in its own
# repository. The tidy preset turns it on.
include(cmake/LogwClangTidy.cmake)

# The version header is generated from the project() version.
configure_file(cmake/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/include/logw/version.hpp @ONLY)

if(LOGW_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)
logw_enable_clang_tidy(logw-core logw_core_tests)

if(LOGW_BUILD_CONSOLE)
    add_subdirectory(console)
    logw_enable_clang_tidy(logw-terminal logwerk logw_terminal_tests)
endif()

# --- The GUI: Dear ImGui over GLFW and OpenGL 3 (external/imgui, external/glfw) -----------------------------
# On Linux GLFW needs the X11 and OpenGL headers:
#   sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev
# AUTO builds the GUI where they exist and skips it, with a message, where they do not; ON makes them required.
# The GUI uses logw-terminal's sources (tail's reader, the demo's records), so it needs the console part.
set(logw_gui_possible ${LOGW_BUILD_CONSOLE})
if(LOGW_BUILD_GUI STREQUAL "OFF")
    set(logw_gui_possible FALSE)
elseif(NOT WIN32)
    find_package(X11 QUIET)
    find_package(OpenGL QUIET)
    if(NOT (X11_FOUND AND X11_Xrandr_FOUND AND X11_Xinerama_FOUND AND X11_Xcursor_FOUND AND X11_Xi_FOUND
            AND OPENGL_FOUND))
        if(LOGW_BUILD_GUI STREQUAL "ON")
            message(FATAL_ERROR "LOGW_BUILD_GUI=ON, but the X11 or OpenGL headers are missing (see CMakeLists.txt)")
        endif()
        message(STATUS "logwerk-gui is not built: the X11 or OpenGL headers are missing (see CMakeLists.txt)")
        set(logw_gui_possible FALSE)
    endif()
endif()
if(logw_gui_possible)
    add_subdirectory(gui)
    logw_enable_clang_tidy(logwerk-gui)
endif()

if(LOGW_HEMMWERK AND PROJECT_IS_TOP_LEVEL)
    # What the gate checks as code that ships. The terminal and the GUI are not part of it: see gate/gate.toml.
    add_custom_target(product DEPENDS logw-core)
    if(RT_BUILD_FUZZERS)
        add_subdirectory(fuzz)
    endif()
endif()
