/// @file look.cpp
/// @brief logwerk-gui's look: see look.hpp.

#include "look.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "imgui_impl_opengl3.h"
#include "imgui_internal.h"  // The dock nodes' flags (hide_tab_bar()): Dear ImGui's internal API.
#include "takt/file/file.hpp"

namespace logw::gui {
namespace {

ThemeColors g_colors{builtin_theme(0U).colors};

/// The monospace font of the atlas load_fonts() built last (nullptr: Dear ImGui's default font stands for it).
ImFont* g_mono_font{nullptr};

/// The interface's proportional font a little larger than the monospace one: at the same size its letters look
/// smaller (a taller line for the same height of letters).
constexpr float kInterfaceScale{1.1F};

ImVec4 vec(const ThemeRgb color, const float alpha = 1.0F) noexcept {
    return ImVec4{static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F,
                  static_cast<float>(color.b) / 255.0F, alpha};
}

/// @p a moved towards @p b by @p amount (0: a, 1: b).
ImVec4 mix(const ImVec4& a, const ImVec4& b, const float amount) noexcept {
    return ImVec4{a.x + ((b.x - a.x) * amount), a.y + ((b.y - a.y) * amount), a.z + ((b.z - a.z) * amount),
                  a.w + ((b.w - a.w) * amount)};
}

ImVec4 with_alpha(const ImVec4& color, const float alpha) noexcept {
    return ImVec4{color.x, color.y, color.z, alpha};
}

ImVec4 get(const ThemeColor color) noexcept {
    return vec(g_colors[static_cast<std::size_t>(color)]);
}

// A font file is checked here before Dear ImGui sees it: stb_truetype (compiled privately, STBTT_STATIC, into
// imgui_draw.cpp, so not callable from here) reads the tables without knowing the file's size, and Dear ImGui
// asserts when stbtt_InitFont() fails. These checks are what stbtt_InitFont() needs, made with bounds.

/// The largest font file loaded: a monospace font with the ranges used here is far smaller.
constexpr std::uint64_t kMaxFontBytes{32U * 1024U * 1024U};
/// The smallest: a table directory with the required tables cannot be smaller (Dear ImGui asserts > 100 bytes).
constexpr std::uint64_t kMinFontBytes{256U};

std::uint32_t be16(const std::uint8_t* const p) noexcept {
    return (static_cast<std::uint32_t>(p[0U]) << 8U) | static_cast<std::uint32_t>(p[1U]);
}

std::uint32_t be32(const std::uint8_t* const p) noexcept {
    return (static_cast<std::uint32_t>(p[0U]) << 24U) | (static_cast<std::uint32_t>(p[1U]) << 16U) |
           (static_cast<std::uint32_t>(p[2U]) << 8U) | static_cast<std::uint32_t>(p[3U]);
}

constexpr std::uint32_t tag(const char a, const char b, const char c, const char d) noexcept {
    return (static_cast<std::uint32_t>(static_cast<std::uint8_t>(a)) << 24U) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(b)) << 16U) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(c)) << 8U) |
           static_cast<std::uint32_t>(static_cast<std::uint8_t>(d));
}

/// Whether [@p offset, @p offset + @p length) lies inside @p size bytes.
bool inside(const std::uint64_t offset, const std::uint64_t length, const std::uint64_t size) noexcept {
    return (offset <= size) && (length <= (size - offset));
}

