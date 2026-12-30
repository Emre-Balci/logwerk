/// @file gui_open_with.cpp
/// @brief "Open with" of Edit file: the copy here of the server's file opened in an editor of the user's choice.
///        The copy gets the text of logwerk's editor first; while it is open in the other editor, the copy is read
///        about once a second, and what that editor saves comes into logwerk's editor, so that Send back sends it.
///        The editors chosen and the default one are kept in "<settings folder>/editors.conf" (editors.hpp).

#include "gui_app.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "file_dialog.hpp"
#include "imgui.h"
#include "logw/log/wall_clock.hpp"
#include "logw/text/format.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "open_with.hpp"
#include "settings_window.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "widgets.hpp"

namespace logw::gui {
namespace {

/// The menu of "Open with".
constexpr const char* kOpenWithMenu{"##open-with"};
/// How often the copy is read while another editor has it, in seconds.
constexpr double kWatchSeconds{1.0};

/// "<settings folder>/editors.conf", or "" when the folder is not known.
std::string editors_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/editors.conf");
}

void hover_tip(const std::string_view tip) noexcept {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        text(tip);
        ImGui::EndTooltip();
    }
}

/// Why @p program did not open, for the note.
std::string open_problem(const std::string& program, const takt::Status status) noexcept {
    const std::string name{shown_text(editor_label(program))};
    if (status == takt::Status::kNotFound) {
        return (program == kSystemEditor) ? std::string{"xdg-open is not installed: choose a program instead"}
                                          : (name + " was not found (" + shown_text(program) + ")");
    }
    if (status == takt::Status::kNotSupported) {
        return std::string{"the system has no application for this file: choose a program instead"};
    }
    return "cannot start " + name + " (" + shown_text(program) + ")";
}

/// The menu's editors: those chosen before (most recent first), then those that every system has, when not listed.
std::vector<std::string> menu_editors(const EditorList& editors) noexcept {
    std::vector<std::string> shown{editors.programs};
#if defined(_WIN32)
    constexpr std::array<std::string_view, 2U> kBuiltin{{"Notepad.exe", kSystemEditor}};
#else
    constexpr std::array<std::string_view, 1U> kBuiltin{{kSystemEditor}};
#endif
    for (const std::string_view program : kBuiltin) {
        if (std::find(shown.begin(), shown.end(), program) == shown.end()) {
            shown.emplace_back(program);
        }
    }
    return shown;
}

}  // namespace

void GuiApp::draw_open_with() noexcept {
    if (!editors_loaded_) {
        editors_loaded_ = true;
        const std::string path{editors_path()};
        if (!path.empty()) {
            std::vector<char> bytes(kMaxEditorsFileBytes + 1U);
            const takt::Result<std::size_t> read{
                takt::read_text_file(path.c_str(), takt::Span<char>{bytes.data(), bytes.size()})};
            if (read.has_value()) {  // A missing file: no editors chosen yet.
                static_cast<void>(parse_editors(std::string_view{bytes.data(), read.value()}, editors_));
            }
        }
    }
    const std::string& standard{editors_.default_program};
    if (standard.empty()) {
        if (ImGui::Button("Open with...")) {
            ImGui::OpenPopup(kOpenWithMenu);
        }
        hover_tip(
            "Opens the copy here in another editor: what you save there comes back here, and Send back sends "
            "it.\nThe menu can make your choice the default.");
    } else {
        if (ImGui::Button(("Open in " + editor_label(standard) + "##edit-open").c_str())) {
            open_edit_with(standard);
        }
        hover_tip("Opens the copy here in " + shown_text(standard) +
                  ", the default editor: what you save there comes back here, and Send back sends it.");
        ImGui::SameLine(0.0F, 0.0F);
        if (ImGui::ArrowButton("##edit-open-with", ImGuiDir_Down)) {
            ImGui::OpenPopup(kOpenWithMenu);
        }
        hover_tip("Open with another editor, or change the default.");
    }
    draw_open_with_menu();
}

