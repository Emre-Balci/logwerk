// The POSIX terminal backend (Linux, Android, macOS): see terminal.hpp. The state that signal handlers and
// close() need lives in this file, because only one Terminal can be open at a time.
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "logw/terminal/keys.hpp"
#include "logw/terminal/terminal.hpp"

namespace logw {
namespace {

static_assert(std::atomic<bool>::is_always_lock_free, "the signal handler needs lock-free atomics");
static_assert(std::atomic<int>::is_always_lock_free, "the signal handler needs lock-free atomics");

// Set by the signal handler, read and cleared by wait().
std::atomic<bool> g_quit{false};
// The write end of the self-pipe that wakes wait() when a signal arrives; -1 when closed.
std::atomic<int> g_wake_fd{-1};
// Whether a Terminal is open in this process.
std::atomic<bool> g_in_use{false};

// What open() changed, to be restored by close().
struct Saved final {
    termios mode{};
    struct sigaction winch{};
    struct sigaction interrupt{};
    struct sigaction terminate{};
    std::array<int, 2U> pipe{-1, -1};
    int input{-1};          // The keyboard: standard input, or /dev/tty when standard input is not a terminal.
    bool own_input{false};  // Whether input was opened by open() (and is closed by close()).
};
Saved g_saved{};

constexpr std::uint32_t kMaxWriteTries{100000U};
constexpr std::size_t kReadChunk{64U};
// Bytes of keys read at once: more than a frame's worth of typing, so that a sequence is rarely cut (keys.hpp).
constexpr std::size_t kKeyReadBytes{1024U};

// Async-signal-safe: atomics and write() only; errno is kept.
void on_signal(const int signal_number) noexcept {
    const int saved_errno{errno};
    if ((signal_number == SIGINT) || (signal_number == SIGTERM)) {
        g_quit.store(true);
    }
    const int fd{g_wake_fd.load()};
    if (fd >= 0) {
        const char byte{'!'};
        // A full pipe already wakes wait(), so a failed write loses nothing. (GCC ignores a cast to void on a
        // warn_unused_result function, hence the variable.)
        const ssize_t written{::write(fd, &byte, 1U)};
        static_cast<void>(written);
    }
    errno = saved_errno;
}

bool set_flags(const int fd, const int status_flags, const int descriptor_flags) noexcept {
    const int status{::fcntl(fd, F_GETFL)};
    const int descriptor{::fcntl(fd, F_GETFD)};
    return (status >= 0) && (descriptor >= 0) && (::fcntl(fd, F_SETFL, status | status_flags) == 0) &&
           (::fcntl(fd, F_SETFD, descriptor | descriptor_flags) == 0);
}

void close_input() noexcept {
    if (g_saved.own_input && (g_saved.input >= 0)) {
        static_cast<void>(::close(g_saved.input));
    }
    g_saved.input = -1;
    g_saved.own_input = false;
}

void close_pipe() noexcept {
    g_wake_fd.store(-1);
    for (int& fd : g_saved.pipe) {
        if (fd >= 0) {
            static_cast<void>(::close(fd));
            fd = -1;
        }
    }
}

takt::Status write_all(const std::string_view text) noexcept {
    std::size_t done{0U};
    std::uint32_t tries{0U};
    takt::Status status{takt::Status::kOk};
    while ((done < text.size()) && takt::is_ok(status)) {
        if (tries >= kMaxWriteTries) {
            status = takt::Status::kSystemError;
        } else {
            ++tries;
            const ssize_t written{::write(STDOUT_FILENO, text.data() + done, text.size() - done)};
            if (written > 0) {
                done += static_cast<std::size_t>(written);
            } else if ((written < 0) && ((errno == EINTR) || (errno == EAGAIN))) {
                // Try again (bounded by kMaxWriteTries).
            } else {
                status = takt::Status::kSystemError;
            }
        }
    }
    return status;
}

/// Reads the keys waiting on the keyboard into @p queue; true if one of them is Ctrl+C (with ISIG on it raises
/// SIGINT instead, but a terminal set otherwise sends the byte).
bool read_keys(KeyQueue& queue) noexcept {
    std::array<char, kKeyReadBytes> keys{};
    bool quit{false};
    const ssize_t count{::read(g_saved.input, keys.data(), keys.size())};
    if (count > 0) {
        const std::string_view bytes{keys.data(), static_cast<std::size_t>(count)};
        decode_terminal_input(bytes, queue);
        quit = (bytes.find('\x03') != std::string_view::npos);
    }
    return quit;
}

void drain_wake_pipe() noexcept {
    std::array<char, kReadChunk> bytes{};
    // Non-blocking: stops when empty. Bounded: each round removes up to kReadChunk bytes of a finite pipe.
    for (std::uint32_t round{0U}; round < 1024U; ++round) {
        if (::read(g_saved.pipe[0], bytes.data(), bytes.size()) <= 0) {
            break;
        }
    }
}

}  // namespace

Terminal::~Terminal() {
    close();
}

takt::Status Terminal::open() noexcept {
    if (::isatty(STDOUT_FILENO) == 0) {
        return takt::Status::kNotSupported;
    }
    if (g_in_use.exchange(true)) {
        return takt::Status::kAlreadyRunning;
    }
    takt::Status status{takt::Status::kOk};
    // Keys come from the controlling terminal, so that standard input can be a pipe (`app | logwerk tail -`).
    if (::isatty(STDIN_FILENO) != 0) {
        g_saved.input = STDIN_FILENO;
        g_saved.own_input = false;
    } else {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open() is variadic in POSIX.
        g_saved.input = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
        g_saved.own_input = (g_saved.input >= 0);
        if ((g_saved.input < 0) || (::isatty(g_saved.input) == 0)) {
            status = takt::Status::kNotSupported;
        }
    }
    // pipe() and fcntl() instead of pipe2(), which macOS lacks.
    if ((::pipe(g_saved.pipe.data()) != 0) || !set_flags(g_saved.pipe[0], O_NONBLOCK, FD_CLOEXEC) ||
        !set_flags(g_saved.pipe[1], O_NONBLOCK, FD_CLOEXEC)) {
        status = takt::Status::kSystemError;
    }
    bool have_mode{false};
    if (takt::is_ok(status)) {
        have_mode = (::tcgetattr(g_saved.input, &g_saved.mode) == 0);
        if (!have_mode) {
            status = takt::Status::kSystemError;
        }
    }
    if (takt::is_ok(status)) {
        termios raw{g_saved.mode};
        raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        if (::tcsetattr(g_saved.input, TCSANOW, &raw) != 0) {
            status = takt::Status::kSystemError;
        }
    }
    if (takt::is_ok(status)) {
        g_quit.store(false);
        g_wake_fd.store(g_saved.pipe[1]);
        struct sigaction action{};
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): POSIX defines sa_handler in a union.
        action.sa_handler = &on_signal;
        static_cast<void>(::sigemptyset(&action.sa_mask));
        // SA_RESTART: a resize that lands on another thread (tail's reader, blocked in read()) restarts its call rather
        // than failing it with EINTR; the view's own wait is woken by the pipe the handler writes to.
        action.sa_flags = SA_RESTART;
        static_cast<void>(::sigaction(SIGWINCH, &action, &g_saved.winch));
        static_cast<void>(::sigaction(SIGINT, &action, &g_saved.interrupt));
        static_cast<void>(::sigaction(SIGTERM, &action, &g_saved.terminate));
        open_ = true;
        last_size_ = size();
        keys_.clear();
        status = write_all(kEnterSequence);
        if (!takt::is_ok(status)) {
            close();
        }
    } else {
        if (have_mode) {
            static_cast<void>(::tcsetattr(g_saved.input, TCSANOW, &g_saved.mode));
        }
        close_input();
        close_pipe();
        g_in_use.store(false);
    }
    return status;
}

