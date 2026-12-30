#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/export.hpp"
#include "logw/log/store.hpp"
#include "logw/view/log_view.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

std::string date_text(const logw::DateTimeText& text) {
    return std::string{text.data(), text.size()};
}

logw::StoredLine stored_line(const logw::Level level, const std::int64_t unix_ms, const std::string_view text) {
    return logw::StoredLine{level, unix_ms, std::string{text}};
}

std::string exported_line(const logw::ExportFormat format, const logw::StoredLine& line,
                          const std::int32_t utc_offset_minutes) {
    std::string out{};
    logw::append_export_line(format, line, utc_offset_minutes, out);
    return out;
}

void check_date(const std::int64_t unix_ms, const std::int32_t utc_offset_minutes, const std::string_view expected) {
    CHECK(date_text(logw::format_date_time(unix_ms, utc_offset_minutes)) == std::string{expected});
}

void check_line(const logw::ExportFormat format, const logw::StoredLine& line, const std::string_view expected) {
    CHECK(exported_line(format, line, 0) == std::string{expected});
}

void check_file(const std::string& path, const std::string_view expected) {
    std::vector<std::uint8_t> buffer(expected.size() + 1U);
    const takt::Result<std::size_t> count{
        takt::read_file(path.c_str(), takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
    REQUIRE(count.has_value());
    CHECK(count.value() == expected.size());
    CHECK((std::string{reinterpret_cast<const char*>(buffer.data()), count.value()} == std::string{expected}));
}

bool write_bytes(const std::string& path, const std::string& text) {
    return takt::is_ok(takt::write_file(
        path.c_str(), takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()},
        0x1A4U));
}

void fill_store(logw::LogStore& store) {
    REQUIRE(store.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    store.add(logw::Level::kInfo, 0, "a");
    store.add(logw::Level::kWarn, 1000, "b \"q\"");
    store.add(logw::Level::kError, 2000, "c");
}

}  // namespace

TEST_CASE(export_begin_text_appends_nothing) {
    std::string out{"prefix"};
    logw::begin_export(logw::ExportFormat::kText, out);
    CHECK(out == std::string{"prefix"});
}

TEST_CASE(export_begin_csv_appends_the_bom_and_header) {
    std::string out{};
    logw::begin_export(logw::ExportFormat::kCsv, out);
    CHECK(out == std::string{"\xEF\xBB\xBF"
                             "time,level,message\r\n"});
}

TEST_CASE(export_date_time_epoch) {
    check_date(0, 0, "1970-01-01 00:00:00.000");
}

TEST_CASE(export_date_time_offsets) {
    check_date(1732442401234, 0, "2024-11-24 10:00:01.234");
    check_date(1732442401234, 180, "2024-11-24 13:00:01.234");
    check_date(1732442401234, -600, "2024-11-24 00:00:01.234");
    check_date(1732442401234, -601, "2024-11-23 23:59:01.234");
}

TEST_CASE(export_date_time_just_before_the_epoch) {
    check_date(-1, 0, "1969-12-31 23:59:59.999");
}

TEST_CASE(export_date_time_leap_day_2000) {
    check_date(951782400000, 0, "2000-02-29 00:00:00.000");
    check_date(951868800000, 0, "2000-03-01 00:00:00.000");
}

TEST_CASE(export_date_time_2100_is_not_a_leap_year) {
    check_date(4107456000000, 0, "2100-02-28 00:00:00.000");
    check_date(4107542400000, 0, "2100-03-01 00:00:00.000");
}

TEST_CASE(export_date_time_clamps_to_the_supported_range) {
    check_date(253402300799999, 0, "9999-12-31 23:59:59.999");
    check_date(253402300800000, 0, "9999-12-31 23:59:59.999");
    check_date(-62135596800000, 0, "0001-01-01 00:00:00.000");
    check_date(-62135596800001, 0, "0001-01-01 00:00:00.000");
}

TEST_CASE(export_date_time_saturates_at_the_int64_limits) {
    constexpr std::int64_t kMax{std::numeric_limits<std::int64_t>::max()};
    constexpr std::int64_t kMin{std::numeric_limits<std::int64_t>::min()};
    check_date(kMax, 0, "9999-12-31 23:59:59.999");
    check_date(kMax, 1440, "9999-12-31 23:59:59.999");
    check_date(kMax, -1440, "9999-12-31 23:59:59.999");
    check_date(kMin, 0, "0001-01-01 00:00:00.000");
    check_date(kMin, -1440, "0001-01-01 00:00:00.000");
    check_date(kMin, 1440, "0001-01-01 00:00:00.000");
    check_date(kMax - 1, 1, "9999-12-31 23:59:59.999");
    // Offsets far outside a real one do not overflow either. (INT32_MAX minutes from 1970 is only about the year
    // 6055, so it takes a time near the last date to reach the clamp.)
    check_date(logw::kMaxDateTimeMs, std::numeric_limits<std::int32_t>::max(), "9999-12-31 23:59:59.999");
    check_date(0, std::numeric_limits<std::int32_t>::min(), "0001-01-01 00:00:00.000");
    check_date(kMax, std::numeric_limits<std::int32_t>::max(), "9999-12-31 23:59:59.999");
    check_date(kMin, std::numeric_limits<std::int32_t>::min(), "0001-01-01 00:00:00.000");
}

TEST_CASE(export_text_line) {
    check_line(logw::ExportFormat::kText, stored_line(logw::Level::kWarn, 0, "disk low"),
               "1970-01-01 00:00:00.000 WARN  disk low\n");
}

TEST_CASE(export_text_line_level_padding) {
    check_line(logw::ExportFormat::kText, stored_line(logw::Level::kError, 0, "x"),
               "1970-01-01 00:00:00.000 ERROR x\n");
    check_line(logw::ExportFormat::kText, stored_line(logw::Level::kInfo, 0, ""), "1970-01-01 00:00:00.000 INFO  \n");
}

TEST_CASE(export_csv_line_quotes_and_doubles_quotes) {
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kInfo, 0, "say \"hi\", then go"),
               "1970-01-01 00:00:00.000,INFO,\"say \"\"hi\"\", then go\"\r\n");
}

