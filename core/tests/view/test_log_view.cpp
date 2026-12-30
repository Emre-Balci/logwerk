#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/store.hpp"
#include "logw/view/log_view.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::int64_t kUnixMs{0};

[[nodiscard]] std::string_view shown_text(const logw::FilteredLines& shown, const logw::LogStore& store,
                                          const std::size_t i) noexcept {
    return store.line(shown.store_index(i, store)).text;
}

/// Checks that @p shown holds exactly the lines of @p store that pass @p filter, in store order.
void check_against_store(const logw::FilteredLines& shown, const logw::LogStore& store, const logw::LogFilter& filter) {
    std::size_t expected{0U};
    for (std::size_t index{0U}; index < store.size(); ++index) {
        if (!logw::filter_matches(filter, store.line(index))) {
            continue;
        }
        CHECK(expected < shown.size());
        if (expected < shown.size()) {
            CHECK(shown.store_index(expected, store) == index);
            CHECK(shown_text(shown, store, expected) == std::string_view{store.line(index).text});
        }
        ++expected;
    }
    CHECK(shown.size() == expected);
}

}  // namespace

TEST_CASE(log_view_default_filter_matches_every_level_and_empty_text) {
    const logw::LogFilter filter{};
    for (std::size_t index{0U}; index < logw::kLevelCount; ++index) {
        CHECK(logw::filter_matches(filter, logw::StoredLine{logw::level_from_index(index), kUnixMs, "x"}));
    }
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, ""}));
}

TEST_CASE(log_view_filter_level_off) {
    logw::LogFilter filter{};
    filter.levels[logw::level_index(logw::Level::kTrace)] = false;
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kTrace, kUnixMs, "x"}));
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "x"}));
}

TEST_CASE(log_view_filter_text_and_match_case) {
    logw::LogFilter filter{};
    filter.text = "disk";
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "Disk full"}));
    filter.match_case = true;
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "Disk full"}));
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "disk full"}));
    filter.match_case = false;
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "disk full"}));
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "dis"}));
}

TEST_CASE(log_view_filter_text_folds_only_ascii_letters) {
    logw::LogFilter filter{};
    filter.text = "\xc3\xa9";
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "caf\xc3\xa9"}));
    filter.text = "\xc3\x89";
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "caf\xc3\xa9"}));
}

TEST_CASE(log_view_filter_level_off_wins_over_text) {
    logw::LogFilter filter{};
    filter.levels[logw::level_index(logw::Level::kTrace)] = false;
    filter.text = "x";
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kTrace, kUnixMs, "x"}));
}

TEST_CASE(log_view_used_text_cuts_to_the_limit_without_splitting_utf8) {
    logw::LogFilter filter{};
    filter.text = std::string(300U, 'a');
    CHECK(logw::used_text(filter).size() == 256U);
    filter.text = std::string(255U, 'a') + "\xc3\xa9";
    CHECK(logw::used_text(filter).size() == 255U);
    filter.text = "abc";
    CHECK(logw::used_text(filter) == std::string_view{"abc"});
}

TEST_CASE(log_view_same_filter_compares_levels_case_and_used_text) {
    logw::LogFilter a{};
    logw::LogFilter b{};
    CHECK(logw::same_filter(a, b));
    b.levels[logw::level_index(logw::Level::kFatal)] = false;
    CHECK(!logw::same_filter(a, b));
    b = logw::LogFilter{};
    b.match_case = true;
    CHECK(!logw::same_filter(a, b));
    b = logw::LogFilter{};
    a.text = "a";
    b.text = "b";
    CHECK(!logw::same_filter(a, b));
    a.text = std::string(300U, 'a');
    b.text = std::string(256U, 'a') + "zz";
    CHECK(logw::same_filter(a, b));
}

