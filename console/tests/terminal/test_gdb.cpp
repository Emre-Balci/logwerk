// gdb.hpp: the server's command, gdbserver's and gdb's lines, gdb's command files and command line.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/terminal/gdb.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

logw::DebugSettings debug_settings() {
    logw::DebugSettings settings{};
    settings.program = "/opt/app";
    return settings;
}

std::string text_of(const std::size_t count, const char character) {
    return std::string(count, character);
}

void expect_settings(const logw::DebugSettings& settings, const takt::Status status,
                     const std::string_view expected_field) {
    std::string field{"junk"};
    CHECK(logw::check_debug_settings(settings, field) == status);
    CHECK(field == expected_field);
}

void expect_quoted(const std::string_view text, const logw::Shell shell, const std::string_view expected) {
    std::string out{"junk"};
    const bool quoted{logw::quote_shell_argument(text, shell, out)};
    CHECK(quoted);
    CHECK(out == expected);
}

void expect_unquotable(const std::string_view text, const logw::Shell shell) {
    std::string out{"junk"};
    const bool quoted{logw::quote_shell_argument(text, shell, out)};
    CHECK(!quoted);
    CHECK(out.empty());
}

/// gdbserver_command()'s start, then @p rest: stdbuf as gdbserver's wrapper where the server has it.
std::string with_w(const std::string_view rest) {
    std::string text{"w=; command -v stdbuf >/dev/null 2>&1 && w='--wrapper stdbuf -oL --'; "};
    text.append(rest);
    return text;
}

void expect_port(const std::string_view line, const bool accepted, const std::uint16_t expected) {
    std::uint16_t port{7U};
    CHECK(logw::parse_listening_port(line, port) == accepted);
    if (accepted) {
        CHECK(port == expected);
    } else {
        CHECK(port == 7U);
    }
}

void expect_gdbserver_line(const std::string_view line, const logw::GdbserverLine expected) {
    CHECK(logw::classify_gdbserver_line(line) == expected);
}

void expect_command_line(const logw::DebugSettings& settings, const std::string_view script,
                         const std::string_view core, const logw::Shell shell, const std::string_view expected) {
    std::string line{"junk"};
    const takt::Status status{logw::gdb_command_line(settings, script, core, shell, line)};
    CHECK(status == takt::Status::kOk);
    CHECK(line == expected);
}

void expect_command_line_error(const logw::DebugSettings& settings, const std::string_view script,
                               const std::string_view core, const logw::Shell shell, const takt::Status expected) {
    std::string line{"junk"};
    const takt::Status status{logw::gdb_command_line(settings, script, core, shell, line)};
    CHECK(status == expected);
    CHECK(line.empty());
}

logw::GdbLine read_one_line(const std::string_view line) {
    logw::GdbLineReader reader{};
    return reader.read(line);
}

}  // namespace

TEST_CASE(gdb_check_settings_basics) {
    expect_settings(logw::DebugSettings{}, takt::Status::kInvalidArgument, "program");
    const logw::DebugSettings settings{debug_settings()};
    expect_settings(settings, takt::Status::kOk, "");

    logw::DebugSettings bad{settings};
    bad.program = "   ";
    expect_settings(bad, takt::Status::kInvalidArgument, "program");
    bad = settings;
    bad.gdbserver.clear();
    expect_settings(bad, takt::Status::kInvalidArgument, "gdbserver");
    bad.gdbserver = "  ";
    expect_settings(bad, takt::Status::kInvalidArgument, "gdbserver");
    bad = settings;
    bad.gdb.clear();
    expect_settings(bad, takt::Status::kInvalidArgument, "gdb");
}