/// Whether the cmap table at @p cmap (@p length bytes, inside @p data) has a Unicode subtable, as
/// stbtt_InitFont() needs (platform 0, or platform 3 with encoding 1 or 10), and every subtable's header and
/// declared length lie inside the table.
bool cmap_ok(const std::uint8_t* const data, const std::uint64_t cmap, const std::uint64_t length) noexcept {
    if (length < 4U) {
        return false;
    }
    const std::uint64_t count{be16(data + cmap + 2U)};
    if (!inside(4U, count * 8U, length)) {
        return false;
    }
    bool unicode{false};
    bool ok{true};
    for (std::uint64_t i{0U}; ok && (i < count); ++i) {  // At most 65535 records.
        const std::uint8_t* const record{data + cmap + 4U + (i * 8U)};
        const std::uint32_t platform{be16(record)};
        const std::uint32_t encoding{be16(record + 2U)};
        const std::uint64_t offset{be32(record + 4U)};
        ok = inside(offset, 8U, length);
        if (ok) {
            const std::uint8_t* const subtable{data + cmap + offset};
            const std::uint32_t format{be16(subtable)};
            std::uint64_t declared{0U};
            if ((format == 0U) || (format == 2U) || (format == 4U) || (format == 6U)) {
                declared = be16(subtable + 2U);
            } else if ((format == 12U) || (format == 13U)) {
                declared = be32(subtable + 4U);
            } else {
                declared = 8U;  // A format stb_truetype does not read: only its header is checked.
            }
            ok = inside(offset, declared, length);
            unicode = unicode || (platform == 0U) || ((platform == 3U) && ((encoding == 1U) || (encoding == 10U)));
        }
    }
    return ok && unicode;
}

/// Checks the table directory of the font that starts at @p start in @p size bytes: the sfnt version, every table
/// inside the file, the tables stbtt_InitFont() requires (cmap, head, hhea, hmtx, and glyf with loca or CFF) with
/// their smallest lengths, and a Unicode cmap. Bounded: at most 65535 tables, every read checked against @p size.
bool font_ok(const std::uint8_t* const data, const std::uint64_t size, const std::uint64_t start) noexcept {
    if (!inside(start, 12U, size)) {
        return false;
    }
    const std::uint32_t version{be32(data + start)};
    if ((version != 0x00010000U) && (version != tag('O', 'T', 'T', 'O')) && (version != tag('t', 'r', 'u', 'e'))) {
        return false;
    }
    const std::uint64_t count{be16(data + start + 4U)};
    if ((count == 0U) || !inside(start + 12U, count * 16U, size)) {
        return false;
    }
    struct Required final {
        std::uint32_t name;
        std::uint64_t min_length;
    };
    // The bit of each in found: 0 cmap, 1 head, 2 hhea, 3 hmtx, 4 glyf, 5 loca, 6 CFF, 7 maxp (optional).
    constexpr std::array<Required, 8U> kRequired{{{tag('c', 'm', 'a', 'p'), 4U},
                                                  {tag('h', 'e', 'a', 'd'), 54U},
                                                  {tag('h', 'h', 'e', 'a'), 36U},
                                                  {tag('h', 'm', 't', 'x'), 4U},
                                                  {tag('g', 'l', 'y', 'f'), 0U},
                                                  {tag('l', 'o', 'c', 'a'), 2U},
                                                  {tag('C', 'F', 'F', ' '), 4U},
                                                  {tag('m', 'a', 'x', 'p'), 6U}}};
    bool ok{true};
    bool cmap_good{false};
    std::uint32_t found{0U};
    for (std::uint64_t i{0U}; ok && (i < count); ++i) {
        const std::uint8_t* const record{data + start + 12U + (i * 16U)};
        const std::uint32_t name{be32(record)};
        const std::uint64_t offset{be32(record + 8U)};
        const std::uint64_t length{be32(record + 12U)};
        ok = inside(offset, length, size);
        for (std::size_t r{0U}; ok && (r < kRequired.size()); ++r) {
            if (name == kRequired[r].name) {
                ok = length >= kRequired[r].min_length;
                found |= (1U << r);
            }
        }
        if (ok && (name == kRequired[0U].name)) {
            cmap_good = cmap_ok(data, offset, length);
        }
    }
    const bool basics{(found & 0x0FU) == 0x0FU};
    const bool outlines{((found & 0x30U) == 0x30U) || ((found & 0x50U) == 0x40U)};  // glyf and loca, or CFF only.
    return ok && cmap_good && basics && outlines;
}

