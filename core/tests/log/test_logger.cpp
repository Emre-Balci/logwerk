#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "logw/log/logger.hpp"
#include "test_framework.hpp"

namespace {

/// What a drain saw: a copy of each entry.
struct Seen final {
    takt::TimePoint time{};
    logw::Level level{logw::Level::kInfo};
    std::string message{};
};

void collect(const logw::Entry& entry, void* const context) noexcept {
    static_cast<std::vector<Seen>*>(context)->push_back(Seen{entry.time, entry.level, std::string{entry.message}});
}

takt::TimePoint at_ns(const std::int64_t nanoseconds) noexcept {
    return takt::TimePoint{std::chrono::nanoseconds{nanoseconds}};
}

logw::Record make_record(const char* const format) noexcept {
    logw::Record record{};
    record.base.format = format;
    return record;
}

std::string format(const logw::Record& record, const std::size_t out_size) {
    std::array<char, logw::kMaxMessageLength + 8U> buffer{};
    const std::size_t length{logw::format_message(record, takt::Span<char>{buffer.data(), out_size})};
    return std::string{buffer.data(), length};
}

// Formats with static storage duration, as the contract requires.
const std::string& long_format() {
    static const std::string text(600U, 'a');
    return text;
}

const std::string& format_with_e_acute_at_the_cut() {
    static const std::string text{std::string(479U, 'a') + "\xC3\xA9" + "bc"};
    return text;
}

logw::Logger<8U> g_filter_log{logw::Level::kWarn};
logw::Logger<4U> g_small_log{};
logw::Logger<16U> g_order_log{};
logw::Logger<1024U> g_threads_log{};

}  // namespace

TEST_CASE(logger_record_is_trivially_copyable) {
    CHECK(std::is_trivially_copyable_v<logw::Record>);
    CHECK(std::is_nothrow_default_constructible_v<logw::Record>);
}

TEST_CASE(logger_format_message_replaces_placeholders) {
    logw::Record record{make_record("x {} y {} {{}} {}")};
    record.base.argument_count = 2U;
    record.base.arguments[0] = takt::LogArgument{7};
    record.base.arguments[1] = takt::LogArgument{"ab"};
    record.base.time = at_ns(123456789012);
    record.level = logw::Level::kFatal;
    // The time and the level are not part of the message; a missing argument prints "{}".
    CHECK(format(record, logw::kMaxMessageLength) == std::string{"x 7 y ab {} {}"});
    // An argument's control characters print as '?' (taktwerk's rule).
    logw::Record control{make_record("[{}]")};
    control.base.argument_count = 1U;
    control.base.arguments[0] = takt::LogArgument{"a\nb\x1b"};
    CHECK(format(control, logw::kMaxMessageLength) == std::string{"[a?b?]"});
}

TEST_CASE(logger_format_message_edge_cases) {
    CHECK(format(logw::Record{}, logw::kMaxMessageLength).empty());  // A null format.
    CHECK(format(make_record(""), logw::kMaxMessageLength).empty());
    logw::Record record{make_record("x {} y")};
    record.base.argument_count = 1U;
    record.base.arguments[0] = takt::LogArgument{7};
    CHECK(format(record, 5U) == std::string{"x 7 y"});
    CHECK(format(record, 3U) == std::string{"x 7"});
    CHECK(format(record, 0U).empty());
    // Long messages are cut to kMaxMessageLength bytes, at a code point.
    CHECK(format(make_record(long_format().c_str()), logw::kMaxMessageLength + 8U) ==
          std::string(logw::kMaxMessageLength, 'a'));
    CHECK(format(make_record(format_with_e_acute_at_the_cut().c_str()), logw::kMaxMessageLength + 8U) ==
          std::string(479U, 'a'));
}

