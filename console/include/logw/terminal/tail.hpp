/// @file tail.hpp
/// @brief Reading another program's output for `logwerk tail <file | ->`: bytes split into lines,
///        each line read by a LineFormat (log/line_format.hpp) and put into a LineInbox that the view drains.
///
/// The reading runs on its own thread (the command's), never on a real-time one: it blocks in File::read().

#ifndef LOGW_TERMINAL_TAIL_HPP
#define LOGW_TERMINAL_TAIL_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw {

/// Receives one line of LineSplitter: without its '\n', and without a '\r' just before that '\n'.
using LineHandler = void (*)(std::string_view line, void* context) noexcept;

/// Default and largest LineSplitter::max_line_bytes().
inline constexpr std::size_t kDefaultTailLineBytes{4096U};
inline constexpr std::size_t kMaxTailLineBytes{kMaxInboxLineBytes};

/// Splits a stream of bytes, given in pieces of any size, into lines. Consumer side: it holds at most
/// max_line_bytes() bytes of a line (reserved by the constructor), whatever the input.
class LineSplitter final {
public:
    /// @param max_line_bytes the longest line kept, clamped to 1 … kMaxTailLineBytes.
    explicit LineSplitter(std::size_t max_line_bytes = kDefaultTailLineBytes) noexcept;

    /// Splits @p bytes, continuing the line that earlier calls left unfinished, and calls @p handler once per
    /// line that ends in @p bytes ('\n'), in order. A '\r' directly before a '\n' is not part of the line; any
    /// other '\r' is. A line longer than max_line_bytes() is passed cut to
    /// utf8_prefix_bytes(line, max_line_bytes()) bytes (text/width.hpp), as soon as its '\n' arrives; the bytes
    /// past the limit are dropped as they come, never stored.
    /// @pre handler != nullptr
    void feed(std::string_view bytes, LineHandler handler, void* context) noexcept;

    /// The end of the input: passes the unfinished line, if it has at least one byte (a lone '\r' left at the
    /// end counts as a byte of the line), as feed() would, then starts afresh.
    /// @pre handler != nullptr
    void finish(LineHandler handler, void* context) noexcept;

    /// Forgets the unfinished line (a followed file was truncated).
    void reset() noexcept;

    [[nodiscard]] std::size_t max_line_bytes() const noexcept {
        return max_line_bytes_;
    }

private:
    std::string line_{};      // The unfinished line: at most max_line_bytes_ + 1 bytes (a pending '\r').
    std::size_t length_{0U};  // Bytes of the unfinished line seen so far, kept or dropped.
    std::size_t max_line_bytes_{kDefaultTailLineBytes};
};

/// How read_stream() reads.
/// How long a followed file is waited on at its end before it is read again. Short, so that lines written one
/// by one show as they come rather than in clumps (200 ms gave about five updates a second); a read and a size
/// check this often cost next to nothing.
inline constexpr std::chrono::milliseconds kTailPollInterval{20};

struct TailOptions final {
    /// false: read until the end of the input, then return (a pipe, or a snapshot). true: at the end, wait
    /// poll_interval and read again, until stop (a growing log file).
    bool follow{false};
    std::chrono::milliseconds poll_interval{kTailPollInterval};
};

/// Limits of read_stream().
inline constexpr std::size_t kTailReadChunk{65536U};

/// Reads @p file from its current position in chunks of at most kTailReadChunk bytes, splits them with
/// @p splitter, and for each line pushes read_line(format, line)'s level and message into @p inbox with the
/// time unix_now_ms() (log/wall_clock.hpp) — the time the line was read. A line the inbox drops is counted by
/// the inbox.
/// - Without follow: at the end of the input (File::read() returns 0), calls splitter.finish() and returns.
/// - With follow: at the end of the input, sleeps options.poll_interval (in steps of at most 50 ms, checking
///   @p stop between them) and reads again. If the file's size (File::size()) is then smaller than the bytes
///   read so far, the file was truncated: splitter.reset(), seek to the start, and read from there.
/// - Returns as soon as @p stop is true (checked before every read), without finish().
/// @return kOk at the end of the input (without follow) or when stopped; the first error of File::read(),
///         File::size() or File::seek() otherwise (the lines before it are pushed).
[[nodiscard]] takt::Status read_stream(takt::File& file, LineSplitter& splitter, const LineFormat& format,
                                       LineInbox& inbox, const TailOptions& options,
                                       const std::atomic<bool>& stop) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_TAIL_HPP