TEST_CASE(export_csv_line_prefixes_formulas_with_a_quote) {
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kWarn, 0, "=SUM(A1)"),
               "1970-01-01 00:00:00.000,WARN,\"'=SUM(A1)\"\r\n");
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kWarn, 0, "-5 degrees"),
               "1970-01-01 00:00:00.000,WARN,\"'-5 degrees\"\r\n");
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kWarn, 0, "+1"),
               "1970-01-01 00:00:00.000,WARN,\"'+1\"\r\n");
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kWarn, 0, "@me"),
               "1970-01-01 00:00:00.000,WARN,\"'@me\"\r\n");
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kWarn, 0, "a=b"),
               "1970-01-01 00:00:00.000,WARN,\"a=b\"\r\n");
}

TEST_CASE(export_csv_line_with_empty_text) {
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kFatal, 0, ""),
               "1970-01-01 00:00:00.000,FATAL,\"\"\r\n");
}

TEST_CASE(export_csv_line_with_utf8_text) {
    check_line(logw::ExportFormat::kCsv, stored_line(logw::Level::kInfo, 0, "caf\xc3\xa9"),
               "1970-01-01 00:00:00.000,INFO,\"caf\xc3\xa9\"\r\n");
}

TEST_CASE(export_unknown_format_appends_nothing) {
    const logw::StoredLine line{stored_line(logw::Level::kInfo, 0, "x")};
    std::string out{"kept"};
    logw::begin_export(static_cast<logw::ExportFormat>(7), out);
    logw::append_export_line(static_cast<logw::ExportFormat>(7), line, 0, out);
    CHECK(out == std::string{"kept"});
}

TEST_CASE(export_append_keeps_the_previous_line) {
    std::string out{};
    logw::append_export_line(logw::ExportFormat::kText, stored_line(logw::Level::kInfo, 0, "a"), 0, out);
    logw::append_export_line(logw::ExportFormat::kText, stored_line(logw::Level::kError, 1000, "b"), 0, out);
    CHECK(out == std::string{"1970-01-01 00:00:00.000 INFO  a\n"
                             "1970-01-01 00:00:01.000 ERROR b\n"});
}

TEST_CASE(export_to_file_text_writes_all_shown_lines) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    fill_store(store);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    shown.update(store, filter);
    const std::string path{directory.entry("all.txt")};
    REQUIRE(takt::is_ok(logw::export_to_file(path.c_str(), logw::ExportFormat::kText, store, shown, 0)));
    check_file(path,
               "1970-01-01 00:00:00.000 INFO  a\n"
               "1970-01-01 00:00:01.000 WARN  b \"q\"\n"
               "1970-01-01 00:00:02.000 ERROR c\n");
}

TEST_CASE(export_to_file_csv_writes_only_the_shown_lines) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    fill_store(store);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    filter.levels.fill(false);
    filter.levels[logw::level_index(logw::Level::kWarn)] = true;
    shown.update(store, filter);
    const std::string path{directory.entry("warn.csv")};
    REQUIRE(takt::is_ok(logw::export_to_file(path.c_str(), logw::ExportFormat::kCsv, store, shown, 0)));
    check_file(path,
               "\xEF\xBB\xBF"
               "time,level,message\r\n"
               "1970-01-01 00:00:01.000,WARN,\"b \"\"q\"\"\"\r\n");
}

