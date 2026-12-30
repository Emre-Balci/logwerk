#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/text/width.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/layout.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::string_view kCjkCharacter{"\xe6\x97\xa5"};
constexpr std::string_view kFullBlock{"\xe2\x96\x88"};
constexpr std::string_view kLowerHalfBlock{"\xe2\x96\x84"};

takt::Span<const std::uint8_t> bytes_of(const std::string& text) noexcept {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool write_text_file(const std::string& path, const std::string& text) noexcept {
    return takt::is_ok(takt::write_file(path.c_str(), bytes_of(text), 0x1A4U));
}

std::string repeated(const std::string_view unit, const std::size_t count) {
    std::string text{};
    text.reserve(unit.size() * count);
    for (std::size_t i{0U}; i < count; ++i) {
        text.append(unit);
    }
    return text;
}

std::string lines_of(const std::size_t count, const std::string_view line) {
    std::string text{};
    for (std::size_t i{0U}; i < count; ++i) {
        text.append(line);
        text.push_back('\n');
    }
    return text;
}

std::string too_large_banner_text() {
    std::string text(logw::kMaxBannerFileBytes + 1U, 'a');
    for (std::size_t i{40U}; i < text.size(); i += 41U) {
        text[i] = '\n';
    }
    return text;
}

void check_banner(const logw::Banner& banner, const std::vector<std::string>& expected_lines,
                  const std::uint32_t expected_columns) noexcept {
    REQUIRE(banner.lines.size() == expected_lines.size());
    for (std::size_t i{0U}; i < expected_lines.size(); ++i) {
        CHECK(banner.lines[i] == expected_lines[i]);
    }
    CHECK(banner.columns == expected_columns);
    CHECK(banner.size().columns == expected_columns);
    CHECK(banner.size().rows == static_cast<std::uint32_t>(expected_lines.size()));
}

void check_parse(const std::string_view text, const std::vector<std::string>& expected_lines,
                 const std::uint32_t expected_columns) noexcept {
    logw::Banner banner{};
    const takt::Status status{logw::parse_banner(text, banner)};
    CHECK(takt::is_ok(status));
    check_banner(banner, expected_lines, expected_columns);
}

void check_parse_error(const std::string_view text, const takt::Status expected) noexcept {
    logw::Banner banner{};
    REQUIRE(takt::is_ok(logw::parse_banner("old\nlines", banner)));
    const std::vector<std::string> old_lines{banner.lines};
    const std::uint32_t old_columns{banner.columns};
    CHECK(logw::parse_banner(text, banner) == expected);
    CHECK(banner.lines == old_lines);
    CHECK(banner.columns == old_columns);
}

void check_load_error(const std::string& path, const takt::Status expected) noexcept {
    logw::Banner banner{};
    REQUIRE(takt::is_ok(logw::parse_banner("old\nlines", banner)));
    const std::vector<std::string> old_lines{banner.lines};
    const std::uint32_t old_columns{banner.columns};
    CHECK(logw::load_banner_file(path.c_str(), banner) == expected);
    CHECK(banner.lines == old_lines);
    CHECK(banner.columns == old_columns);
}

}  // namespace

TEST_CASE(banner_empty_has_no_size) {
    const logw::Banner banner{};
    CHECK(banner.empty());
    CHECK(banner.size().columns == 0U);
    CHECK(banner.size().rows == 0U);
}

TEST_CASE(banner_parse_header_example) {
    check_parse("\n  ab \r\n\tc\n\n", {"  ab", "        c"}, 9U);
}

TEST_CASE(banner_parse_splits_lines_and_removes_carriage_returns) {
    check_parse("AB\r\nC\n", {"AB", "C"}, 2U);
    check_parse("AB", {"AB"}, 2U);
}

TEST_CASE(banner_parse_expands_tabs) {
    check_parse("a\tb", {"a" + std::string(7U, ' ') + "b"}, 9U);
    check_parse("abcdefgh\tx", {"abcdefgh" + std::string(8U, ' ') + "x"}, 17U);
    check_parse("\t\tx", {std::string(16U, ' ') + "x"}, 17U);
}

TEST_CASE(banner_parse_keeps_inner_empty_lines_and_drops_trailing_spaces) {
    check_parse("a\n\nb", {"a", "", "b"}, 1U);
    check_parse("a   \nb", {"a", "b"}, 1U);
}

