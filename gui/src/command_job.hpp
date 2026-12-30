/// @file command_job.hpp
/// @brief A command logwerk-gui runs and shows: on this machine (ChildProcess) or on another over SSH
///        (SshSession). It runs on a worker thread of its own; the window asks for its state every frame and
///        drains its inbox like any other source.

#ifndef LOGW_GUI_COMMAND_JOB_HPP
#define LOGW_GUI_COMMAND_JOB_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/terminal/tail.hpp"
#include "logw/terminal/view.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw::gui {

enum class JobState : std::uint8_t {
    kIdle,        ///< Never started.
    kConnecting,  ///< SSH: connecting and checking the server's key.
    kAskHostKey,  ///< SSH: the server's key is not in known_hosts; waiting for answer_host_key().
    kRunning,     ///< The command runs; its lines arrive.
    kEnded,       ///< It ended, was stopped, or failed: message() says which.
};

/// What the window shows of a job.
struct JobStatus final {
    JobState state{JobState::kIdle};
    std::string message{};  ///< One line for the user.
    HostKey key{};          ///< kAskHostKey: the key to show.
};

/// @p status in words for the window: the SSH errors as the user meets them ("the login was refused", …).
[[nodiscard]] std::string describe(takt::Status status) noexcept;

/// Under @p mutex: @p status's message becomes @p message unless its state is kEnded (the worker ended meanwhile,
/// and its last word stays). For a job's stop(), which must not overwrite the state the worker just set.
void set_message_unless_ended(std::mutex& mutex, JobStatus& status, const std::string& message) noexcept;

/// clear_password() over the password's whole buffer (its capacity), not only its size: also a moved-from password,
/// whose bytes stay in its small-string buffer with a size of 0, and the end of a buffer a longer value used.
void wipe_password(SshSettings& settings) noexcept;

/// Wipes the password of an SshSettings (wipe_password()) when it goes out of scope: every copy of a password a job
/// makes is wiped on every path, also an early return.
class PasswordWipe final {
public:
    explicit PasswordWipe(SshSettings& settings) noexcept : settings_{&settings} {}
    ~PasswordWipe() {
        wipe_password(*settings_);
    }
    PasswordWipe(const PasswordWipe&) = delete;
    PasswordWipe(PasswordWipe&&) = delete;
    PasswordWipe& operator=(const PasswordWipe&) = delete;
    PasswordWipe& operator=(PasswordWipe&&) = delete;

private:
    SshSettings* settings_;
};

/// What an SSH job knows of its login (open_ssh(), login_note()).
struct SshLogin final {
    std::string account{};      ///< "user@host:port" in the credential store.
    bool typed{false};          ///< A password was typed.
    bool used_saved{false};     ///< The field was empty and the remembered password is used.
    bool remember_host{false};  ///< The user trusted the server's unknown key and asked to remember it.
};

/// An SSH job's steps on its worker before it logs in, shared by CommandJob and FileCopyJob: the remembered password
/// when @p settings has none (credentials.hpp), session.connect(), and the server's key — refused when it changed;
/// when it is not known yet, @p status becomes kAskHostKey with it (under @p mutex) and @p answer is awaited (0: none
/// yet; 1: trust once; 2: trust and remember; 3: refuse) for at most 10 minutes, or until @p stop.
/// @param[out] refusal why it does not go on, when the key was refused (else empty).
/// @return kOk to log in; otherwise the session is closed and the password wiped: connect()'s error, or
///         kPermissionDenied for a refused key.
[[nodiscard]] takt::Status open_ssh(SshSession& session, SshSettings& settings, SshLogin& login, std::mutex& mutex,
                                    JobStatus& status, const std::atomic<std::int32_t>& answer,
                                    const std::atomic<bool>& stop, std::string& refusal) noexcept;

/// After the login (@p logged_in): remembers a typed password if @p remember_password and the login worked, and
/// returns what to add to the job's message: " (password remembered)", " (the password could not be remembered)",
/// " (saved password)", " (with the saved password)", or "".
[[nodiscard]] std::string login_note(const SshLogin& login, bool logged_in, bool remember_password,
                                     const SshSettings& settings) noexcept;

