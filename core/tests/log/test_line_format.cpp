#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/line_format.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::string_view kFormatFileText{
    "# logwerk-format.conf\n"
    "format = {time} [{level}] {message}\n"
    "format = {level}: {skip} - {message}\n"
    "level.WARN  = W, WRN\n"
    "level.ERROR = E, ERR, FAIL\n"};

std::string lines_of(const std::size_t count, const std::string_view line) {
    std::string text{};
    for (std::size_t i{0U}; i < count; ++i) {
        text.append(line);
        text.push_back('\n');
    }
    return text;
}

std::string level_words_line(const std::size_t count) {
    std::string text{"level.WARN = "};
    for (std::size_t i{0U}; i < count; ++i) {
        if (i != 0U) {
            text.push_back(',');
        }
        text.append("W");
        text.append(std::to_string(i));
    }
    return text;
}

takt::Span<const std::uint8_t> bytes_of(const std::string& text) noexcept {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool write_text_file(const std::string& path, const std::string& text) noexcept {
    return takt::is_ok(takt::write_file(path.c_str(), bytes_of(text), 0x1A4U));
}

void check_pattern(const logw::Pattern& pattern, const std::vector<logw::PatternPart>& expected_parts,
                   const std::vector<std::string>& expected_literals) {
    REQUIRE(pattern.parts.size() == expected_parts.size());
    REQUIRE(pattern.literals.size() == expected_literals.size());
    for (std::size_t i{0U}; i < expected_parts.size(); ++i) {
        CHECK(pattern.parts[i] == expected_parts[i]);
        CHECK(pattern.literals[i] == expected_literals[i]);
    }
}

void check_words(const logw::LineFormat& format, const logw::Level level, const std::vector<std::string>& expected) {
    const std::vector<std::string>& words{format.level_words[logw::level_index(level)]};
    REQUIRE(words.size() == expected.size());
    for (std::size_t i{0U}; i < expected.size(); ++i) {
        CHECK(words[i] == expected[i]);
    }
}

void parse_example(logw::LineFormat& format) {
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format(kFormatFileText, format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 2U);
}

void check_parse_error(const std::string_view text, const takt::Status expected, const std::size_t expected_line) {
    logw::LineFormat format{};
    parse_example(format);
    std::size_t line{99U};
    CHECK(logw::parse_line_format(text, format, line) == expected);
    CHECK(line == expected_line);
    REQUIRE(format.patterns.size() == 2U);
    check_words(format, logw::Level::kWarn, {"W", "WRN"});
    check_words(format, logw::Level::kError, {"E", "ERR", "FAIL"});
}

void check_read(const logw::LineFormat& format, const std::string_view line, const logw::Level expected_level,
                const std::string_view expected_message, const bool expected_matched) {
    const logw::ReadLine read{logw::read_line(format, line)};
    CHECK(read.level == expected_level);
    CHECK(read.message == expected_message);
    CHECK(read.matched == expected_matched);
}

}  // namespace

TEST_CASE(line_format_parse_example_file) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format(kFormatFileText, format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 2U);

    check_pattern(format.patterns[0U],
                  {logw::PatternPart::kTime, logw::PatternPart::kLiteral, logw::PatternPart::kLevel,
                   logw::PatternPart::kLiteral, logw::PatternPart::kMessage},
                  {"", " [", "", "] ", ""});
    check_pattern(format.patterns[1U],
                  {logw::PatternPart::kLevel, logw::PatternPart::kLiteral, logw::PatternPart::kSkip,
                   logw::PatternPart::kLiteral, logw::PatternPart::kMessage},
                  {"", ": ", "", " - ", ""});

    check_words(format, logw::Level::kWarn, {"W", "WRN"});
    check_words(format, logw::Level::kError, {"E", "ERR", "FAIL"});
    check_words(format, logw::Level::kTrace, {});
    check_words(format, logw::Level::kDebug, {});
    check_words(format, logw::Level::kInfo, {});
    check_words(format, logw::Level::kFatal, {});
}

