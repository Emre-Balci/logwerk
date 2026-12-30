# logwerk-gui: the graphical front end, the same two parts as logwerk (the header on top, the logs below)
# in a window. Dear ImGui (external/imgui, v1.91.9-docking: its dock spaces) over GLFW (external/glfw, 3.4) and
# OpenGL 3, the same on Windows and Linux, as in letterwerk.

if(NOT EXISTS ${PROJECT_SOURCE_DIR}/external/imgui/imgui.h OR NOT EXISTS ${PROJECT_SOURCE_DIR}/external/glfw/CMakeLists.txt)
    message(FATAL_ERROR "external/imgui or external/glfw is missing: run `git submodule update --init`")
endif()

# GLFW: only the library, X11 only on Linux.
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
add_subdirectory(${PROJECT_SOURCE_DIR}/external/glfw ${CMAKE_BINARY_DIR}/glfw EXCLUDE_FROM_ALL)
# GLFW's headers (and the OpenGL header they include) are third-party: system includes for logwerk's code.
get_target_property(logw_glfw_includes glfw INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(glfw PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${logw_glfw_includes}")

# Dear ImGui with its GLFW and OpenGL 3 backends (the OpenGL 3 backend loads the functions it needs itself).
# Third-party: warnings off, never tidied, and, like logwerk, no exceptions and no RTTI.
set(logw_imgui_dir ${PROJECT_SOURCE_DIR}/external/imgui)
add_library(logw-imgui STATIC
    ${logw_imgui_dir}/imgui.cpp
    ${logw_imgui_dir}/imgui_draw.cpp
    ${logw_imgui_dir}/imgui_tables.cpp
    ${logw_imgui_dir}/imgui_widgets.cpp
    ${logw_imgui_dir}/backends/imgui_impl_glfw.cpp
    ${logw_imgui_dir}/backends/imgui_impl_opengl3.cpp)
target_include_directories(logw-imgui SYSTEM PUBLIC ${logw_imgui_dir} ${logw_imgui_dir}/backends)
target_compile_definitions(logw-imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_features(logw-imgui PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(logw-imgui PRIVATE /W0 /utf-8 /GR- /EHs-c-)
    target_compile_definitions(logw-imgui PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(logw-imgui PRIVATE -w -fno-exceptions -fno-rtti)
endif()
target_link_libraries(logw-imgui PUBLIC glfw)
if(WIN32)
    target_link_libraries(logw-imgui PUBLIC opengl32)
else()
    find_package(OpenGL REQUIRED)
    target_link_libraries(logw-imgui PUBLIC OpenGL::GL)
endif()

# The application icon, drawn in code (src/icon.cpp): the window's icon, the Help button, and on Windows the
# executable's icon, written as logwerk.ico at build time by make_icon from the same picture.
add_library(logwerk-gui-icon STATIC src/icon.cpp)
target_include_directories(logwerk-gui-icon PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(logwerk-gui-icon PRIVATE ${LOGW_OPTIONS})

# A click on the title bar's icon opens Help on Windows; elsewhere the window manager keeps the title bar.
if(WIN32)
    set(logw_gui_title_icon src/title_icon_win32.cpp)
else()
    set(logw_gui_title_icon src/title_icon_posix.cpp)
endif()

add_executable(logwerk-gui
    src/about.cpp
    src/command_job.cpp
    src/debug_job.cpp
    src/debugger_window.cpp
    src/file_copy_job.cpp
    src/file_dialog.cpp
    src/gui_app.cpp
    src/gui_open_with.cpp
    src/gui_profiles.cpp
    src/gui_settings_export.cpp
    src/log_panel.cpp
    src/help.cpp
    src/look.cpp
    src/open_with.cpp
    src/settings_window.cpp
    ${logw_gui_title_icon}
    src/main.cpp
    src/remote_browse_job.cpp
    src/saved_commands.cpp
    src/screenshot.cpp
    src/sources.cpp
    src/texture.cpp
    src/widgets.cpp)
target_include_directories(logwerk-gui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(logwerk-gui
    PRIVATE logw::terminal logw::core logwerk-gui-icon logw-imgui takt::takt ${LOGW_OPTIONS})
# On Linux only the C++ and GCC runtimes are static (LOGW_STATIC): the system's libGL (the graphics driver) and
# GLFW's run-time loading of X11 need the shared C library.
logw_link_static(RUNTIME logwerk-gui)
if(WIN32)
    # A window program without a console, that still starts at main().
    set_target_properties(logwerk-gui PROPERTIES WIN32_EXECUTABLE ON)
    # The Save dialog (comdlg32), COM for it (ole32), and Open with (shell32: ShellExecuteExW).
    target_link_libraries(logwerk-gui PRIVATE comdlg32 ole32 comctl32 shell32)
    # The executable's icon. Its resource is named GLFW_ICON, which GLFW also gives the window by default.
    add_executable(logwerk-make-icon tools/make_icon.cpp)
    target_link_libraries(logwerk-make-icon PRIVATE logwerk-gui-icon takt::base ${LOGW_OPTIONS})
    set(logw_icon ${CMAKE_CURRENT_BINARY_DIR}/logwerk.ico)
    add_custom_command(OUTPUT ${logw_icon}
        COMMAND logwerk-make-icon ${logw_icon}
        DEPENDS logwerk-make-icon
        COMMENT "Drawing logwerk.ico"
        VERBATIM)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/logwerk-gui.rc "GLFW_ICON ICON \"${logw_icon}\"\n")
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/logwerk-gui.rc PROPERTIES OBJECT_DEPENDS ${logw_icon})
    target_sources(logwerk-gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/logwerk-gui.rc ${logw_icon})
    if(MSVC)
        target_link_options(logwerk-gui PRIVATE /ENTRY:mainCRTStartup)
    endif()
endif()
