/// @file screenshot.hpp
/// @brief `logwerk-gui --screenshot=<file.bmp>`: the window's framebuffer saved as a BMP picture, so that the
///        drawn window can be checked where the screen cannot be captured (a script, a test machine).

#ifndef LOGW_GUI_SCREENSHOT_HPP
#define LOGW_GUI_SCREENSHOT_HPP

#include <cstdint>
#include <vector>

#include "takt/core/status.hpp"

namespace logw::gui {

/// Makes a 32-bit BMP file of @p width × @p height pixels from @p rgba (RGBA8, rows from the **bottom**, as
/// glReadPixels() returns them): the 54-byte header, then BGRA rows bottom first (BMP's own order).
/// @return kOk and @p bmp filled; kInvalidArgument if rgba.size() != width × height × 4 or a side is 0;
///         kResourceLimit for a side above 16384.
[[nodiscard]] takt::Status make_bmp(const std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t height,
                                    std::vector<std::uint8_t>& bmp) noexcept;

/// Reads the current OpenGL framebuffer (@p width × @p height) and writes it to @p path as a BMP file.
/// @return kOk; make_bmp()'s errors; takt::write_file()'s errors.
[[nodiscard]] takt::Status save_framebuffer(const char* path, std::uint32_t width, std::uint32_t height) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_SCREENSHOT_HPP