void Terminal::close() noexcept {
    if (open_) {
        static_cast<void>(write_all(kLeaveSequence));
        static_cast<void>(::sigaction(SIGWINCH, &g_saved.winch, nullptr));
        static_cast<void>(::sigaction(SIGINT, &g_saved.interrupt, nullptr));
        static_cast<void>(::sigaction(SIGTERM, &g_saved.terminate, nullptr));
        static_cast<void>(::tcsetattr(g_saved.input, TCSANOW, &g_saved.mode));
        close_input();
        close_pipe();
        open_ = false;
        g_in_use.store(false);
    }
}

Size Terminal::size() const noexcept {
    Size result{kFallbackSize};
    winsize window{};
    if (open_ && (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &window) == 0) && (window.ws_col > 0U) && (window.ws_row > 0U)) {
        result = Size{window.ws_col, window.ws_row};
    }
    return result;
}

TerminalEvent Terminal::wait(const std::chrono::milliseconds timeout) noexcept {
    if (!open_) {
        return TerminalEvent::kQuit;
    }
    const std::chrono::milliseconds clamped{(timeout < std::chrono::milliseconds{0})
                                                ? std::chrono::milliseconds{0}
                                                : ((timeout > kMaxWait) ? kMaxWait : timeout)};
    std::array<pollfd, 2U> fds{};
    fds[0].fd = g_saved.input;
    fds[0].events = POLLIN;
    fds[1].fd = g_saved.pipe[0];
    fds[1].events = POLLIN;
    // EINTR (a signal) is as good as a wake-up: the flags and the size are checked below either way.
    const int ready{::poll(fds.data(), fds.size(), static_cast<int>(clamped.count()))};
    bool quit{false};
    if (ready > 0) {
        if ((fds[0].revents & POLLIN) != 0) {
            quit = read_keys(keys_);
        }
        if ((fds[1].revents & POLLIN) != 0) {
            drain_wake_pipe();
        }
    }
    quit = g_quit.exchange(false) || quit;
    TerminalEvent event{TerminalEvent::kNone};
    const Size now{size()};
    if (quit) {
        event = TerminalEvent::kQuit;
    } else if ((now.columns != last_size_.columns) || (now.rows != last_size_.rows)) {
        event = TerminalEvent::kResize;
    } else {
        // Nothing happened.
    }
    last_size_ = now;
    return event;
}

takt::Status Terminal::write(const std::string_view text) noexcept {
    return open_ ? write_all(text) : takt::Status::kNotRunning;
}

}  // namespace logw