TEST_CASE(banner_parse_sanitises_text) {
    check_parse("\x1b[31mred\x1b[0m", {"red"}, 3U);
}

TEST_CASE(banner_parse_counts_cjk_cells) {
    check_parse("\xe6\x97\xa5\xe6\x9c\xac", {"\xe6\x97\xa5\xe6\x9c\xac"}, 4U);
}

TEST_CASE(banner_parse_rejects_empty_and_blank_text) {
    check_parse_error("", takt::Status::kInvalidArgument);
    check_parse_error("  \n\t\n", takt::Status::kInvalidArgument);
}

TEST_CASE(banner_parse_rejects_a_file_above_the_size_limit) {
    const std::string text{too_large_banner_text()};
    CHECK(text.size() == logw::kMaxBannerFileBytes + 1U);
    check_parse_error(text, takt::Status::kResourceLimit);
}

TEST_CASE(banner_parse_enforces_the_row_limit) {
    check_parse_error(lines_of(65U, "x"), takt::Status::kResourceLimit);
    check_parse(lines_of(64U, "x"), std::vector<std::string>(64U, std::string{"x"}), 1U);
}

TEST_CASE(banner_parse_enforces_the_column_limit) {
    check_parse_error(std::string(401U, 'x'), takt::Status::kResourceLimit);
    check_parse(std::string(400U, 'x'), {std::string(400U, 'x')}, 400U);
    check_parse_error(repeated(kCjkCharacter, 201U), takt::Status::kResourceLimit);
}

TEST_CASE(banner_parse_checks_the_column_limit_while_expanding_tabs) {
    // 49 tabs reach column 392: x is column 393, within 400. 50 tabs put x at column 401.
    check_parse(std::string(49U, '\t') + "x", {std::string(392U, ' ') + "x"}, 393U);
    check_parse(std::string(49U, '\t') + "1234567x", {std::string(392U, ' ') + "1234567x"}, 400U);
    check_parse_error(std::string(49U, '\t') + "123456789", takt::Status::kResourceLimit);
    check_parse_error(std::string(50U, '\t') + "x", takt::Status::kResourceLimit);
    // A whole file of tabs ending in text: refused, without building a line 8 times its size.
    std::string tabs(logw::kMaxBannerFileBytes - 1U, '\t');
    tabs.push_back('x');
    check_parse_error(tabs, takt::Status::kResourceLimit);
    // Tabs and spaces with no text after them are trailing spaces, removed whatever their width.
    check_parse("a" + std::string(1000U, '\t') + "\nb", {"a", "b"}, 1U);
    check_parse("a\t \t  \nb\t", {"a", "b"}, 1U);
    // Spaces in the text after a tab still count toward the tab stops.
    check_parse("a \tb", {"a" + std::string(7U, ' ') + "b"}, 9U);
    check_parse("a\t  b", {"a" + std::string(9U, ' ') + "b"}, 11U);
}

TEST_CASE(banner_load_file_makes_a_banner) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("banner.txt")};
    REQUIRE(write_text_file(path, "AB\r\nC\n"));
    logw::Banner banner{};
    CHECK(takt::is_ok(logw::load_banner_file(path.c_str(), banner)));
    check_banner(banner, {"AB", "C"}, 2U);
}

TEST_CASE(banner_load_file_reports_file_errors) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    check_load_error(directory.entry("missing.txt"), takt::Status::kNotFound);

    const std::string large_path{directory.entry("large.txt")};
    REQUIRE(write_text_file(large_path, too_large_banner_text()));
    check_load_error(large_path, takt::Status::kResourceLimit);

    const std::string empty_path{directory.entry("empty.txt")};
    REQUIRE(write_text_file(empty_path, ""));
    check_load_error(empty_path, takt::Status::kInvalidArgument);
}

