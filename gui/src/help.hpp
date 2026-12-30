/// @file help.hpp
/// @brief logwerk-gui's Help window: how to use the window and how to customise it (options, the settings file,
///        banners, format files), with a button that opens About. Opened from the menu of the title bar's icon on
///        Windows, or F1.

#ifndef LOGW_GUI_HELP_HPP
#define LOGW_GUI_HELP_HPP

namespace logw::gui {

/// Draws the Help window while @p open is true; its close button sets @p open to false. Call it every frame
/// between ImGui::NewFrame() and ImGui::Render(), after the main window.
/// @return whether its "About logwerk" button was clicked.
[[nodiscard]] bool draw_help(bool& open) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_HELP_HPP