TEST_CASE(line_format_parse_patterns) {
    logw::LineFormat format{};
    std::size_t line{99U};

    REQUIRE(takt::is_ok(logw::parse_line_format("format = a {{b}} {level}", format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 1U);
    check_pattern(format.patterns[0U], {logw::PatternPart::kLiteral, logw::PatternPart::kLevel}, {"a {b} ", ""});

    format = logw::LineFormat{};
    REQUIRE(takt::is_ok(logw::parse_line_format("  format=  {level}:{message}  ", format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 1U);
    check_pattern(format.patterns[0U],
                  {logw::PatternPart::kLevel, logw::PatternPart::kLiteral, logw::PatternPart::kMessage}, {"", ":", ""});
}

TEST_CASE(line_format_parse_crlf_and_level_name_case) {
    logw::LineFormat format{};
    std::size_t line{99U};

    REQUIRE(takt::is_ok(logw::parse_line_format("format = {level} {message}\r\nlevel.WARN = W\r\n", format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 1U);
    check_pattern(format.patterns[0U],
                  {logw::PatternPart::kLevel, logw::PatternPart::kLiteral, logw::PatternPart::kMessage}, {"", " ", ""});
    check_words(format, logw::Level::kWarn, {"W"});

    format = logw::LineFormat{};
    REQUIRE(takt::is_ok(logw::parse_line_format("level.warning = WW\nformat = {level}", format, line)));
    CHECK(line == 0U);
    check_words(format, logw::Level::kWarn, {"WW"});
}

TEST_CASE(line_format_parse_rejects_syntax_errors) {
    check_parse_error("# c\n\nformat {level}\n", takt::Status::kInvalidArgument, 3U);
    check_parse_error("format = {a b} {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {} {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {Time} {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {object} {level} {object}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {object}{level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {abcdefghijklmnopqrstuvwxy} {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {time}{level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {time} x", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {level} {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {level} {message} {message}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {level} }", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {level", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format = {LEVEL}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("FORMAT = {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("colour = red\nformat = {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("format =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("= {level}", takt::Status::kInvalidArgument, 1U);
}

TEST_CASE(line_format_parse_rejects_bad_level_words) {
    check_parse_error("level.LOUD = L\nformat = {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("level.WARN = W, ,X\nformat = {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("level.WARN = A B\nformat = {level}", takt::Status::kInvalidArgument, 1U);
    check_parse_error("level.WARN = W\nlevel.ERROR = w\nformat = {level}", takt::Status::kInvalidArgument, 2U);
    check_parse_error("level.WARN = ABCDEFGHIJKLMNOPQ\nformat = {level}", takt::Status::kInvalidArgument, 1U);

    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format("level.WARN = ABCDEFGHIJKLMNOP\nformat = {level}", format, line)));
    CHECK(line == 0U);
    check_words(format, logw::Level::kWarn, {"ABCDEFGHIJKLMNOP"});
}

TEST_CASE(line_format_parse_requires_a_format) {
    check_parse_error("# only a comment\n", takt::Status::kInvalidArgument, 0U);
    check_parse_error("", takt::Status::kInvalidArgument, 0U);
}

TEST_CASE(line_format_parse_enforces_limits) {
    logw::LineFormat format{};
    std::size_t line{99U};

    REQUIRE(takt::is_ok(logw::parse_line_format(lines_of(16U, "format = {level}"), format, line)));
    CHECK(line == 0U);
    CHECK(format.patterns.size() == 16U);
    check_parse_error(lines_of(17U, "format = {level}"), takt::Status::kResourceLimit, 17U);

    format = logw::LineFormat{};
    REQUIRE(
        takt::is_ok(logw::parse_line_format(std::string{"format = {level} "} + std::string(248U, 'x'), format, line)));
    CHECK(line == 0U);
    check_parse_error(std::string{"format = {level} "} + std::string(249U, 'x'), takt::Status::kResourceLimit, 1U);

    format = logw::LineFormat{};
    REQUIRE(takt::is_ok(logw::parse_line_format(level_words_line(32U) + "\nformat = {level}\n", format, line)));
    CHECK(line == 0U);
    REQUIRE(format.level_words[logw::level_index(logw::Level::kWarn)].size() == 32U);
    check_parse_error(level_words_line(33U) + "\nformat = {level}\n", takt::Status::kResourceLimit, 1U);

    const std::string too_large(logw::kMaxFormatFileBytes + 1U, 'a');
    CHECK(too_large.size() == 65537U);
    check_parse_error(too_large, takt::Status::kResourceLimit, 0U);
}

TEST_CASE(line_format_parse_error_leaves_format_untouched) {
    logw::LineFormat format{};
    parse_example(format);
    std::size_t line{99U};
    CHECK(logw::parse_line_format("format = {time} x", format, line) == takt::Status::kInvalidArgument);
    CHECK(line == 1U);
    REQUIRE(format.patterns.size() == 2U);
    check_words(format, logw::Level::kWarn, {"W", "WRN"});
    check_words(format, logw::Level::kError, {"E", "ERR", "FAIL"});
}

TEST_CASE(line_format_load_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LineFormat format{};
    std::size_t line{99U};

    CHECK(logw::load_line_format(directory.entry("missing.conf").c_str(), format, line) == takt::Status::kNotFound);
    CHECK(line == 0U);
    CHECK(format.patterns.empty());

    const std::string path{directory.entry("logwerk-format.conf")};
    REQUIRE(write_text_file(path, std::string{kFormatFileText}));
    CHECK(takt::is_ok(logw::load_line_format(path.c_str(), format, line)));
    CHECK(line == 0U);
    REQUIRE(format.patterns.size() == 2U);
    check_words(format, logw::Level::kWarn, {"W", "WRN"});
}

TEST_CASE(line_format_read_example_file) {
    logw::LineFormat format{};
    parse_example(format);

    check_read(format, "12:00:01.5 [WARN] disk low", logw::Level::kWarn, "disk low", true);
    check_read(format, "12:00:01.5 [W] disk low", logw::Level::kWarn, "disk low", true);
    check_read(format, "12:00:01.5 [ info ]    spaced  ", logw::Level::kInfo, "spaced", true);
    check_read(format, "t [FAIL] boom", logw::Level::kError, "boom", true);
    check_read(format, "E: worker-3 - lost link", logw::Level::kError, "lost link", true);
    check_read(format, "12:00 [INFO] ", logw::Level::kInfo, "", true);
    check_read(format, "t [LOUD] x", logw::Level::kInfo, "t [LOUD] x", false);
    check_read(format, "    at Foo.bar(Foo.java:10)", logw::Level::kInfo, "    at Foo.bar(Foo.java:10)", false);
    check_read(format, "ERROR something", logw::Level::kError, "ERROR something", false);
    check_read(format, " [WARN] x", logw::Level::kWarn, " [WARN] x", false);
    check_read(format, "", logw::Level::kInfo, "", false);
}

TEST_CASE(line_format_empty_guesses) {
    const logw::LineFormat format{};
    check_read(format, "2026-11-24 WARN disk low", logw::Level::kWarn, "2026-11-24 WARN disk low", false);
    check_read(format, "WARN x", logw::Level::kWarn, "WARN x", false);
}

TEST_CASE(line_format_read_pattern_without_message) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format("format = {level} end.", format, line)));
    CHECK(line == 0U);
    check_read(format, "INFO end.", logw::Level::kInfo, "INFO end.", true);
    check_read(format, "INFO end.x", logw::Level::kInfo, "INFO end.x", false);
}

TEST_CASE(line_format_read_uses_the_first_literal_occurrence) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format("format = {level} - {message}", format, line)));
    CHECK(line == 0U);
    check_read(format, "WARN - a - b", logw::Level::kWarn, "a - b", true);
}

TEST_CASE(line_format_read_literals_are_case_sensitive) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(takt::is_ok(logw::parse_line_format("format = LVL={level} {message}", format, line)));
    CHECK(line == 0U);
    check_read(format, "lvl=WARN x", logw::Level::kWarn, "lvl=WARN x", false);
}

TEST_CASE(line_format_read_message_is_a_view) {
    logw::LineFormat format{};
    parse_example(format);

    const std::string line{"12:00:01.5 [WARN] disk low"};
    const logw::ReadLine read{logw::read_line(format, line)};
    REQUIRE(read.matched);
    REQUIRE(read.message == std::string_view{"disk low"});
    CHECK(read.message.data() >= line.data());
    CHECK(read.message.data() <= (line.data() + line.size()));

    const std::string guessed_line{"ERROR something"};
    const logw::ReadLine guessed{logw::read_line(format, guessed_line)};
    REQUIRE(!guessed.matched);
    CHECK(guessed.message.data() >= guessed_line.data());
    CHECK(guessed.message.data() <= (guessed_line.data() + guessed_line.size()));
}

TEST_CASE(line_format_parse_columns) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(
        takt::is_ok(logw::parse_line_format("format = {time} [{ObjectType} {level}] {message}\n"
                                            "format = {thread}|{level}|{ObjectType}|{message}\n"
                                            "format = {level} {message}\n",
                                            format, line)));
    CHECK(line == 0U);
    REQUIRE(format.column_names.size() == 2U);
    CHECK(format.column_names[0U] == "ObjectType");
    CHECK(format.column_names[1U] == "thread");
    REQUIRE(format.patterns.size() == 3U);
    check_pattern(
        format.patterns[0U],
        {logw::PatternPart::kTime, logw::PatternPart::kLiteral, logw::PatternPart::kColumn, logw::PatternPart::kLiteral,
         logw::PatternPart::kLevel, logw::PatternPart::kLiteral, logw::PatternPart::kMessage},
        {"", " [", "", " ", "", "] ", ""});
    REQUIRE(format.patterns[0U].columns.size() == 7U);
    CHECK(format.patterns[0U].columns[2U] == 0U);
    REQUIRE(format.patterns[1U].columns.size() == 7U);
    CHECK(format.patterns[1U].columns[0U] == 1U);
    CHECK(format.patterns[1U].columns[4U] == 0U);

    // A name of 24 bytes and the allowed characters.
    format = logw::LineFormat{};
    REQUIRE(
        takt::is_ok(logw::parse_line_format("format = {abcdefghijklmnopqrstuvwx} {A_b-c.9} {level}", format, line)));
    REQUIRE(format.column_names.size() == 2U);
    CHECK(format.column_names[1U] == "A_b-c.9");
}

TEST_CASE(line_format_parse_column_limit) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(
        takt::is_ok(logw::parse_line_format("format = {c1} {c2} {c3} {c4} {level}\n"
                                            "format = {c5} {c6} {c7} {c8} {c1} {level}\n",
                                            format, line)));
    CHECK(format.column_names.size() == 8U);
    check_parse_error("format = {c1} {c2} {c3} {c4} {level}\nformat = {c5} {c6} {c7} {c8} {c9} {level}\n",
                      takt::Status::kResourceLimit, 2U);
}

TEST_CASE(line_format_read_columns) {
    logw::LineFormat format{};
    std::size_t line{99U};
    REQUIRE(
        takt::is_ok(logw::parse_line_format("format = {time} [{object} {level}] {message}\n"
                                            "format = {thread}: {level} {message}\n",
                                            format, line)));
    REQUIRE(format.column_names.size() == 2U);

    const logw::ReadLine first{logw::read_line(format, "25.11.2026 14:09:40:843180368 [Motor  Warn] temperature high")};
    CHECK(first.matched);
    CHECK(first.level == logw::Level::kWarn);
    CHECK(first.message == "temperature high");
    CHECK(first.columns[0U] == "Motor");
    CHECK(first.columns[1U].empty());

    const logw::ReadLine second{logw::read_line(format, "worker-2: ERROR lost the link")};
    CHECK(second.matched);
    CHECK(second.level == logw::Level::kError);
    CHECK(second.columns[0U].empty());
    CHECK(second.columns[1U] == "worker-2");

    const logw::ReadLine empty_column{logw::read_line(format, "t [ INFO] x")};
    CHECK(empty_column.matched);
    CHECK(empty_column.columns[0U].empty());

    const logw::ReadLine guessed{logw::read_line(format, "    at frame 3")};
    CHECK(!guessed.matched);
    for (const std::string_view value : guessed.columns) {
        CHECK(value.empty());
    }
}
