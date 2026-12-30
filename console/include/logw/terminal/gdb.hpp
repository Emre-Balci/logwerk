/// @file gdb.hpp
/// @brief Debugging a program on another machine with gdb: gdbserver runs the program
///        there, started over SSH as the command whose output logwerk shows; gdb runs on this machine with the
///        program's symbols and sources; the two talk through the SSH connection: gdbserver speaks gdb's protocol
///        on the command's own standard input and output ("-"), so nothing listens on the server where another
///        user could reach it (SshSession::open_stdio_tunnel(), ssh.hpp). This header is what logwerk tells each of
///        them and what their lines mean: text only, no I/O.
///
/// A debugging run (logwerk-gui's "Debug over SSH", gui/src/debug_job.hpp):
/// @code
///   ssh.command = gdbserver_command(debug);           // run on the server; its standard error is read as text
///   ssh.stdio_tunnel = true;
///   session.set_tunnel_peer_check(&check, &gdb);      // only gdb's connection is taken
///   (ChildProcess::owns_connection())
///   // each line of it: classify_gdbserver_line() → gdbserver's own (kGdbserverPrefix) or the program's output;
///   // is_stdio_ready_line() → gdbserver waits for gdb
///   session.open_stdio_tunnel(local_port);             // this machine's 127.0.0.1:local_port → gdbserver
///   // gdb_run_script(debug, local_port) into a file; ChildProcess::start(gdb_command_line(debug, file, ""), out)
///   // each line of gdb: GdbLineReader::read() → gdb_line_level() and kGdbPrefix
/// @endcode
/// A core file: copied here from the server (SshSession::receive_file()), then gdb_core_script() and
/// gdb_command_line(debug, file, core). Consumer side; not for real-time threads.

#ifndef LOGW_TERMINAL_GDB_HPP
#define LOGW_TERMINAL_GDB_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Limits of DebugSettings.
inline constexpr std::size_t kMaxDebugPathBytes{4096U};       ///< program, folder, symbols, sysroot
inline constexpr std::size_t kMaxDebugArgumentsBytes{4000U};  ///< arguments
inline constexpr std::size_t kMaxDebugToolBytes{1024U};       ///< gdb, gdbserver (command lines)
inline constexpr std::size_t kMaxGdbCommands{32U};            ///< commands
inline constexpr std::size_t kMaxGdbCommandBytes{1024U};      ///< each of commands

/// What the lines are marked with in the logs: gdb's lines and gdbserver's own messages.
inline constexpr std::string_view kGdbPrefix{"[gdb] "};
inline constexpr std::string_view kGdbserverPrefix{"[gdbserver] "};

/// A debugging run, or the reading of a core file.
struct DebugSettings final {
    // On the server.
    std::string program{};    ///< The program to debug: its path on the server (relative: to folder, else home).
    std::string arguments{};  ///< Its arguments, as the server's shell reads them (quotes, $VAR, ...); may be empty.
    std::string folder{};     ///< The folder it runs in; empty: the user's home folder.
    std::string gdbserver{"gdbserver"};  ///< How gdbserver is run there: a command line ("gdbserver",
                                         ///< "/opt/bin/gdbserver", "sudo -n gdbserver"), passed as it is.
    // On this machine.
    std::string gdb{"gdb"};  ///< How gdb is run here: a command line as for "On this machine", passed as it is
                             ///< ("gdb", "gdb-multiarch", "\"C:\\Arm\\bin\\aarch64-none-linux-gnu-gdb.exe\"").
    std::string symbols{};   ///< The program as built here, with its symbols; empty: gdb reads it from the server.
    std::string sysroot{};   ///< A folder here with a copy of the server's libraries; empty: gdb reads them from
                             ///< the server (slower; the first run of a session reads them all).
    std::vector<std::string> commands{};  ///< gdb commands, in order: a run's once gdb is connected, before the
                                          ///< program starts ("monitor ..." works there); a core file's before
                                          ///< it is read (e.g. "set substitute-path /build /home/me/src").
};

