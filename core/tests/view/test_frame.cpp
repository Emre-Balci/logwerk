#include "logw/view/frame.hpp"
#include "test_framework.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kCjk3{"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"};
constexpr std::string_view kFirstCjk{"\xe6\x97\xa5"};
constexpr std::string_view kThreeMarks{"\xcc\x81\xcc\x81\xcc\x81"};

[[nodiscard]] logw::Style red_style() noexcept {
    logw::Style style{};
    style.foreground = logw::Color::kRed;
    return style;
}

[[nodiscard]] bool resize_frame(logw::Frame& frame, const std::uint32_t columns, const std::uint32_t rows) noexcept {
    return frame.resize(logw::Size{columns, rows}) == takt::Status::kOk;
}

}  // namespace

TEST_CASE(frame_blank_cell) {
    const logw::Cell cell{};
    CHECK(cell.bytes[0] == ' ');
    CHECK(cell.length == 1U);
    CHECK(cell.width == 1U);
    CHECK(cell.style == logw::kPlainStyle);
}

TEST_CASE(frame_resize) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 2U, 1U));
    REQUIRE(frame.put(0U, 0U, "hi", logw::kPlainStyle, 2U) == 2U);

    CHECK(frame.resize(logw::Size{1001U, 1U}) == takt::Status::kInvalidArgument);
    CHECK(frame.size().columns == 2U);
    CHECK(frame.size().rows == 1U);
    CHECK(frame.row_text(0U) == "hi");

    CHECK(frame.resize(logw::Size{1U, 1001U}) == takt::Status::kInvalidArgument);
    CHECK(frame.size().columns == 2U);
    CHECK(frame.size().rows == 1U);
    CHECK(frame.row_text(0U) == "hi");

    CHECK(frame.resize(logw::Size{0U, 0U}) == takt::Status::kOk);
    CHECK(frame.size().columns == 0U);
    CHECK(frame.size().rows == 0U);

    CHECK(frame.resize(logw::Size{3U, 2U}) == takt::Status::kOk);
    CHECK(frame.size().columns == 3U);
    CHECK(frame.size().rows == 2U);
    CHECK(frame.row_text(0U) == "   ");
    CHECK(frame.row_text(1U) == "   ");
}

TEST_CASE(frame_put_plain_and_limits) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 5U, 1U));
    const logw::Style red{red_style()};

    CHECK(frame.put(0U, 0U, "abc", red, 10U) == 3U);
    CHECK(frame.row_text(0U) == "abc  ");
    CHECK(frame.at(0U, 0U).style == red);
    CHECK(frame.at(3U, 0U).style == logw::kPlainStyle);

    CHECK(frame.put(0U, 0U, "abcdef", logw::kPlainStyle, 2U) == 2U);
    CHECK(frame.row_text(0U) == "abc  ");

    CHECK(frame.put(3U, 0U, "xyz", logw::kPlainStyle, 10U) == 2U);
    CHECK(frame.row_text(0U) == "abcxy");
    CHECK(frame.at(4U, 0U).length == 1U);
    CHECK(frame.at(4U, 0U).bytes[0] == 'y');

    CHECK(frame.put(5U, 0U, "x", logw::kPlainStyle, 10U) == 0U);
    CHECK(frame.put(0U, 1U, "x", logw::kPlainStyle, 10U) == 0U);
    CHECK(frame.put(0U, 0U, "", logw::kPlainStyle, 10U) == 0U);
    CHECK(frame.put(0U, 0U, "x", logw::kPlainStyle, 0U) == 0U);
    CHECK(frame.put(4U, 0U, kFirstCjk, logw::kPlainStyle, 10U) == 0U);
    CHECK(frame.row_text(0U) == "abcxy");
}

