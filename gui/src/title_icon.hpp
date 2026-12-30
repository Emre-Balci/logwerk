/// @file title_icon.hpp
/// @brief The window's title bar: on Windows a click on the icon at its left opens a menu with Help, Settings and
///        About logwerk (instead of the system menu, which stays on a right click on the title bar and Alt+Space, and
///        gets the three items too). Elsewhere the window manager draws the title bar and keeps its clicks: F1 and
///        Ctrl+, open Help and Settings, and Help has a button for About. title_icon_win32.cpp, title_icon_posix.cpp.

#ifndef LOGW_GUI_TITLE_ICON_HPP
#define LOGW_GUI_TITLE_ICON_HPP

#include <cstdint>

struct GLFWwindow;

namespace logw::gui {

/// What the title bar asked for.
enum class TitleRequest : std::uint8_t {
    kNone,
    kHelp,
    kSettings,
    kAbout,
};

/// Starts listening to @p window's title bar (Windows: a subclass of its window procedure). Call it once, after
/// the window is made; remove_title_icon_help() before it is destroyed.
void install_title_icon_help(GLFWwindow* window) noexcept;

/// Stops listening (Windows: removes the subclass).
void remove_title_icon_help(GLFWwindow* window) noexcept;

/// What was chosen from the title bar since the last call (the GUI's thread, every frame), or kNone.
[[nodiscard]] TitleRequest take_title_request() noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_TITLE_ICON_HPP
