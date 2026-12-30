/// @file gui_profiles.cpp
/// @brief logwerk-gui's profiles: every field of "Run a command" (On this machine, Over SSH, File transfer, Debug over
///        SSH) saved together under a name, and loaded back in one click. A profile is a file
///        "<settings folder>/profiles/<name>.conf" in the settings file's syntax (gui_config.hpp: format_gui_profile(),
///        load_gui_config()); the password is never in it (Remember password keeps it in the credential store).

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

#include "imgui.h"
#include "logw/terminal/gui_config.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "settings_window.hpp"
#include "widgets.hpp"

namespace logw::gui {
namespace {

/// Most profiles listed; most entries of the profiles folder looked at.
constexpr std::size_t kMaxProfiles{100U};
constexpr std::size_t kMaxProfileFolderEntries{1000U};
/// The profiles' file extension.
constexpr std::string_view kProfileExtension{".conf"};
/// Save as's and Remove's dialogs.
constexpr const char* kSaveAsDialog{"Save profile##dialog"};
constexpr const char* kRemoveDialog{"Remove profile##dialog"};

/// "<settings folder>/profiles", or "" when the folder is not known.
std::string profiles_folder() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/profiles");
}

/// The file of profile @p name.
std::string profile_file(const std::string& name) noexcept {
    return profiles_folder() + "/" + name + std::string{kProfileExtension};
}

/// Puts @p text into the text field @p field (cut to fit, the rest zeroed).
template <std::size_t N>
void set_text(std::array<char, N>& field, const std::string_view text) noexcept {
    field.fill(char{0});
    static_cast<void>(text.copy(field.data(), std::min(text.size(), N - 1U)));
}

/// The text of field @p field without spaces and tabs at either end.
template <std::size_t N>
std::string field_text(const std::array<char, N>& field) noexcept {
    const std::string_view text{field.data()};
    const std::size_t first{text.find_first_not_of(" \t")};
    if (first == std::string_view::npos) {
        return std::string{};
    }
    return std::string{text.substr(first, text.find_last_not_of(" \t") - first + 1U)};
}

/// @p path made absolute against the working folder when it is a relative path on this machine (a profile is read
/// back from its own folder); unchanged when it is empty, absolute, or cannot be made so.
std::string absolute_path(const std::string& path) noexcept {
    if (path.empty()) {
        return path;
    }
    std::error_code error{};
    const std::filesystem::path made{std::filesystem::absolute(std::filesystem::u8path(path), error)};
    return error ? path : made.generic_u8string();
}

/// Why a profile could not be read or written, in words.
std::string status_words(const takt::Status status) noexcept {
    if (status == takt::Status::kNotFound) {
        return "it is not there any more";
    }
    if ((status == takt::Status::kInvalidArgument) || (status == takt::Status::kResourceLimit)) {
        return "a field holds what a profile cannot (a line break, a host or user with a space, a \" or % in a path "
               "here, or too long)";
    }
    return std::string{takt::to_string(status)};
}

}  // namespace

void GuiApp::refresh_profiles() noexcept {
    profiles_listed_ = true;
    profiles_.clear();
    const std::string folder{profiles_folder()};
    std::error_code error{};
    if (folder.empty() || !std::filesystem::is_directory(std::filesystem::u8path(folder), error)) {
        return;
    }
    std::filesystem::directory_iterator entry{std::filesystem::u8path(folder), error};
    // Bounded: at most kMaxProfileFolderEntries entries are looked at, and kMaxProfiles kept.
    for (std::size_t looked{0U}; !error && (entry != std::filesystem::directory_iterator{}) &&
                                 (looked < kMaxProfileFolderEntries) && (profiles_.size() < kMaxProfiles);
         ++looked) {
        const std::string file{entry->path().filename().u8string()};
        if ((file.size() > kProfileExtension.size()) &&
            (std::string_view{file}.substr(file.size() - kProfileExtension.size()) == kProfileExtension)) {
            const std::string name{file.substr(0U, file.size() - kProfileExtension.size())};
            if (valid_profile_name(name)) {
                profiles_.push_back(name);
            }
        }
        entry.increment(error);
    }
    std::sort(profiles_.begin(), profiles_.end());
}

