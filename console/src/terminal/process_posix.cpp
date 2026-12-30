// The POSIX side of ChildProcess (process.hpp): fork(), a new process group, /bin/sh -c.
#include <dirent.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>

#include "logw/terminal/process.hpp"

namespace logw {
namespace {

constexpr std::chrono::milliseconds kPollStep{10};

bool valid_command(const std::string_view command) noexcept {
    return !command.empty() && (command.size() <= kMaxCommandBytes) &&
           (command.find_first_of(std::string_view{"\0\r\n", 3U}) == std::string_view::npos);
}

std::int32_t exit_code_of(const int status) noexcept {
    std::int32_t code{-1};
    if (WIFEXITED(status)) {
        code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        code = 128 + WTERMSIG(status);
    } else {
        // Neither: stopped or continued (not asked for).
    }
    return code;
}

/// Whether @p pid has ended, without reaping it (WNOWAIT): while it is not reaped, its pid — the process group's id
/// — cannot be given to another process, so the group can still be signalled safely.
bool has_ended(const pid_t pid) noexcept {
    siginfo_t info{};
    // Bounded: EINTR only repeats the call, at most a few times.
    for (std::uint32_t tries{0U}; tries < 8U; ++tries) {
        info = siginfo_t{};
        const int done{::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT)};
        if ((done == 0) || (errno != EINTR)) {
            return (done == 0) && (info.si_pid == pid);
        }
    }
    return false;
}

/// Reaps @p pid, which has_ended(). @return its exit code.
std::int32_t reap(const pid_t pid) noexcept {
    int status{0};
    pid_t done{-1};
    for (std::uint32_t tries{0U}; tries < 8U; ++tries) {
        done = ::waitpid(pid, &status, WNOHANG);
        if ((done >= 0) || (errno != EINTR)) {
            break;
        }
    }
    return (done == pid) ? exit_code_of(status) : -1;
}

/// A pipe whose two ends are closed in any program this one starts (dup2() in the child gives the command its own,
/// inheritable copies): no command holds another one's pipe open.
bool make_pipe(std::array<int, 2U>& fds) noexcept {
#if defined(__linux__)
    return ::pipe2(fds.data(), O_CLOEXEC) == 0;
#else
    if (::pipe(fds.data()) != 0) {
        return false;
    }
    static_cast<void>(::fcntl(fds[0], F_SETFD, FD_CLOEXEC));  // NOLINT(cppcoreguidelines-pro-type-vararg)
    static_cast<void>(::fcntl(fds[1], F_SETFD, FD_CLOEXEC));  // NOLINT(cppcoreguidelines-pro-type-vararg)
    return true;
#endif
}

/// Reads the whole of a file of /proc (whose size is not known beforehand) into @p text, at most @p limit bytes.
bool read_proc_file(const std::string& path, const std::size_t limit, std::string& text) noexcept {
    text.clear();
    takt::File file{};
    takt::FileOptions options{};
    options.access = takt::FileAccess::kReadOnly;
    options.creation = takt::FileCreation::kOpenExisting;
    if (!takt::is_ok(file.open(path.c_str(), options))) {
        return false;
    }
    std::array<std::uint8_t, 16384U> chunk{};
    bool reading{true};
    // Bounded by the limit: each round adds at least one byte or ends.
    while (reading && (text.size() < limit)) {
        const takt::Result<std::size_t> got{file.read(takt::Span<std::uint8_t>{chunk.data(), chunk.size()})};
        if (!got.has_value() || (got.value() == 0U)) {
            reading = false;
        } else {
            // Deviation (MISRA C++:2023 Rule 8.2.5): the file's bytes are text.
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            text.append(reinterpret_cast<const char*>(chunk.data()), std::min(got.value(), limit - text.size()));
        }
    }
    static_cast<void>(file.close());
    return true;
}

/// "0100007F:1F90": how /proc/net/tcp writes 127.0.0.1 and a port.
std::string loopback_address(const std::uint16_t port) noexcept {
    constexpr std::string_view kDigits{"0123456789ABCDEF"};
    std::string text{"0100007F:"};
    for (std::uint32_t digit{0U}; digit < 4U; ++digit) {
        const std::uint32_t shift{12U - (4U * digit)};
        text.push_back(kDigits[(static_cast<std::uint32_t>(port) >> shift) & 0xFU]);
    }
    return text;
}

/// The inode of the socket of the connection from 127.0.0.1:@p client_port to 127.0.0.1:@p server_port (its
/// client's side), from /proc/net/tcp. @return true and @p inode when it is there.
bool connection_inode(const std::uint16_t client_port, const std::uint16_t server_port, std::string& inode) noexcept {
    std::string table{};
    if (!read_proc_file("/proc/net/tcp", 16U * 1024U * 1024U, table)) {
        return false;
    }
    const std::string local{loopback_address(client_port)};
    const std::string remote{loopback_address(server_port)};
    std::size_t start{0U};
    // Bounded: each round moves past one line of the table.
    while (start < table.size()) {
        std::size_t end{table.find('\n', start)};
        if (end == std::string::npos) {
            end = table.size();
        }
        // The fields, separated by spaces: "sl local remote st tx:rx tr:when retrnsmt uid timeout inode ...".
        std::array<std::string_view, 10U> fields{};
        std::size_t count{0U};
        std::size_t at{start};
        while ((at < end) && (count < fields.size())) {
            while ((at < end) && (table[at] == ' ')) {
                ++at;
            }
            const std::size_t field_start{at};
            while ((at < end) && (table[at] != ' ')) {
                ++at;
            }
            if (at > field_start) {
                fields[count] = std::string_view{table}.substr(field_start, at - field_start);
                ++count;
            }
        }
        if ((count == fields.size()) && (fields[1U] == local) && (fields[2U] == remote) && (fields[9U] != "0")) {
            inode = std::string{fields[9U]};
            return true;
        }
        start = end + 1U;
    }
    return false;
}

/// The process group of @p pid, from /proc/<pid>/stat (the field after "state ppid"); -1 when it cannot be read.
pid_t process_group_of(const std::string& pid) noexcept {
    std::string stat{};
    if (!read_proc_file("/proc/" + pid + "/stat", 4096U, stat)) {
        return -1;
    }
    // "pid (name) state ppid pgrp ...": the name may hold spaces and ')', so the fields count from the last ')'.
    const std::size_t close{stat.rfind(')')};
    if (close == std::string::npos) {
        return -1;
    }
    std::size_t at{close + 1U};
    std::uint32_t field{0U};
    // Bounded by the text: the third field after ')' is the process group.
    while ((at < stat.size()) && (field < 3U)) {
        while ((at < stat.size()) && (stat[at] == ' ')) {
            ++at;
        }
        ++field;
        if (field < 3U) {
            while ((at < stat.size()) && (stat[at] != ' ')) {
                ++at;
            }
        }
    }
    std::int64_t group{0};
    std::size_t digits{0U};
    while ((at < stat.size()) && (stat[at] >= '0') && (stat[at] <= '9') && (digits < 10U)) {
        group = (group * 10) + static_cast<std::int64_t>(stat[at] - '0');
        ++at;
        ++digits;
    }
    return (digits > 0U) ? static_cast<pid_t>(group) : -1;
}

/// Whether process @p pid holds the socket "socket:[@p inode]" (/proc/<pid>/fd).
bool holds_socket(const std::string& pid, const std::string& inode) noexcept {
    const std::string folder{"/proc/" + pid + "/fd"};
    DIR* const fds{::opendir(folder.c_str())};
    if (fds == nullptr) {
        return false;
    }
    const std::string wanted{"socket:[" + inode + "]"};
    std::array<char, 64U> target{};
    bool found{false};
    // Bounded: at most 65536 descriptors are looked at.
    for (std::uint32_t seen{0U}; (seen < 65536U) && !found; ++seen) {
        const dirent* const entry{::readdir(fds)};
        if (entry == nullptr) {
            break;
        }
        const std::string link{folder + "/" + static_cast<const char*>(entry->d_name)};
        const ssize_t length{::readlink(link.c_str(), target.data(), target.size())};
        found = (length > 0) && (static_cast<std::size_t>(length) == wanted.size()) &&
                (std::string_view{target.data(), static_cast<std::size_t>(length)} == wanted);
    }
    static_cast<void>(::closedir(fds));
    return found;
}

}  // namespace

