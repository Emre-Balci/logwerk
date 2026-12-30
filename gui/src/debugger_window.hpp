/// @file debugger_window.hpp
/// @brief logwerk-gui's Debugger window: the program under gdb, step by step — Continue (F5),
///        Pause, Next (F10), Step (F11), Finish (Shift+F11), Stop; the source where it stopped, from this machine's
///        files, with its breakpoints (a click left of a line sets or removes one); the threads, the selected thread's
///        frames (a click selects one) and the selected frame's variables; the breakpoints; gdb's console with a
///        command line. The program's own output stays in the logs, with where it stopped.
///        The Debugger window holds the toolbar and a dock space; each pane (Source, Stack, Variables, Threads,
///        Breakpoints, gdb console) is a dockable window that starts there and can be moved, tabbed, docked in the
///        main window or floated.

#ifndef LOGW_GUI_DEBUGGER_WINDOW_HPP
#define LOGW_GUI_DEBUGGER_WINDOW_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "imgui.h"
#include "logw/terminal/gdb_session.hpp"

namespace logw::gui {

/// Largest source file shown, in bytes.
inline constexpr std::size_t kMaxSourceBytes{8388608U};  // 8 MiB

class DebuggerWindow final {
public:
    /// Draws the window while @p open, over @p gdb (whose update() the debug job calls each frame). Call it between
    /// ImGui::NewFrame() and ImGui::Render(), after the main window.
    /// @return true when Stop was pressed or the window closed: the job then ends the debugging run.
    [[nodiscard]] bool draw(bool& open, GdbSession& gdb) noexcept;

    /// Forgets the source shown (a new run).
    void reset() noexcept;

    /// Puts the panes back in their first places the next time the window is drawn (Settings > Reset layout).
    void reset_layout() noexcept;

private:
    /// @p focused: whether the Debugger or one of its panes had the focus (the keys act then).
    static void draw_toolbar(GdbSession& gdb, bool focused, bool& stop) noexcept;
    /// The panes in their first places in @p dockspace, @p size large, each with its tab bar hidden: the source, the
    /// stack, variables, threads and breakpoints one under another to its right, and gdb's console under both.
    static void build_layout(ImGuiID dockspace, ImVec2 size) noexcept;
    void draw_source(GdbSession& gdb) noexcept;
    void draw_stack(GdbSession& gdb) noexcept;
    static void draw_threads(GdbSession& gdb) noexcept;
    static void draw_variables(const GdbSession& gdb) noexcept;
    void draw_breakpoints(GdbSession& gdb) noexcept;
    void draw_console(GdbSession& gdb) noexcept;
    /// Shows the source of @p frame (its file read once, at most kMaxSourceBytes), scrolled to its line.
    void show_frame(const DebugFrame& frame) noexcept;
    void toggle_breakpoint(GdbSession& gdb, std::uint32_t line) noexcept;

    std::string source_key_{};   // The frame's file the source was looked for.
    std::string source_file_{};  // That file as compiled: breakpoints set from the source name it.
    std::string source_path_{};  // The file read; empty when none was found.
    std::vector<std::string> source_lines_{};
    std::string source_note_{};       // Why no source shows.
    std::uint32_t current_line_{0U};  // The frame's line, marked.
    bool scroll_source_{false};
    std::string last_stop_{};         // The stop last shown (to show each new stop's source once).
    std::uint64_t console_seen_{0U};  // GdbSession::console_appended() when the console last scrolled.
    std::array<char, 1024U> command_{};
    std::array<char, 1024U> break_file_{};
    std::int32_t break_line_{1};
    bool focused_{false};         // The Debugger or a pane had the focus in the last frame.
    bool layout_checked_{false};  // Whether the first draw looked for a saved layout (else build_layout()).
    bool layout_reset_{false};    // reset_layout() was called: build_layout() at the next draw.
};

}  // namespace logw::gui

#endif  // LOGW_GUI_DEBUGGER_WINDOW_HPP
