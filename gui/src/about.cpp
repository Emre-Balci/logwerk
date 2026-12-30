/// @file about.cpp
/// @brief logwerk-gui's About window: see about.hpp.

#include "about.hpp"

#include <GLFW/glfw3.h>  // GLFW's version and platform, and the system's OpenGL header (glGetString is OpenGL 1.0)

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "icon.hpp"
#include "imgui.h"
#include "logw/app/about.hpp"
#include "logw/terminal/picture.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "settings_window.hpp"
#include "takt/core/version.hpp"
#include "takt/numeric/float.hpp"

namespace logw::gui {
namespace {

/// LICENSE's copyright line.
constexpr std::string_view kCopyright{"Copyright (c) 2026 Emre BALCI"};
constexpr std::string_view kWhat{
    "Logs with levels, as they arrive: a header with each level's count and latest line, and the live logs below "
    "it. From a demo, a log file, another program's output, or commands run here or over SSH."};
/// The window's width, in characters of the font (less when the main window is narrower).
constexpr float kWidthCharacters{80.0F};
/// The icon's height, in text lines (rounded down to a whole scale of its 16-pixel picture).
constexpr float kIconLines{4.0F};
/// The frames the window is centred in after it opens: its body measures its height a frame after it is drawn.
constexpr std::uint32_t kCentringFrames{4U};
/// The most bytes of an OpenGL driver's name kept.
constexpr std::size_t kMaxDriverText{256U};

void text(const std::string_view value) noexcept {
    ImGui::TextUnformatted(value.data(), value.data() + value.size());
}

void wrapped(const std::string_view value) noexcept {
    ImGui::PushTextWrapPos(0.0F);
    text(value);
    ImGui::PopTextWrapPos();
}

void colored(const ImVec4& color, const std::string_view value) noexcept {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    wrapped(value);
    ImGui::PopStyleColor();
}

/// glGetString(@p name)'s text, at most kMaxDriverText bytes; "unknown" without one.
std::string driver_text(const GLenum name) noexcept {
    const GLubyte* const value{glGetString(name)};
    if (value == nullptr) {
        return std::string{"unknown"};
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): OpenGL gives its names as unsigned bytes of text.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const char* const characters{reinterpret_cast<const char*>(value)};
    std::size_t length{0U};
    while ((length < kMaxDriverText) && (characters[length] != '\0')) {
        ++length;
    }
    return (length == 0U) ? std::string{"unknown"} : std::string{characters, length};
}

std::string compiler_name() noexcept {
#if defined(__clang__)
    return "Clang " + std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__) + "." +
           std::to_string(__clang_patchlevel__);
#elif defined(__GNUC__)
    return "GCC " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__) + "." +
           std::to_string(__GNUC_PATCHLEVEL__);
#elif defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_VER / 100) + "." + std::to_string(_MSC_VER % 100) + " (" +
           std::to_string(_MSC_FULL_VER) + ")";
#else
    return std::string{"unknown"};
#endif
}

std::string system_name() noexcept {
#if defined(_WIN32)
    std::string name{"Windows"};
#elif defined(__linux__)
    std::string name{"Linux"};
#elif defined(__APPLE__)
    std::string name{"macOS"};
#else
    std::string name{"unknown"};
#endif
    name += ", " + std::to_string(sizeof(void*) * 8U) + "-bit";
    const int platform{glfwGetPlatform()};
    std::string_view windows{};
    if (platform == GLFW_PLATFORM_WIN32) {
        windows = "Win32";
    } else if (platform == GLFW_PLATFORM_X11) {
        windows = "X11";
    } else if (platform == GLFW_PLATFORM_WAYLAND) {
        windows = "Wayland";
    } else if (platform == GLFW_PLATFORM_COCOA) {
        windows = "Cocoa";
    } else {
        windows = "none";
    }
    return name + " (GLFW on " + std::string{windows} + ")";
}

std::string build_type() noexcept {
#if defined(NDEBUG)
    return std::string{"release (optimised)"};
#else
    return std::string{"debug (with assertions)"};
#endif
}

