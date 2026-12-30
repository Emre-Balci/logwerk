/// @file debugger_window.cpp
/// @brief logwerk-gui's Debugger window: see debugger_window.hpp.

#include "debugger_window.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"  // The dock builder (the panes' default layout): Dear ImGui's internal API.
#include "logw/text/sanitize.hpp"
#include "look.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw::gui {
namespace {

/// The part of @p path after its last '/' or '\'.
std::string_view base_name(const std::string_view path) noexcept {
    const std::size_t separator{path.find_last_of("/\\")};
    return (separator == std::string_view::npos) ? path : path.substr(separator + 1U);
}

/// @p line with its tabs as spaces to the next multiple of 4 and its control characters made safe.
std::string shown_line(const std::string_view line) noexcept {
    std::string expanded{};
    // Bounded by the line.
    for (const char character : line) {
        if (character == '\t') {
            expanded.append(4U - (expanded.size() % 4U), ' ');
        } else if (character != '\r') {
            expanded.push_back(character);
        } else {
            // A '\r' of a "\r\n" file.
        }
    }
    std::string out{};
    sanitize(expanded, out);
    return out;
}

/// A button that is greyed out and does nothing unless @p enabled. @return whether it was pressed.
bool action_button(const char* const label, const bool enabled, const char* const tip) noexcept {
    ImGui::BeginDisabled(!enabled);
    const bool pressed{ImGui::Button(label)};
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(tip);
        ImGui::EndTooltip();
    }
    return pressed && enabled;
}

// The panes: dockable windows. "##debugger" keeps their ids apart from other windows' (it is not shown); their
// names are their ids in layout.ini.
constexpr const char* kSourceWindow{"Source##debugger"};
constexpr const char* kStackWindow{"Stack##debugger"};
constexpr const char* kVariablesWindow{"Variables##debugger"};
constexpr const char* kThreadsWindow{"Threads##debugger"};
constexpr const char* kBreakpointsWindow{"Breakpoints##debugger"};
constexpr const char* kConsoleWindow{"gdb console##debugger"};
/// Rows of gdb's console in the default layout, and the share of the width the stack and the rest take.
constexpr float kConsoleRows{9.0F};
constexpr float kPanelsShare{0.4F};

/// Begins pane @p name in the panels' colour, draws it with @p draw when it is shown, and ends it. @p focused
/// becomes true when the pane has the focus.
template <typename Draw>
void pane(const char* const name, bool& focused, const Draw& draw) noexcept {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, panel_color());
    const bool shown{ImGui::Begin(name, nullptr, ImGuiWindowFlags_None)};
    decorate_title_bar();
    ImGui::PopStyleColor();
    if (shown) {
        const MonoFont mono{};  // Code, stacks, variables and gdb's console: monospace.
        draw();
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        focused = true;
    }
    ImGui::End();
}

std::string frame_place(const DebugFrame& frame) noexcept {
    if (!frame.file.empty() && (frame.line > 0U)) {
        return frame.file + ":" + std::to_string(frame.line);
    }
    return frame.library.empty() ? frame.address : frame.library;
}

}  // namespace

void DebuggerWindow::reset() noexcept {
    source_key_.clear();
    source_file_.clear();
    source_path_.clear();
    source_lines_.clear();
    source_note_.clear();
    current_line_ = 0U;
    scroll_source_ = false;
    last_stop_.clear();
    console_seen_ = 0U;
}

