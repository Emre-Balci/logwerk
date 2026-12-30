/// @file test_level_file.cpp
/// @brief Tests of the levels file (level_set.hpp: parse_levels() … save_levels()).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level_set.hpp"
#include "logw/view/style.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using logw::Color;
using logw::Level;
using logw::LevelInfo;
using logw::LevelSet;
using logw::RemovedLevels;
using logw::Style;

constexpr std::string_view kExample{
    "# Lowest to highest severity: the header's rows and the filters follow this order.\n"
    "level = DEBUG\n"
    "level = INFO\n"
    "level = NOTICE\n"
    "level = WARN\n"
    "level = ERROR\n"
    "level = AUDIT\n"
    "words.NOTICE    = note, ntc\n"
    "color.NOTICE    = #4FC1E9\n"
    "terminal.NOTICE = bright-cyan\n"
    "terminal.AUDIT  = black on yellow\n"
    "emphasis.AUDIT  = yes\n"
    "default         = INFO\n"
    "removed         = hide\n"};

takt::Status parse(const std::string_view text, LevelSet& set, std::size_t& line) {
    set = logw::builtin_levels();
    return logw::parse_levels(text, set, line);
}

takt::Status parse_style(const std::string_view style_text, Style& style) {
    LevelSet set{logw::builtin_levels()};
    std::size_t line{0U};
    std::string text{"level = INFO\nterminal.INFO = "};
    text.append(style_text);
    text.push_back('\n');
    const takt::Status status{logw::parse_levels(text, set, line)};
    style = set.info(Level::kInfo).style;
    return status;
}

bool same_info(const LevelInfo& left, const LevelInfo& right) {
    bool same{(left.name.view() == right.name.view()) && (left.word_count == right.word_count) &&
              (left.style == right.style) && (left.emphasis == right.emphasis) && (left.color.set == right.color.set) &&
              (left.color.rgb == right.color.rgb)};
    for (std::size_t w{0U}; same && (w < left.word_count) && (w < logw::kMaxExtraLevelWords); ++w) {
        same = left.words[w].view() == right.words[w].view();
    }
    return same;
}

bool same_set(const LevelSet& left, const LevelSet& right) {
    bool same{(left.size() == right.size()) && (left.default_level() == right.default_level()) &&
              (left.removed() == right.removed())};
    for (std::size_t i{0U}; same && (i < left.size()); ++i) {
        same = left.at(i) == right.at(i);
    }
    for (std::size_t i{0U}; same && (i < logw::kMaxLevels); ++i) {
        const Level level{logw::level_from_index(i)};
        same = same_info(left.info(level), right.info(level));
    }
    return same;
}

void check_error(const std::string_view text, const std::size_t expected_line, const takt::Status expected) {
    LevelSet set{logw::builtin_levels()};
    std::size_t line{1234U};
    CHECK(logw::parse_levels(text, set, line) == expected);
    CHECK(line == expected_line);
    CHECK(same_set(set, logw::builtin_levels()));
}

void check_invalid(const std::string_view text, const std::size_t expected_line) {
    check_error(text, expected_line, takt::Status::kInvalidArgument);
}

void check_resource_limit(const std::string_view text, const std::size_t expected_line) {
    check_error(text, expected_line, takt::Status::kResourceLimit);
}

}  // namespace