/// Checks @p settings for gdbserver_command(), gdb_run_script(), gdb_core_script() and gdb_command_line().
/// @param[out] field the first field that is wrong, by its name in DebugSettings ("program", "arguments", "folder",
///             "gdbserver", "gdb", "symbols", "sysroot", "commands"); empty on kOk. Fields are checked in that order.
/// @return kOk;
///         kInvalidArgument when program, gdbserver or gdb is empty (only spaces counts as empty); when any field or
///         command holds a '\0', '\r' or '\n'; when a command is empty (only spaces counts as empty); when symbols or
///         sysroot holds a '"' or a '%' (they are quoted for this machine's shell: quote_shell_argument());
///         kResourceLimit when program, folder, symbols or sysroot is longer than kMaxDebugPathBytes, arguments
///         longer than kMaxDebugArgumentsBytes, gdb or gdbserver longer than kMaxDebugToolBytes, a command longer
///         than kMaxGdbCommandBytes, or there are more than kMaxGdbCommands commands (field "commands").
[[nodiscard]] takt::Status check_debug_settings(const DebugSettings& settings, std::string& field) noexcept;

/// The shells a command line is written for.
enum class Shell : std::uint8_t {
    kPosix,  ///< /bin/sh (the server's; this machine's on Linux).
    kCmd,    ///< cmd.exe (this machine's on Windows), and the program's own reading of its command line.
};

/// The shell ChildProcess::start() runs commands with on this machine (process.hpp).
#if defined(_WIN32)
inline constexpr Shell kLocalShell{Shell::kCmd};
#else
inline constexpr Shell kLocalShell{Shell::kPosix};
#endif

/// @p text as one argument for @p shell, into @p out (replaced). The examples are raw text, between ` `:
/// - kPosix: in single quotes, each ' written as '\'' : `a b` → `'a b'`; `it's` → `'it'\''s'`; `` → `''`.
/// - kCmd: in double quotes, with the backslashes at its end doubled (so that the closing quote is not escaped):
///   `C:\a b\c.gdb` → `"C:\a b\c.gdb"`; `C:\dir\` → `"C:\dir\\"`; `` → `""`. A '"' or a '%' cannot be quoted for
///   cmd.exe (it expands %NAME% even in quotes): false.
/// - Either: a '\0', '\r' or '\n' in @p text: false.
/// @return true; false (out empty) when @p text cannot be quoted for @p shell.
[[nodiscard]] bool quote_shell_argument(std::string_view text, Shell shell, std::string& out) noexcept;

/// The command run on the server (SshSettings::command, with stdio_tunnel): gdbserver speaking gdb's protocol on
/// its standard input and output ("-"; it then sends the program's output to its standard error, with its own
/// lines), running the program with its arguments in its folder, through `stdbuf -oL` where the server has stdbuf
/// so that the program's output, now a pipe rather than a terminal, still comes line by line (without stdbuf, a
/// program that does not flush writes it in blocks):
///   w=; command -v stdbuf >/dev/null 2>&1 && w='--wrapper stdbuf -oL --'; ↵
///   cd <folder> && exec <gdbserver> $w --once - <program> <arguments>
/// (one line: ↵ only cuts it here)
/// without "cd <folder> && " for an empty folder and without " <arguments>" for empty arguments; folder and program
/// quoted by quote_shell_argument(kPosix) — a folder "~" or starting "~/" as "$HOME" and the rest quoted, so that it
/// is the home folder —, gdbserver and arguments as they are (arguments trimmed of spaces at both ends). `exec`
/// makes gdbserver the session's process, so that stopping the command (SshSession::stop()) stops it.
/// Examples (W is the "w=; … --'; " start):
/// - {program "/opt/app/bin/app", arguments "--config app.conf -v"} →
///   W "exec gdbserver $w --once - '/opt/app/bin/app' --config app.conf -v"
/// - {program "./app", folder "/opt/my app"} → W "cd '/opt/my app' && exec gdbserver $w --once - './app'"
/// - {program "./app", folder "~/my app"} → W "cd \"$HOME\"'/my app' && exec gdbserver $w --once - './app'"
/// - {program "it's", gdbserver "sudo -n /usr/bin/gdbserver", arguments "  a  "} →
///   W "exec sudo -n /usr/bin/gdbserver $w --once - 'it'\''s' a"
/// @pre check_debug_settings(settings) is kOk.
[[nodiscard]] std::string gdbserver_command(const DebugSettings& settings) noexcept;