std::string glfw_version() noexcept {
    int major{0};
    int minor{0};
    int revision{0};
    glfwGetVersion(&major, &minor, &revision);
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(revision);
}

/// A table of @p rows: two columns (a name and its value), or three with a licence and headers.
void draw_table(const char* const id, const std::vector<AboutWindow::Row>& rows, const bool libraries) noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp};
    if (!ImGui::BeginTable(id, libraries ? 3 : 2, kFlags)) {
        return;
    }
    if (libraries) {
        ImGui::TableSetupColumn("Library", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthStretch, 1.3F);
        ImGui::TableSetupColumn("Licence", ImGuiTableColumnFlags_WidthStretch, 2.9F);
        ImGui::TableHeadersRow();
    } else {
        ImGui::TableSetupColumn("what", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("is", ImGuiTableColumnFlags_WidthStretch, 4.2F);
    }
    for (const AboutWindow::Row& row : rows) {
        ImGui::TableNextRow();
        static_cast<void>(ImGui::TableNextColumn());
        colored(theme_color(ThemeColor::kDebug), row.name);
        static_cast<void>(ImGui::TableNextColumn());
        wrapped(row.value.empty() ? std::string_view{"-"} : std::string_view{row.value});
        if (libraries) {
            static_cast<void>(ImGui::TableNextColumn());
            wrapped(row.licence);
        }
    }
    ImGui::EndTable();
}

}  // namespace

void AboutWindow::gather() noexcept {
    gathered_ = true;
    title_ = "logwerk " + std::string{version()};
    libraries_.clear();
    libraries_.push_back(Row{"taktwerk", TAKT_VERSION_STRING, "MIT License, Emre BALCI"});
    libraries_.push_back(Row{"Dear ImGui", ImGui::GetVersion(), "MIT License, Omar Cornut"});
    libraries_.push_back(Row{"GLFW", glfw_version(), "zlib/libpng License, Marcus Geelnard and Camilla Löwy"});
    std::string left_out{};
    if (ssh_supported()) {
        const std::string_view crypto{ssh_crypto_library()};
        std::string value{ssh_library_version()};
        if (!crypto.empty()) {
            value += ", with " + std::string{crypto};
        }
        libraries_.push_back(Row{"libssh2", value, "BSD 3-Clause License, Sara Golemon, Daniel Stenberg and others"});
    } else {
        left_out = "SSH and File transfer (built without libssh2)";
    }
    if (pictures_supported()) {
        libraries_.push_back(Row{"letterwerk", std::string{pictures_library_version()}, "MIT License, Emre BALCI"});
        libraries_.push_back(Row{"stb_image", "", "MIT License or public domain, Sean Barrett"});
    } else {
        left_out += std::string{left_out.empty() ? "" : "; "} + "picture banners (built without letterwerk)";
    }

    const std::string folder{user_settings_directory()};
    build_.clear();
    build_.push_back(Row{"System", system_name(), ""});
    build_.push_back(Row{"Compiler", compiler_name(), ""});
    build_.push_back(Row{"Build", build_type(), ""});
    build_.push_back(Row{"OpenGL", driver_text(GL_VERSION), ""});
    build_.push_back(Row{"Graphics", driver_text(GL_RENDERER) + " (" + driver_text(GL_VENDOR) + ")", ""});
    build_.push_back(
        Row{"Settings folder", folder.empty() ? std::string{"none (APPDATA or HOME is not set)"} : folder, ""});
    if (!left_out.empty()) {
        build_.push_back(Row{"Left out", left_out, ""});
    }

    details_ = title_ + "\n";
    for (const Row& row : build_) {
        details_ += row.name + ": " + row.value + "\n";
    }
    details_ += "Libraries:";
    for (std::size_t i{0U}; i < libraries_.size(); ++i) {
        details_ += std::string{(i == 0U) ? " " : ", "} + libraries_[i].name;
        if (!libraries_[i].value.empty()) {
            details_ += " " + libraries_[i].value;
        }
    }
    details_ += "\n";
}

