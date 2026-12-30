/// @file process.hpp
/// @brief A command run on this machine whose output logwerk shows: the system's shell runs it, and its standard
///        output and standard error go into one pipe that the caller reads (with read_stream(), tail.hpp).
///
/// @code
///   logw::ChildProcess child{};
///   takt::File output{};
///   if (takt::is_ok(child.start("make all", output))) {
///       // a reading thread: read_stream(output, splitter, format, inbox, TailOptions{false}, stop) until the
///       // command ends (the pipe then reports its end)
///   }
///   child.terminate();   // to stop it early (any thread)
/// @endcode
/// The platform code is in process_posix.cpp and process_win32.cpp. Consumer side; not for real-time threads.
/// Only the pipe ends meant for a command reach it: a command started while another runs does not hold the other's
/// pipes open (which would keep their ends from being seen).

#ifndef LOGW_TERMINAL_PROCESS_HPP
#define LOGW_TERMINAL_PROCESS_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw {

/// Longest command line, in bytes (cmd.exe's limit is 8191 characters).
inline constexpr std::size_t kMaxCommandBytes{8000U};

/// How long the destructor waits after asking the command to end before it forces it (POSIX).
inline constexpr std::chrono::milliseconds kTerminateGrace{500};

/// One command at a time; start() again after it has ended and been waited for.
class ChildProcess final {
public:
    ChildProcess() noexcept = default;
    /// terminate(), then waits for the command to end (forcing it after kTerminateGrace).
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess(ChildProcess&&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ChildProcess& operator=(ChildProcess&&) = delete;

    /// Runs @p command (UTF-8) with the system's shell — POSIX: `/bin/sh -c command`; Windows: `cmd.exe /d /s /c
    /// "command"` — in the current directory, with standard input empty (/dev/null, NUL) and standard output and
    /// standard error both writing to one pipe whose read end @p output receives (File::adopt()). The command runs
    /// in a group of its own (POSIX: a new process group; Windows: a job object), so that terminate() ends the
    /// programs it starts too.
    /// @return kOk; kInvalidArgument for an empty command, one longer than kMaxCommandBytes, or one with a NUL or
    ///         a line break; kAlreadyRunning if a command is running and was not waited for; kInvalidArgument if
    ///         @p output is open; kSystemError if the pipe or the process could not be made.
    [[nodiscard]] takt::Status start(std::string_view command, takt::File& output) noexcept;

    /// start(), with the command's standard input a pipe whose write end @p input receives (File::adopt()) instead of
    /// an empty one: what is written to @p input, the command reads (gdb's machine interface, gdb_mi.hpp); closing
    /// @p input ends its input. On POSIX, SIGPIPE is ignored in this process from the first call on, so that a write
    /// to a command that has ended fails (EPIPE) rather than ending the program; the commands started get SIGPIPE's
    /// default back before they run.
    /// @return as start(); kInvalidArgument also when @p input is open.
    [[nodiscard]] takt::Status start(std::string_view command, takt::File& output, takt::File& input) noexcept;

    /// Whether a command was started and has not been waited for (it may have ended already).
    [[nodiscard]] bool started() const noexcept {
        const std::lock_guard<std::mutex> lock{mutex_};
        return started_;
    }

    /// Asks the command and the programs it started to end, so that its pipe reaches its end — POSIX: SIGTERM to
    /// its process group, or SIGKILL with @p force; Windows: TerminateJobObject() either way. It does not wait.
    /// Any thread: it may run while another thread reads the output or waits in wait(). Does nothing when no
    /// command is running.
    void terminate(bool force = false) noexcept;

    /// Waits at most @p timeout for the command to end and then releases it (started() becomes false). The thread
    /// that started the command calls it (one at a time).
    /// @return kOk with @p exit_code (POSIX: the exit status, or 128 + the signal; Windows: the exit code);
    ///         kTimeout if it is still running; kNotRunning if none was started.
    [[nodiscard]] takt::Status wait(std::chrono::milliseconds timeout, std::int32_t& exit_code) noexcept;

    /// Any thread: whether the TCP connection from this machine's 127.0.0.1:@p client_port to its
    /// 127.0.0.1:@p server_port was made by the running command or a program it started — Linux: a process of its
    /// process group holds that socket (/proc/net/tcp, /proc/<pid>/fd); Windows: the connection's owner
    /// (GetExtendedTcpTable()) is in its job object. A tunnel takes only gdb's connection this way
    /// (SshSession::set_tunnel_peer_check()). Reads the system's tables: milliseconds, never on a real-time thread.
    /// @return false when no command runs, when the connection is not found, or on a system without these tables.
    [[nodiscard]] bool owns_connection(std::uint16_t client_port, std::uint16_t server_port) const noexcept;

private:
    /// Both start()s: @p input nullptr gives the command an empty standard input.
    [[nodiscard]] takt::Status launch(std::string_view command, takt::File& output, takt::File* input) noexcept;

    mutable std::mutex mutex_{};  // terminate() against wait() releasing the process.
    bool started_{false};
    std::intptr_t process_{-1};  // POSIX: the pid; Windows: the process HANDLE.
    std::intptr_t job_{0};       // Windows: the job object HANDLE; always 0 on POSIX.
};

}  // namespace logw

#endif  // LOGW_TERMINAL_PROCESS_HPP
