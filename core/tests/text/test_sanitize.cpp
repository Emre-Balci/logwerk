#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "logw/text/sanitize.hpp"
#include "logw/text/width.hpp"
#include "test_framework.hpp"

namespace {

struct SanitizeCase final {
    std::string_view input;
    std::string_view expected;
};

void check_sanitized(const std::string_view input, const std::string_view expected) noexcept {
    std::string out;
    logw::sanitize(input, out);
    CHECK(std::string_view{out} == expected);
    CHECK(logw::is_sanitized(out));
}

}  // namespace

TEST_CASE(sanitize_empty_input_appends_nothing) {
    std::string out{"x"};
    logw::sanitize(std::string_view{}, out);
    CHECK(out == std::string{"x"});
}

TEST_CASE(text_sanitize_removes_escapes_and_replaces_controls) {
    const std::array<SanitizeCase, 13U> cases{{
        {"a\tb\x1b[1;31mc\x1b[0m\r\n\xff", "a bc??\xEF\xBF\xBD"},
        {"\x1b]0;title\x07ok", "ok"},
        {"\x1b]0;t\x1b\\ok", "ok"},
        {"\x1b"
         "cx",
         "x"},
        {"x\x1b", "x"},
        {"\x7f", "?"},
        {"\xc2\x85", "?"},
        {"\xc3\xa9", "\xc3\xa9"},
        {"\xe6\x97\xa5", "\xe6\x97\xa5"},
        {"\xe2\x82", "\xEF\xBF\xBD\xEF\xBF\xBD"},
        {"\xed\xa0\x80", "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"},
        {"\xc0\xaf", "\xEF\xBF\xBD\xEF\xBF\xBD"},
        {"\xf4\x90\x80\x80", "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"},
    }};
    for (const SanitizeCase& test_case : cases) {
        check_sanitized(test_case.input, test_case.expected);
    }
}

TEST_CASE(text_sanitize_removes_only_the_start_of_a_long_csi) {
    const std::string digits(300U, '1');
    const std::string input{"\x1b[" + digits + "m"};
    const std::string expected{digits + "m"};
    std::string out;
    logw::sanitize(input, out);
    CHECK(std::string_view{out} == std::string_view{expected});
    CHECK(logw::is_sanitized(out));
}

TEST_CASE(text_sanitize_appends_to_the_existing_output) {
    std::string out{"pre"};
    logw::sanitize(std::string_view{"x"}, out);
    CHECK(std::string_view{out} == std::string_view{"prex"});
    CHECK(logw::is_sanitized(out));
}

TEST_CASE(text_is_sanitized_accepts_clean_text) {
    CHECK(logw::is_sanitized(std::string_view{}));
    CHECK(logw::is_sanitized(std::string_view{"abc"}));
    CHECK(logw::is_sanitized(std::string_view{"\xc3\xa9 \xe6\x97\xa5"}));
}

TEST_CASE(text_is_sanitized_rejects_text_sanitize_would_change) {
    CHECK(!logw::is_sanitized(std::string_view{"\t"}));
    CHECK(!logw::is_sanitized(std::string_view{"\x1b"}));
    CHECK(!logw::is_sanitized(std::string_view{"\xff"}));
    CHECK(!logw::is_sanitized(std::string_view{"\xc2\x85"}));
    CHECK(!logw::is_sanitized(std::string_view{"\n"}));
    CHECK(!logw::is_sanitized(std::string_view{"\x7f"}));
}