TEST_CASE(frame_put_wide) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 5U, 1U));

    CHECK(frame.put(0U, 0U, kCjk3, logw::kPlainStyle, 5U) == 4U);
    CHECK(frame.at(0U, 0U).width == 2U);
    CHECK(frame.at(1U, 0U).width == 0U);
    CHECK(frame.at(1U, 0U).length == 0U);
    CHECK(frame.row_text(0U) == "\xe6\x97\xa5\xe6\x9c\xac ");

    logw::Frame narrow{};
    REQUIRE(resize_frame(narrow, 5U, 1U));
    CHECK(narrow.put(0U, 0U, "a\xe6\x97\xa5", logw::kPlainStyle, 2U) == 1U);
    CHECK(narrow.row_text(0U) == "a    ");
}

TEST_CASE(frame_put_combining_marks) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 5U, 1U));

    CHECK(frame.put(0U, 0U, "e\xcc\x81x", logw::kPlainStyle, 5U) == 2U);
    CHECK(frame.at(0U, 0U).length == 3U);
    CHECK(frame.row_text(0U) == "e\xcc\x81x   ");

    logw::Frame leading_mark{};
    REQUIRE(resize_frame(leading_mark, 5U, 1U));
    CHECK(leading_mark.put(0U, 0U,
                           "\xcc\x81"
                           "a",
                           logw::kPlainStyle, 5U) == 1U);
    CHECK(leading_mark.row_text(0U) == "a    ");

    logw::Frame built{};
    REQUIRE(resize_frame(built, 5U, 1U));
    const std::string text{std::string{kFirstCjk} + std::string{kThreeMarks}};
    CHECK(built.put(0U, 0U, text, logw::kPlainStyle, 5U) == 2U);
    CHECK(built.at(0U, 0U).length == 7U);
    CHECK(built.at(0U, 0U).width == 2U);
    CHECK(built.at(1U, 0U).width == 0U);
    CHECK(built.row_text(0U) == "\xe6\x97\xa5\xcc\x81\xcc\x81   ");
}

TEST_CASE(frame_put_overwrites_half_of_wide_character) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 5U, 1U));
    REQUIRE(frame.put(0U, 0U, kFirstCjk, logw::kPlainStyle, 5U) == 2U);

    CHECK(frame.put(1U, 0U, "x", logw::kPlainStyle, 5U) == 1U);
    CHECK(frame.at(0U, 0U).bytes[0] == ' ');
    CHECK(frame.at(0U, 0U).length == 1U);
    CHECK(frame.at(0U, 0U).width == 1U);
    CHECK(frame.at(1U, 0U).bytes[0] == 'x');
    CHECK(frame.row_text(0U) == " x   ");

    logw::Frame left_half{};
    REQUIRE(resize_frame(left_half, 5U, 1U));
    REQUIRE(left_half.put(0U, 0U, kFirstCjk, logw::kPlainStyle, 5U) == 2U);
    CHECK(left_half.put(0U, 0U, "y", logw::kPlainStyle, 5U) == 1U);
    CHECK(left_half.at(1U, 0U).bytes[0] == ' ');
    CHECK(left_half.at(1U, 0U).length == 1U);
    CHECK(left_half.at(1U, 0U).width == 1U);
    CHECK(left_half.row_text(0U) == "y    ");
}

TEST_CASE(frame_clear) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 3U, 2U));
    REQUIRE(frame.put(0U, 0U, "a", red_style(), 3U) == 1U);
    REQUIRE(frame.put(1U, 0U, kFirstCjk, red_style(), 2U) == 2U);
    REQUIRE(frame.put(0U, 1U, "z", red_style(), 3U) == 1U);

    frame.clear();
    CHECK(frame.size().columns == 3U);
    CHECK(frame.size().rows == 2U);
    CHECK(frame.row_text(0U) == "   ");
    CHECK(frame.row_text(1U) == "   ");
    CHECK(frame.at(0U, 0U).style == logw::kPlainStyle);
    CHECK(frame.at(1U, 0U).width == 1U);
    CHECK(frame.at(1U, 0U).length == 1U);
    CHECK(frame.at(2U, 0U).width == 1U);
    CHECK(frame.at(2U, 0U).length == 1U);
}