TEST_CASE(gdb_check_settings_bad_text) {
    const logw::DebugSettings settings{debug_settings()};
    logw::DebugSettings bad{settings};
    bad.program = "a\nb";
    expect_settings(bad, takt::Status::kInvalidArgument, "program");
    bad = settings;
    bad.arguments = "a\rb";
    expect_settings(bad, takt::Status::kInvalidArgument, "arguments");
    bad = settings;
    bad.folder = std::string("a\0b", 3U);
    expect_settings(bad, takt::Status::kInvalidArgument, "folder");
    bad = settings;
    bad.symbols = "a\nb";
    expect_settings(bad, takt::Status::kInvalidArgument, "symbols");
    bad = settings;
    bad.sysroot = "x\ry";
    expect_settings(bad, takt::Status::kInvalidArgument, "sysroot");
    bad = settings;
    bad.commands = {"set a\nb"};
    expect_settings(bad, takt::Status::kInvalidArgument, "commands");
    bad = settings;
    bad.gdb = "gdb\n";
    expect_settings(bad, takt::Status::kInvalidArgument, "gdb");

    bad = settings;
    bad.commands = {""};
    expect_settings(bad, takt::Status::kInvalidArgument, "commands");
    bad.commands = {"   "};
    expect_settings(bad, takt::Status::kInvalidArgument, "commands");

    bad = settings;
    bad.symbols = R"(C:\my "app")";
    expect_settings(bad, takt::Status::kInvalidArgument, "symbols");
    bad.symbols = "100%";
    expect_settings(bad, takt::Status::kInvalidArgument, "symbols");
    bad = settings;
    bad.sysroot = "C:\\%root%";
    expect_settings(bad, takt::Status::kInvalidArgument, "sysroot");
    // A '%' is fine where cmd.exe does not see it.
    bad = settings;
    bad.arguments = "100%";
    expect_settings(bad, takt::Status::kOk, "");
}

TEST_CASE(gdb_check_settings_limits) {
    const logw::DebugSettings settings{debug_settings()};
    logw::DebugSettings sized{settings};
    const std::string largest_path{text_of(logw::kMaxDebugPathBytes, 'a')};

    sized.program = largest_path;
    expect_settings(sized, takt::Status::kOk, "");
    sized.program = largest_path + "a";
    expect_settings(sized, takt::Status::kResourceLimit, "program");
    sized = settings;
    sized.folder = text_of(logw::kMaxDebugPathBytes + 1U, 'a');
    expect_settings(sized, takt::Status::kResourceLimit, "folder");
    sized = settings;
    sized.symbols = text_of(logw::kMaxDebugPathBytes + 1U, 'a');
    expect_settings(sized, takt::Status::kResourceLimit, "symbols");
    sized = settings;
    sized.sysroot = text_of(logw::kMaxDebugPathBytes + 1U, 'a');
    expect_settings(sized, takt::Status::kResourceLimit, "sysroot");
    sized = settings;
    sized.arguments = text_of(logw::kMaxDebugArgumentsBytes, 'a');
    expect_settings(sized, takt::Status::kOk, "");
    sized.arguments = text_of(logw::kMaxDebugArgumentsBytes + 1U, 'a');
    expect_settings(sized, takt::Status::kResourceLimit, "arguments");
    sized = settings;
    sized.gdb = text_of(logw::kMaxDebugToolBytes, 'g');
    expect_settings(sized, takt::Status::kOk, "");
    sized.gdb = text_of(logw::kMaxDebugToolBytes + 1U, 'g');
    expect_settings(sized, takt::Status::kResourceLimit, "gdb");
    sized = settings;
    sized.gdbserver = text_of(logw::kMaxDebugToolBytes + 1U, 'g');
    expect_settings(sized, takt::Status::kResourceLimit, "gdbserver");

    sized = settings;
    sized.commands.assign(logw::kMaxGdbCommands, "info threads");
    expect_settings(sized, takt::Status::kOk, "");
    sized.commands.assign(logw::kMaxGdbCommands + 1U, "info threads");
    expect_settings(sized, takt::Status::kResourceLimit, "commands");
    sized = settings;
    sized.commands = {text_of(logw::kMaxGdbCommandBytes, 'x')};
    expect_settings(sized, takt::Status::kOk, "");
    sized.commands = {text_of(logw::kMaxGdbCommandBytes + 1U, 'x')};
    expect_settings(sized, takt::Status::kResourceLimit, "commands");
}

TEST_CASE(gdb_check_settings_field_order) {
    logw::DebugSettings settings{};
    settings.gdb.clear();
    expect_settings(settings, takt::Status::kInvalidArgument, "program");
}

