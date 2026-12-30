/// @file log_panel.cpp
/// @brief One source's logs in logwerk-gui: see log_panel.hpp.

#include "log_panel.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "file_dialog.hpp"
#include "imgui.h"
#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/text/format.hpp"
#include "logw/text/width.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "widgets.hpp"

namespace logw::gui {
namespace {

/// A file name made from the date and time, as Export and Autosave suggest: logwerk-2026-11-25-140321<extension>, in
/// the current directory.
std::string dated_name(const std::int32_t utc_offset_minutes, const std::string_view extension) noexcept {
    const DateTimeText now{format_date_time(unix_now_ms(), utc_offset_minutes)};
    std::string name{"logwerk-"};
    name.append(now.data(), 10U);  // YYYY-MM-DD
    name.push_back('-');
    name.append(now.data() + 11U, 2U);
    name.append(now.data() + 14U, 2U);
    name.append(now.data() + 17U, 2U);
    name.append(extension);
    return name;
}

/// Puts @p text into the text field @p field (cut to fit).
template <std::size_t N>
void set_field(std::array<char, N>& field, const std::string_view text) noexcept {
    field.fill(char{0});
    const std::size_t length{std::min(text.size(), N - 1U)};
    static_cast<void>(text.copy(field.data(), length));
}

/// The width of the level stripe at the left of each log row, and the gap after it.
constexpr float kStripeWidth{3.0F};
constexpr float kStripeGap{7.0F};

/// The background of log row @p index: every other row a shade lighter, the rows of an emphasised level (ERROR and
/// FATAL by default) tinted in their level's colour, and the row under the mouse highlighted. Drawn before the row's
/// text, under it.
/// The name of the source with id @p id in @p sources, or a note that it is gone (its lines stay in All).
std::string source_name(const std::vector<SourceLabel>& sources, const std::uint32_t id) noexcept {
    for (const SourceLabel& label : sources) {
        if (label.id == id) {
            return std::string{label.name};
        }
    }
    return std::string{"a source since removed"};
}

void row_background(const int index, const Level level, const LevelSet& levels, const std::uint8_t match) noexcept {
    const ImVec2 at{ImGui::GetCursorScreenPos()};
    const float left{ImGui::GetWindowPos().x};
    const float right{left + ImGui::GetWindowWidth() + ImGui::GetScrollX()};
    const float height{ImGui::GetTextLineHeightWithSpacing()};
    const float top{at.y - (ImGui::GetStyle().ItemSpacing.y * 0.5F)};
    const ImVec2 min{left, top};
    const ImVec2 max{right, top + height};
    ImDrawList* const list{ImGui::GetWindowDrawList()};
    const ImVec4 text_color{theme_color(ThemeColor::kText)};
    if ((index % 2) == 1) {
        list->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4{text_color.x, text_color.y, text_color.z, 0.035F}));
    }
    const ImVec4 tint{level_color(levels, level)};
    const bool emphasis{levels.info(level).emphasis};
    if (emphasis) {
        const float alpha{(level == Level::kFatal) ? 0.16F : 0.09F};
        list->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4{tint.x, tint.y, tint.z, alpha}));
    }
    // A slim stripe of the level's colour at the left (draw_logs() indents the text past it): brighter where the level
    // stands out.
    list->AddRectFilled(ImVec2{left + 1.0F, top + 1.0F}, ImVec2{left + kStripeWidth + 1.0F, top + height - 1.0F},
                        ImGui::GetColorU32(ImVec4{tint.x, tint.y, tint.z, emphasis ? 0.95F : 0.55F}), 1.5F);
    const ImVec2 mouse{ImGui::GetIO().MousePos};
    if (ImGui::IsWindowHovered() && (mouse.y >= min.y) && (mouse.y < max.y)) {
        const ImVec4 accent{theme_color(ThemeColor::kAccent)};
        list->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4{accent.x, accent.y, accent.z, 0.14F}));
    }
    // A line the search finds (match 1), and its current match (2), outlined.
    if (match > 0U) {
        const ImVec4 accent{theme_color(ThemeColor::kAccent)};
        const bool current{match == 2U};
        list->AddRectFilled(min, max,
                            ImGui::GetColorU32(ImVec4{accent.x, accent.y, accent.z, current ? 0.26F : 0.09F}));
        if (current) {
            list->AddRect(ImVec2{min.x + 1.0F, min.y}, ImVec2{max.x - 1.0F, max.y},
                          ImGui::GetColorU32(ImVec4{accent.x, accent.y, accent.z, 0.85F}), 2.0F);
        }
    }
}

/// Most occurrences of the search marked in one text.
constexpr std::size_t kMaxMarks{64U};

