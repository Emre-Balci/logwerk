/// @file widgets.cpp
/// @brief logwerk-gui's shared drawing helpers: see widgets.hpp.

#include "widgets.hpp"

#include <string>
#include <string_view>

#include "imgui.h"
#include "imgui_internal.h"  // The window's work rectangle (continue_line()).
#include "logw/text/sanitize.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"

namespace logw::gui {

ImVec4 rgb_color(const std::uint32_t rgb) noexcept {
    constexpr float kScale{1.0F / 255.0F};
    return ImVec4{static_cast<float>((rgb >> 16U) & 0xFFU) * kScale, static_cast<float>((rgb >> 8U) & 0xFFU) * kScale,
                  static_cast<float>(rgb & 0xFFU) * kScale, 1.0F};
}

ImVec4 level_color(const LevelSet& levels, const Level level) noexcept {
    const LevelInfo& info{levels.info(level)};
    if (info.color.set) {
        return rgb_color(info.color.rgb);
    }
    if (is_builtin(level)) {
        return theme_color(level_theme_color(level));
    }
    return rgb_color(palette_color(level_index(level) - kLevelCount));
}

ImVec4 dim_color() noexcept {
    return theme_color(ThemeColor::kDim);
}

ImVec4 message_color(const LevelSet& levels, const Level level) noexcept {
    return levels.info(level).emphasis ? level_color(levels, level) : theme_color(ThemeColor::kText);
}

void text(const std::string_view value) noexcept {
    ImGui::TextUnformatted(value.data(), value.data() + value.size());
}

void colored_text(const ImVec4& color, const std::string_view value) noexcept {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    text(value);
    ImGui::PopStyleColor();
}

void right_aligned_text(const std::string_view value) noexcept {
    const float width{ImGui::CalcTextSize(value.data(), value.data() + value.size()).x};
    const float room{ImGui::GetContentRegionAvail().x};
    if (room > width) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (room - width));
    }
    text(value);
}

std::string_view time_text(const TimeOfDayText& time) noexcept {
    return std::string_view{time.data(), time.size()};
}

bool chip(const char* const label, const bool on, const ImVec4& color) noexcept {
    const ImVec4 frame{theme_color(ThemeColor::kFrame)};
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5F);
    ImGui::PushStyleColor(ImGuiCol_Button, on ? mix_colors(color, frame, 0.15F) : frame);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? color : mix_colors(frame, color, 0.35F));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, color);
    ImGui::PushStyleColor(ImGuiCol_Text, on ? theme_color(ThemeColor::kBackground) : theme_color(ThemeColor::kDim));
    const bool clicked{ImGui::Button(label)};
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    return clicked;
}

void level_dot(const ImVec4& color) noexcept {
    const float radius{ImGui::GetFontSize() * 0.26F};
    const ImVec2 at{ImGui::GetCursorScreenPos()};
    const ImVec2 center{at.x + radius + 1.0F, at.y + (ImGui::GetTextLineHeight() * 0.5F)};
    ImDrawList* const list{ImGui::GetWindowDrawList()};
    // A soft halo around it, so that it glows.
    const ImVec4 halo{color.x, color.y, color.z, color.w * 0.18F};
    list->AddCircleFilled(center, radius * 1.9F, ImGui::GetColorU32(halo));
    list->AddCircleFilled(center, radius, ImGui::GetColorU32(color));
    ImGui::Dummy(ImVec2{(radius * 2.0F) + ImGui::GetStyle().ItemInnerSpacing.x, ImGui::GetTextLineHeight()});
    ImGui::SameLine(0.0F, 0.0F);
}

void continue_line(const float width, bool& first) noexcept {
    if (!first) {
        const float spacing{ImGui::GetStyle().ItemSpacing.x};
        // The content's right edge, less room for a section's collapse arrow at the top right.
        const float right{ImGui::GetCurrentWindow()->WorkRect.Max.x - (ImGui::GetFontSize() * 0.6F)};
        if ((ImGui::GetItemRectMax().x + spacing + width) <= right) {
            ImGui::SameLine();
        }
    }
    first = false;
}

float button_width(const std::string_view label) noexcept {
    return ImGui::CalcTextSize(label.data(), label.data() + label.size()).x + (ImGui::GetStyle().FramePadding.x * 2.0F);
}

std::string save_dialog_problem(const takt::Status status) noexcept {
    std::string problem{};
    if (status == takt::Status::kResourceLimit) {
        problem = "the chosen path is too long: type a shorter one";
    } else if (status == takt::Status::kInvalidArgument) {
        problem = "the file dialog failed (on Linux, a name with a ' cannot be suggested to it): type the path";
    } else {
        problem = "the file dialog failed: " + std::string{takt::to_string(status)};
    }
    return problem;
}

std::string shown_text(const std::string_view value) noexcept {
    std::string out{};
    sanitize(value, out);
    return out;
}

}  // namespace logw::gui
