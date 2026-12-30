/// @file debug_job.cpp
/// @brief A debugging run, or a core file read: see debug_job.hpp.

#include "debug_job.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "logw/log/wall_clock.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw::gui {
namespace {

constexpr std::size_t kInboxLines{8192U};
constexpr std::size_t kInboxLineBytes{1024U};
/// How long gdb may take to end after stop() before it is forced.
constexpr std::chrono::milliseconds kForceAfter{1000};
constexpr std::chrono::milliseconds kStep{50};

/// Makes @p folder when missing, for the user only. @return whether it is there.
bool make_folder(const std::string& folder) noexcept {
    const std::filesystem::path path{std::filesystem::u8path(folder)};
    std::error_code ignored{};
    static_cast<void>(std::filesystem::create_directories(path, ignored));
    std::filesystem::permissions(path, std::filesystem::perms::owner_all, ignored);
    return std::filesystem::is_directory(path, ignored);
}

/// Writes @p text to the file @p path (replaced), for the user only.
takt::Status write_text(const std::string& path, const std::string& text) noexcept {
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text is written as its bytes.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(text.data())};
    return takt::write_file(path.c_str(), takt::Span<const std::uint8_t>{bytes, text.size()}, 0x180U);  // 0600
}

/// @p name with only ASCII letters, digits, '.', '-' and '_' kept (the others as '_'); "core" when empty.
std::string safe_name(const std::string_view name) noexcept {
    std::string safe{};
    for (const char character : name) {
        const bool kept{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                        ((character >= '0') && (character <= '9')) || (character == '.') || (character == '-') ||
                        (character == '_')};
        safe.push_back(kept ? character : '_');
    }
    return safe.empty() ? std::string{"core"} : safe;
}

/// The label of check_debug_settings()'s field in the window.
std::string field_label(const std::string& field) noexcept {
    std::string label{field};
    if ((field != "gdb") && (field != "gdbserver") && !label.empty() && (label[0] >= 'a') && (label[0] <= 'z')) {
        label[0] = static_cast<char>(label[0] - 'a' + 'A');
    }
    return label;
}

bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return text.substr(0U, prefix.size()) == prefix;
}

}  // namespace

DebugJob::DebugJob(LineFormat format) noexcept : format_{std::move(format)} {}

DebugJob::~DebugJob() {
    stop();
    gdb_.terminate(true);
    if (worker_.joinable()) {
        worker_.join();
    }
    if (gdb_reader_.joinable()) {
        gdb_reader_.join();
    }
    wipe_password(server_);
}