bool DebuggerWindow::draw(bool& open, GdbSession& gdb) noexcept {
    bool stop{false};
    if (!open) {
        return stop;
    }
    // A new stop: its source, once (a click in the stack may show another frame's until the next stop).
    if (gdb.state() == DebugState::kStopped) {
        const DebugFrame& frame{gdb.stop_frame()};
        const std::string stop_key{gdb.stop_text() + "@" + frame.address + "#" + gdb.thread_id()};
        if (stop_key != last_stop_) {
            last_stop_ = stop_key;
            show_frame(frame);
        }
    } else {
        last_stop_.clear();
    }
    const ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    ImGui::SetNextWindowSize(ImVec2{viewport->WorkSize.x * 0.85F, viewport->WorkSize.y * 0.85F},
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + (viewport->WorkSize.x * 0.5F),
                                   viewport->WorkPos.y + (viewport->WorkSize.y * 0.5F)},
                            ImGuiCond_FirstUseEver, ImVec2{0.5F, 0.5F});
    bool visible{open};
    // The Debugger holds the toolbar and a dock space of its own, where its panes start (build_layout()).
    const bool shown{ImGui::Begin("Debugger", &visible, ImGuiWindowFlags_None)};
    decorate_title_bar();
    const ImGuiID dockspace{ImGui::GetID("##debugger-dock")};
    // Keys (F5, F10, ...) act while the Debugger or any of its panes has the focus: as of the last frame, since
    // the toolbar comes before the panes.
    bool focused{ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)};
    if (shown) {
        draw_toolbar(gdb, focused_, stop);
        if (!layout_checked_ || layout_reset_) {
            // A layout saved by an earlier start (layout.ini) has the Source's place; without one, the default.
            if (layout_reset_ || (ImGui::FindWindowSettingsByID(ImHashStr(kSourceWindow)) == nullptr)) {
                build_layout(dockspace, ImGui::GetContentRegionAvail());
            }
            layout_checked_ = true;
            layout_reset_ = false;
        }
        static_cast<void>(ImGui::DockSpace(dockspace));
    } else {
        // Hidden (a tab behind another): the panes docked in it stay there.
        static_cast<void>(ImGui::DockSpace(dockspace, ImVec2{0.0F, 0.0F}, ImGuiDockNodeFlags_KeepAliveOnly));
    }
    ImGui::End();
    // The panes, each a dockable window.
    pane(kSourceWindow, focused, [this, &gdb]() noexcept { draw_source(gdb); });
    pane(kStackWindow, focused, [this, &gdb]() noexcept { draw_stack(gdb); });
    pane(kVariablesWindow, focused, [&gdb]() noexcept { draw_variables(gdb); });
    pane(kThreadsWindow, focused, [&gdb]() noexcept { draw_threads(gdb); });
    pane(kBreakpointsWindow, focused, [this, &gdb]() noexcept { draw_breakpoints(gdb); });
    pane(kConsoleWindow, focused, [this, &gdb]() noexcept { draw_console(gdb); });
    focused_ = focused;
    if (!visible) {
        open = false;
        stop = true;  // Closing the window ends the debugging run.
    }
    return stop;
}

void DebuggerWindow::draw_toolbar(GdbSession& gdb, const bool focused, bool& stop) noexcept {
    const bool stopped{gdb.state() == DebugState::kStopped};
    const bool running{gdb.state() == DebugState::kRunning};
    const ImGuiIO& io{ImGui::GetIO()};
    const bool key_continue{focused && ImGui::IsKeyPressed(ImGuiKey_F5, false)};
    const bool key_next{focused && ImGui::IsKeyPressed(ImGuiKey_F10, false)};
    const bool key_step{focused && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F11, false)};
    const bool key_finish{focused && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F11, false)};
    if (action_button("Continue", stopped, "F5: run until a breakpoint, a crash or the end") ||
        (key_continue && stopped)) {
        gdb.continue_running();
    }
    ImGui::SameLine();
    if (action_button("Pause", running, "Stops the program where it is")) {
        gdb.interrupt();
    }
    ImGui::SameLine();
    if (action_button("Next", stopped, "F10: the next line, over calls") || (key_next && stopped)) {
        gdb.next();
    }
    ImGui::SameLine();
    if (action_button("Step", stopped, "F11: the next line, into calls") || (key_step && stopped)) {
        gdb.step();
    }
    ImGui::SameLine();
    if (action_button("Finish", stopped, "Shift+F11: until the function returns") || (key_finish && stopped)) {
        gdb.finish();
    }
    ImGui::SameLine();
    if (action_button("Stop", gdb.state() != DebugState::kEnded,
                      "Ends gdb here and the program on the server (as closing this window does)")) {
        stop = true;
    }
    ImGui::SameLine();
    std::string state{};
    switch (gdb.state()) {
        case DebugState::kIdle:
        case DebugState::kStarting:
            state = "gdb is connecting to gdbserver ...";
            break;
        case DebugState::kRunning:
            state = "running";
            break;
        case DebugState::kStopped: {
            const DebugFrame& frame{gdb.stop_frame()};
            state = ((gdb.stop_text() == "stopped") ? std::string{"stopped in "}
                                                    : ("stopped (" + gdb.stop_text() + ") in ")) +
                    frame.function;
            const std::string place{frame_place(frame)};
            if (!place.empty()) {
                state += " at " + place;
            }
            break;
        }
        case DebugState::kExited:
            state = "the program " + gdb.exit_text();
            break;
        case DebugState::kEnded:
        default:
            state = "gdb has ended";
            break;
    }
    ImGui::AlignTextToFramePadding();
    std::string shown{};
    sanitize(state, shown);
    const bool crash{(gdb.state() == DebugState::kStopped) && (gdb.stop_text().find("signal") == 0U)};
    ImGui::PushStyleColor(ImGuiCol_Text, crash ? theme_color(ThemeColor::kFatal) : theme_color(ThemeColor::kText));
    ImGui::TextUnformatted(shown.c_str());
    ImGui::PopStyleColor();
}

