/// @file look.hpp
/// @brief logwerk-gui's look in use: the theme's colours given to Dear ImGui's style and to the window's own drawing
///        (levels, dim text), and the font. Changed by the Settings window; read and saved as an Appearance
///        (view/theme.hpp) in the user's settings folder.

#ifndef LOGW_GUI_LOOK_HPP
#define LOGW_GUI_LOOK_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "imgui.h"
#include "logw/view/theme.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

/// Gives @p colors to Dear ImGui's style (the window, fields, buttons, tabs, headers, borders…, derived from the
/// background, frame, accent and border colours) and keeps them for theme_color(). The GUI's thread, between frames
/// or inside one.
void apply_theme(const ThemeColors& colors) noexcept;

/// A colour of the theme in use, as Dear ImGui wants it.
[[nodiscard]] ImVec4 theme_color(ThemeColor color) noexcept;

/// The shapes and spaces of the look: rounded corners, roomier padding, thin borders. Call it once before
/// ImGuiStyle::ScaleAllSizes() (the sizes here are at a scale of 1).
void apply_style_metrics() noexcept;

/// @p a moved towards @p b by @p amount (0: a, 1: b), alpha included.
[[nodiscard]] ImVec4 mix_colors(const ImVec4& a, const ImVec4& b, float amount) noexcept;

/// The background of the window's panels (the header, the toolbar): the theme's background moved a little towards
/// its field colour.
[[nodiscard]] ImVec4 panel_color() noexcept;

/// The card of the logs: a little lighter than the background, darker than the panels.
[[nodiscard]] ImVec4 logs_card_color() noexcept;

/// Sections are cards: a rounded panel inside their window, with a soft shadow around it and a thin glowing line of
/// the accent colour along its top, on the window's background (so docked sections float apart). How far the card
/// is inside its window, from the font size (so that it scales with the monitor).
[[nodiscard]] float card_inset() noexcept;

/// The window padding a section needs so that its content sits inside its card: style.WindowPadding and the inset.
/// Push it (ImGuiStyleVar_WindowPadding) for the section's Begin() only.
[[nodiscard]] ImVec2 card_padding() noexcept;

/// Draws the current window's card in @p fill, under what the window draws next: call it right after Begin().
void draw_card(const ImVec4& fill) noexcept;

/// Decorates the current window's title bar as the cards are: the accent streak along its top (full while the window
/// has the focus, faint otherwise), and its collapse arrow in the accent (Dear ImGui draws it in the text colour).
/// Call it right after Begin(), whatever Begin() returned (a collapsed window shows its title bar too). Does nothing
/// for a docked window or one without a title bar.
void decorate_title_bar() noexcept;

/// A Selectable (in a list or a combo's popup) showing @p text as text, not as a label: its id is @p index (under
/// the current id), so "##" in @p text is shown and two equal texts are two items. With @p selected, it is the
/// popup's default focus. @p hovered (may be nullptr) is set to whether the Selectable is hovered, since the text
/// drawn after it is the last item.
/// @return true when it was clicked.
bool text_selectable(int index, std::string_view text, bool selected, bool* hovered) noexcept;

/// Hides the tab bar of dock node @p node (made by the dock builder), as the default layouts have them: the small
/// triangle in the section's corner shows it again. Dear ImGui shows it anyway while two windows share the node.
void hide_tab_bar(ImGuiID node) noexcept;

/// A font the system has: a monospace one for the Settings window's list, or the interface's (interface_font()).
struct SystemFont final {
    std::string name;  ///< "Consolas", "DejaVu Sans Mono", …
    std::string path;
};

/// The monospace fonts found at their usual places (Windows' Fonts folder; /usr/share/fonts on Linux): Consolas,
/// Cascadia Mono, Courier New, Lucida Console, DejaVu Sans Mono, Liberation Mono, Ubuntu Mono, Noto Sans Mono.
[[nodiscard]] std::vector<SystemFont> system_fonts() noexcept;

/// Whether @p path is a font file load_fonts() can use: at most 32 MiB, with a TrueType or OpenType magic
/// (00 01 00 00, "OTTO", "true", or a "ttcf" collection, whose first font is used) and a table directory that lies
/// inside the file and has the tables Dear ImGui's font reader needs, with a Unicode cmap. Needs Dear ImGui's
/// context (the file is read with its allocator).
/// @return kOk; kNotFound and the file functions' codes; kResourceLimit above 32 MiB; kInvalidArgument for a file
///         that is not a font, or a damaged one.
[[nodiscard]] takt::Status check_font_file(const std::string& path) noexcept;

/// The proportional font the interface uses (buttons, labels, tabs, help), the first found at its usual place:
/// Segoe UI on Windows; Noto Sans, Ubuntu, DejaVu Sans or Liberation Sans on Linux. Empty name and path when none is.
[[nodiscard]] SystemFont interface_font() noexcept;

/// Rebuilds Dear ImGui's font atlas with two fonts at @p size pixels × @p scale (the monitor's content scale):
/// interface_font() as Dear ImGui's default (the characters it lacks taken from the other), and the monospace file
/// @p path (empty: the first of system_fonts()) as mono_font(), for what lines up in columns or is code: the logs, the
/// Header's level rows and banner, the format editor and preview, the Debugger's panes. Without an interface font,
/// the monospace one is the default too; a monospace file that cannot be used falls back to Dear ImGui's built-in
/// font for both. With the characters banners and logs use (Latin, box drawing, blocks, arrows, "…"). With
/// @p upload, the OpenGL texture is made again (after the renderer's start; not before the first frame).
/// The files are checked as check_font_file() does.
/// @return true if @p path (or the chosen font) was loaded; false if it fell back to the built-in font.
bool load_fonts(const std::string& path, std::uint32_t size, float scale, bool upload) noexcept;

/// The monospace font load_fonts() loaded (Dear ImGui's default font before the first load or after a fallback).
[[nodiscard]] ImFont* mono_font() noexcept;

/// Pushes mono_font() for its lifetime (ImGui::PushFont() / PopFont()): text drawn meanwhile is monospace.
class MonoFont final {
public:
    MonoFont() noexcept;
    ~MonoFont();
    MonoFont(const MonoFont&) = delete;
    MonoFont& operator=(const MonoFont&) = delete;
    MonoFont(MonoFont&&) = delete;
    MonoFont& operator=(MonoFont&&) = delete;
};

}  // namespace logw::gui

#endif  // LOGW_GUI_LOOK_HPP
