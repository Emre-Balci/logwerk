/// @file wall_clock.hpp
/// @brief Turning MonotonicClock times into the wall-clock times shown to people, on the consumer side.
///
/// Producers stamp records with takt::MonotonicClock (taktwerk's rule: never the wall clock on the real-time
/// path). The screen shows a time of day, so the draining thread maps monotonic times to Unix milliseconds with
/// one anchor: a (wall, monotonic) pair read once at start. Later changes of the system clock (NTP steps, a
/// user setting the time) do not move times already mapped, and records keep their order on the screen.

#ifndef LOGW_LOG_WALL_CLOCK_HPP
#define LOGW_LOG_WALL_CLOCK_HPP

#include <cstdint>

#include "takt/time/clock.hpp"

namespace logw {

/// The system's wall clock now, in milliseconds since 1970-01-01T00:00:00Z (std::chrono::system_clock,
/// rounded down). Consumer side only.
[[nodiscard]] std::int64_t unix_now_ms() noexcept;

/// The local time zone's offset from UTC at @p unix_ms, in minutes (e.g. +180 for UTC+3, -300 for UTC-5),
/// from the C library (localtime_r on POSIX, localtime_s on Windows; TZ and daylight saving time respected).
/// @return the offset, clamped to -1440 … 1440; 0 if the C library cannot convert @p unix_ms.
[[nodiscard]] std::int32_t local_utc_offset_minutes(std::int64_t unix_ms) noexcept;

/// Maps MonotonicClock times to Unix milliseconds through one anchor.
class WallClock final {
public:
    /// The anchor: Unix time @p anchor_unix_ms corresponds to monotonic time @p anchor.
    constexpr WallClock(const std::int64_t anchor_unix_ms, const takt::TimePoint anchor) noexcept
        : anchor_unix_ms_{anchor_unix_ms}, anchor_{anchor} {}

    /// An anchor read now: unix_now_ms() and MonotonicClock::now(), one directly after the other.
    [[nodiscard]] static WallClock now() noexcept;

    /// @return anchor_unix_ms + floor((time - anchor) / 1 ms). The floor rounds toward minus infinity, so a time
    ///         1 ns before the anchor maps to anchor_unix_ms - 1.
    [[nodiscard]] std::int64_t to_unix_ms(takt::TimePoint time) const noexcept;

    [[nodiscard]] constexpr std::int64_t anchor_unix_ms() const noexcept {
        return anchor_unix_ms_;
    }

    [[nodiscard]] constexpr takt::TimePoint anchor() const noexcept {
        return anchor_;
    }

private:
    std::int64_t anchor_unix_ms_;
    takt::TimePoint anchor_;
};

}  // namespace logw

#endif  // LOGW_LOG_WALL_CLOCK_HPP
