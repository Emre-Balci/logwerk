#include "logw/log/logger.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "logw/text/width.hpp"

namespace logw {
namespace {

// takt::format_log_record() writes "<seconds>.<nanoseconds> <LEVEL> <message>\n". Formatting a copy of the
// record whose time is 0 and level is DEBUG fixes that prefix, so the message starts at a known offset.
constexpr std::string_view kFixedPrefix{"0.000000000 DEBUG "};

// The prefix, the message and the '\n'; one more byte, so that a message cut by kMaxMessageLength is still told
// apart from one that is exactly that long (utf8_prefix_bytes() then cuts it at a code point).
constexpr std::size_t kLineBufferSize{kFixedPrefix.size() + kMaxMessageLength + 2U};

}  // namespace

std::size_t format_message(const Record& record, const takt::Span<char> out) noexcept {
    takt::LogRecord fixed{record.base};
    fixed.time = takt::TimePoint{};
    fixed.level = takt::LogLevel::kDebug;

    std::array<char, kLineBufferSize> line{};
    const std::size_t length{takt::format_log_record(fixed, takt::Span<char>{line.data(), line.size()})};

    std::size_t written{0U};
    if (length > kFixedPrefix.size()) {
        std::size_t message_length{length - kFixedPrefix.size()};
        if (line[length - 1U] == '\n') {
            --message_length;  // format_log_record() always ends the line with '\n'.
        }
        const std::string_view message{line.data() + kFixedPrefix.size(), message_length};
        const std::size_t limit{std::min(out.size(), kMaxMessageLength)};
        written = message.copy(out.data(), utf8_prefix_bytes(message, limit));
    }
    return written;
}

// Instances of the producer path, so that the compilers, clang-tidy and the merge gate check its body with the core.
template void Logger<16U>::log<>(Level, const char*) noexcept TAKT_NONBLOCKING;
template void Logger<16U>::log<std::int64_t, double, const char*>(Level, const char*, const std::int64_t&,
                                                                  const double&,
                                                                  const char* const&) noexcept TAKT_NONBLOCKING;

}  // namespace logw
