/// @file text_banner.cpp
/// @brief Banners from text in the style of "LOGWERK": see text_banner.hpp. The font is drawn for this project.

#include "logw/view/text_banner.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "logw/text/width.hpp"

namespace logw {
namespace {

// The font: 'X' is a dot that is on. Most letters are 4 dots wide; L, M, T, W, Y and # are 5, the narrow signs
// 1 to 3. The letters of "LOGWERK" are those of the built-in banner (banner.hpp), dot for dot.
constexpr std::array<TextGlyph, 66U> kFont{{
    {U' ', {{"...", "...", "...", "...", "...", "..."}}},
    {U'A', {{".XX.", "X..X", "X..X", "XXXX", "X..X", "X..X"}}},
    {U'B', {{"XXX.", "X..X", "XXX.", "X..X", "X..X", "XXX."}}},
    {U'C', {{".XXX", "X...", "X...", "X...", "X...", ".XXX"}}},
    {U'D', {{"XXX.", "X..X", "X..X", "X..X", "X..X", "XXX."}}},
    {U'E', {{"XXXX", "X...", "XXX.", "X...", "X...", "XXXX"}}},
    {U'F', {{"XXXX", "X...", "XXX.", "X...", "X...", "X..."}}},
    {U'G', {{".XXX", "X...", "X.XX", "X..X", "X..X", ".XX."}}},
    {U'H', {{"X..X", "X..X", "XXXX", "X..X", "X..X", "X..X"}}},
    {U'I', {{"XXX", ".X.", ".X.", ".X.", ".X.", "XXX"}}},
    {U'J', {{"...X", "...X", "...X", "...X", "X..X", ".XX."}}},
    {U'K', {{"X..X", "X.X.", "XX..", "X.X.", "X..X", "X..X"}}},
    {U'L', {{"X....", "X....", "X....", "X....", "X....", "XXXXX"}}},
    {U'M', {{"X...X", "XX.XX", "X.X.X", "X...X", "X...X", "X...X"}}},
    {U'N', {{"X..X", "XX.X", "X.XX", "X..X", "X..X", "X..X"}}},
    {U'O', {{".XX.", "X..X", "X..X", "X..X", "X..X", ".XX."}}},
    {U'P', {{"XXX.", "X..X", "X..X", "XXX.", "X...", "X..."}}},
    {U'Q', {{".XX.", "X..X", "X..X", "X..X", "X.X.", ".X.X"}}},
    {U'R', {{"XXX.", "X..X", "XXX.", "X..X", "X..X", "X..X"}}},
    {U'S', {{".XXX", "X...", ".XX.", "...X", "...X", "XXX."}}},
    {U'T', {{"XXXXX", "..X..", "..X..", "..X..", "..X..", "..X.."}}},
    {U'U', {{"X..X", "X..X", "X..X", "X..X", "X..X", ".XX."}}},
    {U'V', {{"X..X", "X..X", "X..X", "X..X", ".XX.", ".XX."}}},
    {U'W', {{"X...X", "X...X", "X...X", "X.X.X", "XX.XX", "X...X"}}},
    {U'X', {{"X..X", "X..X", ".XX.", ".XX.", "X..X", "X..X"}}},
    {U'Y', {{"X...X", "X...X", ".X.X.", "..X..", "..X..", "..X.."}}},
    {U'Z', {{"XXXX", "...X", "..X.", ".X..", "X...", "XXXX"}}},
    {U'0', {{".XX.", "X..X", "X.XX", "XX.X", "X..X", ".XX."}}},
    {U'1', {{".X.", "XX.", ".X.", ".X.", ".X.", "XXX"}}},
    {U'2', {{".XX.", "X..X", "...X", "..X.", ".X..", "XXXX"}}},
    {U'3', {{"XXX.", "...X", ".XX.", "...X", "...X", "XXX."}}},
    {U'4', {{"X..X", "X..X", "XXXX", "...X", "...X", "...X"}}},
    {U'5', {{"XXXX", "X...", "XXX.", "...X", "...X", "XXX."}}},
    {U'6', {{".XX.", "X...", "XXX.", "X..X", "X..X", ".XX."}}},
    {U'7', {{"XXXX", "...X", "..X.", ".X..", ".X..", ".X.."}}},
    {U'8', {{".XX.", "X..X", ".XX.", "X..X", "X..X", ".XX."}}},
    {U'9', {{".XX.", "X..X", "X..X", ".XXX", "...X", ".XX."}}},
    {U'!', {{"X", "X", "X", "X", ".", "X"}}},
    {U'"', {{"X.X", "X.X", "...", "...", "...", "..."}}},
    {U'#', {{".X.X.", "XXXXX", ".X.X.", "XXXXX", ".X.X.", "....."}}},
    {U'%', {{"X..X", "...X", "..X.", ".X..", "X...", "X..X"}}},
    {U'&', {{".X..", "X.X.", ".X..", "X.XX", "X..X", ".XX."}}},
    {U'\'', {{"X", "X", ".", ".", ".", "."}}},
    {U'(', {{".X", "X.", "X.", "X.", "X.", ".X"}}},
    {U')', {{"X.", ".X", ".X", ".X", ".X", "X."}}},
    {U'*', {{"...", "X.X", ".X.", "X.X", "...", "..."}}},
    {U'+', {{"...", ".X.", "XXX", ".X.", "...", "..."}}},
    {U',', {{"..", "..", "..", "..", ".X", "X."}}},
    {U'-', {{"...", "...", "XXX", "...", "...", "..."}}},
    {U'.', {{".", ".", ".", ".", ".", "X"}}},
    {U'/', {{"...X", "...X", "..X.", ".X..", "X...", "X..."}}},
    {U':', {{".", "X", ".", ".", "X", "."}}},
    {U'<', {{"..X", ".X.", "X..", ".X.", "..X", "..."}}},
    {U'=', {{"...", "XXX", "...", "XXX", "...", "..."}}},
    {U'>', {{"X..", ".X.", "..X", ".X.", "X..", "..."}}},
    {U'?', {{".XX.", "X..X", "..X.", ".X..", "....", ".X.."}}},
    {U'@', {{".XX.", "X..X", "X.XX", "X.XX", "X...", ".XXX"}}},
    {U'[', {{"XX", "X.", "X.", "X.", "X.", "XX"}}},
    {U']', {{"XX", ".X", ".X", ".X", ".X", "XX"}}},
    {U'_', {{"....", "....", "....", "....", "....", "XXXX"}}},
    {U'|', {{"X", "X", "X", "X", "X", "X"}}},
    {U'^', {{".X.", "X.X", "...", "...", "...", "..."}}},
    {U'~', {{"....", ".X.X", "X.X.", "....", "....", "...."}}},
    {U'$', {{".XXX", "X.X.", ".XX.", "..XX", "..XX", "XXX."}}},
    {U';', {{"..", ".X", "..", "..", ".X", "X."}}},
    {U'\\', {{"X...", "X...", ".X..", "..X.", "...X", "...X"}}},
}};

/// The letter @p code_point is drawn as: a–z as A–Z, the Turkish letters as their base letters.
char32_t drawn_as(const char32_t code_point) noexcept {
    char32_t result{code_point};
    if ((code_point >= U'a') && (code_point <= U'z')) {
        result = code_point - U'a' + U'A';
    } else if ((code_point == U'Ç') || (code_point == U'ç')) {  // Ç ç
        result = U'C';
    } else if ((code_point == U'Ğ') || (code_point == U'ğ')) {  // Ğ ğ
        result = U'G';
    } else if ((code_point == U'İ') || (code_point == U'ı')) {  // İ ı
        result = U'I';
    } else if ((code_point == U'Ö') || (code_point == U'ö')) {  // Ö ö
        result = U'O';
    } else if ((code_point == U'Ş') || (code_point == U'ş')) {  // Ş ş
        result = U'S';
    } else if ((code_point == U'Ü') || (code_point == U'ü')) {  // Ü ü
        result = U'U';
    } else {
        // Drawn as itself (or as '?' when the font lacks it).
    }
    return result;
}

const TextGlyph& question_mark() noexcept {
    const TextGlyph* found{kFont.data()};
    for (const TextGlyph& glyph : kFont) {
        if (glyph.code_point == U'?') {
            found = &glyph;
        }
    }
    return *found;
}

/// The cells of one line of text, kTextBannerRowsPerLine rows of UTF-8.
void draw_line(const std::vector<char32_t>& letters, const std::uint32_t spacing,
               std::array<std::string, kTextBannerRowsPerLine>& rows) noexcept {
    constexpr std::string_view kUpper{"\xE2\x96\x80"};  // '▀'
    constexpr std::string_view kLower{"\xE2\x96\x84"};  // '▄'
    constexpr std::string_view kFull{"\xE2\x96\x88"};   // '█'
    for (std::size_t index{0U}; index < letters.size(); ++index) {
        const TextGlyph& glyph{text_glyph(letters[index])};
        const std::size_t width{glyph.rows[0U].size()};
        for (std::uint32_t row{0U}; row < kTextBannerRowsPerLine; ++row) {
            if (index > 0U) {
                rows[row].append(spacing, ' ');
            }
            const std::string_view upper{glyph.rows[std::size_t{2U} * row]};
            const std::string_view lower{glyph.rows[(std::size_t{2U} * row) + 1U]};
            for (std::size_t column{0U}; column < width; ++column) {
                const bool top{(column < upper.size()) && (upper[column] == 'X')};
                const bool bottom{(column < lower.size()) && (lower[column] == 'X')};
                if (top && bottom) {
                    rows[row].append(kFull);
                } else if (top) {
                    rows[row].append(kUpper);
                } else if (bottom) {
                    rows[row].append(kLower);
                } else {
                    rows[row].push_back(' ');
                }
            }
        }
    }
}

}  // namespace

const TextGlyph& text_glyph(const char32_t code_point) noexcept {
    const char32_t wanted{drawn_as(code_point)};
    const TextGlyph* found{nullptr};
    for (const TextGlyph& glyph : kFont) {
        if ((found == nullptr) && (glyph.code_point == wanted)) {
            found = &glyph;
        }
    }
    return (found != nullptr) ? *found : question_mark();
}

takt::Status render_text_banner(const std::string_view text, const std::uint32_t spacing, Banner& banner) noexcept {
    if (text.size() > kMaxBannerTextBytes) {
        return takt::Status::kResourceLimit;
    }
    if (spacing > kMaxTextBannerSpacing) {
        return takt::Status::kInvalidArgument;
    }
    // The text's lines, as code points; "\n" written as two characters separates lines too.
    std::vector<std::vector<char32_t>> lines(1U);
    bool has_letter{false};
    std::size_t position{0U};
    // Bounded: each round advances position by at least one byte.
    while (position < text.size()) {
        if ((text[position] == '\\') && ((position + 1U) < text.size()) && (text[position + 1U] == 'n')) {
            lines.emplace_back();
            position += 2U;
            continue;
        }
        const char32_t code_point{decode_utf8(text, position)};
        if (code_point == U'\n') {
            lines.emplace_back();
        } else if ((code_point < U' ') || (code_point == U'\x7F') ||
                   ((code_point >= U'\x80') && (code_point < U'\xA0'))) {
            return takt::Status::kInvalidArgument;
        } else {
            lines.back().push_back(code_point);
            has_letter = has_letter || (code_point != U' ');
        }
    }
    if ((lines.size() > 1U) && lines.back().empty()) {
        lines.pop_back();  // A final separator adds no line.
    }
    if (!has_letter) {
        return takt::Status::kInvalidArgument;
    }
    std::string drawn{};
    for (std::size_t index{0U}; index < lines.size(); ++index) {
        if (index > 0U) {
            drawn.push_back('\n');  // One blank row between two lines of text.
        }
        std::array<std::string, kTextBannerRowsPerLine> rows{};
        draw_line(lines[index], spacing, rows);
        for (const std::string& row : rows) {
            drawn.append(row);
            drawn.push_back('\n');
        }
    }
    return parse_banner(std::string_view{drawn}, banner);
}

}  // namespace logw