TEST_CASE(gdb_quote_posix) {
    expect_quoted("a b", logw::Shell::kPosix, "'a b'");
    expect_quoted("it's", logw::Shell::kPosix, "'it'\\''s'");
    expect_quoted("", logw::Shell::kPosix, "''");
    expect_quoted("/opt/app", logw::Shell::kPosix, "'/opt/app'");
    expect_quoted("x%y", logw::Shell::kPosix, "'x%y'");
    expect_quoted("say \"hi\"", logw::Shell::kPosix, "'say \"hi\"'");
    expect_unquotable("a\nb", logw::Shell::kPosix);
    expect_unquotable(std::string("a\0b", 3U), logw::Shell::kPosix);
}

TEST_CASE(gdb_quote_cmd) {
    expect_quoted("C:\\a b\\c.gdb", logw::Shell::kCmd, R"("C:\a b\c.gdb")");
    expect_quoted("C:\\dir\\", logw::Shell::kCmd, R"("C:\dir\\")");
    expect_quoted(R"(C:\d\\)", logw::Shell::kCmd, R"("C:\d\\\\")");
    expect_quoted("", logw::Shell::kCmd, "\"\"");
    expect_quoted("a&b", logw::Shell::kCmd, "\"a&b\"");
    expect_unquotable("a\"b", logw::Shell::kCmd);
    expect_unquotable("100%", logw::Shell::kCmd);
    expect_unquotable("a\rb", logw::Shell::kCmd);
}

TEST_CASE(gdb_gdbserver_command_examples) {
    logw::DebugSettings settings{debug_settings()};
    settings.program = "/opt/app/bin/app";
    settings.arguments = "--config app.conf -v";
    CHECK(logw::gdbserver_command(settings) ==
          with_w("exec gdbserver $w --once - '/opt/app/bin/app' --config app.conf -v"));

    settings = debug_settings();
    settings.program = "./app";
    settings.folder = "/opt/my app";
    CHECK(logw::gdbserver_command(settings) == with_w("cd '/opt/my app' && exec gdbserver $w --once - './app'"));

    settings = debug_settings();
    settings.program = "./app";
    settings.folder = "~/my app";
    CHECK(logw::gdbserver_command(settings) == with_w("cd \"$HOME\"'/my app' && exec gdbserver $w --once - './app'"));

    settings = debug_settings();
    settings.program = "it's";
    settings.gdbserver = "sudo -n /usr/bin/gdbserver";
    settings.arguments = "  a  ";
    CHECK(logw::gdbserver_command(settings) == with_w("exec sudo -n /usr/bin/gdbserver $w --once - 'it'\\''s' a"));
}

TEST_CASE(gdb_gdbserver_command_without_arguments_or_with_a_folder) {
    logw::DebugSettings settings{debug_settings()};
    settings.arguments = "   ";
    CHECK(logw::gdbserver_command(settings) == with_w("exec gdbserver $w --once - '/opt/app'"));

    settings.folder = "it's";
    CHECK(logw::gdbserver_command(settings) == with_w("cd 'it'\\''s' && exec gdbserver $w --once - '/opt/app'"));

    settings.folder = "~";
    CHECK(logw::gdbserver_command(settings) == with_w("cd \"$HOME\" && exec gdbserver $w --once - '/opt/app'"));

    // Only "~" itself or "~/…" is the home folder: "~user" and "a~" are quoted as they are.
    settings.folder = "~user";
    CHECK(logw::gdbserver_command(settings) == with_w("cd '~user' && exec gdbserver $w --once - '/opt/app'"));
}

TEST_CASE(gdb_stdio_ready_line) {
    CHECK(logw::is_stdio_ready_line("Remote debugging using stdio"));
    CHECK(!logw::is_stdio_ready_line("Remote debugging using stdio "));
    CHECK(!logw::is_stdio_ready_line("Listening on port 2345"));
    CHECK(!logw::is_stdio_ready_line(""));
    CHECK(logw::classify_gdbserver_line("Remote debugging using stdio") == logw::GdbserverLine::kInfo);
    CHECK(logw::classify_gdbserver_line("stdin/stdout redirected") == logw::GdbserverLine::kInfo);
}

