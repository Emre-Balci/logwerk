/// @file style.hpp
/// @brief Colours and attributes of a cell, and each level's style. Complete here (constexpr).

#ifndef LOGW_VIEW_STYLE_HPP
#define LOGW_VIEW_STYLE_HPP

#include <cstdint>

#include "logw/level/level.hpp"

namespace logw {

/// The 16 ANSI colours and the terminal's default. The values after kDefault are the ANSI colour numbers + 1:
/// foreground SGR code = 30 + (value - 1) for kBlack … kWhite and 90 + (value - 9) for kBrightBlack …
/// kBrightWhite; background codes are 10 more.
enum class Color : std::uint8_t {
    kDefault,
    kBlack,
    kRed,
    kGreen,
    kYellow,
    kBlue,
    kMagenta,
    kCyan,
    kWhite,
    kBrightBlack,
    kBrightRed,
    kBrightGreen,
    kBrightYellow,
    kBrightBlue,
    kBrightMagenta,
    kBrightCyan,
    kBrightWhite,
};

struct Style final {
    Color foreground{Color::kDefault};
    Color background{Color::kDefault};
    bool bold{false};
    bool dim{false};

    [[nodiscard]] constexpr bool operator==(const Style& other) const noexcept {
        return (foreground == other.foreground) && (background == other.background) && (bold == other.bold) &&
               (dim == other.dim);
    }
    [[nodiscard]] constexpr bool operator!=(const Style& other) const noexcept {
        return !(*this == other);
    }
};

/// The terminal's default look.
inline constexpr Style kPlainStyle{};

/// The style of a level's name (header and log lines): TRACE bright black, DEBUG cyan, INFO green, WARN yellow,
/// ERROR bright red and bold, FATAL bright white on red, bold.
[[nodiscard]] constexpr Style level_style(const Level level) noexcept {
    Style style{};
    switch (level) {
        case Level::kTrace:
            style.foreground = Color::kBrightBlack;
            break;
        case Level::kDebug:
            style.foreground = Color::kCyan;
            break;
        case Level::kInfo:
            style.foreground = Color::kGreen;
            break;
        case Level::kWarn:
            style.foreground = Color::kYellow;
            break;
        case Level::kError:
            style.foreground = Color::kBrightRed;
            style.bold = true;
            break;
        case Level::kFatal:
            style.foreground = Color::kBrightWhite;
            style.background = Color::kRed;
            style.bold = true;
            break;
    }
    return style;
}

/// The style of a log line's message: the level's foreground for ERROR and FATAL (FATAL: bright red, bold, no
/// background), plain for the others.
[[nodiscard]] constexpr Style message_style(const Level level) noexcept {
    Style style{};
    if (level == Level::kError) {
        style.foreground = Color::kBrightRed;
    } else if (level == Level::kFatal) {
        style.foreground = Color::kBrightRed;
        style.bold = true;
    } else {
        // Plain.
    }
    return style;
}

/// The style of the header's separator line, and of a level row whose count is 0.
inline constexpr Style kDimStyle{Color::kDefault, Color::kDefault, false, true};

/// A search's text where it occurs in the logs (ComposeOptions::mark): black on yellow.
inline constexpr Style kMarkStyle{Color::kBlack, Color::kYellow, false, false};
/// The marks of the current match's line (ComposeOptions::current): black on bright cyan, bold.
inline constexpr Style kCurrentMarkStyle{Color::kBlack, Color::kBrightCyan, true, false};
/// The status row under the logs (ComposeOptions::status): black on white.
inline constexpr Style kStatusStyle{Color::kBlack, Color::kWhite, false, false};

}  // namespace logw

#endif  // LOGW_VIEW_STYLE_HPP
