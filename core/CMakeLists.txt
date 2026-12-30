# logw-core (logw::core): everything that is not user interface — levels, the log store (latest record
# and count of each level, recent lines), the header/body layout of a screen of any size, the banner. The
# terminal front end (logwerk) and the GUI (logwerk-gui) are thin views over it. Headers are grouped by
# purpose in include/logw/<group>/, sources mirror them in src/<group>/ and tests in tests/<group>/
# (docs/ARCHITECTURE.md describes the groups).
add_library(logw-core
    src/app/about.cpp
    src/app/parent_directory.cpp
    src/level/level.cpp
    src/level/level_file.cpp
    src/level/level_set.cpp
    src/log/autosave.cpp
    src/log/takt_bridge.cpp
    src/log/export.cpp
    src/log/inbox.cpp
    src/log/line_format.cpp
    src/log/logger.cpp
    src/log/store.cpp
    src/log/wall_clock.cpp
    src/text/format.cpp
    src/text/sanitize.cpp
    src/text/width.cpp
    src/view/banner.cpp
    src/view/compose.cpp
    src/view/frame.cpp
    src/view/layout.cpp
    src/view/text_banner.cpp
    src/view/theme.cpp
    src/view/theme_file.cpp
    src/view/log_view.cpp)
add_library(logw::core ALIAS logw-core)

target_include_directories(logw-core
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
           ${PROJECT_BINARY_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(logw-core PUBLIC cxx_std_17)
find_package(Threads REQUIRED)
target_link_libraries(logw-core
    PUBLIC takt::base Threads::Threads
    PRIVATE ${LOGW_OPTIONS})

if(LOGW_BUILD_TESTS)
    add_subdirectory(tests)
endif()