/// @p value in @p color, each occurrence of @p needle in it (as find_text() finds them) marked behind it in the
/// accent colour.
void found_text(const ImVec4& color, const std::string_view value, const std::string_view needle,
                const bool match_case) noexcept {
    if (!needle.empty()) {
        const ImVec2 at{ImGui::GetCursorScreenPos()};
        const float height{ImGui::GetTextLineHeight()};
        const ImVec4 accent{theme_color(ThemeColor::kAccent)};
        const ImU32 fill{ImGui::GetColorU32(ImVec4{accent.x, accent.y, accent.z, 0.55F})};
        ImDrawList* const list{ImGui::GetWindowDrawList()};
        std::size_t from{0U};
        for (std::size_t mark{0U}; mark < kMaxMarks; ++mark) {
            const std::size_t found{find_text(value, needle, match_case, from)};
            if (found == std::string_view::npos) {
                break;
            }
            const char* const start{value.data() + found};
            // The text before the match and through it, each given by its end (not NUL-terminated).
            // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage): the end is given
            const float left{at.x + ImGui::CalcTextSize(value.data(), start).x};
            // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage): the end is given
            const float right{at.x + ImGui::CalcTextSize(value.data(), start + needle.size()).x};
            list->AddRectFilled(ImVec2{left - 1.0F, at.y}, ImVec2{right + 1.0F, at.y + height}, fill, 2.0F);
            from = found + needle.size();
        }
    }
    colored_text(color, value);
}

}  // namespace

LogPanel::~LogPanel() {
    static_cast<void>(autosave_.stop());
}

void LogPanel::init(const StoreConfig& config, const LevelSet& levels,
                    const std::vector<std::string>& columns) noexcept {
    if (!takt::is_ok(store_.init(config))) {
        static_cast<void>(store_.init(StoreConfig{}));
    }
    store_.set_levels(levels);
    store_.set_columns(columns);
    shown_.reset();
}

LogStore& LogPanel::store() noexcept {
    return store_;
}

const LogStore& LogPanel::store() const noexcept {
    return store_;
}

std::size_t LogPanel::drain(const ViewSource& source, const WallClock& clock, const std::int32_t utc_offset_minutes,
                            LogPanel* const merged, const std::uint32_t source_id) noexcept {
    // Rounds no larger than the history, so that copy_new_lines() and the merged panel's autosave see every line
    // (each sees only what the history still holds). Bounded: each round takes at least one of the frame's records.
    const std::size_t round_size{std::max<std::size_t>(store_.config().history_lines, 1U)};
    std::size_t left{kMaxDrainPerFrame};
    std::size_t drained{0U};
    bool more{true};
    while (more && (left > 0U)) {
        const std::size_t asked{std::min(left, round_size)};
        const std::uint64_t total_before{store_.total()};
        const std::uint64_t generation_before{store_.generation()};
        takt::Status saved{takt::Status::kOk};
        const std::size_t round{drain_and_save(takt::Span<const ViewSource>{&source, 1U}, store_, clock, asked,
                                               autosave_, utc_offset_minutes, saved)};
        if (!takt::is_ok(saved)) {
            note_autosave_error(saved);
        }
        if ((merged != nullptr) && (round > 0U)) {
            const std::uint64_t merged_total{merged->store_.total()};
            const std::uint64_t merged_generation{merged->store_.generation()};
            static_cast<void>(copy_new_lines(store_, total_before, generation_before, merged->store_, source_id));
            const takt::Status merged_saved{
                merged->autosave_.add_new_lines(merged->store_, merged_total, merged_generation, utc_offset_minutes)};
            if (!takt::is_ok(merged_saved)) {
                merged->note_autosave_error(merged_saved);
            }
        }
        drained += round;
        left -= asked;
        more = (round == asked);
    }
    return drained;
}

void LogPanel::set_levels(const LevelSet& levels) noexcept {
    store_.set_levels(levels);
    shown_.reset();
}

void LogPanel::note_autosave_error(const takt::Status status) noexcept {
    autosave_message_ = "autosave stopped (" + std::string{takt::to_string(status)} + "): " + autosave_.error_file();
}

void LogPanel::start_autosave(const AutoSaveConfig& config) noexcept {
    set_field(autosave_path_, config.path);
    autosave_every_ = static_cast<std::int32_t>(std::min(config.every, kMaxAutoSaveEvery));
    autosave_new_file_ = config.mode == AutoSaveMode::kNewFile;
    autosave_all_ = config.all_lines;
    autosave_levels_ = config.level_files;
    const takt::Status status{autosave_.start(config)};
    if (takt::is_ok(status)) {
        autosave_problem_.clear();
        autosave_message_.clear();
    } else {
        autosave_problem_ = (status == takt::Status::kInvalidArgument)
                                ? std::string{"choose a file, N from 1 to 1000000, and something to save"}
                                : ("cannot start (" + std::string{takt::to_string(status)} + ")");
        autosave_message_ = "autosave: " + autosave_problem_;
    }
}

void LogPanel::stop_autosave() noexcept {
    const std::string path{autosave_.config().path};
    const takt::Status status{autosave_.stop()};
    autosave_message_ =
        takt::is_ok(status)
            ? ("autosave stopped: " + std::to_string(autosave_.saved_lines()) + " lines saved to " + path)
            : ("autosave stopped (" + std::string{takt::to_string(status)} + "): " + autosave_.error_file());
}

