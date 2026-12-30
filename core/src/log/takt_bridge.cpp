#include "logw/log/takt_bridge.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/core/assert.hpp"
#include "takt/core/status.hpp"

namespace logw {
namespace {

constexpr std::size_t kMaxSecondDigits{10U};
constexpr std::size_t kNanosecondDigits{9U};
constexpr std::int64_t kDecimalBase{10};

[[nodiscard]] constexpr bool is_ascii_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

/// Removes a trailing '\n', then a trailing '\r' (a CRLF line ending, as taktwerk writes it).
[[nodiscard]] constexpr std::string_view strip_line_ending(std::string_view text) noexcept {
    if ((!text.empty()) && (text.back() == '\n')) {
        text.remove_suffix(1U);
    }
    if ((!text.empty()) && (text.back() == '\r')) {
        text.remove_suffix(1U);
    }
    return text;
}

}  // namespace

takt::Status parse_takt_line(const std::string_view text, TaktLine& line) noexcept {
    const std::string_view content{strip_line_ending(text)};
    std::size_t position{0U};

    const std::size_t seconds_start{position};
    while ((position < content.size()) && is_ascii_digit(content[position])) {
        ++position;
    }
    const std::size_t seconds_digits{position - seconds_start};
    if ((seconds_digits == 0U) || (seconds_digits > kMaxSecondDigits)) {
        return takt::Status::kInvalidArgument;
    }
    std::int64_t seconds{0};
    for (std::size_t i{seconds_start}; i < position; ++i) {
        seconds = (seconds * kDecimalBase) + static_cast<std::int64_t>(content[i] - '0');
    }
    if (seconds > kMaxTaktSeconds) {
        return takt::Status::kInvalidArgument;
    }

    if ((position >= content.size()) || (content[position] != '.')) {
        return takt::Status::kInvalidArgument;
    }
    ++position;

    const std::size_t nanoseconds_start{position};
    while ((position < content.size()) && is_ascii_digit(content[position])) {
        ++position;
    }
    if ((position - nanoseconds_start) != kNanosecondDigits) {
        return takt::Status::kInvalidArgument;
    }
    std::int64_t nanoseconds{0};
    for (std::size_t i{nanoseconds_start}; i < position; ++i) {
        nanoseconds = (nanoseconds * kDecimalBase) + static_cast<std::int64_t>(content[i] - '0');
    }

    if ((position >= content.size()) || (content[position] != ' ')) {
        return takt::Status::kInvalidArgument;
    }
    ++position;

    const std::size_t level_start{position};
    while ((position < content.size()) && (content[position] != ' ')) {
        ++position;
    }
    if ((position == level_start) || (position >= content.size())) {
        return takt::Status::kInvalidArgument;
    }
    Level level{Level::kInfo};
    const takt::Status status{parse_level(content.substr(level_start, position - level_start), level)};
    if (!takt::is_ok(status)) {
        return status;
    }
    ++position;

    // Everything is parsed: only now is the caller's line changed.
    line.time = takt::TimePoint{} + std::chrono::seconds{seconds} + std::chrono::nanoseconds{nanoseconds};
    line.level = level;
    line.message = content.substr(position);
    return takt::Status::kOk;
}

void takt_sink(const char* const text, const std::size_t length, void* const context) noexcept {
    TAKT_ASSERT(context != nullptr);
    TAKT_ASSERT((text != nullptr) || (length == 0U));
    // The guards drop the line when assertions are disabled.
    if (context == nullptr) {
        return;
    }
    TaktBridge& bridge{*static_cast<TaktBridge*>(context)};
    TAKT_ASSERT(bridge.inbox != nullptr);
    TAKT_ASSERT(bridge.clock != nullptr);
    if ((bridge.inbox == nullptr) || (bridge.clock == nullptr)) {
        return;
    }

    const std::string_view input{(text != nullptr) ? std::string_view{text, length} : std::string_view{}};
    const std::string_view line{strip_line_ending(input)};
    TaktLine parsed{};
    if (takt::is_ok(parse_takt_line(line, parsed))) {
        // A full inbox drops the line and counts it.
        static_cast<void>(bridge.inbox->push(parsed.level, bridge.clock->to_unix_ms(parsed.time), parsed.message));
    } else {
        // A full inbox drops the line and counts it.
        static_cast<void>(bridge.inbox->push(detect_level(line, Level::kInfo), unix_now_ms(), line));
    }
}

}  // namespace logw
