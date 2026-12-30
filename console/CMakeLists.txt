# logw-terminal (logw::terminal): the terminal backend and the view over logw-core. The
# platform-specific code: <name>_posix.cpp or <name>_win32.cpp is chosen here.
if(WIN32)
    set(logw_terminal_platform src/terminal/credentials_win32.cpp src/terminal/process_win32.cpp
        src/terminal/terminal_win32.cpp)
else()
    set(logw_terminal_platform src/terminal/credentials_posix.cpp src/terminal/process_posix.cpp
        src/terminal/terminal_posix.cpp)
endif()
# SSH sources need libssh2 (LOGW_HAS_SSH, the top-level CMakeLists.txt); without it a stand-in reports
# kNotSupported.
if(LOGW_HAS_SSH)
    set(logw_terminal_ssh src/terminal/ssh.cpp)
else()
    set(logw_terminal_ssh src/terminal/ssh_none.cpp)
endif()
# Picture banners need letterwerk (LOGW_HAS_PICTURES, the top-level CMakeLists.txt); without it a stand-in
# reports kNotSupported.
if(LOGW_HAS_PICTURES)
    set(logw_terminal_picture src/terminal/picture.cpp)
else()
    set(logw_terminal_picture src/terminal/picture_none.cpp)
endif()
add_library(logw-terminal
    src/terminal/browse.cpp
    src/terminal/command_options.cpp
    src/terminal/config_paths.cpp
    src/terminal/credentials_common.cpp
    src/terminal/edit_text.cpp
    src/terminal/editors.cpp
    src/terminal/gdb.cpp
    src/terminal/gdb_mi.cpp
    src/terminal/gdb_session.cpp
    src/terminal/gui_config.cpp
    src/terminal/keys.cpp
    src/terminal/settings_bundle.cpp
    src/terminal/ssh_common.cpp
    src/terminal/tail.cpp
    src/terminal/text_banner.cpp
    src/terminal/view.cpp
    ${logw_terminal_picture}
    ${logw_terminal_ssh}
    ${logw_terminal_platform})
add_library(logw::terminal ALIAS logw-terminal)
target_include_directories(logw-terminal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/terminal)
target_link_libraries(logw-terminal PUBLIC logw::core takt::takt PRIVATE ${LOGW_OPTIONS})
if(WIN32)
    # The Credential Manager (credentials_win32.cpp); the connections' owners (process_win32.cpp: owns_connection()).
    target_link_libraries(logw-terminal PRIVATE advapi32 iphlpapi ws2_32)
endif()
if(LOGW_HAS_PICTURES)
    target_link_libraries(logw-terminal PRIVATE letter::core)
