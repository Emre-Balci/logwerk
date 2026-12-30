/// @file terminal.hpp
/// @brief The terminal the view draws on: its size, resize and quit events, raw output, and putting it back as it
///        was. Platform-specific code (terminal_posix.cpp, terminal_win32.cpp).
///
/// While a Terminal is open the screen is the terminal's **alternate screen** (the shell's text comes back when it
/// closes), the cursor is hidden, automatic wrapping at the right edge is off (so writing the last cell of a row
/// never scrolls the screen), and keys are read without echo. close() — also called by the destructor — restores
/// all of it, so the shell is left as it was even after Ctrl+C.
///
/// Process-wide effects while open, because terminals are process-wide:
/// - POSIX: handlers for SIGWINCH (resize), SIGINT and SIGTERM (quit) replace the previous ones, and the terminal's
///   termios is changed (no canonical mode, no echo; ISIG stays on, so Ctrl+C still raises SIGINT). Both are
///   restored by close().
/// - Windows: virtual-terminal processing and UTF-8 output (code page 65001) are turned on, the input mode reports
///   keys one by one and window size changes (quick edit is off, so a mouse selection cannot freeze the output),
///   and a console control handler turns Ctrl+C, Ctrl+Break and closing the window into a quit. Restored by close().
/// Only one Terminal can be open at a time in a process. Not for real-time threads (it does I/O).

#ifndef LOGW_TERMINAL_TERMINAL_HPP
#define LOGW_TERMINAL_TERMINAL_HPP

#include <chrono>
#include <cstdint>
#include <string_view>

#include "logw/terminal/keys.hpp"
#include "logw/view/layout.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// What Terminal::wait() saw.
enum class TerminalEvent : std::uint8_t {
    kNone,    ///< The timeout passed (or only keys without meaning were pressed).
    kResize,  ///< size() differs from the size that the previous wait() or open() saw.
    kQuit,    ///< Ctrl+C was pressed, or SIGINT/SIGTERM (POSIX) or a console close event (Windows).
};

/// Written by open(): the alternate screen, cursor hidden, wrapping off.
inline constexpr std::string_view kEnterSequence{"\x1b[?1049h\x1b[?25l\x1b[?7l"};
/// Written by close(): wrapping on, cursor shown, the main screen back, colours reset.
inline constexpr std::string_view kLeaveSequence{"\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l"};

/// The size returned when the system cannot tell.
inline constexpr Size kFallbackSize{80U, 24U};

/// Longest wait() timeout; longer ones are shortened to it.
inline constexpr std::chrono::milliseconds kMaxWait{1000};

class Terminal final {
public:
    Terminal() noexcept = default;
    /// Calls close().
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal(Terminal&&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    Terminal& operator=(Terminal&&) = delete;

    /// Takes over the terminal (see the file's comment) and writes kEnterSequence.
    /// Keys are read from standard input when it is a terminal, otherwise from the controlling terminal
    /// (POSIX: /dev/tty; Windows: CONIN$), so standard input may be a pipe that the caller reads
    /// (`app | logwerk tail -`).
    /// @return kOk; kNotSupported if standard output is not a terminal (a pipe, a file, a test runner), or there
    ///         is no terminal to read keys from, or, on Windows, the console has no virtual-terminal support
    ///         (before Windows 10 1809);
    ///         kAlreadyRunning if a Terminal is already open in this process; kSystemError if a system call
    ///         failed. On error nothing is left changed.
    [[nodiscard]] takt::Status open() noexcept;

    /// Writes kLeaveSequence and restores everything open() changed. Does nothing when not open; safe to call
    /// twice.
    void close() noexcept;

    [[nodiscard]] bool is_open() const noexcept {
        return open_;
    }

    /// The visible size in cells (POSIX: ioctl TIOCGWINSZ on standard output; Windows: the console window's
    /// rectangle, not its buffer). kFallbackSize when not open or when the system reports 0 columns or rows.
    [[nodiscard]] Size size() const noexcept;

    /// Waits at most @p timeout (0 … kMaxWait) for something to happen, then reports, in this order of priority:
    /// kQuit if a quit was requested since the previous call (keys read here, or the signals and console events
    /// above); kResize if size() differs from what the previous wait() (or open()) saw — sizes are compared on
    /// every call, so a resize is found even where no event announces it; otherwise kNone. A resize signal or
    /// event ends the wait early, and so does a key. The keys read are queued for next_key() (keys.hpp; at most
    /// KeyQueue::kCapacity wait, more are dropped). When not open: kQuit at once.
    [[nodiscard]] TerminalEvent wait(std::chrono::milliseconds timeout) noexcept;

    /// Takes the oldest key that wait() read into @p key (the view's quit key, 'q', is one of them).
    /// @return false when none is waiting.
    [[nodiscard]] bool next_key(Key& key) noexcept {
        return keys_.pop(key);
    }

    /// Writes all of @p text to standard output (POSIX: write(), continuing after partial writes and EINTR;
    /// Windows: WriteFile()), a bounded number of tries.
    /// @return kOk; kNotRunning when not open; kSystemError if a write failed (the rest is dropped).
    [[nodiscard]] takt::Status write(std::string_view text) noexcept;

private:
    bool open_{false};
    Size last_size_{};
    KeyQueue keys_{};
};

}  // namespace logw

#endif  // LOGW_TERMINAL_TERMINAL_HPP
