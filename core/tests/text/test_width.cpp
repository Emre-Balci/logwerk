#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/text/width.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::string_view kThreeCjk{"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"};
constexpr std::string_view kTwoCjk{"\xe6\x97\xa5\xe6\x9c\xac"};

void check_fit(const std::string_view text, const std::size_t width, const std::string_view expected,
               const std::size_t expected_width) {
    std::string out{};
    const std::size_t result{logw::fit(text, width, out)};
    CHECK(result == expected_width);
    CHECK(std::string_view{out} == expected);
}

}  // namespace

TEST_CASE(width_ellipsis_is_one_code_point_of_three_bytes) {
    CHECK(logw::kEllipsis.size() == 3U);
}

TEST_CASE(width_decode_utf8_two_byte) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xc3\xa9"}, position) == char32_t{0x00E9U});
    CHECK(position == 2U);
}

TEST_CASE(width_decode_utf8_invalid_byte) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xff"}, position) == char32_t{0xFFFDU});
    CHECK(position == 1U);
}

TEST_CASE(width_decode_utf8_truncated_sequence) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xe2\x82"}, position) == char32_t{0xFFFDU});
    CHECK(position == 1U);
}

TEST_CASE(width_decode_utf8_three_byte_after_ascii) {
    std::size_t position{1U};
    CHECK(logw::decode_utf8(std::string_view{"a\xe6\x97\xa5"}, position) == char32_t{0x65E5U});
    CHECK(position == 4U);
}

TEST_CASE(width_decode_utf8_four_byte) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xf0\x9f\x98\x80"}, position) == char32_t{0x1F600U});
    CHECK(position == 4U);
}

TEST_CASE(width_decode_utf8_rejects_overlong_surrogate_and_out_of_range) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xc0\xaf"}, position) == char32_t{0xFFFDU});
    CHECK(position == 1U);

    position = 0U;
    CHECK(logw::decode_utf8(std::string_view{"\xed\xa0\x80"}, position) == char32_t{0xFFFDU});
    CHECK(position == 1U);

    position = 0U;
    CHECK(logw::decode_utf8(std::string_view{"\xf4\x90\x80\x80"}, position) == char32_t{0xFFFDU});
    CHECK(position == 1U);
}

TEST_CASE(width_decode_utf8_highest_code_point) {
    std::size_t position{0U};
    CHECK(logw::decode_utf8(std::string_view{"\xf4\x8f\xbf\xbf"}, position) == char32_t{0x10FFFFU});
    CHECK(position == 4U);
}

TEST_CASE(width_cell_width_follows_the_ranges) {
    CHECK(logw::cell_width(char32_t{0x0061U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x0000U}) == 0U);
    CHECK(logw::cell_width(char32_t{0x0301U}) == 0U);
    CHECK(logw::cell_width(char32_t{0x200BU}) == 0U);
    CHECK(logw::cell_width(char32_t{0xFE0FU}) == 0U);
    CHECK(logw::cell_width(char32_t{0x4E2DU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1F600U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xAC00U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xFF01U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x2026U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x00E9U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x3000U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x303FU}) == 1U);
    CHECK(logw::cell_width(char32_t{0xE0100U}) == 0U);
    CHECK(logw::cell_width(char32_t{0x20000U}) == 2U);
}

TEST_CASE(width_cell_width_range_boundaries) {
    CHECK(logw::cell_width(char32_t{0x02FFU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x0300U}) == 0U);
    CHECK(logw::cell_width(char32_t{0x036FU}) == 0U);
    CHECK(logw::cell_width(char32_t{0x0370U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x200AU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x200FU}) == 0U);
    CHECK(logw::cell_width(char32_t{0x2010U}) == 1U);
    CHECK(logw::cell_width(char32_t{0xE01EFU}) == 0U);
    CHECK(logw::cell_width(char32_t{0xE01F0U}) == 1U);

    CHECK(logw::cell_width(char32_t{0x10FFU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1100U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x115FU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1160U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2E7FU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2E80U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x303EU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x3041U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xA4CFU}) == 2U);
    CHECK(logw::cell_width(char32_t{0xA4D0U}) == 1U);
    CHECK(logw::cell_width(char32_t{0xD7A3U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xD7A4U}) == 1U);
    CHECK(logw::cell_width(char32_t{0xFF60U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xFF61U}) == 1U);
    CHECK(logw::cell_width(char32_t{0xFFE6U}) == 2U);
    CHECK(logw::cell_width(char32_t{0xFFE7U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1F64FU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1F650U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1F9FFU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1FA00U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2FFFDU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x2FFFEU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x3FFFDU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x3FFFEU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x10FFFFU}) == 1U);
}