/// Reads the font file @p path into a buffer from IM_ALLOC() (so that an atlas can own it) and checks it: its size
/// (kMinFontBytes to kMaxFontBytes), its magic (00 01 00 00, "OTTO", "true", or "ttcf", whose first font is
/// checked) and its table directory (font_ok()). On success, @p data (freed with IM_FREE(), or by the atlas that
/// takes it) and @p size; on failure nothing is allocated.
/// @return kNotFound and the file functions' codes; kResourceLimit above kMaxFontBytes; kInvalidArgument for a
///         file that is not a font, or a damaged one.
takt::Status read_font(const char* const path, void*& data, std::size_t& size) noexcept {
    data = nullptr;
    size = 0U;
    takt::File file{};
    takt::Status status{file.open(path, takt::FileOptions{})};
    if (!takt::is_ok(status)) {
        return status;
    }
    const takt::Result<std::uint64_t> length{file.size()};
    if (!length.has_value()) {
        return length.status();
    }
    if (length.value() > kMaxFontBytes) {
        return takt::Status::kResourceLimit;
    }
    if (length.value() < kMinFontBytes) {
        return takt::Status::kInvalidArgument;
    }
    const std::size_t bytes{static_cast<std::size_t>(length.value())};
    auto* const buffer{static_cast<std::uint8_t*>(IM_ALLOC(bytes))};
    if (buffer == nullptr) {
        return takt::Status::kResourceLimit;
    }
    status = file.read_exact(takt::Span<std::uint8_t>{buffer, bytes});
    if (takt::is_ok(status)) {
        std::uint64_t start{0U};
        if (be32(buffer) == tag('t', 't', 'c', 'f')) {
            // stbtt_GetFontOffsetForIndex(): version 1 or 2, a font count above 0 (read as signed), then offsets.
            const std::uint32_t version{be32(buffer + 4U)};
            const std::uint32_t fonts{be32(buffer + 8U)};
            const bool known{((version == 0x00010000U) || (version == 0x00020000U)) && (fonts > 0U) &&
                             (fonts < 0x80000000U)};
            start = known ? be32(buffer + 12U) : length.value();
        }
        if (!font_ok(buffer, length.value(), start)) {
            status = takt::Status::kInvalidArgument;
        }
    } else if (status == takt::Status::kOutOfRange) {
        status = takt::Status::kInvalidArgument;  // Shorter than its size said: it changed while it was read.
    } else {
        // The file functions' code is returned.
    }
    if (!takt::is_ok(status)) {
        IM_FREE(buffer);
        return status;
    }
    data = buffer;
    size = bytes;
    return takt::Status::kOk;
}

/// Adds the font file @p path (checked by read_font()) to @p atlas at @p pixels, with @p ranges; with @p merge, its
/// characters only fill those the previous font lacks. The atlas owns the file's bytes from then on.
/// @return the font, or nullptr when the file cannot be read or used.
ImFont* add_font(ImFontAtlas& atlas, const std::string& path, const float pixels, const ImWchar* const ranges,
                 const bool merge) noexcept {
    void* data{nullptr};
    std::size_t bytes{0U};
    if (path.empty() || !takt::is_ok(read_font(path.c_str(), data, bytes))) {
        return nullptr;
    }
    ImFontConfig config{};
    config.FontDataOwnedByAtlas = true;  // The atlas frees data (IM_FREE) when it is cleared.
    config.MergeMode = merge;
    return atlas.AddFontFromMemoryTTF(data, static_cast<int>(bytes), pixels, &config, ranges);
}