TEST_CASE(banner_default_is_three_rows_of_36_columns) {
    const logw::Banner& banner{logw::default_banner()};
    REQUIRE(banner.lines.size() == 3U);
    CHECK(banner.columns == 36U);
    CHECK(banner.size().columns == 36U);
    CHECK(banner.size().rows == 3U);
    for (const std::string& line : banner.lines) {
        CHECK(logw::display_width(line) >= 35U);  // The K is one column narrower in the middle row.
    }

    REQUIRE(banner.lines[0U].size() >= kFullBlock.size());
    CHECK(std::string_view{banner.lines[0U]}.substr(0U, kFullBlock.size()) == kFullBlock);

    const std::string& second{banner.lines[1U]};
    REQUIRE(second.size() >= kLowerHalfBlock.size());
    CHECK(std::string_view{second}.substr(second.size() - kLowerHalfBlock.size()) == kLowerHalfBlock);
    CHECK(second.back() != ' ');
}

TEST_CASE(banner_default_is_made_once) {
    CHECK(&logw::default_banner() == &logw::default_banner());
}

namespace {

bool same_size(const logw::Size a, const logw::Size b) {
    return (a.columns == b.columns) && (a.rows == b.rows);
}

}  // namespace

TEST_CASE(banner_fit_picture_worked_examples) {
    using logw::Size;
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{120U, 40U}, 8U, 3U), Size{32U, 8U}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{60U, 40U}, 8U, 3U), Size{18U, 5U}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{40U, 30U}, 8U, 3U), Size{32U, 8U}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{40U, 14U}, 8U, 3U), Size{16U, 4U}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{40U, 10U}, 8U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{120U, 5U}, 8U, 3U), Size{4U, 1U}));
    CHECK(same_size(logw::fit_picture(Size{200U, 100U}, Size{120U, 4U}, 8U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{100U, 400U}, Size{120U, 40U}, 8U, 3U), Size{4U, 8U}));
    CHECK(same_size(logw::fit_picture(Size{4000U, 100U}, Size{120U, 40U}, 8U, 3U), Size{78U, 1U}));
}

TEST_CASE(banner_fit_picture_degenerate_inputs) {
    using logw::Size;
    CHECK(same_size(logw::fit_picture(Size{0U, 100U}, Size{120U, 40U}, 8U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{100U, 0U}, Size{120U, 40U}, 8U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{100U, 100U}, Size{120U, 40U}, 0U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{100U, 100U}, Size{19U, 40U}, 8U, 3U), Size{}));
    CHECK(same_size(logw::fit_picture(Size{100U, 100U}, Size{120U, 1U}, 8U, 3U), Size{}));
    // A huge picture stays within the banner's limits.
    const Size huge{logw::fit_picture(Size{0xFFFFFFFFU, 1U}, Size{1000U, 1000U}, 64U, 1U)};
    CHECK(huge.columns == logw::kMaxBannerColumns);
    CHECK(huge.rows == 1U);
    const Size tall{logw::fit_picture(Size{1U, 0xFFFFFFFFU}, Size{1000U, 1000U}, 1000U, 1U)};
    CHECK(tall.columns == 1U);
    CHECK(tall.rows == logw::kMaxBannerRows);
}

// Whatever the picture and the screen, layout() shows the banner that fit_picture() chose.
TEST_CASE(banner_fit_picture_is_always_shown_by_layout) {
    using logw::Size;
    const std::array<Size, 5U> pictures{
        {Size{200U, 100U}, Size{100U, 400U}, Size{4000U, 100U}, Size{1U, 1U}, Size{640U, 480U}}};
    std::uint32_t checked{0U};
    for (const Size& picture : pictures) {
        for (std::uint32_t columns{0U}; columns <= 160U; columns += 3U) {
            for (std::uint32_t rows{0U}; rows <= 50U; ++rows) {
                for (std::uint32_t min_log{1U}; min_log <= 5U; min_log += 2U) {
                    const Size screen{columns, rows};
                    const Size fit{logw::fit_picture(picture, screen, 12U, min_log)};
                    if ((fit.columns != 0U) && (fit.rows != 0U)) {
                        const logw::Layout shown{logw::layout(logw::LayoutInput{screen, fit, min_log})};
                        CHECK(shown.banner.columns == fit.columns);
                        CHECK(shown.banner.rows == fit.rows);
                        if (columns >= (logw::kBannerGap + logw::kMinLevelColumns + logw::kMinPictureColumns)) {
                            CHECK(shown.side_by_side);
                        }
                        CHECK(fit.rows <= 12U);
                        ++checked;
                    }
                }
            }
        }
    }
    CHECK(checked > 1000U);
}

