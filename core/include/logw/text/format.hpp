/// @file format.hpp
/// @brief The short texts of the screen: a time of day, a count.

#ifndef LOGW_TEXT_FORMAT_HPP
#define LOGW_TEXT_FORMAT_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace logw {

/// Characters of a time of day: "HH:MM:SS.mmm".
inline constexpr std::size_t kTimeOfDayWidth{12U};

/// The text shown in place of a time when there is none: "--:--:--.---".
inline constexpr std::string_view kNoTime{"--:--:--.---"};

/// A time of day as text: kTimeOfDayWidth characters, no terminator.
using TimeOfDayText = std::array<char, kTimeOfDayWidth>;

/// Formats the time of day of @p unix_ms (milliseconds since 1970-01-01T00:00:00Z) shifted by
/// @p utc_offset_minutes (the local time zone's offset, e.g. +180 for UTC+3) as "HH:MM:SS.mmm", 24-hour clock,
/// zero-padded.
///
/// Computed in std::int64_t: t = unix_ms + utc_offset_minutes × 60 000, then the time of day is
/// t mod 86 400 000 taken in 0 … 86 399 999 (a negative t wraps to the previous day: t = -1 gives
/// "23:59:59.999"). Examples: (0, 0) → "00:00:00.000"; (0, 180) → "03:00:00.000";
/// (1 732 442 401 234, 0) → "10:00:01.234"; (-1, 0) → "23:59:59.999".
/// @pre -1440 <= utc_offset_minutes <= 1440, and |unix_ms| < 2^62 (no overflow).
[[nodiscard]] TimeOfDayText format_time_of_day(std::int64_t unix_ms, std::int32_t utc_offset_minutes) noexcept;

/// Characters of format_count()'s text, at most.
inline constexpr std::size_t kCountWidth{7U};

/// A count as text: its characters, and how many of them are used (1 to kCountWidth).
struct CountText final {
    std::array<char, kCountWidth> chars{};
    std::size_t length{0U};

    [[nodiscard]] std::string_view view() const noexcept {
        return std::string_view{chars.data(), length};
    }
};

/// Formats a count in at most kCountWidth characters:
/// - 0 to 9 999 999: the decimal digits ("0", "42", "9999999");
/// - 10 000 000 to 999 999 999 999: the whole millions (count / 1 000 000, rounded down) followed by "M"
///   ("10M" for 10 000 000 and for 10 999 999, "999999M");
/// - above: "999999+" .
[[nodiscard]] CountText format_count(std::uint64_t count) noexcept;

}  // namespace logw

#endif  // LOGW_TEXT_FORMAT_HPP