TEST_CASE(gdb_parse_listening_port_accepts) {
    expect_port("Listening on port 2345", true, 2345U);
    expect_port("Listening on port 1", true, 1U);
    expect_port("Listening on port 65535", true, 65535U);
    expect_port("Listening on port 00080", true, 80U);
}

TEST_CASE(gdb_parse_listening_port_rejects) {
    expect_port("Listening on port 0", false, 0U);
    expect_port("Listening on port 65536", false, 0U);
    expect_port("Listening on port 123456", false, 0U);
    expect_port("Listening on port 12a", false, 0U);
    expect_port("Listening on port ", false, 0U);
    expect_port(" Listening on port 1", false, 0U);
    expect_port("listening on port 1", false, 0U);
    expect_port("Listening on port 1 ", false, 0U);
    expect_port("Listening on port -1", false, 0U);
    expect_port("Listening on port +1", false, 0U);
    expect_port("", false, 0U);
}

TEST_CASE(gdb_classify_gdbserver_info) {
    expect_gdbserver_line("Process /opt/app created; pid = 812", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Listening on port 2345", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Remote debugging from host 127.0.0.1, port 57312", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Child exited with status 0", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Killing process(es): 812", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Detaching from process 812", logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Remote side has terminated connection.  GDBserver will reopen the connection.",
                          logw::GdbserverLine::kInfo);
    expect_gdbserver_line("Exiting", logw::GdbserverLine::kInfo);
}

