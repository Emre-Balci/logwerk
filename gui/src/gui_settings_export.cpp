/// @file gui_settings_export.cpp
/// @brief logwerk-gui's Export... and Import... of the Profile row (the user's request, 2026-12-16): every setting of
///        the settings folder (settings_bundle.hpp: the settings file, the profiles, the saved commands, the editors,
///        the levels, the format, the look, the theme files, the layout) in one file, to take to another machine.
///        Never a password: Remember password keeps those in this machine's credential store.

#include "gui_app.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "file_dialog.hpp"
#include "imgui.h"
#include "logw/terminal/settings_bundle.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "saved_commands.hpp"
#include "settings_window.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "widgets.hpp"

namespace logw::gui {
namespace {

constexpr const char* kExportDialog{"Export settings##dialog"};
constexpr const char* kImportDialog{"Import settings##dialog"};

/// The dialogs' text wraps at this many font sizes.
constexpr float kDialogWidthEms{34.0F};

[[nodiscard]] std::size_t part_index(const SettingsPart part) noexcept {
    return static_cast<std::size_t>(part);
}

/// The parts kept as several files (a count is shown for them).
[[nodiscard]] bool folder_part(const SettingsPart part) noexcept {
    return (part == SettingsPart::kProfiles) || (part == SettingsPart::kThemes);
}

/// Wrapped dim text.
void dim_wrapped(const std::string_view value) noexcept {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * kDialogWidthEms);
    colored_text(dim_color(), value);
    ImGui::PopTextWrapPos();
}

/// Why a file could not be read or written, in words.
[[nodiscard]] std::string file_words(const takt::Status status) noexcept {
    if (status == takt::Status::kNotFound) {
        return "it is not there";
    }
    if (status == takt::Status::kPermissionDenied) {
        return "permission denied";
    }
    if (status == takt::Status::kResourceLimit) {
        return "it is too large (at most 16 MiB in all, 1 MiB a file, 256 files)";
    }
    return std::string{takt::to_string(status)};
}

}  // namespace

void GuiApp::open_export_dialog() noexcept {
    SettingsBundle everything{};
    const std::string folder{user_settings_directory()};
    const takt::Status status{folder.empty() ? takt::Status::kNotSupported
                                             : collect_settings(folder, kAllSettingsParts, everything)};
    if (!takt::is_ok(status)) {
        profile_note_error_ = true;
        profile_note_ =
            "settings not exported: " +
            ((status == takt::Status::kNotSupported) ? std::string{"no settings folder is known"} : file_words(status));
        return;
    }
    export_counts_ = count_parts(everything);
    // The layout is in Dear ImGui's memory even before its file is first written.
    if (ImGui::GetIO().IniFilename != nullptr) {
        export_counts_.at(part_index(SettingsPart::kLayout)) = 1U;
    }
    ImGui::OpenPopup(kExportDialog);
}

void GuiApp::export_settings() noexcept {
    std::string path{};
    const takt::Status chosen{choose_save_file(std::string{kSettingsBundleFile}, path)};
    if (!takt::is_ok(chosen)) {
        profile_note_error_ = true;
        profile_note_ = (chosen == takt::Status::kNotSupported)
                            ? std::string{"no file dialog here (install zenity or kdialog)"}
                            : save_dialog_problem(chosen);
        return;
    }
    if (!path.empty()) {  // Else cancelled.
        export_settings_to(path);
    }
}