/// Builds @p atlas again with the interface's font @p ui (when not empty) as the default, the characters it lacks
/// taken from @p mono, at @p pixels × kInterfaceScale; then @p mono itself (g_mono_font) at @p pixels; all with
/// @p ranges.
/// @return false (the atlas cleared, g_mono_font nullptr) when a file cannot be read or the atlas does not build.
bool build_atlas(ImFontAtlas& atlas, const std::string& mono, const std::string& ui, const float pixels,
                 const ImWchar* const ranges) noexcept {
    atlas.Clear();  // Frees the fonts' data too.
    g_mono_font = nullptr;
    // Dear ImGui's default font is the atlas's first.
    const bool with_interface{!ui.empty()};
    const float ui_pixels{pixels * kInterfaceScale};
    bool added{!with_interface || ((add_font(atlas, ui, ui_pixels, ranges, false) != nullptr) &&
                                   (add_font(atlas, mono, ui_pixels, ranges, true) != nullptr))};
    ImFont* const font{added ? add_font(atlas, mono, pixels, ranges, false) : nullptr};
    added = (font != nullptr) && atlas.Build();
    if (!added) {
        atlas.Clear();
        return false;
    }
    g_mono_font = font;
    return true;
}

}  // namespace

void apply_theme(const ThemeColors& colors) noexcept {
    g_colors = colors;
    const ImVec4 background{get(ThemeColor::kBackground)};
    const ImVec4 text{get(ThemeColor::kText)};
    const ImVec4 dim{get(ThemeColor::kDim)};
    const ImVec4 frame{get(ThemeColor::kFrame)};
    const ImVec4 accent{get(ThemeColor::kAccent)};
    const ImVec4 border{get(ThemeColor::kBorder)};
    ImVec4* const c{ImGui::GetStyle().Colors};
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = dim;
    c[ImGuiCol_WindowBg] = background;
    c[ImGuiCol_ChildBg] = with_alpha(background, 0.0F);
    c[ImGuiCol_PopupBg] = mix(background, frame, 0.5F);
    c[ImGuiCol_Border] = mix(background, border, 0.7F);
    c[ImGuiCol_BorderShadow] = with_alpha(background, 0.0F);
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = mix(frame, accent, 0.35F);
    c[ImGuiCol_FrameBgActive] = mix(frame, accent, 0.55F);
    // Title bars and a docked node's tab bar: barely off the background, so that the tabs float over it as pills (the
    // floating windows' focus shows in decorate_title_bar()'s accent streak).
    c[ImGuiCol_TitleBg] = mix(background, frame, 0.2F);
    c[ImGuiCol_TitleBgActive] = mix(background, frame, 0.3F);
    c[ImGuiCol_TitleBgCollapsed] = mix(background, frame, 0.2F);
    c[ImGuiCol_MenuBarBg] = mix(background, frame, 0.6F);
    c[ImGuiCol_ScrollbarBg] = with_alpha(background, 0.6F);
    c[ImGuiCol_ScrollbarGrab] = border;
    c[ImGuiCol_ScrollbarGrabHovered] = mix(border, accent, 0.4F);
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = mix(accent, text, 0.25F);
    // Buttons: the field colour tinted by the accent, lit on hover, the accent itself when pressed.
    c[ImGuiCol_Button] = mix(frame, accent, 0.32F);
    c[ImGuiCol_ButtonHovered] = mix(frame, accent, 0.6F);
    c[ImGuiCol_ButtonActive] = accent;
    c[ImGuiCol_Header] = with_alpha(accent, 0.35F);
    c[ImGuiCol_HeaderHovered] = with_alpha(accent, 0.7F);
    c[ImGuiCol_HeaderActive] = accent;
    c[ImGuiCol_Separator] = border;
    c[ImGuiCol_SeparatorHovered] = mix(border, accent, 0.5F);
    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = with_alpha(accent, 0.25F);
    c[ImGuiCol_ResizeGripHovered] = with_alpha(accent, 0.6F);
    c[ImGuiCol_ResizeGripActive] = accent;
    c[ImGuiCol_Tab] = with_alpha(frame, 0.55F);
    c[ImGuiCol_TabHovered] = mix(frame, accent, 0.5F);
    c[ImGuiCol_TabSelected] = mix(frame, accent, 0.4F);
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = mix(background, frame, 0.7F);
    c[ImGuiCol_TabDimmedSelected] = mix(frame, accent, 0.35F);
    c[ImGuiCol_DockingPreview] = with_alpha(accent, 0.45F);  // Where a dragged section would dock.
    c[ImGuiCol_DockingEmptyBg] = background;
    c[ImGuiCol_TableHeaderBg] = mix(background, frame, 0.8F);
    c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = mix(background, border, 0.6F);
    c[ImGuiCol_TextSelectedBg] = with_alpha(accent, 0.35F);
    c[ImGuiCol_NavCursor] = accent;
    c[ImGuiCol_ModalWindowDimBg] = with_alpha(background, 0.6F);
}