TEST_CASE(gdb_classify_gdbserver_error_and_program) {
    expect_gdbserver_line("Child terminated with signal = 0xb (SIGSEGV)", logw::GdbserverLine::kError);
    expect_gdbserver_line("During startup program exited with code 127.", logw::GdbserverLine::kError);
    expect_gdbserver_line("Cannot exec ./app: No such file or directory.", logw::GdbserverLine::kError);
    expect_gdbserver_line("Cannot attach to process 12: Operation not permitted (1)", logw::GdbserverLine::kError);
    expect_gdbserver_line("Can't bind address: Address already in use.", logw::GdbserverLine::kError);
    expect_gdbserver_line("Can't open socket: Permission denied.", logw::GdbserverLine::kError);
    expect_gdbserver_line("gdbserver: Cannot get thread handle for LWP 9: generic error", logw::GdbserverLine::kError);

    expect_gdbserver_line("Process ended", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("Exiting now", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("INFO starting 3", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("  Listening on port 1", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("processing", logw::GdbserverLine::kProgram);
    expect_gdbserver_line("exiting", logw::GdbserverLine::kProgram);
}

TEST_CASE(gdb_run_script_example) {
    logw::DebugSettings settings{debug_settings()};
    settings.sysroot = "C:\\sysroot\\arm";
    settings.commands = {" set substitute-path /build /src "};
    const std::string expected{
        "set pagination off\n"
        "set confirm off\n"
        "set print thread-events off\n"
        "handle all nostop noprint pass\n"
        "handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass\n"
        "set sysroot C:/sysroot/arm\n"
        "target remote 127.0.0.1:50123\n"
        "set substitute-path /build /src\n"
        "continue\n"
        "thread apply all bt\n"};
    CHECK(logw::gdb_run_script(settings, 50123U) == expected);
}

TEST_CASE(gdb_run_script_port_one) {
    const logw::DebugSettings settings{debug_settings()};
    const std::string expected{
        "set pagination off\n"
        "set confirm off\n"
        "set print thread-events off\n"
        "handle all nostop noprint pass\n"
        "handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass\n"
        "target remote 127.0.0.1:1\n"
        "continue\n"
        "thread apply all bt\n"};
    CHECK(logw::gdb_run_script(settings, 1U) == expected);
}

TEST_CASE(gdb_run_script_commands_come_before_continue) {
    logw::DebugSettings settings{debug_settings()};
    settings.commands = {"monitor set libthread-db-search-path /nonexistent", "info sharedlibrary"};
    const std::string expected{
        "set pagination off\n"
        "set confirm off\n"
        "set print thread-events off\n"
        "handle all nostop noprint pass\n"
        "handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass\n"
        "target remote 127.0.0.1:65535\n"
        "monitor set libthread-db-search-path /nonexistent\n"
        "info sharedlibrary\n"
        "continue\n"
        "thread apply all bt\n"};
    CHECK(logw::gdb_run_script(settings, 65535U) == expected);
}

TEST_CASE(gdb_core_script_examples) {
    logw::DebugSettings settings{};
    settings.commands = {"set substitute-path /b /s"};
    CHECK(logw::gdb_core_script(settings) ==
          "set pagination off\nset confirm off\nset print thread-events off\nset substitute-path /b /s\n");
    settings = logw::DebugSettings{};
    settings.sysroot = "/srv/root";
    CHECK(logw::gdb_core_script(settings) ==
          "set pagination off\nset confirm off\nset print thread-events off\nset sysroot /srv/root\n");
}

TEST_CASE(gdb_command_line_examples) {
    logw::DebugSettings settings{debug_settings()};
    settings.gdb = "gdb-multiarch";
    settings.symbols = "/home/me/app";
    expect_command_line(settings, "/tmp/run.gdb", "", logw::Shell::kPosix,
                        "gdb-multiarch -q -batch -x '/tmp/run.gdb' '/home/me/app'");

    settings = debug_settings();
    settings.symbols.clear();
    expect_command_line(settings, "s.gdb", "", logw::Shell::kPosix, "gdb -q -batch -x 's.gdb'");

    settings.symbols = "app";
    expect_command_line(settings, "c.gdb", "core.12", logw::Shell::kPosix,
                        "gdb -q -batch -ix 'c.gdb' -ex \"thread apply all bt\" 'app' 'core.12'");

    settings.gdb = "gdb.exe";
    settings.symbols = "C:\\b\\app";
    expect_command_line(settings, "C:\\t\\run.gdb", "", logw::Shell::kCmd,
                        R"(gdb.exe -q -batch -x "C:\t\run.gdb" "C:\b\app")");
    expect_command_line(settings, "C:\\t\\c.gdb", "C:\\t\\core", logw::Shell::kCmd,
                        "gdb.exe -q -batch -ix \"C:\\t\\c.gdb\" -ex \"thread apply all bt\" \"C:\\b\\app\" "
                        "\"C:\\t\\core\"");

    settings = debug_settings();
    settings.gdb = "  gdb  ";
    expect_command_line(settings, "s.gdb", "", logw::Shell::kPosix, "gdb -q -batch -x 's.gdb'");
}

TEST_CASE(gdb_command_line_errors) {
    logw::DebugSettings settings{debug_settings()};
    settings.symbols.clear();
    expect_command_line_error(settings, "c.gdb", "core", logw::Shell::kPosix, takt::Status::kInvalidArgument);
    expect_command_line_error(settings, "", "", logw::Shell::kPosix, takt::Status::kInvalidArgument);
    expect_command_line_error(settings, "C:\\100%\\s.gdb", "", logw::Shell::kCmd, takt::Status::kInvalidArgument);
    expect_command_line_error(settings, "a\nb", "", logw::Shell::kPosix, takt::Status::kInvalidArgument);
    settings.gdb.clear();
    expect_command_line_error(settings, "s.gdb", "", logw::Shell::kPosix, takt::Status::kInvalidArgument);
    settings.gdb = text_of(logw::kMaxDebugToolBytes + 1U, 'g');
    expect_command_line_error(settings, "s.gdb", "", logw::Shell::kPosix, takt::Status::kResourceLimit);
}

TEST_CASE(gdb_command_line_needs_no_program_on_the_server) {
    logw::DebugSettings settings{};
    settings.gdb = "gdb";
    expect_command_line(settings, "s.gdb", "", logw::Shell::kPosix, "gdb -q -batch -x 's.gdb'");
}

TEST_CASE(gdb_reader_sequence_a) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("0x00007fffff7b1100 in _start () from /lib64/ld-linux-x86-64.so.2") == logw::GdbLine::kInfo);
    CHECK(reader.read("libthread-db-search-path set to `/nonexistent'") == logw::GdbLine::kInfo);
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("Thread 1 \"crash\" received signal SIGSEGV, Segmentation fault.") == logw::GdbLine::kStop);
    CHECK(reader.read("0x0000000008001235 in divide (p=0x0) at crash.c:5") == logw::GdbLine::kTrace);
    CHECK(reader.read("5\tstatic int divide(int* p) { return *p + 1; }") == logw::GdbLine::kTrace);
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("Thread 2 (Thread 31542.31548):") == logw::GdbLine::kTrace);
    CHECK(reader.read("#0  0x00007fffff65d23f in __GI___clock_nanosleep (clock_id=clock_id@entry=0) at "
                      "clock_nanosleep.c:78") == logw::GdbLine::kTrace);
    CHECK(reader.read("#5  0x00007fffff69f353 in clone () at ../sysdeps/unix/sysv/linux/x86_64/clone.S:95") ==
          logw::GdbLine::kTrace);
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("Thread 1 (Thread 31542.31542):") == logw::GdbLine::kTrace);
    CHECK(reader.read("#1  0x00000000080012e6 in main (argc=3, argv=0x7ffffffed678) at crash.c:12") ==
          logw::GdbLine::kTrace);
    CHECK(reader.read("[Inferior 1 (process 31542) killed]") == logw::GdbLine::kInfo);
}

