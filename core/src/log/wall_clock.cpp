#include "logw/log/wall_clock.hpp"

#include <chrono>
#include <ctime>

namespace logw {
namespace {

constexpr std::int64_t kMillisPerSecond{1000};
constexpr std::int32_t kMaxOffsetMinutes{1440};

/// floor(value / divisor) for a positive divisor.
constexpr std::int64_t floor_divide(const std::int64_t value, const std::int64_t divisor) noexcept {
    std::int64_t quotient{value / divisor};
    if (((value % divisor) != 0) && (value < 0)) {
        --quotient;
    }
    return quotient;
}

}  // namespace

std::int64_t unix_now_ms() noexcept {
    // Consumer side only: the wall clock is never read on the producer path (AGENTS.md, "Rules").
    const auto since_epoch{std::chrono::system_clock::now().time_since_epoch()};
    return std::chrono::floor<std::chrono::milliseconds>(since_epoch).count();
}

std::int32_t local_utc_offset_minutes(const std::int64_t unix_ms) noexcept {
    const std::time_t seconds{floor_divide(unix_ms, kMillisPerSecond)};
    std::int64_t offset_seconds{0};
    bool converted{false};
#if defined(_WIN32)
    std::tm local{};
    if (::localtime_s(&local, &seconds) == 0) {
        // _mkgmtime() reads the local fields as if they were UTC: the difference is the offset.
        const std::time_t as_utc{::_mkgmtime(&local)};
        if (as_utc != static_cast<std::time_t>(-1)) {
            offset_seconds = static_cast<std::int64_t>(as_utc) - static_cast<std::int64_t>(seconds);
            converted = true;
        }
    }
#else
    std::tm local{};
    if (::localtime_r(&seconds, &local) != nullptr) {
        offset_seconds = local.tm_gmtoff;
        converted = true;
    }
#endif
    std::int32_t minutes{0};
    if (converted) {
        const std::int64_t whole_minutes{floor_divide(offset_seconds, 60)};
        if (whole_minutes > kMaxOffsetMinutes) {
            minutes = kMaxOffsetMinutes;
        } else if (whole_minutes < -kMaxOffsetMinutes) {
            minutes = -kMaxOffsetMinutes;
        } else {
            minutes = static_cast<std::int32_t>(whole_minutes);
        }
    }
    return minutes;
}

WallClock WallClock::now() noexcept {
    const std::int64_t unix_ms{unix_now_ms()};
    return WallClock{unix_ms, takt::MonotonicClock::now()};
}

std::int64_t WallClock::to_unix_ms(const takt::TimePoint time) const noexcept {
    return anchor_unix_ms_ + std::chrono::floor<std::chrono::milliseconds>(time - anchor_).count();
}

}  // namespace logw
