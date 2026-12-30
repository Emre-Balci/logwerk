/// @file settings_window.hpp
/// @brief logwerk-gui's Settings window, in the manner of Notepad++'s Style Configurator: choose a theme (built-in,
///        or a theme file of the user's `themes` folder), change any element's colour with a live preview, choose
///        the font and its size, and Save (appearance.conf in the user's settings folder, read at the next start),
///        Save as a theme file, or Reset to the theme's own colours.

#ifndef LOGW_GUI_SETTINGS_WINDOW_HPP
#define LOGW_GUI_SETTINGS_WINDOW_HPP

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level_set.hpp"
#include "logw/log/line_format.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

/// The user's settings folder (the directory of user_gui_config_path(): "%APPDATA%\logwerk", "~/.config/logwerk"),
/// or "" when it is not known.
[[nodiscard]] std::string user_settings_directory() noexcept;

/// Where Settings saves the look: "<settings folder>/appearance.conf", or "" when the folder is not known.
[[nodiscard]] std::string appearance_path() noexcept;

/// Where Dear ImGui keeps the sections' places (the dock layout, its window sizes): "<settings folder>/layout.ini",
/// or "" when the folder is not known.
[[nodiscard]] std::string layout_path() noexcept;

/// Where Settings saves the levels: "<settings folder>/logwerk-levels.conf" (kDefaultLevelsFile), or "" when the
/// folder is not known.
[[nodiscard]] std::string levels_path() noexcept;

/// Where Settings saves the format file when none is in use: "<settings folder>/logwerk-format.conf"
/// (kDefaultFormatFile), or "" when the folder is not known. logwerk-gui reads it at start when no --format, settings
/// file `format` or logwerk-format.conf in the working directory gives one.
[[nodiscard]] std::string format_path() noexcept;

/// The sections that can be collapsed to their title row, in this order: the Header, "Run a command", the Toolbar.
inline constexpr std::size_t kCollapsibleSections{3U};
/// Their names in layout.ini and in --collapse: header, run, toolbar.
inline constexpr std::array<std::string_view, kCollapsibleSections> kSectionKeys{{"header", "run", "toolbar"}};
/// Whether each is collapsed (false at first).
using SectionsCollapsed = std::array<bool, kCollapsibleSections>;
/// Which keep their collapsed state from one start to the next (in layout.ini): only "Run a command". The Header
/// and the Toolbar open at every start (the user's choice), unless --collapse names them.
inline constexpr SectionsCollapsed kSectionRemembered{{false, true, false}};

/// The sections collapsed, for the whole run: a section's arrow (top right) toggles it, --collapse sets it, Reset
/// layout opens them all, and Dear ImGui keeps the remembered ones (kSectionRemembered) in layout.ini with the places
/// (add_sections_settings()). Static storage, because Dear ImGui writes the file at its context's end, after the
/// window's objects are gone.
[[nodiscard]] SectionsCollapsed& sections_collapsed() noexcept;

/// Lets Dear ImGui read and write sections_collapsed() in its ini file, as "[logwerk][Sections]" with a line
/// "Collapsed=run" (only the sections of kSectionRemembered: another name in the line is ignored, and an older
/// "Hidden=" line too). Call once after ImGui::CreateContext() and before the first NewFrame() (which reads the file).
/// Call MarkIniSettingsDirty() after a change, so that the file is written again.
void add_sections_settings() noexcept;

/// Reads a list of sections such as "run,toolbar" (the names of kSectionKeys, separated by commas, spaces allowed
/// around them, any case; "none" or an empty list for none) into @p listed: the listed ones true, the others false.
/// @return false for an unknown name (then @p listed is left as it was).
[[nodiscard]] bool parse_section_list(std::string_view list, SectionsCollapsed& listed) noexcept;

class SettingsWindow final {
public:
    /// @param look the look in use at start (applied by the caller).
    /// @param levels the levels in use at start (level_set.hpp), for the Levels page.
    SettingsWindow(const Appearance& look, const LevelSet& levels) noexcept;