GuiConfig GuiApp::profile_from_fields() const noexcept {
    GuiConfig profile{};
    profile.local_command = field_text(local_command_);
    profile.ssh_host = field_text(host_);
    profile.ssh_port = ((port_ > 0) && (port_ <= 65535)) ? static_cast<std::uint16_t>(port_) : std::uint16_t{0U};
    profile.ssh_user = field_text(user_);
    profile.ssh_command = field_text(ssh_command_);
    profile.transfer_upload_file = absolute_path(field_text(upload_file_));
    profile.transfer_upload_folder = field_text(upload_folder_);
    profile.transfer_download_file = field_text(download_remote_);
    profile.transfer_download_to = absolute_path(field_text(download_local_));
    profile.transfer_edit_file = field_text(edit_remote_);
    DebugSettings debug{debug_fields()};
    profile.debug_program = debug.program;
    profile.debug_arguments = debug.arguments;
    profile.debug_folder = debug.folder;
    profile.debug_gdbserver = debug.gdbserver;
    profile.debug_gdb = debug.gdb;
    profile.debug_symbols = absolute_path(debug.symbols);
    profile.debug_sysroot = absolute_path(debug.sysroot);
    profile.debug_commands = std::move(debug.commands);
    profile.debug_core = field_text(debug_core_);
    return profile;
}

void GuiApp::fields_from_profile(const GuiConfig& profile) noexcept {
    set_text(local_command_, profile.local_command);
    set_text(host_, profile.ssh_host);
    port_ = (profile.ssh_port != 0U) ? static_cast<std::int32_t>(profile.ssh_port) : 22;
    set_text(user_, profile.ssh_user);
    set_text(ssh_command_, profile.ssh_command);
    // The password typed for the server before is not this profile's: wiped (an empty field uses the remembered one).
    volatile char* const bytes{password_.data()};
    for (std::size_t i{0U}; i < password_.size(); ++i) {
        bytes[i] = char{0};
    }
    set_text(upload_file_, profile.transfer_upload_file);
    set_text(upload_folder_, profile.transfer_upload_folder);
    set_text(download_remote_, profile.transfer_download_file);
    set_text(download_local_, profile.transfer_download_to);
    set_text(edit_remote_, profile.transfer_edit_file);
    const DebugSettings defaults{};
    set_text(debug_program_, profile.debug_program);
    set_text(debug_arguments_, profile.debug_arguments);
    set_text(debug_folder_, profile.debug_folder);
    set_text(debug_gdbserver_, profile.debug_gdbserver.empty() ? defaults.gdbserver : profile.debug_gdbserver);
    set_text(debug_gdb_, profile.debug_gdb.empty() ? defaults.gdb : profile.debug_gdb);
    set_text(debug_symbols_, profile.debug_symbols);
    set_text(debug_sysroot_, profile.debug_sysroot);
    std::string commands{};
    for (const std::string& command : profile.debug_commands) {
        commands.append(command);
        commands.push_back('\n');
    }
    std::fill(debug_commands_.begin(), debug_commands_.end(), char{0});
    static_cast<void>(commands.copy(debug_commands_.data(), std::min(commands.size(), debug_commands_.size() - 1U)));
    set_text(debug_core_, profile.debug_core);
}

void GuiApp::load_profile(const std::string& name) noexcept {
    GuiConfig profile{};
    std::size_t line{0U};
    const std::string path{profile_file(name)};
    const takt::Status status{load_gui_config(path.c_str(), profile, line)};
    profile_note_error_ = !takt::is_ok(status);
    if (profile_note_error_) {
        profile_note_ = "profile " + name + " not loaded" +
                        ((line > 0U) ? (" (line " + std::to_string(line) + ")") : "") + ": " + status_words(status);
        refresh_profiles();
        return;
    }
    fields_from_profile(profile);
    profile_ = name;
    profile_note_ = "profile " + name + " loaded";
    password_note_.clear();
}

void GuiApp::save_profile(const std::string& name) noexcept {
    const std::string path{profile_file(name)};
    const takt::Status status{profiles_folder().empty() ? takt::Status::kNotSupported
                                                        : save_gui_profile(path.c_str(), profile_from_fields())};
    profile_note_error_ = !takt::is_ok(status);
    if (profile_note_error_) {
        profile_note_ = "profile " + name + " not saved: " +
                        ((status == takt::Status::kNotSupported) ? std::string{"no settings folder is known"}
                                                                 : status_words(status));
        return;
    }
    profile_ = name;
    profile_note_ = "profile " + name + " saved (the password is not: Remember password keeps it)";
    refresh_profiles();
}

