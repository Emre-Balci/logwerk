# Runs clang-tidy on logwerk's own targets only, when LOGW_ENABLE_CLANG_TIDY is ON (CMakePresets.json's
# tidy preset). The CXX_CLANG_TIDY property is set per target instead of the CMAKE_CXX_CLANG_TIDY variable,
# because taktwerk (external/) is added by add_subdirectory() too and must not be tidied here: it is checked in
# its own repository, and .clang-tidy's HeaderFilterRegex excludes its headers. The top-level CMakeLists.txt
# passes logwerk's targets after each add_subdirectory().

if(LOGW_ENABLE_CLANG_TIDY)
    find_program(LOGW_CLANG_TIDY_EXE NAMES clang-tidy clang-tidy-18 REQUIRED
        DOC "clang-tidy executable used by the tidy preset")
endif()

function(logw_enable_clang_tidy)
    if(NOT LOGW_ENABLE_CLANG_TIDY)
        return()
    endif()
    # Targets that this configuration does not build (the tests with LOGW_BUILD_TESTS=OFF) are not
    # created, hence the guard.
    foreach(target IN LISTS ARGN)
        if(TARGET ${target})
            set_target_properties(${target} PROPERTIES CXX_CLANG_TIDY "${LOGW_CLANG_TIDY_EXE}")
        endif()
    endforeach()
endfunction()