ImVec4 theme_color(const ThemeColor color) noexcept {
    return get(color);
}

void apply_style_metrics() noexcept {
    ImGuiStyle& style{ImGui::GetStyle()};
    style.WindowPadding = ImVec2{14.0F, 12.0F};
    style.FramePadding = ImVec2{9.0F, 5.0F};
    style.CellPadding = ImVec2{6.0F, 3.0F};
    style.ItemSpacing = ImVec2{9.0F, 7.0F};
    style.ItemInnerSpacing = ImVec2{7.0F, 5.0F};
    style.IndentSpacing = 18.0F;
    style.ScrollbarSize = 10.0F;
    style.GrabMinSize = 12.0F;
    style.WindowRounding = 10.0F;
    style.ChildRounding = 8.0F;
    style.FrameRounding = 8.0F;
    style.PopupRounding = 10.0F;
    style.ScrollbarRounding = 10.0F;
    style.GrabRounding = 8.0F;
    style.TabRounding = 8.0F;
    style.WindowBorderSize = 1.0F;
    style.ChildBorderSize = 0.0F;
    style.PopupBorderSize = 1.0F;
    style.FrameBorderSize = 0.0F;
    style.TabBorderSize = 0.0F;
    style.SeparatorTextBorderSize = 2.0F;
    style.SeparatorTextPadding = ImVec2{14.0F, 4.0F};
    style.WindowTitleAlign = ImVec2{0.02F, 0.5F};
}

ImVec4 mix_colors(const ImVec4& a, const ImVec4& b, const float amount) noexcept {
    return mix(a, b, amount);
}

ImVec4 logs_card_color() noexcept {
    return mix(get(ThemeColor::kBackground), get(ThemeColor::kFrame), 0.2F);
}

ImVec4 panel_color() noexcept {
    return mix(get(ThemeColor::kBackground), get(ThemeColor::kFrame), 0.45F);
}

float card_inset() noexcept {
    return std::round(ImGui::GetFontSize() * 0.32F);
}

ImVec2 card_padding() noexcept {
    const ImVec2 padding{ImGui::GetStyle().WindowPadding};
    const float inset{card_inset()};
    return ImVec2{padding.x + inset, padding.y + inset};
}