TEST_CASE(log_view_filtered_lines_updates_incrementally_and_rebuilds) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{4U, 64U}) == takt::Status::kOk);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};

    CHECK(shown.size() == 0U);
    shown.update(store, filter);
    CHECK(shown.size() == 0U);
    CHECK(shown.examined() == 0U);

    store.add(logw::Level::kInfo, kUnixMs, "a");
    store.add(logw::Level::kWarn, kUnixMs, "b");
    store.add(logw::Level::kInfo, kUnixMs, "c");
    shown.update(store, filter);
    CHECK(shown.examined() == 3U);
    CHECK(shown.size() == 3U);
    CHECK(shown.store_index(0U, store) == 0U);
    CHECK(shown.store_index(1U, store) == 1U);
    CHECK(shown.store_index(2U, store) == 2U);

    store.add(logw::Level::kInfo, kUnixMs, "d");
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    CHECK(shown.size() == 4U);

    store.add(logw::Level::kWarn, kUnixMs, "e");
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    CHECK(shown.size() == 4U);
    CHECK(shown_text(shown, store, 0U) == std::string_view{"b"});
    CHECK(shown_text(shown, store, 1U) == std::string_view{"c"});
    CHECK(shown_text(shown, store, 2U) == std::string_view{"d"});
    CHECK(shown_text(shown, store, 3U) == std::string_view{"e"});

    filter.levels.fill(false);
    filter.levels[logw::level_index(logw::Level::kWarn)] = true;
    shown.update(store, filter);
    CHECK(shown.examined() == 4U);
    CHECK(shown.size() == 2U);
    CHECK(shown_text(shown, store, 0U) == std::string_view{"b"});
    CHECK(shown_text(shown, store, 1U) == std::string_view{"e"});

    store.add(logw::Level::kInfo, kUnixMs, "f");
    store.add(logw::Level::kInfo, kUnixMs, "g");
    shown.update(store, filter);
    CHECK(shown.examined() == 2U);
    CHECK(shown.size() == 1U);
    CHECK(shown_text(shown, store, 0U) == std::string_view{"e"});

    store.add(logw::Level::kWarn, kUnixMs, "h");
    store.add(logw::Level::kWarn, kUnixMs, "i");
    store.add(logw::Level::kWarn, kUnixMs, "j");
    store.add(logw::Level::kWarn, kUnixMs, "k");
    store.add(logw::Level::kWarn, kUnixMs, "l");
    shown.update(store, filter);
    CHECK(shown.examined() == 4U);
    CHECK(shown.size() == 4U);
    CHECK(shown_text(shown, store, 0U) == std::string_view{"i"});
    CHECK(shown_text(shown, store, 1U) == std::string_view{"j"});
    CHECK(shown_text(shown, store, 2U) == std::string_view{"k"});
    CHECK(shown_text(shown, store, 3U) == std::string_view{"l"});

    store.clear();
    store.add(logw::Level::kWarn, kUnixMs, "m");
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    CHECK(shown.size() == 1U);
    CHECK(shown_text(shown, store, 0U) == std::string_view{"m"});

    shown.update(store, filter);
    CHECK(shown.examined() == 0U);
    CHECK(shown.size() == 1U);

    filter.text = "zz";
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    CHECK(shown.size() == 0U);

    shown.reset();
    filter = logw::LogFilter{};
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    CHECK(shown.size() == 1U);
}

TEST_CASE(log_view_filter_text_change_past_the_limit_does_not_rebuild) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{4U, 64U}) == takt::Status::kOk);
    store.add(logw::Level::kWarn, kUnixMs, "m");
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    filter.text = std::string(300U, 'a');
    shown.update(store, filter);
    CHECK(shown.examined() == 1U);
    filter.text = std::string(256U, 'a') + "zz";
    shown.update(store, filter);
    CHECK(shown.examined() == 0U);
}

TEST_CASE(log_view_filtered_lines_matches_brute_force) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{1000U, 64U}) == takt::Status::kOk);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    filter.levels.fill(false);
    filter.levels[logw::level_index(logw::Level::kError)] = true;
    filter.text = "7";

    for (std::size_t added{0U}; added < 3000U; ++added) {
        store.add(logw::level_from_index(added % logw::kLevelCount), kUnixMs, "line " + std::to_string(added));
        if (((added + 1U) % 100U) == 0U) {
            shown.update(store, filter);
            check_against_store(shown, store, filter);
        }
    }

    filter.levels.fill(false);
    filter.levels[logw::level_index(logw::Level::kTrace)] = true;
    filter.levels[logw::level_index(logw::Level::kDebug)] = true;
    filter.text.clear();
    shown.update(store, filter);
    CHECK(shown.examined() == store.size());
    check_against_store(shown, store, filter);
}

