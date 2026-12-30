#include "logw/text/format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace logw {
namespace {

constexpr std::int64_t kMinuteMilliseconds{60000};
constexpr std::int64_t kDayMilliseconds{86400000};
constexpr std::uint64_t kMillion{1000000U};
constexpr std::uint64_t kFirstMillionCount{10000000U};
constexpr std::uint64_t kMaxExactCount{999999999999U};
constexpr std::string_view kCountOverflow{"999999+"};

[[nodiscard]] char digit(const std::uint32_t value) noexcept {
    return static_cast<char>(static_cast<std::uint32_t>('0') + value);
}

void write_two_digits(const std::uint32_t value, TimeOfDayText& text, const std::size_t offset) noexcept {
    text[offset] = digit(value / 10U);
    text[offset + 1U] = digit(value % 10U);
}

/// Writes the decimal digits of @p value at the start of @p chars and returns their count.
/// @pre value < 10^kCountWidth
std::size_t write_decimal(std::uint64_t value, std::array<char, kCountWidth>& chars) noexcept {
    std::size_t length{0U};
    do {
        chars[kCountWidth - 1U - length] = digit(static_cast<std::uint32_t>(value % 10U));
        value /= 10U;
        ++length;
    } while (value != 0U);

    for (std::size_t i{0U}; i < length; ++i) {
        chars[i] = chars[kCountWidth - length + i];
    }
    return length;
}

}  // namespace

TimeOfDayText format_time_of_day(const std::int64_t unix_ms, const std::int32_t utc_offset_minutes) noexcept {
    const std::int64_t shifted{unix_ms + (static_cast<std::int64_t>(utc_offset_minutes) * kMinuteMilliseconds)};

    std::int64_t time_of_day{shifted % kDayMilliseconds};
    if (time_of_day < 0) {
        time_of_day += kDayMilliseconds;
    }

    const std::uint32_t milliseconds{static_cast<std::uint32_t>(time_of_day % 1000)};
    const std::int64_t seconds{time_of_day / 1000};
    const std::uint32_t hours{static_cast<std::uint32_t>(seconds / 3600)};
    const std::uint32_t minutes{static_cast<std::uint32_t>((seconds / 60) % 60)};
    const std::uint32_t secs{static_cast<std::uint32_t>(seconds % 60)};

    TimeOfDayText text{};
    write_two_digits(hours, text, 0U);
    text[2] = ':';
    write_two_digits(minutes, text, 3U);
    text[5] = ':';
    write_two_digits(secs, text, 6U);
    text[8] = '.';
    text[9] = digit(milliseconds / 100U);
    text[10] = digit((milliseconds / 10U) % 10U);
    text[11] = digit(milliseconds % 10U);
    return text;
}

CountText format_count(const std::uint64_t count) noexcept {
    CountText text{};
    if (count > kMaxExactCount) {
        for (std::size_t i{0U}; i < kCountOverflow.size(); ++i) {
            text.chars[i] = kCountOverflow[i];
        }
        text.length = kCountOverflow.size();
        return text;
    }

    if (count < kFirstMillionCount) {
        text.length = write_decimal(count, text.chars);
        return text;
    }

    text.length = write_decimal(count / kMillion, text.chars);
    text.chars[text.length] = 'M';
    ++text.length;
    return text;
}

}  // namespace logw
