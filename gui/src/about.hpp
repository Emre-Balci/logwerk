/// @file about.hpp
/// @brief logwerk-gui's About window: what logwerk is (its icon, version, copyright and licence), the libraries it is
///        made with and their licences, and this build (the system, the compiler, the OpenGL driver, the settings
///        folder), with a button that copies the details for a bug report. Opened from the menu of the title bar's
///        icon on Windows (title_icon.hpp), the Help window's button, or --about.

#ifndef LOGW_GUI_ABOUT_HPP
#define LOGW_GUI_ABOUT_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "texture.hpp"

namespace logw::gui {

/// Needs a current OpenGL context for its whole life (the icon's texture), as GuiApp does.
class AboutWindow final {
public:
    /// A row of a table: a library (its name, version, licence) or a fact of this build (its name and value).
    struct Row final {
        std::string name{};
        std::string value{};
        std::string licence{};
    };

    /// Draws the window while @p open is true; Close, Escape and its close button set @p open to false. The first
    /// time, it reads the libraries' versions and the OpenGL driver's names. Call it every frame between
    /// ImGui::NewFrame() and ImGui::Render(), after the main window.
    void draw(bool& open) noexcept;

    /// Brings the window to the front when it is next drawn (asked for again while it is open).
    void focus() noexcept {
        focus_ = true;
    }

private:
    void gather() noexcept;
    void draw_body() noexcept;
    void draw_buttons(bool& open) noexcept;

    Texture icon_{};
    bool gathered_{false};
    bool focus_{false};
    bool copied_{false};        // "Copy details" was clicked since the window opened.
    std::uint32_t frames_{0U};  // Frames drawn since it opened, up to kCentringFrames.
    std::string title_{};       // "logwerk 0.1.0"
    std::vector<Row> libraries_{};
    std::vector<Row> build_{};
    std::string details_{};  // What "Copy details" copies: the title, the build, the libraries' versions.
};

}  // namespace logw::gui

#endif  // LOGW_GUI_ABOUT_HPP