takt::Status DebugJob::prepare(const DebugSettings& debug, const std::string& folder) noexcept {
    if (busy()) {
        return takt::Status::kAlreadyRunning;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (gdb_reader_.joinable()) {
        gdb_reader_.join();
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
    server_splitter_.reset();
    gdb_splitter_.reset();
    gdb_lines_.reset();
    stop_.store(false);
    stop_server_.store(false);
    answer_.store(0);
    forced_ = false;
    gdb_started_ = false;
    gdb_exit_ = -1;
    gdb_missing_ = false;
    progress_.copied.store(0U);
    progress_.total.store(0U);
    if (session_started_) {
        session_gdb_.stop();  // The last interactive run's gdb, if it is still there.
    }
    session_started_ = false;
    interactive_ = false;
    local_port_.store(0U);
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        stop_line_.clear();
        exit_line_.clear();
        problem_.clear();
        listened_ = false;
    }
    debug_ = debug;
    folder_ = folder;
    return takt::Status::kOk;
}

takt::Status DebugJob::start_run(SshSettings& server, const bool remember_password, const DebugSettings& debug,
                                 const std::string& folder, const bool interactive) noexcept {
    std::string problem{};
    takt::Status status{ssh_supported() ? check_login(server) : takt::Status::kNotSupported};
    if (takt::is_ok(status)) {
        std::string field{};
        status = check_debug_settings(debug, field);
        if (!takt::is_ok(status)) {
            problem = "check the field " + field_label(field);
        }
    }
    if (takt::is_ok(status) && folder.empty()) {
        status = takt::Status::kInvalidArgument;
        problem = "no settings folder here (APPDATA or HOME is not set) for gdb's command file";
    }
    if (takt::is_ok(status)) {
        status = prepare(debug, folder);
    }
    if (takt::is_ok(status)) {
        interactive_ = interactive;
        server_ = server;  // The worker is joined (prepare()); it wipes this copy's password.
        set_state(JobState::kConnecting, "connecting to " + server.host + " ...");
        server_done_.store(false);
        done_.store(false);
        worker_ = std::thread{[this, remember_password]() noexcept { run_debug(remember_password); }};
    } else if (status != takt::Status::kAlreadyRunning) {
        set_state(JobState::kEnded, "cannot debug: " + (problem.empty() ? describe(status) : problem));
    } else {
        // Busy: the run keeps its status.
    }
    clear_password(server);
    return status;
}

takt::Status DebugJob::start_core(SshSettings& server, const bool remember_password, const DebugSettings& debug,
                                  const std::string& remote_core, const std::string& folder) noexcept {
    std::string problem{};
    takt::Status status{ssh_supported() ? check_login(server) : takt::Status::kNotSupported};
    if (takt::is_ok(status) && !valid_remote_path(remote_core)) {
        status = takt::Status::kInvalidArgument;
        problem = "check the field Core file";
    }
    if (takt::is_ok(status) && debug.symbols.find_first_not_of(" \t") == std::string::npos) {
        status = takt::Status::kInvalidArgument;
        problem = "a core file needs the program's symbols here: give the field Symbols";
    }
    if (takt::is_ok(status)) {
        // The program on the server is not needed: any name passes its check.
        DebugSettings checked{debug};
        checked.program = "core";
        std::string field{};
        status = check_debug_settings(checked, field);
        if (!takt::is_ok(status)) {
            problem = "check the field " + field_label(field);
        }
    }
    if (takt::is_ok(status) && folder.empty()) {
        status = takt::Status::kInvalidArgument;
        problem = "no settings folder here (APPDATA or HOME is not set) for the core file";
    }
    if (takt::is_ok(status)) {
        status = prepare(debug, folder);
    }
    if (takt::is_ok(status)) {
        server_ = server;  // The worker is joined (prepare()); it wipes this copy's password.
        set_state(JobState::kConnecting, "connecting to " + server.host + " ...");
        server_done_.store(true);  // No command runs on the server: only the copy.
        done_.store(false);
        worker_ = std::thread{
            [this, remember_password, remote_core]() noexcept { run_core(remember_password, remote_core); }};
    } else if (status != takt::Status::kAlreadyRunning) {
        set_state(JobState::kEnded, "cannot read the core file: " + (problem.empty() ? describe(status) : problem));
    } else {
        // Busy.
    }
    clear_password(server);
    return status;
}

void DebugJob::answer_host_key(const bool trust, const bool remember) noexcept {
    answer_.store(trust ? (remember ? 2 : 1) : 3);
}

void DebugJob::stop() noexcept {
    if (busy() && !stop_.load()) {
        stop_.store(true);
        stop_server_.store(true);
        session_.stop();  // A core file's copy ends at once; a command is ended by read_session_lines().
        gdb_.terminate(false);
        stop_time_ = std::chrono::steady_clock::now();
        set_message_unless_ended(mutex_, status_, "stopping gdb here and the program on the server ...");
    }
    if (session_started_ && (session_gdb_.state() != DebugState::kEnded)) {
        session_gdb_.stop();  // The window's thread, as every call of the session.
    }
}

bool DebugJob::stopping() const noexcept {
    return busy() && stop_.load();
}

bool DebugJob::busy() const noexcept {
    return !done_.load();
}

JobStatus DebugJob::status() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return status_;
}

ViewSource DebugJob::source() noexcept {
    return view_source(inbox_);
}

