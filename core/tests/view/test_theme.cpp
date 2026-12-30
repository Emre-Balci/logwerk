#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/view/theme.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using logw::ThemeColor;
using logw::ThemeRgb;

ThemeRgb color_of(const logw::Appearance& look, const ThemeColor element) {
    return look.colors[static_cast<std::size_t>(element)];
}

bool same(const logw::Appearance& a, const logw::Appearance& b) {
    return (a.name == b.name) && (a.colors == b.colors) && (a.font == b.font) && (a.font_size == b.font_size);
}

takt::Status parse(const std::string_view text, logw::Appearance& look, std::size_t& line) {
    return logw::parse_appearance(text, look, line);
}

}  // namespace

TEST_CASE(theme_builtins_and_keys) {
    REQUIRE(logw::builtin_theme_count() == 7U);
    CHECK(logw::builtin_theme(0U).name == "Dark");
    CHECK(logw::find_builtin_theme("midnight") == &logw::builtin_theme(3U));
    CHECK(logw::find_builtin_theme("HIGH CONTRAST") != nullptr);
    CHECK(logw::find_builtin_theme("Monokai") == nullptr);
    CHECK(logw::theme_color_key(ThemeColor::kBackground) == "background");
    CHECK(logw::theme_color_key(ThemeColor::kFatal) == "fatal");
    CHECK(logw::level_theme_color(logw::Level::kWarn) == ThemeColor::kWarn);
    // Every built-in theme's text stands out from its background, and its names differ.
    for (std::size_t i{0U}; i < logw::builtin_theme_count(); ++i) {
        const logw::ThemeColors& colors{logw::builtin_theme(i).colors};
        const ThemeRgb background{colors[static_cast<std::size_t>(ThemeColor::kBackground)]};
        const ThemeRgb text{colors[static_cast<std::size_t>(ThemeColor::kText)]};
        const int contrast{(static_cast<int>(text.r) + text.g + text.b) -
                           (static_cast<int>(background.r) + background.g + background.b)};
        CHECK((contrast > 300) || (contrast < -300));
        for (std::size_t j{i + 1U}; j < logw::builtin_theme_count(); ++j) {
            CHECK(logw::builtin_theme(i).name != logw::builtin_theme(j).name);
        }
    }
    const logw::Appearance dark{logw::appearance_of(logw::builtin_theme(0U))};
    CHECK(dark.name == "Dark");
    CHECK(dark.font.empty());
    CHECK(dark.font_size == logw::kDefaultFontSize);
}

TEST_CASE(theme_parse_starts_from_the_named_theme) {
    const logw::ThemeColors& dark{logw::builtin_theme(0U).colors};
    const logw::ThemeColors& midnight{logw::find_builtin_theme("Midnight")->colors};
    logw::Appearance look{};
    std::size_t line{9U};
    REQUIRE(parse("", look, line) == takt::Status::kOk);
    CHECK(line == 0U);
    CHECK(look.name == "Dark");
    CHECK(look.colors == dark);
    CHECK(look.font.empty());
    CHECK(look.font_size == 16U);
    REQUIRE(parse("name = Midnight", look, line) == takt::Status::kOk);
    CHECK(look.colors == midnight);
    REQUIRE(parse("name = midnight", look, line) == takt::Status::kOk);
    CHECK(look.name == "midnight");
    CHECK(look.colors == midnight);
    REQUIRE(parse("name = My own\ncolor.warn = #FF8800", look, line) == takt::Status::kOk);
    CHECK(look.name == "My own");
    CHECK((color_of(look, ThemeColor::kWarn) == ThemeRgb{255U, 136U, 0U}));
    CHECK((color_of(look, ThemeColor::kText) == dark[static_cast<std::size_t>(ThemeColor::kText)]));
    REQUIRE(parse("color.accent = #0a0B0c", look, line) == takt::Status::kOk);
    CHECK((color_of(look, ThemeColor::kAccent) == ThemeRgb{10U, 11U, 12U}));
    REQUIRE(parse("# c\n\n  color.dim   =   #010203  \r\n", look, line) == takt::Status::kOk);
    CHECK((color_of(look, ThemeColor::kDim) == ThemeRgb{1U, 2U, 3U}));
}

