#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/inbox.hpp"
#include "test_framework.hpp"

namespace {

struct SeenLine final {
    logw::Level level{logw::Level::kInfo};
    std::int64_t unix_ms{0};
    std::string text{};
};

void collect(const logw::InboxLine& line, void* const context) noexcept {
    auto& seen{*static_cast<std::vector<SeenLine>*>(context)};
    seen.push_back(SeenLine{line.level, line.unix_ms, std::string{line.text}});
}

void push_first_line(const logw::InboxLine& line, void* const context) noexcept {
    auto& inbox{*static_cast<logw::LineInbox*>(context)};
    inbox.push(logw::Level::kWarn, line.unix_ms, std::string_view{"from the sink"});
}

}  // namespace

TEST_CASE(inbox_drops_before_init) {
    logw::LineInbox inbox{};
    CHECK(!inbox.push(logw::Level::kInfo, 0, std::string_view{"x"}));
    CHECK(inbox.dropped() == 1U);
    CHECK(inbox.size() == 0U);
}

TEST_CASE(inbox_init_checks_the_limits) {
    logw::LineInbox inbox{};
    CHECK(inbox.init(0U, 10U) == takt::Status::kInvalidArgument);
    CHECK(inbox.init(65537U, 10U) == takt::Status::kInvalidArgument);
    CHECK(inbox.init(10U, 0U) == takt::Status::kInvalidArgument);
    CHECK(inbox.init(10U, 65537U) == takt::Status::kInvalidArgument);
    CHECK(inbox.init(1U, 1U) == takt::Status::kOk);
}

TEST_CASE(inbox_init_checks_the_total_bytes) {
    // tail's largest inbox (console and GUI): 8192 lines of 8192 bytes, exactly the cap.
    static_assert((8192U * 8192U) == logw::kMaxInboxTotalBytes, "tail's largest inbox fits the cap");
    logw::LineInbox inbox{};
    // Each limit alone is fine, their product is not: refused before anything is reserved.
    CHECK(inbox.init(logw::kMaxInboxLines, logw::kMaxInboxLineBytes) == takt::Status::kResourceLimit);
    CHECK(inbox.init(8193U, 8192U) == takt::Status::kResourceLimit);
    CHECK(inbox.init(8192U, 8193U) == takt::Status::kResourceLimit);
    CHECK(inbox.init(1025U, 65536U) == takt::Status::kResourceLimit);
    CHECK(!inbox.push(logw::Level::kInfo, 0, "x"));  // Unusable after the refusal.
    CHECK(inbox.dropped() == 1U);
    // A bad argument is still kInvalidArgument, even when the product is too large too.
    CHECK(inbox.init(65537U, 65536U) == takt::Status::kInvalidArgument);
    CHECK(inbox.init(1U, logw::kMaxInboxLineBytes) == takt::Status::kOk);
    CHECK(inbox.init(logw::kMaxInboxLines, 1U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 0, "x"));
}

TEST_CASE(inbox_failed_init_makes_it_unusable) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));
    CHECK(inbox.init(0U, 16U) == takt::Status::kInvalidArgument);
    CHECK(inbox.size() == 0U);
    CHECK(!inbox.push(logw::Level::kInfo, 2, std::string_view{"b"}));
    CHECK(inbox.dropped() == 1U);
}

TEST_CASE(inbox_drain_keeps_order) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));
    CHECK(inbox.push(logw::Level::kWarn, 2, std::string_view{"b"}));
    CHECK(inbox.push(logw::Level::kError, 3, std::string_view{"c"}));

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 10U) == 3U);
    REQUIRE(seen.size() == 3U);
    CHECK(seen[0].level == logw::Level::kInfo);
    CHECK(seen[0].unix_ms == 1);
    CHECK(seen[0].text == std::string{"a"});
    CHECK(seen[1].level == logw::Level::kWarn);
    CHECK(seen[1].unix_ms == 2);
    CHECK(seen[1].text == std::string{"b"});
    CHECK(seen[2].level == logw::Level::kError);
    CHECK(seen[2].unix_ms == 3);
    CHECK(seen[2].text == std::string{"c"});
    CHECK(inbox.size() == 0U);
}

TEST_CASE(inbox_full_drops_and_reuses_the_ring) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(2U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));
    CHECK(inbox.push(logw::Level::kInfo, 2, std::string_view{"b"}));
    CHECK(!inbox.push(logw::Level::kInfo, 3, std::string_view{"c"}));
    CHECK(inbox.dropped() == 1U);
    CHECK(inbox.size() == 2U);

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 1U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0].text == std::string{"a"});

    CHECK(inbox.push(logw::Level::kInfo, 4, std::string_view{"d"}));
    seen.clear();
    CHECK(inbox.drain(&collect, &seen, 10U) == 2U);
    REQUIRE(seen.size() == 2U);
    CHECK(seen[0].text == std::string{"b"});
    CHECK(seen[1].text == std::string{"d"});
}

TEST_CASE(inbox_push_cuts_at_a_code_point_boundary) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 4U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"abcdef"}));
    CHECK(inbox.push(logw::Level::kInfo, 2, std::string_view{"ab\xc3\xa9"}));
    CHECK(inbox.push(logw::Level::kInfo, 3, std::string_view{"abc\xc3\xa9"}));

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 10U) == 3U);
    REQUIRE(seen.size() == 3U);
    CHECK(seen[0].text == std::string{"abcd"});
    CHECK(seen[1].text == std::string{"ab\xc3\xa9"});
    CHECK(seen[2].text == std::string{"abc"});
}