namespace {

logw::Banner banner_of(const std::string& text) {
    logw::Banner banner{};
    CHECK(logw::parse_banner(text, banner) == takt::Status::kOk);
    return banner;
}

bool same_lines(const logw::Banner& banner, const std::vector<std::string>& lines) {
    return banner.lines == lines;
}

}  // namespace

TEST_CASE(banner_layout_names) {
    logw::BannerLayout layout{logw::BannerLayout::kAbove};
    CHECK(logw::parse_banner_layout("Right", layout));
    CHECK(layout == logw::BannerLayout::kRight);
    CHECK(logw::parse_banner_layout("BELOW", layout));
    CHECK(layout == logw::BannerLayout::kBelow);
    CHECK(logw::parse_banner_layout("above", layout));
    CHECK(layout == logw::BannerLayout::kAbove);
    CHECK(!logw::parse_banner_layout("left", layout));
    CHECK(!logw::parse_banner_layout("", layout));
    CHECK(!logw::parse_banner_layout("right ", layout));
    CHECK(layout == logw::BannerLayout::kAbove);  // Unchanged by the names it refused.
}

TEST_CASE(banner_fit_picture_with_text_worked_examples) {
    using logw::BannerLayout;
    using logw::Size;
    const Size image{200U, 100U};
    const Size text{30U, 3U};
    CHECK(same_size(logw::fit_picture_with_text(image, Size{120U, 40U}, text, BannerLayout::kRight, 8U, 3U),
                    Size{32U, 8U}));
    CHECK(same_size(logw::fit_picture_with_text(image, Size{80U, 40U}, text, BannerLayout::kRight, 8U, 3U),
                    Size{6U, 2U}));
    CHECK(same_size(logw::fit_picture_with_text(image, Size{120U, 40U}, text, BannerLayout::kBelow, 8U, 3U),
                    Size{32U, 8U}));
    CHECK(same_size(logw::fit_picture_with_text(image, Size{40U, 14U}, text, BannerLayout::kBelow, 8U, 3U),
                    Size{4U, 1U}));
    CHECK(same_size(logw::fit_picture_with_text(image, Size{40U, 13U}, text, BannerLayout::kAbove, 8U, 3U), Size{}));
    // The text beside the level rows leaves the picture no room beside it; above them it would hide the text.
    CHECK(same_size(logw::fit_picture_with_text(image, Size{80U, 12U}, Size{36U, 6U}, BannerLayout::kRight, 8U, 3U),
                    Size{}));
    // A text as wide as a banner may be leaves nothing beside it.
    CHECK(same_size(logw::fit_picture_with_text(image, Size{1000U, 40U}, Size{logw::kMaxBannerColumns, 1U},
                                                BannerLayout::kRight, 8U, 3U),
                    Size{}));
}

TEST_CASE(banner_fit_picture_with_an_empty_text_is_fit_picture) {
    using logw::Size;
    const std::array<logw::BannerLayout, 3U> layouts{
        {logw::BannerLayout::kRight, logw::BannerLayout::kBelow, logw::BannerLayout::kAbove}};
    for (const logw::BannerLayout layout : layouts) {
        for (std::uint32_t columns{0U}; columns <= 160U; columns += 7U) {
            for (std::uint32_t rows{0U}; rows <= 40U; rows += 3U) {
                const Size screen{columns, rows};
                CHECK(same_size(logw::fit_picture_with_text(Size{200U, 100U}, screen, Size{}, layout, 8U, 3U),
                                logw::fit_picture(Size{200U, 100U}, screen, 8U, 3U)));
            }
        }
    }
}

