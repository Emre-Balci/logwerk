#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/store.hpp"
#include "test_framework.hpp"

namespace {

logw::StoreConfig config(const std::size_t history_lines, const std::size_t max_message_bytes) noexcept {
    return logw::StoreConfig{history_lines, max_message_bytes};
}

void check_all_summaries_empty(const logw::LogStore& store) {
    for (std::size_t index{0U}; index < logw::kLevelCount; ++index) {
        const logw::LevelSummary& summary{store.summary(logw::level_from_index(index))};
        CHECK(summary.count == 0U);
        CHECK(!summary.has_latest);
    }
}

}  // namespace

TEST_CASE(store_starts_empty) {
    const logw::LogStore store{};
    CHECK(store.size() == 0U);
    CHECK(store.total() == 0U);
    CHECK(store.dropped() == 0U);
    CHECK(store.version() == 0U);
    check_all_summaries_empty(store);
}

TEST_CASE(store_init_checks_the_limits) {
    logw::LogStore store{};
    CHECK(store.init(config(0U, 1024U)) == takt::Status::kInvalidArgument);
    CHECK(store.init(config(1000001U, 1024U)) == takt::Status::kInvalidArgument);
    CHECK(store.init(config(10U, 15U)) == takt::Status::kInvalidArgument);
    CHECK(store.init(config(10U, 65537U)) == takt::Status::kInvalidArgument);
    CHECK(store.init(config(1U, 16U)) == takt::Status::kOk);
    CHECK(store.init(config(1000000U, 65536U)) == takt::Status::kOk);
}

TEST_CASE(store_add_before_init_does_nothing) {
    logw::LogStore store{};
    store.add(logw::Level::kWarn, 1000, "ignored");
    CHECK(store.size() == 0U);
    CHECK(store.total() == 0U);
    CHECK(store.version() == 0U);
    check_all_summaries_empty(store);
}

TEST_CASE(store_version_starts_at_zero_and_advances) {
    logw::LogStore store{};
    CHECK(store.version() == 0U);
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    CHECK(store.version() == 1U);
    store.add(logw::Level::kInfo, 1, "a");
    CHECK(store.version() == 2U);
    store.add(logw::Level::kInfo, 2, "b");
    CHECK(store.version() == 3U);
}

TEST_CASE(store_add_sanitises_and_summarises) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    store.add(logw::Level::kWarn, 1000, "disk \x1b[31mfull");

    REQUIRE(store.size() == 1U);
    CHECK(store.line(0).level == logw::Level::kWarn);
    CHECK(store.line(0).unix_ms == 1000);
    CHECK(store.line(0).text == std::string{"disk full"});

    const logw::LevelSummary& warn{store.summary(logw::Level::kWarn)};
    CHECK(warn.count == 1U);
    CHECK(warn.has_latest);
    CHECK(warn.latest_unix_ms == 1000);
    CHECK(warn.latest_text == std::string{"disk full"});
    CHECK(store.total() == 1U);

    for (std::size_t index{0U}; index < logw::kLevelCount; ++index) {
        const logw::Level level{logw::level_from_index(index)};
        if (level != logw::Level::kWarn) {
            CHECK(store.summary(level).count == 0U);
            CHECK(!store.summary(level).has_latest);
        }
    }
}

TEST_CASE(store_latest_is_the_last_added) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    store.add(logw::Level::kInfo, 5000, "a");
    store.add(logw::Level::kInfo, 10, "b");
    const logw::LevelSummary& info{store.summary(logw::Level::kInfo)};
    CHECK(info.count == 2U);
    CHECK(info.has_latest);
    CHECK(info.latest_text == std::string{"b"});
    CHECK(info.latest_unix_ms == 10);
}

TEST_CASE(store_message_is_cut_after_sanitising) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 16U)) == takt::Status::kOk);
    store.add(logw::Level::kInfo, 0, "abcdefghijklmnopqrstuvwxyz");
    store.add(logw::Level::kInfo, 0, std::string(15U, 'a') + "\xC3\xA9");
    store.add(logw::Level::kInfo, 0, "a\tb");
    store.add(logw::Level::kInfo, 0, std::string(14U, 'a') + "\xC3\xA9");

    REQUIRE(store.size() == 4U);
    CHECK(store.line(0).text == std::string{"abcdefghijklmnop"});
    CHECK(store.line(1).text == std::string(15U, 'a'));
    CHECK(store.line(2).text == std::string{"a b"});
    // A cut never splits the two-byte code point when both of its bytes fit.
    CHECK(store.line(3).text == std::string(14U, 'a') + "\xC3\xA9");
}