void DebugJob::tick() noexcept {
    if (busy() && stop_.load() && !forced_ && ((std::chrono::steady_clock::now() - stop_time_) > kForceAfter)) {
        gdb_.terminate(true);
        forced_ = true;
    }
    if (interactive_) {
        tick_session();
    }
    if (!busy() && worker_.joinable()) {
        worker_.join();
    }
}

void DebugJob::tick_session() noexcept {
    const std::uint16_t port{local_port_.load()};
    if (!session_started_ && (port != 0U) && busy() && !stop_.load()) {
        // The tunnel is open: gdb starts here, through its machine interface, and connects through it.
        session_started_ = true;
        std::string line{};
        const takt::Status started{session_gdb_.start(debug_, line)};
        if (takt::is_ok(started)) {
            push(gdb_line_level(GdbLine::kInfo, format_.levels), kGdbPrefix, "started: " + line);
            session_gdb_.connect(port);
            set_state(JobState::kRunning, "gdb is connected through the tunnel: the Debugger window drives it");
        } else {
            const std::string problem{"gdb could not be started here: " + describe(started)};
            {
                const std::lock_guard<std::mutex> lock{mutex_};
                problem_ = problem;
            }
            push(gdb_line_level(GdbLine::kTrace, format_.levels), kGdbPrefix, problem);
            stop_server_.store(true);
        }
    }
    if (!session_started_) {
        return;
    }
    static_cast<void>(session_gdb_.update());
    // Where it stopped and how it ended, into the logs too.
    for (const GdbSession::LogLine& log : session_gdb_.take_log_lines()) {
        push(gdb_line_level(log.crash ? GdbLine::kStop : GdbLine::kInfo, format_.levels), kGdbPrefix, log.text);
    }
    if ((session_gdb_.state() == DebugState::kEnded) && busy() && !stop_server_.load()) {
        stop_server_.store(true);  // gdb has ended: gdbserver and the program are ended too.
    }
    if (!busy() && (session_gdb_.state() != DebugState::kEnded) && (session_gdb_.state() != DebugState::kIdle)) {
        session_gdb_.stop();  // gdbserver has gone: gdb has nothing left to debug.
    }
}

void DebugJob::set_levels(const LevelSet& levels) noexcept {
    next_levels_ = levels;
    has_next_levels_ = true;
}

void DebugJob::set_state(const JobState state, const std::string& message) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    status_.state = state;
    status_.message = message;
}

void DebugJob::push(const Level level, const std::string_view prefix, const std::string_view line) noexcept {
    std::string text{prefix};
    text.append(line);
    static_cast<void>(inbox_.push(level, unix_now_ms(), text));
}

void DebugJob::server_line(const std::string_view line, void* const context) noexcept {
    DebugJob* const job{static_cast<DebugJob*>(context)};
    const GdbserverLine kind{classify_gdbserver_line(line)};
    if (kind == GdbserverLine::kProgram) {
        // The program's own output, read as any command's.
        const ReadLine read{read_line(job->format_, line)};
        static_cast<void>(job->inbox_.push(read.level, unix_now_ms(), read.message, read.columns));
        return;
    }
    const GdbLine as{(kind == GdbserverLine::kError) ? GdbLine::kTrace : GdbLine::kInfo};
    job->push(gdb_line_level(as, job->format_.levels), kGdbserverPrefix, line);
    if (!job->gdb_started_ && is_stdio_ready_line(line)) {
        {
            const std::lock_guard<std::mutex> lock{job->mutex_};
            job->listened_ = true;
        }
        job->start_gdb();
    }
}

void DebugJob::gdb_line(std::string_view line, void* const context) noexcept {
    DebugJob* const job{static_cast<DebugJob*>(context)};
    // Bounded by the line: a Windows gdb's "\r\n" leaves a '\r' when the splitter took one already.
    while (!line.empty() && (line.back() == '\r')) {
        line.remove_suffix(1U);
    }
    const GdbLine kind{job->gdb_lines_.read(line)};
    if (kind == GdbLine::kSkip) {
        return;
    }
    if ((kind == GdbLine::kStop) ||
        (starts_with(line, "[Inferior ") && (line.find(") exited ") != std::string_view::npos))) {
        const std::lock_guard<std::mutex> lock{job->mutex_};
        std::string& kept{(kind == GdbLine::kStop) ? job->stop_line_ : job->exit_line_};
        if (kept.empty()) {
            kept = std::string{line};  // The first: the crash itself, not what followed.
        }
    }
    job->push(gdb_line_level(kind, job->format_.levels), kGdbPrefix, line);
}