endif()
if(LOGW_HAS_SSH)
    # libssh2's headers are third-party: system includes for logwerk's code (its macros use C casts).
    get_target_property(logw_libssh2_target libssh2::libssh2 ALIASED_TARGET)
    get_target_property(logw_libssh2_includes ${logw_libssh2_target} INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(${logw_libssh2_target} PROPERTIES
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${logw_libssh2_includes}")
    target_link_libraries(logw-terminal PRIVATE libssh2::libssh2)
    if(WIN32)
        target_link_libraries(logw-terminal PRIVATE ws2_32)
    endif()
endif()

# logwerk: the tool. The commands are registered in src/commands.cpp.
add_executable(logwerk
    src/commands.cpp
    src/demo.cpp
    src/main.cpp
    src/tail_command.cpp)
target_include_directories(logwerk PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(logwerk PRIVATE logw::terminal logw::core takt::takt ${LOGW_OPTIONS})
# On Linux (LOGW_STATIC): no shared library at all, or with SSH sources glibc only (cmake/LogwStaticLink.cmake).
if(LOGW_HAS_SSH)
    set(logw_program_static RUNTIME)
else()
    set(logw_program_static FULL)
endif()
logw_link_static(${logw_program_static} logwerk)

if(LOGW_BUILD_TESTS)
    # The terminal's tests run without a terminal under ctest (standard input and output are not consoles) and
    # check that case; tests/CMakeLists.txt is taktwerk's harness, as in core/tests.
    add_executable(logw_terminal_tests
        ${LOGW_TAKT_DIR}/tests/test_main.cpp
        tests/terminal/test_browse.cpp
        tests/terminal/test_edit_text.cpp
        tests/terminal/test_editors.cpp
        tests/terminal/test_gdb.cpp
        tests/terminal/test_gdb_mi.cpp
        tests/terminal/test_gdb_run.cpp
        tests/terminal/test_gdb_session.cpp
        tests/terminal/test_gui_config.cpp
        tests/terminal/test_keys.cpp
        tests/terminal/test_picture.cpp
        tests/terminal/test_process.cpp
        tests/terminal/test_settings_bundle.cpp
        tests/terminal/test_ssh_copy.cpp
        tests/terminal/test_ssh_known_hosts.cpp
        tests/terminal/test_ssh_tunnel.cpp
        tests/terminal/test_tail.cpp
        tests/terminal/test_terminal.cpp
        tests/terminal/test_view.cpp)
    target_include_directories(logw_terminal_tests PRIVATE ${LOGW_TAKT_DIR}/tests)
    target_link_libraries(logw_terminal_tests PRIVATE logw::terminal ${LOGW_TEST_OPTIONS})
    logw_link_static(${logw_program_static} logw_terminal_tests)  # Tested as logwerk is linked.
    if(WIN32)
        target_link_libraries(logw_terminal_tests PRIVATE ws2_32)  # test_ssh_tunnel.cpp's stand-in for gdb
    else()
        # test_gdb_run.cpp's program to debug: without taktwerk's options (gdbserver runs it: no sanitizers).
        add_executable(gdb_crash_helper tests/terminal/gdb_crash_helper.cpp)
        target_compile_options(gdb_crash_helper PRIVATE -g -O0)
        add_dependencies(logw_terminal_tests gdb_crash_helper)
        target_compile_definitions(logw_terminal_tests PRIVATE
            LOGW_GDB_HELPER="$<TARGET_FILE:gdb_crash_helper>")
    endif()
    add_test(NAME logw_terminal_tests.terminal COMMAND logw_terminal_tests --group terminal)
    set_tests_properties(logw_terminal_tests.terminal PROPERTIES TIMEOUT 300)

    # Smoke tests of the tool itself; the behaviour of the core is tested in core/tests.
    add_test(NAME logwerk.version COMMAND logwerk version)
    set_tests_properties(logwerk.version PROPERTIES PASS_REGULAR_EXPRESSION "^${PROJECT_VERSION}")

    # demo --snapshot draws one screen as text, so the whole pipeline is checked without a terminal.
    add_test(NAME logwerk.demo_snapshot COMMAND logwerk demo --snapshot=100x16 --count=60)
    set_tests_properties(logwerk.demo_snapshot PROPERTIES
        PASS_REGULAR_EXPRESSION "█     ▄▀▀▄.*TRACE +[0-9]+ [0-9:.]+ worker 0 tick.*FATAL.*──────")
    add_test(NAME logwerk.demo_snapshot_no_banner
             COMMAND logwerk demo --snapshot=60x12 --count=10 --banner=none --no-time)
    set_tests_properties(logwerk.demo_snapshot_no_banner PROPERTIES
        PASS_REGULAR_EXPRESSION "^TRACE " FAIL_REGULAR_EXPRESSION "█")
    add_test(NAME logwerk.demo_snapshot_too_small COMMAND logwerk demo --snapshot=19x5)
    set_tests_properties(logwerk.demo_snapshot_too_small PROPERTIES PASS_REGULAR_EXPRESSION "^terminal too small")
    # Under ctest standard output is a pipe, so the live demo refuses to start.
    add_test(NAME logwerk.demo_needs_a_terminal COMMAND logwerk demo)
    set_tests_properties(logwerk.demo_needs_a_terminal PROPERTIES WILL_FAIL TRUE)
    foreach(bad IN ITEMS "--fps=0" "--level=loud" "--snapshot=10" "--threads=17" "--colour" "extra")
        string(MAKE_C_IDENTIFIER "${bad}" bad_name)
        add_test(NAME logwerk.demo_rejects${bad_name} COMMAND logwerk demo ${bad} --snapshot=80x24)
        set_tests_properties(logwerk.demo_rejects${bad_name} PROPERTIES WILL_FAIL TRUE)
    endforeach()
    # A picture banner from a small picture made here (a white disc on black, PGM text).
    if(LOGW_HAS_PICTURES)
        set(disc "P2\n16 8\n255\n")
        foreach(y RANGE 7)
            foreach(x RANGE 15)
                math(EXPR d "(${x} - 8) * (${x} - 8) / 4 + (${y} - 4) * (${y} - 4)")
                if(d LESS 12)
                    string(APPEND disc "255 ")
                else()
                    string(APPEND disc "0 ")
                endif()
            endforeach()
            string(APPEND disc "\n")
        endforeach()
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/disc.pgm "${disc}")
        add_test(NAME logwerk.demo_snapshot_picture
                 COMMAND logwerk demo --snapshot=100x20 --count=20 --no-time
                         --banner-image=${CMAKE_CURRENT_BINARY_DIR}/disc.pgm --banner-rows=6)
        set_tests_properties(logwerk.demo_snapshot_picture PROPERTIES
            PASS_REGULAR_EXPRESSION "TRACE.*@@@@.*──────" FAIL_REGULAR_EXPRESSION "▄▀▀▄")
        # The picture with a text: right of it (the default), or below it.
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/service.txt "MY SERVICE\n")
        add_test(NAME logwerk.demo_snapshot_picture_and_text
                 COMMAND logwerk demo --snapshot=100x20 --count=20 --no-time
                         --banner-image=${CMAKE_CURRENT_BINARY_DIR}/disc.pgm --banner-rows=6
                         --banner=${CMAKE_CURRENT_BINARY_DIR}/service.txt)
        set_tests_properties(logwerk.demo_snapshot_picture_and_text PROPERTIES
            PASS_REGULAR_EXPRESSION "@[^ \n]*  +MY SERVICE  +(TRACE|DEBUG|INFO|WARN)")
        add_test(NAME logwerk.demo_snapshot_text_below_picture
                 COMMAND logwerk demo --snapshot=100x20 --count=20 --no-time
                         --banner-image=${CMAKE_CURRENT_BINARY_DIR}/disc.pgm --banner-rows=6
                         --banner-text=HI --banner-layout=below)
        set_tests_properties(logwerk.demo_snapshot_text_below_picture PROPERTIES
            PASS_REGULAR_EXPRESSION "@.*\n *█  █ ▀█▀")
    else()
        add_test(NAME logwerk.demo_picture_unsupported
                 COMMAND logwerk demo --snapshot=80x24 --banner-image=any.png)
        set_tests_properties(logwerk.demo_picture_unsupported PROPERTIES
            PASS_REGULAR_EXPRESSION "built without letterwerk")
    endif()
    # A banner from a text, in the built-in banner's style ("LOGWERK" is the built-in banner itself).
    add_test(NAME logwerk.demo_banner_text
             COMMAND logwerk demo --snapshot=100x16 --count=10 --banner-text=HI)
    set_tests_properties(logwerk.demo_banner_text PROPERTIES
        PASS_REGULAR_EXPRESSION "^█  █ ▀█▀ +TRACE" FAIL_REGULAR_EXPRESSION "▄▀▀▄")
    add_test(NAME logwerk.demo_rejects_banner_and_text
             COMMAND logwerk demo --snapshot=80x24 --banner=none --banner-text=X)
    set_tests_properties(logwerk.demo_rejects_banner_and_text PROPERTIES WILL_FAIL TRUE)
    if(LOGW_HAS_PICTURES)
        add_test(NAME logwerk.demo_banner_text_big
                 COMMAND logwerk demo --snapshot=100x20 --count=10 --banner-text=I --banner-font=big
                         --banner-ink=*)
        set_tests_properties(logwerk.demo_banner_text_big PROPERTIES PASS_REGULAR_EXPRESSION "^\\*\\*\\*")
    endif()
    add_test(NAME logwerk.demo_rejects_a_bad_banner_layout
             COMMAND logwerk demo --snapshot=80x24 --banner-layout=left)
    set_tests_properties(logwerk.demo_rejects_a_bad_banner_layout PROPERTIES WILL_FAIL TRUE)
    add_test(NAME logwerk.demo_missing_banner
             COMMAND logwerk demo --banner=no-such-banner.txt --snapshot=80x24)
    set_tests_properties(logwerk.demo_missing_banner PROPERTIES WILL_FAIL TRUE)

    # tail --snapshot reads a whole file and draws one screen: the guess, a format file, a bad format file.
    set(tail_dir ${CMAKE_CURRENT_BINARY_DIR}/tail)
    file(WRITE ${tail_dir}/app.log
        "starting up\n12:00:01 [W] disk almost full\nERROR: worker-2 - lost the link\n"
        "    at Worker.run(Worker.java:42)\nfatal: giving up\n")
    file(WRITE ${tail_dir}/format.conf
        "# test format\nformat = {time} [{level}] {message}\nformat = {level}: {skip} - {message}\n"
        "level.WARN = W\n")
    file(WRITE ${tail_dir}/bad.conf "format = {time} [{level}] {message}\nformat = {da te} {level}\n")
    add_test(NAME logwerk.tail_snapshot_guess
             COMMAND logwerk tail ${tail_dir}/app.log --snapshot=90x14 --banner=none --no-time
                     --format=none)
    # Guessed: "[W]" is WARN, "ERROR:" is ERROR, "fatal:" is FATAL, the others INFO; whole lines are messages.
    set_tests_properties(logwerk.tail_snapshot_guess PROPERTIES PASS_REGULAR_EXPRESSION
        "INFO +2 .*WARN +1 .*ERROR +1 .*FATAL +1 .*WARN  12:00:01 \\[W\\] disk almost full")
    add_test(NAME logwerk.tail_snapshot_format
             COMMAND logwerk tail ${tail_dir}/app.log --snapshot=90x14 --banner=none --no-time
                     --format=${tail_dir}/format.conf)
    # By the format: messages without their time, level and worker; unmatched lines still guessed.
    set_tests_properties(logwerk.tail_snapshot_format PROPERTIES PASS_REGULAR_EXPRESSION
        "WARN  disk almost full.*ERROR lost the link.*INFO      at Worker.run")
    add_test(NAME logwerk.tail_bad_format
             COMMAND logwerk tail ${tail_dir}/app.log --snapshot=90x14 --format=${tail_dir}/bad.conf)
    set_tests_properties(logwerk.tail_bad_format PROPERTIES PASS_REGULAR_EXPRESSION "bad.conf, line 2")
    add_test(NAME logwerk.tail_bad_format_fails
             COMMAND logwerk tail ${tail_dir}/app.log --snapshot=90x14 --format=${tail_dir}/bad.conf)
    set_tests_properties(logwerk.tail_bad_format_fails PROPERTIES WILL_FAIL TRUE)
    add_test(NAME logwerk.tail_missing_file COMMAND logwerk tail no-such-file.log --snapshot=80x24)
    set_tests_properties(logwerk.tail_missing_file PROPERTIES WILL_FAIL TRUE)
    add_test(NAME logwerk.tail_needs_one_input COMMAND logwerk tail --snapshot=80x24)
    set_tests_properties(logwerk.tail_needs_one_input PROPERTIES WILL_FAIL TRUE)

    # --autosave with --snapshot saves every line and reports it (the files are appended to on each run).
    set(autosave_dir ${CMAKE_CURRENT_BINARY_DIR}/autosave)
    file(MAKE_DIRECTORY ${autosave_dir})
    add_test(NAME logwerk.demo_autosave
             COMMAND logwerk demo --snapshot=80x24 --count=60 --autosave=${autosave_dir}/demo.txt
                     --autosave-every=25)
    set_tests_properties(logwerk.demo_autosave PROPERTIES
        PASS_REGULAR_EXPRESSION "autosave: 60 lines saved, last file [^\n]*demo\\.txt")
    # Level files only: the ERROR and FATAL lines of app.log, each in its own CSV file.
    add_test(NAME logwerk.tail_autosave_levels
             COMMAND logwerk tail ${tail_dir}/app.log --snapshot=90x14 --format=none
                     --autosave=${autosave_dir}/tail.csv --autosave-levels=error,FATAL --autosave-levels-only)
    set_tests_properties(logwerk.tail_autosave_levels PROPERTIES
        PASS_REGULAR_EXPRESSION "autosave: 2 lines saved, last file [^\n]*tail\\.FATAL\\.csv")
    # A missing folder: reported, and the command fails.
    add_test(NAME logwerk.demo_autosave_missing_folder
             COMMAND logwerk demo --snapshot=80x24 --count=10 --autosave=${autosave_dir}/missing/demo.txt)
    set_tests_properties(logwerk.demo_autosave_missing_folder PROPERTIES
        PASS_REGULAR_EXPRESSION "error: autosave stopped \\([^)]+\\): [^\n]*missing")
    add_test(NAME logwerk.demo_autosave_missing_folder_fails
             COMMAND logwerk demo --snapshot=80x24 --count=10 --autosave=${autosave_dir}/missing/demo.txt)
    set_tests_properties(logwerk.demo_autosave_missing_folder_fails PROPERTIES WILL_FAIL TRUE)
    foreach(bad IN ITEMS "--autosave-every=0" "--autosave-levels=loud" "--autosave-levels-only")
        string(MAKE_C_IDENTIFIER "${bad}" bad_name)
        add_test(NAME logwerk.demo_autosave_rejects${bad_name}
                 COMMAND logwerk demo --snapshot=80x24 --autosave=${autosave_dir}/bad.txt ${bad})
        set_tests_properties(logwerk.demo_autosave_rejects${bad_name} PROPERTIES WILL_FAIL TRUE)
    endforeach()
    add_test(NAME logwerk.demo_autosave_rejects_an_empty_file COMMAND logwerk demo --snapshot=80x24
                                                                             --autosave=)
    set_tests_properties(logwerk.demo_autosave_rejects_an_empty_file PROPERTIES WILL_FAIL TRUE)
endif()