void DebuggerWindow::show_frame(const DebugFrame& frame) noexcept {
    current_line_ = frame.line;
    scroll_source_ = frame.line > 0U;
    const std::string key{frame.fullname.empty() ? frame.file : frame.fullname};
    if (key == source_key_) {
        return;  // Already shown: only the line moves.
    }
    source_key_ = key;
    source_file_ = frame.file;
    source_path_.clear();
    source_lines_.clear();
    source_note_.clear();
    if (key.empty()) {
        source_note_ = "No source here: " + frame.function + " has no line information (" + frame_place(frame) + ").";
        return;
    }
    std::vector<char> buffer(kMaxSourceBytes + 1U, char{0});
    std::string path{};
    takt::Result<std::size_t> read{takt::Result<std::size_t>::failure(takt::Status::kNotFound)};
    // The path gdb found (after set substitute-path), then the file as compiled (relative to the working folder).
    for (const std::string& candidate : {frame.fullname, frame.file}) {
        if (!candidate.empty() && !read.has_value()) {
            read = takt::read_text_file(candidate.c_str(), takt::Span<char>{buffer.data(), buffer.size()});
            path = candidate;
        }
    }
    if (!read.has_value()) {
        source_note_ = "The source " + key + " is not on this machine" +
                       ((read.status() == takt::Status::kOutOfRange) ? " (or is larger than 8 MiB)" : "") +
                       ". Give its folder with set substitute-path <from> <to> in Commands.";
        return;
    }
    source_path_ = path;
    const std::string_view text{buffer.data(), read.value()};
    std::size_t start{0U};
    // Bounded by the text: one line a round.
    while (start <= text.size()) {
        const std::size_t end{std::min(text.find('\n', start), text.size())};
        source_lines_.push_back(shown_line(text.substr(start, end - start)));
        if (end >= text.size()) {
            break;
        }
        start = end + 1U;
    }
}

void DebuggerWindow::toggle_breakpoint(GdbSession& gdb, const std::uint32_t line) noexcept {
    const std::string_view name{base_name(source_path_)};
    for (const DebugBreakpoint& breakpoint : gdb.breakpoints()) {
        const bool here{(breakpoint.line == line) &&
                        ((breakpoint.fullname == source_path_) || (base_name(breakpoint.file) == name))};
        if (here) {
            gdb.delete_breakpoint(breakpoint.number);
            return;
        }
    }
    gdb.insert_breakpoint(source_file_.empty() ? std::string{name} : source_file_, line);
}

