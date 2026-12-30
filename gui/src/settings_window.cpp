/// @file settings_window.cpp
/// @brief logwerk-gui's Settings window: see settings_window.hpp.

#include "settings_window.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "imgui.h"
#include "imgui_internal.h"  // ImGuiSettingsHandler: the shown sections in layout.ini.
#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/terminal/gui_config.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/numeric/float.hpp"

namespace logw::gui {
namespace {

/// Most theme files listed.
constexpr std::size_t kMaxThemeFiles{100U};

/// The labels of the colour elements, in ThemeColor's order.
constexpr std::array<std::string_view, kThemeColorCount> kElementLabels{
    {"Background", "Text", "Dim text (times, hints)", "Fields and tabs", "Accent (buttons, checks, headers)",
     "Borders and scroll bars", "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"}};

void fill(const std::string& text, char* const buffer, const std::size_t size) noexcept {
    const std::size_t length{std::min(text.size(), size - 1U)};
    text.copy(buffer, length);
    buffer[length] = char{0};
}

std::string themes_directory() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/themes");
}

/// A theme name as a file name: letters, digits, '-', '_' and ' ' kept, the rest made '_'.
std::string file_name_of(const std::string_view name) noexcept {
    std::string file{};
    for (const char character : name) {
        const bool safe{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                        ((character >= '0') && (character <= '9')) || (character == '-') || (character == '_') ||
                        (character == ' ')};
        file.push_back(safe ? character : '_');
    }
    return file;
}

/// Dim text, wrapped.
void dim_text(const std::string& text) noexcept {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

bool same_look(const Appearance& a, const Appearance& b) noexcept {
    return (a.name == b.name) && (a.colors == b.colors) && (a.font == b.font) && (a.font_size == b.font_size);
}

/// Sample lines of each level in the colours in use.
void draw_preview() noexcept {
    ImGui::SeparatorText("Preview");
    const MonoFont mono{};  // As the logs show them.
    constexpr std::array<std::string_view, kLevelCount> kSamples{
        {"worker 0 tick 42", "cache lookup key=17 hit=true", "request 7 served in 12 ms",
         "queue depth 612 above the limit of 500", "connection 9 reset by peer", "watchdog expired after 1300 ms"}};
    for (std::size_t i{0U}; i < kLevelCount; ++i) {
        const Level level{level_from_index(i)};
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDim));
        ImGui::TextUnformatted("12:00:00.000");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(level_theme_color(level)));
        const std::string_view name{to_string(level)};
        ImGui::TextUnformatted(name.data(), name.data() + name.size());
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0F, ImGui::CalcTextSize(" ").x * static_cast<float>(kLevelNameWidth + 1U - name.size()));
        const bool loud{(level == Level::kError) || (level == Level::kFatal)};
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(loud ? level_theme_color(level) : ThemeColor::kText));
        ImGui::TextUnformatted(kSamples[i].data(), kSamples[i].data() + kSamples[i].size());
        ImGui::PopStyleColor();
    }
}

}  // namespace

std::string user_settings_directory() noexcept {
    const std::string file{user_gui_config_path()};
    const std::size_t separator{file.find_last_of("/\\")};
    return (separator == std::string::npos) ? std::string{} : file.substr(0U, separator);
}

std::string appearance_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/appearance.conf");
}

std::string layout_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/layout.ini");
}

SectionsCollapsed& sections_collapsed() noexcept {
    static SectionsCollapsed collapsed{{false, false, false}};
    return collapsed;
}

bool parse_section_list(const std::string_view list, SectionsCollapsed& listed) noexcept {
    SectionsCollapsed result{{false, false, false}};
    std::size_t start{0U};
    // Bounded: each round moves start past one comma, or ends.
    while (start <= list.size()) {
        const std::size_t comma{std::min(list.find(',', start), list.size())};
        std::string_view name{list.substr(start, comma - start)};
        while (!name.empty() && ((name.front() == ' ') || (name.front() == '\t'))) {
            name.remove_prefix(1U);
        }
        while (!name.empty() && ((name.back() == ' ') || (name.back() == '\t'))) {
            name.remove_suffix(1U);
        }
        std::string lower{name};
        for (char& character : lower) {
            character =
                ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
        }
        bool known{lower.empty() || (lower == "none")};
        for (std::size_t i{0U}; i < kSectionKeys.size(); ++i) {
            if (lower == kSectionKeys[i]) {
                result[i] = true;
                known = true;
            }
        }
        if (!known) {
            return false;
        }
        start = comma + 1U;
    }
    listed = result;
    return true;
}

