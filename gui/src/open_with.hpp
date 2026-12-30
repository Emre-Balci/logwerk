/// @file open_with.hpp
/// @brief Opens a file in another program ("Edit file" > "Open with"), which runs on by itself.

#ifndef LOGW_GUI_OPEN_WITH_HPP
#define LOGW_GUI_OPEN_WITH_HPP

#include <string>

#include "takt/core/status.hpp"

namespace logw::gui {

/// Starts @p program with @p file, the one argument, and returns without waiting for it; the program runs on when
/// logwerk ends. @p program kSystemEditor (editors.hpp) opens @p file in the system's own application for it.
/// Windows: ShellExecuteExW (a program's name is found as Run finds it, e.g. "notepad"; with kSystemEditor and no
/// application for the file, Windows asks which one). POSIX: /bin/sh starts it in the background, in a session of
/// its own (the program's name is looked up in PATH; kSystemEditor runs xdg-open), with no terminal: a terminal
/// editor such as vi needs a script that opens a terminal for it.
/// @return kOk; kNotFound when the program is not found (or, POSIX, xdg-open is missing); kNotSupported when Windows
///         has no application for the file; kInvalidArgument for an empty program or file, or when it cannot start.
[[nodiscard]] takt::Status open_with(const std::string& program, const std::string& file) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_OPEN_WITH_HPP
