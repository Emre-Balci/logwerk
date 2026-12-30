#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

takt::Span<const std::uint8_t> bytes_of(const std::string& text) noexcept {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool write_text_file(const std::string& path, const std::string& text) noexcept {
    return takt::is_ok(takt::write_file(path.c_str(), bytes_of(text), 0x1A4U));
}

void append_line(const std::string_view line, void* const context) noexcept {
    auto* const lines{static_cast<std::vector<std::string>*>(context)};
    lines->emplace_back(line);
}

void check_texts(const std::vector<std::string>& actual, const std::vector<std::string_view>& expected) noexcept {
    REQUIRE(actual.size() == expected.size());
    for (std::size_t i{0U}; (i < actual.size()) && (i < expected.size()); ++i) {
        CHECK(actual[i] == expected[i]);
    }
}

std::vector<std::string> feed_pieces(logw::LineSplitter& splitter, const std::vector<std::string_view>& pieces) {
    std::vector<std::string> lines{};
    for (const std::string_view piece : pieces) {
        splitter.feed(piece, append_line, &lines);
    }
    return lines;
}

struct CollectedLine final {
    logw::Level level{logw::Level::kInfo};
    std::int64_t unix_ms{0};
    std::string text{};
};

void collect_line(const logw::InboxLine& line, void* const context) noexcept {
    auto* const lines{static_cast<std::vector<CollectedLine>*>(context)};
    lines->push_back(CollectedLine{line.level, line.unix_ms, std::string{line.text}});
}

std::vector<CollectedLine> drain_inbox(logw::LineInbox& inbox) {
    std::vector<CollectedLine> lines{};
    static_cast<void>(inbox.drain(collect_line, &lines, logw::kMaxInboxLines));
    return lines;
}

void check_line(const CollectedLine& line, const logw::Level level, const std::string_view text) noexcept {
    CHECK(line.level == level);
    CHECK(line.text == text);
}

/// Waits up to 5 s, checking every 10 ms, for @p count lines in @p inbox.
bool wait_for_lines(const logw::LineInbox& inbox, const std::size_t count) noexcept {
    for (std::size_t attempt{0U}; attempt < 500U; ++attempt) {
        if (inbox.size() >= count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return inbox.size() >= count;
}

}  // namespace

TEST_CASE(tail_splitter_limits) {
    CHECK(logw::LineSplitter{0U}.max_line_bytes() == 1U);
    CHECK(logw::LineSplitter{}.max_line_bytes() == logw::kDefaultTailLineBytes);
    CHECK(logw::LineSplitter{1000000U}.max_line_bytes() == logw::kMaxTailLineBytes);
}

TEST_CASE(tail_splitter_splits_lines) {
    logw::LineSplitter splitter{};
    check_texts(feed_pieces(splitter, {"a\nbc\n"}), {"a", "bc"});

    logw::LineSplitter across_feeds{};
    check_texts(feed_pieces(across_feeds, {"x", "y\n"}), {"xy"});

    logw::LineSplitter empty_lines{};
    check_texts(feed_pieces(empty_lines, {"\n\n"}), {"", ""});
}

TEST_CASE(tail_splitter_strips_a_carriage_return_before_a_newline) {
    logw::LineSplitter splitter{};
    check_texts(feed_pieces(splitter, {"a\r\nb\rc\n"}), {"a", "b\rc"});

    logw::LineSplitter across_feeds{};
    check_texts(feed_pieces(across_feeds, {"a\r", "\nb\n"}), {"a", "b"});
}

TEST_CASE(tail_splitter_finish_passes_the_unfinished_line) {
    logw::LineSplitter splitter{};
    std::vector<std::string> lines{};
    splitter.feed("tail", append_line, &lines);
    splitter.finish(append_line, &lines);
    check_texts(lines, {"tail"});

    splitter.finish(append_line, &lines);
    check_texts(lines, {"tail"});

    splitter.feed("", append_line, &lines);
    splitter.finish(append_line, &lines);
    check_texts(lines, {"tail"});

    splitter.feed("z\r", append_line, &lines);
    splitter.finish(append_line, &lines);
    check_texts(lines, {"tail", "z\r"});
}

TEST_CASE(tail_splitter_cuts_long_lines_to_max_line_bytes) {
    logw::LineSplitter whole{4U};
    check_texts(feed_pieces(whole, {"abcdefgh\n"}), {"abcd"});

    logw::LineSplitter pieces{4U};
    check_texts(feed_pieces(pieces, {"ab", "cdef", "gh\nxy\n"}), {"abcd", "xy"});

    logw::LineSplitter utf8_fits{4U};
    check_texts(feed_pieces(utf8_fits, {"ab\xc3\xa9\n"}), {"ab\xc3\xa9"});

    logw::LineSplitter utf8_cut{4U};
    check_texts(feed_pieces(utf8_cut, {"abc\xc3\xa9\n"}), {"abc"});

    logw::LineSplitter huge{4U};
    std::vector<std::string> lines{};
    const std::string text(100000U, 'x');
    for (std::size_t offset{0U}; offset < text.size(); offset += 7U) {
        huge.feed(std::string_view{text}.substr(offset, 7U), append_line, &lines);
    }
    huge.feed("\n", append_line, &lines);
    check_texts(lines, {"xxxx"});
    lines.clear();
    huge.feed("ok\n", append_line, &lines);
    check_texts(lines, {"ok"});
}

TEST_CASE(tail_splitter_reset_forgets_the_unfinished_line) {
    logw::LineSplitter splitter{};
    std::vector<std::string> lines{};
    splitter.feed("half", append_line, &lines);
    splitter.reset();
    splitter.feed("new\n", append_line, &lines);
    check_texts(lines, {"new"});
}

TEST_CASE(tail_splitter_recognises_a_carriage_return_past_the_limit) {
    logw::LineSplitter splitter{4U};
    check_texts(feed_pieces(splitter, {"abcd\r\n"}), {"abcd"});
}

// A '\r' kept inside the limit, with bytes dropped after it, is part of the line (it is not before the '\n').
TEST_CASE(tail_splitter_keeps_a_carriage_return_inside_a_cut_line) {
    logw::LineSplitter splitter{4U};
    check_texts(feed_pieces(splitter, {"abc\rXYZ\n"}), {"abc\r"});
    check_texts(feed_pieces(splitter, {"ab\r\n"}), {"ab"});
}

TEST_CASE(tail_read_stream_reads_a_file_to_the_end) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("log.txt")};
    REQUIRE(write_text_file(path, "INFO one\nWARN two\nlast"));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(64U, 256U)));
    logw::LineSplitter splitter{};
    const logw::LineFormat format{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);
    const logw::TailOptions options{};
    const std::atomic<bool> stop{false};

    const std::int64_t before{logw::unix_now_ms()};
    const takt::Status status{logw::read_stream(file, splitter, format, inbox, options, stop)};
    const std::int64_t after{logw::unix_now_ms()};
    CHECK(status == takt::Status::kOk);

    const std::vector<CollectedLine> lines{drain_inbox(inbox)};
    REQUIRE(lines.size() == 3U);
    check_line(lines[0U], logw::Level::kInfo, "INFO one");
    check_line(lines[1U], logw::Level::kWarn, "WARN two");
    check_line(lines[2U], logw::Level::kInfo, "last");
    for (const CollectedLine& line : lines) {
        CHECK(line.unix_ms >= before);
        CHECK(line.unix_ms <= after);
    }
}

