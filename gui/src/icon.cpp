/// @file icon.cpp
/// @brief logwerk's application icon: see icon.hpp.

#include "icon.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace logw::gui {
namespace {

// The picture: '.' transparent, 'B' the window, 'b' its border, 'W' the header bar, 'g' grey (TRACE), 'C' cyan
// (DEBUG), 'G' green (INFO), 'Y' yellow (WARN), 'R' red (ERROR). Drawn for this project.
constexpr std::array<std::string_view, kIconBaseSize> kPicture{{
    "................",
    ".bbbbbbbbbbbbbb.",
    ".bWWWWWWWWWWWWb.",
    ".bWWWWWWWWWWWWb.",
    ".bBBBBBBBBBBBBb.",
    ".bBggggggggBBBb.",
    ".bBBBBBBBBBBBBb.",
    ".bBCCCCCCCCCCBb.",
    ".bBBBBBBBBBBBBb.",
    ".bBGGGGGGBBBBBb.",
    ".bBBBBBBBBBBBBb.",
    ".bBYYYYYYYYBBBb.",
    ".bBBBBBBBBBBBBb.",
    ".bBRRRRRRRRRRBb.",
    ".bbbbbbbbbbbbbb.",
    "................",
}};

struct Rgba final {
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t a;
};

Rgba color_of(const char pixel) noexcept {
    Rgba color{0U, 0U, 0U, 0U};
    switch (pixel) {
        case 'B':
            color = Rgba{30U, 30U, 34U, 255U};
            break;
        case 'b':
            color = Rgba{90U, 90U, 100U, 255U};
            break;
        case 'W':
            color = Rgba{235U, 235U, 235U, 255U};
            break;
        case 'g':
            color = Rgba{140U, 140U, 140U, 255U};
            break;
        case 'C':
            color = Rgba{90U, 205U, 215U, 255U};
            break;
        case 'G':
            color = Rgba{90U, 200U, 90U, 255U};
            break;
        case 'Y':
            color = Rgba{230U, 205U, 75U, 255U};
            break;
        case 'R':
            color = Rgba{255U, 95U, 95U, 255U};
            break;
        default:
            break;  // Transparent.
    }
    return color;
}

}  // namespace

std::uint32_t icon_size(const std::uint32_t size) noexcept {
    const std::uint32_t bounded{(size < kIconBaseSize) ? kIconBaseSize : ((size > 256U) ? 256U : size)};
    return (bounded / kIconBaseSize) * kIconBaseSize;
}

std::vector<std::uint8_t> icon_rgba(const std::uint32_t size) noexcept {
    const std::uint32_t side{icon_size(size)};
    const std::uint32_t scale{side / kIconBaseSize};
    std::vector<std::uint8_t> pixels{};
    pixels.reserve(static_cast<std::size_t>(side) * side * 4U);
    for (std::uint32_t y{0U}; y < side; ++y) {
        const std::string_view row{kPicture[y / scale]};
        for (std::uint32_t x{0U}; x < side; ++x) {
            const Rgba color{color_of(row[x / scale])};
            pixels.push_back(color.r);
            pixels.push_back(color.g);
            pixels.push_back(color.b);
            pixels.push_back(color.a);
        }
    }
    return pixels;
}

}  // namespace logw::gui