takt::Status LogPanel::export_shown(const std::string& path, const std::int32_t utc_offset_minutes) noexcept {
    const std::string_view name{path};
    const bool csv{(name.size() >= 4U) && (name.substr(name.size() - 4U) == ".csv")};
    shown_.update(store_, filter_);
    return export_to_file(path.c_str(), csv ? ExportFormat::kCsv : ExportFormat::kText, store_, shown_,
                          utc_offset_minutes);
}

void LogPanel::draw_levels(const std::int32_t utc_offset_minutes) noexcept {
    const MonoFont mono{};  // Its columns are counted in characters.
    const float character{ImGui::CalcTextSize("M").x};
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX};
    if (ImGui::BeginTable("levels", 4, kFlags)) {
        const LevelSet& levels{store_.levels()};
        ImGui::TableSetupColumn("level", ImGuiTableColumnFlags_WidthFixed,
                                character * (static_cast<float>(levels.name_width()) + 2.5F));
        ImGui::TableSetupColumn("count", ImGuiTableColumnFlags_WidthFixed,
                                character * static_cast<float>(kCountWidth + 2U));
        ImGui::TableSetupColumn("time", ImGuiTableColumnFlags_WidthFixed,
                                character * static_cast<float>(kTimeOfDayWidth + 1U));
        ImGui::TableSetupColumn("latest", ImGuiTableColumnFlags_WidthStretch);
        for (std::size_t order{0U}; order < levels.size(); ++order) {
            const Level level{levels.at(order)};
            const LevelSummary& summary{store_.summary(level)};
            const bool none{summary.count == 0U};
            const ImVec4 color{level_color(levels, level)};
            ImGui::TableNextRow();
            static_cast<void>(ImGui::TableNextColumn());
            level_dot(none ? mix_colors(dim_color(), theme_color(ThemeColor::kBackground), 0.5F) : color);
            colored_text(none ? dim_color() : color, levels.name(level));
            static_cast<void>(ImGui::TableNextColumn());
            // The count as a pill in its level's colour, right-aligned in its column (dim and bare when 0).
            const CountText count{format_count(summary.count)};
            const std::string_view digits{count.view()};
            const float pad{ImGui::GetFontSize() * 0.45F};
            const float width{ImGui::CalcTextSize(digits.data(), digits.data() + digits.size()).x + (pad * 2.0F)};
            const ImVec2 at{ImGui::GetCursorScreenPos()};
            const float x{at.x + std::max(ImGui::GetContentRegionAvail().x - width, 0.0F)};
            if (!none) {
                const float line{ImGui::GetTextLineHeight()};
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{x, at.y - 1.0F}, ImVec2{x + width, at.y + line + 1.0F},
                                                          ImGui::GetColorU32(ImVec4{color.x, color.y, color.z, 0.2F}),
                                                          (line * 0.5F) + 1.0F);
            }
            ImGui::SetCursorScreenPos(ImVec2{x + pad, at.y});
            colored_text(none ? dim_color() : color, digits);
            ImGui::PushStyleColor(ImGuiCol_Text, none ? dim_color() : theme_color(ThemeColor::kText));
            static_cast<void>(ImGui::TableNextColumn());
            if (summary.has_latest) {
                text(time_text(format_time_of_day(summary.latest_unix_ms, utc_offset_minutes)));
            } else {
                text(kNoTime);
            }
            static_cast<void>(ImGui::TableNextColumn());
            text(std::string_view{summary.latest_text});
            ImGui::PopStyleColor();
        }
        ImGui::EndTable();
    }
}

void LogPanel::draw_counts() noexcept {
    const LevelSet& levels{store_.levels()};
    bool any{false};
    for (std::size_t order{0U}; order < levels.size(); ++order) {
        const Level level{levels.at(order)};
        const std::uint64_t count{store_.summary(level).count};
        if (count > 0U) {
            if (any) {
                ImGui::SameLine();
            }
            level_dot(level_color(levels, level));
            const std::string label{std::string{levels.name(level)} + " " + std::string{format_count(count).view()}};
            colored_text(level_color(levels, level), std::string_view{label});
            any = true;
        }
    }
    if (!any) {
        colored_text(dim_color(), "no lines yet");
    }
}

void LogPanel::open_export_dialog(const std::int32_t utc_offset_minutes) noexcept {
    set_field(export_path_, dated_name(utc_offset_minutes, (export_format_ == ExportFormat::kCsv) ? ".csv" : ".txt"));
    ImGui::OpenPopup("Export");
}

