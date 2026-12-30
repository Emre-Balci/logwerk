/// @file log_panel.hpp
/// @brief One source's logs in logwerk-gui: its LogStore, the toolbar's search and filter over it (levels, Filter,
///        filter out, follow), its Export and Autosave, and the drawing of its level rows, toolbar and logs. The
///        window has one panel per source (the start-up source, each command) and one, "All", that every source's
///        lines are also copied into (copy_new_lines(), log/store.hpp).

#ifndef LOGW_GUI_LOG_PANEL_HPP
#define LOGW_GUI_LOG_PANEL_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level_set.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/export.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/view.hpp"
#include "logw/view/log_view.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

/// The search field's width in the toolbar, in font sizes.
inline constexpr float kSearchFonts{16.0F};

/// A source as the logs pane of a merged panel (All) names it: the id its lines carry (StoredLine::source), and its
/// name.
struct SourceLabel final {
    std::uint32_t id{0U};
    std::string_view name{};
};

class LogPanel final {
public:
    LogPanel() noexcept = default;
    /// Writes what autosave has gathered (AutoSave::stop()).
    ~LogPanel();
    LogPanel(const LogPanel&) = delete;
    LogPanel(LogPanel&&) = delete;
    LogPanel& operator=(const LogPanel&) = delete;
    LogPanel& operator=(LogPanel&&) = delete;

    /// Empties the store with @p config (StoreConfig's defaults when it is outside its limits), @p levels and the
    /// columns @p columns (LineFormat::column_names).
    void init(const StoreConfig& config, const LevelSet& levels, const std::vector<std::string>& columns) noexcept;

    [[nodiscard]] LogStore& store() noexcept;
    [[nodiscard]] const LogStore& store() const noexcept;

    /// Moves at most kMaxDrainPerFrame records of @p source into the store, saving them as they come when autosave
    /// is on, in rounds no larger than the history; each round's new lines are also added to @p merged (when not
    /// nullptr), marked with @p source_id (StoredLine::source), and saved by its autosave. The window's thread, once a
    /// frame.
    /// @return the records drained.
    std::size_t drain(const ViewSource& source, const WallClock& clock, std::int32_t utc_offset_minutes,
                      LogPanel* merged, std::uint32_t source_id) noexcept;

    /// Uses @p levels from now on (LogStore::set_levels()); the filter starts again.
    void set_levels(const LevelSet& levels) noexcept;

    /// Starts autosave with @p config (the dialog's fields take its values), as --autosave asks.
    void start_autosave(const AutoSaveConfig& config) noexcept;

    /// Writes the lines the logs pane shows to @p path: .csv when the name ends in ".csv", .txt otherwise
    /// (export_to_file(), log/export.hpp).
    [[nodiscard]] takt::Status export_shown(const std::string& path, std::int32_t utc_offset_minutes) noexcept;

    /// The header's level rows: per level its name, count, the time of its latest record and that record.
    void draw_levels(std::int32_t utc_offset_minutes) noexcept;

    /// The level counts on one line, for the top of a source's own logs window: each level that has records, in
    /// its colour, with its count; "no lines yet" when there are none.
    void draw_counts() noexcept;

    /// The toolbar over this panel: the level chips, the search (its arrows, Match case, Filter), Filter out, Follow,
    /// Clear, Export, Autosave, and the counts; the dialogs they open. Also updates the shown lines. @p first: no
    /// control is on the toolbar's line yet (continue_line()).
    void draw_toolbar(bool first, std::int32_t utc_offset_minutes) noexcept;

