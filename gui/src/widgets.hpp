/// @file widgets.hpp
/// @brief The small drawing helpers logwerk-gui's sections share: text in the theme's colours, the level colours,
///        chips (toggles drawn as rounded buttons), a row of controls that wraps, and the words of a failed file
///        dialog. Dear ImGui's thread, inside a frame.

#ifndef LOGW_GUI_WIDGETS_HPP
#define LOGW_GUI_WIDGETS_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "imgui.h"
#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/text/format.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

/// 0xRRGGBB as Dear ImGui's colour.
[[nodiscard]] ImVec4 rgb_color(std::uint32_t rgb) noexcept;

/// The colour a level's name is drawn in: the levels file's `color.` when it has one; else the theme's for a
/// built-in level (Settings) and the palette's for a level of the user's (level_set.hpp).
[[nodiscard]] ImVec4 level_color(const LevelSet& levels, Level level) noexcept;

/// The theme's dim text colour.
[[nodiscard]] ImVec4 dim_color() noexcept;

/// A log line's message: in its level's colour when the level is emphasised (ERROR and FATAL by default), else as
/// text.
[[nodiscard]] ImVec4 message_color(const LevelSet& levels, Level level) noexcept;

/// @p value as text (not a format string).
void text(std::string_view value) noexcept;

/// @p value as text in @p color.
void colored_text(const ImVec4& color, std::string_view value) noexcept;

/// Writes @p value right-aligned in the current table column.
void right_aligned_text(std::string_view value) noexcept;

/// @p time as a view.
[[nodiscard]] std::string_view time_text(const TimeOfDayText& time) noexcept;

/// A toggle drawn as a rounded chip: filled in @p color when @p on, else the field colour with dim text.
/// @return true when clicked.
bool chip(const char* label, bool on, const ImVec4& color) noexcept;

/// A small dot in @p color, as tall as a text line, before what follows on the line.
void level_dot(const ImVec4& color) noexcept;

/// Puts the next control, @p width wide, after the previous one on its line when it fits in the window, else
/// on the next line. @p first is true before the first control of a row of controls (and is then cleared).
void continue_line(float width, bool& first) noexcept;

/// The width of a button labelled @p label.
[[nodiscard]] float button_width(std::string_view label) noexcept;

/// Why choose_save_path() gave no path, for the Export and Autosave dialogs (kNotSupported is said by the caller).
[[nodiscard]] std::string save_dialog_problem(takt::Status status) noexcept;

/// @p value sanitised for the window (a server's names and paths, a command): no control characters, valid UTF-8.
[[nodiscard]] std::string shown_text(std::string_view value) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_WIDGETS_HPP