void AboutWindow::draw(bool& open) noexcept {
    if (!open) {
        copied_ = false;
        focus_ = false;
        frames_ = 0U;
        return;
    }
    if (!gathered_) {
        gather();
    }
    const float row{ImGui::GetTextLineHeightWithSpacing()};
    const std::uint32_t side{icon_size(takt::saturating_cast<std::uint32_t>(row * kIconLines))};
    if (icon_.width() != side) {
        icon_.upload(icon_rgba(side), side, side);
    }

    const ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    const float width{std::min(ImGui::CalcTextSize("M").x * kWidthCharacters, viewport->WorkSize.x * 0.95F)};
    // A fixed width (the tables and the wrapped text fill it), and the height of what is in it.
    ImGui::SetNextWindowSizeConstraints(ImVec2{width, 0.0F}, ImVec2{width, viewport->WorkSize.y * 0.95F});
    if (frames_ < kCentringFrames) {
        ++frames_;  // Then it stays where the user moves it.
        ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + (viewport->WorkSize.x * 0.5F),
                                       viewport->WorkPos.y + (viewport->WorkSize.y * 0.5F)},
                                ImGuiCond_Always, ImVec2{0.5F, 0.5F});
    }
    ImGui::SetNextWindowBgAlpha(1.0F);  // Opaque, as Help: the logs moving behind it would make it hard to read.
    if (focus_) {
        ImGui::SetNextWindowFocus();
        focus_ = false;
    }
    constexpr ImGuiWindowFlags kFlags{ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize};
    const bool shown{ImGui::Begin("About logwerk", &open, kFlags)};
    decorate_title_bar();
    if (shown) {
        // The body scrolls when the window is too short for it; the buttons stay in view under it.
        const ImGuiStyle& style{ImGui::GetStyle()};
        const float buttons{ImGui::GetFrameHeight() + (style.ItemSpacing.y * 3.0F) + style.SeparatorTextBorderSize};
        const float most{(viewport->WorkSize.y * 0.95F) - ImGui::GetFrameHeight() - (style.WindowPadding.y * 2.0F) -
                         buttons};
        ImGui::SetNextWindowSizeConstraints(ImVec2{0.0F, row}, ImVec2{width, std::max(most, row)});
        if (ImGui::BeginChild("body", ImVec2{0.0F, 0.0F}, ImGuiChildFlags_AutoResizeY)) {
            draw_body();
        }
        ImGui::EndChild();
        draw_buttons(open);
    }
    ImGui::End();
}

void AboutWindow::draw_body() noexcept {
    const float character{ImGui::CalcTextSize("M").x};
    if (!icon_.empty()) {
        const float side{static_cast<float>(icon_.width())};
        ImGui::Image(icon_.id(), ImVec2{side, side});
        ImGui::SameLine(0.0F, character * 2.0F);
    }
    ImGui::BeginGroup();
    colored(theme_color(ThemeColor::kText), title_);
    wrapped(kWhat);
    ImGui::Spacing();
    colored(theme_color(ThemeColor::kDim), std::string{kCopyright} + ". MIT License.");
    ImGui::EndGroup();

    ImGui::Spacing();
    ImGui::SeparatorText("Made with");
    draw_table("libraries", libraries_, true);
    colored(theme_color(ThemeColor::kDim),
            "Each is used under its licence; the full texts are in logwerk's source, "
            "in LICENSE and in the folders under external/.");
    ImGui::Spacing();
    ImGui::SeparatorText("This build");
    draw_table("build", build_, false);
}

void AboutWindow::draw_buttons(bool& open) noexcept {
    ImGui::Separator();
    if (ImGui::Button("Copy details")) {
        ImGui::SetClipboardText(details_.c_str());
        copied_ = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("Copies the version, this build and the libraries' versions, for a bug report.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) {
        open = false;
    }
    if (copied_) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        colored(theme_color(ThemeColor::kDim), "copied to the clipboard");
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        open = false;
    }
}

}  // namespace logw::gui