    /// The logs pane: the lines that pass the filter, newest at the bottom, following it until scrolled up. A right
    /// click on a line opens a menu that copies it (as the text export writes it) or its message. With @p sources
    /// (a merged panel: All), hovering a line shows which source it came from.
    void draw_logs(std::int32_t utc_offset_minutes, const std::vector<SourceLabel>* sources = nullptr) noexcept;

private:
    /// The logs pane's visible rows (draw_logs()), in the monospace font; @p hovered_found and @p hovered_index (the
    /// line's index in the store) tell the row under the mouse, if any.
    void draw_rows(std::int32_t utc_offset_minutes, bool& hovered_found, std::size_t& hovered_index) noexcept;
    /// Under draw_rows(): over the hovered line (@p hovered_found, @p hovered_index), a right click opens the menu
    /// that copies it, and with @p sources the tooltip names its source; then the menu, while it is open.
    void draw_line_menu(std::int32_t utc_offset_minutes, bool hovered_found, std::size_t hovered_index,
                        const std::vector<SourceLabel>* sources) noexcept;
    /// The toolbar's search: its box, the arrows to the match before and after, where the current one is ("3/17"),
    /// Match case and Filter (which makes the search hide the lines that do not have it).
    void draw_search(bool& first) noexcept;
    /// The search's matches (matched_) brought up to date; a new search makes its newest match current and shows it,
    /// else the current one stays (or the next, when it has left).
    void update_search() noexcept;
    /// The current match becomes the next (@p newer) or the one before, round at either end, and is shown.
    void move_match(bool newer) noexcept;
    /// In the logs pane, before its rows: scrolls the current match to the middle when asked (stops Follow).
    void scroll_to_current_match() noexcept;
    /// Whether the search finds shown line @p row: 0 not, 1 yes, 2 it is the current match.
    [[nodiscard]] std::uint8_t row_match(std::size_t row) const noexcept;
    void open_export_dialog(std::int32_t utc_offset_minutes) noexcept;
    void draw_export_dialog(std::int32_t utc_offset_minutes) noexcept;
    void open_autosave_dialog(std::int32_t utc_offset_minutes) noexcept;
    void draw_autosave_dialog() noexcept;
    void draw_filter_out_dialog() noexcept;
    [[nodiscard]] std::string filter_out_place(const FilterOut& out) const noexcept;
    void stop_autosave() noexcept;
    /// After a failed autosave: says why in the toolbar.
    void note_autosave_error(takt::Status status) noexcept;

    LogStore store_{};
    LogFilter filter_{};
    FilteredLines shown_{};
    std::array<char, kMaxFilterTextBytes + 1U> search_{};
    // The search: it finds and marks its text; with Filter on, it is also filter_.text (only those lines show).
    bool filter_on_{false};
    LogFilter match_filter_{};  // filter_ with the search's text: the shown lines that have it.
    FilteredLines matched_{};   // Those lines (a subset of shown_).
    std::string searched_{};    // The text searched for (used_text()); "" when none.
    bool searched_case_{false};
    std::uint64_t current_match_{0U};  // The current match's line number (FilteredLines), when has_match_.
    bool has_match_{false};
    bool scroll_to_match_{false};  // Show the current match in the logs pane (its next frame).
    bool follow_{true};
    bool jump_to_end_{false};
    // The line a right click chose, as its menu copies it (taken when the menu opens: later lines cannot change it).
    std::string menu_line_{};
    std::string menu_message_{};

    // Export: the shown lines to a .txt or .csv file.
    ExportFormat export_format_{ExportFormat::kText};
    std::array<char, 4096U> export_path_{};
    std::string export_message_{};

    // Autosave: every line that arrives, written every N lines (log/autosave.hpp), whatever the filter shows.
    AutoSave autosave_{};
    std::array<char, kMaxAutoSavePathBytes + 1U> autosave_path_{};
    std::int32_t autosave_every_{1000};
    bool autosave_new_file_{false};
    bool autosave_all_{true};
    std::uint32_t autosave_levels_{0U};  // Bit i: the level with id i gets a file of its own.
    std::string autosave_problem_{};     // In the dialog: why Start or Browse... failed.
    std::string autosave_message_{};     // In the toolbar's status: how the last autosave ended.

    // "Filter out": the dialog's new word, where it is looked for (0 anywhere, 1 the message, 2 + i column i), and
    // its match case; the words themselves are filter_.out.
    std::array<char, kMaxFilterTextBytes + 1U> filter_out_word_{};
    std::size_t filter_out_place_{0U};
    bool filter_out_case_{false};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_LOG_PANEL_HPP
