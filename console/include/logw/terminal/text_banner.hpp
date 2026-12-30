/// @file text_banner.hpp
/// @brief A banner from a text (`--banner-text`, `banner-text` in logwerk-gui's settings), in one of four styles:
///        logwerk's own (the style of the built-in "LOGWERK", view/text_banner.hpp), or through letterwerk's library
///        its 5 × 7 font in half blocks, the same font one character per dot, or a FIGlet font the user supplies.

#ifndef LOGW_TERMINAL_TEXT_BANNER_HPP
#define LOGW_TERMINAL_TEXT_BANNER_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "logw/view/banner.hpp"
#include "takt/core/status.hpp"

namespace logw {

enum class BannerFont : std::uint8_t {
    kLogwerk,  ///< "logwerk": logwerk's 4 × 6 font in half blocks, 3 rows a line, as the built-in banner (the default)
    kBlock,    ///< "block": letterwerk's 5 × 7 font in half blocks, 4 rows a line
    kBig,      ///< "big": letterwerk's 5 × 7 font, one cell per dot drawn with the ink character, 7 rows a line
    kFiglet,   ///< a FIGlet font file (.flf) the user supplies (letterwerk reads it; none is shipped)
};

struct TextBannerSettings final {
    std::string text{};
    BannerFont font{BannerFont::kLogwerk};
    std::string figlet_path{};  ///< kFiglet: the font file
    std::uint32_t spacing{1U};  ///< blank columns between letters, 0 … 8 (not used by kFiglet)
    std::string ink{"#"};       ///< kBig: the character of a dot (one UTF-8 character, not a space or a control)
};

/// Reads a font setting: "logwerk", "block" or "big" (any ASCII case) choose those; anything else is the path of a
/// FIGlet font (kFiglet, figlet_path = @p value).
/// @return kOk; kInvalidArgument for an empty value.
[[nodiscard]] takt::Status parse_banner_font(std::string_view value, TextBannerSettings& settings) noexcept;

/// Whether @p ink is one UTF-8 character that is not a space or a control character.
[[nodiscard]] bool valid_banner_ink(std::string_view ink) noexcept;

/// Draws settings.text as a banner (its lines separated by '\n' or by the two characters '\' 'n'):
/// - kLogwerk: render_text_banner(text, spacing) (view/text_banner.hpp).
/// - kBlock, kBig: letterwerk's render_banner() with compact (kBlock) or the ink (kBig), and the spacing.
/// - kFiglet: letterwerk's FigletFont::load_file(figlet_path) and render_figlet().
/// letterwerk's results become text without colour (write_text(), trailing blanks trimmed) and then parse_banner().
/// @return kOk and @p banner replaced; kNotSupported for kBlock, kBig and kFiglet in a build without letterwerk
///         (LOGW_PICTURES); kInvalidArgument for an invalid ink, empty text, or a text letterwerk refuses; the font
///         file's errors (kNotFound, …); the limits of render_text_banner() and parse_banner().
[[nodiscard]] takt::Status make_text_banner(const TextBannerSettings& settings, Banner& banner) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_TEXT_BANNER_HPP