void GuiApp::export_settings_to(const std::string& path) noexcept {
    const std::string folder{user_settings_directory()};
    SettingsBundle bundle{};
    takt::Status status{collect_settings(folder, export_parts_, bundle)};
    if (takt::is_ok(status) && export_parts_.at(part_index(SettingsPart::kLayout)) &&
        (ImGui::GetIO().IniFilename != nullptr)) {
        // The places as they are now, not as the file had them at the last exit.
        const std::string layout{ImGui::SaveIniSettingsToMemory()};
        const auto old{std::find_if(bundle.files.begin(), bundle.files.end(), [](const BundleFile& file) noexcept {
            return file.part == SettingsPart::kLayout;
        })};
        if (old != bundle.files.end()) {
            old->bytes = layout;
        } else {
            bundle.files.push_back(BundleFile{"layout.ini", SettingsPart::kLayout, layout});
        }
    }
    std::string text{};
    if (takt::is_ok(status)) {
        status = format_settings_bundle(bundle, text);
    }
    if (!takt::is_ok(status)) {
        profile_note_error_ = true;
        profile_note_ = "settings not exported: " + file_words(status);
        return;
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    const takt::Status written{takt::write_file_atomically(path.c_str(), bytes, 0x180U)};
    profile_note_error_ = !takt::is_ok(written);
    profile_note_ =
        profile_note_error_
            ? ("settings not exported to " + shown_text(path) + ": " + file_words(written))
            : ("exported " + std::to_string(bundle.files.size()) + " settings files to " + shown_text(path));
}

void GuiApp::open_import_dialog() noexcept {
    std::string path{};
    const takt::Status chosen{choose_file(path)};
    if (!takt::is_ok(chosen)) {
        profile_note_error_ = true;
        profile_note_ = (chosen == takt::Status::kNotSupported)
                            ? std::string{"no file dialog here (install zenity or kdialog)"}
                            : ("the Open dialog could not open (" + std::string{takt::to_string(chosen)} + ")");
        return;
    }
    if (!path.empty()) {  // Else cancelled.
        read_import_file(path);
    }
}

void GuiApp::read_import_file(const std::string& path) noexcept {
    const std::string folder{user_settings_directory()};
    if (folder.empty()) {
        profile_note_error_ = true;
        profile_note_ = "settings not imported: no settings folder is known";
        return;
    }
    std::vector<std::uint8_t> buffer(kMaxBundleBytes + 1U);
    const takt::Result<std::size_t> count{takt::read_file(path.c_str(), buffer)};
    SettingsBundle bundle{};
    std::size_t line{0U};
    takt::Status status{
        count.has_value()
            ? takt::Status::kOk
            : ((count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status())};
    if (takt::is_ok(status)) {
        // Deviation (MISRA C++:2023 Rule 8.2.5): the bytes read as chars, which may alias any object.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const std::string_view text{reinterpret_cast<const char*>(buffer.data()), count.value()};
        status = parse_settings_bundle(text, bundle, line);
    }
    if (!takt::is_ok(status)) {
        profile_note_error_ = true;
        profile_note_ = "not imported: " + shown_text(path) +
                        ((status == takt::Status::kInvalidArgument)
                             ? (" is not a file of logwerk's Export, or it was changed or cut short" +
                                ((line > 0U) ? (" (line " + std::to_string(line) + ")") : std::string{}))
                         : (status == takt::Status::kNotSupported) ? std::string{" was made by a newer logwerk"}
                                                                   : (": " + file_words(status)));
        return;
    }
    import_file_ = path;
    import_notes_ = check_settings_bundle(bundle, folder);
    import_counts_ = count_parts(bundle);
    import_replaces_.fill(0U);
    for (const BundleFile& file : bundle.files) {
        std::error_code error{};
        if (std::filesystem::exists(std::filesystem::u8path(folder + "/" + file.path), error)) {
            ++import_replaces_.at(part_index(file.part));
        }
    }
    for (std::size_t i{0U}; i < kSettingsPartCount; ++i) {
        import_parts_.at(i) = import_counts_.at(i) > 0U;
    }
    import_bundle_ = std::move(bundle);
    ImGui::OpenPopup(kImportDialog);
}

void GuiApp::import_settings() noexcept {
    std::size_t written{0U};
    std::string failed{};
    const takt::Status status{
        write_settings(user_settings_directory(), import_bundle_, import_parts_, written, failed)};
    profile_note_error_ = !takt::is_ok(status);
    if (profile_note_error_) {
        profile_note_ = "import stopped at " + failed + ": " + file_words(status) + " (" + std::to_string(written) +
                        " files imported before it)";
    } else {
        profile_note_ = "imported " + std::to_string(written) + " settings files";
        const auto next_start = [this](const SettingsPart part) noexcept {
            return import_parts_.at(part_index(part)) && (import_counts_.at(part_index(part)) > 0U);
        };
        if (next_start(SettingsPart::kSettingsFile) || next_start(SettingsPart::kLevels) ||
            next_start(SettingsPart::kFormat) || next_start(SettingsPart::kAppearance) ||
            next_start(SettingsPart::kThemes) || next_start(SettingsPart::kLayout)) {
            profile_note_.append(": restart logwerk to use them all");
        }
    }
    if (import_parts_.at(part_index(SettingsPart::kLayout)) &&
        (import_counts_.at(part_index(SettingsPart::kLayout)) > 0U) && (written > 0U)) {
        // Dear ImGui writes its places at exit: they would replace the imported layout before the next start.
        ImGui::GetIO().IniFilename = nullptr;
    }
    // What is read from the folder when it is used: ready now.
    profiles_listed_ = false;
    editors_loaded_ = false;
    static_cast<void>(commands_.load(settings_.local_saved, settings_.ssh_saved, saved_commands_path()));
}

void GuiApp::draw_settings_transfer_buttons() noexcept {
    if (ImGui::Button("Export settings...##settings")) {
        open_export_dialog();
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Save every setting in one file, to import on another machine: the profiles, the saved\n"
            "commands, the settings file, the levels, the format, the look, the layout. Never a "
            "password.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import settings...##settings")) {
        open_import_dialog();
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Take the settings of a file made by Export settings... (on this machine or another): you choose\n"
            "which, and see what each replaces first.");
        ImGui::EndTooltip();
    }
}

