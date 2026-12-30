/// @file icon.hpp
/// @brief logwerk's application icon, drawn for this project as a 16 × 16 pixel picture — a dark window with a header
///        bar and log lines in the levels' colours — and scaled up by whole pixels. The window's icon (GLFW), the
///        button that opens Help, and on Windows the executable's icon (gui/tools/make_icon.cpp writes logwerk.ico from
///        it at build time) all come from here, so no image file is kept in the repository.

#ifndef LOGW_GUI_ICON_HPP
#define LOGW_GUI_ICON_HPP

#include <cstdint>
#include <vector>

namespace logw::gui {

/// The size of the drawn picture; icon_rgba() scales it by a whole factor.
inline constexpr std::uint32_t kIconBaseSize{16U};

/// The icon at @p size × @p size pixels as RGBA8 bytes, rows from the top (transparent outside the window shape).
/// @p size is rounded down to a multiple of kIconBaseSize, at least kIconBaseSize and at most 256.
/// @return the pixels: size × size × 4 bytes.
[[nodiscard]] std::vector<std::uint8_t> icon_rgba(std::uint32_t size) noexcept;

/// The size icon_rgba() really draws for @p size (the rounding above).
[[nodiscard]] std::uint32_t icon_size(std::uint32_t size) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_ICON_HPP