TEST_CASE(tail_read_stream_uses_the_line_format) {
    logw::LineFormat format{};
    std::size_t error_line{0U};
    REQUIRE(logw::parse_line_format("format = {level}: {message}\n", format, error_line) == takt::Status::kOk);

    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("formatted.txt")};
    REQUIRE(write_text_file(path, "ERROR: disk\nplain\n"));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(64U, 256U)));
    logw::LineSplitter splitter{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);
    const logw::TailOptions options{};
    const std::atomic<bool> stop{false};

    CHECK(logw::read_stream(file, splitter, format, inbox, options, stop) == takt::Status::kOk);

    const std::vector<CollectedLine> lines{drain_inbox(inbox)};
    REQUIRE(lines.size() == 2U);
    check_line(lines[0U], logw::Level::kError, "disk");
    check_line(lines[1U], logw::Level::kInfo, "plain");
}

TEST_CASE(tail_read_stream_returns_at_once_when_stopped) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("stopped.txt")};
    REQUIRE(write_text_file(path, "not read\n"));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(64U, 256U)));
    logw::LineSplitter splitter{};
    const logw::LineFormat format{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);
    const logw::TailOptions options{};
    const std::atomic<bool> stop{true};

    CHECK(logw::read_stream(file, splitter, format, inbox, options, stop) == takt::Status::kOk);
    CHECK(drain_inbox(inbox).empty());
}

