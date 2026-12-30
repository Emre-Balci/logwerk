/// @file file_copy_job.hpp
/// @brief A file logwerk-gui copies to or from another machine by SCP ("File transfer": Upload, Download, and Edit
///        file's copies): on a worker
///        thread and a connection of its own (SshSession::send_file(), receive_file()), so that a command can run
///        meanwhile. The window asks for its state and progress every frame.

#ifndef LOGW_GUI_FILE_COPY_JOB_HPP
#define LOGW_GUI_FILE_COPY_JOB_HPP

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "command_job.hpp"
#include "logw/terminal/ssh.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

enum class CopyDirection : std::uint8_t {
    kUpload,    ///< This machine's file to the server (send_file()).
    kDownload,  ///< The server's file to this machine (receive_file()).
};

/// How far a copy has come.
struct CopyProgress final {
    std::uint64_t copied{0U};  ///< Bytes sent or received.
    std::uint64_t total{0U};   ///< The file's size (0 until the login is done).
    double seconds{0.0};       ///< Since the first byte could be sent (0 before).
    bool copying{false};       ///< The bytes are being sent now (kRunning).
};

class FileCopyJob final {
public:
    FileCopyJob() noexcept = default;
    /// stop(), then waits for the worker.
    ~FileCopyJob();
    FileCopyJob(const FileCopyJob&) = delete;
    FileCopyJob(FileCopyJob&&) = delete;
    FileCopyJob& operator=(const FileCopyJob&) = delete;
    FileCopyJob& operator=(FileCopyJob&&) = delete;

    /// Copies, as @p direction says, the local file @p local_path to @p remote_path on the server of @p settings, or
    /// that server's file @p remote_path to @p local_path (its command is not used), logging in as
    /// CommandJob::start_ssh() does — the password wiped from @p settings at once; an empty one: the remembered
    /// password, else ssh-agent's keys; @p remember_password remembers a typed one after the login.
    /// @param max_bytes a download's largest file (0: any size; SshSession::receive_file()).
    /// @return kOk (the copy goes on on the worker); kAlreadyRunning; kNotSupported without libssh2;
    ///         kInvalidArgument for a field (check_login()), @p remote_path (valid_remote_path()) or an empty
    ///         @p local_path; an upload's local file's errors (it is opened here, to say so before connecting).
    [[nodiscard]] takt::Status start(CopyDirection direction, SshSettings& settings, bool remember_password,
                                     const std::string& local_path, const std::string& remote_path,
                                     std::uint64_t max_bytes) noexcept;

    /// The answer to kAskHostKey, as CommandJob::answer_host_key().
    void answer_host_key(bool trust, bool remember) noexcept;

    /// Cancels the copy: before the login nothing is sent; during it the copy ends after the chunk being sent and
    /// the server keeps an incomplete file. Does nothing when idle or ended.
    void stop() noexcept;

    /// Whether stop() was called and the copy has not ended yet.
    [[nodiscard]] bool stopping() const noexcept;

    /// Whether a copy is busy (connecting, asking, or sending).
    [[nodiscard]] bool busy() const noexcept;

    [[nodiscard]] JobStatus status() const noexcept;

    [[nodiscard]] CopyProgress progress() const noexcept;

    /// How the last copy ended, once it is not busy: kOk when the file was copied; send_file()'s or
    /// receive_file()'s error (kResourceLimit: larger than max_bytes), or the login's; kNotRunning before the
    /// first copy and while one is busy.
    [[nodiscard]] takt::Status result() const noexcept;

    /// The window calls it every frame: joins a finished worker.
    void tick() noexcept;

private:
    /// The worker: logs in with server_ (wiping its password) and copies.
    void run(CopyDirection direction, bool remember_password, const std::string& local_path,
             const std::string& remote_path, std::uint64_t max_bytes) noexcept;
    void set_state(JobState state, const std::string& message) noexcept;
    /// The end of run(): result() becomes @p status, the state kEnded with @p message.
    void finish(takt::Status status, const std::string& message) noexcept;

    SshSession session_{};
    // The worker's while busy: the server's settings (a member, not a copy in the worker's lambda, which std::thread
    // would move and leave a short password's bytes behind); the worker wipes its password.
    SshSettings server_{};
    FileTransfer transfer_{};
    std::thread worker_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> done_{true};
    std::atomic<std::int32_t> answer_{0};  // As CommandJob's.
    mutable std::mutex mutex_{};
    JobStatus status_{};
    takt::Status result_{takt::Status::kNotRunning};  // Under mutex_.
    // Under mutex_: whether sending began, when (MonotonicClock, ns), and when the copy ended (its final speed).
    bool sending_{false};
    std::int64_t started_ns_{0};
    std::int64_t ended_ns_{0};
};

/// @p bytes for people: "512 B", "12.3 KB", "4.0 MB", "1.25 GB" (1 KB = 1024 bytes).
[[nodiscard]] std::string format_bytes(std::uint64_t bytes) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_FILE_COPY_JOB_HPP
