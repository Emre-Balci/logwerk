/// @file debug_job.hpp
/// @brief A debugging run logwerk-gui starts from "Run a command" > "Debug over SSH" (gdb.hpp): gdbserver
///        runs the program on the server, started over SSH as a command whose output logwerk reads; gdb runs here in
///        batch mode and reaches gdbserver, which speaks on its standard input and output, through the connection's
///        tunnel (SshSession::open_stdio_tunnel(); only gdb's own connection is taken: gdb_owns()). Or a core
///        file, copied here from the server and read by gdb with the symbols. The program's lines, gdbserver's and
///        gdb's go into one inbox, which the window drains like any other source.
///
/// Threads: the SSH worker (connect, the host key, log in; then gdbserver's output read — moving the tunnel's bytes
/// as it reads — or the core file copied) and gdb's reader (its output until gdb ends). gdb starts when gdbserver
/// says its port. Stop ends gdb here and the command on the server (TERM, then KILL: gdbserver takes its program
/// with it); when gdb ends by itself (the backtrace written), gdbserver is given kServerGrace to end too.

#ifndef LOGW_GUI_DEBUG_JOB_HPP
#define LOGW_GUI_DEBUG_JOB_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "command_job.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/gdb_session.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/terminal/tail.hpp"
#include "logw/terminal/view.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw::gui {

/// Largest core file copied here (SshSession::receive_file()'s max_bytes).
inline constexpr std::uint64_t kMaxCoreBytes{4294967296U};  // 4 GiB

/// After gdb has ended, how long gdbserver has to end by itself before its command is stopped.
inline constexpr std::chrono::milliseconds kServerGrace{3000};

class DebugJob final {
public:
    /// @param format the window's format file: the program's lines are read by it, as a command's are.
    explicit DebugJob(LineFormat format) noexcept;
    /// stop(), then waits for the workers.
    ~DebugJob();
    DebugJob(const DebugJob&) = delete;
    DebugJob(DebugJob&&) = delete;
    DebugJob& operator=(const DebugJob&) = delete;
    DebugJob& operator=(DebugJob&&) = delete;

    /// Runs @p debug's program under gdbserver on @p server, and gdb here through the tunnel. gdb's command file goes
    /// into @p folder (made when missing). The password is wiped from @p server at once, as CommandJob::start_ssh()
    /// does; an empty one is the remembered one, else ssh-agent's keys.
    /// @return kOk (the run goes on on the worker); kAlreadyRunning; kNotSupported without libssh2;
    ///         kInvalidArgument or kResourceLimit for the server's fields or @p debug (status().message names the
    ///         field: check_debug_settings()); kInvalidArgument for an empty @p folder.
    /// With @p interactive, gdb runs here through its machine interface (GdbSession) instead of in batch mode, for the
    /// Debugger window: session() then drives it from the window's thread (tick() starts it once the tunnel is open,
    /// and applies its records), and the program stops at main.
    [[nodiscard]] takt::Status start_run(SshSettings& server, bool remember_password, const DebugSettings& debug,
                                         const std::string& folder, bool interactive = false) noexcept;

    /// Copies the core file @p remote_core of @p server into @p folder (at most kMaxCoreBytes), then reads it with gdb
    /// here and @p debug's symbols (which a core file needs), sysroot and commands; the program on the server is not
    /// needed.
    /// @return as start_run(); kInvalidArgument for an empty symbols file or a bad @p remote_core.
    [[nodiscard]] takt::Status start_core(SshSettings& server, bool remember_password, const DebugSettings& debug,
                                          const std::string& remote_core, const std::string& folder) noexcept;

    /// The answer to kAskHostKey (as CommandJob's).
    void answer_host_key(bool trust, bool remember) noexcept;

    /// Ends gdb here and the command on the server (or the core file's copy). Does nothing when idle or ended.
    void stop() noexcept;

    [[nodiscard]] bool stopping() const noexcept;
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] JobStatus status() const noexcept;

    /// A core file's copy as it goes (both 0 when none was started).
    [[nodiscard]] const FileTransfer& progress() const noexcept {
        return progress_;
    }

    /// Whether the job is copying a core file (for the progress bar).
    [[nodiscard]] bool copying() const noexcept {
        return copying_.load();
    }

    /// The job's lines, for the view's sources (valid as long as the job).
    [[nodiscard]] ViewSource source() noexcept;

    /// The window calls it every frame: forces gdb when it did not end within a second of stop(), and joins a
    /// finished worker.
    void tick() noexcept;

    /// The levels its lines are read with from the next start on (as CommandJob's).
    void set_levels(const LevelSet& levels) noexcept;

    /// Whether the run (busy or ended) is an interactive one, and its gdb (the window's thread only).
    [[nodiscard]] bool interactive() const noexcept {
        return interactive_;
    }
    [[nodiscard]] GdbSession& session() noexcept {
        return session_gdb_;
    }

    // The workers' line handlers (LineHandler): a line of the server's command and one of gdb's.
    static void server_line(std::string_view line, void* context) noexcept;
    static void gdb_line(std::string_view line, void* context) noexcept;