TEST_CASE(store_history_is_a_ring) {
    logw::LogStore store{};
    REQUIRE(store.init(config(3U, 1024U)) == takt::Status::kOk);
    const std::array<std::string_view, 5U> messages{"1", "2", "3", "4", "5"};
    for (const std::string_view message : messages) {
        store.add(logw::Level::kFatal, 0, message);
    }
    REQUIRE(store.size() == 3U);
    CHECK(store.line(0).text == std::string{"3"});
    CHECK(store.line(1).text == std::string{"4"});
    CHECK(store.line(2).text == std::string{"5"});
    CHECK(store.total() == 5U);
    CHECK(store.summary(logw::Level::kFatal).count == 5U);
    CHECK(store.summary(logw::Level::kFatal).latest_text == std::string{"5"});
}

TEST_CASE(store_set_dropped_advances_only_on_a_change) {
    logw::LogStore store{};
    store.set_dropped(0U);
    CHECK(store.version() == 0U);
    store.set_dropped(7U);
    CHECK(store.version() == 1U);
    store.set_dropped(7U);
    CHECK(store.version() == 1U);
    CHECK(store.dropped() == 7U);
}

TEST_CASE(store_clear_keeps_config_and_dropped) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    const logw::StoreConfig before{store.config()};
    store.add(logw::Level::kError, 1, "first");
    store.add(logw::Level::kError, 2, "second");
    store.set_dropped(7U);
    const std::uint64_t version{store.version()};

    store.clear();
    CHECK(store.size() == 0U);
    CHECK(store.total() == 0U);
    CHECK(store.dropped() == 7U);
    CHECK(store.config().history_lines == before.history_lines);
    CHECK(store.config().max_message_bytes == before.max_message_bytes);
    CHECK(store.version() == version + 1U);
    check_all_summaries_empty(store);

    store.add(logw::Level::kInfo, 0, "x");
    REQUIRE(store.size() == 1U);
    CHECK(store.line(0).text == std::string{"x"});
}

TEST_CASE(store_init_again_empties_everything) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    store.add(logw::Level::kWarn, 1, "a");
    store.set_dropped(3U);
    const std::uint64_t version{store.version()};

    REQUIRE(store.init(config(5U, 32U)) == takt::Status::kOk);
    CHECK(store.version() == version + 1U);
    CHECK(store.size() == 0U);
    CHECK(store.total() == 0U);
    CHECK(store.dropped() == 0U);
    CHECK(store.config().history_lines == 5U);
    CHECK(store.config().max_message_bytes == 32U);
    check_all_summaries_empty(store);
}

TEST_CASE(store_failed_init_keeps_the_store) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 1024U)) == takt::Status::kOk);
    store.add(logw::Level::kWarn, 1, "a");
    store.add(logw::Level::kError, 2, "b");
    store.set_dropped(4U);
    const std::uint64_t version{store.version()};

    CHECK(store.init(config(10U, 15U)) == takt::Status::kInvalidArgument);
    CHECK(store.version() == version);
    CHECK(store.size() == 2U);
    CHECK(store.total() == 2U);
    CHECK(store.dropped() == 4U);
    CHECK(store.config().history_lines == 10U);
    CHECK(store.config().max_message_bytes == 1024U);
    CHECK(store.line(0).text == std::string{"a"});
    CHECK(store.line(1).text == std::string{"b"});
    CHECK(store.summary(logw::Level::kWarn).count == 1U);
    CHECK(store.summary(logw::Level::kError).count == 1U);
    CHECK(store.summary(logw::Level::kError).latest_text == std::string{"b"});
}

TEST_CASE(store_many_lines_keeps_the_newest) {
    logw::LogStore store{};
    REQUIRE(store.init(config(1000U, 1024U)) == takt::Status::kOk);
    for (std::int32_t i{0}; i < 2500; ++i) {
        std::string message{"n"};
        message += std::to_string(i);
        store.add(logw::Level::kInfo, static_cast<std::int64_t>(i), message);
    }
    REQUIRE(store.size() == 1000U);
    CHECK(store.line(0).text == std::string{"n1500"});
    CHECK(store.line(999).text == std::string{"n2499"});
    CHECK(store.total() == 2500U);
    CHECK(store.summary(logw::Level::kInfo).count == 2500U);
    CHECK(store.summary(logw::Level::kInfo).latest_text == std::string{"n2499"});
}

