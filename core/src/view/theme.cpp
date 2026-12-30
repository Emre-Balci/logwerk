/// @file theme.cpp
/// @brief The built-in themes and the element keys: see theme.hpp. The files are read and written in
///        theme_file.cpp. The palettes are drawn for this project.

#include "logw/view/theme.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace logw {
namespace {

constexpr ThemeRgb rgb(const std::uint32_t hex) noexcept {
    return ThemeRgb{static_cast<std::uint8_t>((hex >> 16U) & 0xFFU), static_cast<std::uint8_t>((hex >> 8U) & 0xFFU),
                    static_cast<std::uint8_t>(hex & 0xFFU)};
}

// Each: background, text, dim, frame, accent, border, then TRACE, DEBUG, INFO, WARN, ERROR, FATAL.
constexpr std::array<BuiltinTheme, 7U> kThemes{{
    {"Dark",
     {{rgb(0x0A0D14U), rgb(0xE4E8F1U), rgb(0x7C869BU), rgb(0x182033U), rgb(0x5B8CFFU), rgb(0x262F45U), rgb(0x7C869BU),
       rgb(0x55CFE0U), rgb(0x52D98AU), rgb(0xF5C842U), rgb(0xFF5D6EU), rgb(0xE0244FU)}}},
    {"Light",
     {{rgb(0xFAFAFAU), rgb(0x202020U), rgb(0x707070U), rgb(0xE2E4EAU), rgb(0x3A7BD5U), rgb(0xB0B0B8U), rgb(0x808080U),
       rgb(0x00838FU), rgb(0x2E7D32U), rgb(0xB26A00U), rgb(0xC62828U), rgb(0x8E0000U)}}},
    {"Black",
     {{rgb(0x000000U), rgb(0xE8E8E8U), rgb(0x7A7A7AU), rgb(0x1A1A1AU), rgb(0x5A5A5AU), rgb(0x333333U), rgb(0x7A7A7AU),
       rgb(0x4FC3F7U), rgb(0x81C784U), rgb(0xFFD54FU), rgb(0xFF5252U), rgb(0xFF1744U)}}},
    {"Midnight",
     {{rgb(0x0B1426U), rgb(0xD6E2F5U), rgb(0x7486A8U), rgb(0x16264AU), rgb(0x3D6FD9U), rgb(0x2A3D66U), rgb(0x7486A8U),
       rgb(0x5CC8E8U), rgb(0x6EDB8FU), rgb(0xF2C94CU), rgb(0xFF6B6BU), rgb(0xFF3B5CU)}}},
    {"Paper",
     {{rgb(0xF7F1E3U), rgb(0x3B3226U), rgb(0x8A7D6BU), rgb(0xEDE3CCU), rgb(0xB5793AU), rgb(0xCDBF9FU), rgb(0x8A7D6BU),
       rgb(0x2F7F86U), rgb(0x4F7A28U), rgb(0xA66A00U), rgb(0xB3261EU), rgb(0x7A0A0AU)}}},
    {"Forest",
     {{rgb(0x0F1A14U), rgb(0xD8E6D8U), rgb(0x7C917FU), rgb(0x1B2E22U), rgb(0x3F8F5FU), rgb(0x2C4634U), rgb(0x7C917FU),
       rgb(0x6FC2B0U), rgb(0x8FD18FU), rgb(0xE0C45CU), rgb(0xF07167U), rgb(0xFF4D6DU)}}},
    {"High contrast",
     {{rgb(0x000000U), rgb(0xFFFFFFU), rgb(0xC0C0C0U), rgb(0x000000U), rgb(0xFFFF00U), rgb(0xFFFFFFU), rgb(0xC0C0C0U),
       rgb(0x00FFFFU), rgb(0x00FF00U), rgb(0xFFFF00U), rgb(0xFF4040U), rgb(0xFF00FFU)}}},
}};

constexpr std::array<std::string_view, kThemeColorCount> kKeys{
    {"background", "text", "dim", "frame", "accent", "border", "trace", "debug", "info", "warn", "error", "fatal"}};

bool same_ignoring_case(const std::string_view a, const std::string_view b) noexcept {
    bool same{a.size() == b.size()};
    for (std::size_t i{0U}; same && (i < a.size()); ++i) {
        const auto lower = [](const char c) noexcept {
            return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
        };
        same = (lower(a[i]) == lower(b[i]));
    }
    return same;
}

}  // namespace

std::string_view theme_color_key(const ThemeColor color) noexcept {
    const std::size_t index{static_cast<std::size_t>(color)};
    return (index < kKeys.size()) ? kKeys[index] : std::string_view{};
}

std::size_t builtin_theme_count() noexcept {
    return kThemes.size();
}

const BuiltinTheme& builtin_theme(const std::size_t index) noexcept {
    return kThemes[(index < kThemes.size()) ? index : 0U];
}

const BuiltinTheme* find_builtin_theme(const std::string_view name) noexcept {
    const BuiltinTheme* found{nullptr};
    for (const BuiltinTheme& theme : kThemes) {
        if ((found == nullptr) && same_ignoring_case(theme.name, name)) {
            found = &theme;
        }
    }
    return found;
}

Appearance appearance_of(const BuiltinTheme& theme) noexcept {
    Appearance appearance{};
    appearance.name = std::string{theme.name};
    appearance.colors = theme.colors;
    return appearance;
}

}  // namespace logw