TEST_CASE(logger_filters_below_the_minimum_level) {
    CHECK(!g_filter_log.enabled(logw::Level::kInfo));
    CHECK(g_filter_log.enabled(logw::Level::kWarn));
    CHECK(g_filter_log.enabled(logw::Level::kFatal));
    g_filter_log.info("skipped");
    g_filter_log.error("kept {}", 1);
    std::vector<Seen> seen{};
    CHECK(g_filter_log.drain(&collect, &seen, 100U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0].level == logw::Level::kError);
    CHECK(seen[0].message == std::string{"kept 1"});
    g_filter_log.set_min_level(logw::Level::kTrace);
    CHECK(g_filter_log.min_level() == logw::Level::kTrace);
    CHECK(g_filter_log.enabled(logw::Level::kTrace));
    CHECK(g_filter_log.dropped() == 0U);  // Filtered records are not drops.
}

TEST_CASE(logger_drops_and_counts_when_full) {
    for (std::int32_t i{0}; i < 6; ++i) {
        g_small_log.log_at(at_ns(i), logw::Level::kInfo, "n {}", i);
    }
    CHECK(g_small_log.dropped() == 2U);
    std::vector<Seen> seen{};
    CHECK(g_small_log.drain(&collect, &seen, 100U) == 4U);
    REQUIRE(seen.size() == 4U);
    CHECK(seen[0].message == std::string{"n 0"});
    CHECK(seen[3].message == std::string{"n 3"});
    CHECK(seen[3].time == at_ns(3));
    CHECK(g_small_log.drain(&collect, &seen, 100U) == 0U);
}

TEST_CASE(logger_drain_keeps_order_and_honours_max_records) {
    g_order_log.trace("a");
    g_order_log.debug("b");
    g_order_log.info("c");
    g_order_log.warn("d");
    g_order_log.error("e");
    g_order_log.fatal("f");
    std::vector<Seen> seen{};
    CHECK(g_order_log.drain(&collect, &seen, 4U) == 4U);
    CHECK(g_order_log.drain(&collect, &seen, 0U) == 0U);
    CHECK(g_order_log.drain(&collect, &seen, 4U) == 2U);
    REQUIRE(seen.size() == 6U);
    const std::array<std::string_view, 6U> messages{"a", "b", "c", "d", "e", "f"};
    for (std::size_t i{0U}; i < seen.size(); ++i) {
        CHECK(seen[i].level == logw::level_from_index(i));
        CHECK(seen[i].message == messages[i]);
    }
    CHECK(seen[1].time <= seen[2].time);  // log() reads MonotonicClock.
}

// Several producers and a consumer at once (run under tsan). Each producer has its own level and stamps its
// records with increasing times, so the consumer can check that each producer's records keep their order.
TEST_CASE(logger_several_producers) {
    constexpr std::size_t kProducers{4U};
    constexpr std::int64_t kPerProducer{2000};
    std::atomic<std::size_t> finished{0U};
    std::vector<std::thread> producers{};
    for (std::size_t p{0U}; p < kProducers; ++p) {
        producers.emplace_back([p, &finished]() noexcept {
            for (std::int64_t n{1}; n <= kPerProducer; ++n) {
                g_threads_log.log_at(at_ns(n), logw::level_from_index(p), "p {} n {}", p, n);
            }
            finished.fetch_add(1U);
        });
    }
    std::array<std::int64_t, kProducers> last{};
    std::uint64_t received{0U};
    bool ordered{true};
    bool done{false};
    while (!done) {
        const bool all_finished{finished.load() == kProducers};
        std::vector<Seen> seen{};
        static_cast<void>(g_threads_log.drain(&collect, &seen, 256U));
        for (const Seen& entry : seen) {
            const std::size_t p{logw::level_index(entry.level)};
            const std::int64_t n{entry.time.time_since_epoch().count()};
            ordered = ordered && (p < kProducers) && (n > last[p]);
            if (p < kProducers) {
                last[p] = n;
            }
        }
        received += seen.size();
        done = all_finished && seen.empty();
    }
    for (std::thread& producer : producers) {
        producer.join();
    }
    CHECK(ordered);
    CHECK(received + g_threads_log.dropped() == kProducers * static_cast<std::uint64_t>(kPerProducer));
    CHECK(received > 0U);
}
