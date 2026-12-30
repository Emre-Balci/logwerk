/// @file file_dialog.hpp
/// @brief The system's dialogs: where to save an export, a program to run, a file to copy (from letterwerk's GUI,
///        which opens files).

#ifndef LOGW_GUI_FILE_DIALOG_HPP
#define LOGW_GUI_FILE_DIALOG_HPP

#include <string>

#include "logw/log/export.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

/// Shows the system's Save dialog for a file of @p format and waits until the user closes it (the window does not
/// draw meanwhile). Windows: the common Save dialog (GetSaveFileNameW), which asks before replacing a file. Linux:
/// `zenity --file-selection --save --confirm-overwrite`, or `kdialog --getsavefilename` when zenity is missing.
/// @param suggested the file name (or path) the dialog starts with, UTF-8; on Linux it must not contain a single
///        quote (it goes into a shell command in single quotes); on Windows it may.
/// @param[out] path the chosen file, UTF-8; empty when the user cancelled, and on error.
/// @return kOk (a path, or cancelled); kNotSupported when Linux has neither zenity nor kdialog; kResourceLimit
///         when the path is longer than the dialog's buffer; kInvalidArgument when the dialog fails or, on Linux,
///         @p suggested contains a single quote.
[[nodiscard]] takt::Status choose_save_path(ExportFormat format, const std::string& suggested,
                                            std::string& path) noexcept;

/// Shows the system's Open dialog for a program to run (Windows: programs and scripts first — *.exe, *.bat, *.cmd,
/// *.com, *.ps1 — then all files; Linux: all files) and waits until the user closes it. Windows: GetOpenFileNameW;
/// Linux: `zenity --file-selection`, or `kdialog --getopenfilename`.
/// @param[out] path the chosen file, UTF-8; empty when the user cancelled, and on error.
/// @return as choose_save_path().
[[nodiscard]] takt::Status choose_program(std::string& path) noexcept;

/// Shows the system's Open dialog for any file (to copy to a server) and waits until the user closes it: as
/// choose_program(), with all files and its own title.
[[nodiscard]] takt::Status choose_file(std::string& path) noexcept;

/// Shows the system's Save dialog for any file (a file copied from a server) and waits until the user closes it; it
/// asks before replacing a file. Windows: GetSaveFileNameW; Linux: `zenity --file-selection --save
/// --confirm-overwrite`, or `kdialog --getsavefilename`.
/// @param suggested the name it starts with (Linux keeps only its letters, digits and . _ - +).
/// @return as choose_save_path().
[[nodiscard]] takt::Status choose_save_file(const std::string& suggested, std::string& path) noexcept;

/// @p path as the first word of a command for the system's shell, in @p command: Windows (cmd.exe) in double quotes
/// when it holds a space or one of & ( ) ^ ; , = (a path cannot hold a double quote there), and a .ps1 script run by
/// "powershell -NoProfile -File"; POSIX (/bin/sh) in single quotes when it holds anything but letters, digits and
/// / . _ - +, each single quote written as '\''.
/// @return kOk; on Windows kInvalidArgument (and @p command empty) for a path with % or !, which cmd.exe expands
///         (%NAME%; !NAME! with delayed expansion) even inside double quotes, with no escape there.
[[nodiscard]] takt::Status quote_for_shell(const std::string& path, std::string& command) noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_FILE_DIALOG_HPP