TEST_CASE(text_sanitize_removes_bidi_controls_and_separators) {
    const std::array<SanitizeCase, 8U> cases{{
        {"a\xd8\x9c"
         "b",
         "ab"},  // U+061C ALM
        {"a\xe2\x80\x8e\xe2\x80\x8f"
         "b",
         "ab"},  // U+200E LRM, U+200F RLM
        {"a\xe2\x80\xa8"
         "b\xe2\x80\xa9"
         "c",
         "abc"},  // U+2028 LS, U+2029 PS
        {"\xe2\x80\xaa\xe2\x80\xab\xe2\x80\xac\xe2\x80\xad\xe2\x80\xae"
         "x",
         "x"},  // U+202A–U+202E
        {"\xe2\x81\xa6\xe2\x81\xa7\xe2\x81\xa8\xe2\x81\xa9"
         "x",
         "x"},                                                                             // U+2066–U+2069
        {"\xe2\x80\xa7\xe2\x80\xaf\xe2\x81\xa5", "\xe2\x80\xa7\xe2\x80\xaf\xe2\x81\xa5"},  // Neighbours stay.
        {"\xe2\x80\x8b", "\xe2\x80\x8b"},  // U+200B ZWSP stays (0 cells, no reordering).
        // The "Trojan Source" sample (CVE-2021-42574): RLO and the isolates would show the comment's end
        // somewhere else than where it is.
        {"if (access_level != \"user\xe2\x80\xae \xe2\x81\xa6// Check if admin\xe2\x81\xa9 \xe2\x81\xa6\") {",
         "if (access_level != \"user // Check if admin \") {"},
    }};
    for (const SanitizeCase& test_case : cases) {
        check_sanitized(test_case.input, test_case.expected);
    }
    CHECK(!logw::is_sanitized(std::string_view{"\xe2\x80\xae"}));
    CHECK(!logw::is_sanitized(std::string_view{"\xe2\x81\xa9"}));
    CHECK(!logw::is_sanitized(std::string_view{"\xe2\x80\xa8"}));
    CHECK(!logw::is_sanitized(std::string_view{"\xd8\x9c"}));
}

TEST_CASE(text_sanitize_escape_length_limit) {
    // A CSI of exactly kMaxEscapeLength bytes (ESC, '[', 253 parameters, 'm') is removed whole.
    static_assert(logw::kMaxEscapeLength == 256U, "the lengths below are made for this limit");
    const std::string params253(253U, '1');
    const std::string params254(254U, '1');
    check_sanitized("\x1b[" + params253 + "mz", "z");
    // One byte more: only ESC '[' are removed, the rest is text.
    check_sanitized("\x1b[" + params254 + "mz", params254 + "mz");

    // An OSC ended by BEL within 256 bytes is removed; one byte more and its BEL becomes '?'.
    const std::string title253(253U, 'a');
    const std::string title254(254U, 'a');
    check_sanitized("\x1b]" + title253 + "\x07z", "z");
    check_sanitized("\x1b]" + title254 + "\x07z", title254 + "?z");
    // Ended by ESC '\': both bytes must be within the 256.
    const std::string title252(252U, 'a');
    check_sanitized("\x1b]" + title252 + "\x1b\\z", "z");
    check_sanitized("\x1b]" + title253 + "\x1b\\z", title253 + "z");  // The ESC '\' is then rule 3.
}

TEST_CASE(text_sanitize_overlong_and_escape_before_a_lead_byte) {
    const std::array<SanitizeCase, 4U> cases{{
        {"\xe0\x80\x80", "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"},
        {"\xf0\x80\x80\x80", "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"},
        // Rule 3 removes ESC and the next byte, here a UTF-8 lead byte: its continuation is then invalid.
        {"\x1b\xc3\xa9x", "\xEF\xBF\xBDx"},
        {"\x1b\xe6\x97\xa5x", "\xEF\xBF\xBD\xEF\xBF\xBDx"},
    }};
    for (const SanitizeCase& test_case : cases) {
        check_sanitized(test_case.input, test_case.expected);
    }
}

TEST_CASE(text_sanitize_bounded_output) {
    const std::array<std::string_view, 5U> inputs{{
        "a\tb\x1b[1;31mc\x1b[0m\r\n\xff",
        "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e",
        "\xc3\xa9\xe2\x80\xae\xc3\xa9\xf0\x9f\x9a\x80x",
        "\xe2\x82\xe2\x82",
        "",
    }};
    for (const std::string_view input : inputs) {
        std::string whole{};
        logw::sanitize(input, whole);
        for (std::size_t max{0U}; max <= (whole.size() + 1U); ++max) {
            std::string out{"pre"};
            logw::sanitize(input, out, max);
            CHECK(out.size() <= (3U + max));
            CHECK(std::string_view{out}.substr(3U) ==
                  std::string_view{whole}.substr(0U, logw::utf8_prefix_bytes(whole, max)));
        }
    }
    // A large input gives at most max bytes, cut at a whole code point.
    std::string large{};
    for (std::size_t i{0U}; i < 100000U; ++i) {
        large.append("\xe6\x97\xa5");
    }
    std::string out{};
    logw::sanitize(large, out, 10U);
    CHECK(out == std::string{"\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5"});
}