bool DebugJob::gdb_owns(const std::uint16_t client_port, const std::uint16_t server_port,
                        void* const context) noexcept {
    const DebugJob* const job{static_cast<const DebugJob*>(context)};
    // The Debugger's gdb (interactive) or the batch run's: whichever this run started.
    return job->interactive_ ? job->session_gdb_.owns_connection(client_port, server_port)
                             : job->gdb_.owns_connection(client_port, server_port);
}

void DebugJob::start_gdb() noexcept {
    if (stop_.load()) {
        return;
    }
    gdb_started_ = true;  // Once, whatever happens next.
    std::uint16_t local{0U};
    std::string problem{};
    // gdbserver speaks on its standard input and output: the tunnel carries gdb's connection to them.
    takt::Status status{session_.open_stdio_tunnel(local)};
    if (!takt::is_ok(status)) {
        problem = "the tunnel to gdbserver could not be opened here: " + describe(status);
    }
    if (takt::is_ok(status) && interactive_) {
        // The window's thread starts gdb (tick()), so that every call of the session is on that thread.
        local_port_.store(local);
        set_state(JobState::kRunning, "gdbserver waits for gdb; gdb is starting here ...");
        return;
    }
    const std::string script{folder_ + "/run.gdb"};
    if (takt::is_ok(status)) {
        status =
            make_folder(folder_) ? write_text(script, gdb_run_script(debug_, local)) : takt::Status::kPermissionDenied;
        if (!takt::is_ok(status)) {
            problem = "gdb's command file could not be written in " + folder_ + ": " + describe(status);
        }
    }
    std::string line{};
    if (takt::is_ok(status)) {
        status = gdb_command_line(debug_, script, std::string_view{}, kLocalShell, line);
        if (!takt::is_ok(status)) {
            problem = "gdb's command line could not be made: check the fields gdb and Symbols";
        }
    }
    if (takt::is_ok(status)) {
        status = launch_gdb(line, false);
        if (!takt::is_ok(status)) {
            problem = "gdb could not be started here: " + describe(status);
        }
    }
    if (!takt::is_ok(status)) {
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            problem_ = problem;
        }
        push(gdb_line_level(GdbLine::kTrace, format_.levels), kGdbPrefix, problem);
        stop_server_.store(true);  // Nothing will connect to gdbserver: its command is ended.
        return;
    }
    set_state(JobState::kRunning,
              "gdb is connected to gdbserver through the tunnel: the program runs until it ends or "
              "crashes (then its backtrace comes)");
}

takt::Status DebugJob::launch_gdb(const std::string& command_line, const bool here) noexcept {
    static_cast<void>(gdb_output_.close());
    gdb_done_.store(false);
    const takt::Status status{gdb_.start(command_line, gdb_output_)};
    if (!takt::is_ok(status)) {
        gdb_done_.store(true);
        return status;
    }
    push(gdb_line_level(GdbLine::kInfo, format_.levels), kGdbPrefix, "started: " + command_line);
    if (here) {
        read_gdb();
    } else {
        gdb_reader_ = std::thread{[this]() noexcept { read_gdb(); }};
    }
    return takt::Status::kOk;
}