// Whatever the picture, the text and the screen, layout() shows the picture and the text joined.
TEST_CASE(banner_fit_picture_with_text_is_always_shown_by_layout) {
    using logw::BannerLayout;
    using logw::Size;
    const std::array<Size, 4U> pictures{{Size{200U, 100U}, Size{100U, 400U}, Size{4000U, 100U}, Size{1U, 1U}}};
    const std::array<Size, 4U> texts{{Size{30U, 3U}, Size{10U, 1U}, Size{60U, 6U}, Size{120U, 2U}}};
    const std::array<BannerLayout, 3U> layouts{{BannerLayout::kRight, BannerLayout::kBelow, BannerLayout::kAbove}};
    std::uint32_t checked{0U};
    for (const Size& picture : pictures) {
        for (const Size& text : texts) {
            for (const BannerLayout layout : layouts) {
                for (std::uint32_t columns{20U}; columns <= 200U; columns += 6U) {
                    for (std::uint32_t rows{2U}; rows <= 40U; rows += 2U) {
                        const Size screen{columns, rows};
                        const Size fit{logw::fit_picture_with_text(picture, screen, text, layout, 12U, 3U)};
                        if ((fit.columns == 0U) || (fit.rows == 0U)) {
                            continue;
                        }
                        const bool side{layout == BannerLayout::kRight};
                        const Size joined{side ? Size{fit.columns + logw::kBannerPartGap + text.columns,
                                                      (fit.rows > text.rows) ? fit.rows : text.rows}
                                               : Size{(fit.columns > text.columns) ? fit.columns : text.columns,
                                                      fit.rows + text.rows}};
                        const logw::Layout shown{logw::layout(logw::LayoutInput{screen, joined, 3U})};
                        CHECK(same_size(Size{shown.banner.columns, shown.banner.rows}, joined));
                        CHECK(fit.rows <= 12U);
                        ++checked;
                    }
                }
            }
        }
    }
    CHECK(checked > 1000U);
}

TEST_CASE(banner_join_places_the_text) {
    const logw::Banner picture{banner_of("abcd")};
    const logw::Banner text{banner_of("XY\nZ")};
    logw::Banner out{};
    REQUIRE(logw::join_banners(picture, text, logw::BannerLayout::kRight, out) == takt::Status::kOk);
    CHECK(same_lines(out, {"abcd  XY", "      Z"}));
    CHECK(out.columns == 8U);
    REQUIRE(logw::join_banners(picture, text, logw::BannerLayout::kBelow, out) == takt::Status::kOk);
    CHECK(same_lines(out, {"abcd", " XY", " Z"}));
    CHECK(out.columns == 4U);
    REQUIRE(logw::join_banners(picture, text, logw::BannerLayout::kAbove, out) == takt::Status::kOk);
    CHECK(same_lines(out, {" XY", " Z", "abcd"}));

    // The shorter part is centred beside the taller one; a blank picture line stays empty.
    const logw::Banner tall{banner_of("p\n\nr")};
    REQUIRE(logw::join_banners(tall, banner_of("T"), logw::BannerLayout::kRight, out) == takt::Status::kOk);
    CHECK(same_lines(out, {"p", "   T", "r"}));
    CHECK(out.columns == 4U);
    // A wide text: the picture is centred over it.
    REQUIRE(logw::join_banners(banner_of("ab"), banner_of("WXYZ12"), logw::BannerLayout::kBelow, out) ==
            takt::Status::kOk);
    CHECK(same_lines(out, {"  ab", "WXYZ12"}));
}

TEST_CASE(banner_join_with_an_empty_part_and_above_the_limits) {
    const logw::Banner picture{banner_of("abcd")};
    logw::Banner out{};
    REQUIRE(logw::join_banners(logw::Banner{}, picture, logw::BannerLayout::kRight, out) == takt::Status::kOk);
    CHECK(same_lines(out, {"abcd"}));
    REQUIRE(logw::join_banners(picture, logw::Banner{}, logw::BannerLayout::kBelow, out) == takt::Status::kOk);
    CHECK(same_lines(out, {"abcd"}));

    const logw::Banner wide{banner_of(std::string(300U, 'a'))};
    const logw::Banner text{banner_of(std::string(200U, 'b'))};
    CHECK(logw::join_banners(wide, text, logw::BannerLayout::kRight, out) == takt::Status::kResourceLimit);
    CHECK(same_lines(out, {"abcd"}));  // Untouched.
    std::string forty{};
    for (std::uint32_t i{0U}; i < 40U; ++i) {
        forty.append("x\n");
    }
    const logw::Banner tall{banner_of(forty)};
    CHECK(logw::join_banners(tall, tall, logw::BannerLayout::kBelow, out) == takt::Status::kResourceLimit);
    REQUIRE(logw::join_banners(tall, tall, logw::BannerLayout::kRight, out) == takt::Status::kOk);
    CHECK(out.lines.size() == 40U);
}