TEST_CASE(level_file_levels) {
    LevelSet set{};
    std::size_t line{1234U};
    CHECK(parse("level = INFO\nlevel = WARN\n", set, line) == takt::Status::kOk);
    CHECK(line == 0U);
    CHECK(set.size() == 2U);
    CHECK(set.at(0U) == Level::kInfo);
    CHECK(set.at(1U) == Level::kWarn);
    CHECK(!set.contains(Level::kTrace));
    CHECK(set.default_level() == Level::kInfo);
    CHECK(set.removed() == RemovedLevels::kHide);

    CHECK(parse("level = debug\nlevel = Notice\nlevel = error\ndefault = notice\n", set, line) == takt::Status::kOk);
    CHECK(set.size() == 3U);
    CHECK(set.at(0U) == Level::kDebug);
    CHECK(set.at(1U) == logw::custom_level(0U));
    CHECK(set.name(logw::custom_level(0U)) == "NOTICE");
    CHECK(set.default_level() == logw::custom_level(0U));

    CHECK(parse("level = ERROR\nlevel = A\nlevel = B\n", set, line) == takt::Status::kOk);
    CHECK(set.size() == 3U);
    CHECK(set.at(0U) == Level::kError);
    CHECK(set.at(1U) == logw::custom_level(0U));
    CHECK(set.at(2U) == logw::custom_level(1U));
    CHECK(set.default_level() == Level::kError);
}

TEST_CASE(level_file_words) {
    LevelSet set{};
    std::size_t line{0U};
    CHECK(parse("level = INFO\nlevel = NOTICE\nwords.NOTICE = note, ntc\nwords.notice = nt\n", set, line) ==
          takt::Status::kOk);
    const LevelInfo& notice{set.info(logw::custom_level(0U))};
    CHECK(notice.word_count == 3U);
    CHECK(notice.words[0U].view() == "note");
    CHECK(notice.words[1U].view() == "ntc");
    CHECK(notice.words[2U].view() == "nt");
    Level found{Level::kInfo};
    CHECK(set.find("NTC", found));
    CHECK(found == logw::custom_level(0U));

    CHECK(parse("level = INFO\nlevel = NOTICE\nwords.NOTICE = warning\n", set, line) == takt::Status::kOk);
    CHECK(set.info(logw::custom_level(0U)).word_count == 1U);
    CHECK(set.info(logw::custom_level(0U)).words[0U].view() == "warning");
}

TEST_CASE(level_file_color) {
    LevelSet set{};
    std::size_t line{0U};
    CHECK(parse("level = INFO\ncolor.INFO = #00ff7F\n", set, line) == takt::Status::kOk);
    CHECK(set.info(Level::kInfo).color.set);
    CHECK(set.info(Level::kInfo).color.rgb == 0x00FF7FU);
}

TEST_CASE(level_file_terminal_style) {
    Style style{};
    CHECK(parse_style("bright-cyan", style) == takt::Status::kOk);
    CHECK((style == Style{Color::kBrightCyan, Color::kDefault, false, false}));
    CHECK(parse_style("black on yellow", style) == takt::Status::kOk);
    CHECK((style == Style{Color::kBlack, Color::kYellow, false, false}));
    CHECK(parse_style("white on red bold", style) == takt::Status::kOk);
    CHECK((style == Style{Color::kWhite, Color::kRed, true, false}));
    CHECK(parse_style("default dim", style) == takt::Status::kOk);
    CHECK((style == Style{Color::kDefault, Color::kDefault, false, true}));
    CHECK(parse_style("RED", style) == takt::Status::kOk);
    CHECK((style == Style{Color::kRed, Color::kDefault, false, false}));

    check_invalid("level = INFO\nterminal.INFO = bold red\n", 2U);
    check_invalid("level = INFO\nterminal.INFO = red on\n", 2U);
    check_invalid("level = INFO\nterminal.INFO = red on blue on green\n", 2U);
    check_invalid("level = INFO\nterminal.INFO = pink\n", 2U);
    check_invalid("level = INFO\nterminal.INFO = red bold bold\n", 2U);
    check_invalid("level = INFO\nterminal.INFO = \n", 2U);

    CHECK(logw::format_terminal_style(Style{Color::kBrightCyan}) == "bright-cyan");
    CHECK((logw::format_terminal_style(Style{Color::kBlack, Color::kYellow}) == "black on yellow"));
    CHECK((logw::format_terminal_style(Style{Color::kBrightWhite, Color::kRed, true}) == "bright-white on red bold"));
    CHECK(logw::format_terminal_style(Style{}) == "default");
    CHECK((logw::format_terminal_style(Style{Color::kDefault, Color::kDefault, false, true}) == "default dim"));
    const std::array<Style, 5U> styles{{Style{Color::kBrightCyan}, Style{Color::kBlack, Color::kYellow},
                                        Style{Color::kBrightWhite, Color::kRed, true}, Style{},
                                        Style{Color::kDefault, Color::kDefault, false, true}}};
    for (const Style& expected : styles) {
        Style back{};
        REQUIRE(parse_style(logw::format_terminal_style(expected), back) == takt::Status::kOk);
        CHECK(back == expected);
    }
}

