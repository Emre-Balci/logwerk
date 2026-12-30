/// @file text_banner.hpp
/// @brief A banner made from a text, in the style of the built-in "LOGWERK" banner: big letters of a small font drawn
///        for this project, 4 × 6 dots (a few letters narrower or wider), two dot rows per cell with half blocks
///        ('▀', '▄', '█'), so each line of text is 3 rows tall. default_banner() is render_text_banner("LOGWERK", 1).

#ifndef LOGW_VIEW_TEXT_BANNER_HPP
#define LOGW_VIEW_TEXT_BANNER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "logw/view/banner.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Dot rows of a letter, and cell rows of one line of text.
inline constexpr std::uint32_t kTextFontDots{6U};
inline constexpr std::uint32_t kTextBannerRowsPerLine{3U};

/// Limits of render_text_banner().
inline constexpr std::uint32_t kMaxTextBannerSpacing{8U};
inline constexpr std::size_t kMaxBannerTextBytes{256U};

/// The dots of one letter of the font: kTextFontDots rows from the top, each a string of '.' (off) and 'X' (on),
/// all of the same length (the letter's width, 1 to 5).
struct TextGlyph final {
    char32_t code_point{U' '};
    std::array<std::string_view, kTextFontDots> rows{};
};

/// The letter of @p code_point: A–Z (a–z drawn as A–Z), 0–9, the space and ! " # % & ' ( ) * + , - . / : < = > ? @
/// [ ] _; the Turkish letters Ç Ğ İ Ö Ş Ü (and ç ğ ı i ö ş ü) drawn as C G I O S U; any other code point as '?'.
[[nodiscard]] const TextGlyph& text_glyph(char32_t code_point) noexcept;

/// Draws @p text as a banner:
/// - Lines are separated by '\n', or by the two characters '\' 'n' (as a settings file or a command line can write
///   it); a final separator adds no line. Each line is drawn letter by letter with text_glyph(), left-aligned, with
///   @p spacing blank columns between letters; lines are separated by one blank row.
/// - A cell row r of a line holds dot rows 2r and 2r + 1: both on '█', the upper only '▀', the lower only '▄',
///   neither a space.
/// - The rows are then given to parse_banner(): trailing spaces are removed, blank rows at the top and bottom are
///   dropped, and the banner's limits apply.
/// - Bytes that are not valid UTF-8 are drawn as '?' (decode_utf8() gives U+FFFD for them).
/// @return kOk and @p banner replaced; kInvalidArgument for text that is empty or only spaces and separators, a
///         control character other than '\n', or spacing above kMaxTextBannerSpacing;
///         kResourceLimit for text longer than kMaxBannerTextBytes or a banner above the limits of parse_banner().
///         On error @p banner is left untouched.
[[nodiscard]] takt::Status render_text_banner(std::string_view text, std::uint32_t spacing, Banner& banner) noexcept;

}  // namespace logw

#endif  // LOGW_VIEW_TEXT_BANNER_HPP
