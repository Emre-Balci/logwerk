/// @file title_icon_posix.cpp
/// @brief Linux (X11): the window manager draws the title bar and keeps its clicks, so nothing listens there; F1,
///        Ctrl+, and --help open Help and Settings, and Help's button or --about opens About (title_icon.hpp).

#include "title_icon.hpp"

namespace logw::gui {

void install_title_icon_help(GLFWwindow* const window) noexcept {
    static_cast<void>(window);
}

void remove_title_icon_help(GLFWwindow* const window) noexcept {
    static_cast<void>(window);
}

TitleRequest take_title_request() noexcept {
    return TitleRequest::kNone;
}

}  // namespace logw::gui
