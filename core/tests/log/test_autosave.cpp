#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/export.hpp"
#include "logw/log/store.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

/// The file's whole text ("" when it cannot be read; at most 64 KiB).
std::string file_text(const std::string& path) {
    std::vector<std::uint8_t> buffer(65536U);
    const takt::Result<std::size_t> count{
        takt::read_file(path.c_str(), takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
    return count.has_value() ? std::string{reinterpret_cast<const char*>(buffer.data()), count.value()} : std::string{};
}

takt::Span<const std::uint8_t> bytes_of(const std::string_view text) {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool exists(const std::string& path) {
    const takt::Result<bool> found{takt::file_exists(path.c_str())};
    return found.has_value() && found.value();
}

std::uint32_t bit(const logw::Level level) {
    return 1U << logw::level_index(level);
}

/// Adds a line of @p level whose text is @p text at second @p second, as the GUI does after a store's add().
takt::Status add(logw::AutoSave& save, const logw::Level level, const std::int64_t second,
                 const std::string_view text) {
    const logw::StoredLine line{level, second * 1000, std::string{text}};
    return save.add(line, 0, logw::builtin_levels(), logw::ExportColumns{});
}

std::string text_line(const std::int64_t second, const std::string_view level, const std::string_view text) {
    std::string line{"1970-01-01 00:00:0"};
    line.append(std::to_string(second));
    line.append(".000 ");
    line.append(level);
    line.append(std::string(6U - level.size(), ' '));
    line.append(text);
    line.push_back('\n');
    return line;
}

}  // namespace

TEST_CASE(autosave_file_paths) {
    CHECK(logw::autosave_file_path("logs/app.txt", "", 0U) == "logs/app.txt");
    CHECK(logw::autosave_file_path("logs/app.txt", "ERROR", 0U) == "logs/app.ERROR.txt");
    CHECK(logw::autosave_file_path("app.csv", "", 12U) == "app-0012.csv");
    CHECK(logw::autosave_file_path("app.csv", "WARN", 12345U) == "app.WARN-12345.csv");
    CHECK(logw::autosave_file_path("app", "WARN", 3U) == "app.WARN-0003");
    CHECK(logw::autosave_file_path("my.dir/app", "", 1U) == "my.dir/app-0001");
    CHECK(logw::autosave_file_path("C:\\my.dir\\app.log", "E", 0U) == "C:\\my.dir\\app.E.log");
    CHECK(logw::autosave_file_path(".hidden", "E", 0U) == ".hidden.E");
    CHECK(logw::autosave_file_path("a.b.txt", "My Level/2", 0U) == "a.b.My_Level_2.txt");
    CHECK(logw::autosave_format("x.CSV") == logw::ExportFormat::kCsv);
    CHECK(logw::autosave_format("x.csv.txt") == logw::ExportFormat::kText);
    CHECK(logw::autosave_format("csv") == logw::ExportFormat::kText);
}

TEST_CASE(autosave_start_checks_the_configuration) {
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    CHECK(save.start(config) == takt::Status::kInvalidArgument);  // No path.
    config.path = "x.txt";
    config.every = 0U;
    CHECK(save.start(config) == takt::Status::kInvalidArgument);
    config.every = logw::kMaxAutoSaveEvery + 1U;
    CHECK(save.start(config) == takt::Status::kInvalidArgument);
    config.every = 10U;
    config.all_lines = false;
    CHECK(save.start(config) == takt::Status::kInvalidArgument);  // Nothing to save.
    config.path = std::string(logw::kMaxAutoSavePathBytes + 1U, 'p');
    config.all_lines = true;
    CHECK(save.start(config) == takt::Status::kResourceLimit);
    CHECK(!save.active());
}

TEST_CASE(autosave_appends_each_complete_batch_on_commit) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 2U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 1, "a") == takt::Status::kOk);
    REQUIRE(save.commit() == takt::Status::kOk);
    CHECK(!exists(path));  // One line of a batch of two: nothing written yet.
    REQUIRE(add(save, logw::Level::kWarn, 2, "b") == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kError, 3, "c") == takt::Status::kOk);
    CHECK(!exists(path));  // kAppend waits for commit().
    REQUIRE(save.commit() == takt::Status::kOk);
    CHECK(file_text(path) == text_line(1, "INFO", "a") + text_line(2, "WARN", "b"));
    CHECK(save.saved_lines() == 2U);
    CHECK(save.last_file() == path);
    // stop() writes the incomplete batch.
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(!save.active());
    CHECK(file_text(path) == text_line(1, "INFO", "a") + text_line(2, "WARN", "b") + text_line(3, "ERROR", "c"));
    CHECK(save.saved_lines() == 3U);
    // Started again: appended after what the file holds.
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 4, "d") == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(path) == text_line(1, "INFO", "a") + text_line(2, "WARN", "b") + text_line(3, "ERROR", "c") +
                                 text_line(4, "INFO", "d"));
    // Nothing more is taken once stopped.
    REQUIRE(add(save, logw::Level::kInfo, 5, "e") == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(path).find(" e\n") == std::string::npos);
}