TEST_CASE(export_to_file_writes_only_the_header_when_nothing_is_shown) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    fill_store(store);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    filter.levels.fill(false);
    shown.update(store, filter);

    const std::string csv_path{directory.entry("none.csv")};
    REQUIRE(takt::is_ok(logw::export_to_file(csv_path.c_str(), logw::ExportFormat::kCsv, store, shown, 0)));
    check_file(csv_path,
               "\xEF\xBB\xBF"
               "time,level,message\r\n");

    const std::string text_path{directory.entry("none.txt")};
    REQUIRE(takt::is_ok(logw::export_to_file(text_path.c_str(), logw::ExportFormat::kText, store, shown, 0)));
    check_file(text_path, "");
}

TEST_CASE(export_to_file_writes_many_lines_in_chunks) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{5000U, 1024U}) == takt::Status::kOk);
    for (std::int32_t i{0}; i < 5000; ++i) {
        store.add(logw::Level::kInfo, static_cast<std::int64_t>(i),
                  "line " + std::to_string(i) + std::string(100U, 'x'));
    }
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    shown.update(store, filter);
    REQUIRE(shown.size() == 5000U);

    std::string expected{};
    logw::begin_export(logw::ExportFormat::kText, expected);
    for (std::size_t i{0U}; i < shown.size(); ++i) {
        logw::append_export_line(logw::ExportFormat::kText, store.line(shown.store_index(i, store)), 0, expected);
    }
    CHECK(expected.size() > logw::kExportChunkBytes);

    const std::string path{directory.entry("large.txt")};
    REQUIRE(takt::is_ok(logw::export_to_file(path.c_str(), logw::ExportFormat::kText, store, shown, 0)));
    check_file(path, expected);
}

TEST_CASE(export_to_file_reports_a_missing_directory) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    fill_store(store);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    shown.update(store, filter);
    const std::string path{directory.entry("no/such/dir/out.txt")};
    CHECK(logw::export_to_file(path.c_str(), logw::ExportFormat::kText, store, shown, 0) == takt::Status::kNotFound);
}

TEST_CASE(export_to_file_rejects_a_null_path) {
    logw::LogStore store{};
    fill_store(store);
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    shown.update(store, filter);
    CHECK(logw::export_to_file(nullptr, logw::ExportFormat::kText, store, shown, 0) == takt::Status::kInvalidArgument);
}

TEST_CASE(export_to_file_truncates_an_existing_longer_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("short.txt")};
    REQUIRE(write_bytes(path, std::string(10000U, 'x')));

    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    store.add(logw::Level::kInfo, 0, "only");
    logw::FilteredLines shown{};
    logw::LogFilter filter{};
    shown.update(store, filter);
    REQUIRE(takt::is_ok(logw::export_to_file(path.c_str(), logw::ExportFormat::kText, store, shown, 0)));
    check_file(path, "1970-01-01 00:00:00.000 INFO  only\n");
}

TEST_CASE(export_lines_with_columns) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{10U, 64U}) == takt::Status::kOk);
    store.set_columns({"object", "thread"});
    logw::ColumnViews columns{};
    columns[0U] = "Motor";
    store.add(logw::Level::kWarn, 0, "hot", columns);
    columns[0U] = "-x";
    columns[1U] = "w\"1";
    store.add(logw::Level::kInfo, 1000, "ok", columns);
    const logw::ExportColumns exported{logw::export_columns(store)};
    CHECK(exported.names.size() == 2U);
    CHECK(exported.widths[0U] == 5U);
    CHECK(exported.widths[1U] == 3U);

    std::string csv{};
    logw::begin_export(logw::ExportFormat::kCsv, csv, exported);
    CHECK(csv == std::string{logw::kUtf8Bom} + "time,level,\"object\",\"thread\",message\r\n");

    std::string out{};
    logw::append_export_line(logw::ExportFormat::kText, store.line(0U), 0, out, logw::builtin_levels(), exported);
    CHECK(out == "1970-01-01 00:00:00.000 WARN  Motor     hot\n");
    out.clear();
    logw::append_export_line(logw::ExportFormat::kCsv, store.line(1U), 0, out, logw::builtin_levels(), exported);
    CHECK(out == "1970-01-01 00:00:01.000,INFO,\"'-x\",\"w\"\"1\",\"ok\"\r\n");
}