void GuiApp::draw_open_with_menu() noexcept {
    if (!ImGui::BeginPopup(kOpenWithMenu)) {
        return;
    }
    std::string chosen{};
    ImGui::TextDisabled("Open the copy in");
    const std::vector<std::string> shown{menu_editors(editors_)};
    for (std::size_t index{0U}; index < shown.size(); ++index) {
        const std::string& program{shown.at(index)};
        const bool standard{program == editors_.default_program};
        const std::string label{shown_text(editor_label(program)) + (standard ? "  (default)" : "") + "##editor" +
                                std::to_string(index)};
        if (ImGui::MenuItem(label.c_str())) {
            chosen = program;
        }
        hover_tip(shown_text(program));
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Choose a program...")) {
        std::string picked{};
        const takt::Status browsed{choose_program(picked)};
        if (takt::is_ok(browsed) && !picked.empty()) {
            chosen = picked;
        } else if (browsed == takt::Status::kNotSupported) {
            edit_note_ = "no file dialog here (install zenity or kdialog)";
            edit_note_error_ = true;
        } else {
            // Cancelled.
        }
    }
    ImGui::Separator();
    static_cast<void>(ImGui::Checkbox("Make it the default", &editor_make_default_));
    hover_tip("The editor you choose now becomes the default: \"Open in\" then opens it in one click.");
    if (!editors_.default_program.empty()) {
        if (ImGui::MenuItem("Clear the default")) {
            editors_.default_program.clear();
            save_editors();
        }
        hover_tip("\"Open with...\" then asks each time.");
    }
    if (!chosen.empty()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (!chosen.empty()) {
        if (takt::is_ok(remember_editor(editors_, chosen))) {
            if (editor_make_default_) {
                editors_.default_program = chosen;
                editor_make_default_ = false;
            }
            save_editors();
        }
        open_edit_with(chosen);
    }
}

void GuiApp::save_editors() noexcept {
    const std::string path{editors_path()};
    if (path.empty()) {
        return;  // No settings folder: the choice lasts until logwerk ends.
    }
    const std::string text_of_file{format_editors(editors_)};
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as the file functions take them.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> contents{reinterpret_cast<const std::uint8_t*>(text_of_file.data()),
                                                  text_of_file.size()};
    const takt::Status written{takt::write_file(path.c_str(), contents, 0x180U)};
    if (!takt::is_ok(written)) {
        edit_note_ = "cannot save the editors in " + path + ": " + std::string{takt::to_string(written)};
        edit_note_error_ = true;
    }
}

void GuiApp::open_edit_with(const std::string& program) noexcept {
    if (edit_file_.empty() || edit_copy_.empty() || edit_job_.busy()) {
        return;
    }
    edit_note_.clear();
    edit_note_error_ = false;
    // The other editor starts from what logwerk's editor has (changes not sent back included).
    take_external_edits();
    const std::string bytes{from_edit_text(std::string_view{edit_text_.data()}, edit_format_)};
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as the file functions take them.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> contents{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
    const takt::Status written{takt::write_file(edit_copy_.c_str(), contents, 0x180U)};
    if (!takt::is_ok(written)) {
        edit_note_ = "cannot write the copy " + edit_copy_ + ": " + std::string{takt::to_string(written)};
        edit_note_error_ = true;
        return;
    }
    edit_copy_bytes_ = bytes;
    const takt::Status opened{open_with(program, edit_copy_)};
    if (!takt::is_ok(opened)) {
        edit_note_ = open_problem(program, opened);
        edit_note_error_ = true;
        return;
    }
    edit_external_ = editor_label(program);
    edit_watched_at_ = ImGui::GetTime();
    edit_note_ = "open in " + shown_text(edit_external_) + ": what you save there comes here; then Send back";
}

void GuiApp::watch_edit_copy() noexcept {
    if (edit_external_.empty() || edit_job_.busy() || edit_text_active_) {
        return;  // Not while the copy is sent or reloaded, nor while you type here.
    }
    const double now{ImGui::GetTime()};
    if ((now - edit_watched_at_) < kWatchSeconds) {
        return;
    }
    edit_watched_at_ = now;
    take_external_edits();
}

void GuiApp::take_external_edits() noexcept {
    if (edit_external_.empty() || edit_copy_.empty()) {
        return;
    }
    std::vector<char> bytes(kMaxEditBytes + 1U);
    const takt::Result<std::size_t> read{
        takt::read_text_file(edit_copy_.c_str(), takt::Span<char>{bytes.data(), bytes.size()})};
    if (!read.has_value()) {
        // Being saved (an editor that replaces the file), too big, or not text: tried again later; a file that stays
        // too big is not taken.
        if (read.status() == takt::Status::kOutOfRange) {
            edit_note_ = "the copy is larger than 1 MB now: what " + shown_text(edit_external_) + " saved is not taken";
            edit_note_error_ = true;
        }
        return;
    }
    const std::string_view saved{bytes.data(), read.value()};
    if (saved == std::string_view{edit_copy_bytes_}) {
        return;
    }
    std::string taken{};
    EditFormat format{};
    if (!takt::is_ok(to_edit_text(saved, taken, format))) {
        edit_note_ = "what " + shown_text(edit_external_) + " saved is not text (UTF-8): it is not taken";
        edit_note_error_ = true;
        edit_copy_bytes_.assign(saved);  // Said once, not every second.
        return;
    }
    edit_copy_bytes_.assign(saved);
    edit_text_.assign(kMaxEditBytes + 1U, char{0});
    static_cast<void>(taken.copy(edit_text_.data(), taken.size()));
    edit_changed_ = true;
    const TimeOfDayText now{format_time_of_day(unix_now_ms(), utc_offset_)};
    edit_note_ =
        "took what " + shown_text(edit_external_) + " saved at " + std::string{now.data(), 8U} + ": Send back sends it";
    edit_note_error_ = false;
}

}  // namespace logw::gui