TEST_CASE(store_generation_advances_on_init_and_clear_only) {
    logw::LogStore store{};
    CHECK(store.generation() == 0U);
    REQUIRE(store.init(config(4U, 64U)) == takt::Status::kOk);
    CHECK(store.generation() == 1U);
    store.add(logw::Level::kInfo, 1, std::string_view{"a"});
    store.set_dropped(3U);
    CHECK(store.generation() == 1U);
    store.clear();
    CHECK(store.generation() == 2U);
    CHECK(store.init(config(0U, 64U)) == takt::Status::kInvalidArgument);  // A failed init changes nothing.
    CHECK(store.generation() == 2U);
}

TEST_CASE(store_columns_values_and_widths) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 64U)) == takt::Status::kOk);
    CHECK(store.column_names().empty());
    const std::uint64_t before{store.version()};
    store.set_columns({"object", "thread"});
    CHECK(store.version() == (before + 1U));
    REQUIRE(store.column_names().size() == 2U);
    CHECK(store.column_names()[1U] == "thread");
    CHECK(store.column_width(0U) == 0U);

    logw::ColumnViews columns{};
    columns[0U] = "Motor";
    store.add(logw::Level::kInfo, 0, "a", columns);
    columns[0U] = "Bus\x1b[2J";
    columns[1U] = "w-1";
    store.add(logw::Level::kInfo, 1, "b", columns);
    store.add(logw::Level::kInfo, 2, "c");

    REQUIRE(store.size() == 3U);
    CHECK(store.line(0U).columns.count == 1U);
    CHECK(store.line(0U).columns.at(0U) == "Motor");
    CHECK(store.line(0U).columns.at(1U).empty());
    CHECK(store.line(1U).columns.count == 2U);
    CHECK(store.line(1U).columns.at(0U) == "Bus");
    CHECK(store.line(1U).columns.at(1U) == "w-1");
    CHECK(store.line(2U).columns.count == 0U);
    CHECK(store.line(2U).columns.at(0U).empty());
    CHECK(store.column_width(0U) == 5U);
    CHECK(store.column_width(1U) == 3U);
    CHECK(store.column_width(logw::kMaxColumns) == 0U);

    store.clear();
    CHECK(store.column_width(0U) == 0U);
    CHECK(store.column_names().size() == 2U);
}

TEST_CASE(store_column_values_and_widths_are_capped) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 64U)) == takt::Status::kOk);
    const std::string long_value(300U, 'x');
    logw::ColumnViews columns{};
    columns[3U] = long_value;
    store.add(logw::Level::kInfo, 0, "a", columns);
    CHECK(store.line(0U).columns.count == 4U);
    CHECK(store.line(0U).columns.at(3U).size() == logw::kMaxColumnValueBytes);
    CHECK(store.column_width(3U) == logw::kMaxColumnCells);

    std::vector<std::string> names{};
    for (std::size_t i{0U}; i < 10U; ++i) {
        names.push_back("c" + std::to_string(i));
    }
    store.set_columns(names);
    CHECK(store.column_names().size() == logw::kMaxColumns);
    CHECK(store.column_width(3U) == 0U);
}

TEST_CASE(store_long_message_is_bounded_and_still_fills_the_limit) {
    logw::LogStore store{};
    REQUIRE(store.init(config(10U, 16U)) == takt::Status::kOk);
    // Escape sequences removed by sanitize() do not count: the text after them still fills the 16 bytes.
    std::string escapes{};
    for (std::size_t i{0U}; i < 1000U; ++i) {
        escapes.append("\x1b[0m");
    }
    store.add(logw::Level::kInfo, 0, escapes + std::string(1000U, 'a'));
    // A large message of wide characters: cut at a whole code point (5 x 3 bytes).
    std::string wide{};
    for (std::size_t i{0U}; i < 100000U; ++i) {
        wide.append("\xe6\x97\xa5");
    }
    store.add(logw::Level::kInfo, 0, wide);
    // Expanding characters (C1 controls, 2 bytes each, become one '?').
    std::string c1{};
    for (std::size_t i{0U}; i < 100U; ++i) {
        c1.append("\xc2\x85");
    }
    store.add(logw::Level::kInfo, 0, c1);
    REQUIRE(store.size() == 3U);
    CHECK(store.line(0U).text == std::string(16U, 'a'));
    CHECK(store.line(1U).text.size() == 15U);
    CHECK(store.line(1U).text.capacity() < 1024U);
    CHECK(store.line(2U).text == std::string(16U, '?'));
    CHECK(store.summary(logw::Level::kInfo).latest_text == std::string(16U, '?'));

    // Column values and names are bounded the same way.
    const std::string long_name(100000U, 'n');
    store.set_columns(std::vector<std::string>{long_name});
    REQUIRE(store.column_names().size() == 1U);
    CHECK(store.column_names()[0U].size() == logw::kMaxColumnNameBytes);
    logw::ColumnViews columns{};
    const std::string value{escapes + std::string(100000U, 'v')};
    columns[0U] = value;
    store.add(logw::Level::kInfo, 0, "x", columns);
    REQUIRE(store.size() == 4U);
    CHECK(store.line(3U).columns.at(0U) == std::string(logw::kMaxColumnValueBytes, 'v'));
}