void draw_card(const ImVec4& fill) noexcept {
    const ImGuiWindow* const window{ImGui::GetCurrentWindow()};
    ImDrawList* const list{window->DrawList};
    const float inset{card_inset()};
    const float rounding{ImGui::GetStyle().WindowRounding};
    // Under the window's title or tab bar, when it shows one (a docked node's tabs are drawn there).
    const ImVec2 min{window->Pos.x + inset, window->Pos.y + window->DecoOuterSizeY1 + inset};
    const ImVec2 max{window->Pos.x + window->Size.x - inset, window->Pos.y + window->Size.y - inset};
    if ((max.x <= min.x) || (max.y <= min.y)) {
        return;
    }
    // The whole window, not only its content: the card and its shadow lie in the padding.
    list->PushClipRect(window->Pos, ImVec2{window->Pos.x + window->Size.x, window->Pos.y + window->Size.y}, false);
    // A soft shadow: a few wider, fainter rounded layers, a little lower than the card.
    constexpr std::array<float, 4U> kShadowAlpha{{0.16F, 0.10F, 0.06F, 0.03F}};
    for (std::size_t i{0U}; i < kShadowAlpha.size(); ++i) {
        const float grow{static_cast<float>(i + 1U)};
        list->AddRectFilled(ImVec2{min.x - grow, min.y - grow + 1.0F}, ImVec2{max.x + grow, max.y + grow + 1.0F},
                            ImGui::GetColorU32(ImVec4{0.0F, 0.0F, 0.0F, kShadowAlpha[i]}), rounding + grow);
    }
    list->AddRectFilled(min, max, ImGui::GetColorU32(fill), rounding);
    list->AddRect(min, max, ImGui::GetColorU32(with_alpha(get(ThemeColor::kBorder), 0.55F)), rounding);
    // A short streak of the accent along the top-left, fading to the right, with a faint glow under it.
    const ImVec4 accent{get(ThemeColor::kAccent)};
    const float left{min.x + rounding};
    const float streak{std::max(ImGui::GetFontSize() * 14.0F, (max.x - min.x) * 0.3F)};
    const float right{std::min(max.x - rounding, left + streak)};
    if (right > left) {
        const ImU32 strong{ImGui::GetColorU32(accent)};
        const ImU32 faint{ImGui::GetColorU32(with_alpha(accent, 0.0F))};
        list->AddRectFilledMultiColor(ImVec2{left, min.y}, ImVec2{right, min.y + 2.0F}, strong, faint, faint, strong);
        const ImU32 glow{ImGui::GetColorU32(with_alpha(accent, 0.14F))};
        list->AddRectFilledMultiColor(ImVec2{left, min.y + 2.0F}, ImVec2{right, min.y + (inset * 2.0F)}, glow, faint,
                                      faint, faint);  // Fading down and to the right.
    }
    list->PopClipRect();
}

namespace {

/// Dear ImGui's collapse triangle in @p window's title bar @p title (RenderArrow() at the button
/// RenderWindowTitleBarContents() places, in the title bar less the window's border), filled and outlined in the
/// accent (lighter when hovered), so that the outline covers the smoothed edge of the one drawn in the text colour.
void accent_collapse_arrow(ImGuiWindow& window, const ImRect& title) noexcept {
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float size{ImGui::GetFontSize()};
    const float r{size * 0.4F};
    const ImVec2 center{title.Min.x + window.WindowBorderSize + style.FramePadding.x + (size * 0.5F),
                        title.Min.y + style.FramePadding.y + (size * 0.5F)};
    // Its tip and its two back corners: pointing right while collapsed, down while open.
    const bool right{window.Collapsed};
    const ImVec2 tip{right ? ImVec2{center.x + (0.75F * r), center.y} : ImVec2{center.x, center.y + (0.75F * r)}};
    const ImVec2 back_a{right ? ImVec2{center.x - (0.75F * r), center.y + (0.866F * r)}
                              : ImVec2{center.x - (0.866F * r), center.y - (0.75F * r)}};
    const ImVec2 back_b{right ? ImVec2{center.x - (0.75F * r), center.y - (0.866F * r)}
                              : ImVec2{center.x + (0.866F * r), center.y - (0.75F * r)}};
    const ImVec4 accent{get(ThemeColor::kAccent)};
    const bool hovered{ImGui::GetHoveredID() == window.GetID("#COLLAPSE")};
    const ImU32 color{
        ImGui::GetColorU32(hovered ? mix_colors(accent, ImGui::GetStyleColorVec4(ImGuiCol_Text), 0.35F) : accent)};
    ImDrawList* const list{window.DrawList};
    list->PushClipRect(title.Min, title.Max, false);  // The title bar, outside the content's clip.
    list->AddTriangleFilled(tip, back_a, back_b, color);
    list->AddTriangle(tip, back_a, back_b, color, 1.0F);
    list->PopClipRect();
}

}  // namespace

