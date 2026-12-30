/// @file width.hpp
/// @brief Terminal cells of UTF-8 text: how wide a character is, how wide a text is, and cutting a text to
///        a width.
///
/// A terminal shows most characters in one cell, East Asian wide characters and most emoji in two, and
/// combining marks in none (they sit on the previous character). The widths here follow the usual wcwidth()
/// rules, simplified to the ranges listed at cell_width(), so that the same text has the same width on every
/// platform (the C library's wcwidth() differs between glibc and Windows, and depends on the locale).
///
/// Every function here expects text that sanitize() produced (valid UTF-8, no controls). Given anything
/// else they still terminate and never read past the end: an invalid byte counts as one cell, like the U+FFFD
/// that sanitize() would have put there.

#ifndef LOGW_TEXT_WIDTH_HPP
#define LOGW_TEXT_WIDTH_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace logw {

/// The mark that fit() appends to a cut text: "…" (U+2026, 3 bytes, 1 cell).
inline constexpr std::string_view kEllipsis{"\xE2\x80\xA6"};

/// Decodes one code point of @p text at @p position and advances @p position past it.
/// A valid sequence (shortest form, no surrogates, at most U+10FFFF) gives its code point; anything else gives
/// U+FFFD and advances by exactly one byte.
/// @pre position < text.size()
/// @return the code point.
[[nodiscard]] char32_t decode_utf8(std::string_view text, std::size_t& position) noexcept;

/// Number of cells a code point takes:
/// - **0**: U+0000 and the combining and invisible ranges U+0300–U+036F, U+0483–U+0489, U+0591–U+05BD,
///   U+0610–U+061A, U+061C, U+064B–U+065F, U+0E31, U+0E34–U+0E3A, U+0E47–U+0E4E, U+1AB0–U+1AFF, U+1DC0–U+1DFF,
///   U+200B–U+200F, U+2028–U+202E, U+2060–U+206F, U+20D0–U+20FF, U+FE00–U+FE0F, U+FE20–U+FE2F, U+FEFF,
///   U+E0001, U+E0020–U+E007F, U+E0100–U+E01EF (the bidirectional controls and the line and paragraph
///   separators among them, which sanitize() removes);
/// - **2**: East Asian Wide and Fullwidth (Unicode 15): U+1100–U+115F, the emoji of U+2300–U+2BFF that are
///   Wide (U+231A–U+231B, U+2329–U+232A, U+23E9–U+23EC, U+23F0, U+23F3, U+25FD–U+25FE, U+2614–U+2615,
///   U+2648–U+2653, U+267F, U+2693, U+26A1, U+26AA–U+26AB, U+26BD–U+26BE, U+26C4–U+26C5, U+26CE, U+26D4,
///   U+26EA, U+26F2–U+26F3, U+26F5, U+26FA, U+26FD, U+2705, U+270A–U+270B, U+2728, U+274C, U+274E,
///   U+2753–U+2755, U+2757, U+2795–U+2797, U+27B0, U+27BF, U+2B1B–U+2B1C, U+2B50, U+2B55), U+2E80–U+303E,
///   U+3041–U+33FF, U+3400–U+4DBF, U+4E00–U+9FFF, U+A000–U+A4CF, U+AC00–U+D7A3, U+F900–U+FAFF, U+FE30–U+FE4F,
///   U+FF00–U+FF60, U+FFE0–U+FFE6, U+1F004, U+1F0CF, U+1F18E, U+1F191–U+1F19A, U+1F200–U+1F202,
///   U+1F210–U+1F23B, U+1F240–U+1F248, U+1F250–U+1F251, U+1F260–U+1F265, U+1F300–U+1F64F, U+1F680–U+1F6FF,
///   U+1F7E0–U+1F7EB, U+1F7F0, U+1F900–U+1F9FF, U+1FA70–U+1FAFF, U+20000–U+2FFFD, U+30000–U+3FFFD;
/// - **1**: everything else (control characters included: sanitize() has removed them).
/// The ranges are inclusive. The 0-width ranges are checked first.
///
/// The width is that of each code point alone: U+FE0F (variation selector 16, emoji presentation) counts 0 and
/// does not widen the character before it to 2 cells. Terminals disagree there (some draw U+2764 U+FE0F, a heart,
/// in 2 cells, others in 1), and a width that depended on the next code point would have to be followed by every
/// cut and by the frame's cells; a character that is Wide by itself (the ranges above) is 2 cells everywhere.
[[nodiscard]] std::uint32_t cell_width(char32_t code_point) noexcept;

/// @return the sum of cell_width() over the code points of @p text.
[[nodiscard]] std::size_t display_width(std::string_view text) noexcept;

/// Appends to @p out the longest start of @p text that fits in @p width cells, cut with kEllipsis when the
/// whole text does not fit, and returns the number of cells appended.
///
/// - If display_width(text) <= width: appends all of @p text.
/// - Otherwise, if width == 0: appends nothing.
/// - Otherwise: appends the first prefix_bytes(text, width - 1) bytes of @p text, then kEllipsis. A code point
///   is never split, and combining marks stay with their character (see prefix_bytes()). Because a 2-cell
///   character may not fit in the last cell, the result can be one cell narrower than @p width.
/// Examples (width → result): "abcdef", 6 → "abcdef" (6); "abcdef", 4 → "abc…" (4); "abcdef", 1 → "…" (1);
/// "日本語", 4 → "日…" (3); "日本語", 6 → "日本語" (6); "日本語", 5 → "日本…" (5).
/// @return the width of what was appended (<= width).
std::size_t fit(std::string_view text, std::size_t width, std::string& out) noexcept;

/// Byte length of the longest start of @p text whose width is at most @p width cells, without splitting a code
/// point; 0-width code points directly after that start are included (they belong to the last character).
/// Example: "éx" (e, combining acute, x) with width 1 → 3 (the e and its accent).
[[nodiscard]] std::size_t prefix_bytes(std::string_view text, std::size_t width) noexcept;

/// Cuts @p text to at most @p max_bytes bytes without splitting a UTF-8 sequence: the byte length of the
/// longest start of @p text of at most @p max_bytes bytes that ends at the end of a code point (as decode_utf8()
/// steps through it).
[[nodiscard]] std::size_t utf8_prefix_bytes(std::string_view text, std::size_t max_bytes) noexcept;

}  // namespace logw

#endif  // LOGW_TEXT_WIDTH_HPP
