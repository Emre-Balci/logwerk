/// @file command_job.cpp
/// @brief A command logwerk-gui runs and shows: see command_job.hpp.

#include "command_job.hpp"

#include <string>
#include <utility>

#include "logw/terminal/credentials.hpp"

namespace logw::gui {
namespace {

constexpr std::size_t kInboxLines{8192U};
constexpr std::size_t kInboxLineBytes{1024U};
/// How long a local command may take to end after stop() before it is forced.
constexpr std::chrono::milliseconds kForceAfter{1000};
/// How long the worker waits for the user's answer about an unknown host key, in steps.
constexpr std::chrono::milliseconds kAnswerStep{50};
constexpr std::uint32_t kMaxAnswerSteps{20U * 60U * 10U};  // 10 minutes

}  // namespace

std::string describe(const takt::Status status) noexcept {
    std::string text{takt::to_string(status)};
    if (status == takt::Status::kNotFound) {
        text = "the host name was not found";
    } else if (status == takt::Status::kTimeout) {
        text = "no answer in time";
    } else if (status == takt::Status::kDisconnected) {
        text = "the connection was refused or lost";
    } else if (status == takt::Status::kPermissionDenied) {
        text = "the login was refused";
    } else if (status == takt::Status::kNotSupported) {
        text = ssh_supported() ? "no key type or cipher in common with the server (on Windows, a server with only an "
                                 "Ed25519 host key cannot be used: give it an ECDSA or RSA key too)"
                               : "this build has no SSH (it was built without libssh2)";
    } else if (status == takt::Status::kInvalidArgument) {
        text = "check the fields";
    } else {
        // taktwerk's own name of the status.
    }
    return text;
}

takt::Status open_ssh(SshSession& session, SshSettings& settings, SshLogin& login, std::mutex& mutex, JobStatus& status,
                      const std::atomic<std::int32_t>& answer, const std::atomic<bool>& stop,
                      std::string& refusal) noexcept {
    refusal.clear();
    login = SshLogin{};
    login.account = credential_account(settings.user, settings.host, settings.port);
    login.typed = !settings.password.empty();
    if (!login.typed && credential_store_available()) {
        // An empty field: the password remembered for this account, if any (else ssh-agent's keys).
        login.used_saved = takt::is_ok(load_password(login.account, settings.password));
    }
    HostKey key{};
    takt::Status result{session.connect(settings, key)};
    if (takt::is_ok(result) && (key.check == HostKeyCheck::kChanged)) {
        refusal = "refused: the server's key (" + key.fingerprint +
                  ") differs from the one in known_hosts; someone may be in between";
        result = takt::Status::kPermissionDenied;
    } else if (takt::is_ok(result) && (key.check == HostKeyCheck::kUnknown)) {
        {
            const std::lock_guard<std::mutex> lock{mutex};
            status.state = JobState::kAskHostKey;
            status.message = "the server's key is not known yet";
            status.key = key;
        }
        std::int32_t answered{0};
        // Bounded: at most kMaxAnswerSteps waits (10 minutes), or until stop.
        for (std::uint32_t step{0U}; (step < kMaxAnswerSteps) && (answered == 0) && !stop.load(); ++step) {
            std::this_thread::sleep_for(kAnswerStep);
            answered = answer.load();
        }
        if ((answered != 1) && (answered != 2)) {
            refusal = "not connected: the server's key was not accepted";
            result = takt::Status::kPermissionDenied;
        }
        login.remember_host = (answered == 2);
    } else {
        // Known (or connect() failed: its error is returned).
    }
    if (!takt::is_ok(result)) {
        clear_password(settings);
        session.close();
    }
    return result;
}

std::string login_note(const SshLogin& login, const bool logged_in, const bool remember_password,
                       const SshSettings& settings) noexcept {
    std::string note{};
    if (logged_in && login.typed && remember_password) {
        // Remembered only now that the server accepted it.
        note = takt::is_ok(save_password(login.account, settings.password)) ? " (password remembered)"
                                                                            : " (the password could not be remembered)";
    } else if (login.used_saved) {
        note = logged_in ? " (saved password)" : " (with the saved password)";
    } else {
        // Typed and not remembered, or ssh-agent.
    }
    return note;
}

void wipe_password(SshSettings& settings) noexcept {
    // Within its capacity, assign() keeps the buffer: every byte of it is then overwritten by clear_password().
    settings.password.assign(settings.password.capacity(), '\0');
    clear_password(settings);
}

void set_message_unless_ended(std::mutex& mutex, JobStatus& status, const std::string& message) noexcept {
    const std::lock_guard<std::mutex> lock{mutex};
    if (status.state != JobState::kEnded) {
        status.message = message;
    }
}

CommandJob::CommandJob(LineFormat format) noexcept : format_{std::move(format)} {}

CommandJob::~CommandJob() {
    stop();
    child_.terminate(true);
    if (worker_.joinable()) {
        worker_.join();
    }
    wipe_password(server_);
}

takt::Status CommandJob::prepare() noexcept {
    if (busy()) {
        return takt::Status::kAlreadyRunning;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (has_next_levels_) {
        format_.levels = next_levels_;
        has_next_levels_ = false;
    }
    if (!inbox_ready_) {
        inbox_ready_ = takt::is_ok(inbox_.init(kInboxLines, kInboxLineBytes));
    }
    if (!inbox_ready_) {
        return takt::Status::kResourceLimit;
    }
    splitter_.reset();
    stop_.store(false);
    answer_.store(0);
    forced_ = false;
    return takt::Status::kOk;
}

void CommandJob::set_levels(const LevelSet& levels) noexcept {
    next_levels_ = levels;
    has_next_levels_ = true;
}

takt::Status CommandJob::start_local(const std::string& command) noexcept {
    takt::Status status{prepare()};
    if (takt::is_ok(status)) {
        ssh_ = false;
        static_cast<void>(output_.close());
        status = child_.start(command, output_);
    }
    if (takt::is_ok(status)) {
        set_state(JobState::kRunning, "running: " + command);
        done_.store(false);
        worker_ = std::thread{[this]() noexcept { run_local(); }};
    } else if (status != takt::Status::kAlreadyRunning) {
        set_state(JobState::kEnded, "cannot run it: " + describe(status));
    } else {
        // Busy: the running command keeps its status.
    }
    return status;
}

takt::Status CommandJob::start_ssh(SshSettings& settings, const bool remember_password) noexcept {
    takt::Status status{ssh_supported() ? check_settings(settings) : takt::Status::kNotSupported};
    if (takt::is_ok(status)) {
        status = prepare();
    }
    if (takt::is_ok(status)) {
        ssh_ = true;
        server_ = settings;  // The worker is joined (prepare()); it wipes this copy's password.
        set_state(JobState::kConnecting, "connecting to " + settings.host + " ...");
        done_.store(false);
        worker_ = std::thread{[this, remember_password]() noexcept { run_ssh(remember_password); }};
    } else if (status != takt::Status::kAlreadyRunning) {
        set_state(JobState::kEnded, "cannot connect: " + describe(status));
    } else {
        // Busy.
    }
    clear_password(settings);
    return status;
}

void CommandJob::answer_host_key(const bool trust, const bool remember) noexcept {
    answer_.store(trust ? (remember ? 2 : 1) : 3);
}

void CommandJob::stop() noexcept {
    if (busy() && !stop_.load()) {
        stop_.store(true);
        child_.terminate(false);
        stop_time_ = std::chrono::steady_clock::now();
        if (ssh_) {
            // Over SSH: the reading thread ends the command on the server, then disconnects (read_session()).
            set_message_unless_ended(mutex_, status_, "stopping the command on the server, then disconnecting ...");
        }
    }
}

bool CommandJob::stopping() const noexcept {
    return busy() && stop_.load();
}

bool CommandJob::busy() const noexcept {
    return !done_.load();
}

JobStatus CommandJob::status() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return status_;
}

ViewSource CommandJob::source() noexcept {
    return view_source(inbox_);
}

void CommandJob::tick() noexcept {
    if (busy() && stop_.load() && !forced_ && ((std::chrono::steady_clock::now() - stop_time_) > kForceAfter)) {
        child_.terminate(true);
        forced_ = true;
    }
    if (!busy() && worker_.joinable()) {
        worker_.join();
    }
}

void CommandJob::set_state(const JobState state, const std::string& message) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    status_.state = state;
    status_.message = message;
}