    /// Draws the window while @p open is true. Colour changes are applied at once (apply_theme()); a font change
    /// is handed over through take_font_change(), because the font atlas is rebuilt between frames.
    void draw(bool& open) noexcept;

    /// Whether the font or its size changed since the last call; if so, @p path (empty: the system's default
    /// monospace font) and @p size.
    [[nodiscard]] bool take_font_change(std::string& path, std::uint32_t& size) noexcept;

    /// Shows the Levels page the next time the window is drawn.
    void show_levels_page() noexcept;

    /// Whether the Levels page applied (or saved) other levels since the last call; if so, @p levels.
    [[nodiscard]] bool take_levels_change(LevelSet& levels) noexcept;

    /// The format file in use (its path; "" when there is none): the Format page edits and saves it (else
    /// format_path()).
    void set_format_file(const std::string& path) noexcept;

    /// Shows the Format page the next time the window is drawn.
    void show_format_page() noexcept;

    /// Whether the Format page applied (or saved) a format since the last call; if so, its text @p text (a format
    /// file's, checked with the levels in use) or @p none (no format: every line is guessed).
    [[nodiscard]] bool take_format_change(std::string& text, bool& none) noexcept;

    /// Whether "Reset layout" was clicked since the last call: the sections go back to their first places.
    [[nodiscard]] bool take_layout_reset() noexcept;

private:
    /// One row of the Levels page: a level being edited.
    struct LevelRow final {
        Level id{Level::kInfo};
        std::array<char, kMaxLevelNameBytes + 1U> name{};
        std::array<char, 192U> words{};  // Its extra words, separated by commas or spaces.
        LevelInfo info{};                // Style (the terminal's), emphasis, colour; name and words come from above.
    };

    void edit_levels(const LevelSet& levels) noexcept;
    /// The rows as a LevelSet; false and @p problem when they do not make one.
    [[nodiscard]] bool build_levels(LevelSet& levels, std::string& problem) const noexcept;
    void draw_look() noexcept;
    void draw_levels() noexcept;
    void draw_level_rows() noexcept;
    void draw_level_buttons() noexcept;

    struct ThemeEntry final {
        std::string label;  // In the list: the name, and "(file)" for the user's theme files.
        Appearance look{};
    };

    void find_themes() noexcept;
    void choose_theme(std::size_t index) noexcept;
    void draw_themes() noexcept;
    void draw_colors() noexcept;
    void draw_font() noexcept;
    void draw_buttons() noexcept;

    Appearance current_{};
    Appearance saved_{};
    std::vector<ThemeEntry> themes_{};
    std::size_t selected_{0U};
    std::vector<SystemFont> fonts_{};
    std::array<char, 512U> font_path_{};
    std::array<char, kMaxThemeNameBytes + 1U> theme_name_{};
    bool font_changed_{false};
    bool layout_reset_{false};
    std::string font_message_{};  // Why the font file typed in was not used ("Use"); empty when it was.
    std::string message_{};

    std::vector<LevelRow> level_rows_{};
    Level default_level_{Level::kInfo};
    RemovedLevels removed_{RemovedLevels::kHide};
    LevelSet levels_in_use_{};
    std::array<char, kMaxLevelNameBytes + 1U> new_level_{};
    bool levels_changed_{false};
    bool select_levels_{false};
    std::string levels_message_{};

    // The Format page: the file's text in an editor (kMaxFormatFileBytes + 1 bytes), checked as it is typed against
    // levels_in_use_, and a line to try it on.
    void draw_format() noexcept;
    void load_format_text() noexcept;
    void draw_format_check(const LineFormat& format, takt::Status status, std::size_t line) noexcept;
    void draw_format_buttons(bool valid) noexcept;
    void save_format(const std::string& path) noexcept;
    std::string format_file_{};  // The file edited and saved ("" : format_path()).
    std::vector<char> format_text_{};
    bool format_loaded_{false};
    std::array<char, 1024U> format_try_{};
    bool format_changed_{false};
    bool format_none_{false};
    std::string format_applied_{};  // The text handed over by take_format_change().
    bool select_format_{false};
    std::string format_message_{};
    bool format_message_error_{false};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_SETTINGS_WINDOW_HPP
