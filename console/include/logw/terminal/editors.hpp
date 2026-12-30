/// @file editors.hpp
/// @brief The editors "Edit file" opens its copy in ("Open with"): the programs chosen, most recent first, and the
///        default one, kept in editors.conf in the user's settings folder. A file of lines `editor=<program>` and
///        `default=<program>`; the program "system" is the system's own application for the file.

#ifndef LOGW_TERMINAL_EDITORS_HPP
#define LOGW_TERMINAL_EDITORS_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace logw {

/// Most programs the list keeps: choosing another drops the one used longest ago.
inline constexpr std::size_t kMaxEditors{8U};
/// Longest program path kept, in bytes.
inline constexpr std::size_t kMaxEditorBytes{4096U};
/// Largest editors file read, in bytes.
inline constexpr std::size_t kMaxEditorsFileBytes{65536U};
/// The program that stands for the system's own application for the file (its file association, xdg-open).
inline constexpr std::string_view kSystemEditor{"system"};

struct EditorList final {
    std::vector<std::string> programs{};  ///< Chosen, most recent first, at most kMaxEditors, each once.
    std::string default_program{};        ///< Opened by "Open in"; "" when none is set.
};

/// The editors file's @p text into @p list: its `editor=` lines (empty, too long or repeated ones skipped, at most
/// kMaxEditors) and its last `default=` line (an empty one: none). Other lines and '\r' at their end are ignored.
/// @return kOk; kResourceLimit for a text longer than kMaxEditorsFileBytes (@p list is then empty).
[[nodiscard]] takt::Status parse_editors(std::string_view text, EditorList& list) noexcept;

/// @p list as the editors file's text: a comment line, the `default=` line when one is set, then an `editor=` line
/// for each program.
[[nodiscard]] std::string format_editors(const EditorList& list) noexcept;

/// Puts @p program first in @p list (it moves there when listed already); the last one goes when the list would
/// hold more than kMaxEditors.
/// @return kOk; kInvalidArgument for an empty program or one with a line break; kResourceLimit for one longer than
///         kMaxEditorBytes. The list is unchanged on error.
[[nodiscard]] takt::Status remember_editor(EditorList& list, std::string_view program) noexcept;

/// How @p program is named in the window: "System default app" for kSystemEditor, else its file name without
/// its folder and without an extension of up to four letters (".exe", ".cmd", ...): "C:\Tools\Notepad++.exe" is
/// "Notepad++", "/usr/bin/gedit" is "gedit".
[[nodiscard]] std::string editor_label(std::string_view program) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_EDITORS_HPP