void CommandJob::run_local() noexcept {
    const takt::Status read{
        read_stream(output_, splitter_, format_, inbox_, TailOptions{false, kTailPollInterval}, stop_)};
    std::int32_t code{0};
    // The pipe ended (or stop): the command has ended or is ending; wait for it, forcing it if it lingers.
    if (child_.wait(std::chrono::milliseconds{2000}, code) == takt::Status::kTimeout) {
        child_.terminate(true);
        static_cast<void>(child_.wait(std::chrono::milliseconds{5000}, code));
    }
    static_cast<void>(output_.close());
    std::string message{stop_.load() ? "stopped" : ("ended with exit code " + std::to_string(code))};
    if (!takt::is_ok(read)) {
        message = "reading its output failed: " + describe(read);
    }
    set_state(JobState::kEnded, message);
    done_.store(true);
}

void CommandJob::run_ssh(const bool remember_password) noexcept {
    SshSettings& settings{server_};
    const PasswordWipe wipe{settings};  // On every path.
    SshLogin login{};
    std::string refusal{};
    takt::Status status{open_ssh(session_, settings, login, mutex_, status_, answer_, stop_, refusal)};
    if (!refusal.empty()) {
        set_state(JobState::kEnded, refusal);
        done_.store(true);
        return;
    }
    if (takt::is_ok(status) && stop_.load()) {
        // Disconnect pressed before the command started: nothing runs on the server.
        clear_password(settings);
        session_.close();
        set_state(JobState::kEnded, "disconnected before the command started");
        done_.store(true);
        return;
    }
    if (takt::is_ok(status)) {
        set_state(JobState::kConnecting, "logging in to " + settings.host + " ...");
        status = session_.run(settings, login.remember_host);
    }
    const std::string password_note{login_note(login, takt::is_ok(status), remember_password, settings)};
    clear_password(settings);
    if (takt::is_ok(status)) {
        set_state(JobState::kRunning, "running on " + settings.host + password_note + ": " + settings.command);
        status = read_session(session_, splitter_, format_, inbox_, stop_);
    }
    std::string message{};
    if (!takt::is_ok(status)) {
        message = "SSH to " + settings.host + " failed: " + describe(status) + password_note;
    } else if (session_.stop_result() == SshSession::StopResult::kGaveUp) {
        message = "disconnected: the server did not end the command in time; it may still run on " + settings.host;
    } else if (session_.stop_result() == SshSession::StopResult::kHungUp) {
        message =
            "stopped: the server refused the signals, so the command's terminal was hung up (which ends it), "
            "then disconnected";
    } else {
        const std::string signal{session_.exit_signal()};
        const std::string how{signal.empty() ? ("with exit code " + std::to_string(session_.exit_status()))
                                             : ("by the signal " + signal)};
        message = (session_.stop_result() == SshSession::StopResult::kEnded)
                      ? ("stopped: the command ended " + how + ", then disconnected")
                      : ("ended " + how);
    }
    session_.close();
    set_state(JobState::kEnded, message);
    done_.store(true);
}

}  // namespace logw::gui
