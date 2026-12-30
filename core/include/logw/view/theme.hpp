/// @file theme.hpp
/// @brief Themes for logwerk-gui's look, in the manner of Notepad++'s Style Configurator: a theme names a colour for
///        each element (the background, the text, the fields, the accent, and each level), built-in themes are drawn
///        for this project, and themes and the user's choice (with a font) are kept in small text files.
///
/// A theme or appearance file (parse_appearance()):
/// @code
///   # logwerk theme
///   name             = Midnight
///   font             = C:/Windows/Fonts/consola.ttf
///   font-size        = 16
///   color.background = #0B1426
///   color.text       = #D6E2F5
///   color.warn       = #F2C94C
/// @endcode
/// Consumer side.

#ifndef LOGW_VIEW_THEME_HPP
#define LOGW_VIEW_THEME_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// The elements a theme colours.
enum class ThemeColor : std::uint8_t {
    kBackground,  ///< the window
    kText,        ///< text
    kDim,         ///< secondary text: times, hints, counts of 0
    kFrame,       ///< fields, boxes, tabs at rest
    kAccent,      ///< buttons, the selected tab, check marks, headers
    kBorder,      ///< separators, borders, scroll bars
    kTrace,       ///< the six levels' names (and ERROR's and FATAL's messages)
    kDebug,
    kInfo,
    kWarn,
    kError,
    kFatal,
};
inline constexpr std::size_t kThemeColorCount{12U};

struct ThemeRgb final {
    std::uint8_t r{0U};
    std::uint8_t g{0U};
    std::uint8_t b{0U};
};

[[nodiscard]] constexpr bool operator==(const ThemeRgb& a, const ThemeRgb& b) noexcept {
    return (a.r == b.r) && (a.g == b.g) && (a.b == b.b);
}

using ThemeColors = std::array<ThemeRgb, kThemeColorCount>;

/// The key of an element in a file, after "color.": "background", "text", "dim", "frame", "accent", "border",
/// "trace", "debug", "info", "warn", "error", "fatal" (in ThemeColor's order).
[[nodiscard]] std::string_view theme_color_key(ThemeColor color) noexcept;

/// The element of a level's colour: kTrace … kFatal.
[[nodiscard]] constexpr ThemeColor level_theme_color(const Level level) noexcept {
    return static_cast<ThemeColor>(static_cast<std::size_t>(ThemeColor::kTrace) + level_index(level));
}

/// The built-in themes (theme.cpp): "Dark" (the default, logwerk-gui's first look), "Light", "Black", "Midnight",
/// "Paper", "Forest", "High contrast". Drawn for this project.
struct BuiltinTheme final {
    std::string_view name;
    ThemeColors colors;
};
[[nodiscard]] std::size_t builtin_theme_count() noexcept;
/// @pre index < builtin_theme_count(). Index 0 is "Dark".
[[nodiscard]] const BuiltinTheme& builtin_theme(std::size_t index) noexcept;
/// The built-in theme named @p name (compared without regard to ASCII case), or nullptr.
[[nodiscard]] const BuiltinTheme* find_builtin_theme(std::string_view name) noexcept;

/// Limits of a theme or appearance file.
inline constexpr std::size_t kMaxThemeFileBytes{16384U};
inline constexpr std::size_t kMaxThemeNameBytes{64U};
inline constexpr std::uint32_t kMinFontSize{8U};
inline constexpr std::uint32_t kMaxFontSize{48U};
inline constexpr std::uint32_t kDefaultFontSize{16U};

/// A look: a theme's colours, the name it goes by, and a font.
struct Appearance final {
    std::string name{"Dark"};  ///< The theme's name (a built-in one, or a theme file's).
    ThemeColors colors{};      ///< The colours in use (they may differ from the named theme's: edited).
    std::string font;          ///< A font file's path; empty: logwerk-gui chooses (a monospace font of the system).
    std::uint32_t font_size{kDefaultFontSize};
};

/// The appearance of the built-in theme @p theme, with no font chosen and the default size.
[[nodiscard]] Appearance appearance_of(const BuiltinTheme& theme) noexcept;

/// Parses a theme or appearance file. The syntax is that of logwerk-gui's settings file (gui_config.hpp): lines,
/// leading and trailing spaces, tabs and carriage returns removed, empty lines and lines starting with '#' ignored,
/// `key = value`.
/// - `name`: 1 … kMaxThemeNameBytes bytes.
/// - `color.<key>` (theme_color_key()): "#RRGGBB", six hexadecimal digits in any case.
/// - `font`: a path, kept as it is (empty value allowed: logwerk-gui chooses); `font-size`: kMinFontSize …
///   kMaxFontSize.
/// - Each key at most once; any other key, or a value outside its range, is an error.
/// - The colours start as those of the built-in theme that `name` names (Dark if there is no `name`, or it names no
///   built-in theme), and each `color.` line replaces one: a file needs only the colours it changes.
/// - font and font_size start empty and at kDefaultFontSize.
/// @param error_line the 1-based line of an error, or 0.
/// @return kOk and @p appearance replaced; kResourceLimit for text above kMaxThemeFileBytes (line 0) or a name
///         above its limit; kInvalidArgument for any other error. On error @p appearance is left untouched.
[[nodiscard]] takt::Status parse_appearance(std::string_view text, Appearance& appearance,
                                            std::size_t& error_line) noexcept;

/// Writes @p appearance as a file parse_appearance() reads back the same: the comment line "# logwerk theme", then
/// `name`, `font` (only when not empty), `font-size`, and every `color.<key>` in ThemeColor's order, as "#RRGGBB"
/// in upper case, each line "key = value\n" (one space each side of '=').
void format_appearance(const Appearance& appearance, std::string& out) noexcept;

/// Reads the file @p path (takt::read_text_file() into kMaxThemeFileBytes + 1 bytes) and parses it.
/// @return kOk; kResourceLimit for a larger file; the file errors (kNotFound, …) with error_line 0;
///         parse_appearance()'s errors.
[[nodiscard]] takt::Status load_appearance(const char* path, Appearance& appearance, std::size_t& error_line) noexcept;

/// Writes format_appearance(@p appearance) to the file @p path (takt::write_file(), 0644), creating its
/// directory first if it is missing (an error there is ignored: write_file() then
/// reports it).
/// @return kOk; kInvalidArgument for a null path; write_file()'s errors.
[[nodiscard]] takt::Status save_appearance(const char* path, const Appearance& appearance) noexcept;

}  // namespace logw

#endif  // LOGW_VIEW_THEME_HPP