ChildProcess::~ChildProcess() {
    terminate();
    std::int32_t code{0};
    if (wait(kTerminateGrace, code) == takt::Status::kTimeout) {
        terminate(true);
        static_cast<void>(wait(kTerminateGrace * 4, code));
    }
}

takt::Status ChildProcess::start(const std::string_view command, takt::File& output) noexcept {
    return launch(command, output, nullptr);
}

takt::Status ChildProcess::start(const std::string_view command, takt::File& output, takt::File& input) noexcept {
    if (input.is_open()) {
        return takt::Status::kInvalidArgument;
    }
    // A write to a command that has ended then fails with EPIPE instead of ending this program.
    struct sigaction ignore{};
    // Deviation (MISRA C++:2023 Rule 12.3.1): POSIX puts sigaction's handler in a union; SIG_IGN is the system's
    // cast of a constant to a handler.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access, cppcoreguidelines-pro-type-cstyle-cast)
    ignore.sa_handler = SIG_IGN;
    static_cast<void>(::sigemptyset(&ignore.sa_mask));
    static_cast<void>(::sigaction(SIGPIPE, &ignore, nullptr));
    return launch(command, output, &input);
}

takt::Status ChildProcess::launch(const std::string_view command, takt::File& output,
                                  takt::File* const input) noexcept {
    if (!valid_command(command) || output.is_open()) {
        return takt::Status::kInvalidArgument;
    }
    if (started()) {
        return takt::Status::kAlreadyRunning;
    }
    // NUL-terminated, made before fork(): the child may only call async-signal-safe functions.
    const std::string text{command};
    // Every end close-on-exec from the start: neither this command nor one another thread starts meanwhile inherits
    // them; the child's dup2()s below give it its own copies of the ends it needs.
    std::array<int, 2U> fds{-1, -1};
    if (!make_pipe(fds)) {
        return takt::Status::kSystemError;
    }
    std::array<int, 2U> in{-1, -1};  // The standard input's pipe, when the caller writes it.
    if ((input != nullptr) && !make_pipe(in)) {
        static_cast<void>(::close(fds[0]));
        static_cast<void>(::close(fds[1]));
        return takt::Status::kSystemError;
    }
    const pid_t pid{::fork()};
    if (pid == 0) {
        // The child: async-signal-safe calls only, then exec.
        static_cast<void>(::setpgid(0, 0));
        struct sigaction defaults{};
        // Deviation (MISRA C++:2023 Rule 12.3.1): as above, SIG_DFL in sigaction's union.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access, cppcoreguidelines-pro-type-cstyle-cast)
        defaults.sa_handler = SIG_DFL;
        static_cast<void>(::sigemptyset(&defaults.sa_mask));
        static_cast<void>(::sigaction(SIGPIPE, &defaults, nullptr));  // Ignored here (start() with input), not there.
        if (input != nullptr) {
            static_cast<void>(::dup2(in[0], STDIN_FILENO));
        } else {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open() is variadic in POSIX.
            const int null_fd{::open("/dev/null", O_RDONLY)};
            if (null_fd >= 0) {
                static_cast<void>(::dup2(null_fd, STDIN_FILENO));
            }
        }
        static_cast<void>(::dup2(fds[1], STDOUT_FILENO));
        static_cast<void>(::dup2(fds[1], STDERR_FILENO));
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): execl() takes the arguments as POSIX defines them.
        static_cast<void>(::execl("/bin/sh", "sh", "-c", text.c_str(), static_cast<char*>(nullptr)));
        ::_exit(127);
    }
    static_cast<void>(::close(fds[1]));
    if (input != nullptr) {
        static_cast<void>(::close(in[0]));
    }
    if (pid < 0) {
        static_cast<void>(::close(fds[0]));
        if (input != nullptr) {
            static_cast<void>(::close(in[1]));
        }
        return takt::Status::kSystemError;
    }
    static_cast<void>(::setpgid(pid, pid));  // Also here: whichever of the two runs first makes the group.
    takt::Status adopted{output.adopt(fds[0])};
    if (!takt::is_ok(adopted)) {
        static_cast<void>(::close(fds[0]));
    }
    if (input != nullptr) {
        const takt::Status kept{input->adopt(in[1])};
        if (!takt::is_ok(kept)) {
            static_cast<void>(::close(in[1]));
            adopted = takt::is_ok(adopted) ? kept : adopted;
        }
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    started_ = true;
    process_ = pid;
    return adopted;
}