class CommandJob final {
public:
    /// @param format the format file of the window, as tail uses it.
    explicit CommandJob(LineFormat format) noexcept;
    /// stop(), then waits for the worker.
    ~CommandJob();
    CommandJob(const CommandJob&) = delete;
    CommandJob(CommandJob&&) = delete;
    CommandJob& operator=(const CommandJob&) = delete;
    CommandJob& operator=(CommandJob&&) = delete;

    /// Runs @p command on this machine. @return kOk; kAlreadyRunning while a command is busy; kResourceLimit if
    /// the inbox cannot be made; ChildProcess::start()'s errors (also put in the status message).
    [[nodiscard]] takt::Status start_local(const std::string& command) noexcept;

    /// Connects to @p settings over SSH and runs its command; its password is wiped from @p settings at once
    /// (the job keeps its own copy only until the login).
    /// - An empty password: the password remembered for "user@host:port" (credentials.hpp) when there is one, else
    ///   the keys of ssh-agent.
    /// - @p remember_password: after a successful login with a typed password, it is remembered for that account
    ///   (a refused one never is).
    /// @return kOk (the connection goes on on the worker); kAlreadyRunning; kNotSupported without libssh2;
    ///         check_settings()'s kInvalidArgument.
    [[nodiscard]] takt::Status start_ssh(SshSettings& settings, bool remember_password) noexcept;

    /// The answer to kAskHostKey: @p trust goes on (and @p remember adds the key to known_hosts); otherwise the
    /// connection is closed.
    void answer_host_key(bool trust, bool remember) noexcept;

    /// Stops the command: a local one is asked to end (forced if it is still there a second later); over SSH the
    /// command is ended on the server first (TERM, then KILL; SshSession::read()), and then the connection is
    /// closed. Does nothing when idle or ended.
    void stop() noexcept;

    /// Whether stop() was called and the command has not ended yet.
    [[nodiscard]] bool stopping() const noexcept;

    /// Whether a command is busy (connecting, asking, or running).
    [[nodiscard]] bool busy() const noexcept;

    [[nodiscard]] JobStatus status() const noexcept;

    /// The job's lines, for the view's sources (valid as long as the job).
    [[nodiscard]] ViewSource source() noexcept;

    /// The window calls it every frame: forces a local command that did not end within a second of stop(), and
    /// joins a finished worker.
    void tick() noexcept;

    /// The levels its lines are read with (LineFormat::levels) from the next start on; a command already running
    /// keeps the levels it started with. The window's thread.
    void set_levels(const LevelSet& levels) noexcept;

private:
    void run_local() noexcept;
    /// Logs in with server_ (wiping its password) and runs its command.
    void run_ssh(bool remember_password) noexcept;
    void set_state(JobState state, const std::string& message) noexcept;
    [[nodiscard]] takt::Status prepare() noexcept;

    LineFormat format_;
    LevelSet next_levels_{};  // set_levels()'s, given to format_ by prepare() (the worker is joined then).
    bool has_next_levels_{false};
    LineInbox inbox_{};
    LineSplitter splitter_{kDefaultTailLineBytes};
    ChildProcess child_{};
    takt::File output_{};
    SshSession session_{};
    // The worker's while busy: the settings of the SSH command, set before it starts (a member, not a copy in the
    // worker's lambda, which std::thread would move and leave a short password's bytes behind); the worker wipes its
    // password.
    SshSettings server_{};
    std::thread worker_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> done_{true};
    std::atomic<std::int32_t> answer_{0};  // 0: none yet; 1: trust once; 2: trust and remember; 3: refuse.
    std::chrono::steady_clock::time_point stop_time_{};
    bool forced_{false};
    bool ssh_{false};  // The running (or last) command is over SSH.
    bool inbox_ready_{false};
    mutable std::mutex mutex_{};
    JobStatus status_{};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_COMMAND_JOB_HPP