void LogPanel::draw_export_dialog(const std::int32_t utc_offset_minutes) noexcept {
    if (!ImGui::BeginPopupModal("Export", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    std::string count{std::to_string(shown_.size())};
    count.append((shown_.size() == 1U) ? " line" : " lines");
    count.append(" shown (the level boxes, Filter and Filter out choose them).");
    text(std::string_view{count});
    const ExportFormat before{export_format_};
    if (ImGui::RadioButton("Text (.txt)", export_format_ == ExportFormat::kText)) {
        export_format_ = ExportFormat::kText;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("CSV (.csv)", export_format_ == ExportFormat::kCsv)) {
        export_format_ = ExportFormat::kCsv;
    }
    if (export_format_ != before) {
        // Keep the file's extension in step with the format when it is one of the two.
        std::string path{export_path_.data()};
        const std::string_view old_extension{(before == ExportFormat::kCsv) ? ".csv" : ".txt"};
        if ((path.size() >= old_extension.size()) &&
            (std::string_view{path}.substr(path.size() - old_extension.size()) == old_extension)) {
            path.resize(path.size() - old_extension.size());
            path.append((export_format_ == ExportFormat::kCsv) ? ".csv" : ".txt");
            set_field(export_path_, path);
        }
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("File");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 30.0F);
    static_cast<void>(ImGui::InputText("##export-path", export_path_.data(), export_path_.size()));
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        std::string chosen{};
        const std::string suggested{export_path_.data()};
        const takt::Status browsed{choose_save_path(export_format_, suggested, chosen)};
        if (takt::is_ok(browsed) && !chosen.empty()) {
            set_field(export_path_, chosen);
        } else if (browsed == takt::Status::kNotSupported) {
            export_message_ = "no file dialog here (install zenity or kdialog): type the path";
        } else if (!takt::is_ok(browsed)) {
            export_message_ = save_dialog_problem(browsed);
        } else {
            // Cancelled: the path stays.
        }
    }
    if (ImGui::Button("Export") && (export_path_[0] != char{0})) {
        shown_.update(store_, filter_);
        const std::size_t lines{shown_.size()};
        const takt::Status saved{
            export_to_file(export_path_.data(), export_format_, store_, shown_, utc_offset_minutes)};
        if (takt::is_ok(saved)) {
            export_message_ = "exported " + std::to_string(lines) + ((lines == 1U) ? " line to " : " lines to ") +
                              std::string{export_path_.data()};
        } else {
            export_message_ =
                "export failed (" + std::string{takt::to_string(saved)} + "): " + std::string{export_path_.data()};
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

std::string LogPanel::filter_out_place(const FilterOut& out) const noexcept {
    std::string place{(out.field == FilterField::kAnywhere) ? "anywhere" : "in the message"};
    if (out.field == FilterField::kColumn) {
        const std::vector<std::string>& names{store_.column_names()};
        place = "in the column " + ((out.column < names.size()) ? names[out.column] : std::to_string(out.column + 1U));
    }
    if (out.match_case) {
        place.append(", case matched");
    }
    return place;
}

void LogPanel::draw_filter_out_dialog() noexcept {
    if (!ImGui::BeginPopupModal("Filter out##dialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    text(std::string_view{"The lines that contain one of these words are hidden."});
    colored_text(dim_color(), std::string_view{"Export saves the lines shown; Autosave still saves every line."});
    // A new word, and where it is looked for: anywhere, the message, or one of the format file's columns.
    const std::vector<std::string>& names{store_.column_names()};
    // One entry each (not {{"anywhere", "in the message"}}: that is one string made of the two pointers as a range,
    // which shifted every column one place up).
    std::vector<std::string> places{};
    places.reserve(2U + names.size());
    places.emplace_back("anywhere");
    places.emplace_back("in the message");
    for (const std::string& name : names) {
        places.push_back("in the column " + name);
    }
    filter_out_place_ = std::min(filter_out_place_, places.size() - 1U);
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0F);
    const bool entered{ImGui::InputTextWithHint("##filter-out-word", "word", filter_out_word_.data(),
                                                filter_out_word_.size(), ImGuiInputTextFlags_EnterReturnsTrue)};
    if (entered) {
        ImGui::SetKeyboardFocusHere(-1);  // Stay in the field for the next word.
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0F);
    if (ImGui::BeginCombo("##filter-out-place", places[filter_out_place_].c_str())) {
        for (std::size_t i{0U}; i < places.size(); ++i) {
            if (ImGui::Selectable(places[i].c_str(), i == filter_out_place_)) {
                filter_out_place_ = i;
            }
        }
        ImGui::EndCombo();
    }
    if (names.empty() && ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted("Columns come from a format file with names such as {object} (Help, Format files).");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    static_cast<void>(ImGui::Checkbox("Match case##filter-out", &filter_out_case_));
    ImGui::SameLine();
    const bool full{filter_.out.size() >= kMaxFilterOuts};
    ImGui::BeginDisabled((filter_out_word_[0U] == char{0}) || full);
    const bool add{ImGui::Button("Add")};
    ImGui::EndDisabled();
    if ((add || entered) && (filter_out_word_[0U] != char{0}) && !full) {
        FilterOut out{};
        out.text = filter_out_word_.data();
        out.field = (filter_out_place_ == 0U)
                        ? FilterField::kAnywhere
                        : ((filter_out_place_ == 1U) ? FilterField::kMessage : FilterField::kColumn);
        out.column = (filter_out_place_ >= 2U) ? (filter_out_place_ - 2U) : 0U;
        out.match_case = filter_out_case_;
        filter_.out.push_back(out);
        filter_out_word_.fill(char{0});
    }
    if (full) {
        colored_text(dim_color(), std::string_view{"At most 64 words."});
    }
    // The words: each can be removed.
    std::size_t removed{filter_.out.size()};
    if (!filter_.out.empty() &&
        ImGui::BeginTable("##filter-outs", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        for (std::size_t i{0U}; i < filter_.out.size(); ++i) {
            const FilterOut& out{filter_.out[i]};
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            text(std::string_view{out.text});
            ImGui::TableNextColumn();
            colored_text(dim_color(), std::string_view{filter_out_place(out)});
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("Remove")) {
                removed = i;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removed < filter_.out.size()) {
        filter_.out.erase(filter_.out.begin() + static_cast<std::ptrdiff_t>(removed));
    }
    if (!filter_.out.empty()) {
        if (ImGui::Button("Remove all")) {
            filter_.out.clear();
        }
        ImGui::SameLine();
    }
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void LogPanel::open_autosave_dialog(const std::int32_t utc_offset_minutes) noexcept {
    if (autosave_path_[0] == char{0}) {
        set_field(autosave_path_, dated_name(utc_offset_minutes, ".txt"));  // As Export's.
    }
    autosave_problem_.clear();
    ImGui::OpenPopup("Autosave");
}

void LogPanel::draw_autosave_dialog() noexcept {
    if (!ImGui::BeginPopupModal("Autosave", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    text("Every line that arrives is saved, whatever the toolbar shows.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("File");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 30.0F);
    static_cast<void>(ImGui::InputText("##autosave-path", autosave_path_.data(), autosave_path_.size()));
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        std::string chosen{};
        const std::string suggested{autosave_path_.data()};
        const takt::Status browsed{choose_save_path(autosave_format(suggested), suggested, chosen)};
        if (takt::is_ok(browsed) && !chosen.empty()) {
            set_field(autosave_path_, chosen);
        } else if (browsed == takt::Status::kNotSupported) {
            autosave_problem_ = "no file dialog here (install zenity or kdialog): type the path";
        } else if (!takt::is_ok(browsed)) {
            autosave_problem_ = save_dialog_problem(browsed);
        } else {
            // Cancelled: the path stays.
        }
    }
    colored_text(dim_color(), "A name ending in .csv saves CSV; any other, text (as Export).");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Save every");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0F);
    if (ImGui::InputInt("lines##autosave-every", &autosave_every_, 100, 1000)) {
        autosave_every_ = std::clamp(autosave_every_, 1, static_cast<std::int32_t>(kMaxAutoSaveEvery));
    }
    if (ImGui::RadioButton("Append to one file", !autosave_new_file_)) {
        autosave_new_file_ = false;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("New file every N lines", autosave_new_file_)) {
        autosave_new_file_ = true;
    }
    static_cast<void>(ImGui::Checkbox("Every line in this file", &autosave_all_));

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("A file of its own for:");
    const LevelSet& levels{store_.levels()};
    for (std::size_t order{0U}; order < levels.size(); ++order) {
        const Level level{levels.at(order)};
        const std::uint32_t bit{1U << level_index(level)};
        bool on{(autosave_levels_ & bit) != 0U};
        const std::string label{std::string{levels.name(level)} + "##autosave-level"};
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(level_index(level)));
        if (ImGui::Checkbox(label.c_str(), &on)) {
            autosave_levels_ = on ? (autosave_levels_ | bit) : (autosave_levels_ & ~bit);
        }
        ImGui::PopID();
    }

    // The files it will write, as an example.
    AutoSaveConfig config{};
    config.path = std::string{autosave_path_.data()};
    config.every = static_cast<std::uint32_t>(std::max(autosave_every_, 1));
    config.mode = autosave_new_file_ ? AutoSaveMode::kNewFile : AutoSaveMode::kAppend;
    config.all_lines = autosave_all_;
    config.level_files = autosave_levels_ & levels.mask();
    std::string files{"Files: "};
    const std::uint32_t number{autosave_new_file_ ? 1U : 0U};
    std::size_t listed{0U};
    if (config.all_lines) {
        files.append(autosave_file_path(config.path, "", number));
        ++listed;
    }
    for (std::size_t order{0U}; order < levels.size(); ++order) {
        const Level level{levels.at(order)};
        if ((config.level_files & (1U << level_index(level))) != 0U) {
            files.append((listed > 0U) ? ", " : "");
            files.append(autosave_file_path(config.path, levels.name(level), number));
            ++listed;
        }
    }
    if (autosave_new_file_ && (listed > 0U)) {
        files.append(", then -0002 ...");
    }
    colored_text(dim_color(), (listed > 0U) ? std::string_view{files} : std::string_view{"Files: none"});

    if (ImGui::Button("Start")) {
        start_autosave(config);
        if (autosave_.active()) {
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    if (!autosave_problem_.empty()) {
        colored_text(theme_color(ThemeColor::kError), std::string_view{autosave_problem_});
    }
    ImGui::EndPopup();
}

void LogPanel::draw_search(bool& first) noexcept {
    const float search_width{ImGui::GetFontSize() * kSearchFonts};
    continue_line(search_width, first);
    ImGui::SetNextItemWidth(search_width);
    const bool entered{ImGui::InputTextWithHint("##search", "search", search_.data(), search_.size(),
                                                ImGuiInputTextFlags_EnterReturnsTrue)};
    if (entered) {
        ImGui::SetKeyboardFocusHere(-1);  // Enter again goes on to the next match.
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Finds the text in the lines (their message and columns) and marks it.\n"
            "Enter: the next match, Shift+Enter: the one before. Filter shows only the lines "
            "that have it.");
        ImGui::EndTooltip();
    }
    filter_.text.assign(filter_on_ ? search_.data() : "");
    shown_.update(store_, filter_);  // Before the matches and the counts, with this frame's filter.
    update_search();
    // The arrows and where the current match is among them.
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float arrow{ImGui::GetFrameHeight()};
    continue_line((arrow * 2.0F) + (style.ItemSpacing.x * 0.5F), first);
    ImGui::BeginDisabled(!has_match_);
    const bool shift{ImGui::GetIO().KeyShift};
    if (ImGui::ArrowButton("##search-older", ImGuiDir_Up) || (entered && shift)) {
        move_match(false);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("The match before, older (Shift+Enter in the search).");
    }
    ImGui::SameLine(0.0F, style.ItemSpacing.x * 0.5F);
    if (ImGui::ArrowButton("##search-newer", ImGuiDir_Down) || (entered && !shift)) {
        move_match(true);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("The next match, newer (Enter in the search).");
    }
    ImGui::EndDisabled();
    if (!searched_.empty()) {
        const std::string where{has_match_ ? (std::to_string(matched_.lower_bound(current_match_) + 1U) + "/" +
                                              std::to_string(matched_.size()))
                                           : std::string{"no match"}};
        continue_line(ImGui::CalcTextSize(where.c_str()).x, first);
        ImGui::AlignTextToFramePadding();
        colored_text(has_match_ ? theme_color(ThemeColor::kText) : theme_color(ThemeColor::kWarn),
                     std::string_view{where});
    }
    const ImVec4 accent{theme_color(ThemeColor::kAccent)};
    continue_line(button_width("Match case"), first);
    if (chip("Match case", filter_.match_case, accent)) {
        filter_.match_case = !filter_.match_case;
    }
    continue_line(button_width("Filter"), first);
    if (chip("Filter", filter_on_, accent)) {
        filter_on_ = !filter_on_;
        scroll_to_match_ = has_match_;  // The rows change: the current match stays in view.
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", filter_on_ ? "Click to show every line again (the search still marks its text)."
                                           : "Show only the lines that contain the search.");
    }
}

void LogPanel::update_search() noexcept {
    match_filter_ = filter_;
    match_filter_.text.assign(search_.data());
    const std::string_view text{used_text(match_filter_)};
    const bool changed{(text != std::string_view{searched_}) || (filter_.match_case != searched_case_)};
    searched_.assign(text);
    searched_case_ = filter_.match_case;
    if (text.empty()) {
        has_match_ = false;
        matched_.reset();
        return;
    }
    matched_.update(store_, match_filter_);
    const std::size_t count{matched_.size()};
    if (changed) {
        // A new search starts at the newest match, and shows it.
        has_match_ = count > 0U;
        if (has_match_) {
            current_match_ = matched_.number(count - 1U);
            scroll_to_match_ = true;
        }
        return;
    }
    if (count == 0U) {
        has_match_ = false;
    } else if (!has_match_) {
        current_match_ = matched_.number(count - 1U);  // The first match has come: it is current, not shown.
        has_match_ = true;
    } else {
        // The current match stays; when it has left (the history, Clear, a level turned off), the next one is.
        const std::size_t at{matched_.lower_bound(current_match_)};
        current_match_ = matched_.number((at < count) ? at : (count - 1U));
    }
}

void LogPanel::move_match(const bool newer) noexcept {
    const std::size_t count{matched_.size()};
    if (!has_match_ || (count == 0U)) {
        return;
    }
    std::size_t at{matched_.lower_bound(current_match_)};
    if (newer) {
        at = ((at + 1U) < count) ? (at + 1U) : 0U;  // After the newest: the oldest.
    } else {
        at = (at > 0U) ? (at - 1U) : (count - 1U);  // Before the oldest: the newest.
    }
    current_match_ = matched_.number(at);
    scroll_to_match_ = true;
}

void LogPanel::draw_toolbar(bool first, const std::int32_t utc_offset_minutes) noexcept {
    // Each control goes on the same line as the previous one when it fits, else on the next: the toolbar wraps
    // in a narrow window instead of being cut.
    const LevelSet& levels{store_.levels()};
    for (std::size_t order{0U}; order < levels.size(); ++order) {
        const Level level{levels.at(order)};
        const std::size_t index{level_index(level)};
        const std::string label{levels.name(level)};
        continue_line(button_width(label), first);
        ImGui::PushID(static_cast<int>(index));
        if (chip(label.c_str(), filter_.levels[index], level_color(levels, level))) {
            filter_.levels[index] = !filter_.levels[index];
        }
        ImGui::PopID();
    }
    draw_search(first);
    const ImVec4 accent{theme_color(ThemeColor::kAccent)};
    // "Filter out": lit while words hide lines; it opens the dialog that lists, adds and removes them.
    const std::string out_label{filter_.out.empty() ? std::string{"Filter out"}
                                                    : ("Filter out (" + std::to_string(filter_.out.size()) + ")")};
    continue_line(button_width(out_label), first);
    if (chip((out_label + "###filter-out").c_str(), !filter_.out.empty(), accent)) {
        ImGui::OpenPopup("Filter out##dialog");
    }
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        if (filter_.out.empty()) {
            ImGui::TextUnformatted("Hide the lines that contain a word: anywhere in them, or in one column.");
        } else {
            for (const FilterOut& out : filter_.out) {
                ImGui::TextUnformatted(("\"" + out.text + "\" " + filter_out_place(out)).c_str());
            }
        }
        ImGui::EndTooltip();
    }
    draw_filter_out_dialog();
    continue_line(button_width("Follow"), first);
    if (chip("Follow", follow_, accent)) {
        follow_ = !follow_;
        jump_to_end_ = follow_;
    }
    continue_line(button_width("Clear"), first);
    if (ImGui::Button("Clear")) {
        store_.clear();
    }
    continue_line(button_width("Export..."), first);
    if (ImGui::Button("Export...")) {
        open_export_dialog(utc_offset_minutes);
    }
    draw_export_dialog(utc_offset_minutes);
    continue_line(button_width("Autosave"), first);
    if (chip("Autosave", autosave_.active(), accent)) {
        if (autosave_.active()) {
            stop_autosave();
        } else {
            open_autosave_dialog(utc_offset_minutes);
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", autosave_.active() ? "Click to stop saving (what has gathered is written first)."
                                                   : "Save every line that arrives to a file, every N lines.");
    }
    draw_autosave_dialog();
    std::string counts{std::to_string(shown_.size())};
    counts.append(" of ");
    counts.append(std::to_string(store_.size()));
    counts.append(" lines");
    if (store_.dropped() > 0U) {
        counts.append(", ");
        counts.append(std::to_string(store_.dropped()));
        counts.append(" dropped");
    }
    if (!export_message_.empty()) {
        counts.append("; ");
        counts.append(export_message_);
    }
    if (autosave_.active()) {
        counts.append("; autosave: ");
        counts.append(std::to_string(autosave_.saved_lines()));
        counts.append(" saved to ");
        counts.append(autosave_.last_file().empty() ? autosave_.config().path : autosave_.last_file());
    } else if (!autosave_message_.empty()) {
        counts.append("; ");
        counts.append(autosave_message_);
    } else {
        // Autosave was never used.
    }
    continue_line(ImGui::CalcTextSize(counts.c_str()).x, first);
    colored_text(dim_color(), std::string_view{counts});
}

void LogPanel::draw_logs(const std::int32_t utc_offset_minutes,
                         const std::vector<SourceLabel>* const sources) noexcept {
    // Again: Clear may have emptied the store, and Filter changed the filter, since the toolbar's update.
    filter_.text.assign(filter_on_ ? search_.data() : "");
    shown_.update(store_, filter_);
    if (!searched_.empty()) {
        matched_.update(store_, match_filter_);
    }
    if (ImGui::BeginChild("logs", ImVec2{0.0F, 0.0F}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
        const bool at_end{ImGui::GetScrollY() >= (ImGui::GetScrollMaxY() - 1.0F)};
        // Scrolling up stops following the newest line; scrolling back to the end follows again.
        if (ImGui::IsWindowHovered() && (ImGui::GetIO().MouseWheel > 0.0F)) {
            follow_ = false;
        } else if (!follow_ && at_end && (ImGui::GetScrollMaxY() > 0.0F) && (ImGui::GetIO().MouseWheel < 0.0F)) {
            follow_ = true;
        } else {
            // No change.
        }
        // The line under the mouse (its index in the store), for the tooltip and the right click's menu.
        bool hovered_found{false};
        std::size_t hovered_index{0U};
        {
            const MonoFont mono{};  // The lines' columns (time, level, message) line up.
            scroll_to_current_match();
            draw_rows(utc_offset_minutes, hovered_found, hovered_index);
        }
        draw_line_menu(utc_offset_minutes, hovered_found, hovered_index, sources);
        if (follow_ && (at_end || jump_to_end_)) {
            ImGui::SetScrollHereY(1.0F);
        }
        jump_to_end_ = false;
    }
    ImGui::EndChild();
}

void LogPanel::scroll_to_current_match() noexcept {
    if (!scroll_to_match_) {
        return;
    }
    scroll_to_match_ = false;
    const std::size_t row{shown_.lower_bound(current_match_)};
    if (!has_match_ || (row >= shown_.size()) || (shown_.number(row) != current_match_)) {
        return;
    }
    // The match in the middle of the pane (the rows are as tall as draw_rows() makes them, in this font).
    const float height{ImGui::GetTextLineHeightWithSpacing()};
    const float top{(static_cast<float>(row) * height) - ((ImGui::GetWindowHeight() - height) * 0.5F)};
    ImGui::SetScrollY(std::max(top, 0.0F));
    follow_ = false;  // It stays on the match while lines arrive.
}

std::uint8_t LogPanel::row_match(const std::size_t row) const noexcept {
    if (searched_.empty()) {
        return 0U;
    }
    const std::uint64_t number{shown_.number(row)};
    const std::size_t at{matched_.lower_bound(number)};
    if ((at >= matched_.size()) || (matched_.number(at) != number)) {
        return 0U;
    }
    return (has_match_ && (number == current_match_)) ? 2U : 1U;
}

void LogPanel::draw_line_menu(const std::int32_t utc_offset_minutes, const bool hovered_found,
                              const std::size_t hovered_index, const std::vector<SourceLabel>* const sources) noexcept {
    constexpr const char* kMenu{"##line-menu"};
    if (hovered_found) {
        const StoredLine& line{store_.line(hovered_index)};
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
            // What the menu copies, taken now: the lines that arrive while it is open cannot change it.
            menu_line_.clear();
            append_export_line(ExportFormat::kText, line, utc_offset_minutes, menu_line_, store_.levels(),
                               export_columns(store_));
            if (!menu_line_.empty() && (menu_line_.back() == '\n')) {
                menu_line_.pop_back();
            }
            menu_message_ = line.text;
            ImGui::OpenPopup(kMenu);
        } else if ((sources != nullptr) && (line.source != 0U) && !ImGui::IsPopupOpen(kMenu)) {
            ImGui::SetTooltip("From %s", source_name(*sources, line.source).c_str());
        } else {
            // Nothing to show.
        }
    }
    if (ImGui::BeginPopup(kMenu)) {
        if (ImGui::MenuItem("Copy line")) {
            ImGui::SetClipboardText(menu_line_.c_str());
        }
        if (ImGui::MenuItem("Copy message")) {
            ImGui::SetClipboardText(menu_message_.c_str());
        }
        ImGui::EndPopup();
    }
}

void LogPanel::draw_rows(const std::int32_t utc_offset_minutes, bool& hovered_found,
                         std::size_t& hovered_index) noexcept {
    const LevelSet& levels{store_.levels()};
    const std::size_t width{levels.name_width()};
    const float space{ImGui::CalcTextSize(" ").x};
    const std::size_t column_count{store_.column_names().size()};
    const bool window_hovered{ImGui::IsWindowHovered()};
    const float mouse_y{ImGui::GetIO().MousePos.y};
    const float row_height{ImGui::GetTextLineHeightWithSpacing()};
    const std::string_view needle{searched_};
    std::string fitted{};
    fitted.reserve(kMaxColumnValueBytes + kEllipsis.size());
    ImGuiListClipper clipper{};
    ImGui::Indent(kStripeWidth + kStripeGap);  // Past the rows' level stripes.
    clipper.Begin(static_cast<int>(shown_.size()));
    // Bounded: the clipper hands out the visible rows of shown_, a finite list.
    while (clipper.Step()) {
        for (int i{clipper.DisplayStart}; i < clipper.DisplayEnd; ++i) {
            const std::size_t index{shown_.store_index(static_cast<std::size_t>(i), store_)};
            const StoredLine& line{store_.line(index)};
            // The row's band, as row_background() draws it.
            const float top{ImGui::GetCursorScreenPos().y - (ImGui::GetStyle().ItemSpacing.y * 0.5F)};
            if (window_hovered && (mouse_y >= top) && (mouse_y < (top + row_height))) {
                hovered_found = true;
                hovered_index = index;
            }
            row_background(i, line.level, levels, row_match(static_cast<std::size_t>(i)));
            colored_text(dim_color(), time_text(format_time_of_day(line.unix_ms, utc_offset_minutes)));
            ImGui::SameLine();
            const std::string_view name{levels.name(line.level)};
            colored_text(level_color(levels, line.level), name);
            const std::size_t pad{(name.size() < width) ? (width - name.size()) : 0U};
            ImGui::SameLine(0.0F, space * static_cast<float>(pad + 1U));
            // The columns (log/columns.hpp), each as wide as its widest value so far, as in the terminal. Each starts
            // at a fixed x, so that the next lines up whatever the glyphs' widths.
            float column_x{ImGui::GetCursorPosX()};
            for (std::size_t c{0U}; c < column_count; ++c) {
                const std::size_t column_width{store_.column_width(c)};
                if (column_width > 0U) {
                    fitted.clear();
                    static_cast<void>(fit(line.columns.at(c), column_width, fitted));
                    found_text(theme_color(ThemeColor::kText), std::string_view{fitted}, needle, searched_case_);
                    column_x += space * static_cast<float>(column_width + 1U);
                    ImGui::SameLine(column_x);
                }
            }
            found_text(message_color(levels, line.level), std::string_view{line.text}, needle, searched_case_);
        }
    }
    clipper.End();
    ImGui::Unindent(kStripeWidth + kStripeGap);
}

}  // namespace logw::gui
