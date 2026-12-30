#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "takt/core/status.hpp"
#include "takt/diagnostics/logger.hpp"
#include "test_framework.hpp"

namespace {

struct ParseCase final {
    std::string_view text;
    logw::Level level;
};

struct DetectCase final {
    std::string_view line;
    logw::Level level;
};

void check_parse(const std::string_view text, const logw::Level expected) noexcept {
    logw::Level level{logw::Level::kInfo};
    CHECK(logw::parse_level(text, level) == takt::Status::kOk);
    CHECK(level == expected);
}

void check_parse_error(const std::string_view text) noexcept {
    logw::Level level{logw::Level::kDebug};
    CHECK(logw::parse_level(text, level) == takt::Status::kInvalidArgument);
    CHECK(level == logw::Level::kDebug);
}

}  // namespace

// The constexpr part of level.hpp.
TEST_CASE(level_names_and_indices) {
    CHECK(logw::to_string(logw::Level::kTrace) == std::string_view{"TRACE"});
    CHECK(logw::to_string(logw::Level::kDebug) == std::string_view{"DEBUG"});
    CHECK(logw::to_string(logw::Level::kInfo) == std::string_view{"INFO"});
    CHECK(logw::to_string(logw::Level::kWarn) == std::string_view{"WARN"});
    CHECK(logw::to_string(logw::Level::kError) == std::string_view{"ERROR"});
    CHECK(logw::to_string(logw::Level::kFatal) == std::string_view{"FATAL"});
    for (std::size_t i{0U}; i < logw::kLevelCount; ++i) {
        const logw::Level level{logw::level_from_index(i)};
        CHECK(logw::level_index(level) == i);
        CHECK(logw::to_string(level).size() <= logw::kLevelNameWidth);
    }
    CHECK(logw::level_from_index(99U) == logw::Level::kFatal);
}

TEST_CASE(level_from_takt) {
    CHECK(logw::from_takt(takt::LogLevel::kDebug) == logw::Level::kDebug);
    CHECK(logw::from_takt(takt::LogLevel::kInfo) == logw::Level::kInfo);
    CHECK(logw::from_takt(takt::LogLevel::kWarning) == logw::Level::kWarn);
    CHECK(logw::from_takt(takt::LogLevel::kError) == logw::Level::kError);
}

TEST_CASE(level_parse_accepts_the_table_words_in_any_ascii_case) {
    const std::array<ParseCase, 18U> cases{{
        {"trace", logw::Level::kTrace},
        {"trc", logw::Level::kTrace},
        {"debug", logw::Level::kDebug},
        {"dbg", logw::Level::kDebug},
        {"info", logw::Level::kInfo},
        {"information", logw::Level::kInfo},
        {"inf", logw::Level::kInfo},
        {"warn", logw::Level::kWarn},
        {"WARNING", logw::Level::kWarn},
        {"wrn", logw::Level::kWarn},
        {"error", logw::Level::kError},
        {"err", logw::Level::kError},
        {"fatal", logw::Level::kFatal},
        {"FATAL", logw::Level::kFatal},
        {"Crit", logw::Level::kFatal},
        {"critical", logw::Level::kFatal},
        {"ftl", logw::Level::kFatal},
        {"Debug", logw::Level::kDebug},
    }};
    for (const ParseCase& test_case : cases) {
        check_parse(test_case.text, test_case.level);
    }
}

TEST_CASE(level_parse_rejects_anything_else_and_keeps_the_level) {
    check_parse_error(std::string_view{});
    check_parse_error(std::string_view{"warnx"});
    check_parse_error(std::string_view{" warn"});
    check_parse_error(std::string_view{"w"});
    check_parse_error(std::string_view{"errors"});
    check_parse_error(std::string_view{"warn "});
}

TEST_CASE(level_detect_finds_the_first_deciding_word) {
    const std::array<DetectCase, 12U> cases{{
        {"12:00:01 WARN disk 91%", logw::Level::kWarn},
        {"[error] x", logw::Level::kError},
        {"Information: ready", logw::Level::kInfo},
        {"2026-11-24T10:00:00Z E [F] boom", logw::Level::kFatal},
        {"errors: 0", logw::Level::kInfo},
        {"", logw::Level::kInfo},
        {"[w] x", logw::Level::kWarn},
        {"a[E]b", logw::Level::kError},
        {"W disk", logw::Level::kInfo},
        {"a [we] b", logw::Level::kInfo},
        {"debug: x", logw::Level::kDebug},
        {"CRIT!", logw::Level::kFatal},
    }};
    for (const DetectCase& test_case : cases) {
        CHECK(logw::detect_level(test_case.line, logw::Level::kInfo) == test_case.level);
    }
    CHECK(logw::detect_level(std::string_view{"trace"}, logw::Level::kError) == logw::Level::kTrace);
    CHECK(logw::detect_level(std::string_view{}, logw::Level::kError) == logw::Level::kError);
}

TEST_CASE(level_detect_examines_only_the_first_window) {
    CHECK(logw::detect_level(std::string(100U, 'x') + " ERROR", logw::Level::kInfo) == logw::Level::kInfo);
    CHECK(logw::detect_level(std::string(90U, ' ') + "ERROR", logw::Level::kInfo) == logw::Level::kError);
    CHECK(logw::detect_level(std::string(94U, ' ') + "ERROR", logw::Level::kInfo) == logw::Level::kInfo);
    CHECK(logw::detect_level(std::string(94U, ' ') + "[E]", logw::Level::kInfo) == logw::Level::kInfo);
}

TEST_CASE(level_detect_ignores_a_word_cut_by_the_window) {
    using logw::Level;
    // "ERROR" cut to "ERR" (a word of its own) by the window's end: the line does not hold "ERR".
    CHECK(logw::detect_level(std::string(93U, ' ') + "ERROR", Level::kInfo) == Level::kInfo);
    CHECK(logw::detect_level(std::string(93U, ' ') + "errata", Level::kDebug) == Level::kDebug);
    CHECK(logw::detect_level(std::string(92U, ' ') + "WARNING", Level::kInfo) == Level::kInfo);  // "WARN"
    // A word ending exactly at the window's end decides: at the line's end, or before a non-letter.
    CHECK(logw::detect_level(std::string(91U, ' ') + "ERROR", Level::kInfo) == Level::kError);
    CHECK(logw::detect_level(std::string(91U, ' ') + "ERROR: x", Level::kInfo) == Level::kError);
    CHECK(logw::detect_level(std::string(93U, ' ') + "ERR", Level::kInfo) == Level::kError);
    CHECK(logw::detect_level(std::string(93U, ' ') + "ERR1", Level::kInfo) == Level::kError);
    // An earlier word still decides.
    CHECK(logw::detect_level("WARN" + std::string(89U, ' ') + "errata", Level::kInfo) == Level::kWarn);
}

TEST_CASE(level_detect_keeps_the_fallback_for_an_empty_line) {
    CHECK(logw::detect_level(std::string_view{}, logw::Level::kInfo) == logw::Level::kInfo);
}