TEST_CASE(inbox_keeps_a_trailing_newline) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 4U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"x\n"}));

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 10U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0].text == std::string{"x\n"});
}

TEST_CASE(inbox_drain_with_zero_lines_removes_nothing) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 0U) == 0U);
    CHECK(seen.empty());
    CHECK(inbox.size() == 1U);
    CHECK(inbox.drain(&collect, &seen, 10U) == 1U);
    CHECK(seen.size() == 1U);
}

TEST_CASE(inbox_sink_may_push_without_the_lock) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));

    CHECK(inbox.drain(&push_first_line, &inbox, 1U) == 1U);
    CHECK(inbox.size() == 1U);

    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 10U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0].level == logw::Level::kWarn);
    CHECK(seen[0].text == std::string{"from the sink"});
}

TEST_CASE(inbox_init_again_empties_it) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 16U) == takt::Status::kOk);
    CHECK(inbox.push(logw::Level::kInfo, 1, std::string_view{"a"}));
    CHECK(inbox.push(logw::Level::kInfo, 2, std::string_view{"b"}));
    CHECK(inbox.size() == 2U);

    REQUIRE(inbox.init(2U, 8U) == takt::Status::kOk);
    CHECK(inbox.size() == 0U);
    std::vector<SeenLine> seen{};
    CHECK(inbox.drain(&collect, &seen, 10U) == 0U);
    CHECK(inbox.push(logw::Level::kError, 3, std::string_view{"c"}));
    CHECK(inbox.drain(&collect, &seen, 10U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0].text == std::string{"c"});
}

// Several producers and a consumer at once (run under tsan). Each producer has its own level and stamps its
// lines with increasing times, so the consumer can check that each producer's lines keep their order.
TEST_CASE(inbox_several_producers) {
    constexpr std::size_t kProducers{4U};
    constexpr std::int64_t kPerProducer{1000};
    constexpr std::uint64_t kTotal{static_cast<std::uint64_t>(kProducers) * static_cast<std::uint64_t>(kPerProducer)};
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(8192U, 32U) == takt::Status::kOk);

    std::atomic<std::size_t> finished{0U};
    std::vector<std::thread> producers{};
    for (std::size_t p{0U}; p < kProducers; ++p) {
        producers.emplace_back([p, &inbox, &finished]() noexcept {
            for (std::int64_t n{1}; n <= kPerProducer; ++n) {
                static_cast<void>(inbox.push(logw::level_from_index(p), n, std::string_view{"line"}));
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
        std::vector<SeenLine> seen{};
        static_cast<void>(inbox.drain(&collect, &seen, 256U));
        for (const SeenLine& entry : seen) {
            const std::size_t p{logw::level_index(entry.level)};
            ordered = ordered && (p < kProducers) && (entry.unix_ms > last[p]);
            if (p < kProducers) {
                last[p] = entry.unix_ms;
            }
        }
        received += seen.size();
        done = all_finished && seen.empty();
    }
    for (std::thread& producer : producers) {
        producer.join();
    }
    CHECK(ordered);
    CHECK(received + inbox.dropped() == kTotal);
    CHECK(received > 0U);
}

namespace {

struct SeenColumns final {
    std::string text{};
    std::array<std::string, logw::kMaxColumns> columns{};
};

void collect_columns(const logw::InboxLine& line, void* const context) noexcept {
    auto& seen{*static_cast<std::vector<SeenColumns>*>(context)};
    SeenColumns copy{std::string{line.text}, {}};
    for (std::size_t i{0U}; i < logw::kMaxColumns; ++i) {
        copy.columns[i] = std::string{line.columns[i]};
    }
    seen.push_back(copy);
}

}  // namespace

TEST_CASE(inbox_carries_the_columns) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(4U, 64U) == takt::Status::kOk);
    logw::ColumnViews columns{};
    columns[0U] = "Motor";
    columns[2U] = "worker-2";
    CHECK(inbox.push(logw::Level::kWarn, 5, std::string_view{"hot"}, columns));
    CHECK(inbox.push(logw::Level::kInfo, 6, std::string_view{"plain"}));

    std::vector<SeenColumns> seen{};
    CHECK(inbox.drain(&collect_columns, &seen, 10U) == 2U);
    REQUIRE(seen.size() == 2U);
    CHECK(seen[0U].text == "hot");
    CHECK(seen[0U].columns[0U] == "Motor");
    CHECK(seen[0U].columns[1U].empty());
    CHECK(seen[0U].columns[2U] == "worker-2");
    CHECK(seen[1U].text == "plain");
    for (const std::string& value : seen[1U].columns) {
        CHECK(value.empty());
    }
}

TEST_CASE(inbox_columns_and_text_share_the_line_limit) {
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(2U, 8U) == takt::Status::kOk);
    logw::ColumnViews columns{};
    columns[0U] = "abcde";
    columns[1U] = "fghij";
    CHECK(inbox.push(logw::Level::kInfo, 0, std::string_view{"message"}, columns));

    std::vector<SeenColumns> seen{};
    CHECK(inbox.drain(&collect_columns, &seen, 10U) == 1U);
    REQUIRE(seen.size() == 1U);
    CHECK(seen[0U].columns[0U] == "abcde");
    CHECK(seen[0U].columns[1U] == "fgh");
    CHECK(seen[0U].text.empty());
}
