/// @file gdb_session.hpp
/// @brief gdb on this machine, driven through its machine interface (gdb_mi.hpp), for logwerk-gui's Debugger window
///        for the Debugger window: the commands logwerk sends, and the state gdb's records tell — whether the program
///        runs or where it stopped and why, its threads, the selected thread's frames, the selected frame's variables,
///        the breakpoints, and gdb's console text.
///
/// @code
///   logw::GdbSession gdb{};
///   gdb.start(debug, line);        // gdb -q --interpreter=mi2 <symbols>, its input a pipe (ChildProcess)
///   gdb.connect(local_port);       // the settings, target remote 127.0.0.1:<port> (the tunnel), the user's
///                                  // commands, a temporary breakpoint at main, continue
///   // every frame of the window:
///   gdb.update();                  // gdb's records since the last call applied; after a stop, the threads, frames
///                                  // and variables are asked for
///   gdb.next(); gdb.insert_breakpoint("crash.c", 12); ...
/// @endcode
/// Threads: one reader (gdb's output, split into lines and parsed into records, queued: at most kMaxMiQueue); the
/// caller — one thread, the window's — calls everything else, update() included. Consumer side.

#ifndef LOGW_TERMINAL_GDB_SESSION_HPP
#define LOGW_TERMINAL_GDB_SESSION_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "logw/terminal/gdb.hpp"
#include "logw/terminal/gdb_mi.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/tail.hpp"  // kMaxTailLineBytes: the longest console line kept.
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw {

/// Limits of GdbSession.
inline constexpr std::size_t kMaxMiQueue{4096U};  ///< Records waiting for update() (more are dropped).
/// Bytes of the records and lines waiting for update(), together (more are dropped): a stalled window cannot make
/// gdb's output pile up past this.
inline constexpr std::size_t kMaxMiQueueBytes{64U * 1024U * 1024U};
inline constexpr std::size_t kMaxConsoleLines{2000U};  ///< gdb's console text kept, in lines (the oldest go).
inline constexpr std::size_t kMaxDebugFrames{256U};    ///< Frames asked for after a stop.
inline constexpr std::size_t kMaxDebugLogLines{256U};  ///< Lines for the logs waiting for take_log_lines().

/// A frame of a thread's stack.
struct DebugFrame final {
    std::uint32_t level{0U};
    std::string function{};  ///< "divide"; "??" when gdb does not know it.
    std::string file{};      ///< As compiled ("crash.c"); empty without line information.
    std::string fullname{};  ///< The file's path as gdb found it (after `set substitute-path`); may be empty.
    std::uint32_t line{0U};  ///< 0 without line information.
    std::string address{};   ///< "0x0000000008001235"
    std::string library{};   ///< The library of a frame without line information (gdb's "from").
};

struct DebugThread final {
    std::string id{};         ///< gdb's thread number ("1").
    std::string target_id{};  ///< "Thread 812.812", "LWP 812".
    std::string name{};       ///< The thread's name, when the system has one.
    bool running{false};
    DebugFrame frame{};  ///< Where it is (its innermost frame), when stopped.
};

struct DebugVariable final {
    std::string name{};
    std::string type{};
    std::string value{};   ///< The value for a simple type; empty for a structure, array or union.
    bool argument{false};  ///< An argument of the function rather than a local.
};

struct DebugBreakpoint final {
    std::string number{};  ///< "1", or "1.2" for one place of a breakpoint at several.
    std::string file{};
    std::string fullname{};
    std::uint32_t line{0U};
    std::string function{};
    std::string location{};  ///< What it was set at ("crash.c:5").
    bool enabled{true};
    std::uint32_t hits{0U};
};

enum class DebugState : std::uint8_t {
    kIdle,      ///< Not started.
    kStarting,  ///< gdb runs; not connected to the program yet.
    kRunning,   ///< The program runs.
    kStopped,   ///< The program is stopped: stop_text() says why, stop_frame() where.
    kExited,    ///< The program ended (exit_text()).
    kEnded,     ///< gdb ended.
};

class GdbSession final {
public:
    GdbSession() noexcept = default;
    /// stop().
    ~GdbSession();
    GdbSession(const GdbSession&) = delete;
    GdbSession(GdbSession&&) = delete;
    GdbSession& operator=(const GdbSession&) = delete;
    GdbSession& operator=(GdbSession&&) = delete;

    /// Starts gdb on this machine — `<gdb> -q --interpreter=mi2 <symbols>` (gdb and symbols as gdb_command_line()
    /// takes them; mi2 for old cross gdbs too) — with a pipe to its input, and its reader.
    /// @param[out] command_line what was run.
    /// @return kOk (state kStarting); kAlreadyRunning; gdb_command_line()'s and ChildProcess::start()'s errors.
    [[nodiscard]] takt::Status start(const DebugSettings& settings, std::string& command_line) noexcept;

    /// Sends, in order: the settings (pagination, confirm, mi-async on, the sysroot), `-target-select remote
    /// 127.0.0.1:<port>`, the settings' commands (as console commands), a temporary breakpoint at main and a
    /// continue — so the program runs to main and stops there (or runs on when gdb finds no main).
    void connect(std::uint16_t port) noexcept;

    // The program, while stopped (Continue, Next, Step, Finish) or running (Pause).
    void continue_running() noexcept;
    void interrupt() noexcept;
    void next() noexcept;
    void step() noexcept;
    void finish() noexcept;

    /// A breakpoint at @p file : @p line (the file as compiled, or this machine's path of it).
    void insert_breakpoint(const std::string& file, std::uint32_t line) noexcept;
    void delete_breakpoint(const std::string& number) noexcept;
    void enable_breakpoint(const std::string& number, bool enabled) noexcept;

    /// Selects a thread (its frames are asked for, then frame 0's variables) or a frame of the selected thread.
    void select_thread(const std::string& id) noexcept;
    void select_frame(std::uint32_t level) noexcept;

    /// A command of gdb's own command line (`-interpreter-exec console`): its text comes in console_lines().
    void console(const std::string& command) noexcept;

    /// Asks gdb to end (`-gdb-exit`), then ends it after a second if it is still there; joins the reader.
    void stop() noexcept;

    /// Any thread: whether gdb (or a program it started) made the connection from 127.0.0.1:@p client_port to
    /// 127.0.0.1:@p server_port (ChildProcess::owns_connection()): a tunnel takes only gdb's.
    [[nodiscard]] bool owns_connection(const std::uint16_t client_port,
                                       const std::uint16_t server_port) const noexcept {
        return gdb_.owns_connection(client_port, server_port);
    }

    /// Applies the records gdb wrote since the last call. @return whether anything the window shows changed.
    bool update() noexcept;

    [[nodiscard]] DebugState state() const noexcept {
        return state_;
    }
    /// Why it stopped: "breakpoint 1", "step", "signal SIGSEGV (Segmentation fault)", "paused", ...
    [[nodiscard]] const std::string& stop_text() const noexcept {
        return stop_text_;
    }
    /// Where it stopped (the stopped thread's innermost frame).
    [[nodiscard]] const DebugFrame& stop_frame() const noexcept {
        return stop_frame_;
    }
    /// How the program ended: "exited normally", "exited with code 3", "killed by SIGKILL".
    [[nodiscard]] const std::string& exit_text() const noexcept {
        return exit_text_;
    }
    [[nodiscard]] const std::vector<DebugThread>& threads() const noexcept {
        return threads_;
    }
    [[nodiscard]] const std::string& thread_id() const noexcept {
        return thread_id_;
    }
    [[nodiscard]] const std::vector<DebugFrame>& frames() const noexcept {
        return frames_;
    }
    [[nodiscard]] std::uint32_t frame_level() const noexcept {
        return frame_level_;
    }
    [[nodiscard]] const std::vector<DebugVariable>& variables() const noexcept {
        return variables_;
    }
    [[nodiscard]] const std::vector<DebugBreakpoint>& breakpoints() const noexcept {
        return breakpoints_;
    }
    /// gdb's console text (its own command line's output, the commands' errors), a line each, the newest last.
    [[nodiscard]] const std::vector<std::string>& console_lines() const noexcept {
        return console_;
    }
    /// How many lines console_lines() has had added so far: it changes whenever one is added, also once the
    /// oldest lines are dropped to keep kMaxConsoleLines (a window follows the newest by it).
    [[nodiscard]] std::uint64_t console_appended() const noexcept {
        return console_appended_;
    }
    /// The lines for the logs since the last call (where the program stopped, how it ended), each with whether it is
    /// a crash (a signal) — the window puts them in the logs as "[gdb] ..." lines.
    struct LogLine final {
        std::string text{};
        bool crash{false};
    };
    [[nodiscard]] std::vector<LogLine> take_log_lines() noexcept;

private:
    enum class Purpose : std::uint8_t {
        kNone,
        kThreads,
        kFrames,
        kVariables,
        kBreakpoint,  ///< -break-insert's answer: a new breakpoint.
        kBreakList,
        kRunToMain,  ///< The temporary breakpoint at main: continue after it, whatever its answer.
        kConsole,
    };
    struct Pending final {
        std::int64_t token{0};
        Purpose purpose{Purpose::kNone};
    };
    void send(Purpose purpose, const std::string& command) noexcept;
    void read_output() noexcept;
    static void take_line(std::string_view line, void* context) noexcept;  // The reader's: one line of gdb's.
    void apply(const MiRecord& record) noexcept;
    void on_stopped(const MiRecord& record) noexcept;
    void on_result(const MiRecord& record, Purpose purpose) noexcept;
    void on_breakpoint(const MiRecord& record, std::uint32_t node) noexcept;
    void ask_where() noexcept;
    /// Empties the threads, frames and variables (the program runs, or a new stop's answers are awaited).
    void forget_where() noexcept;
    void add_console(std::string_view text) noexcept;
    void add_log(std::string text, bool crash) noexcept;
    [[nodiscard]] Purpose take_pending(std::int64_t token) noexcept;

    ChildProcess gdb_{};
    takt::File output_{};
    takt::File input_{};
    std::thread reader_{};
    std::string line_{};     // The reader's unfinished line (at most kMaxMiLineBytes kept).
    std::string sysroot_{};  // start()'s settings, for connect().
    std::vector<std::string> commands_{};
    std::mutex queue_mutex_{};
    std::vector<MiRecord> queue_{};   // Under queue_mutex_: parsed by the reader.
    std::vector<std::string> raw_{};  // Under queue_mutex_: lines that are not MI (gdb's stderr).
    std::uint64_t dropped_{0U};       // Under queue_mutex_.
    std::size_t queued_bytes_{0U};    // Under queue_mutex_: the bytes of queue_ and raw_ (kMaxMiQueueBytes).
    std::atomic<bool> ended_{true};
    std::int64_t next_token_{1};
    std::vector<Pending> pending_{};
    std::string console_partial_{};  // Console text not yet ended by a newline.
    // The state (the caller's thread).
    DebugState state_{DebugState::kIdle};
    std::string stop_text_{};
    DebugFrame stop_frame_{};
    std::string exit_text_{};
    std::vector<DebugThread> threads_{};
    std::string thread_id_{};
    std::vector<DebugFrame> frames_{};
    std::uint32_t frame_level_{0U};
    std::vector<DebugVariable> variables_{};
    std::vector<DebugBreakpoint> breakpoints_{};
    std::vector<std::string> console_{};
    std::uint64_t console_appended_{0U};  // Lines ever added to console_.
    std::vector<LogLine> log_lines_{};
};

}  // namespace logw

#endif  // LOGW_TERMINAL_GDB_SESSION_HPP
