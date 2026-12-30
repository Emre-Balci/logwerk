#include <cstdint>
#include <string_view>

#include "logw/text/format.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] std::string_view time_text(const logw::TimeOfDayText& text) noexcept {
    return std::string_view{text.data(), text.size()};
}

void check_time(const std::int64_t unix_ms, const std::int32_t utc_offset_minutes, const std::string_view expected) {
    const logw::TimeOfDayText text{logw::format_time_of_day(unix_ms, utc_offset_minutes)};
    CHECK(time_text(text) == expected);
}

void check_count(const std::uint64_t count, const std::string_view expected) {
    const logw::CountText text{logw::format_count(count)};
    CHECK(text.view() == expected);
    CHECK(text.length == expected.size());
    CHECK(text.length <= logw::kCountWidth);
}

}  // namespace

TEST_CASE(format_no_time_has_the_width_of_a_time) {
    CHECK(logw::kNoTime.size() == logw::kTimeOfDayWidth);
}

TEST_CASE(format_time_of_day_midnight_and_offsets) {
    check_time(0, 0, std::string_view{"00:00:00.000"});
    check_time(0, 180, std::string_view{"03:00:00.000"});
    check_time(0, -60, std::string_view{"23:00:00.000"});
    check_time(0, 1440, std::string_view{"00:00:00.000"});
}

TEST_CASE(format_time_of_day_milliseconds) {
    check_time(1732442401234, 0, std::string_view{"10:00:01.234"});
    check_time(90061001, 0, std::string_view{"01:01:01.001"});
}

TEST_CASE(format_time_of_day_wraps_to_the_previous_day) {
    check_time(-1, 0, std::string_view{"23:59:59.999"});
    check_time(86399999, 0, std::string_view{"23:59:59.999"});
}

TEST_CASE(format_count_decimal_digits) {
    check_count(0U, std::string_view{"0"});
    check_count(42U, std::string_view{"42"});
    check_count(9999999U, std::string_view{"9999999"});
}

TEST_CASE(format_count_whole_millions) {
    check_count(10000000U, std::string_view{"10M"});
    check_count(10999999U, std::string_view{"10M"});
    check_count(123456789U, std::string_view{"123M"});
    check_count(999999999999U, std::string_view{"999999M"});
}

TEST_CASE(format_count_above_the_largest_million_count) {
    check_count(1000000000000U, std::string_view{"999999+"});
    check_count(UINT64_MAX, std::string_view{"999999+"});
}