void DebugJob::read_gdb() noexcept {
    std::array<std::uint8_t, 16384U> buffer{};
    bool ended{false};
    // Not bounded by a count: until gdb's output ends (gdb ended, by itself or by stop() and end_gdb()).
    while (!ended) {
        const takt::Result<std::size_t> got{gdb_output_.read(takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
        if (!got.has_value() || (got.value() == 0U)) {
            ended = true;
            continue;
        }
        // Deviation (MISRA C++:2023 Rule 8.2.5): the pipe's bytes are text.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const std::string_view text{reinterpret_cast<const char*>(buffer.data()), got.value()};
        gdb_splitter_.feed(text, &DebugJob::gdb_line, this);
    }
    gdb_splitter_.finish(&DebugJob::gdb_line, this);
    std::int32_t code{-1};
    if (gdb_.wait(std::chrono::milliseconds{2000}, code) == takt::Status::kTimeout) {
        gdb_.terminate(true);
        static_cast<void>(gdb_.wait(std::chrono::milliseconds{5000}, code));
    }
    static_cast<void>(gdb_output_.close());
    gdb_exit_ = code;
    // The shell's "not found": 127 for /bin/sh, 9009 for cmd.exe.
    gdb_missing_ = (code == 127) || (code == 9009);
    gdb_done_.store(true);
    // gdb ended the program, so gdbserver ends too; if it lingers, its command is ended. Bounded: kServerGrace.
    for (std::int64_t waited{0}; (waited < kServerGrace.count()) && !server_done_.load(); waited += kStep.count()) {
        std::this_thread::sleep_for(kStep);
    }
    if (!server_done_.load()) {
        stop_server_.store(true);
    }
}

void DebugJob::end_gdb() noexcept {
    if (!gdb_started_) {
        return;
    }
    // gdb ends by itself once gdbserver has gone (its connection closes). Bounded: 2 s, then asked, then forced.
    for (std::uint32_t step{0U}; (step < 40U) && !gdb_done_.load(); ++step) {
        std::this_thread::sleep_for(kStep);
    }
    if (!gdb_done_.load()) {
        gdb_.terminate(false);
        for (std::uint32_t step{0U}; (step < 20U) && !gdb_done_.load(); ++step) {
            std::this_thread::sleep_for(kStep);
        }
    }
    if (!gdb_done_.load()) {
        gdb_.terminate(true);
    }
    if (gdb_reader_.joinable()) {
        gdb_reader_.join();
    }
}

std::string DebugJob::outcome(const std::string& host, const takt::Status status) noexcept {
    std::string stop_line{};
    std::string exit_line{};
    std::string problem{};
    bool listened{false};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        stop_line = stop_line_;
        exit_line = exit_line_;
        problem = problem_;
        listened = listened_;
    }
    std::string message{};
    if (!takt::is_ok(status)) {
        message = "SSH to " + host + " failed: " + describe(status);
    } else if (!problem.empty()) {
        message = problem;
    } else if (stop_.load()) {
        message = "stopped: gdb here and the program on " + host + " were ended";
    } else if (interactive_ && listened) {
        message = "the debugging run has ended: gdbserver and the program on " + host + " are gone";
    } else if (gdb_missing_) {
        message = "gdb was not found here: give its path, or a command that runs it, in the field gdb";
    } else if (!stop_line.empty()) {
        message = "the program stopped: " + stop_line + " (the backtrace is in the logs)";
    } else if (!exit_line.empty()) {
        message = "the program ended: " + exit_line;
    } else if (!listened) {
        const std::int32_t code{session_.exit_status()};
        message =
            (code == 127)
                ? ("gdbserver was not found on " + host + ": install it there, or give its path in the field gdbserver")
                : ("gdbserver did not start the program (exit code " + std::to_string(code) +
                   "): its lines are in the logs");
    } else {
        message = "ended (gdb's exit code " + std::to_string(gdb_exit_) + "): its lines are in the logs";
    }
    return message;
}

void DebugJob::run_debug(const bool remember_password) noexcept {
    SshSettings& server{server_};
    const PasswordWipe wipe{server};  // On every path.
    SshLogin login{};
    std::string refusal{};
    takt::Status status{open_ssh(session_, server, login, mutex_, status_, answer_, stop_, refusal)};
    if (!refusal.empty()) {
        set_state(JobState::kEnded, refusal);
        server_done_.store(true);
        done_.store(true);
        return;
    }
    if (takt::is_ok(status) && stop_.load()) {
        clear_password(server);
        session_.close();
        set_state(JobState::kEnded, "stopped before gdbserver started");
        server_done_.store(true);
        done_.store(true);
        return;
    }
    if (takt::is_ok(status)) {
        set_state(JobState::kConnecting, "logging in to " + server.host + " ...");
        server.command = gdbserver_command(debug_);
        server.stdio_tunnel = true;  // gdbserver on the channel itself: no port on the server for others to reach.
        // Only gdb's own connection is carried to it: any other program here that connects is turned away.
        session_.set_tunnel_peer_check(&DebugJob::gdb_owns, this);
        status = session_.run(server, login.remember_host);
    }
    const std::string note{login_note(login, takt::is_ok(status), remember_password, server)};
    clear_password(server);
    if (takt::is_ok(status)) {
        set_state(JobState::kRunning, "starting gdbserver on " + server.host + note + " ...");
        status = read_session_lines(session_, server_splitter_, &DebugJob::server_line, this, stop_server_);
    }
    server_done_.store(true);
    end_gdb();
    const std::string message{outcome(server.host, status)};
    session_.close();
    set_state(JobState::kEnded, message);
    done_.store(true);
}

void DebugJob::run_core(const bool remember_password, const std::string& remote_core) noexcept {
    SshSettings& server{server_};
    const PasswordWipe wipe{server};  // On every path.
    SshLogin login{};
    std::string refusal{};
    takt::Status status{open_ssh(session_, server, login, mutex_, status_, answer_, stop_, refusal)};
    if (!refusal.empty()) {
        set_state(JobState::kEnded, refusal);
        done_.store(true);
        return;
    }
    const std::string local{folder_ + "/" + safe_name(remote_file_path(std::string{}, remote_core))};
    std::string error{};
    if (takt::is_ok(status) && !make_folder(folder_)) {
        status = takt::Status::kPermissionDenied;
        error = "the folder " + folder_ + " could not be made";
    }
    if (takt::is_ok(status) && !stop_.load()) {
        copying_.store(true);
        set_state(JobState::kRunning, "copying the core file " + remote_core + " from " + server.host + " ...");
        status =
            session_.receive_file(server, login.remember_host, remote_core, local, kMaxCoreBytes, progress_, error);
        copying_.store(false);
    }
    const std::string note{login_note(login, takt::is_ok(status), remember_password, server)};
    clear_password(server);
    session_.close();
    std::string message{};
    if (stop_.load()) {
        message = "stopped";
    } else if (status == takt::Status::kResourceLimit) {
        message = "the core file is larger than 4 GiB: it was not copied";
    } else if (!takt::is_ok(status)) {
        message = "the core file could not be copied: " + (error.empty() ? describe(status) : error);
    } else {
        set_state(JobState::kRunning, "gdb reads the core file (copied to " + local + ")" + note + " ...");
        const std::string script{folder_ + "/core.gdb"};
        std::string line{};
        status = write_text(script, gdb_core_script(debug_));
        if (takt::is_ok(status)) {
            status = gdb_command_line(debug_, script, local, kLocalShell, line);
        }
        if (takt::is_ok(status)) {
            gdb_started_ = true;
            status = launch_gdb(line, true);  // Read here, on this worker.
        }
        std::string stop_line{};
        {
            const std::lock_guard<std::mutex> lock{mutex_};
            stop_line = stop_line_;
        }
        if (!takt::is_ok(status)) {
            message = "gdb could not be started here: " + describe(status);
        } else if (stop_.load()) {
            message = "stopped";
        } else if (gdb_missing_) {
            message = "gdb was not found here: give its path, or a command that runs it, in the field gdb";
        } else if (!stop_line.empty()) {
            message = "the core file shows: " + stop_line + " (the backtrace is in the logs)";
        } else {
            message = "gdb read the core file (exit code " + std::to_string(gdb_exit_) + "): its lines are in the logs";
        }
    }
    set_state(JobState::kEnded, message);
    done_.store(true);
}

}  // namespace logw::gui