void GuiApp::remove_profile(const std::string& name) noexcept {
    std::error_code error{};
    const bool removed{std::filesystem::remove(std::filesystem::u8path(profile_file(name)), error)};
    profile_note_error_ = !removed;
    profile_note_ =
        removed ? ("profile " + name + " removed") : ("profile " + name + " not removed: " + error.message());
    if (removed && (profile_ == name)) {
        profile_.clear();
    }
    refresh_profiles();
}

void GuiApp::draw_profile_row() noexcept {
    if (!profiles_listed_) {
        refresh_profiles();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Profile");
    ImGui::SameLine();
    draw_profile_list();
    ImGui::SameLine();
    ImGui::BeginDisabled(profile_.empty());
    if (ImGui::Button("Save##profile")) {
        save_profile(profile_);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", profile_.empty() ? "Load a profile or use Save as... first."
                                                 : "Save every field of these tabs into this profile.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Save as...##profile")) {
        set_text(profile_name_, profile_);
        ImGui::OpenPopup(kSaveAsDialog);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(profile_.empty());
    if (ImGui::Button("Remove##profile")) {
        ImGui::OpenPopup(kRemoveDialog);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    draw_settings_transfer_buttons();
    if (!profile_note_.empty()) {
        ImGui::SameLine();
        colored_text(profile_note_error_ ? theme_color(ThemeColor::kError) : dim_color(),
                     std::string_view{shown_text(profile_note_)});
    }
}

void GuiApp::draw_profile_list() noexcept {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0F);
    const std::string preview{profile_.empty() ? std::string{profiles_.empty() ? "(none saved)" : "(choose one)"}
                                               : profile_};
    if (ImGui::BeginCombo("##profile", preview.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            refresh_profiles();  // Files added or removed by hand show up.
        }
        std::size_t chosen{profiles_.size()};
        for (std::size_t i{0U}; i < profiles_.size(); ++i) {
            if (text_selectable(static_cast<int>(i), std::string_view{profiles_[i]}, profiles_[i] == profile_,
                                nullptr)) {
                chosen = i;
            }
        }
        if (profiles_.empty()) {
            colored_text(dim_color(), "No profile yet: Save as... saves the fields under a name.");
        }
        ImGui::EndCombo();
        if (chosen < profiles_.size()) {
            load_profile(std::string{profiles_[chosen]});
        }
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Choose a profile to fill every field of these tabs with it: the command, the server,\n"
            "the transfer's paths and the debugging setup. The password is not in it.");
        ImGui::EndTooltip();
    }
}

void GuiApp::draw_profile_dialogs() noexcept {
    if (ImGui::BeginPopupModal(kSaveAsDialog, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        text("Every field of On this machine, Over SSH, File transfer and Debug over SSH, under a name.");
        colored_text(dim_color(), "Not the password: tick Remember password to keep it in the system's store.");
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20.0F);
        const bool entered{ImGui::InputTextWithHint("##profile-name", "name", profile_name_.data(),
                                                    profile_name_.size(), ImGuiInputTextFlags_EnterReturnsTrue)};
        const std::string name{field_text(profile_name_)};
        const bool valid{valid_profile_name(name)};
        const bool exists{std::find(profiles_.begin(), profiles_.end(), name) != profiles_.end()};
        if (!name.empty() && !valid) {
            colored_text(
                theme_color(ThemeColor::kError),
                "Letters, digits, spaces, _ - and . only, at most 64, not starting or ending with . or a space.");
        } else if (exists) {
            colored_text(theme_color(ThemeColor::kWarn), "A profile of that name is replaced.");
        } else {
            // A new name: nothing to say.
        }
        ImGui::BeginDisabled(!valid);
        const bool save{ImGui::Button("Save##profile-dialog")};
        ImGui::EndDisabled();
        if ((save || entered) && valid) {
            save_profile(name);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##profile-dialog") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal(kRemoveDialog, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        text(std::string_view{"Remove the profile " + profile_ + "? The fields stay as they are."});
        if (ImGui::Button("Remove##profile-dialog")) {
            remove_profile(std::string{profile_});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##profile-remove") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace logw::gui
