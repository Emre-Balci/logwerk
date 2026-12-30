/// @file theme_file.cpp
/// @brief Theme and appearance files: see theme.hpp. The line handling is the settings file's (gui_config.cpp).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/parent_directory.hpp"
#include "logw/view/theme.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw {
namespace {

constexpr std::string_view kColorPrefix{"color."};

/// A carriage return counts too: one inside a value would be lost when the file is written and read again.
bool is_blank(const char character) noexcept {
    return (character == ' ') || (character == '\t') || (character == '\r');
}

std::string_view trim(const std::string_view text) noexcept {
    std::size_t begin{0U};
    while ((begin < text.size()) && is_blank(text[begin])) {
        ++begin;
    }
    std::size_t end{text.size()};
    while ((end > begin) && is_blank(text[end - 1U])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

/// The value of a hexadecimal digit, or -1.
int hex_digit(const char character) noexcept {
    int value{-1};
    if ((character >= '0') && (character <= '9')) {
        value = character - '0';
    } else if ((character >= 'a') && (character <= 'f')) {
        value = (character - 'a') + 10;
    } else if ((character >= 'A') && (character <= 'F')) {
        value = (character - 'A') + 10;
    } else {
        // Not a digit.
    }
    return value;
}

/// "#RRGGBB" into @p color. @return false if it is not that form.
bool parse_color(const std::string_view value, ThemeRgb& color) noexcept {
    if ((value.size() != 7U) || (value[0U] != '#')) {
        return false;
    }
    std::array<std::uint8_t, 3U> channels{};
    for (std::size_t i{0U}; i < channels.size(); ++i) {
        const int high{hex_digit(value[1U + (2U * i)])};
        const int low{hex_digit(value[2U + (2U * i)])};
        if ((high < 0) || (low < 0)) {
            return false;
        }
        channels[i] = static_cast<std::uint8_t>((high * 16) + low);
    }
    color = ThemeRgb{channels[0U], channels[1U], channels[2U]};
    return true;
}

/// Decimal digits only, kMinFontSize … kMaxFontSize.
bool parse_size(const std::string_view value, std::uint32_t& size) noexcept {
    if (value.empty() || (value.size() > 2U)) {
        return false;
    }
    std::uint32_t number{0U};
    for (const char character : value) {
        if ((character < '0') || (character > '9')) {
            return false;
        }
        number = (number * 10U) + static_cast<std::uint32_t>(character - '0');
    }
    if ((number < kMinFontSize) || (number > kMaxFontSize)) {
        return false;
    }
    size = number;
    return true;
}

/// The element of "color.<key>", or kThemeColorCount for none.
std::size_t color_index(const std::string_view key) noexcept {
    std::size_t index{kThemeColorCount};
    for (std::size_t i{0U}; i < kThemeColorCount; ++i) {
        if (theme_color_key(static_cast<ThemeColor>(i)) == key) {
            index = i;
        }
    }
    return index;
}

void append_hex(const std::uint8_t value, std::string& out) noexcept {
    constexpr std::string_view kDigits{"0123456789ABCDEF"};
    out.push_back(kDigits[value / 16U]);
    out.push_back(kDigits[value % 16U]);
}

}  // namespace

takt::Status parse_appearance(const std::string_view text, Appearance& appearance, std::size_t& error_line) noexcept {
    error_line = 0U;
    if (text.size() > kMaxThemeFileBytes) {
        return takt::Status::kResourceLimit;
    }
    // One pass; the colours given are kept apart and laid over the named theme's at the end.
    Appearance parsed{};
    std::array<bool, kThemeColorCount> color_seen{};
    std::array<ThemeRgb, kThemeColorCount> colors{};
    bool name_seen{false};
    bool font_seen{false};
    bool size_seen{false};
    std::size_t line_number{0U};
    std::size_t position{0U};
    // Bounded: each round moves past one line of the text.
    while (position < text.size()) {
        ++line_number;
        const std::size_t newline{text.find('\n', position)};
        const bool has_newline{newline != std::string_view::npos};
        std::size_t end{has_newline ? newline : text.size()};
        if ((end > position) && (text[end - 1U] == '\r')) {
            --end;
        }
        const std::string_view line{trim(text.substr(position, end - position))};
        position = has_newline ? (newline + 1U) : text.size();
        if (line.empty() || (line.front() == '#')) {
            continue;
        }
        const std::size_t equals{line.find('=')};
        const std::string_view key{(equals == std::string_view::npos) ? line : trim(line.substr(0U, equals))};
        const std::string_view value{(equals == std::string_view::npos) ? std::string_view{}
                                                                        : trim(line.substr(equals + 1U))};
        takt::Status status{takt::Status::kOk};
        if ((equals == std::string_view::npos) || key.empty()) {
            status = takt::Status::kInvalidArgument;
        } else if (key == "name") {
            if (name_seen || value.empty()) {
                status = takt::Status::kInvalidArgument;
            } else if (value.size() > kMaxThemeNameBytes) {
                status = takt::Status::kResourceLimit;
            } else {
                name_seen = true;
                parsed.name = std::string{value};
            }
        } else if (key == "font") {
            status = font_seen ? takt::Status::kInvalidArgument : takt::Status::kOk;
            font_seen = true;
            parsed.font = std::string{value};
        } else if (key == "font-size") {
            if (size_seen || !parse_size(value, parsed.font_size)) {
                status = takt::Status::kInvalidArgument;
            }
            size_seen = true;
        } else if ((key.size() > kColorPrefix.size()) && (key.substr(0U, kColorPrefix.size()) == kColorPrefix)) {
            const std::size_t index{color_index(key.substr(kColorPrefix.size()))};
            if ((index >= kThemeColorCount) || color_seen[index] || !parse_color(value, colors[index])) {
                status = takt::Status::kInvalidArgument;
            } else {
                color_seen[index] = true;
            }
        } else {
            status = takt::Status::kInvalidArgument;
        }
        if (!takt::is_ok(status)) {
            error_line = line_number;
            return status;
        }
    }
    // The colours: the named built-in theme's (or Dark's), each given one replacing its own.
    const BuiltinTheme* const base{find_builtin_theme(parsed.name)};
    parsed.colors = (base != nullptr) ? base->colors : builtin_theme(0U).colors;
    for (std::size_t i{0U}; i < kThemeColorCount; ++i) {
        if (color_seen[i]) {
            parsed.colors[i] = colors[i];
        }
    }
    appearance = std::move(parsed);
    return takt::Status::kOk;
}

void format_appearance(const Appearance& appearance, std::string& out) noexcept {
    out.append("# logwerk theme\nname = ");
    out.append(appearance.name);
    out.push_back('\n');
    if (!appearance.font.empty()) {
        out.append("font = ");
        out.append(appearance.font);
        out.push_back('\n');
    }
    out.append("font-size = ");
    out.append(std::to_string(appearance.font_size));
    out.push_back('\n');
    for (std::size_t i{0U}; i < kThemeColorCount; ++i) {
        out.append("color.");
        out.append(theme_color_key(static_cast<ThemeColor>(i)));
        out.append(" = #");
        append_hex(appearance.colors[i].r, out);
        append_hex(appearance.colors[i].g, out);
        append_hex(appearance.colors[i].b, out);
        out.push_back('\n');
    }
}

takt::Status load_appearance(const char* const path, Appearance& appearance, std::size_t& error_line) noexcept {
    error_line = 0U;
    std::vector<char> buffer(kMaxThemeFileBytes + 1U);  // too large for the stack
    const takt::Result<std::size_t> count{takt::read_text_file(path, buffer)};
    if (!count.has_value()) {
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    return parse_appearance(std::string_view{buffer.data(), count.value()}, appearance, error_line);
}

takt::Status save_appearance(const char* const path, const Appearance& appearance) noexcept {
    if (path == nullptr) {
        return takt::Status::kInvalidArgument;
    }
    create_parent_directories(path);
    std::string text{};
    format_appearance(appearance, text);
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): unsigned char may alias any object
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::write_file(path, bytes, 0x1A4U);
}

}  // namespace logw