namespace {

// Dear ImGui's ini handler for the collapsed sections: "[logwerk][Sections]" then "Collapsed=<list>".
void* sections_open(ImGuiContext* /*context*/, ImGuiSettingsHandler* /*handler*/, const char* const name) noexcept {
    return (std::string_view{name} == "Sections") ? static_cast<void*>(&sections_collapsed()) : nullptr;
}

void sections_read_line(ImGuiContext* /*context*/, ImGuiSettingsHandler* /*handler*/, void* const entry,
                        const char* const line) noexcept {
    constexpr std::string_view kCollapsed{"Collapsed="};
    const std::string_view text{line};
    if ((entry != nullptr) && (text.substr(0U, kCollapsed.size()) == kCollapsed)) {
        // A line it does not understand (a name of a later version) changes nothing; only the remembered sections
        // are taken from it (the others open at every start).
        SectionsCollapsed listed{};
        if (parse_section_list(text.substr(kCollapsed.size()), listed)) {
            SectionsCollapsed& collapsed{*static_cast<SectionsCollapsed*>(entry)};
            for (std::size_t i{0U}; i < kSectionRemembered.size(); ++i) {
                if (kSectionRemembered.at(i)) {
                    collapsed.at(i) = listed.at(i);
                }
            }
        }
    }
}

void sections_write_all(ImGuiContext* /*context*/, ImGuiSettingsHandler* const handler,
                        ImGuiTextBuffer* const buffer) noexcept {
    std::string text{"["};
    text.append(handler->TypeName);
    text.append("][Sections]\nCollapsed=");
    bool first{true};
    for (std::size_t i{0U}; i < kSectionKeys.size(); ++i) {
        if (kSectionRemembered.at(i) && sections_collapsed().at(i)) {
            text.append(first ? "" : ",");
            text.append(kSectionKeys.at(i));
            first = false;
        }
    }
    text.append(first ? "none\n\n" : "\n\n");
    buffer->append(text.c_str(), text.c_str() + text.size());
}

}  // namespace

void add_sections_settings() noexcept {
    ImGuiSettingsHandler handler{};
    handler.TypeName = "logwerk";
    handler.TypeHash = ImHashStr("logwerk");
    handler.ReadOpenFn = &sections_open;
    handler.ReadLineFn = &sections_read_line;
    handler.WriteAllFn = &sections_write_all;
    ImGui::AddSettingsHandler(&handler);
}

std::string format_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/" + std::string{kDefaultFormatFile});
}

std::string levels_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/" + std::string{kDefaultLevelsFile});
}

SettingsWindow::SettingsWindow(const Appearance& look, const LevelSet& levels) noexcept
    : current_{look}, saved_{look}, levels_in_use_{levels} {
    fill(current_.font, font_path_.data(), font_path_.size());
    fill(current_.name, theme_name_.data(), theme_name_.size());
    fonts_ = system_fonts();
    find_themes();
    edit_levels(levels);
}

void SettingsWindow::find_themes() noexcept {
    themes_.clear();
    for (std::size_t i{0U}; i < builtin_theme_count(); ++i) {
        themes_.push_back(ThemeEntry{std::string{builtin_theme(i).name}, appearance_of(builtin_theme(i))});
    }
    // The user's theme files: <settings folder>/themes/*.theme, as Notepad++ keeps its themes in a folder.
    const std::string directory{themes_directory()};
    std::error_code error{};
    if (!directory.empty() && std::filesystem::is_directory(std::filesystem::u8path(directory), error)) {
        std::filesystem::directory_iterator entries{std::filesystem::u8path(directory), error};
        std::size_t count{0U};
        for (const std::filesystem::directory_entry& entry : entries) {
            if (count >= kMaxThemeFiles) {
                break;
            }
            if (entry.path().extension() == ".theme") {
                Appearance look{};
                std::size_t line{0U};
                if (takt::is_ok(load_appearance(entry.path().u8string().c_str(), look, line))) {
                    themes_.push_back(ThemeEntry{look.name + " (file)", look});
                    ++count;
                }
            }
        }
    }
    selected_ = 0U;
    for (std::size_t i{0U}; i < themes_.size(); ++i) {
        if (themes_[i].look.name == current_.name) {
            selected_ = i;
        }
    }
}

void SettingsWindow::choose_theme(const std::size_t index) noexcept {
    selected_ = index;
    current_.name = themes_[index].look.name;
    current_.colors = themes_[index].look.colors;
    fill(current_.name, theme_name_.data(), theme_name_.size());
    apply_theme(current_.colors);
}