TEST_CASE(autosave_csv_has_its_header_once) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.csv")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 1U;
    for (std::int64_t i{1}; i <= 2; ++i) {
        REQUIRE(save.start(config) == takt::Status::kOk);
        REQUIRE(add(save, logw::Level::kInfo, i, "x") == takt::Status::kOk);
        REQUIRE(save.commit() == takt::Status::kOk);
    }
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(path) ==
          "\xEF\xBB\xBF"
          "time,level,message\r\n"
          "1970-01-01 00:00:01.000,INFO,\"x\"\r\n"
          "1970-01-01 00:00:02.000,INFO,\"x\"\r\n");
}

TEST_CASE(autosave_new_file_per_batch_after_the_numbers_taken) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    const std::string old_first{directory.entry("app-0001.txt")};
    REQUIRE(takt::is_ok(takt::write_file(old_first.c_str(), takt::Span<const std::uint8_t>{}, 0x1A4U)));
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 2U;
    config.mode = logw::AutoSaveMode::kNewFile;
    REQUIRE(save.start(config) == takt::Status::kOk);
    for (std::int64_t i{1}; i <= 5; ++i) {
        REQUIRE(add(save, logw::Level::kInfo, i, "n") == takt::Status::kOk);
    }
    // Two complete batches, written as they completed; the fifth line waits.
    CHECK(file_text(old_first).empty());  // The earlier run's file is left alone.
    CHECK(file_text(directory.entry("app-0002.txt")) == text_line(1, "INFO", "n") + text_line(2, "INFO", "n"));
    CHECK(file_text(directory.entry("app-0003.txt")) == text_line(3, "INFO", "n") + text_line(4, "INFO", "n"));
    CHECK(!exists(directory.entry("app-0004.txt")));
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(directory.entry("app-0004.txt")) == text_line(5, "INFO", "n"));
    CHECK(!exists(path));
    CHECK(save.saved_lines() == 5U);
}

TEST_CASE(autosave_level_files_count_their_own_lines) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 2U;
    config.level_files = bit(logw::Level::kError) | bit(logw::Level::kWarn);
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kError, 1, "e1") == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 2, "i") == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kError, 3, "e2") == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kWarn, 4, "w") == takt::Status::kOk);
    REQUIRE(save.commit() == takt::Status::kOk);
    CHECK(file_text(path) == text_line(1, "ERROR", "e1") + text_line(2, "INFO", "i") + text_line(3, "ERROR", "e2") +
                                 text_line(4, "WARN", "w"));
    CHECK(file_text(directory.entry("app.ERROR.txt")) == text_line(1, "ERROR", "e1") + text_line(3, "ERROR", "e2"));
    CHECK(!exists(directory.entry("app.WARN.txt")));  // One WARN line of two.
    CHECK(!exists(directory.entry("app.INFO.txt")));  // INFO has no file of its own.
    CHECK(save.saved_lines() == 4U);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(directory.entry("app.WARN.txt")) == text_line(4, "WARN", "w"));
    CHECK(save.saved_lines() == 4U);  // The level files do not count when there is a main file.
}

TEST_CASE(autosave_level_files_only) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 1U;
    config.all_lines = false;
    config.level_files = bit(logw::Level::kError);
    config.mode = logw::AutoSaveMode::kNewFile;
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 1, "i") == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kError, 2, "e") == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(!exists(path));
    CHECK(file_text(directory.entry("app.ERROR-0001.txt")) == text_line(2, "ERROR", "e"));
    CHECK(save.saved_lines() == 1U);
}

TEST_CASE(autosave_stops_on_a_file_error) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("missing-directory/app.txt")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 1U;
    config.mode = logw::AutoSaveMode::kNewFile;
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(add(save, logw::Level::kInfo, 1, "x") != takt::Status::kOk);
    CHECK(!save.active());
    CHECK(save.error() != takt::Status::kOk);
    CHECK(save.error_file() == directory.entry("missing-directory/app-0001.txt"));
    CHECK(save.stop() == takt::Status::kOk);  // Nothing left to write.
    config.path = directory.entry("app.txt");
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(save.error() == takt::Status::kOk);
}

TEST_CASE(autosave_add_new_lines_takes_what_a_drain_added) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 100U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{3U, 1024U}) == takt::Status::kOk);

    std::uint64_t total{store.total()};
    std::uint64_t generation{store.generation()};
    store.add(logw::Level::kInfo, 1000, "a");
    store.add(logw::Level::kWarn, 2000, "b");
    REQUIRE(save.add_new_lines(store, total, generation, 0) == takt::Status::kOk);
    // Nothing new: nothing taken.
    REQUIRE(save.add_new_lines(store, store.total(), generation, 0) == takt::Status::kOk);

    // Five lines into a history of three: only the three it still holds are seen.
    total = store.total();
    for (std::int64_t second{3}; second <= 7; ++second) {
        store.add(logw::Level::kError, second * 1000, std::string(1U, static_cast<char>('a' + second - 1)));
    }
    REQUIRE(save.add_new_lines(store, total, generation, 0) == takt::Status::kOk);

    // Cleared since: line numbers start again, so nothing is taken.
    total = store.total();
    store.clear();
    store.add(logw::Level::kInfo, 8000, "h");
    REQUIRE(save.add_new_lines(store, total, generation, 0) == takt::Status::kOk);

    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(path) == text_line(1, "INFO", "a") + text_line(2, "WARN", "b") + text_line(5, "ERROR", "e") +
                                 text_line(6, "ERROR", "f") + text_line(7, "ERROR", "g"));
    CHECK(save.saved_lines() == 5U);
}