TEST_CASE(frame_encode_ansi_example) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 3U, 1U));
    REQUIRE(frame.put(0U, 0U, "a", red_style(), 3U) == 1U);
    REQUIRE(frame.put(1U, 0U, "b", logw::kPlainStyle, 3U) == 1U);

    logw::EncodeOptions options{};
    CHECK(options.color == logw::ColorMode::kAnsi16);
    std::string out{"junk"};
    logw::encode_frame(frame, options, out);
    CHECK(out == "\x1b[1;1H\x1b[0;31ma\x1b[0mb \x1b[0m");
}

TEST_CASE(frame_encode_no_color) {
    logw::Frame frame{};
    REQUIRE(resize_frame(frame, 3U, 1U));
    REQUIRE(frame.put(0U, 0U, "a", red_style(), 3U) == 1U);
    REQUIRE(frame.put(1U, 0U, "b", logw::kPlainStyle, 3U) == 1U);

    logw::EncodeOptions options{};
    options.color = logw::ColorMode::kNone;
    std::string out{"junk"};
    logw::encode_frame(frame, options, out);
    CHECK(out == "\x1b[1;1Hab ");

    options.clear_screen = true;
    out = "junk";
    logw::encode_frame(frame, options, out);
    CHECK(out == "\x1b[2J\x1b[1;1Hab ");
}

TEST_CASE(frame_encode_ansi_colors) {
    logw::Frame shared{};
    REQUIRE(resize_frame(shared, 3U, 1U));
    REQUIRE(shared.put(0U, 0U, "ab", red_style(), 3U) == 2U);
    REQUIRE(shared.put(2U, 0U, "c", logw::kPlainStyle, 3U) == 1U);
    std::string out{"junk"};
    logw::encode_frame(shared, logw::EncodeOptions{}, out);
    CHECK(out == "\x1b[1;1H\x1b[0;31mab\x1b[0mc\x1b[0m");

    logw::Frame attributes{};
    REQUIRE(resize_frame(attributes, 1U, 1U));
    const logw::Style yellow_on_red{logw::Color::kYellow, logw::Color::kRed, true, true};
    REQUIRE(attributes.put(0U, 0U, "x", yellow_on_red, 1U) == 1U);
    out = "junk";
    logw::encode_frame(attributes, logw::EncodeOptions{}, out);
    CHECK(out == "\x1b[1;1H\x1b[0;1;2;33;41mx\x1b[0m");

    logw::Frame bright{};
    REQUIRE(resize_frame(bright, 1U, 1U));
    const logw::Style bright_red_on_bright_black{logw::Color::kBrightRed, logw::Color::kBrightBlack, false, false};
    REQUIRE(bright.put(0U, 0U, "x", bright_red_on_bright_black, 1U) == 1U);
    out = "junk";
    logw::encode_frame(bright, logw::EncodeOptions{}, out);
    CHECK(out == "\x1b[1;1H\x1b[0;91;100mx\x1b[0m");
}

TEST_CASE(frame_encode_blank_and_wide) {
    logw::Frame blank{};
    REQUIRE(resize_frame(blank, 2U, 2U));
    logw::EncodeOptions options{};
    options.color = logw::ColorMode::kNone;
    std::string out{"junk"};
    logw::encode_frame(blank, options, out);
    CHECK(out == "\x1b[1;1H  \x1b[2;1H  ");

    logw::Frame wide{};
    REQUIRE(resize_frame(wide, 2U, 1U));
    REQUIRE(wide.put(0U, 0U, kFirstCjk, logw::kPlainStyle, 2U) == 2U);
    out = "junk";
    logw::encode_frame(wide, options, out);
    CHECK(out == "\x1b[1;1H\xe6\x97\xa5");
}

TEST_CASE(frame_encode_empty) {
    logw::Frame frame{};
    std::string out{"junk"};
    logw::encode_frame(frame, logw::EncodeOptions{}, out);
    CHECK(out.empty());

    logw::EncodeOptions options{};
    options.clear_screen = true;
    out = "junk";
    logw::encode_frame(frame, options, out);
    CHECK(out == "\x1b[2J");
}
