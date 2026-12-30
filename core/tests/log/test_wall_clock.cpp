#include <chrono>
#include <cstdint>

#include "logw/log/wall_clock.hpp"
#include "test_framework.hpp"

namespace {

takt::TimePoint at_ns(const std::int64_t nanoseconds) noexcept {
    return takt::TimePoint{std::chrono::nanoseconds{nanoseconds}};
}

}  // namespace

TEST_CASE(wall_clock_maps_through_its_anchor) {
    const logw::WallClock clock{1000, at_ns(1000000000)};
    CHECK(clock.anchor_unix_ms() == 1000);
    CHECK(clock.anchor() == at_ns(1000000000));
    CHECK(clock.to_unix_ms(at_ns(1000000000)) == 1000);
    CHECK(clock.to_unix_ms(at_ns(1001000000)) == 1001);
    CHECK(clock.to_unix_ms(at_ns(1001999999)) == 1001);  // Rounded down.
    CHECK(clock.to_unix_ms(at_ns(999999999)) == 999);    // 1 ns before the anchor: floor, not toward zero.
    CHECK(clock.to_unix_ms(at_ns(999000000)) == 999);
    CHECK(clock.to_unix_ms(at_ns(998999999)) == 998);
    CHECK(clock.to_unix_ms(at_ns(61000000000)) == 61000);
}

TEST_CASE(wall_clock_now) {
    const std::int64_t before{logw::unix_now_ms()};
    const logw::WallClock clock{logw::WallClock::now()};
    const std::int64_t after{logw::unix_now_ms()};
    CHECK(before > 1700000000000);  // After 2023-11-14: the system clock is plausible.
    CHECK(clock.anchor_unix_ms() >= before);
    CHECK(clock.anchor_unix_ms() <= after);
    const std::int64_t mapped{clock.to_unix_ms(takt::MonotonicClock::now())};
    CHECK(mapped >= clock.anchor_unix_ms());
    CHECK(mapped <= logw::unix_now_ms() + 1);
}

TEST_CASE(wall_clock_local_offset_is_in_range) {
    const std::int32_t now_offset{logw::local_utc_offset_minutes(logw::unix_now_ms())};
    CHECK(now_offset >= -1440);
    CHECK(now_offset <= 1440);
    const std::int32_t epoch_offset{logw::local_utc_offset_minutes(-1)};  // Floors to second -1.
    CHECK(epoch_offset >= -1440);
    CHECK(epoch_offset <= 1440);
}