TEST_CASE(autosave_stops_when_every_file_number_is_taken) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    const std::string old_text{"old\n"};
    for (std::uint32_t number{1U}; number <= 3U; ++number) {
        const std::string taken{logw::autosave_file_path(path, "", number)};
        REQUIRE(takt::is_ok(takt::write_file(taken.c_str(), bytes_of(old_text), 0x1A4U)));
    }
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 1U;
    config.mode = logw::AutoSaveMode::kNewFile;
    config.max_number = 0U;
    CHECK(save.start(config) == takt::Status::kInvalidArgument);
    config.max_number = logw::kMaxAutoSaveFileNumber + 1U;
    CHECK(save.start(config) == takt::Status::kInvalidArgument);
    config.max_number = 3U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(add(save, logw::Level::kInfo, 1, "x") == takt::Status::kResourceLimit);
    CHECK(!save.active());
    CHECK(save.error() == takt::Status::kResourceLimit);
    CHECK(save.error_file() == directory.entry("app-0003.txt"));
    // The last old file is left as it was: nothing is appended to it.
    CHECK(file_text(directory.entry("app-0003.txt")) == old_text);
    CHECK(!exists(directory.entry("app-0004.txt")));

    // One number free: used, and the next batch, with none left, stops autosave.
    config.max_number = 4U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(add(save, logw::Level::kInfo, 1, "x") == takt::Status::kOk);
    CHECK(file_text(directory.entry("app-0004.txt")) == text_line(1, "INFO", "x"));
    CHECK(add(save, logw::Level::kInfo, 2, "y") == takt::Status::kResourceLimit);
    CHECK(file_text(directory.entry("app-0004.txt")) == text_line(1, "INFO", "x"));
}

TEST_CASE(autosave_csv_append_to_a_file_of_other_columns_takes_a_new_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.csv")};
    const std::string old_text{
        "\xEF\xBB\xBF"
        "time,level,\"host\",message\r\n1,INFO,\"h\",\"m\"\r\n"};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of(old_text), 0x1A4U)));
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 1U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 1, "x") == takt::Status::kOk);
    REQUIRE(save.commit() == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 2, "y") == takt::Status::kOk);
    REQUIRE(save.commit() == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(path) == old_text);  // Untouched.
    // kAppend goes on appending to the numbered file it moved to.
    CHECK(file_text(directory.entry("app-0001.csv")) ==
          "\xEF\xBB\xBF"
          "time,level,message\r\n"
          "1970-01-01 00:00:01.000,INFO,\"x\"\r\n"
          "1970-01-01 00:00:02.000,INFO,\"y\"\r\n");
    CHECK(save.last_file() == directory.entry("app-0001.csv"));
    CHECK(save.error() == takt::Status::kOk);

    // A file shorter than the header is not ours either.
    const std::string short_path{directory.entry("short.csv")};
    REQUIRE(takt::is_ok(takt::write_file(short_path.c_str(), bytes_of("x"), 0x1A4U)));
    config.path = short_path;
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 3, "z") == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(short_path) == "x");
    CHECK(file_text(directory.entry("short-0001.csv")) ==
          "\xEF\xBB\xBF"
          "time,level,message\r\n"
          "1970-01-01 00:00:03.000,INFO,\"z\"\r\n");
}

TEST_CASE(autosave_csv_columns_changing_during_a_run_take_a_new_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.csv")};
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 10U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    REQUIRE(add(save, logw::Level::kInfo, 1, "x") == takt::Status::kOk);
    REQUIRE(save.commit() == takt::Status::kOk);
    CHECK(!exists(path));  // An incomplete batch waits.
    logw::ExportColumns columns{};
    columns.names.push_back("host");
    const logw::StoredLine line{logw::Level::kInfo, 2000, std::string{"y"}};
    // The new columns write the line gathered first, under its own header.
    REQUIRE(save.add(line, 0, logw::builtin_levels(), columns) == takt::Status::kOk);
    CHECK(file_text(path) ==
          "\xEF\xBB\xBF"
          "time,level,message\r\n"
          "1970-01-01 00:00:01.000,INFO,\"x\"\r\n");
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(file_text(directory.entry("app-0001.csv")) ==
          "\xEF\xBB\xBF"
          "time,level,\"host\",message\r\n"
          "1970-01-01 00:00:02.000,INFO,\"\",\"y\"\r\n");
    CHECK(file_text(path) ==
          "\xEF\xBB\xBF"
          "time,level,message\r\n"
          "1970-01-01 00:00:01.000,INFO,\"x\"\r\n");
}