TEST_CASE(level_file_emphasis) {
    LevelSet set{};
    std::size_t line{0U};
    CHECK(parse("level = INFO\nlevel = NOTICE\nemphasis.NOTICE = yes\nemphasis.INFO = on\n", set, line) ==
          takt::Status::kOk);
    CHECK(set.info(Level::kInfo).emphasis);
    CHECK(set.info(logw::custom_level(0U)).emphasis);

    CHECK(parse("level = ERROR\nlevel = FATAL\n", set, line) == takt::Status::kOk);
    CHECK(set.info(Level::kError).emphasis);
    CHECK(set.info(Level::kFatal).emphasis);
    CHECK(parse("level = INFO\nlevel = NOTICE\n", set, line) == takt::Status::kOk);
    CHECK(!set.info(Level::kInfo).emphasis);
    CHECK(!set.info(logw::custom_level(0U)).emphasis);
    CHECK(parse("level = ERROR\nemphasis.ERROR = no\n", set, line) == takt::Status::kOk);
    CHECK(!set.info(Level::kError).emphasis);
}

TEST_CASE(level_file_removed) {
    LevelSet set{};
    std::size_t line{0U};
    CHECK(parse("level = INFO\nremoved = default\n", set, line) == takt::Status::kOk);
    CHECK(set.removed() == RemovedLevels::kDefault);
    CHECK(parse("level = INFO\nremoved = hide\n", set, line) == takt::Status::kOk);
    CHECK(set.removed() == RemovedLevels::kHide);
    check_invalid("level = INFO\nremoved = drop\n", 2U);
}

TEST_CASE(level_file_errors) {
    check_invalid("level = INFO\nlevel = info\n", 2U);
    check_invalid("level = IN FO\n", 1U);
    check_invalid("level = INFO2\n", 1U);
    check_invalid("level = INFO\nwords.WARN = w\n", 2U);
    check_invalid("level = INFO\ndefault = WARN\n", 2U);
    check_invalid("level = INFO\ndefault = INFO\ndefault = INFO\n", 3U);
    check_invalid("level = INFO\ncolor.INFO = #12345\n", 2U);
    check_invalid("level = INFO\ncolor.INFO = #12345G\n", 2U);
    check_invalid("level = INFO\nshape.INFO = x\n", 2U);
    check_invalid("level = INFO\nnonsense\n", 2U);
    check_invalid("level = INFO\ncolor.INFO = #000000\ncolor.INFO = #111111\n", 3U);
    check_invalid("level = INFO\nlevel = NOTICE\nwords.NOTICE = information\n", 3U);
    check_invalid("level = WARN\nlevel = WARNING\n", 2U);
    check_invalid("# only a comment\n", 0U);
}