TEST_CASE(gdb_reader_sequence_b) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("Program received signal SIGABRT, Aborted.") == logw::GdbLine::kStop);
    CHECK(reader.read("__GI_raise (sig=sig@entry=6) at ../sysdeps/unix/sysv/linux/raise.c:50") ==
          logw::GdbLine::kTrace);
    CHECK(reader.read("50\t../sysdeps/unix/sysv/linux/raise.c: No such file or directory.") == logw::GdbLine::kTrace);
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("Thread 1 (Thread 30729.30729):") == logw::GdbLine::kTrace);
    CHECK(reader.read("#2  0x00000000080011b1 in main () at exit3.c:3") == logw::GdbLine::kTrace);
}

TEST_CASE(gdb_reader_sequence_c) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("Core was generated by `./crash a b'.") == logw::GdbLine::kInfo);
    CHECK(reader.read("Program terminated with signal SIGSEGV, Segmentation fault.") == logw::GdbLine::kStop);
    CHECK(reader.read("#0  0x000055555555513d in divide (p=0x0) at crash.c:5") == logw::GdbLine::kTrace);
    CHECK(reader.read("5\tstatic int divide(int* p) { return *p + 1; }") == logw::GdbLine::kTrace);
    CHECK(reader.read("[Current thread is 1 (Thread 0x7ffff7d89740 (LWP 1234))]") == logw::GdbLine::kTrace);
    CHECK(reader.read("") == logw::GdbLine::kSkip);
    CHECK(reader.read("warning: Could not load shared library symbols for 2 libraries, e.g. /lib/libc.so.6.") ==
          logw::GdbLine::kWarning);
}

TEST_CASE(gdb_reader_stop_window) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("Program received signal SIGSEGV, Segmentation fault.") == logw::GdbLine::kStop);
    CHECK(reader.read("a") == logw::GdbLine::kTrace);
    CHECK(reader.read("b") == logw::GdbLine::kTrace);
    CHECK(reader.read("c") == logw::GdbLine::kTrace);
    CHECK(reader.read("d") == logw::GdbLine::kTrace);
    CHECK(reader.read("e") == logw::GdbLine::kInfo);
}

TEST_CASE(gdb_reader_another_stop_ends_the_window) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("Program received signal SIGSEGV, Segmentation fault.") == logw::GdbLine::kStop);
    CHECK(reader.read("x") == logw::GdbLine::kTrace);
    CHECK(reader.read("Thread 2 \"w\" received signal SIGBUS, Bus error.") == logw::GdbLine::kStop);
    CHECK(reader.read("y") == logw::GdbLine::kTrace);
}

TEST_CASE(gdb_reader_reset) {
    logw::GdbLineReader reader{};
    CHECK(reader.read("Program received signal SIGSEGV, Segmentation fault.") == logw::GdbLine::kStop);
    reader.reset();
    CHECK(reader.read("x") == logw::GdbLine::kInfo);
}