void DebuggerWindow::draw_source(GdbSession& gdb) noexcept {
    if (source_lines_.empty()) {
        std::string note{source_note_.empty() ? std::string{"The source shows here when the program stops."}
                                              : source_note_};
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDim));
        ImGui::TextWrapped("%s", note.c_str());
        ImGui::PopStyleColor();
        return;
    }
    // The lines with a breakpoint in this file.
    std::vector<std::uint32_t> marked{};
    const std::string_view name{base_name(source_path_)};
    for (const DebugBreakpoint& breakpoint : gdb.breakpoints()) {
        if ((breakpoint.fullname == source_path_) || (base_name(breakpoint.file) == name)) {
            marked.push_back(breakpoint.line);
        }
    }
    const float line_height{ImGui::GetTextLineHeightWithSpacing()};  // A row and the spacing under it.
    const float text_height{ImGui::GetTextLineHeight()};
    if (scroll_source_ && (current_line_ > 0U)) {
        ImGui::SetScrollY(
            std::max(0.0F, (static_cast<float>(current_line_ - 1U) * line_height) - (ImGui::GetWindowHeight() * 0.4F)));
        scroll_source_ = false;
    }
    const float gutter{ImGui::CalcTextSize("00000 ").x + line_height};
    ImGuiListClipper clipper{};
    clipper.Begin(static_cast<int>(source_lines_.size()), line_height);
    // Bounded: ImGuiListClipper's steps over the visible lines.
    while (clipper.Step()) {
        for (int row{clipper.DisplayStart}; row < clipper.DisplayEnd; ++row) {
            const std::uint32_t number{static_cast<std::uint32_t>(row) + 1U};
            const ImVec2 origin{ImGui::GetCursorScreenPos()};
            ImDrawList* const draw{ImGui::GetWindowDrawList()};
            const bool current{(number == current_line_) && (gdb.state() == DebugState::kStopped)};
            if (current) {
                const ImVec4 tint{
                    mix_colors(theme_color(ThemeColor::kBackground), theme_color(ThemeColor::kAccent), 0.35F)};
                draw->AddRectFilled(origin, ImVec2{origin.x + ImGui::GetContentRegionAvail().x, origin.y + line_height},
                                    ImGui::ColorConvertFloat4ToU32(tint));
            }
            ImGui::PushID(row);
            // The margin: a click sets or removes a breakpoint on this line.
            // As tall as the text, so that each row is line_height with the item spacing, as the clipper counts.
            if (ImGui::InvisibleButton("##margin", ImVec2{line_height, text_height})) {
                toggle_breakpoint(gdb, number);
            }
            if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
                ImGui::TextUnformatted("Sets or removes a breakpoint on this line");
                ImGui::EndTooltip();
            }
            if (std::find(marked.begin(), marked.end(), number) != marked.end()) {
                draw->AddCircleFilled(ImVec2{origin.x + (line_height * 0.5F), origin.y + (text_height * 0.5F)},
                                      text_height * 0.3F,
                                      ImGui::ColorConvertFloat4ToU32(theme_color(ThemeColor::kError)));
            }
            ImGui::PopID();
            ImGui::SameLine(gutter - ImGui::CalcTextSize("00000 ").x);
            const std::string label{std::to_string(number)};
            ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDim));
            ImGui::TextUnformatted(label.c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine(gutter);
            ImGui::TextUnformatted(source_lines_[static_cast<std::size_t>(row)].c_str());
        }
    }
    clipper.End();
}

void DebuggerWindow::reset_layout() noexcept {
    layout_reset_ = true;
}