void SettingsWindow::draw(bool& open) noexcept {
    if (!open) {
        return;
    }
    const ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    ImGui::SetNextWindowSize(ImVec2{viewport->WorkSize.x * 0.6F, viewport->WorkSize.y * 0.85F}, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + (viewport->WorkSize.x * 0.5F),
                                   viewport->WorkPos.y + (viewport->WorkSize.y * 0.5F)},
                            ImGuiCond_Appearing, ImVec2{0.5F, 0.5F});
    ImGui::SetNextWindowBgAlpha(1.0F);
    const bool shown{ImGui::Begin("logwerk - Settings", &open, ImGuiWindowFlags_NoSavedSettings)};
    decorate_title_bar();
    if (shown) {
        if (ImGui::BeginTabBar("settings")) {
            if (ImGui::BeginTabItem("Look")) {
                draw_look();
                ImGui::EndTabItem();
            }
            const ImGuiTabItemFlags levels_flags{select_levels_ ? ImGuiTabItemFlags_SetSelected
                                                                : ImGuiTabItemFlags_None};
            select_levels_ = false;
            if (ImGui::BeginTabItem("Levels", nullptr, levels_flags)) {
                draw_levels();
                ImGui::EndTabItem();
            }
            const ImGuiTabItemFlags format_flags{select_format_ ? ImGuiTabItemFlags_SetSelected
                                                                : ImGuiTabItemFlags_None};
            select_format_ = false;
            if (ImGui::BeginTabItem("Format", nullptr, format_flags)) {
                draw_format();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

void SettingsWindow::draw_look() noexcept {
    draw_themes();
    ImGui::Spacing();
    draw_colors();
    ImGui::Spacing();
    draw_font();
    ImGui::Spacing();
    draw_preview();
    ImGui::Separator();
    draw_buttons();
    ImGui::Spacing();
    ImGui::SeparatorText("Layout");
    // The sections' places are kept by Dear ImGui in layout.ini (main.cpp), as they change: no Save here.
    if (ImGui::Button("Reset layout")) {
        layout_reset_ = true;
    }
    ImGui::SameLine();
    dim_text(
        "Every section is dockable: the triangle in its corner shows its tab bar; drag it to move the section, "
        "tab it with another, or float it. The arrow at the top right of the Header, Run a command and the "
        "Toolbar collapses them to their title; Reset layout opens them all again.");
}

bool SettingsWindow::take_layout_reset() noexcept {
    const bool reset{layout_reset_};
    layout_reset_ = false;
    return reset;
}

void SettingsWindow::draw_themes() noexcept {
    ImGui::SeparatorText("Theme");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0F);
    if (ImGui::BeginCombo("##theme", themes_[selected_].label.c_str())) {
        for (std::size_t i{0U}; i < themes_.size(); ++i) {
            // A theme file's name is the user's text: not an id ("##", two files of one name).
            if (text_selectable(static_cast<int>(i), themes_[i].label, i == selected_, nullptr)) {
                choose_theme(i);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload theme files")) {
        find_themes();
    }
    const std::string directory{themes_directory()};
    if (!directory.empty()) {
        dim_text("Your own themes: *.theme files in " + directory);
    }
}

void SettingsWindow::draw_colors() noexcept {
    ImGui::SeparatorText("Colours");
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_SizingStretchProp};
    if (ImGui::BeginTable("colours", 2, kFlags)) {
        for (std::size_t i{0U}; i < kThemeColorCount; ++i) {
            if ((i % 2U) == 0U) {
                ImGui::TableNextRow();
            }
            static_cast<void>(ImGui::TableNextColumn());
            ThemeRgb& rgb{current_.colors[i]};
            std::array<float, 3U> value{{static_cast<float>(rgb.r) / 255.0F, static_cast<float>(rgb.g) / 255.0F,
                                         static_cast<float>(rgb.b) / 255.0F}};
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::ColorEdit3("##colour", value.data(), ImGuiColorEditFlags_NoInputs)) {
                rgb = ThemeRgb{takt::saturating_round<std::uint8_t>(value[0U] * 255.0F),
                               takt::saturating_round<std::uint8_t>(value[1U] * 255.0F),
                               takt::saturating_round<std::uint8_t>(value[2U] * 255.0F)};
                apply_theme(current_.colors);  // Live, as Notepad++ previews a style.
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::TextUnformatted(kElementLabels[i].data(), kElementLabels[i].data() + kElementLabels[i].size());
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Reset to the theme's colours")) {
        choose_theme(selected_);
    }
}

void SettingsWindow::draw_font() noexcept {
    ImGui::SeparatorText("Font");
    std::string current_label{"System default (a monospace font)"};
    for (const SystemFont& font : fonts_) {
        if (font.path == current_.font) {
            current_label = font.name;
        }
    }
    if (!current_.font.empty() && (current_label == "System default (a monospace font)")) {
        current_label = "Other file";
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 21.0F);
    if (ImGui::BeginCombo("##font", current_label.c_str())) {
        if (ImGui::Selectable("System default (a monospace font)", current_.font.empty())) {
            current_.font.clear();
            font_changed_ = true;
        }
        for (const SystemFont& font : fonts_) {
            if (ImGui::Selectable(font.name.c_str(), font.path == current_.font)) {
                current_.font = font.path;
                font_changed_ = true;
            }
        }
        ImGui::EndCombo();
    }
    if (font_changed_) {
        fill(current_.font, font_path_.data(), font_path_.size());
    }
    ImGui::SameLine();
    int size{static_cast<int>(current_.font_size)};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
    static_cast<void>(ImGui::SliderInt("size", &size, static_cast<int>(kMinFontSize), static_cast<int>(kMaxFontSize)));
    current_.font_size =
        static_cast<std::uint32_t>(std::clamp(size, static_cast<int>(kMinFontSize), static_cast<int>(kMaxFontSize)));
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        font_changed_ = true;  // Applied when the slider is let go: the atlas is rebuilt once.
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Font file");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 5.0F);
    static_cast<void>(ImGui::InputText("##font-file", font_path_.data(), font_path_.size()));
    ImGui::SameLine();
    if (ImGui::Button("Use")) {
        const std::string chosen{font_path_.data()};
        const takt::Status checked{chosen.empty() ? takt::Status::kOk : check_font_file(chosen)};
        if (takt::is_ok(checked)) {
            current_.font = chosen;
            font_changed_ = true;
            font_message_.clear();
        } else {
            font_message_ = "not used: " + chosen + ": " +
                            ((checked == takt::Status::kInvalidArgument) ? std::string{"not a font, or a damaged one"}
                                                                         : std::string{takt::to_string(checked)});
        }
    }
    if (!font_message_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kError));
        ImGui::PushTextWrapPos(0.0F);
        ImGui::TextUnformatted(font_message_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    const SystemFont ui_font{interface_font()};
    dim_text(
        "A TrueType or OpenType file (.ttf, .otf); monospace fonts keep the columns straight. This font shows the "
        "logs, the Header's rows, the format and the Debugger; " +
        (ui_font.name.empty() ? std::string{"the rest uses it too (no proportional system font was found)."}
                              : ("buttons, labels and help use " + ui_font.name + ", a little larger.")));
}

void SettingsWindow::draw_buttons() noexcept {
    const std::string path{appearance_path()};
    ImGui::BeginDisabled(path.empty());
    if (ImGui::Button("Save")) {
        const takt::Status saved{save_appearance(path.c_str(), current_)};
        if (takt::is_ok(saved)) {
            saved_ = current_;
            message_ = "saved in " + path + "; used at every start";
        } else {
            message_ = "could not save " + path + ": " + std::string{takt::to_string(saved)};
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0F);
    static_cast<void>(ImGui::InputTextWithHint("##theme-name", "theme name", theme_name_.data(), theme_name_.size()));
    ImGui::SameLine();
    const std::string directory{themes_directory()};
    ImGui::BeginDisabled(directory.empty() || (theme_name_[0U] == char{0}));
    if (ImGui::Button("Save as theme")) {
        Appearance theme{current_};
        theme.name = theme_name_.data();
        theme.font.clear();  // A theme is colours; the font stays the user's choice.
        theme.font_size = kDefaultFontSize;
        const std::string file{directory + "/" + file_name_of(theme.name) + ".theme"};
        const takt::Status saved{save_appearance(file.c_str(), theme)};
        if (takt::is_ok(saved)) {
            current_.name = theme.name;
            message_ = "theme saved as " + file;
            find_themes();
        } else {
            message_ = "could not save " + file + ": " + std::string{takt::to_string(saved)};
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Undo changes")) {
        const bool font_differs{(saved_.font != current_.font) || (saved_.font_size != current_.font_size)};
        current_ = saved_;
        fill(current_.font, font_path_.data(), font_path_.size());
        fill(current_.name, theme_name_.data(), theme_name_.size());
        apply_theme(current_.colors);
        font_changed_ = font_changed_ || font_differs;
        find_themes();
    }
    if (!same_look(current_, saved_)) {
        dim_text("Changes are in use now; Save keeps them for the next start.");
    }
    if (!message_.empty()) {
        dim_text(message_);
    }
}

void SettingsWindow::edit_levels(const LevelSet& levels) noexcept {
    level_rows_.clear();
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        LevelRow row{};
        row.id = levels.at(i);
        row.info = levels.info(row.id);
        fill(std::string{row.info.name.view()}, row.name.data(), row.name.size());
        std::string words{};
        for (std::size_t w{0U}; w < row.info.word_count; ++w) {
            words.append((w == 0U) ? "" : ", ");
            words.append(row.info.words[w].view());
        }
        fill(words, row.words.data(), row.words.size());
        level_rows_.push_back(row);
    }
    default_level_ = levels.default_level();
    removed_ = levels.removed();
}

bool SettingsWindow::build_levels(LevelSet& levels, std::string& problem) const noexcept {
    if (level_rows_.empty()) {
        problem = "keep at least one level";
        return false;
    }
    std::array<LevelInfo, kMaxLevels> infos{};
    for (std::size_t id{0U}; id < kLevelCount; ++id) {
        infos[id] = builtin_level_info(level_from_index(id));
    }
    std::array<Level, kMaxLevels> order{};
    bool default_listed{false};
    for (std::size_t i{0U}; (i < level_rows_.size()) && (i < kMaxLevels); ++i) {
        const LevelRow& row{level_rows_[i]};
        LevelInfo info{row.info};
        const std::string_view name{row.name.data()};
        if (name.empty() || !info.name.assign(name)) {
            problem = "a level needs a name of 1 to 12 letters";
            return false;
        }
        for (const char character : name) {
            if (!(((character >= 'A') && (character <= 'Z')) || ((character >= 'a') && (character <= 'z')))) {
                problem = "the name " + std::string{name} + " has a character other than a letter";
                return false;
            }
        }
        // The words: letters, separated by anything else.
        info.word_count = 0U;
        const std::string_view words{row.words.data()};
        std::size_t position{0U};
        while (position < words.size()) {
            const bool letter{((words[position] >= 'A') && (words[position] <= 'Z')) ||
                              ((words[position] >= 'a') && (words[position] <= 'z'))};
            if (!letter) {
                ++position;
                continue;
            }
            const std::size_t start{position};
            while ((position < words.size()) && (((words[position] >= 'A') && (words[position] <= 'Z')) ||
                                                 ((words[position] >= 'a') && (words[position] <= 'z')))) {
                ++position;
            }
            if (info.word_count >= kMaxExtraLevelWords) {
                problem = std::string{name} + " has more than 8 words";
                return false;
            }
            if (!info.words[info.word_count].assign(words.substr(start, position - start))) {
                problem = "a word of " + std::string{name} + " is longer than 16 letters";
                return false;
            }
            ++info.word_count;
        }
        infos[level_index(row.id)] = info;
        order[i] = row.id;
        default_listed = default_listed || (row.id == default_level_);
    }
    const Level fallback{default_listed ? default_level_ : level_rows_[0U].id};
    if (!takt::is_ok(levels.assign(infos, order, level_rows_.size(), fallback, removed_))) {
        problem =
            "two levels share a name or a word (a built-in level's words count too: trc, dbg, inf, information, "
            "wrn, warning, err, crit, critical, ftl)";
        return false;
    }
    return true;
}

void SettingsWindow::draw_levels() noexcept {
    dim_text(
        "The levels in use, lowest first: the header's rows, the filters and --level follow this order. A "
        "built-in level you remove is no longer shown, and lines of it are hidden (or shown at the default "
        "level, below). Words are what finds a level in a line of text, besides its name.");
    draw_level_rows();
    ImGui::Spacing();

    // Add a level of one's own, or a built-in one back.
    const bool full{level_rows_.size() >= kMaxLevels};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0F);
    static_cast<void>(ImGui::InputTextWithHint("##new-level", "NAME", new_level_.data(), new_level_.size(),
                                               ImGuiInputTextFlags_CharsUppercase));
    ImGui::SameLine();
    ImGui::BeginDisabled(full || (new_level_[0U] == char{0}));
    if (ImGui::Button("Add level")) {
        // The first id of the user's levels that no row uses.
        for (std::size_t n{0U}; n < kMaxCustomLevels; ++n) {
            bool used{false};
            for (const LevelRow& row : level_rows_) {
                used = used || (row.id == custom_level(n));
            }
            if (!used) {
                LevelRow row{};
                row.id = custom_level(n);
                row.name = new_level_;
                level_rows_.push_back(row);
                new_level_.fill(char{0});
                break;
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    std::array<bool, kLevelCount> in_use{};
    for (const LevelRow& row : level_rows_) {
        if (is_builtin(row.id)) {
            in_use[level_index(row.id)] = true;
        }
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0F);
    ImGui::BeginDisabled(full);
    if (ImGui::BeginCombo("##restore", "Add a built-in level")) {
        for (std::size_t id{0U}; id < kLevelCount; ++id) {
            if (!in_use[id] && ImGui::Selectable(std::string{to_string(level_from_index(id))}.c_str())) {
                LevelRow row{};
                row.id = level_from_index(id);
                row.info = builtin_level_info(row.id);
                fill(std::string{row.info.name.view()}, row.name.data(), row.name.size());
                // Placed after the last row of a lower built-in level, to keep their order.
                std::size_t at{0U};
                for (std::size_t i{0U}; i < level_rows_.size(); ++i) {
                    if (is_builtin(level_rows_[i].id) && (level_index(level_rows_[i].id) < id)) {
                        at = i + 1U;
                    }
                }
                level_rows_.insert(level_rows_.begin() + static_cast<std::ptrdiff_t>(at), row);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (full) {
        dim_text("At most 16 levels.");
    }

    // The default level and what happens to a removed level's lines.
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Default level");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0F);
    // The default level, or the first row when it was removed (as build_levels() does).
    std::string preview{level_rows_.empty() ? std::string{"?"} : std::string{level_rows_[0U].name.data()}};
    for (const LevelRow& row : level_rows_) {
        if (row.id == default_level_) {
            preview = row.name.data();
        }
    }
    if (ImGui::BeginCombo("##default", preview.c_str())) {
        for (std::size_t i{0U}; i < level_rows_.size(); ++i) {
            // A level's name is the user's text: not an id ("##", two rows of one name while editing).
            const LevelRow& row{level_rows_[i]};
            if (text_selectable(static_cast<int>(i), std::string_view{row.name.data()}, row.id == default_level_,
                                nullptr)) {
                default_level_ = row.id;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    dim_text("for lines whose level is not found");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Lines of a removed level:");
    ImGui::SameLine();
    if (ImGui::RadioButton("hidden", removed_ == RemovedLevels::kHide)) {
        removed_ = RemovedLevels::kHide;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("shown at the default level", removed_ == RemovedLevels::kDefault)) {
        removed_ = RemovedLevels::kDefault;
    }
    ImGui::Separator();
    draw_level_buttons();
}

void SettingsWindow::draw_level_rows() noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_BordersInnerH};
    std::size_t move_up{level_rows_.size()};
    std::size_t move_down{level_rows_.size()};
    std::size_t remove{level_rows_.size()};
    if (ImGui::BeginTable("levels", 6, kFlags)) {
        ImGui::TableSetupColumn("Order");
        ImGui::TableSetupColumn("Colour");
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Words", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Stands out");
        ImGui::TableSetupColumn("##remove");
        ImGui::TableHeadersRow();
        for (std::size_t i{0U}; i < level_rows_.size(); ++i) {
            LevelRow& row{level_rows_[i]};
            ImGui::PushID(static_cast<int>(level_index(row.id)));
            ImGui::TableNextRow();
            static_cast<void>(ImGui::TableNextColumn());
            ImGui::BeginDisabled(i == 0U);
            if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
                move_up = i;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled((i + 1U) == level_rows_.size());
            if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
                move_down = i;
            }
            ImGui::EndDisabled();

            static_cast<void>(ImGui::TableNextColumn());
            // The colour: the levels file's, else the theme's (built-in) or the palette's (the user's).
            std::uint32_t rgb{row.info.color.rgb};
            if (!row.info.color.set) {
                if (is_builtin(row.id)) {
                    const ImVec4 theme{theme_color(level_theme_color(row.id))};
                    rgb = (static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(theme.x * 255.0F)) << 16U) |
                          (static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(theme.y * 255.0F)) << 8U) |
                          static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(theme.z * 255.0F));
                } else {
                    rgb = palette_color(level_index(row.id) - kLevelCount);
                }
            }
            std::array<float, 3U> value{{static_cast<float>((rgb >> 16U) & 0xFFU) / 255.0F,
                                         static_cast<float>((rgb >> 8U) & 0xFFU) / 255.0F,
                                         static_cast<float>(rgb & 0xFFU) / 255.0F}};
            if (ImGui::ColorEdit3("##colour", value.data(), ImGuiColorEditFlags_NoInputs)) {
                row.info.color.set = true;
                row.info.color.rgb =
                    (static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(value[0U] * 255.0F)) << 16U) |
                    (static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(value[1U] * 255.0F)) << 8U) |
                    static_cast<std::uint32_t>(takt::saturating_round<std::uint8_t>(value[2U] * 255.0F));
            }
            if (row.info.color.set) {
                ImGui::SameLine();
                if (ImGui::SmallButton("auto")) {
                    row.info.color = LevelColor{};
                }
                if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
                    ImGui::TextUnformatted(is_builtin(row.id) ? "Use the theme's colour" : "Use the palette's colour");
                    ImGui::EndTooltip();
                }
            }

            static_cast<void>(ImGui::TableNextColumn());
            if (is_builtin(row.id)) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(row.name.data());  // A built-in level keeps its name (programs log it).
            } else {
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0F);
                static_cast<void>(
                    ImGui::InputText("##name", row.name.data(), row.name.size(), ImGuiInputTextFlags_CharsUppercase));
            }

            static_cast<void>(ImGui::TableNextColumn());
            ImGui::SetNextItemWidth(-1.0F);
            static_cast<void>(
                ImGui::InputTextWithHint("##words", "more words, e.g. note, ntc", row.words.data(), row.words.size()));

            static_cast<void>(ImGui::TableNextColumn());
            static_cast<void>(ImGui::Checkbox("##emphasis", &row.info.emphasis));
            if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
                ImGui::TextUnformatted("Its messages in its colour and its rows tinted, as ERROR's");
                ImGui::EndTooltip();
            }

            static_cast<void>(ImGui::TableNextColumn());
            ImGui::BeginDisabled(level_rows_.size() == 1U);
            if (ImGui::SmallButton("Remove")) {
                remove = i;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if ((move_up > 0U) && (move_up < level_rows_.size())) {
        std::swap(level_rows_[move_up], level_rows_[move_up - 1U]);
    } else if ((move_down + 1U) < level_rows_.size()) {
        std::swap(level_rows_[move_down], level_rows_[move_down + 1U]);
    } else if (remove < level_rows_.size()) {
        level_rows_.erase(level_rows_.begin() + static_cast<std::ptrdiff_t>(remove));
    } else {
        // No change of the rows this frame.
    }
}

void SettingsWindow::draw_level_buttons() noexcept {
    LevelSet built{};
    std::string problem{};
    const bool valid{build_levels(built, problem)};
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Apply")) {
        levels_in_use_ = built;
        levels_changed_ = true;
        levels_message_ = "applied to this window; Save keeps them for the next start";
    }
    ImGui::SameLine();
    const std::string path{levels_path()};
    ImGui::BeginDisabled(path.empty());
    if (ImGui::Button("Apply and save")) {
        levels_in_use_ = built;
        levels_changed_ = true;
        const takt::Status saved{save_levels(path.c_str(), built)};
        levels_message_ = takt::is_ok(saved) ? ("saved in " + path + "; used at every start")
                                             : ("could not save " + path + ": " + std::string{takt::to_string(saved)});
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Undo changes")) {
        edit_levels(levels_in_use_);
        levels_message_.clear();
    }
    ImGui::SameLine();
    if (ImGui::Button("Built-in levels")) {
        edit_levels(builtin_levels());
        levels_message_ = "the six built-in levels: Apply to use them";
    }
    if (!valid) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kError));
        ImGui::PushTextWrapPos(0.0F);
        ImGui::TextUnformatted(problem.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    if (!levels_message_.empty()) {
        dim_text(levels_message_);
    }
}

void SettingsWindow::show_levels_page() noexcept {
    select_levels_ = true;
}

bool SettingsWindow::take_levels_change(LevelSet& levels) noexcept {
    const bool changed{levels_changed_};
    if (changed) {
        levels = levels_in_use_;
        levels_changed_ = false;
    }
    return changed;
}

bool SettingsWindow::take_font_change(std::string& path, std::uint32_t& size) noexcept {
    const bool changed{font_changed_};
    if (changed) {
        path = current_.font;
        size = current_.font_size;
        font_changed_ = false;
    }
    return changed;
}

void SettingsWindow::set_format_file(const std::string& path) noexcept {
    format_file_ = path;
    format_loaded_ = false;
}

void SettingsWindow::show_format_page() noexcept {
    select_format_ = true;
}

bool SettingsWindow::take_format_change(std::string& text, bool& none) noexcept {
    const bool changed{format_changed_};
    if (changed) {
        text = format_applied_;
        none = format_none_;
        format_changed_ = false;
    }
    return changed;
}

void SettingsWindow::load_format_text() noexcept {
    format_loaded_ = true;
    format_text_.assign(kMaxFormatFileBytes + 1U, char{0});
    const std::string path{format_file_.empty() ? format_path() : format_file_};
    if (!path.empty()) {
        const takt::Result<std::size_t> read{
            takt::read_text_file(path.c_str(), takt::Span<char>{format_text_.data(), kMaxFormatFileBytes})};
        if (read.has_value()) {
            format_text_[std::min(read.value(), kMaxFormatFileBytes)] = char{0};
            return;
        }
        if (read.status() != takt::Status::kNotFound) {
            format_message_ = "could not read " + path + ": " + std::string{takt::to_string(read.status())};
            format_message_error_ = true;
        }
    }
    // No file yet (or one that cannot be read): a start to edit, the commonest shape of a line.
    std::fill(format_text_.begin(), format_text_.end(), char{0});
    const std::string_view start{
        "# logwerk-format.conf: how the lines of your programs are read.\n"
        "format = {time} [{level}] {message}\n"};
    static_cast<void>(start.copy(format_text_.data(), start.size()));
}

void SettingsWindow::draw_format() noexcept {
    if (!format_loaded_) {
        load_format_text();
    }
    const std::string path{format_file_.empty() ? format_path() : format_file_};
    dim_text(format_file_.empty() ? ("No format file is in use (every line's level is guessed). Save creates " + path +
                                     ", read at every start.")
                                  : ("The format file in use: " + path));
    dim_text(
        "format = a pattern of text and fields, tried in order: {time} (skipped), {level}, {message}, {skip}, "
        "and any other {name} as a column. level.WARN = W, WRN adds words for a level. A line no pattern "
        "matches has its level guessed.");
    {
        const MonoFont mono{};  // A format is code: its fields line up.
        ImGui::InputTextMultiline("##format-text", format_text_.data(), format_text_.size(),
                                  ImVec2{-1.0F, ImGui::GetTextLineHeightWithSpacing() * 12.0F},
                                  ImGuiInputTextFlags_AllowTabInput);
    }
    // Checked as it is typed, with the levels in use (a level.<NAME> names one of them).
    LineFormat parsed{};
    std::size_t line{0U};
    const takt::Status status{parse_line_format(std::string_view{format_text_.data()}, parsed, line, levels_in_use_)};
    draw_format_check(parsed, status, line);
    draw_format_buttons(takt::is_ok(status));
}

void SettingsWindow::draw_format_check(const LineFormat& format, const takt::Status status,
                                       const std::size_t line) noexcept {
    if (!takt::is_ok(status)) {
        std::string problem{(line > 0U) ? ("Line " + std::to_string(line) + ": ") : std::string{}};
        if ((status == takt::Status::kInvalidArgument) && (line == 0U)) {
            problem.append("there is no format line yet.");
        } else if (status == takt::Status::kResourceLimit) {
            problem.append("above a limit (16 patterns, 256 bytes a pattern, 32 words a level, 8 columns, 64 KiB).");
        } else {
            problem.append(
                "not a line of a format file: a format = pattern with exactly one {level}, fields "
                "apart from each other, {{ and }} for braces; or level.<a level> = words without spaces, "
                "each word once.");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kError));
        ImGui::PushTextWrapPos(0.0F);
        ImGui::TextUnformatted(problem.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        return;
    }
    std::string summary{std::to_string(format.patterns.size()) +
                        ((format.patterns.size() == 1U) ? " pattern" : " patterns")};
    if (!format.column_names.empty()) {
        summary.append("; columns:");
        for (const std::string& name : format.column_names) {
            summary.append(" " + name);
        }
    }
    dim_text(summary);
    // A line to try it on: what the logs would show.
    ImGui::SetNextItemWidth(-1.0F);
    static_cast<void>(ImGui::InputTextWithHint("##format-try", "a line of your program's log, to try the format on",
                                               format_try_.data(), format_try_.size()));
    const std::string_view sample{format_try_.data()};
    if (sample.empty()) {
        return;
    }
    const ReadLine read{read_line(format, sample)};
    std::string result{read.matched ? "A pattern matched: " : "No pattern matched, so it is guessed: "};
    result.append(std::string{levels_in_use_.name(read.level)});
    for (std::size_t i{0U}; i < format.column_names.size(); ++i) {
        result.append("  " + format.column_names[i] + "=" + std::string{read.columns.at(i)});
    }
    result.append("  message: " + std::string{read.message});
    ImGui::PushTextWrapPos(0.0F);
    ImGui::PushStyleColor(ImGuiCol_Text,
                          read.matched ? theme_color(ThemeColor::kText) : theme_color(ThemeColor::kWarn));
    ImGui::TextUnformatted(result.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

void SettingsWindow::draw_format_buttons(const bool valid) noexcept {
    const std::string path{format_file_.empty() ? format_path() : format_file_};
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Apply##format")) {
        format_applied_ = std::string{format_text_.data()};
        format_none_ = false;
        format_changed_ = true;
        format_message_ = "applied: commands started from now on read their lines with it; Save keeps it";
        format_message_error_ = false;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(path.empty());
    if (ImGui::Button("Apply and save##format")) {
        save_format(path);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Undo changes##format")) {
        format_message_.clear();
        load_format_text();
    }
    ImGui::SameLine();
    if (ImGui::Button("Guess every line##format")) {
        format_applied_.clear();
        format_none_ = true;
        format_changed_ = true;
        format_message_ = "no format until the next start: every line's level is guessed (the file is kept)";
        format_message_error_ = false;
    }
    if (!format_message_.empty()) {
        if (format_message_error_) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kError));
            ImGui::TextUnformatted(format_message_.c_str());
            ImGui::PopStyleColor();
        } else {
            dim_text(format_message_);
        }
    }
}

void SettingsWindow::save_format(const std::string& path) noexcept {
    const std::string text{format_text_.data()};
    const std::filesystem::path folder{std::filesystem::u8path(path).parent_path()};
    std::error_code ignored{};
    if (!folder.empty()) {
        static_cast<void>(std::filesystem::create_directories(folder, ignored));
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    const takt::Status saved{takt::write_file(path.c_str(), bytes, 0x1A4U)};
    format_message_error_ = !takt::is_ok(saved);
    if (!takt::is_ok(saved)) {
        format_message_ = "could not save " + path + ": " + std::string{takt::to_string(saved)};
        return;
    }
    format_message_ = "saved in " + path + "; used at every start";
    format_file_ = path;
    format_applied_ = text;
    format_none_ = false;
    format_changed_ = true;
}
}  // namespace logw::gui
