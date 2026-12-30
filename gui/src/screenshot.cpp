/// @file screenshot.cpp
/// @brief The window's framebuffer as a BMP file: see screenshot.hpp.

#include "screenshot.hpp"

#include <array>
#include <cstddef>

#include <GLFW/glfw3.h>  // includes the system's OpenGL header (glReadPixels is OpenGL 1.1)

#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw::gui {
namespace {

constexpr std::uint32_t kMaxSide{16384U};
constexpr std::uint32_t kHeaderBytes{54U};

void put_u16(std::vector<std::uint8_t>& out, const std::uint32_t value) noexcept {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
}

void put_u32(std::vector<std::uint8_t>& out, const std::uint32_t value) noexcept {
    put_u16(out, value & 0xFFFFU);
    put_u16(out, value >> 16U);
}

}  // namespace

takt::Status make_bmp(const std::vector<std::uint8_t>& rgba, const std::uint32_t width, const std::uint32_t height,
                      std::vector<std::uint8_t>& bmp) noexcept {
    if ((width > kMaxSide) || (height > kMaxSide)) {
        return takt::Status::kResourceLimit;
    }
    const std::size_t pixels{static_cast<std::size_t>(width) * height};
    if ((width == 0U) || (height == 0U) || (rgba.size() != (pixels * 4U))) {
        return takt::Status::kInvalidArgument;
    }
    const std::uint32_t data_bytes{width * height * 4U};
    bmp.clear();
    bmp.reserve(kHeaderBytes + data_bytes);
    // BITMAPFILEHEADER
    bmp.push_back(static_cast<std::uint8_t>('B'));
    bmp.push_back(static_cast<std::uint8_t>('M'));
    put_u32(bmp, kHeaderBytes + data_bytes);
    put_u32(bmp, 0U);
    put_u32(bmp, kHeaderBytes);
    // BITMAPINFOHEADER: a positive height means rows bottom first, as glReadPixels() gives them.
    put_u32(bmp, 40U);
    put_u32(bmp, width);
    put_u32(bmp, height);
    put_u16(bmp, 1U);
    put_u16(bmp, 32U);
    put_u32(bmp, 0U);  // BI_RGB
    put_u32(bmp, data_bytes);
    put_u32(bmp, 2835U);  // 72 DPI
    put_u32(bmp, 2835U);
    put_u32(bmp, 0U);
    put_u32(bmp, 0U);
    for (std::size_t i{0U}; i < pixels; ++i) {
        const std::size_t at{i * 4U};
        bmp.push_back(rgba[at + 2U]);
        bmp.push_back(rgba[at + 1U]);
        bmp.push_back(rgba[at]);
        bmp.push_back(0xFFU);
    }
    return takt::Status::kOk;
}

takt::Status save_framebuffer(const char* const path, const std::uint32_t width, const std::uint32_t height) noexcept {
    if ((width == 0U) || (height == 0U) || (width > kMaxSide) || (height > kMaxSide)) {
        return takt::Status::kInvalidArgument;
    }
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4U, std::uint8_t{0U});
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba.data());
    std::vector<std::uint8_t> bmp{};
    takt::Status status{make_bmp(rgba, width, height, bmp)};
    if (takt::is_ok(status)) {
        status = takt::write_file(path, takt::Span<const std::uint8_t>{bmp.data(), bmp.size()}, 0x1A4U);
    }
    return status;
}

}  // namespace logw::gui
