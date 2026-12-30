# The tests use taktwerk's dependency-free harness (TEST_CASE, CHECK, REQUIRE; it works without exceptions):
# test_framework.hpp and test_main.cpp are taken from the submodule. A test's group is the directory it is in,
# and ctest runs one entry per group.
add_executable(logw_core_tests
    ${LOGW_TAKT_DIR}/tests/test_main.cpp
    app/test_about.cpp
    level/test_level.cpp
    level/test_level_file.cpp
    level/test_level_set.cpp
    log/test_autosave.cpp
    log/test_takt_bridge.cpp
    log/test_custom_levels.cpp
    log/test_export.cpp
    log/test_inbox.cpp
    log/test_line_format.cpp
    log/test_logger.cpp
    log/test_store.cpp
    log/test_wall_clock.cpp
    text/test_format.cpp
    text/test_sanitize.cpp
    text/test_width.cpp
    view/test_banner.cpp
    view/test_compose.cpp
    view/test_frame.cpp
    view/test_layout.cpp
    view/test_log_view.cpp
    view/test_style.cpp
    view/test_text_banner.cpp
    view/test_theme.cpp)

target_include_directories(logw_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${LOGW_TAKT_DIR}/tests)
target_link_libraries(logw_core_tests PRIVATE logw::core ${LOGW_TEST_OPTIONS})
logw_link_static(FULL logw_core_tests)  # Tested as logwerk is linked (LOGW_STATIC).

set(LOGW_CORE_TEST_GROUPS app level log text view)
foreach(group IN LISTS LOGW_CORE_TEST_GROUPS)
    add_test(NAME logw_core_tests.${group} COMMAND logw_core_tests --group ${group})
    set_tests_properties(logw_core_tests.${group} PROPERTIES TIMEOUT 300)
endforeach()
