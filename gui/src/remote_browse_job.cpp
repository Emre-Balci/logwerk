/// @file remote_browse_job.cpp
/// @brief The server's folders, listed by SFTP: see remote_browse_job.hpp.

#include "remote_browse_job.hpp"

#include <string>
#include <utility>

#include "logw/terminal/credentials.hpp"

namespace logw::gui {

RemoteBrowseJob::~RemoteBrowseJob() {
    stop_.store(true);
    session_.stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    session_.close();
    wipe_password(server_);
}

takt::Status RemoteBrowseJob::list(SshSettings& settings, const bool remember_password,
                                   const std::string& path) noexcept {
    takt::Status status{ssh_supported() ? check_login(settings) : takt::Status::kNotSupported};
    if (takt::is_ok(status) && busy()) {
        status = takt::Status::kAlreadyRunning;
    }
    if (takt::is_ok(status)) {
        if (worker_.joinable()) {
            worker_.join();
        }
        stop_.store(false);
        answer_.store(0);
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            result_ = takt::Status::kNotRunning;
        }
        set_state(JobState::kRunning, "listing " + (path.empty() ? std::string{"the home folder"} : path) + " ...");
        done_.store(false);
        server_ = settings;  // The worker is joined (above); it wipes this copy's password.
        worker_ = std::thread{[this, remember_password, path]() noexcept { run(remember_password, path); }};
    } else if (status != takt::Status::kAlreadyRunning) {
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            result_ = status;
        }
        set_state(JobState::kEnded, (status == takt::Status::kNotSupported)
                                        ? std::string{"cannot list: this build of logwerk has no SSH"}
                                        : std::string{"cannot list: check the server's fields"});
    } else {
        // Busy: the listing being made keeps its status.
    }
    clear_password(settings);
    return status;
}

void RemoteBrowseJob::answer_host_key(const bool trust, const bool remember) noexcept {
    answer_.store(trust ? (remember ? 2 : 1) : 3);
}

void RemoteBrowseJob::disconnect() noexcept {
    if (busy()) {
        stop_.store(true);  // run() closes the connection when it ends.
        return;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (account_.empty()) {
        return;
    }
    account_.clear();
    done_.store(false);
    // Closing says goodbye to the server, which may take a moment: on the worker.
    worker_ = std::thread{[this]() noexcept { close_on_worker(); }};
}

void RemoteBrowseJob::close_on_worker() noexcept {
    session_.close();
    done_.store(true);
}

bool RemoteBrowseJob::busy() const noexcept {
    return !done_.load();
}

JobStatus RemoteBrowseJob::status() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return status_;
}

takt::Status RemoteBrowseJob::result() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return result_;
}

bool RemoteBrowseJob::take_folder(RemoteFolder& folder) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    if (!fresh_) {
        return false;
    }
    folder = std::move(folder_);
    folder_ = RemoteFolder{};
    fresh_ = false;
    return true;
}

void RemoteBrowseJob::tick() noexcept {
    if (!busy() && worker_.joinable()) {
        worker_.join();
    }
}

void RemoteBrowseJob::set_state(const JobState state, const std::string& message) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    status_.state = state;
    status_.message = message;
}

void RemoteBrowseJob::finish(const takt::Status status, const std::string& message) noexcept {
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        result_ = status;
        status_.state = JobState::kEnded;
        status_.message = message;
    }
    done_.store(true);
}

takt::Status RemoteBrowseJob::connect(SshSettings& settings, const bool remember_password, std::string& note,
                                      std::string& refusal) noexcept {
    session_.close();
    account_.clear();
    note.clear();
    set_state(JobState::kConnecting, "connecting to " + settings.host + " ...");
    SshLogin login{};
    takt::Status status{open_ssh(session_, settings, login, mutex_, status_, answer_, stop_, refusal)};
    if (!refusal.empty()) {
        return status;
    }
    if (takt::is_ok(status) && stop_.load()) {
        session_.close();
        return takt::Status::kInterrupted;
    }
    if (takt::is_ok(status)) {
        set_state(JobState::kConnecting, "logging in to " + settings.host + " ...");
        status = session_.open_sftp(settings, login.remember_host);
    }
    note = login_note(login, takt::is_ok(status), remember_password, settings);
    if (takt::is_ok(status)) {
        account_ = credential_account(settings.user, settings.host, settings.port);
    }
    return status;
}

void RemoteBrowseJob::run(const bool remember_password, const std::string& path) noexcept {
    SshSettings& settings{server_};
    const PasswordWipe wipe{settings};  // On every path.
    const std::string account{credential_account(settings.user, settings.host, settings.port)};
    const bool reused{!account_.empty() && (account_ == account)};
    std::string note{};
    std::string refusal{};
    takt::Status status{reused ? takt::Status::kOk : connect(settings, remember_password, note, refusal)};
    const std::string where{path.empty() ? std::string{"the home folder"} : path};
    RemoteFolder folder{};
    if (takt::is_ok(status) && !stop_.load()) {
        set_state(JobState::kRunning, "listing " + where + " ...");
        status = session_.list_folder(path, folder);
        const bool lost{(status == takt::Status::kTimeout) || (status == takt::Status::kDisconnected) ||
                        (status == takt::Status::kNotRunning)};
        if (reused && lost && !stop_.load()) {
            // The server ended the connection while it waited (an idle timeout): once more on a new one.
            status = connect(settings, remember_password, note, refusal);
            if (takt::is_ok(status)) {
                status = session_.list_folder(path, folder);
            }
        }
    }
    clear_password(settings);
    const bool lost{(status == takt::Status::kTimeout) || (status == takt::Status::kDisconnected)};
    if (stop_.load() || lost || account_.empty()) {
        session_.close();
        account_.clear();
    }
    const bool logged_in{!account_.empty()};
    std::string message{};
    if (stop_.load()) {
        status = takt::Status::kInterrupted;
        message = "cancelled";
    } else if (takt::is_ok(status)) {
        message = folder.path + note;
        const std::lock_guard<std::mutex> lock{mutex_};
        folder_ = std::move(folder);
        fresh_ = true;
    } else if (!refusal.empty()) {
        message = refusal;
    } else if (status == takt::Status::kNotSupported) {
        message =
            "this server offers no SFTP, so its folders cannot be listed here: type the path (the copies use "
            "SCP, which it may still have)";
    } else if (logged_in && (status == takt::Status::kNotFound)) {
        message = "cannot list " + where + ": there is no such folder";
    } else if (logged_in && (status == takt::Status::kInvalidArgument)) {
        message = "cannot list " + where + ": it is not a folder";
    } else if (logged_in && (status == takt::Status::kPermissionDenied)) {
        message = "cannot list " + where + ": permission denied";
    } else if (logged_in) {
        message = "cannot list " + where + ": " + describe(status);
    } else {
        message = "SSH to " + settings.host + " failed: " + describe(status) + note;
    }
    finish(status, message);
}

}  // namespace logw::gui
