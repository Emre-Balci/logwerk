# The build of the merge gate (LOGW_HEMMWERK): every target gets the frozen flags of hemmwerk and no others.
# A parent project that uses hemmwerk has its targets product_flags and test_flags already: logwerk then takes
# those, so that everything has the same flags, and its own submodule may stay empty.
if(NOT TARGET product_flags)
    if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/hemmwerk/cmake/FrozenBuild.cmake)
        message(FATAL_ERROR "hemmwerk is missing: run `git submodule update --init hemmwerk`")
    endif()
    include(hemmwerk/cmake/FrozenBuild.cmake)
endif()
set(LOGW_OPTIONS product_flags)
set(LOGW_TEST_OPTIONS test_flags)

# Adds external/taktwerk with the frozen flags. Its own option TAKT_HEMMWERK would include a second hemmwerk, the
# submodule inside taktwerk, so its options are replaced here instead.
function(logw_add_taktwerk_for_gate)
    set(CMAKE_BUILD_TYPE None)  # only here: without a build type, taktwerk would choose one for the whole build
    add_subdirectory(external/taktwerk)
    set_target_properties(takt_options PROPERTIES
        INTERFACE_COMPILE_OPTIONS "" INTERFACE_COMPILE_DEFINITIONS "" INTERFACE_LINK_OPTIONS ""
        INTERFACE_LINK_LIBRARIES product_flags)
    foreach(target IN ITEMS takt-base takt)  # the frozen flags contain -std=c++17
        set_property(TARGET ${target} PROPERTY CXX_STANDARD)
    endforeach()
endfunction()