TEST_CASE(copy_new_lines_copies_the_lines_added_since) {
    logw::LogStore from{};
    logw::LogStore to{};
    REQUIRE(from.init(config(4U, 1024U)) == takt::Status::kOk);
    REQUIRE(to.init(config(10U, 1024U)) == takt::Status::kOk);
    from.set_columns(std::vector<std::string>{"object"});
    from.add(logw::Level::kInfo, 1, "old");
    std::uint64_t total{from.total()};
    std::uint64_t generation{from.generation()};
    logw::ColumnViews columns{};
    columns[0U] = "motor";
    from.add(logw::Level::kWarn, 2, "a", columns);
    from.add(logw::Level::kError, 3, "b");
    CHECK(logw::copy_new_lines(from, total, generation, to) == 2U);
    REQUIRE(to.size() == 2U);
    CHECK(to.line(0U).text == "a");
    CHECK(to.line(0U).level == logw::Level::kWarn);
    CHECK(to.line(0U).unix_ms == 2);
    CHECK(to.line(0U).columns.at(0U) == "motor");
    CHECK(to.line(1U).text == "b");
    CHECK(to.summary(logw::Level::kError).count == 1U);
    CHECK(to.summary(logw::Level::kInfo).count == 0U);

    // Nothing new: nothing copied.
    CHECK(logw::copy_new_lines(from, from.total(), from.generation(), to) == 0U);

    // More lines than `from` holds: only the ones it still has (the newest 4), oldest first.
    total = from.total();
    generation = from.generation();
    for (std::int64_t i{0}; i < 6; ++i) {
        from.add(logw::Level::kInfo, 10 + i, std::to_string(i));
    }
    CHECK(logw::copy_new_lines(from, total, generation, to) == 4U);
    REQUIRE(to.size() == 6U);
    CHECK(to.line(2U).text == "2");
    CHECK(to.line(5U).text == "5");
}

TEST_CASE(copy_new_lines_marks_the_copies_with_their_source) {
    logw::LogStore first{};
    logw::LogStore second{};
    logw::LogStore merged{};
    REQUIRE(first.init(config(4U, 1024U)) == takt::Status::kOk);
    REQUIRE(second.init(config(4U, 1024U)) == takt::Status::kOk);
    REQUIRE(merged.init(config(10U, 1024U)) == takt::Status::kOk);
    first.add(logw::Level::kInfo, 1, "from one");
    CHECK(first.line(0U).source == 0U);  // A store of one source: 0.
    second.add(logw::Level::kWarn, 2, "from two");
    CHECK(logw::copy_new_lines(first, 0U, first.generation(), merged, 7U) == 1U);
    CHECK(logw::copy_new_lines(second, 0U, second.generation(), merged, 9U) == 1U);
    REQUIRE(merged.size() == 2U);
    CHECK(merged.line(0U).text == "from one");
    CHECK(merged.line(0U).source == 7U);
    CHECK(merged.line(1U).text == "from two");
    CHECK(merged.line(1U).source == 9U);
    // add() keeps the source it is given.
    merged.add(logw::Level::kInfo, 3, "direct", logw::ColumnViews{}, 4U);
    CHECK(merged.line(2U).source == 4U);
}

TEST_CASE(copy_new_lines_copies_nothing_after_a_clear) {
    logw::LogStore from{};
    logw::LogStore to{};
    REQUIRE(from.init(config(4U, 1024U)) == takt::Status::kOk);
    REQUIRE(to.init(config(4U, 1024U)) == takt::Status::kOk);
    const std::uint64_t total{from.total()};
    const std::uint64_t generation{from.generation()};
    from.add(logw::Level::kInfo, 1, "x");
    from.clear();
    from.add(logw::Level::kInfo, 2, "y");
    CHECK(logw::copy_new_lines(from, total, generation, to) == 0U);
    // A total above the store's (a stale number): nothing either.
    CHECK(logw::copy_new_lines(from, from.total() + 5U, from.generation(), to) == 0U);
    CHECK(to.size() == 0U);
}