void decorate_title_bar() noexcept {
    ImGuiWindow* const window{ImGui::GetCurrentWindow()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    // Only a floating window's own title bar.
    if (window->DockIsActive || window->Hidden || ((window->Flags & ImGuiWindowFlags_NoTitleBar) != 0)) {
        return;
    }
    const ImRect title{window->TitleBarRect()};
    const ImVec4 accent{get(ThemeColor::kAccent)};
    ImDrawList* const list{window->DrawList};
    list->PushClipRect(title.Min, title.Max, false);  // The title bar, outside the content's clip.
    // The cards' streak along its top: full while the window has the focus, faint otherwise.
    const float strength{ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ? 1.0F : 0.6F};
    const float left{title.Min.x + style.WindowRounding};
    const float right{std::min(title.Max.x - style.WindowRounding,
                               left + std::max(ImGui::GetFontSize() * 14.0F, title.GetWidth() * 0.35F))};
    if (right > left) {
        const ImU32 strong{ImGui::GetColorU32(with_alpha(accent, strength))};
        const ImU32 faint{ImGui::GetColorU32(with_alpha(accent, 0.0F))};
        const ImU32 glow{ImGui::GetColorU32(with_alpha(accent, 0.22F * strength))};
        list->AddRectFilledMultiColor(ImVec2{left, title.Min.y}, ImVec2{right, title.Min.y + 2.0F}, strong, faint,
                                      faint, strong);
        list->AddRectFilledMultiColor(ImVec2{left, title.Min.y + 2.0F}, ImVec2{right, title.Max.y}, glow, faint, faint,
                                      faint);  // Fading down and to the right.
    }
    list->PopClipRect();
    // Where Dear ImGui drew its collapse arrow (a window that can collapse, the button on the left): the arrow again
    // in the accent.
    if (((window->Flags & ImGuiWindowFlags_NoCollapse) == 0) && (style.WindowMenuButtonPosition == ImGuiDir_Left)) {
        accent_collapse_arrow(*window, title);
    }
}

void hide_tab_bar(const ImGuiID node) noexcept {
    ImGuiDockNode* const found{ImGui::DockBuilderGetNode(node)};
    if (found != nullptr) {
        found->SetLocalFlags(found->LocalFlags | ImGuiDockNodeFlags_HiddenTabBar);
    }
}

bool text_selectable(const int index, const std::string_view text, const bool selected, bool* const hovered) noexcept {
    const ImVec2 at{ImGui::GetCursorScreenPos()};
    ImGui::PushID(index);
    const bool clicked{ImGui::Selectable("##item", selected)};
    ImGui::PopID();
    if (hovered != nullptr) {
        *hovered = ImGui::IsItemHovered();
    }
    if (selected) {
        ImGui::SetItemDefaultFocus();
    }
    // The text over the Selectable, as an item of its own so that the popup's width follows it.
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::SetCursorScreenPos(at);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    return clicked;
}

std::vector<SystemFont> system_fonts() noexcept {
    struct Candidate final {
        const char* name;
        const char* path;
    };
    constexpr std::array<Candidate, 11U> kCandidates{{
        {"Consolas", "C:/Windows/Fonts/consola.ttf"},
        {"Cascadia Mono", "C:/Windows/Fonts/CascadiaMono.ttf"},
        {"Courier New", "C:/Windows/Fonts/cour.ttf"},
        {"Lucida Console", "C:/Windows/Fonts/lucon.ttf"},
        {"DejaVu Sans Mono", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"},
        {"DejaVu Sans Mono", "/usr/share/fonts/TTF/DejaVuSansMono.ttf"},
        {"Liberation Mono", "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"},
        {"Liberation Mono", "/usr/share/fonts/liberation-mono/LiberationMono-Regular.ttf"},
        {"Ubuntu Mono", "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf"},
        {"Noto Sans Mono", "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf"},
        {"Noto Sans Mono", "/usr/share/fonts/noto/NotoSansMono-Regular.ttf"},
    }};
    std::vector<SystemFont> fonts{};
    for (const Candidate& candidate : kCandidates) {
        const takt::Result<bool> exists{takt::file_exists(candidate.path)};
        bool listed{false};
        for (const SystemFont& font : fonts) {
            listed = listed || (font.name == candidate.name);
        }
        if (!listed && exists.has_value() && exists.value()) {
            fonts.push_back(SystemFont{candidate.name, candidate.path});
        }
    }
    return fonts;
}

takt::Status check_font_file(const std::string& path) noexcept {
    void* data{nullptr};
    std::size_t bytes{0U};
    const takt::Status status{read_font(path.c_str(), data, bytes)};
    if (takt::is_ok(status)) {
        IM_FREE(data);
    }
    return status;
}

SystemFont interface_font() noexcept {
    struct Candidate final {
        const char* name;
        const char* path;
    };
    constexpr std::array<Candidate, 9U> kCandidates{{
        {"Segoe UI", "C:/Windows/Fonts/segoeui.ttf"},
        {"Noto Sans", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"},
        {"Noto Sans", "/usr/share/fonts/noto/NotoSans-Regular.ttf"},
        {"Ubuntu", "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf"},
        {"DejaVu Sans", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"},
        {"DejaVu Sans", "/usr/share/fonts/TTF/DejaVuSans.ttf"},
        {"Liberation Sans", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"},
        {"Liberation Sans", "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf"},
        {"Liberation Sans", "/usr/share/fonts/liberation/LiberationSans-Regular.ttf"},
    }};
    for (const Candidate& candidate : kCandidates) {
        const takt::Result<bool> exists{takt::file_exists(candidate.path)};
        if (exists.has_value() && exists.value()) {
            return SystemFont{candidate.name, candidate.path};
        }
    }
    return SystemFont{};
}

ImFont* mono_font() noexcept {
    return (g_mono_font != nullptr) ? g_mono_font : ImGui::GetDefaultFont();
}

MonoFont::MonoFont() noexcept {
    ImGui::PushFont(mono_font());
}

MonoFont::~MonoFont() {
    ImGui::PopFont();
}

bool load_fonts(const std::string& path, const std::uint32_t size, const float scale, const bool upload) noexcept {
    static ImVector<ImWchar> ranges{};  // ImGui reads the ranges when it builds the atlas: keep them alive.
    if (ranges.empty()) {
        ImFontGlyphRangesBuilder builder{};
        builder.AddRanges(ImGui::GetIO().Fonts->GetGlyphRangesDefault());
        static constexpr std::array<ImWchar, 9> kExtra{
            {0x0100, 0x017F, 0x2000, 0x206F, 0x2190, 0x21FF, 0x2500, 0x25FF, 0}};
        builder.AddRanges(kExtra.data());
        builder.BuildRanges(&ranges);
    }
    ImFontAtlas* const atlas{ImGui::GetIO().Fonts};
    std::string chosen{path};
    if (chosen.empty()) {
        const std::vector<SystemFont> fonts{system_fonts()};
        if (!fonts.empty()) {
            chosen = fonts.front().path;
        }
    }
    const float pixels{static_cast<float>(size) * scale};
    // With the interface's font, else (it cannot be read or does not build) with the monospace one alone.
    const bool loaded{!chosen.empty() && (build_atlas(*atlas, chosen, interface_font().path, pixels, ranges.Data) ||
                                          build_atlas(*atlas, chosen, std::string{}, pixels, ranges.Data))};
    if (loaded) {
        ImGui::GetIO().FontGlobalScale = 1.0F;
    } else {
        // Dear ImGui's built-in font is 13 pixels: scaled to the size asked for.
        atlas->Clear();
        g_mono_font = nullptr;
        static_cast<void>(atlas->AddFontDefault());
        ImGui::GetIO().FontGlobalScale = (static_cast<float>(size) * scale) / 13.0F;
        static_cast<void>(atlas->Build());
    }
    if (upload) {
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        static_cast<void>(ImGui_ImplOpenGL3_CreateFontsTexture());
    }
    return loaded;
}

}  // namespace logw::gui