TEST_CASE(log_view_filter_text_matches_a_column) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{10U, 64U}) == takt::Status::kOk);
    logw::ColumnViews columns{};
    columns[1U] = "Motor";
    store.add(logw::Level::kInfo, 0, "started", columns);
    logw::LogFilter filter{};
    filter.text = "motor";
    CHECK(logw::filter_matches(filter, store.line(0U)));
    filter.match_case = true;
    CHECK(!logw::filter_matches(filter, store.line(0U)));
    filter.text = "Motor";
    CHECK(logw::filter_matches(filter, store.line(0U)));
    filter.text = "Bus";
    CHECK(!logw::filter_matches(filter, store.line(0U)));
}

namespace {

logw::FilterOut out_rule(const std::string& text, const logw::FilterField field = logw::FilterField::kAnywhere,
                         const std::size_t column = 0U, const bool match_case = false) {
    logw::FilterOut out{};
    out.text = text;
    out.field = field;
    out.column = column;
    out.match_case = match_case;
    return out;
}

}  // namespace

// "Filter out": a word hides the lines that contain it, anywhere, in the message, or in one column.
TEST_CASE(log_view_filter_out_anywhere_message_and_column) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{10U, 64U}) == takt::Status::kOk);
    logw::ColumnViews columns{};
    columns[0U] = "worker-2";
    columns[1U] = "Motor";
    store.add(logw::Level::kInfo, 0, "heartbeat ok", columns);
    const logw::StoredLine& line{store.line(0U)};

    CHECK(logw::filter_out_matches(out_rule("HEARTBEAT"), line));  // Without regard to case by default.
    CHECK(!logw::filter_out_matches(out_rule("HEARTBEAT", logw::FilterField::kAnywhere, 0U, true), line));
    CHECK(logw::filter_out_matches(out_rule("motor"), line));  // Anywhere: the columns too.
    CHECK(!logw::filter_out_matches(out_rule("motor", logw::FilterField::kMessage), line));
    CHECK(logw::filter_out_matches(out_rule("beat", logw::FilterField::kMessage), line));
    CHECK(logw::filter_out_matches(out_rule("motor", logw::FilterField::kColumn, 1U), line));
    CHECK(!logw::filter_out_matches(out_rule("motor", logw::FilterField::kColumn, 0U), line));
    CHECK(!logw::filter_out_matches(out_rule("heartbeat", logw::FilterField::kColumn, 0U), line));
    CHECK(!logw::filter_out_matches(out_rule("motor", logw::FilterField::kColumn, 5U), line));  // No such column.
    CHECK(!logw::filter_out_matches(out_rule(""), line));  // An empty word hides nothing.

    logw::LogFilter filter{};
    CHECK(logw::filter_matches(filter, line));
    filter.out.push_back(out_rule("nothing here"));
    CHECK(logw::filter_matches(filter, line));
    filter.out.push_back(out_rule("worker-2", logw::FilterField::kColumn, 0U));
    CHECK(!logw::filter_matches(filter, line));
    // The search text cannot bring back a line that a word hides.
    filter.text = "heartbeat";
    CHECK(!logw::filter_matches(filter, line));
}

