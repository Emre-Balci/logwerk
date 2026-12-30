#include <cstddef>
#include <string>
#include <string_view>

#include "logw/view/banner.hpp"
#include "logw/view/text_banner.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

bool same_banner(const logw::Banner& a, const logw::Banner& b) {
    return (a.columns == b.columns) && (a.lines == b.lines);
}

logw::Banner text_banner(const std::string_view text, const std::uint32_t spacing = 1U) {
    logw::Banner banner{};
    static_cast<void>(logw::render_text_banner(text, spacing, banner));
    return banner;
}

}  // namespace

// "LOGWERK" in the font is the built-in banner, cell for cell: a text banner looks like the default one.
TEST_CASE(text_banner_logwerk_is_the_built_in_banner) {
    logw::Banner banner{};
    REQUIRE(logw::render_text_banner("LOGWERK", 1U, banner) == takt::Status::kOk);
    CHECK(same_banner(banner, logw::default_banner()));
    CHECK(same_banner(text_banner("logwerk"), logw::default_banner()));  // Lower case is drawn as upper case.
    CHECK(banner.lines.size() == logw::kTextBannerRowsPerLine);
}

TEST_CASE(text_banner_font_is_well_formed) {
    const std::string_view letters{" ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!\"#%&'()*+,-./:<=>?@[]_|^~$;\\"};
    for (const char letter : letters) {
        const logw::TextGlyph& glyph{logw::text_glyph(static_cast<char32_t>(letter))};
        CHECK(glyph.code_point == static_cast<char32_t>(letter));
        const std::size_t width{glyph.rows[0U].size()};
        CHECK((width >= 1U) && (width <= 5U));
        for (const std::string_view row : glyph.rows) {
            CHECK(row.size() == width);
            CHECK(row.find_first_not_of(".X") == std::string_view::npos);
        }
    }
    // Every letter differs from every other (but the space, which is blank).
    for (const char first : letters) {
        for (const char second : letters) {
            if ((first != second) && (first != ' ') && (second != ' ')) {
                CHECK(logw::text_glyph(static_cast<char32_t>(first)).rows !=
                      logw::text_glyph(static_cast<char32_t>(second)).rows);
            }
        }
    }
}

TEST_CASE(text_banner_letters_it_lacks) {
    CHECK(&logw::text_glyph(U'€') == &logw::text_glyph(U'?'));      // '€'
    CHECK(&logw::text_glyph(U'Ğ') == &logw::text_glyph(U'G'));      // 'Ğ'
    CHECK(&logw::text_glyph(U'ı') == &logw::text_glyph(U'I'));      // 'ı'
    CHECK(&logw::text_glyph(U'ş') == &logw::text_glyph(U'S'));      // 'ş'
    CHECK(same_banner(text_banner("\xC4\x9E"), text_banner("G")));  // "Ğ" as UTF-8
    CHECK(same_banner(text_banner("\xFF"), text_banner("?")));      // not UTF-8
}

TEST_CASE(text_banner_lines_and_spacing) {
    const logw::Banner two{text_banner("AB\nCD")};
    CHECK(two.lines.size() == 7U);  // 3 + a blank row + 3
    CHECK(two.lines[3U].empty());
    CHECK(same_banner(text_banner("AB\\nCD"), two));   // "\n" written as two characters
    CHECK(same_banner(text_banner("AB\nCD\n"), two));  // a final separator adds no line
    CHECK(text_banner("II", 0U).columns == 6U);
    CHECK(text_banner("II", 1U).columns == 7U);
    CHECK(text_banner("II", 8U).columns == 14U);
}

TEST_CASE(text_banner_errors_leave_the_banner) {
    logw::Banner banner{logw::default_banner()};
    CHECK(logw::render_text_banner("", 1U, banner) == takt::Status::kInvalidArgument);
    CHECK(logw::render_text_banner("   ", 1U, banner) == takt::Status::kInvalidArgument);
    CHECK(logw::render_text_banner("\\n", 1U, banner) == takt::Status::kInvalidArgument);
    CHECK(logw::render_text_banner("A\tB", 1U, banner) == takt::Status::kInvalidArgument);
    CHECK(logw::render_text_banner("A", 9U, banner) == takt::Status::kInvalidArgument);
    CHECK(logw::render_text_banner(std::string(logw::kMaxBannerTextBytes + 1U, 'A'), 1U, banner) ==
          takt::Status::kResourceLimit);
    // 100 letters of 4 columns and a gap: 500 columns, above a banner's 400.
    CHECK(logw::render_text_banner(std::string(100U, 'A'), 1U, banner) == takt::Status::kResourceLimit);
    CHECK(same_banner(banner, logw::default_banner()));
}
