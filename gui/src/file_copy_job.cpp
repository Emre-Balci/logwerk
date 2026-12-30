/// @file file_copy_job.cpp
/// @brief A file logwerk-gui copies to another machine by SCP: see file_copy_job.hpp.

#include "file_copy_job.hpp"

#include <array>
#include <cstdio>
#include <string>
#include <utility>

#include "takt/file/file.hpp"
#include "takt/time/clock.hpp"

namespace logw::gui {
namespace {

/// Now on the monotonic clock, in nanoseconds.
std::int64_t now_ns() noexcept {
    return takt::MonotonicClock::now().time_since_epoch().count();
}

/// The file's name: the part of @p path after its last '/' or '\'.
std::string file_name(const std::string& path) noexcept {
    const std::size_t separator{path.find_last_of("/\\")};
    return (separator == std::string::npos) ? path : path.substr(separator + 1U);
}

}  // namespace

std::string format_bytes(const std::uint64_t bytes) noexcept {
    constexpr std::array<const char*, 4U> kUnits{{"KB", "MB", "GB", "TB"}};
    if (bytes < 1024U) {
        return std::to_string(bytes) + " B";
    }
    double value{static_cast<double>(bytes) / 1024.0};
    std::size_t unit{0U};
    // Bounded by the units: at most three more divisions.
    while ((value >= 1024.0) && ((unit + 1U) < kUnits.size())) {
        value /= 1024.0;
        ++unit;
    }
    std::array<char, 32U> text{};
    const int written{
        std::snprintf(text.data(), text.size(), (value < 10.0) ? "%.2f %s" : "%.1f %s", value, kUnits[unit])};
    return (written > 0) ? std::string{text.data()} : std::string{};
}

FileCopyJob::~FileCopyJob() {
    stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    wipe_password(server_);
}

takt::Status FileCopyJob::start(const CopyDirection direction, SshSettings& settings, const bool remember_password,
                                const std::string& local_path, const std::string& remote_path,
                                const std::uint64_t max_bytes) noexcept {
    takt::Status status{ssh_supported() ? check_login(settings) : takt::Status::kNotSupported};
    std::string message{};
    if (takt::is_ok(status) && !valid_remote_path(remote_path)) {
        status = takt::Status::kInvalidArgument;
        message = "cannot copy: check the server's path (" + remote_path + ")";
    }
    if (takt::is_ok(status) && local_path.empty()) {
        status = takt::Status::kInvalidArgument;
        message = "cannot copy: choose where to save it";
    }
    if (takt::is_ok(status) && busy()) {
        status = takt::Status::kAlreadyRunning;
    }
    if (takt::is_ok(status) && (direction == CopyDirection::kDownload)) {
        // The folder it goes into must be there (checked here, so that it is not taken for the server's error).
        const std::size_t separator{local_path.find_last_of("/\\")};
        const std::string folder{(separator == std::string::npos) ? std::string{} : local_path.substr(0U, separator)};
        const takt::Result<bool> exists{takt::file_exists(folder.c_str())};
        if (!folder.empty() && (!exists.has_value() || !exists.value())) {
            status = takt::Status::kNotFound;
            message = "cannot copy: the folder " + folder + " was not found";
        }
    }
    if (takt::is_ok(status) && (direction == CopyDirection::kUpload)) {
        // The local file is checked here, so that its errors are not taken for the server's.
        takt::File file{};
        const takt::Status opened{file.open(local_path.c_str(), takt::FileOptions{})};
        static_cast<void>(file.close());
        if (!takt::is_ok(opened)) {
            status = opened;
            message = "cannot read " + local_path + ": " + std::string{takt::to_string(opened)};
        }
    }
    if (takt::is_ok(status)) {
        if (worker_.joinable()) {
            worker_.join();
        }
        stop_.store(false);
        answer_.store(0);
        transfer_.copied.store(0U);
        transfer_.total.store(0U);
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            sending_ = false;
            result_ = takt::Status::kNotRunning;
        }
        set_state(JobState::kConnecting, "connecting to " + settings.host + " ...");
        done_.store(false);
        server_ = settings;  // The worker is joined (above); it wipes this copy's password.
        worker_ = std::thread{[this, direction, remember_password, local_path, remote_path, max_bytes]() noexcept {
            run(direction, remember_password, local_path, remote_path, max_bytes);
        }};
    } else if (status != takt::Status::kAlreadyRunning) {
        set_state(JobState::kEnded, message.empty() ? ("cannot copy: " + describe(status)) : message);
    } else {
        // Busy: the running copy keeps its status.
    }
    clear_password(settings);
    return status;
}

void FileCopyJob::answer_host_key(const bool trust, const bool remember) noexcept {
    answer_.store(trust ? (remember ? 2 : 1) : 3);
}