void GuiApp::draw_settings_transfer_dialogs() noexcept {
    if (ImGui::BeginPopupModal(kExportDialog, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        text("Every setting in one file, to import on another machine with Import settings...");
        bool any{false};
        for (std::size_t i{0U}; i < kSettingsPartCount; ++i) {
            const SettingsPart part{settings_part_at(i)};
            const std::size_t count{export_counts_.at(i)};
            std::string label{settings_part_label(part)};
            if (count == 0U) {
                label.append(" (none here)");
            } else if (folder_part(part)) {
                label.append(" (" + std::to_string(count) + ")");
            } else {
                // One file: no count.
            }
            label.append("##export-" + std::to_string(i));
            ImGui::BeginDisabled(count == 0U);
            bool ticked{export_parts_.at(i) && (count > 0U)};
            if (ImGui::Checkbox(label.c_str(), &ticked)) {
                export_parts_.at(i) = ticked;
            }
            ImGui::EndDisabled();
            any = any || ticked;
        }
        dim_wrapped(
            "Never in it: passwords (Remember password keeps them in this machine's credential store), "
            "known_hosts, and the files the settings name elsewhere (a banner picture, a font, gdb's "
            "symbols). Paths on this machine are kept as they are.");
        ImGui::BeginDisabled(!any);
        const bool save{ImGui::Button("Export...##export-dialog")};
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel{ImGui::Button("Cancel##export-dialog") || ImGui::IsKeyPressed(ImGuiKey_Escape)};
        if (save || cancel) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        if (save) {
            export_settings();  // After the popup: the system's dialog waits for the user.
        }
    }
    if (ImGui::BeginPopupModal(kImportDialog, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        text(std::string_view{"From " + shown_text(import_file_) + ":"});
        bool any{false};
        for (std::size_t i{0U}; i < kSettingsPartCount; ++i) {
            const SettingsPart part{settings_part_at(i)};
            const std::size_t count{import_counts_.at(i)};
            if (count == 0U) {
                continue;
            }
            std::string label{settings_part_label(part)};
            const std::size_t replaces{import_replaces_.at(i)};
            if (folder_part(part)) {
                label.append(" (" + std::to_string(count) +
                             ((replaces > 0U) ? (", " + std::to_string(replaces) + " replacing those of the same name")
                                              : std::string{}) +
                             ")");
            } else if (replaces > 0U) {
                label.append(" (replaces the one here)");
            } else {
                // New here.
            }
            label.append("##import-" + std::to_string(i));
            bool ticked{import_parts_.at(i)};
            if (ImGui::Checkbox(label.c_str(), &ticked)) {
                import_parts_.at(i) = ticked;
            }
            any = any || ticked;
        }
        if (!any && std::all_of(import_counts_.begin(), import_counts_.end(),
                                [](const std::size_t count) noexcept { return count == 0U; })) {
            colored_text(dim_color(), "The file holds no settings.");
        }
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kDialogWidthEms);
        for (const BundleNote& note : import_notes_) {
            SettingsPart part{};
            if (settings_bundle_part(note.path, part) && import_parts_.at(part_index(part))) {
                colored_text(theme_color(note.problem ? ThemeColor::kError : ThemeColor::kWarn),
                             std::string_view{shown_text(note.path + ": " + note.text)});
            }
        }
        ImGui::PopTextWrapPos();
        dim_wrapped(
            "Only import settings from someone you trust: they name commands and programs logwerk runs. "
            "Profiles, saved commands and editors are ready at once; the rest is used from the next start. "
            "Other profiles and theme files here are kept.");
        ImGui::BeginDisabled(!any);
        const bool import{ImGui::Button("Import##import-dialog")};
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel{ImGui::Button("Cancel##import-dialog") || ImGui::IsKeyPressed(ImGuiKey_Escape)};
        if (import) {
            import_settings();
        }
        if (import || cancel) {
            import_bundle_ = SettingsBundle{};
            import_notes_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace logw::gui