TEST_CASE(width_display_width_sums_cell_widths) {
    CHECK(logw::display_width(std::string_view{}) == 0U);
    CHECK(logw::display_width(std::string_view{"abc"}) == 3U);
    CHECK(logw::display_width(kThreeCjk) == 6U);
    CHECK(logw::display_width(std::string_view{"e\xcc\x81"}) == 1U);
    CHECK(logw::display_width(std::string_view{"\xff"}) == 1U);
}

TEST_CASE(width_fit_whole_text) {
    check_fit(std::string_view{"abcdef"}, 6U, std::string_view{"abcdef"}, 6U);
    check_fit(kThreeCjk, 6U, kThreeCjk, 6U);
    check_fit(std::string_view{}, 5U, std::string_view{}, 0U);
}

TEST_CASE(width_fit_cuts_with_ellipsis) {
    check_fit(std::string_view{"abcdef"}, 4U, std::string_view{"abc\xe2\x80\xa6"}, 4U);
    check_fit(std::string_view{"abcdef"}, 1U, std::string_view{"\xe2\x80\xa6"}, 1U);
    check_fit(std::string_view{"abcdef"}, 0U, std::string_view{}, 0U);
    check_fit(kThreeCjk, 4U, std::string_view{"\xe6\x97\xa5\xe2\x80\xa6"}, 3U);
    check_fit(kThreeCjk, 5U, std::string_view{"\xe6\x97\xa5\xe6\x9c\xac\xe2\x80\xa6"}, 5U);
}

TEST_CASE(width_fit_keeps_a_combining_mark_with_its_character) {
    check_fit(std::string_view{"e\xcc\x81xyz"}, 2U, std::string_view{"e\xcc\x81\xe2\x80\xa6"}, 2U);
}

TEST_CASE(width_fit_appends_to_out) {
    std::string out{"p"};
    CHECK(logw::fit(std::string_view{"ab"}, 5U, out) == 2U);
    CHECK(out == std::string{"pab"});
}

TEST_CASE(width_prefix_bytes) {
    CHECK(logw::prefix_bytes(std::string_view{"e\xcc\x81x"}, 1U) == 3U);
    CHECK(logw::prefix_bytes(std::string_view{"abc"}, 0U) == 0U);
    CHECK(logw::prefix_bytes(std::string_view{"abc"}, 10U) == 3U);
    CHECK(logw::prefix_bytes(kTwoCjk, 3U) == 3U);
    CHECK(logw::prefix_bytes(kTwoCjk, 4U) == 6U);
    CHECK(logw::prefix_bytes(kTwoCjk, 1U) == 0U);
    CHECK(logw::prefix_bytes(std::string_view{"\xcc\x81x"}, 0U) == 2U);
}

TEST_CASE(width_utf8_prefix_bytes) {
    CHECK(logw::utf8_prefix_bytes(std::string_view{"a\xc3\xa9"}, 2U) == 1U);
    CHECK(logw::utf8_prefix_bytes(std::string_view{"a\xc3\xa9"}, 3U) == 3U);
    CHECK(logw::utf8_prefix_bytes(std::string_view{"abc"}, 0U) == 0U);
    CHECK(logw::utf8_prefix_bytes(std::string_view{"\xe6\x97\xa5"}, 2U) == 0U);
    CHECK(logw::utf8_prefix_bytes(std::string_view{"\xff\xff"}, 1U) == 1U);
    CHECK(logw::utf8_prefix_bytes(std::string_view{"abc"}, 99U) == 3U);
}