void FileCopyJob::stop() noexcept {
    if (busy() && !stop_.load()) {
        stop_.store(true);
        session_.stop();
        set_message_unless_ended(mutex_, status_, "cancelling the copy ...");
    }
}

bool FileCopyJob::stopping() const noexcept {
    return busy() && stop_.load();
}

bool FileCopyJob::busy() const noexcept {
    return !done_.load();
}

JobStatus FileCopyJob::status() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return status_;
}

CopyProgress FileCopyJob::progress() const noexcept {
    CopyProgress progress{};
    progress.copied = transfer_.copied.load();
    progress.total = transfer_.total.load();
    const std::lock_guard<std::mutex> lock{mutex_};
    progress.copying = sending_ && (status_.state == JobState::kRunning);
    if (sending_) {
        const std::int64_t end{(status_.state == JobState::kEnded) ? ended_ns_ : now_ns()};
        progress.seconds = static_cast<double>(end - started_ns_) / 1e9;
    }
    return progress;
}

takt::Status FileCopyJob::result() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return result_;
}

void FileCopyJob::tick() noexcept {
    if (!busy() && worker_.joinable()) {
        worker_.join();
    }
}

void FileCopyJob::set_state(const JobState state, const std::string& message) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    status_.state = state;
    status_.message = message;
    if (state == JobState::kEnded) {
        ended_ns_ = now_ns();
    }
}

void FileCopyJob::finish(const takt::Status status, const std::string& message) noexcept {
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        result_ = status;
    }
    set_state(JobState::kEnded, message);
    done_.store(true);
}

void FileCopyJob::run(const CopyDirection direction, const bool remember_password, const std::string& local_path,
                      const std::string& remote_path, const std::uint64_t max_bytes) noexcept {
    SshSettings& settings{server_};
    const PasswordWipe wipe{settings};  // On every path.
    SshLogin login{};
    std::string refusal{};
    takt::Status status{open_ssh(session_, settings, login, mutex_, status_, answer_, stop_, refusal)};
    if (!refusal.empty()) {
        finish(status, refusal);
        return;
    }
    if (takt::is_ok(status) && stop_.load()) {
        clear_password(settings);
        session_.close();
        finish(takt::Status::kInterrupted, "cancelled before the copy began: nothing was sent");
        return;
    }
    const bool upload{direction == CopyDirection::kUpload};
    const std::string server{settings.user + "@" + settings.host + ":" + remote_path};
    const std::string from{upload ? local_path : server};
    const std::string to{upload ? server : local_path};
    const std::string name{file_name(upload ? local_path : remote_path)};
    std::string error{};
    if (takt::is_ok(status)) {
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            status_.state = JobState::kRunning;
            status_.message = "copying " + from + " to " + to;
            started_ns_ = now_ns();
            sending_ = true;
        }
        status = upload ? session_.send_file(settings, login.remember_host, local_path, remote_path, transfer_, error)
                        : session_.receive_file(settings, login.remember_host, remote_path, local_path, max_bytes,
                                                transfer_, error);
    }
    const std::string password_note{login_note(login, takt::is_ok(status), remember_password, settings)};
    clear_password(settings);
    const CopyProgress done{progress()};
    std::string message{};
    if (takt::is_ok(status)) {
        std::array<char, 32U> seconds{};
        static_cast<void>(std::snprintf(seconds.data(), seconds.size(), "%.1f", done.seconds));
        message = "copied " + name + " (" + format_bytes(done.total) + ") to " + to + " in " +
                  std::string{seconds.data()} + " s" + password_note;
    } else if (!upload && (status == takt::Status::kResourceLimit) && (max_bytes > 0U) && (done.total > max_bytes)) {
        message = "not copied: " + name + " is " + format_bytes(done.total) + ", more than " + format_bytes(max_bytes);
    } else if (status == takt::Status::kInterrupted) {
        message = "cancelled after " + format_bytes(done.copied) + " of " + format_bytes(done.total) +
                  (upload ? ": the file on the server is incomplete" : ": nothing was saved");
    } else if (!upload && (done.total > 0U) && error.empty() &&
               ((status == takt::Status::kNotFound) || (status == takt::Status::kPermissionDenied) ||
                (status == takt::Status::kResourceLimit))) {
        // The server had accepted (its file's size is known): the local file failed.
        message = "cannot write " + local_path + ": " + std::string{takt::to_string(status)};
    } else if (status == takt::Status::kOutOfRange) {
        message = name + " got shorter while it was copied: the file on the server is incomplete";
    } else {
        message = std::string{upload ? "copy to " : "copy from "} + settings.host + " failed: " +
                  ((takt::is_ok(status) || error.empty()) ? describe(status) : std::string{"the server said"}) +
                  password_note;
        if (!error.empty()) {
            message.append(": ");
            message.append(error);
        }
    }
    finish(status, message);
}

}  // namespace logw::gui
