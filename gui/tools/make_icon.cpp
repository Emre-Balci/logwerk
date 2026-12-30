/// @file make_icon.cpp
/// @brief Build tool (Windows): writes logwerk.ico, the executable's icon, from the picture of gui/src/icon.cpp, so
///        that no image file is kept in the repository. `make_icon <out.ico>`.
///
/// The .ico holds 16, 32, 48, 64, 128 and 256 pixel images, each a 32-bit BMP (BITMAPINFOHEADER with twice the
/// height, BGRA rows from the bottom, then a 1-bit AND mask, 1 where the pixel is transparent).

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "icon.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"

namespace {

void put16(std::vector<std::uint8_t>& out, const std::uint32_t value) noexcept {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
}

void put32(std::vector<std::uint8_t>& out, const std::uint32_t value) noexcept {
    put16(out, value & 0xFFFFU);
    put16(out, value >> 16U);
}

/// One image of the .ico: a BITMAPINFOHEADER, the pixels and the mask.
std::vector<std::uint8_t> image_of(const std::uint32_t side) noexcept {
    const std::vector<std::uint8_t> rgba{logw::gui::icon_rgba(side)};
    const std::uint32_t mask_row{((side + 31U) / 32U) * 4U};  // 1 bit a pixel, rows padded to 32 bits
    std::vector<std::uint8_t> image{};
    put32(image, 40U);
    put32(image, side);
    put32(image, side * 2U);  // The pixels and the mask.
    put16(image, 1U);
    put16(image, 32U);
    put32(image, 0U);
    put32(image, (side * side * 4U) + (mask_row * side));
    for (std::uint32_t i{0U}; i < 4U; ++i) {
        put32(image, 0U);
    }
    for (std::uint32_t row{side}; row > 0U; --row) {  // Bottom first.
        for (std::uint32_t x{0U}; x < side; ++x) {
            const std::size_t at{((static_cast<std::size_t>(row) - 1U) * side + x) * 4U};
            image.push_back(rgba[at + 2U]);
            image.push_back(rgba[at + 1U]);
            image.push_back(rgba[at]);
            image.push_back(rgba[at + 3U]);
        }
    }
    for (std::uint32_t row{side}; row > 0U; --row) {
        std::vector<std::uint8_t> bits(mask_row, std::uint8_t{0U});
        for (std::uint32_t x{0U}; x < side; ++x) {
            const std::size_t at{((static_cast<std::size_t>(row) - 1U) * side + x) * 4U};
            if (rgba[at + 3U] == 0U) {
                bits[x / 8U] = static_cast<std::uint8_t>(bits[x / 8U] | (0x80U >> (x % 8U)));
            }
        }
        image.insert(image.end(), bits.begin(), bits.end());
    }
    return image;
}

}  // namespace

int main(const int argc, char** const argv) {
    if ((argc != 2) || (argv == nullptr)) {
        // Deviation (MISRA C++:2023 Rule 30.0.1): a build tool's usage line.
        static_cast<void>(std::fputs("usage: make_icon <out.ico>\n", stderr));
        return 2;
    }
    constexpr std::array<std::uint32_t, 6U> kSizes{{16U, 32U, 48U, 64U, 128U, 256U}};
    std::vector<std::vector<std::uint8_t>> images{};
    for (const std::uint32_t side : kSizes) {
        images.push_back(image_of(logw::gui::icon_size(side)));
    }
    std::vector<std::uint8_t> file{};
    put16(file, 0U);  // ICONDIR
    put16(file, 1U);
    put16(file, static_cast<std::uint32_t>(kSizes.size()));
    std::uint32_t offset{6U + (16U * static_cast<std::uint32_t>(kSizes.size()))};
    for (std::size_t i{0U}; i < kSizes.size(); ++i) {
        const std::uint32_t side{logw::gui::icon_size(kSizes[i])};
        file.push_back(static_cast<std::uint8_t>((side >= 256U) ? 0U : side));  // 0 means 256
        file.push_back(static_cast<std::uint8_t>((side >= 256U) ? 0U : side));
        file.push_back(0U);
        file.push_back(0U);
        put16(file, 1U);
        put16(file, 32U);
        put32(file, static_cast<std::uint32_t>(images[i].size()));
        put32(file, offset);
        offset += static_cast<std::uint32_t>(images[i].size());
    }
    for (const std::vector<std::uint8_t>& image : images) {
        file.insert(file.end(), image.begin(), image.end());
    }
    const takt::Status status{
        takt::write_file(argv[1], takt::Span<const std::uint8_t>{file.data(), file.size()}, 0x1A4U)};
    return takt::is_ok(status) ? 0 : 1;
}