TEST_CASE(level_file_resource_limits) {
    const std::string builtins{
        "level = TRACE\nlevel = DEBUG\nlevel = INFO\nlevel = WARN\nlevel = ERROR\nlevel = FATAL\n"};
    std::string ten_customs{};
    for (char name{'A'}; name <= 'J'; ++name) {
        ten_customs.append("level = ");
        ten_customs.push_back(name);
        ten_customs.push_back('\n');
    }
    {
        LevelSet set{};
        std::size_t line{1234U};
        CHECK(parse(ten_customs, set, line) == takt::Status::kOk);
        CHECK(set.size() == 10U);
        CHECK(set.at(9U) == logw::custom_level(9U));
        CHECK(set.name(logw::custom_level(9U)) == "J");
        CHECK(set.name(Level::kFatal) == "FATAL");
        CHECK(parse(builtins + ten_customs, set, line) == takt::Status::kOk);
        CHECK(set.size() == 16U);
        CHECK(set.at(5U) == Level::kFatal);
        CHECK(set.at(15U) == logw::custom_level(9U));
        CHECK(set.name(Level::kFatal) == "FATAL");
    }
    // An 11th level of the user's own has no id left (custom_level(10) does not exist), even below kMaxLevels.
    check_resource_limit(ten_customs + "level = K\n", 11U);
    check_resource_limit("level = INFO\n" + ten_customs + "level = K\n", 12U);
    // Sixteen levels are the most: the 17th is refused, whatever it is.
    check_resource_limit(builtins + ten_customs + "level = K\n", 17U);
    check_resource_limit("level = ABCDEFGHIJKLM\n", 1U);
    check_resource_limit("level = INFO\nwords.INFO = ABCDEFGHIJKLMNOPQ\n", 2U);
    check_resource_limit("level = INFO\nwords.INFO = a, b, c, d, e, f, g, h, i\n", 2U);
    const std::string large(logw::kMaxLevelsFileBytes + 1U, '#');
    check_resource_limit(large, 0U);
}

TEST_CASE(level_file_whitespace) {
    LevelSet set{};
    std::size_t line{1234U};
    CHECK(parse("  # c\r\n\r\n\tlevel\t=\tINFO \r\n", set, line) == takt::Status::kOk);
    CHECK(line == 0U);
    CHECK(set.size() == 1U);
    CHECK(set.at(0U) == Level::kInfo);
}

TEST_CASE(level_file_format_builtin) {
    std::string text{};
    logw::format_levels(logw::builtin_levels(), text);
    CHECK(text ==
          "# logwerk levels, lowest to highest\nlevel = TRACE\nlevel = DEBUG\nlevel = INFO\nlevel = WARN\n"
          "level = ERROR\nlevel = FATAL\ndefault = INFO\nremoved = hide\n");
}

TEST_CASE(level_file_round_trip) {
    LevelSet original{};
    std::size_t line{0U};
    REQUIRE(parse(kExample, original, line) == takt::Status::kOk);
    CHECK(original.size() == 6U);
    std::string first{};
    logw::format_levels(original, first);
    LevelSet back{};
    CHECK(parse(first, back, line) == takt::Status::kOk);
    CHECK(same_set(back, original));
    std::string second{};
    logw::format_levels(back, second);
    CHECK(first == second);
}

TEST_CASE(level_file_files) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    LevelSet original{};
    std::size_t line{0U};
    REQUIRE(parse(kExample, original, line) == takt::Status::kOk);
    const std::string path{directory.entry("sub/dir/levels.conf")};
    REQUIRE(logw::save_levels(path.c_str(), original) == takt::Status::kOk);
    LevelSet back{};
    line = 1234U;
    REQUIRE(logw::load_levels(path.c_str(), back, line) == takt::Status::kOk);
    CHECK(line == 0U);
    CHECK(same_set(back, original));

    CHECK(logw::load_levels(directory.entry("missing.conf").c_str(), back, line) == takt::Status::kNotFound);
    CHECK(line == 0U);
    const std::string broken{"level = INFO\nbad\n"};
    const std::string broken_path{directory.entry("broken.conf")};
    REQUIRE(takt::is_ok(takt::write_file(
        broken_path.c_str(),
        takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(broken.data()), broken.size()}, 0x1A4U)));
    line = 1234U;
    CHECK(logw::load_levels(broken_path.c_str(), back, line) == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(logw::save_levels(nullptr, original) == takt::Status::kInvalidArgument);
}