private:
    [[nodiscard]] takt::Status prepare(const DebugSettings& debug, const std::string& folder) noexcept;
    /// The workers: log in with server_ (wiping its password), then run gdbserver, or copy the core file.
    void run_debug(bool remember_password) noexcept;
    void run_core(bool remember_password, const std::string& remote_core) noexcept;
    /// On the SSH worker, once gdbserver waits for gdb: the tunnel, gdb's command file, gdb and its reader.
    void start_gdb() noexcept;
    /// The tunnel's peer check (TunnelPeerCheck): whether this run's gdb made the connection.
    static bool gdb_owns(std::uint16_t client_port, std::uint16_t server_port, void* context) noexcept;
    /// Starts gdb with @p command_line; its output read on the calling thread (@p here) or on gdb's reader.
    [[nodiscard]] takt::Status launch_gdb(const std::string& command_line, bool here) noexcept;
    void read_gdb() noexcept;
    /// The interactive run's part of tick(): starts gdb once the tunnel is open, applies its records, puts its stops
    /// into the logs, and ends the side that is left when the other has ended.
    void tick_session() noexcept;
    /// Ends gdb (asking first) and joins its reader.
    void end_gdb() noexcept;
    void push(Level level, std::string_view prefix, std::string_view line) noexcept;
    void set_state(JobState state, const std::string& message) noexcept;
    /// The worker's last words: what happened, from what gdb and gdbserver said.
    [[nodiscard]] std::string outcome(const std::string& host, takt::Status status) noexcept;

    LineFormat format_;
    LevelSet next_levels_{};
    bool has_next_levels_{false};
    LineInbox inbox_{};
    bool inbox_ready_{false};
    LineSplitter server_splitter_{kDefaultTailLineBytes};
    LineSplitter gdb_splitter_{kDefaultTailLineBytes};
    GdbLineReader gdb_lines_{};
    SshSession session_{};
    ChildProcess gdb_{};
    takt::File gdb_output_{};
    std::thread worker_{};
    std::thread gdb_reader_{};
    std::atomic<bool> stop_{false};         // The user's Stop.
    std::atomic<bool> stop_server_{false};  // Ends the server's command: Stop, or gdb ended and gdbserver lingers.
    std::atomic<bool> done_{true};
    std::atomic<bool> gdb_done_{true};
    std::atomic<bool> server_done_{true};
    std::atomic<bool> copying_{false};
    std::atomic<std::int32_t> answer_{0};
    std::chrono::steady_clock::time_point stop_time_{};
    bool forced_{false};
    FileTransfer progress_{};
    // The worker's (set before it starts): what to run, where gdb's files go.
    DebugSettings debug_{};
    std::string folder_{};
    // The server's settings (a member, not a copy in the worker's lambda, which std::thread would move and leave a
    // short password's bytes behind); the worker wipes its password.
    SshSettings server_{};
    bool gdb_started_{false};    // The SSH worker started gdb (only it touches this).
    std::int32_t gdb_exit_{-1};  // Written by gdb's reader before gdb_done_.
    bool gdb_missing_{false};    // gdb's shell said it found no such program (127, or 9009 for cmd.exe).
    mutable std::mutex mutex_{};
    JobStatus status_{};
    // Under mutex_: what the lines told.
    std::string stop_line_{};  // gdb's kStop line.
    std::string exit_line_{};  // gdb's "[Inferior 1 (process N) exited ...]" line.
    std::string problem_{};    // Why gdb or the tunnel could not start.
    bool listened_{false};     // gdbserver said it waits for gdb.
    // The interactive run (the window's thread, but local_port_): gdb through its machine interface.
    bool interactive_{false};
    std::atomic<std::uint16_t> local_port_{0U};  // The tunnel's port, set by the SSH worker for tick().
    bool session_started_{false};
    GdbSession session_gdb_{};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_DEBUG_JOB_HPP