TEST_CASE(gdb_reader_single_lines) {
    CHECK(read_one_line("warning: File transfers from remote targets can be slow.") == logw::GdbLine::kWarning);
    CHECK(read_one_line("Warning: something") == logw::GdbLine::kInfo);
    CHECK(read_one_line("[Inferior 1 (process 30714) exited normally]") == logw::GdbLine::kInfo);
    CHECK(read_one_line("[Inferior 1 (process 30714) exited with code 03]") == logw::GdbLine::kExit);
    CHECK(read_one_line("[Inferior 2 (process 9) exited with code 1]") == logw::GdbLine::kExit);
    CHECK(read_one_line("   \t ") == logw::GdbLine::kSkip);
    CHECK(read_one_line("Reading symbols from ./crash...") == logw::GdbLine::kInfo);
    CHECK(read_one_line("#12 0x1 in f ()") == logw::GdbLine::kTrace);
    CHECK(read_one_line("#x not a frame") == logw::GdbLine::kInfo);
    CHECK(read_one_line("#1x") == logw::GdbLine::kInfo);
    CHECK(read_one_line("#") == logw::GdbLine::kInfo);
    CHECK(read_one_line("#3") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Thread 12 (LWP 77):") == logw::GdbLine::kTrace);
    CHECK(read_one_line("Thread 12 (LWP 77)") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Thread x (LWP 77):") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Thread 1234567890 (LWP 1):") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Thread 3 received signal SIGBUS, Bus error.") == logw::GdbLine::kStop);
    CHECK(read_one_line("Thread 2 \"worker one\" received signal SIGFPE, Arithmetic exception.") ==
          logw::GdbLine::kStop);
    CHECK(read_one_line("Thread 2 \"worker\" got signal") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Thread 2 \"unclosed received signal SIGSEGV") == logw::GdbLine::kInfo);
    CHECK(read_one_line("Program received signal SIGSEGV") == logw::GdbLine::kStop);
    CHECK(read_one_line("program received signal SIGSEGV") == logw::GdbLine::kInfo);
}

TEST_CASE(gdb_line_level_builtin) {
    const logw::LevelSet& levels{logw::builtin_levels()};
    CHECK(logw::gdb_line_level(logw::GdbLine::kStop, levels) == logw::Level::kFatal);
    CHECK(logw::gdb_line_level(logw::GdbLine::kTrace, levels) == logw::Level::kError);
    CHECK(logw::gdb_line_level(logw::GdbLine::kWarning, levels) == logw::Level::kWarn);
    CHECK(logw::gdb_line_level(logw::GdbLine::kExit, levels) == logw::Level::kWarn);
    CHECK(logw::gdb_line_level(logw::GdbLine::kInfo, levels) == logw::Level::kInfo);
    CHECK(logw::gdb_line_level(logw::GdbLine::kSkip, levels) == logw::Level::kInfo);
}

TEST_CASE(gdb_line_level_with_removed_levels) {
    logw::LevelSet levels{};
    std::size_t error_line{0U};
    CHECK(logw::parse_levels("level = DEBUG\nlevel = INFO\nlevel = WARN\n", levels, error_line) == takt::Status::kOk);
    CHECK(logw::gdb_line_level(logw::GdbLine::kStop, levels) == logw::Level::kWarn);
    CHECK(logw::gdb_line_level(logw::GdbLine::kTrace, levels) == logw::Level::kWarn);
    CHECK(logw::gdb_line_level(logw::GdbLine::kWarning, levels) == logw::Level::kWarn);
    CHECK(logw::gdb_line_level(logw::GdbLine::kInfo, levels) == logw::Level::kInfo);
}

TEST_CASE(gdb_line_level_with_custom_levels) {
    logw::LevelSet levels{};
    std::size_t error_line{0U};
    CHECK(logw::parse_levels("level = DEBUG\nlevel = NOTICE\nlevel = AUDIT\ndefault = NOTICE\n", levels, error_line) ==
          takt::Status::kOk);
    CHECK(logw::gdb_line_level(logw::GdbLine::kStop, levels) == logw::custom_level(1U));
    CHECK(logw::gdb_line_level(logw::GdbLine::kTrace, levels) == logw::custom_level(1U));
    CHECK(logw::gdb_line_level(logw::GdbLine::kWarning, levels) == logw::custom_level(1U));
    CHECK(logw::gdb_line_level(logw::GdbLine::kInfo, levels) == logw::custom_level(0U));
}