TEST_CASE(width_emoji_and_wide_symbols_are_two_cells) {
    constexpr std::string_view kRocket{"\xf0\x9f\x9a\x80"};  // U+1F680
    constexpr std::string_view kCheckMark{"\xe2\x9c\x85"};   // U+2705
    constexpr std::string_view kCrossMark{"\xe2\x9d\x8c"};   // U+274C
    constexpr std::string_view kStar{"\xe2\xad\x90"};        // U+2B50
    CHECK(logw::display_width(kRocket) == 2U);
    CHECK(logw::display_width(kCheckMark) == 2U);
    CHECK(logw::display_width(kCrossMark) == 2U);
    CHECK(logw::display_width(kStar) == 2U);
    CHECK(logw::cell_width(char32_t{0x1F6FFU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1F700U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1F67FU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1FA6FU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x1FA70U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1FAFFU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x1FB00U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x231AU}) == 2U);
    CHECK(logw::cell_width(char32_t{0x231CU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2648U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x2653U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x2654U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2B55U}) == 2U);
    CHECK(logw::cell_width(char32_t{0x2B56U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x2713U}) == 1U);  // U+2713 is narrow: only U+2705 is Wide.
    CHECK(logw::cell_width(char32_t{0x1F7E0U}) == 2U);

    // U+FE0F (emoji presentation) adds no cell: U+2764 U+FE0F is the 1-cell heart.
    CHECK(logw::display_width(std::string_view{"\xe2\x9d\xa4\xef\xb8\x8f"}) == 1U);
    CHECK(logw::display_width(std::string_view{"\xe2\xad\x90\xef\xb8\x8f"}) == 2U);
}

TEST_CASE(width_fit_wide_emoji_at_odd_widths) {
    // Rocket, check mark, cross mark, star: 8 cells.
    constexpr std::string_view kFour{"\xf0\x9f\x9a\x80\xe2\x9c\x85\xe2\x9d\x8c\xe2\xad\x90"};
    CHECK(logw::display_width(kFour) == 8U);
    check_fit(kFour, 8U, kFour, 8U);
    check_fit(kFour, 7U, std::string_view{"\xf0\x9f\x9a\x80\xe2\x9c\x85\xe2\x9d\x8c\xe2\x80\xa6"}, 7U);
    check_fit(kFour, 5U, std::string_view{"\xf0\x9f\x9a\x80\xe2\x9c\x85\xe2\x80\xa6"}, 5U);
    check_fit(kFour, 3U, std::string_view{"\xf0\x9f\x9a\x80\xe2\x80\xa6"}, 3U);
    check_fit(kFour, 1U, std::string_view{"\xe2\x80\xa6"}, 1U);
    // Even widths leave a cell unused, never half an emoji.
    check_fit(kFour, 6U, std::string_view{"\xf0\x9f\x9a\x80\xe2\x9c\x85\xe2\x80\xa6"}, 5U);
    check_fit(kFour, 2U, std::string_view{"\xe2\x80\xa6"}, 1U);
    CHECK(logw::prefix_bytes(kFour, 3U) == 4U);
    CHECK(logw::prefix_bytes(kFour, 4U) == 7U);
    // A variation selector stays with its character.
    CHECK(logw::prefix_bytes(std::string_view{"\xe2\xad\x90\xef\xb8\x8fx"}, 2U) == 6U);
}

TEST_CASE(width_bidi_controls_and_separators_are_zero_cells) {
    const std::array<char32_t, 15U> invisible{{0x061CU, 0x200EU, 0x200FU, 0x2028U, 0x2029U, 0x202AU, 0x202BU, 0x202CU,
                                               0x202DU, 0x202EU, 0x2066U, 0x2067U, 0x2068U, 0x2069U, 0xFEFFU}};
    for (const char32_t code_point : invisible) {
        CHECK(logw::cell_width(code_point) == 0U);
    }
    CHECK(logw::cell_width(char32_t{0x2027U}) == 1U);
    CHECK(logw::cell_width(char32_t{0x202FU}) == 1U);
    CHECK(logw::cell_width(char32_t{0x205FU}) == 1U);
    CHECK(logw::display_width(std::string_view{"a\xe2\x80\xae"
                                               "b\xe2\x81\xa6"}) == 2U);
}