void DebuggerWindow::build_layout(const ImGuiID dockspace, const ImVec2 size) noexcept {
    ImGui::DockBuilderRemoveNode(dockspace);
    static_cast<void>(ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace));
    ImGui::DockBuilderSetNodeSize(dockspace, ImVec2{std::max(size.x, 1.0F), std::max(size.y, 1.0F)});
    // gdb's console along the bottom (about nine rows); above it the source, and to its right the stack, the
    // variables, the threads and the breakpoints one under another: each pane in a node of its own, since a node's
    // tab bar can be hidden only while it holds one window.
    const float console_rows{ImGui::GetTextLineHeightWithSpacing() * kConsoleRows};
    const float console_share{std::clamp(console_rows / std::max(size.y, 1.0F), 0.15F, 0.5F)};
    ImGuiID top{dockspace};
    const ImGuiID console{ImGui::DockBuilderSplitNode(top, ImGuiDir_Down, console_share, nullptr, &top)};
    ImGuiID source{top};
    ImGuiID panels{ImGui::DockBuilderSplitNode(source, ImGuiDir_Right, kPanelsShare, nullptr, &source)};
    // The stack and the variables 30 % of the column each, the threads and the breakpoints 20 %.
    const ImGuiID stack{ImGui::DockBuilderSplitNode(panels, ImGuiDir_Up, 0.3F, nullptr, &panels)};
    const ImGuiID variables{ImGui::DockBuilderSplitNode(panels, ImGuiDir_Up, 0.43F, nullptr, &panels)};
    const ImGuiID threads{ImGui::DockBuilderSplitNode(panels, ImGuiDir_Up, 0.5F, nullptr, &panels)};
    const ImGuiID breakpoints{panels};
    ImGui::DockBuilderDockWindow(kSourceWindow, source);
    ImGui::DockBuilderDockWindow(kStackWindow, stack);
    ImGui::DockBuilderDockWindow(kVariablesWindow, variables);
    ImGui::DockBuilderDockWindow(kThreadsWindow, threads);
    ImGui::DockBuilderDockWindow(kBreakpointsWindow, breakpoints);
    ImGui::DockBuilderDockWindow(kConsoleWindow, console);
    const std::array<ImGuiID, 6U> nodes{{source, stack, variables, threads, breakpoints, console}};
    for (const ImGuiID node : nodes) {
        hide_tab_bar(node);
    }
    ImGui::DockBuilderFinish(dockspace);
}

void DebuggerWindow::draw_stack(GdbSession& gdb) noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_SizingStretchProp};
    if (!ImGui::BeginTable("##stack", 3, kFlags)) {
        return;
    }
    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Function");
    ImGui::TableSetupColumn("Where");
    ImGui::TableHeadersRow();
    for (const DebugFrame& frame : gdb.frames()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const std::string level{std::to_string(frame.level)};
        if (ImGui::Selectable(level.c_str(), frame.level == gdb.frame_level(), ImGuiSelectableFlags_SpanAllColumns)) {
            gdb.select_frame(frame.level);
            show_frame(frame);
        }
        ImGui::TableNextColumn();
        std::string function{};
        sanitize(frame.function, function);
        ImGui::TextUnformatted(function.c_str());
        ImGui::TableNextColumn();
        std::string place{};
        sanitize(frame_place(frame), place);
        ImGui::TextUnformatted(place.c_str());
    }
    ImGui::EndTable();
}

void DebuggerWindow::draw_variables(const GdbSession& gdb) noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable};
    if (!ImGui::BeginTable("##variables", 3, kFlags)) {
        return;
    }
    ImGui::TableSetupColumn("Name");
    ImGui::TableSetupColumn("Value");
    ImGui::TableSetupColumn("Type");
    ImGui::TableHeadersRow();
    for (const DebugVariable& variable : gdb.variables()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        std::string name{};
        sanitize(variable.argument ? (variable.name + " (argument)") : variable.name, name);
        ImGui::TextUnformatted(name.c_str());
        ImGui::TableNextColumn();
        std::string value{};
        sanitize(variable.value.empty() ? std::string{"{...}"} : variable.value, value);
        ImGui::TextUnformatted(value.c_str());
        ImGui::TableNextColumn();
        std::string type{};
        sanitize(variable.type, type);
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDim));
        ImGui::TextUnformatted(type.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndTable();
}

void DebuggerWindow::draw_threads(GdbSession& gdb) noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_SizingStretchProp};
    if (!ImGui::BeginTable("##threads", 3, kFlags)) {
        return;
    }
    ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Thread");
    ImGui::TableSetupColumn("Where");
    ImGui::TableHeadersRow();
    for (const DebugThread& thread : gdb.threads()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(thread.id.c_str(), thread.id == gdb.thread_id(), ImGuiSelectableFlags_SpanAllColumns)) {
            gdb.select_thread(thread.id);
        }
        ImGui::TableNextColumn();
        std::string name{};
        sanitize(thread.name.empty() ? thread.target_id : (thread.name + " (" + thread.target_id + ")"), name);
        ImGui::TextUnformatted(name.c_str());
        ImGui::TableNextColumn();
        std::string place{};
        sanitize(thread.running ? std::string{"running"} : (thread.frame.function + " " + frame_place(thread.frame)),
                 place);
        ImGui::TextUnformatted(place.c_str());
    }
    ImGui::EndTable();
}