TEST_CASE(tail_read_stream_reads_an_empty_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("empty.txt")};
    REQUIRE(write_text_file(path, ""));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(64U, 256U)));
    logw::LineSplitter splitter{};
    const logw::LineFormat format{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);
    const logw::TailOptions options{};
    const std::atomic<bool> stop{false};

    CHECK(logw::read_stream(file, splitter, format, inbox, options, stop) == takt::Status::kOk);
    CHECK(drain_inbox(inbox).empty());
}

TEST_CASE(tail_read_stream_reads_a_large_file_in_chunks) {
    std::string text{};
    std::vector<std::string> expected{};
    while (text.size() < 200000U) {
        std::string line{"line "};
        line.append(std::to_string(expected.size()));
        expected.push_back(line);
        line.push_back('\n');
        text.append(line);
    }
    CHECK(text.size() >= 200000U);
    REQUIRE(expected.size() <= logw::kMaxInboxLines);

    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("large.txt")};
    REQUIRE(write_text_file(path, text));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(logw::kMaxInboxLines, 256U)));
    logw::LineSplitter splitter{};
    const logw::LineFormat format{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);
    const logw::TailOptions options{};
    const std::atomic<bool> stop{false};

    CHECK(logw::read_stream(file, splitter, format, inbox, options, stop) == takt::Status::kOk);

    const std::vector<CollectedLine> lines{drain_inbox(inbox)};
    REQUIRE(lines.size() == expected.size());
    for (std::size_t i{0U}; i < expected.size(); ++i) {
        check_line(lines[i], logw::Level::kInfo, expected[i]);
    }
}

TEST_CASE(tail_read_stream_follows_a_growing_and_truncated_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("follow.txt")};
    REQUIRE(write_text_file(path, "a\n"));

    logw::LineInbox inbox{};
    REQUIRE(takt::is_ok(inbox.init(64U, 256U)));
    logw::LineSplitter splitter{};
    const logw::LineFormat format{};
    takt::File file{};
    REQUIRE(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kOk);

    takt::File append{};
    takt::FileOptions append_options{};
    append_options.access = takt::FileAccess::kWriteOnly;
    append_options.creation = takt::FileCreation::kCreateOrOpen;
    append_options.append = true;
    REQUIRE(append.open(path.c_str(), append_options) == takt::Status::kOk);

    logw::TailOptions options{};
    options.follow = true;
    options.poll_interval = std::chrono::milliseconds{20};
    std::atomic<bool> stop{false};
    takt::Status result{takt::Status::kNotRunning};
    std::thread reader{[&file, &splitter, &format, &inbox, &options, &stop, &result]() {
        result = logw::read_stream(file, splitter, format, inbox, options, stop);
    }};

    const std::string second{"b\n"};
    bool appended{takt::is_ok(append.write_all(bytes_of(second)))};
    if (appended) {
        appended = wait_for_lines(inbox, 2U);
    }
    static_cast<void>(append.close());

    bool rewritten{false};
    bool third{false};
    if (appended) {
        rewritten = write_text_file(path, "c\n");
        third = rewritten && wait_for_lines(inbox, 3U);
    }
    stop.store(true);
    reader.join();

    CHECK(appended);
    CHECK(rewritten);
    CHECK(third);
    CHECK(result == takt::Status::kOk);

    const std::vector<CollectedLine> lines{drain_inbox(inbox)};
    REQUIRE(lines.size() == 3U);
    check_line(lines[0U], logw::Level::kInfo, "a");
    check_line(lines[1U], logw::Level::kInfo, "b");
    check_line(lines[2U], logw::Level::kInfo, "c");
}