/// The port in gdbserver's line "Listening on port 2345" (the caller takes the line's '\r's out): exactly that text,
/// then 1 … 5 decimal digits making 1 … 65535, and nothing after them.
/// @return true and @p port; false (port untouched) for any other line: "Listening on port 0", "Listening on port
///         65536", "Listening on port 12a", "Listening on port ", " Listening on port 1", "listening on port 1".
[[nodiscard]] bool parse_listening_port(std::string_view line, std::uint16_t& port) noexcept;

/// Whether @p line (its '\r's taken out) is gdbserver's "Remote debugging using stdio": it waits for gdb on its
/// standard input (gdbserver_command()), so the tunnel can be opened.
[[nodiscard]] bool is_stdio_ready_line(std::string_view line) noexcept;

/// What a line of the server's command output is, in a debugging run.
enum class GdbserverLine : std::uint8_t {
    kProgram,  ///< The program's own output (read by the format file or the guess, as any command's).
    kInfo,     ///< gdbserver telling what it does.
    kError,    ///< gdbserver failing, or the program ended by a signal.
};

/// Sorts a line of the server's command output (its '\r's taken out) by how it begins:
/// - kInfo: "Process " (and the line contains " created; pid = "), "Listening on port ", "Remote debugging from
///   host ", "Child exited with status ", "Killing process(es):", "Detaching from process ", "Remote side has
///   terminated connection", and the line "Exiting" itself.
/// - kError: "Child terminated with signal ", "During startup program ", "Cannot exec ", "Cannot attach to ",
///   "Can't bind address", "Can't open socket", "gdbserver: ".
/// - kProgram: anything else (the empty line too).
/// Examples: "Process /opt/app created; pid = 812" → kInfo; "Process ended" → kProgram; "Exiting" → kInfo;
/// "Exiting now" → kProgram; "gdbserver: Cannot get thread handle for LWP 9: generic error" → kError.
[[nodiscard]] GdbserverLine classify_gdbserver_line(std::string_view line) noexcept;

/// gdb's command file for a debugging run through the tunnel at this machine's 127.0.0.1:@p local_port, one
/// command per line, each ending in '\n', in this order:
///   set pagination off
///   set confirm off
///   set print thread-events off
///   handle all nostop noprint pass
///   handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass
///   set sysroot <sysroot>             (only when sysroot is not empty; each '\' in it written as '/')
///   target remote 127.0.0.1:<local_port>
///   <each of commands, trimmed of spaces at both ends>
///   continue
///   thread apply all bt
/// So the program runs until it ends, or until a crash's signal stops it (other signals reach the program as they
/// would without gdb); then every thread's backtrace. gdb's batch mode then ends gdb, which ends the program.
/// Example: sysroot `C:\sysroot\arm` (raw text), commands {` set substitute-path /build /src `}, port 50123 → the
/// lines (each followed by '\n'): set pagination off / set confirm off / set print thread-events off / handle all
/// nostop noprint pass / handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass / set sysroot
/// C:/sysroot/arm / target remote 127.0.0.1:50123 / set substitute-path /build /src / continue / thread apply all bt
/// (An error in a command ends gdb's reading of the file there: gdb then ends, and so does the program.)
/// @pre check_debug_settings(settings) is kOk; local_port > 0.
[[nodiscard]] std::string gdb_run_script(const DebugSettings& settings, std::uint16_t local_port) noexcept;

/// gdb's command file run before a core file is read (gdb_command_line() gives it with -ix): the first three lines
/// of gdb_run_script(), then "set sysroot <sysroot>" (as there, only when not empty) and the commands (as there).
/// Example: {commands {"set substitute-path /b /s"}} →
///   "set pagination off\nset confirm off\nset print thread-events off\nset substitute-path /b /s\n"
/// @pre sysroot and commands pass check_debug_settings()'s rules (a core file needs no program on the server).
[[nodiscard]] std::string gdb_core_script(const DebugSettings& settings) noexcept;