void DebuggerWindow::draw_breakpoints(GdbSession& gdb) noexcept {
    // A new one: file and line.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("File");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5F);
    static_cast<void>(ImGui::InputText("##break-file", break_file_.data(), break_file_.size()));
    ImGui::SameLine();
    ImGui::TextUnformatted("Line");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0F);
    if (ImGui::InputInt("##break-line", &break_line_, 0, 0)) {
        break_line_ = std::max(break_line_, 1);
    }
    ImGui::SameLine();
    const std::string file{break_file_.data()};
    if (action_button("Add", (gdb.state() == DebugState::kStopped) && !file.empty(),
                      "A breakpoint at the file (as compiled, e.g. main.c) and line; gdb sets breakpoints while the "
                      "program is stopped (Pause first)")) {
        gdb.insert_breakpoint(file, static_cast<std::uint32_t>(break_line_));
    }
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_SizingStretchProp};
    if (!ImGui::BeginTable("##breakpoints", 4, kFlags)) {
        return;
    }
    ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Where");
    ImGui::TableSetupColumn("Hits", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    const bool stopped{gdb.state() == DebugState::kStopped};
    for (const DebugBreakpoint& breakpoint : gdb.breakpoints()) {
        ImGui::TableNextRow();
        ImGui::PushID(breakpoint.number.c_str());
        ImGui::TableNextColumn();
        bool enabled{breakpoint.enabled};
        ImGui::BeginDisabled(!stopped);
        if (ImGui::Checkbox("##on", &enabled)) {
            gdb.enable_breakpoint(breakpoint.number, enabled);
        }
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        std::string where{};
        const std::string place{breakpoint.file.empty() ? breakpoint.location
                                                        : (breakpoint.file + ":" + std::to_string(breakpoint.line))};
        sanitize(breakpoint.number + "  " + place + (breakpoint.function.empty() ? "" : ("  " + breakpoint.function)),
                 where);
        ImGui::TextUnformatted(where.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(std::to_string(breakpoint.hits).c_str());
        ImGui::TableNextColumn();
        if (action_button("Delete", stopped, "Removes it (while the program is stopped)")) {
            gdb.delete_breakpoint(breakpoint.number);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void DebuggerWindow::draw_console(GdbSession& gdb) noexcept {
    const float input_height{ImGui::GetFrameHeightWithSpacing()};
    if (ImGui::BeginChild("##console", ImVec2{0.0F, -input_height}, ImGuiChildFlags_Borders)) {
        const std::vector<std::string>& lines{gdb.console_lines()};
        ImGuiListClipper clipper{};
        clipper.Begin(static_cast<int>(lines.size()));
        // Bounded: ImGuiListClipper's steps over the visible lines.
        while (clipper.Step()) {
            for (int row{clipper.DisplayStart}; row < clipper.DisplayEnd; ++row) {
                std::string shown{};
                sanitize(lines[static_cast<std::size_t>(row)], shown);
                ImGui::TextUnformatted(shown.c_str());
            }
        }
        clipper.End();
        // New text: show the newest. Told by the count of lines ever added, which also moves once the console is full
        // (kMaxConsoleLines) and its size stays.
        if (gdb.console_appended() != console_seen_) {
            console_seen_ = gdb.console_appended();
            ImGui::SetScrollHereY(1.0F);
        }
    }
    ImGui::EndChild();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("(gdb)");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputText("##gdb-command", command_.data(), command_.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
        gdb.console(std::string{command_.data()});
        command_.fill(char{0});
        ImGui::SetKeyboardFocusHere(-1);
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted("A command of gdb's own (print x, info registers, x/8x &buf, ...), run with Enter");
        ImGui::EndTooltip();
    }
}

}  // namespace logw::gui
