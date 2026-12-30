/// @file remote_browse_job.hpp
/// @brief The server's folders, listed for "File transfer"'s Browse... buttons of the server's side: by SFTP
///        (SshSession::open_sftp(), list_folder()) on a worker thread and a connection of its own, which stays open
///        from one listing to the next while the dialog is open. The window asks for its state every frame.

#ifndef LOGW_GUI_REMOTE_BROWSE_JOB_HPP
#define LOGW_GUI_REMOTE_BROWSE_JOB_HPP

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "command_job.hpp"
#include "logw/terminal/ssh.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

class RemoteBrowseJob final {
public:
    RemoteBrowseJob() noexcept = default;
    /// Cancels what is busy, waits for the worker, then closes the connection.
    ~RemoteBrowseJob();
    RemoteBrowseJob(const RemoteBrowseJob&) = delete;
    RemoteBrowseJob(RemoteBrowseJob&&) = delete;
    RemoteBrowseJob& operator=(const RemoteBrowseJob&) = delete;
    RemoteBrowseJob& operator=(RemoteBrowseJob&&) = delete;

    /// Lists the folder @p path (empty: the home folder) of the server of @p settings on the worker. Without a
    /// connection to that server (user@host:port) it connects first and logs in as FileCopyJob does — the server's
    /// key asked when it is not known (kAskHostKey), the password wiped from @p settings at once, @p remember_password
    /// remembering a typed one after the login — and starts SFTP; a connection that was lost is made again once.
    /// @return kOk (it goes on on the worker); kAlreadyRunning; kNotSupported without libssh2; kInvalidArgument for a
    ///         field (check_login()).
    [[nodiscard]] takt::Status list(SshSettings& settings, bool remember_password, const std::string& path) noexcept;

    /// The answer to kAskHostKey, as CommandJob::answer_host_key().
    void answer_host_key(bool trust, bool remember) noexcept;

    /// Cancels a connection being made, and closes the connection (on the worker, after the listing being made):
    /// the dialog closed. The next list() connects again.
    void disconnect() noexcept;

    /// Whether it is connecting, asking, listing or closing.
    [[nodiscard]] bool busy() const noexcept;

    [[nodiscard]] JobStatus status() const noexcept;

    /// The last list()'s result once it is not busy: kOk; kNotSupported (the server has no SFTP); open_sftp()'s,
    /// list_folder()'s or the login's error; kNotRunning before the first.
    [[nodiscard]] takt::Status result() const noexcept;

    /// Moves the folder of the last list() that worked into @p folder, once. @return whether there was a new one.
    [[nodiscard]] bool take_folder(RemoteFolder& folder) noexcept;

    /// The window calls it every frame: joins a finished worker.
    void tick() noexcept;

private:
    /// The worker: connects with server_ when needed (wiping its password) and lists @p path.
    void run(bool remember_password, const std::string& path) noexcept;
    /// Connects to @p settings' server and starts SFTP; @p note gets login_note()'s words, @p refusal open_ssh()'s.
    [[nodiscard]] takt::Status connect(SshSettings& settings, bool remember_password, std::string& note,
                                       std::string& refusal) noexcept;
    void set_state(JobState state, const std::string& message) noexcept;
    void finish(takt::Status status, const std::string& message) noexcept;
    void close_on_worker() noexcept;

    SshSession session_{};
    // The worker's while busy: the server's settings (a member, not a copy in the worker's lambda, which std::thread
    // would move and leave a short password's bytes behind); the worker wipes its password.
    SshSettings server_{};
    // The worker's while busy (the window reads them only when not): "user@host:port" of the open connection, or "".
    std::string account_{};
    std::thread worker_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> done_{true};
    std::atomic<std::int32_t> answer_{0};  // As CommandJob's.
    mutable std::mutex mutex_{};
    // Under mutex_.
    JobStatus status_{};
    takt::Status result_{takt::Status::kNotRunning};
    RemoteFolder folder_{};
    bool fresh_{false};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_REMOTE_BROWSE_JOB_HPP