/// The command line that runs gdb on this machine in batch mode, for ChildProcess::start() (the system's shell):
/// - a run (@p core_path empty): "<gdb> -q -batch -x <script>", then " <symbols>" when symbols is not empty;
/// - a core file: "<gdb> -q -batch -ix <script> -ex \"thread apply all bt\" <symbols> <core>".
/// <gdb> is settings.gdb trimmed of spaces at both ends, as it is; <script> (@p script_path), <symbols> and <core>
/// are quoted by quote_shell_argument(@p shell). Examples, the texts raw between ` `:
/// - kPosix, gdb `gdb-multiarch`, symbols `/home/me/app`, script `/tmp/run.gdb`, no core →
///   `gdb-multiarch -q -batch -x '/tmp/run.gdb' '/home/me/app'`
/// - kPosix, gdb `gdb`, no symbols, script `s.gdb`, no core → `gdb -q -batch -x 's.gdb'`
/// - kPosix, gdb `gdb`, symbols `app`, script `c.gdb`, core `core.12` →
///   `gdb -q -batch -ix 'c.gdb' -ex "thread apply all bt" 'app' 'core.12'`
/// - kCmd, gdb `gdb.exe`, symbols `C:\b\app`, script `C:\t\run.gdb`, no core →
///   `gdb.exe -q -batch -x "C:\t\run.gdb" "C:\b\app"`
/// @param[out] line the command line (empty on error).
/// @return kOk; kInvalidArgument for a core file without symbols (gdb needs the program to read a core), for an empty
///         @p script_path, or a path quote_shell_argument() cannot quote; check_debug_settings()'s errors for gdb and
///         symbols, the only fields it uses (kInvalidArgument or kResourceLimit).
[[nodiscard]] takt::Status gdb_command_line(const DebugSettings& settings, std::string_view script_path,
                                            std::string_view core_path, Shell shell, std::string& line) noexcept;

/// What a line of gdb's output (batch mode) is.
enum class GdbLine : std::uint8_t {
    kSkip,     ///< Empty, or only spaces and tabs: not shown.
    kInfo,     ///< Anything else ("Reading symbols from app...", "[Inferior 1 (process 7) exited normally]").
    kWarning,  ///< Begins with "warning: ".
    kExit,     ///< The program ended with a nonzero code: begins with "[Inferior " and contains ") exited with code ".
    kStop,     ///< The program stopped or ended by a signal: begins with "Program received signal ", "Program
               ///< terminated with signal ", or "Thread " then 1 … 9 digits then " received signal " or " \"" (a
               ///< thread's name, which gdb puts in quotes) and, after the name's closing '"', " received signal ".
    kTrace,    ///< A backtrace: a frame ('#', 1 … 9 digits, then a space: "#0  0x0000 in f (p=0x0) at a.c:5"); a
               ///< thread's heading of "thread apply all bt" ("Thread ", 1 … 9 digits, " (", and the line ends in
               ///< "):"); and the lines just after a kStop line (GdbLineReader).
};

/// Reads gdb's lines in order. After a kStop line, the lines up to the next kSkip line, at most kMaxStopLines of
/// them, are kTrace whatever they hold (where it stopped and its source line, e.g. "0x000055d1 in divide (p=0x0)
/// at crash.c:5" and "5\tstatic int divide(int* p) { return *p + 1; }"); a kSkip line or another kStop line ends that.
/// Rules are tried in this order: kSkip, then the lines after a kStop, then kStop, kTrace, kWarning, kExit, kInfo.
class GdbLineReader final {
public:
    static constexpr std::size_t kMaxStopLines{4U};

    /// The kind of @p line (its '\r's taken out by the caller).
    [[nodiscard]] GdbLine read(std::string_view line) noexcept;

    /// Starts afresh (a new run).
    void reset() noexcept {
        after_stop_ = 0U;
    }

private:
    std::size_t after_stop_{0U};  // Lines still counted as the stop's (kMaxStopLines after a kStop, then fewer).
};

/// The level a line of @p kind is shown with among @p levels (gdb's and gdbserver's lines alike):
/// - kStop: Level::kFatal when @p levels has it, else the highest level in use (levels.at(levels.size() - 1)).
/// - kTrace: Level::kError when in use, else as kStop.
/// - kWarning and kExit: Level::kWarn when in use, else as kTrace.
/// - kInfo and kSkip: Level::kInfo when in use, else levels.default_level().
/// For gdbserver's lines: kInfo as kInfo, kError as kTrace (gdb_line_level(GdbLine::kTrace, levels)).
/// @pre levels.size() > 0
[[nodiscard]] Level gdb_line_level(GdbLine kind, const LevelSet& levels) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_GDB_HPP