TEST_CASE(log_view_filter_out_changes_rebuild_the_list) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    for (std::uint32_t i{0U}; i < 30U; ++i) {
        store.add(logw::Level::kInfo, 0, ((i % 3U) == 0U) ? "heartbeat" : ("job " + std::to_string(i)));
    }
    logw::LogFilter filter{};
    logw::FilteredLines shown{};
    shown.update(store, filter);
    CHECK(shown.size() == 30U);

    filter.out.push_back(out_rule("heartbeat"));
    logw::LogFilter before{};
    CHECK(!logw::same_filter(filter, before));
    shown.update(store, filter);
    CHECK(shown.examined() == 30U);  // Rebuilt.
    CHECK(shown.size() == 20U);
    check_against_store(shown, store, filter);

    // New lines are examined with the words too.
    store.add(logw::Level::kInfo, 0, "heartbeat");
    store.add(logw::Level::kInfo, 0, "job 99");
    shown.update(store, filter);
    CHECK(shown.examined() == 2U);
    CHECK(shown.size() == 21U);

    // Each part of a word is compared; the column only for kColumn.
    logw::LogFilter other{filter};
    CHECK(logw::same_filter(filter, other));
    other.out[0U].column = 3U;
    CHECK(logw::same_filter(filter, other));
    other.out[0U].field = logw::FilterField::kColumn;
    CHECK(!logw::same_filter(filter, other));
    other = filter;
    other.out[0U].match_case = true;
    CHECK(!logw::same_filter(filter, other));

    // Removing the word shows the lines again.
    filter.out.clear();
    shown.update(store, filter);
    CHECK(shown.size() == 32U);
}

TEST_CASE(log_view_filter_out_uses_the_first_words_only) {
    logw::LogFilter filter{};
    for (std::size_t i{0U}; i < logw::kMaxFilterOuts; ++i) {
        filter.out.push_back(out_rule("word" + std::to_string(i)));
    }
    filter.out.push_back(out_rule("late"));
    CHECK(logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "too late"}));
    CHECK(!logw::filter_matches(filter, logw::StoredLine{logw::Level::kInfo, kUnixMs, "word7"}));
}

TEST_CASE(log_view_find_text_positions) {
    constexpr std::size_t kNone{std::string_view::npos};
    CHECK(logw::find_text("Disk FULL, disk full", "full", false) == 5U);
    CHECK(logw::find_text("Disk FULL, disk full", "full", false, 6U) == 16U);
    CHECK(logw::find_text("Disk FULL, disk full", "full", true) == 16U);
    CHECK(logw::find_text("Disk FULL, disk full", "full", true, 17U) == kNone);
    CHECK(logw::find_text("abc", "", false) == kNone);                     // Nothing to find.
    CHECK(logw::find_text("abc", "abcd", false) == kNone);                 // Longer than the text.
    CHECK(logw::find_text("abc", "c", false, 2U) == 2U);                   // The last byte.
    CHECK(logw::find_text("abc", "c", false, 3U) == kNone);                // At the end.
    CHECK(logw::find_text("abc", "c", false, 9U) == kNone);                // Past the end.
    CHECK(logw::find_text("\xC3\x89t\xC3\xA9", "\xC3\xA9", false) == 3U);  // Only ASCII letters fold.
}

TEST_CASE(log_view_filtered_lines_number_and_lower_bound) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{4U, 64U}) == takt::Status::kOk);
    logw::LogFilter filter{};
    filter.text = "hit";
    logw::FilteredLines shown{};
    store.add(logw::Level::kInfo, kUnixMs, "hit 0");   // number 0
    store.add(logw::Level::kInfo, kUnixMs, "miss 1");  // 1
    store.add(logw::Level::kInfo, kUnixMs, "hit 2");   // 2
    store.add(logw::Level::kInfo, kUnixMs, "hit 3");   // 3
    shown.update(store, filter);
    REQUIRE(shown.size() == 3U);
    CHECK(shown.number(0U) == 0U);
    CHECK(shown.number(1U) == 2U);
    CHECK(shown.number(2U) == 3U);
    CHECK(shown.lower_bound(0U) == 0U);
    CHECK(shown.lower_bound(1U) == 1U);  // The first at 1 or after: number 2.
    CHECK(shown.lower_bound(2U) == 1U);
    CHECK(shown.lower_bound(4U) == 3U);  // None: size().
    // Line 0 leaves (the history holds 4): the numbers stay, the positions move.
    store.add(logw::Level::kInfo, kUnixMs, "hit 4");
    shown.update(store, filter);
    REQUIRE(shown.size() == 3U);
    CHECK(shown.number(0U) == 2U);
    CHECK(shown.lower_bound(0U) == 0U);
    CHECK(shown.lower_bound(4U) == 2U);
    CHECK(shown_text(shown, store, shown.lower_bound(3U)) == "hit 3");
}