void ChildProcess::terminate(const bool force) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    if (started_) {
        // The whole group: the shell and what it started. A group that has ended already gives ESRCH, no harm.
        static_cast<void>(::kill(-static_cast<pid_t>(process_), force ? SIGKILL : SIGTERM));
    }
}

takt::Status ChildProcess::wait(const std::chrono::milliseconds timeout, std::int32_t& exit_code) noexcept {
    std::intptr_t process{-1};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        if (!started_) {
            return takt::Status::kNotRunning;
        }
        process = process_;
    }
    const pid_t pid{static_cast<pid_t>(process)};
    const auto deadline{std::chrono::steady_clock::now() + timeout};
    bool ended{has_ended(pid)};
    // Bounded by the timeout, in steps of kPollStep.
    while (!ended && (std::chrono::steady_clock::now() < deadline)) {
        std::this_thread::sleep_for(kPollStep);
        ended = has_ended(pid);
    }
    if (!ended) {
        return takt::Status::kTimeout;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    // The programs it started, if any are left in its group, end with it: before it is reaped, so that the group's id
    // is still its own and cannot name another process's group.
    static_cast<void>(::kill(-pid, SIGKILL));
    exit_code = reap(pid);
    started_ = false;
    process_ = -1;
    job_ = 0;  // No job objects on POSIX.
    return takt::Status::kOk;
}