TEST_CASE(theme_parse_font) {
    logw::Appearance look{};
    std::size_t line{0U};
    REQUIRE(parse("font = C:/Windows/Fonts/consola.ttf\nfont-size = 20", look, line) == takt::Status::kOk);
    CHECK(look.font == "C:/Windows/Fonts/consola.ttf");
    CHECK(look.font_size == 20U);
    REQUIRE(parse("font =", look, line) == takt::Status::kOk);
    CHECK(look.font.empty());
    CHECK(parse("font-size = 8", look, line) == takt::Status::kOk);
    CHECK(parse("font-size = 48", look, line) == takt::Status::kOk);
    CHECK(parse("font-size = 7", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("font-size = 49", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("font-size = 1x", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("font-size =", look, line) == takt::Status::kInvalidArgument);
}

TEST_CASE(theme_parse_errors_leave_the_appearance) {
    logw::Appearance look{};
    std::size_t line{0U};
    REQUIRE(parse("name = Paper", look, line) == takt::Status::kOk);
    const logw::Appearance before{look};
    CHECK(parse("name = Paper\ncolor.background = #ffffff\ncolor.TEXT = #000000", look, line) ==
          takt::Status::kInvalidArgument);
    CHECK(line == 3U);
    for (const std::string_view bad : {"#12345", "#1234567", "123456", "#12345G", "#"}) {
        CHECK(parse("color.text = " + std::string{bad}, look, line) == takt::Status::kInvalidArgument);
        CHECK(line == 1U);
    }
    CHECK(parse("color.purple = #000000", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("shape = round", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("name =", look, line) == takt::Status::kInvalidArgument);
    CHECK(parse("name = a\nname = b", look, line) == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(parse("color.info = #000000\ncolor.info = #111111", look, line) == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(parse("name = " + std::string(65U, 'x'), look, line) == takt::Status::kResourceLimit);
    CHECK(line == 1U);
    CHECK(parse("name = " + std::string(64U, 'x'), look, line) == takt::Status::kOk);
    look = before;
    CHECK(parse(std::string(logw::kMaxThemeFileBytes + 1U, '#'), look, line) == takt::Status::kResourceLimit);
    CHECK(line == 0U);
    CHECK(same(look, before));
}

TEST_CASE(theme_format_and_round_trip) {
    std::string text{};
    logw::format_appearance(logw::appearance_of(logw::builtin_theme(0U)), text);
    CHECK(text ==
          "# logwerk theme\nname = Dark\nfont-size = 16\ncolor.background = #0A0D14\ncolor.text = #E4E8F1\n"
          "color.dim = #7C869B\ncolor.frame = #182033\ncolor.accent = #5B8CFF\ncolor.border = #262F45\n"
          "color.trace = #7C869B\ncolor.debug = #55CFE0\ncolor.info = #52D98A\ncolor.warn = #F5C842\n"
          "color.error = #FF5D6E\ncolor.fatal = #E0244F\n");
    logw::Appearance own{logw::appearance_of(logw::builtin_theme(4U))};
    own.name = "Mine";
    own.font = "f.ttf";
    own.font_size = 30U;
    own.colors[2U] = ThemeRgb{1U, 2U, 3U};
    std::string own_text{"already here\n"};
    logw::format_appearance(own, own_text);
    CHECK(own_text.find("already here\n# logwerk theme\nname = Mine\nfont = f.ttf\nfont-size = 30\n") == 0U);
    for (std::size_t i{0U}; i <= logw::builtin_theme_count(); ++i) {
        const logw::Appearance original{(i < logw::builtin_theme_count()) ? logw::appearance_of(logw::builtin_theme(i))
                                                                          : own};
        std::string written{};
        logw::format_appearance(original, written);
        logw::Appearance back{};
        std::size_t line{0U};
        REQUIRE(logw::parse_appearance(written, back, line) == takt::Status::kOk);
        CHECK(same(back, original));
    }
}

// Found by the fuzzer: a carriage return at the end of a value was kept, and lost when the file was read again.
TEST_CASE(theme_carriage_returns_are_blanks) {
    logw::Appearance appearance{};
    std::size_t line{0U};
    REQUIRE(logw::parse_appearance("\t\tname=na\r\t", appearance, line) == takt::Status::kOk);
    CHECK(appearance.name == "na");
    std::string text{};
    logw::format_appearance(appearance, text);
    logw::Appearance again{};
    REQUIRE(logw::parse_appearance(text, again, line) == takt::Status::kOk);
    CHECK(same(again, appearance));
}

TEST_CASE(theme_files) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::Appearance own{logw::appearance_of(logw::builtin_theme(5U))};
    own.font = "x.ttf";
    const std::string path{directory.entry("sub/dir/look.conf")};
    REQUIRE(logw::save_appearance(path.c_str(), own) == takt::Status::kOk);
    logw::Appearance back{};
    std::size_t line{0U};
    REQUIRE(logw::load_appearance(path.c_str(), back, line) == takt::Status::kOk);
    CHECK(same(back, own));
    CHECK(logw::load_appearance(directory.entry("missing.conf").c_str(), back, line) == takt::Status::kNotFound);
    CHECK(line == 0U);
    const std::string broken{"name = x\ncolor.text = nope\n"};
    const std::string broken_path{directory.entry("broken.conf")};
    REQUIRE(takt::is_ok(takt::write_file(
        broken_path.c_str(),
        takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(broken.data()), broken.size()}, 0x1A4U)));
    CHECK(logw::load_appearance(broken_path.c_str(), back, line) == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(logw::save_appearance(nullptr, own) == takt::Status::kInvalidArgument);
}