bool ChildProcess::owns_connection(const std::uint16_t client_port, const std::uint16_t server_port) const noexcept {
#if defined(__linux__)
    pid_t group{-1};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        if (!started_) {
            return false;
        }
        group = static_cast<pid_t>(process_);  // The command is its group's leader (setpgid()).
    }
    std::string inode{};
    if (!connection_inode(client_port, server_port, inode)) {
        return false;
    }
    DIR* const processes{::opendir("/proc")};
    if (processes == nullptr) {
        return false;
    }
    bool found{false};
    // Bounded: at most 1 << 20 entries of /proc are looked at.
    for (std::uint32_t seen{0U}; (seen < (1U << 20U)) && !found; ++seen) {
        const dirent* const entry{::readdir(processes)};
        if (entry == nullptr) {
            break;
        }
        const std::string name{static_cast<const char*>(entry->d_name)};
        const bool number{!name.empty() && (name.find_first_not_of("0123456789") == std::string::npos)};
        found = number && (process_group_of(name) == group) && holds_socket(name, inode);
    }
    static_cast<void>(::closedir(processes));
    return found;
#else
    static_cast<void>(client_port);
    static_cast<void>(server_port);
    return false;  // No /proc tables: no connection is taken for a command's.
#endif
}

}  // namespace logw
